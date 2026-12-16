#include "font.h"
#include "../codec/image.h"
#include "../core/mem.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "font_data.inc"
#include <strings.h>

enum { WEB_FAMILIES = 63, WEB_FACES = 8, WEB_BYTES = 1024 * 1024, WEB_POINTS = 6000, WEB_CONTOURS = 256 };
typedef struct {
    uint8_t *d; uint32_t len, hash; int family, weight, live;
    uint32_t cmap, loca, glyf, glyflen, hmtx; uint16_t upem, nglyph, nhm, cmap_format; uint8_t longloca;
    int16_t asc, desc, gap;
} webface;
static webface web[WEB_FACES];
static uint32_t web_bytes, web_refused[32], web_nrefused;
static char web_names[WEB_FAMILIES][40];

static uint32_t be16(const webface *w, uint32_t at) { return at + 2 <= w->len && at + 2 > at ? (uint32_t)w->d[at] << 8 | w->d[at + 1] : 0; }
static int bes16(const webface *w, uint32_t at) { return (int16_t)be16(w, at); }
static uint32_t be32(const webface *w, uint32_t at) { return be16(w, at) << 16 | be16(w, at + 2); }

int font_web_family(const char *name) {
    size_t n = strlen(name); if (!n || n >= sizeof web_names[0]) return 0;
    for (int i = 0; i < WEB_FAMILIES; i++) {
        if (!web_names[i][0]) { memcpy(web_names[i], name, n + 1); return i + 1; }
        if (!strcasecmp(web_names[i], name)) return i + 1;
    }
    return 0;
}
static uint32_t url_hash(const char *s) { uint32_t h = 2166136261u; while (*s) h = (h ^ (uint8_t)*s++) * 16777619u; return h; }
static int face_open(webface *w) {
    uint32_t n = be16(w, 4), head = 0, maxp = 0, hhea = 0, cmap = 0;
    if (be32(w, 0) != 0x00010000 && be32(w, 0) != 0x74727565) return 0;
    for (uint32_t i = 0; i < n && i < 64; i++) {
        uint32_t at = 12 + i * 16, tag = be32(w, at), off = be32(w, at + 8), len = be32(w, at + 12);
        if (off >= w->len || len > w->len - off) continue;
        if (tag == 0x68656164) head = off; else if (tag == 0x6d617870) maxp = off; else if (tag == 0x68686561) hhea = off;
        else if (tag == 0x636d6170) cmap = off; else if (tag == 0x6c6f6361) w->loca = off; else if (tag == 0x686d7478) w->hmtx = off;
        else if (tag == 0x676c7966) { w->glyf = off; w->glyflen = len; }
    }
    if (!head || !maxp || !hhea || !cmap || !w->loca || !w->glyf || !w->hmtx) return 0;
    w->upem = (uint16_t)be16(w, head + 18); w->longloca = be16(w, head + 50) != 0; w->nglyph = (uint16_t)be16(w, maxp + 4);
    w->asc = (int16_t)bes16(w, hhea + 4); w->desc = (int16_t)-bes16(w, hhea + 6); w->gap = (int16_t)bes16(w, hhea + 8); w->nhm = (uint16_t)be16(w, hhea + 34);
    if (w->upem < 16 || !w->nglyph || !w->nhm) return 0;
    uint32_t subs = be16(w, cmap + 2);
    for (uint32_t i = 0; i < subs && i < 32; i++) {
        uint32_t plat = be16(w, cmap + 4 + i * 8), off = cmap + be32(w, cmap + 8 + i * 8), fmt = be16(w, off);
        if ((plat == 0 || plat == 3) && (fmt == 4 || fmt == 12) && fmt >= w->cmap_format) { w->cmap = off; w->cmap_format = (uint16_t)fmt; }
    }
    return w->cmap != 0;
}
int font_web_have(int family, const char *url) {
    uint32_t h = url_hash(url);
    for (int i = 0; i < WEB_FACES; i++) if (web[i].d && web[i].hash == h) { web[i].family = family; web[i].live = 1; return 1; }
    for (uint32_t i = 0; i < web_nrefused && i < 32; i++) if (web_refused[i] == h) return 1;
    return 0;
}
static void gc_drop(void);
static uint32_t woff_u32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint8_t *woff_to_sfnt(const uint8_t *w, uint32_t len, uint32_t *outn) {
    if (len < 44 || memcmp(w, "wOFF", 4)) return 0;
    uint32_t nt = (uint32_t)w[12] << 8 | w[13], total = woff_u32(w + 16);
    if (!nt || nt > 64 || total > WEB_BYTES * 2 || 44 + nt * 20 > len) return 0;
    uint32_t hdr = 12 + nt * 16, pos = hdr; uint8_t *o = calloc(1, (size_t)total + 64); if (!o) return 0;
    memcpy(o, w + 4, 4); o[4] = (uint8_t)(nt >> 8); o[5] = (uint8_t)nt;
    uint32_t sr = 1, es = 0; while (sr * 2 <= nt) { sr *= 2; es++; }
    o[6] = (uint8_t)((sr * 16) >> 8); o[7] = (uint8_t)(sr * 16); o[8] = (uint8_t)(es >> 8); o[9] = (uint8_t)es; o[10] = (uint8_t)((nt * 16 - sr * 16) >> 8); o[11] = (uint8_t)(nt * 16 - sr * 16);
    for (uint32_t i = 0; i < nt; i++) {
        const uint8_t *e = w + 44 + i * 20; uint32_t off = woff_u32(e + 4), cl = woff_u32(e + 8), ol = woff_u32(e + 12);
        if (off > len || cl > len - off || ol > total || pos > total + 64 || ol > total + 64 - pos) { free(o); return 0; }
        uint8_t *d = o + 12 + i * 16; memcpy(d, e, 4); memcpy(d + 4, e + 16, 4); d[8] = (uint8_t)(pos >> 24); d[9] = (uint8_t)(pos >> 16); d[10] = (uint8_t)(pos >> 8); d[11] = (uint8_t)pos; memcpy(d + 12, e + 12, 4);
        if (cl == ol) memcpy(o + pos, w + off, ol);
        else { size_t n = 0; uint8_t *z = img_inflate(w + off, cl, 1, ol, &n); if (!z || n != ol) { free(z); free(o); return 0; } memcpy(o + pos, z, ol); free(z); }
        pos += (ol + 3) & ~3u;
    }
    *outn = pos; return o;
}
int font_web_add(int family, int weight, const char *url, const uint8_t *data, uint32_t len) {
    if (!family) return 0;
    if (font_web_have(family, url)) return font_web_pick(family, weight) >= 0;
    uint8_t *conv = 0; if (len >= 4 && !memcmp(data, "wOFF", 4)) { uint32_t cn = 0; conv = woff_to_sfnt(data, len, &cn); if (!conv) goto refuse; data = conv; len = cn; }
    if (len < 12 || len > WEB_BYTES) { free(conv); goto refuse; }
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < WEB_FACES; i++) {
            if (web[i].d || web_bytes + len > WEB_BYTES) continue;
            webface w; memset(&w, 0, sizeof w); w.len = len; w.d = malloc(len); if (!w.d) { free(conv); return 0; }
            memcpy(w.d, data, len);
            if (!face_open(&w)) { free(w.d); free(conv); goto refuse; }
            w.family = family; w.weight = weight; w.hash = url_hash(url); w.live = 1; web[i] = w; web_bytes += len; free(conv); return 1;
        }
        for (int i = 0; i < WEB_FACES; i++) if (web[i].d && !web[i].live) { web_bytes -= web[i].len; free(web[i].d); memset(&web[i], 0, sizeof web[i]); gc_drop(); }
    }
refuse:
    web_refused[web_nrefused++ % 32] = url_hash(url);
    return 0;
}
void font_web_reset(void) { for (int i = 0; i < WEB_FACES; i++) web[i].live = 0; }
int font_web_pick(int family, int weight) {
    int best = -1, score = 1 << 30;
    for (int i = 0; i < WEB_FACES; i++) {
        if (!web[i].d || !web[i].live || web[i].family != family) continue;
        int s = abs(web[i].weight - weight); if (s < score) { score = s; best = i; }
    }
    return best < 0 ? -1 : FONT_N + best;
}
static const webface *face_of(int font) { return font >= FONT_N && font < FONT_N + WEB_FACES && web[font - FONT_N].d ? &web[font - FONT_N] : 0; }
static uint32_t web_glyph(const webface *w, uint32_t cp) {
    uint32_t t = w->cmap;
    if (w->cmap_format == 12) {
        uint32_t lo = 0, hi = be32(w, t + 12); if (hi > w->len / 12) hi = w->len / 12;
        while (lo < hi) {
            uint32_t m = (lo + hi) / 2, g = t + 16 + m * 12, a = be32(w, g), b = be32(w, g + 4);
            if (cp < a) hi = m; else if (cp > b) lo = m + 1; else return be32(w, g + 8) + cp - a;
        }
        return 0;
    }
    if (cp > 0xffff) return 0;
    uint32_t segs = be16(w, t + 6) / 2, ends = t + 14, starts = ends + segs * 2 + 2, deltas = starts + segs * 2, ranges = deltas + segs * 2;
    for (uint32_t i = 0; i < segs; i++) {
        if (cp > be16(w, ends + i * 2)) continue;
        uint32_t a = be16(w, starts + i * 2); if (cp < a) return 0;
        uint32_t r = be16(w, ranges + i * 2), d = be16(w, deltas + i * 2);
        if (!r) return (cp + d) & 0xffff;
        uint32_t g = be16(w, ranges + i * 2 + r + (cp - a) * 2); return g ? (g + d) & 0xffff : 0;
    }
    return 0;
}
static int web_width(const webface *w, uint32_t g) { uint32_t i = g < w->nhm ? g : (uint32_t)w->nhm - 1; return (int)((uint64_t)be16(w, w->hmtx + i * 4) * 2048 / w->upem); }
static int scaled(const webface *w, int v) { return v * 2048 / (int)w->upem; }

static int find_glyph(int font, uint32_t cp, const uint8_t **g, int *f_used) {
    for (int pass = 0; pass < 2; pass++) {
        int f = pass ? (font & 1) : font;
        if (cp < 0x10000) {
            int lo = 0, hi = font_tab[f].n - 1;
            while (lo <= hi) {
                int m = (lo + hi) / 2; uint16_t c = font_tab[f].cp[m];
                if (c == cp) { *g = font_blob + font_tab[f].off[m]; *f_used = f; return 1; }
                if (c < cp) lo = m + 1; else hi = m - 1;
            }
        }
    }
    *g = font_blob + font_tab[font].notdef; *f_used = font; return 0;
}
int font_has(int font, uint32_t cp) { const webface *w = face_of(font); if (w) return web_glyph(w, cp) != 0; const uint8_t *g; int f; return find_glyph(font < FONT_N ? font : 0, cp, &g, &f); }
int font_advance(int font, uint32_t cp) {
    const webface *w = face_of(font); if (w) { uint32_t gi = web_glyph(w, cp); if (gi) return web_width(w, gi); }
    const uint8_t *g; int f; if (font < 0 || font >= FONT_N) font = 0;
    find_glyph(font, cp, &g, &f); return g[0] | g[1] << 8;
}
void font_vmetrics(int font, int *a, int *d, int *l) { const webface *w = face_of(font); if (w) { *a = scaled(w, w->asc); *d = scaled(w, w->desc); *l = scaled(w, w->gap); return; } if (font < 0 || font >= FONT_N) font = 0; *a = font_tab[font].asc; *d = font_tab[font].desc; *l = font_tab[font].gap; }
int font_xheight(int font) { if (font < 0 || font >= FONT_N) font = 0; return font_tab[font].xh; }

typedef struct { float x, y; uint8_t on; } fpt;
static fpt *pts; static uint32_t pts_cap;
static float *acc; static uint32_t acc_cap;
static uint8_t *cov; static uint32_t cov_cap;

static int rd(const uint8_t **p) { uint32_t v = 0; int s = 0; for (;;) { uint8_t b = *(*p)++; v |= (uint32_t)(b & 0x7f) << s; if (!(b & 0x80)) break; s += 7; } return (int)v; }
static int unzz(int v) { return (v & 1) ? -((v + 1) >> 1) : v >> 1; }
static int grow(void **buf, uint32_t *cap, uint32_t need, uint32_t esz) {
    if (need <= *cap) return 1;
    uint32_t nc = *cap ? *cap : 256; while (nc < need) nc *= 2;
    void *nb = mem_region(MEM_PAINT, (size_t)nc * esz); if (!nb) return 0;
    if (*buf) { memcpy(nb, *buf, (size_t)*cap * esz); mem_region_free(MEM_PAINT, *buf, (size_t)*cap * esz); }
    *buf = nb; *cap = nc; return 1;
}
static int BW, BH;
static void line(float x0, float y0, float x1, float y1) {
    if (y0 == y1) return;
    float dir = y0 < y1 ? 1.f : -1.f;
    if (dir < 0) { float t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; }
    float dxdy = (x1 - x0) / (y1 - y0), x = x0;
    if (y0 < 0) x -= y0 * dxdy;
    int ys = y0 > 0 ? (int)y0 : 0, ye = (int)ceilf(y1); if (ye > BH) ye = BH;
    for (int y = ys; y < ye; y++) {
        float lo = (float)y > y0 ? (float)y : y0, hi = (float)(y + 1) < y1 ? (float)(y + 1) : y1;
        float dy = hi - lo, xn = x + dxdy * dy, d = dy * dir;
        float a = x < xn ? x : xn, b = x < xn ? xn : x;
        float *row = acc + (size_t)y * (BW + 2);
        float af = floorf(a); int ai = (int)af; float bc = ceilf(b); int bi = (int)bc;
        if (ai < 0) ai = 0;
        if (bi <= ai + 1) { float xm = 0.5f * (x + xn) - af; if (ai < BW + 1) { row[ai] += d - d * xm; row[ai + 1] += d * xm; } }
        else {
            float s = 1.f / (b - a), af0 = a - af, a0 = 0.5f * s * (1 - af0) * (1 - af0), bf = b - bc + 1, am = 0.5f * s * bf * bf;
            if (ai < BW + 2) row[ai] += d * a0;
            if (bi == ai + 2) { if (ai + 1 < BW + 2) row[ai + 1] += d * (1 - a0 - am); }
            else {
                float a1 = s * (1.5f - af0); if (ai + 1 < BW + 2) row[ai + 1] += d * (a1 - a0);
                for (int xi = ai + 2; xi < bi - 1 && xi < BW + 2; xi++) row[xi] += d * s;
                float a2 = a1 + (float)(bi - ai - 3) * s; if (bi - 1 < BW + 2) row[bi - 1] += d * (1 - a2 - am);
            }
            if (bi < BW + 2) row[bi] += d * am;
        }
        x = xn;
    }
}
static void quad(float x0, float y0, float x1, float y1, float x2, float y2) {
    float dx = x0 - 2 * x1 + x2, dy = y0 - 2 * y1 + y2, dd = sqrtf(dx * dx + dy * dy);
    int n = 1 + (int)(sqrtf(dd * 2.f)); if (n > 24) n = 24;
    float px = x0, py = y0;
    for (int i = 1; i <= n; i++) {
        float t = (float)i / (float)n, u = 1 - t, x = u * u * x0 + 2 * u * t * x1 + t * t * x2, y = u * u * y0 + 2 * u * t * y1 + t * t * y2;
        line(px, py, x, y); px = x; py = y;
    }
}
static int raster(const int *counts, int nc, float subx, glyph_bmp *out) {
    float minx = 1e9f, maxx = -1e9f, miny = 1e9f, maxy = -1e9f; uint32_t total = 0;
    for (int i = 0; i < nc; i++) total += (uint32_t)counts[i];
    for (uint32_t i = 0; i < total; i++) {
        if (pts[i].x < minx) minx = pts[i].x;
        if (pts[i].x > maxx) maxx = pts[i].x;
        if (pts[i].y < miny) miny = pts[i].y;
        if (pts[i].y > maxy) maxy = pts[i].y;
    }
    if (!total) return 1;
    minx += subx; maxx += subx;
    if (!(minx > -4096 && maxx < 4096 && miny > -4096 && maxy < 4096)) return 1;
    int x0 = (int)floorf(minx) - 1, y0 = (int)floorf(miny) - 1, x1 = (int)ceilf(maxx) + 1, y1 = (int)ceilf(maxy) + 1;
    BW = x1 - x0; BH = y1 - y0;
    if (BW <= 0 || BH <= 0 || (uint32_t)BW * (uint32_t)BH > (1u << 22)) return 1;
    if (!grow((void **)&acc, &acc_cap, (uint32_t)(BW + 2) * (uint32_t)BH, sizeof(float))) return 0;
    if (!grow((void **)&cov, &cov_cap, (uint32_t)BW * (uint32_t)BH, 1)) return 0;
    memset(acc, 0, (size_t)(BW + 2) * (size_t)BH * sizeof(float));
    float ox = subx - (float)x0, oy = -(float)y0; uint32_t base = 0;
    for (int c = 0; c < nc; c++) {
        int n = counts[c]; fpt *q = pts + base; base += (uint32_t)n;
        if (n < 2) continue;
        int s = -1; for (int i = 0; i < n; i++) if (q[i].on) { s = i; break; }
        float sx, sy; int first;
        if (s >= 0) { sx = q[s].x; sy = q[s].y; first = (s + 1) % n; }
        else { sx = (q[0].x + q[1].x) / 2; sy = (q[0].y + q[1].y) / 2; first = 1; }
        float cx = sx, cy = sy, ctx = 0, cty = 0; int have_c = 0;
        int cnt = s >= 0 ? n - 1 : n;
        for (int k = 0; k < cnt; k++) {
            fpt *a = &q[(first + k) % n];
            if (a->on) {
                if (have_c) { quad(cx + ox, cy + oy, ctx + ox, cty + oy, a->x + ox, a->y + oy); have_c = 0; }
                else line(cx + ox, cy + oy, a->x + ox, a->y + oy);
                cx = a->x; cy = a->y;
            } else {
                if (have_c) { float mx = (ctx + a->x) / 2, my = (cty + a->y) / 2; quad(cx + ox, cy + oy, ctx + ox, cty + oy, mx + ox, my + oy); cx = mx; cy = my; }
                ctx = a->x; cty = a->y; have_c = 1;
            }
        }
        if (have_c) quad(cx + ox, cy + oy, ctx + ox, cty + oy, sx + ox, sy + oy);
        else line(cx + ox, cy + oy, sx + ox, sy + oy);
    }
    for (int y = 0; y < BH; y++) {
        float s = 0, *row = acc + (size_t)y * (size_t)(BW + 2);
        for (int x = 0; x < BW; x++) { s += row[x]; float v = fabsf(s); if (v > 1) v = 1; cov[(size_t)y * (size_t)BW + (size_t)x] = (uint8_t)(v * 255.f + 0.5f); }
    }
    out->x0 = x0; out->y0 = y0; out->w = BW; out->h = BH; out->a = cov; return 1;
}
typedef struct { const webface *w; int *counts; int nc; uint32_t np; float sc, skew; } outline;
static int web_outline(outline *o, uint32_t g, const float m[6], int depth) {
    const webface *w = o->w; if (g >= w->nglyph || depth > 4) return 1;
    uint32_t a = w->longloca ? be32(w, w->loca + g * 4) : be16(w, w->loca + g * 2) * 2, b = w->longloca ? be32(w, w->loca + g * 4 + 4) : be16(w, w->loca + g * 2 + 2) * 2;
    if (b <= a || b > w->glyflen) return 1;
    uint32_t p = w->glyf + a, end = w->glyf + b; int nc = bes16(w, p);
    if (nc < 0) {
        uint32_t q = p + 10, flags;
        do {
            if (q + 4 > end) break;
            flags = be16(w, q); uint32_t child = be16(w, q + 2); q += 4;
            float c[6] = { 1, 0, 0, 1, 0, 0 };
            if (flags & 1) { if (flags & 2) { c[4] = (float)bes16(w, q); c[5] = (float)bes16(w, q + 2); } q += 4; }
            else { if ((flags & 2) && q + 2 <= end) { c[4] = (float)(int8_t)w->d[q]; c[5] = (float)(int8_t)w->d[q + 1]; } q += 2; }
            if (flags & 8) { c[0] = c[3] = (float)bes16(w, q) / 16384.f; q += 2; }
            else if (flags & 64) { c[0] = (float)bes16(w, q) / 16384.f; c[3] = (float)bes16(w, q + 2) / 16384.f; q += 4; }
            else if (flags & 128) { c[0] = (float)bes16(w, q) / 16384.f; c[1] = (float)bes16(w, q + 2) / 16384.f; c[2] = (float)bes16(w, q + 4) / 16384.f; c[3] = (float)bes16(w, q + 6) / 16384.f; q += 8; }
            float t[6] = { m[0] * c[0] + m[2] * c[1], m[1] * c[0] + m[3] * c[1], m[0] * c[2] + m[2] * c[3], m[1] * c[2] + m[3] * c[3], m[0] * c[4] + m[2] * c[5] + m[4], m[1] * c[4] + m[3] * c[5] + m[5] };
            if (!web_outline(o, child, t, depth + 1)) return 0;
        } while (flags & 32);
        return 1;
    }
    if (!nc || o->nc + nc > WEB_CONTOURS) return 1;
    uint32_t n = 0, q = p + 10;
    for (int i = 0; i < nc; i++, q += 2) { uint32_t last = be16(w, q) + 1; if (last < n) return 1; o->counts[o->nc + i] = (int)(last - n); n = last; }
    if (!n || n > WEB_POINTS || o->np + n > WEB_POINTS) return 1;
    q += 2 + be16(w, q);
    if (!grow((void **)&pts, &pts_cap, o->np + n, sizeof(fpt))) return 0;
    static uint8_t flag[WEB_POINTS];
    for (uint32_t i = 0; i < n;) {
        if (q >= end) return 1;
        uint8_t f = w->d[q++]; flag[i++] = f;
        if ((f & 8) && q < end) { uint32_t r = w->d[q++]; while (r-- && i < n) flag[i++] = f; }
    }
    static int xs[WEB_POINTS];
    int v = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint8_t f = flag[i];
        if (f & 2) { if (q >= end) return 1; v += (f & 16) ? w->d[q] : -(int)w->d[q]; q++; }
        else if (!(f & 16)) { v += bes16(w, q); q += 2; }
        xs[i] = v;
    }
    v = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint8_t f = flag[i];
        if (f & 4) { if (q >= end) return 1; v += (f & 32) ? w->d[q] : -(int)w->d[q]; q++; }
        else if (!(f & 32)) { v += bes16(w, q); q += 2; }
        float x = m[0] * (float)xs[i] + m[2] * (float)v + m[4], y = m[1] * (float)xs[i] + m[3] * (float)v + m[5];
        fpt *d = &pts[o->np + i]; d->on = f & 1; d->x = (x + o->skew * y) * o->sc; d->y = -y * o->sc;
    }
    o->np += n; o->nc += nc; return 1;
}
static int render_glyph(int font, uint32_t cp, float px, float subx, float skew, glyph_bmp *out) {
    memset(out, 0, sizeof *out);
    if (px <= 0 || px > 600) return px <= 0;
    const webface *w = face_of(font);
    if (w) {
        uint32_t gi = web_glyph(w, cp);
        if (gi) {
            static int counts[WEB_CONTOURS];
            static const float unit[6] = { 1, 0, 0, 1, 0, 0 };
            outline o = { w, counts, 0, 0, px / (float)w->upem, skew };
            if (!web_outline(&o, gi, unit, 0)) return 0;
            return raster(counts, o.nc, subx, out);
        }
    }
    if (font < 0 || font >= FONT_N) font = 0;
    const uint8_t *g; int f; find_glyph(font, cp, &g, &f);
    const uint8_t *p = g + 2; int nc = *p++;
    if (!nc) return 1;
    int counts[256]; uint32_t total = 0;
    for (int i = 0; i < nc; i++) { counts[i] = rd(&p); total += (uint32_t)counts[i]; }
    if (!grow((void **)&pts, &pts_cap, total, sizeof(fpt))) return 0;
    float sc = px / 512.f; int X = 0, Y = 0;
    for (uint32_t i = 0; i < total; i++) {
        int vx = rd(&p), vy = rd(&p); pts[i].on = (uint8_t)(vx & 1); X += unzz(vx >> 1); Y += unzz(vy);
        pts[i].x = (float)X * sc + skew * (float)Y * sc; pts[i].y = -(float)Y * sc;
    }
    return raster(counts, nc, subx, out);
}
#define GC_SLOTS 1024
#define GC_BYTES (192 * 1024)
typedef struct { uint32_t cp, key; int16_t x0, y0; uint16_t w, h; uint32_t off; } gc_entry;
static gc_entry *gc_tab; static uint8_t *gc_pix; static uint32_t gc_used;
static void gc_drop(void) { if (gc_tab) memset(gc_tab, 0, GC_SLOTS * sizeof *gc_tab); gc_used = 0; }
void font_shutdown(void) {
    free(gc_tab); free(gc_pix); gc_tab = 0; gc_pix = 0; gc_used = 0;
    for (int i = 0; i < WEB_FACES; i++) free(web[i].d);
    memset(web, 0, sizeof web); web_bytes = 0; web_nrefused = 0;
    if (pts) mem_region_free(MEM_PAINT, pts, (size_t)pts_cap * sizeof(fpt));
    pts = 0; pts_cap = 0;
    if (acc) mem_region_free(MEM_PAINT, acc, (size_t)acc_cap * sizeof(float));
    acc = 0; acc_cap = 0;
    if (cov) mem_region_free(MEM_PAINT, cov, cov_cap);
    cov = 0; cov_cap = 0;
}

int font_render(int font, uint32_t cp, float px, float subx, float skew, glyph_bmp *out) {
    int quarter = (int)(subx * 4.0f + 0.5f); if (quarter < 0) quarter = 0; if (quarter > 3) quarter = 3; subx = (float)quarter / 4.0f;
    uint32_t key = (uint32_t)(px * 64.0f) << 9 | (uint32_t)(font & 63) << 3 | (uint32_t)quarter << 1 | (skew != 0.0f);
    if (!gc_tab) { gc_tab = calloc(GC_SLOTS, sizeof *gc_tab); gc_pix = malloc(GC_BYTES); if (!gc_tab || !gc_pix) { free(gc_tab); free(gc_pix); gc_tab = 0; gc_pix = 0; return render_glyph(font, cp, px, subx, skew, out); } }
    uint32_t slot = (cp * 2654435761u ^ key * 40503u) % GC_SLOTS; gc_entry *e = &gc_tab[slot];
    if (e->key == key && e->cp == cp) { out->x0 = e->x0; out->y0 = e->y0; out->w = e->w; out->h = e->h; out->a = gc_pix + e->off; return 1; }
    if (!render_glyph(font, cp, px, subx, skew, out)) return 0;
    uint32_t n = out->w > 0 && out->h > 0 ? (uint32_t)out->w * (uint32_t)out->h : 0;
    if (!n || n > 4096) return 1;
    if (gc_used + n > GC_BYTES) { memset(gc_tab, 0, GC_SLOTS * sizeof *gc_tab); gc_used = 0; }
    memcpy(gc_pix + gc_used, out->a, n); e->cp = cp; e->key = key; e->x0 = (int16_t)out->x0; e->y0 = (int16_t)out->y0; e->w = (uint16_t)out->w; e->h = (uint16_t)out->h; e->off = gc_used; out->a = gc_pix + gc_used; gc_used += n;
    return 1;
}

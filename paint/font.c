#include "font.h"
#include "../core/mem.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "font_data.inc"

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
int font_has(int font, uint32_t cp) { const uint8_t *g; int f; return find_glyph(font, cp, &g, &f); }
int font_advance(int font, uint32_t cp) {
    const uint8_t *g; int f; if (font < 0 || font >= FONT_N) font = 0;
    find_glyph(font, cp, &g, &f); return g[0] | g[1] << 8;
}
void font_vmetrics(int font, int *a, int *d, int *l) { if (font < 0 || font >= FONT_N) font = 0; *a = font_tab[font].asc; *d = font_tab[font].desc; *l = font_tab[font].gap; }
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
static int render_glyph(int font, uint32_t cp, float px, float subx, float skew, glyph_bmp *out) {
    memset(out, 0, sizeof *out);
    if (px <= 0 || px > 600) return px <= 0;
    if (font < 0 || font >= FONT_N) font = 0;
    const uint8_t *g; int f; find_glyph(font, cp, &g, &f);
    const uint8_t *p = g + 2; int nc = *p++;
    if (!nc) return 1;
    int counts[256]; uint32_t total = 0;
    for (int i = 0; i < nc; i++) { counts[i] = rd(&p); total += (uint32_t)counts[i]; }
    if (!grow((void **)&pts, &pts_cap, total, sizeof(fpt))) return 0;
    float sc = px / 512.f, minx = 1e9f, maxx = -1e9f, miny = 1e9f, maxy = -1e9f; int X = 0, Y = 0;
    for (uint32_t i = 0; i < total; i++) {
        int vx = rd(&p), vy = rd(&p); pts[i].on = (uint8_t)(vx & 1); X += unzz(vx >> 1); Y += unzz(vy);
        pts[i].x = (float)X * sc + skew * (float)Y * sc; pts[i].y = -(float)Y * sc;
        if (pts[i].x < minx) minx = pts[i].x;
        if (pts[i].x > maxx) maxx = pts[i].x;
        if (pts[i].y < miny) miny = pts[i].y;
        if (pts[i].y > maxy) maxy = pts[i].y;
    }
    minx += subx; maxx += subx;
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
#define GC_SLOTS 1024
#define GC_BYTES (192 * 1024)
typedef struct { uint32_t cp, key; int16_t x0, y0; uint16_t w, h; uint32_t off; } gc_entry;
static gc_entry *gc_tab; static uint8_t *gc_pix; static uint32_t gc_used;
void font_shutdown(void) {
    free(gc_tab); free(gc_pix); gc_tab = 0; gc_pix = 0; gc_used = 0;
    if (pts) mem_region_free(MEM_PAINT, pts, (size_t)pts_cap * sizeof(fpt));
    pts = 0; pts_cap = 0;
    if (acc) mem_region_free(MEM_PAINT, acc, (size_t)acc_cap * sizeof(float));
    acc = 0; acc_cap = 0;
    if (cov) mem_region_free(MEM_PAINT, cov, cov_cap);
    cov = 0; cov_cap = 0;
}

int font_render(int font, uint32_t cp, float px, float subx, float skew, glyph_bmp *out) {
    int quarter = (int)(subx * 4.0f + 0.5f); if (quarter < 0) quarter = 0; if (quarter > 3) quarter = 3; subx = (float)quarter / 4.0f;
    uint32_t key = (uint32_t)(px * 64.0f) << 8 | (uint32_t)(font & 31) << 3 | (uint32_t)quarter << 1 | (skew != 0.0f);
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

#include "render.h"
#include "../core/unicode.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <strings.h>

typedef struct { layout *L; canvas *cv; int sx, sy; const renv *env; int clip[4]; uint32_t skip_bg1, skip_bg2; uint32_t *ord; uint32_t nord; } P;

int rd_canvas_init(canvas *cv, int w, int h) {
    if (w < 1 || h < 1 || (int64_t)w * h > (256 << 20)) return 0;
    cv->px = malloc((size_t)w * (size_t)h * 4); if (!cv->px) return 0; cv->w = w; cv->h = h;
    for (size_t i = 0; i < (size_t)w * (size_t)h; i++) cv->px[i] = 0xffffffffu;
    return 1;
}
void rd_canvas_free(canvas *cv) { free(cv->px); cv->px = 0; }

static inline int pxr(lu v) { return (int)floorf((float)v / 64.0f + 0.5f); }
static inline uint32_t mix(uint32_t dst, uint32_t src, int cov) {
    int a = (int)(src >> 24) * cov / 255; if (a <= 0) return dst; if (a >= 255) return 0xff000000u | (src & 0xffffff);
    uint32_t rb = (dst & 0xff00ffu) * (uint32_t)(255 - a) + (src & 0xff00ffu) * (uint32_t)a + 0x800080u, g = ((dst >> 8) & 255) * (uint32_t)(255 - a) + ((src >> 8) & 255) * (uint32_t)a + 128u;
    rb = ((rb + ((rb >> 8) & 0xff00ffu)) >> 8) & 0xff00ffu; g = (g + (g >> 8)) & 0xff00u;
    return 0xff000000u | rb | g;
}
static void plot(P *p, int x, int y, uint32_t c, int cov) {
    x -= p->sx; y -= p->sy;
    if (x < p->clip[0] || y < p->clip[1] || x >= p->clip[2] || y >= p->clip[3]) return;
    uint32_t *d = &p->cv->px[(size_t)y * (size_t)p->cv->w + (size_t)x]; *d = mix(*d, c, cov);
}
static void fill(P *p, int x0, int y0, int x1, int y1, uint32_t c) {
    if ((c >> 24) == 0 || x1 <= x0 || y1 <= y0) return;
    x0 -= p->sx; x1 -= p->sx; y0 -= p->sy; y1 -= p->sy;
    if (x0 < p->clip[0]) x0 = p->clip[0]; if (y0 < p->clip[1]) y0 = p->clip[1]; if (x1 > p->clip[2]) x1 = p->clip[2]; if (y1 > p->clip[3]) y1 = p->clip[3];
    if ((c >> 24) == 255) { for (int y = y0; y < y1; y++) { uint32_t *row = &p->cv->px[(size_t)y * (size_t)p->cv->w]; for (int x = x0; x < x1; x++) row[x] = c; } return; }
    uint32_t under = 0, over = mix(0, c, 255);
    for (int y = y0; y < y1; y++) { uint32_t *row = &p->cv->px[(size_t)y * (size_t)p->cv->w]; for (int x = x0; x < x1; x++) { if (row[x] != under) { under = row[x]; over = mix(under, c, 255); } row[x] = over; } }
}
static void fill_lu(P *p, lu x, lu y, lu w, lu h, uint32_t c) { fill(p, pxr(x), pxr(y), pxr(x + w), pxr(y + h), c); }
static uint32_t shade(uint32_t c, int num, int den) { int r = (int)((c >> 16) & 255) * num / den, g = (int)((c >> 8) & 255) * num / den, b = (int)(c & 255) * num / den; if (r > 255) r = 255; if (g > 255) g = 255; if (b > 255) b = 255; return (c & 0xff000000u) | (uint32_t)(r << 16) | (uint32_t)(g << 8) | (uint32_t)b; }

static int side_owner(int px, int py, int x0, int y0, int x1, int y1, int bt, int br, int bb, int bl) {
    int ix0 = x0 + bl, iy0 = y0 + bt, ix1 = x1 - br, iy1 = y1 - bb;
    if (px >= ix0 && px < ix1 && py >= iy0 && py < iy1) return -1;
    int dl = px - x0, dr = x1 - 1 - px, dt = py - y0, db = y1 - 1 - py;
    if (py < iy0 && px < ix0) return ((int64_t)dt * bl <= (int64_t)dl * bt) ? 0 : 3;
    if (py < iy0 && px >= ix1) return ((int64_t)dt * br <= (int64_t)dr * bt) ? 0 : 1;
    if (py >= iy1 && px < ix0) return ((int64_t)db * bl <= (int64_t)dl * bb) ? 2 : 3;
    if (py >= iy1 && px >= ix1) return ((int64_t)db * br <= (int64_t)dr * bb) ? 2 : 1;
    if (py < iy0) return 0; if (py >= iy1) return 2; if (px < ix0) return 3; return 1;
}
static uint32_t bevel(uint32_t c, int lit) {
    int r = (int)((c >> 16) & 255), g = (int)((c >> 8) & 255), b = (int)(c & 255), v = r > g ? (r > b ? r : b) : (g > b ? g : b);
    if (v < 32) { uint32_t a = (c & 0xff000000u) | 0x545454u; return lit ? bevel(a, 1) : a; }
    if (lit) { int t = v + 84 > 255 ? 255 : v + 84; return shade(c, t, v); }
    return shade(c, v > 84 ? v - 84 : 0, v);
}
static uint32_t side_color(int style, int side, uint32_t c) {
    switch (style) {
    case B_INSET: return bevel(c, !(side == 0 || side == 3));
    case B_OUTSET: return bevel(c, side == 0 || side == 3);
    default: return c;
    }
}
static void draw_borders(P *p, lu X, lu Y, lu W, lu H, const lbox *b) {
    int x0 = pxr(X), y0 = pxr(Y), x1 = pxr(X + W), y1 = pxr(Y + H);
    lu wl[4] = { b->bt, b->br, b->bb, b->bl }; int w[4];
    for (int i = 0; i < 4; i++) { w[i] = 0; if (wl[i] > 0 && b->bs[i] != B_NONE && b->bs[i] != B_HIDDEN) { w[i] = (int)(wl[i] / 64); if (w[i] < 1) w[i] = 1; } }
    if (!w[0] && !w[1] && !w[2] && !w[3]) return;
    int tag = b->node && dom_node_kind(p->L->d, b->node) == DOM_ELEMENT ? (int)dom_node_atom(p->L->d, b->node) : 0;
    if ((tag == T_input || tag == T_button) && b->bc[0] == 0xff767676u && (b->bs[0] == B_INSET || b->bs[0] == B_OUTSET)) {
        fill(p, x0 + 1, y0, x1 - 1, y0 + 1, b->bc[0]); fill(p, x0 + 1, y1 - 1, x1 - 1, y1, b->bc[0]); fill(p, x0, y0 + 1, x0 + 1, y1 - 1, b->bc[0]); fill(p, x1 - 1, y0 + 1, x1, y1 - 1, b->bc[0]); return;
    }
    if (tag == T_hr && b->bc[0] == 0xff808080u && b->bs[0] == B_INSET && w[0] == 1) {
        fill(p, x0, y0, x1, y0 + w[0], 0xff9a9a9au); fill(p, x0, y0 + w[0], x0 + w[3], y1, 0xff9a9a9au); fill(p, x0 + w[3], y1 - w[2], x1, y1, 0xffeeeeeeu); fill(p, x1 - w[1], y0 + w[0], x1, y1, 0xffeeeeeeu); return;
    }
    int same = 1; for (int i = 1; i < 4; i++) if (b->bc[i] != b->bc[0] || b->bs[i] != b->bs[0]) same = 0;
    int simple = 1; for (int i = 0; i < 4; i++) if (w[i] && b->bs[i] != B_SOLID) simple = 0;
    if (same && simple) {
        fill(p, x0, y0, x1, y0 + w[0], b->bc[0]); fill(p, x0, y1 - w[2], x1, y1, b->bc[0]);
        fill(p, x0, y0 + w[0], x0 + w[3], y1 - w[2], b->bc[0]); fill(p, x1 - w[1], y0 + w[0], x1, y1 - w[2], b->bc[0]); return;
    }
    for (int y = y0 < p->clip[1] + p->sy ? p->clip[1] + p->sy : y0; y < y1 && y < p->clip[3] + p->sy; y++) for (int x = x0; x < x1; x++) {
        if (y >= y0 + w[0] && y < y1 - w[2] && x >= x0 + w[3] && x < x1 - w[1]) { x = x1 - w[1] - 1; continue; }
        int s = side_owner(x, y, x0, y0, x1, y1, w[0], w[1], w[2], w[3]); if (s < 0 || !w[s]) continue;
        int st = b->bs[s]; uint32_t c = b->bc[s]; int bw = w[s];
        int off = s == 0 ? y - y0 : s == 2 ? y1 - 1 - y : s == 3 ? x - x0 : x1 - 1 - x;
        int along = (s == 0 || s == 2) ? x - x0 : y - y0;
        switch (st) {
        case B_DOUBLE: if (bw >= 3) { int t = bw / 3; if (off >= t && off < bw - t) continue; } break;
        case B_DOTTED: { int period = bw * 2; if (period < 2) period = 2; if ((along % period) >= bw) continue; break; }
        case B_DASHED: { int dash = bw * 3, period = bw * 5; if (bw == 1) { dash = 3; period = 6; } if ((along % period) >= dash) continue; break; }
        case B_GROOVE: case B_RIDGE: { int outer = off < bw / 2 + (bw & 1 ? 0 : 0); int topleft = (s == 0 || s == 3), inset = (st == B_GROOVE) == (outer == 1); c = bevel(c, inset ? !topleft : topleft); break; }
        case B_INSET: case B_OUTSET: c = side_color(st, s, c); break;
        default: break;
        }
        plot(p, x, y, c, 255);
    }
}

static int radii_of(const cstyle *c, int w, int h, int r[4]) {
    int any = 0;
    for (int i = 0; i < 4; i++) { int v = c->radius[i].t == LT_PCT ? (int)((int64_t)(w < h ? w : h) * c->radius[i].v / 6400) : c->radius[i].t == LT_PX ? c->radius[i].v / 64 : 0; r[i] = v < 0 ? 0 : v > 100000 ? 100000 : v; if (r[i]) any = 1; }
    if (!any) return 0;
    double f = 1; int sum[4] = { r[0] + r[1], r[1] + r[2], r[2] + r[3], r[3] + r[0] }, len[4] = { w, h, w, h };
    for (int i = 0; i < 4; i++) if (sum[i] > len[i] && sum[i] > 0 && (double)len[i] / sum[i] < f) f = (double)len[i] / sum[i];
    if (f < 1) for (int i = 0; i < 4; i++) r[i] = (int)(r[i] * f);
    return 1;
}
static int rr_max(const int r[4]) { int m = r[0] > r[1] ? r[0] : r[1]; if (r[2] > m) m = r[2]; if (r[3] > m) m = r[3]; return m; }
static float rr_dist(float px, float py, int x0, int y0, int x1, int y1, const int r[4]) {
    float cx = (x0 + x1) / 2.f, cy = (y0 + y1) / 2.f; int k = px < cx ? (py < cy ? 0 : 3) : (py < cy ? 1 : 2); float rad = (float)r[k];
    float qx = fabsf(px - cx) - ((x1 - x0) / 2.f - rad), qy = fabsf(py - cy) - ((y1 - y0) / 2.f - rad);
    float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0, in = qx > qy ? qx : qy; return sqrtf(ox * ox + oy * oy) + (in < 0 ? in : 0) - rad;
}
static int rr_cov(int x, int y, int x0, int y0, int x1, int y1, const int r[4]) { float d = .5f - rr_dist(x + .5f, y + .5f, x0, y0, x1, y1, r); return d >= 1 ? 255 : d <= 0 ? 0 : (int)(d * 255); }
typedef struct { uint32_t *px; int x0, y0, x1, y1; } region;
static int region_save(P *p, region *g, int x0, int y0, int x1, int y1) {
    if (x0 < p->clip[0]) x0 = p->clip[0]; if (y0 < p->clip[1]) y0 = p->clip[1]; if (x1 > p->clip[2]) x1 = p->clip[2]; if (y1 > p->clip[3]) y1 = p->clip[3];
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > p->cv->w) x1 = p->cv->w; if (y1 > p->cv->h) y1 = p->cv->h;
    g->px = 0; g->x0 = x0; g->y0 = y0; g->x1 = x1; g->y1 = y1; if (x0 >= x1 || y0 >= y1) return 0;
    g->px = malloc((size_t)(x1 - x0) * (size_t)(y1 - y0) * 4); if (!g->px) return 0;
    for (int y = y0; y < y1; y++) memcpy(g->px + (size_t)(y - y0) * (x1 - x0), p->cv->px + (size_t)y * p->cv->w + x0, (size_t)(x1 - x0) * 4);
    return 1;
}
static void region_blend(P *p, region *g, int alpha, const int rect[4], const int *r, const uint8_t *mask) {
    if (!g->px) return; int w = g->x1 - g->x0, rm = r ? rr_max(r) : 0;
    for (int y = g->y0; y < g->y1; y++) {
        if (alpha >= 255 && !mask && r && y >= rect[1] + rm && y < rect[3] - rm) continue;
        uint32_t *d = p->cv->px + (size_t)y * p->cv->w + g->x0; const uint32_t *o = g->px + (size_t)(y - g->y0) * w;
        for (int i = 0; i < w; i++) {
            uint32_t n = d[i], a = o[i]; if (n == a) continue; int cov = alpha, x = g->x0 + i;
            if (r && (x < rect[0] + rm || x >= rect[2] - rm)) cov = cov * rr_cov(x, y, rect[0], rect[1], rect[2], rect[3], r) / 255;
            if (mask) cov = cov * mask[(size_t)(y - g->y0) * w + i] / 255;
            if (cov >= 255) continue;
            uint32_t v = 0xff000000u; for (int sh = 0; sh < 24; sh += 8) { int from = (int)((a >> sh) & 255), to = (int)((n >> sh) & 255); v |= (uint32_t)(from + (to - from) * cov / 255) << sh; } d[i] = v;
        }
    }
    free(g->px); g->px = 0;
}
static float mask_len(const char **q, const cstyle *c, int ref) {
    while (**q == ' ') (*q)++; char *e; float v = strtof(*q, &e); if (e == *q) { while (**q && **q != ' ') (*q)++; return -1; }
    if (*e == '%') v = v * ref / 100; else if (!strncmp(e, "em", 2) || !strncmp(e, "rem", 3)) v *= (float)c->font_size / 64; else v *= cs_zoom;
    while (*e && *e != ' ') e++; *q = e; return v;
}
static uint8_t *mask_alpha(P *p, const cstyle *c, const region *g, const int rect[4]) {
    const char *url = cs_extra(p->L->s, c->mask_image), *size = c->mask_size ? cs_extra(p->L->s, c->mask_size) : "";
    if (!p->env || !p->env->draw_image || !p->env->image_dims) return 0;
    int iw = 0, ih = 0; if (!p->env->image_dims(p->env->ctx, url, &iw, &ih) || iw <= 0 || ih <= 0) return 0;
    int bw = rect[2] - rect[0], bh = rect[3] - rect[1], tw = iw, th = ih;
    if (!strncmp(size, "contain", 7) || !strncmp(size, "cover", 5)) { double sx = (double)bw / iw, sy = (double)bh / ih, f = size[2] == 'v' ? (sx > sy ? sx : sy) : (sx < sy ? sx : sy); tw = (int)(iw * f + .5); th = (int)(ih * f + .5); }
    else if (*size) { const char *q = size; float a = mask_len(&q, c, bw), b = mask_len(&q, c, bh); if (a >= 0) { tw = (int)a; th = b >= 0 ? (int)b : (int)((int64_t)tw * ih / iw); } else if (b >= 0) { th = (int)b; tw = (int)((int64_t)th * iw / ih); } }
    if (tw <= 0 || th <= 0 || tw > 8000 || th > 8000) return 0;
    int w = g->x1 - g->x0, h = g->y1 - g->y0; size_t n = (size_t)w * (size_t)h; canvas t = { malloc(n * 4), w, h }; uint32_t *blk = malloc(n * 4); uint8_t *out = malloc(n);
    if (!t.px || !blk || !out) { free(t.px); free(blk); free(out); return 0; }
    int clip[4] = { rect[0] - g->x0, rect[1] - g->y0, rect[2] - g->x0, rect[3] - g->y0 }, dx = rect[0] + (bw - tw) / 2 - g->x0, dy = rect[1] + (bh - th) / 2 - g->y0;
    if (clip[0] < 0) clip[0] = 0; if (clip[1] < 0) clip[1] = 0; if (clip[2] > w) clip[2] = w; if (clip[3] > h) clip[3] = h;
    int c1[4], c2[4]; memcpy(c1, clip, sizeof c1); memcpy(c2, clip, sizeof c2);
    for (size_t i = 0; i < n; i++) t.px[i] = 0xff000000u; p->env->draw_image(p->env->ctx, 0, url, &t, dx, dy, tw, th, c1); memcpy(blk, t.px, n * 4);
    for (size_t i = 0; i < n; i++) t.px[i] = 0xffffffffu; p->env->draw_image(p->env->ctx, 0, url, &t, dx, dy, tw, th, c2);
    for (size_t i = 0; i < n; i++) { int a = 255 - ((int)(t.px[i] >> 8 & 255) - (int)(blk[i] >> 8 & 255)); out[i] = (uint8_t)(a < 0 ? 0 : a > 255 ? 255 : a); }
    free(t.px); free(blk); return out;
}
typedef struct { float x, y, blur, spread; uint32_t color; int inset; } shadow;
static int shadow_parse(const char *s, const cstyle *c, shadow *o) {
    memset(o, 0, sizeof *o); o->color = c->color; float v[4] = { 0, 0, 0, 0 }; int n = 0;
    while (*s && *s != ',') {
        while (*s == ' ' || *s == '\n' || *s == '\t') s++; if (!*s || *s == ',') break;
        const char *b = s; int depth = 0; while (*s && (depth > 0 || (*s != ' ' && *s != ',' && *s != '\n'))) { if (*s == '(') depth++; else if (*s == ')') depth--; s++; }
        size_t len = (size_t)(s - b); char tok[96]; if (len >= sizeof tok) continue; memcpy(tok, b, len); tok[len] = 0;
        char *e; float f = strtof(tok, &e); uint32_t col;
        if (e != tok && (isdigit((unsigned char)tok[0]) || tok[0] == '-' || tok[0] == '.' || tok[0] == '+')) { if (!strncmp(e, "em", 2) || !strncmp(e, "rem", 3)) f *= (float)c->font_size / 64; else f *= cs_zoom; if (!(f > -10000 && f < 10000)) f = 0; if (n < 4) v[n++] = f; }
        else if (!strcmp(tok, "inset")) o->inset = 1; else if (cs_parse_color(tok, &col)) o->color = col;
    }
    o->x = v[0]; o->y = v[1]; o->blur = v[2] < 0 ? 0 : v[2] > 200 ? 200 : v[2]; o->spread = v[3]; return n >= 2;
}
static const char *shadow_next(const char *s) { int d = 0; for (; *s; s++) { if (*s == '(') d++; else if (*s == ')') d--; else if (*s == ',' && d <= 0) return s + 1; } return 0; }
static void box_shadows(P *p, const cstyle *c, int x0, int y0, int x1, int y1, const int r[4]) {
    const char *list[6]; int n = 0; for (const char *s = cs_extra(p->L->s, c->box_shadow); s && n < 6; s = shadow_next(s)) list[n++] = s;
    int rm = rr_max(r);
    while (n-- > 0) {
        shadow sh; if (!shadow_parse(list[n], c, &sh) || sh.inset || !(sh.color >> 24)) continue;
        int sx0 = x0 + (int)floorf(sh.x - sh.spread), sy0 = y0 + (int)floorf(sh.y - sh.spread), sx1 = x1 + (int)ceilf(sh.x + sh.spread), sy1 = y1 + (int)ceilf(sh.y + sh.spread);
        if (sx1 <= sx0 || sy1 <= sy0) continue;
        int rr[4]; for (int i = 0; i < 4; i++) { rr[i] = r[i] ? r[i] + (int)sh.spread : 0; if (rr[i] < 0) rr[i] = 0; }
        int ext = (int)sh.blur / 2 + 1, bx0 = sx0 - ext, by0 = sy0 - ext, bx1 = sx1 + ext, by1 = sy1 + ext;
        if (bx0 < p->clip[0]) bx0 = p->clip[0]; if (by0 < p->clip[1]) by0 = p->clip[1]; if (bx1 > p->clip[2]) bx1 = p->clip[2]; if (by1 > p->clip[3]) by1 = p->clip[3];
        for (int y = by0; y < by1; y++) for (int x = bx0; x < bx1; x++) {
            if (y >= y0 + rm && y < y1 - rm && x >= x0 && x < x1) { x = x1 - 1; continue; }
            float d = rr_dist(x + .5f, y + .5f, sx0, sy0, sx1, sy1, rr), cov = sh.blur > 0 ? .5f - d / sh.blur : .5f - d;
            if (cov <= 0) continue; if (cov > 1) cov = 1;
            int inside = rr_cov(x, y, x0, y0, x1, y1, r); if (inside >= 255) continue;
            plot(p, x + p->sx, y + p->sy, sh.color, (int)(cov * (255 - inside)));
        }
    }
}

static uint32_t dec8(const uint8_t *s, uint32_t n, uint32_t *i) {
    uint32_t c = s[*i]; (*i)++; if (c < 0x80) return c;
    int k = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0; if (!k) return 0xfffd; c &= (uint32_t)(0x3f >> k);
    for (int j = 0; j < k && *i < n; j++) { if ((s[*i] & 0xc0) != 0x80) return 0xfffd; c = (c << 6) | (s[*i] & 0x3f); (*i)++; } return c;
}
static void draw_glyph_run(P *p, const cstyle *c, float x, float base, const char *s, uint32_t n, uint32_t color) {
    float px = (float)c->font_size / 64.0f;
    float sy = base - (float)p->sy; if (sy + px < (float)p->clip[1] || sy - 2 * px > (float)p->clip[3]) return;
    int font = (int)lb_font_for(c); uint32_t i = 0; float skew = c->font_style != FS_NORMAL ? 0.2f : 0.0f; float right = (float)(p->clip[2] + p->sx) + px;
    while (i < n && x < right) {
        uint32_t cp = dec8((const uint8_t *)s, n, &i); float adv = (float)font_advance(font, cp) * px / 2048.0f;
        if (cp == '\t') adv *= 8; else if (cp > ' ' && cp != 0xa0) {
            float fx = floorf(x); glyph_bmp g;
            if (font_render(font, cp, px, x - fx, skew, &g) && g.w > 0) {
                int gx = (int)fx + g.x0, gy = (int)floorf(base + 0.5f) + g.y0;
                gx -= p->sx; gy -= p->sy;
                int x0 = p->clip[0] > gx ? p->clip[0] - gx : 0, y0 = p->clip[1] > gy ? p->clip[1] - gy : 0, x1 = p->clip[2] - gx < g.w ? p->clip[2] - gx : g.w, y1 = p->clip[3] - gy < g.h ? p->clip[3] - gy : g.h, solid = (color >> 24) == 255;
                for (int yy = y0; yy < y1; yy++) {
                    const uint8_t *a = g.a + yy * g.w; uint32_t *d = p->cv->px + (size_t)(gy + yy) * (size_t)p->cv->w + gx;
                    for (int xx = x0; xx < x1; xx++) if (a[xx]) d[xx] = solid && a[xx] == 255 ? color : mix(d[xx], color, a[xx]);
                }
            }
        }
        x += adv + (float)c->letter_spacing / 64.0f; if (cp == ' ') x += (float)c->word_spacing / 64.0f;
    }
}
static void deco_line(P *p, int x0, int y, int x1, int th, int style, uint32_t col) {
    if (style == TDS_DOUBLE) { fill(p, x0, y, x1, y + th, col); fill(p, x0, y + 2 * th, x1, y + 3 * th, col); }
    else if (style == TDS_DOTTED || style == TDS_DASHED) { int on = style == TDS_DOTTED ? th : 3 * th, off = style == TDS_DOTTED ? th : 2 * th; if (on < 2) on = 2; if (off < 2) off = 2;
        for (int x = x0; x < x1; x += on + off) fill(p, x, y, x + on < x1 ? x + on : x1, y + th, col); }
    else if (style == TDS_WAVY) { int a = th + 1; for (int x = x0; x < x1; x++) { int m = (x - x0) % (4 * a), dy = m < 2 * a ? m : 4 * a - m; dy /= 2; fill(p, x, y + dy, x + 1, y + dy + th, col); } }
    else fill(p, x0, y, x1, y + th, col);
}
static void decorations(P *p, const lbox *tb, int *deco, const cstyle **from) {
    *deco = 0; uint32_t id = tb->parent;
    for (int g = 0; id && g < 200; g++) {
        const lbox *b = lb_box(p->L, id); const cstyle *c = cs_style(p->L->s, b->style);
        if (c->text_decoration && !(*deco & c->text_decoration)) { if (!*deco) *from = c; *deco |= c->text_decoration; }
        if (b->type != BT_INLINE && !(b->flags & BF_ANON && b->type == BT_INLINE)) { if (b->type != BT_INLINE) break; }
        id = b->parent;
    }
}
typedef struct { int radial, repeating, n; float angle, pos[16]; uint32_t col[16]; int corner_x, corner_y; } gradspec;
static const char *grad_arg(const char *s, char *out, size_t cap) {
    int depth = 0; size_t n = 0; while (*s == ' ' || *s == '\n' || *s == '\t') s++;
    for (; *s; s++) { if (*s == '(') depth++; else if (*s == ')') { if (!depth) break; depth--; } else if (*s == ',' && !depth) break; if (n + 1 < cap) out[n++] = *s; }
    while (n && (out[n - 1] == ' ' || out[n - 1] == '\n')) n--; out[n] = 0; return *s == ',' ? s + 1 : 0;
}
static int grad_parse(const char *src, float len_px, gradspec *g) {
    memset(g, 0, sizeof *g); g->angle = 180;
    const char *o = strchr(src, '('); if (!o) return 0;
    g->radial = strstr(src, "radial-gradient") != 0 && strstr(src, "radial-gradient") < o; g->repeating = !strncmp(src, "repeating-", 10) || (src[0] == '-' && strstr(src, "repeating-") != 0);
    int legacy = src[0] == '-'; const char *s = o + 1; char arg[200]; int first = 1; float pos[16]; int has[16];
    while (s && g->n < 16) {
        s = grad_arg(s, arg, sizeof arg); if (!*arg) continue;
        if (first) { first = 0;
            if (!strncmp(arg, "to ", 3) || (legacy && (!strncmp(arg, "top", 3) || !strncmp(arg, "bottom", 6) || !strncmp(arg, "left", 4) || !strncmp(arg, "right", 5)))) {
                int up = !!strstr(arg, "top"), dn = !!strstr(arg, "bottom"), le = !!strstr(arg, "left"), ri = !!strstr(arg, "right");
                if (legacy) { int t = up; up = dn; dn = t; t = le; le = ri; ri = t; }
                g->corner_x = ri - le; g->corner_y = dn - up;
                g->angle = up ? 0 : dn ? 180 : le ? 270 : 90; continue; }
            char *e; float v = strtof(arg, &e);
            if (e != arg && (!strncmp(e, "deg", 3) || !strncmp(e, "turn", 4) || !strncmp(e, "rad", 3) || !strncmp(e, "grad", 4))) { g->angle = *e == 't' ? v * 360 : *e == 'r' ? v * 57.29578f : *e == 'g' ? v * .9f : v; if (legacy) g->angle = 90 - g->angle; continue; }
            if (g->radial && (strstr(arg, "circle") || strstr(arg, "ellipse") || !strncmp(arg, "at ", 3) || strstr(arg, "closest") || strstr(arg, "farthest"))) continue;
        }
        char *q = arg; if (strchr(q, '(')) q = strrchr(q, ')') + 1; else { while (*q && *q != ' ') q++; }
        char save = *q; *q = 0; uint32_t c = 0; int ok = !strcmp(arg, "transparent") ? (c = 0, 1) : (int)cs_parse_color(arg, &c); *q = save; if (!ok) continue;
        int np = 0;
        while (np < 2 && g->n < 16) {
            while (*q == ' ') q++; char *e; float v = strtof(q, &e); if (e == q) break;
            float p = *e == '%' ? v / 100 : len_px > 0 ? v / len_px : 0; while (*e && *e != ' ') e++; q = e;
            g->col[g->n] = c; pos[g->n] = p; has[g->n] = 1; g->n++; np++;
        }
        if (!np) { g->col[g->n] = c; has[g->n] = 0; g->n++; }
    }
    if (!g->n) return 0;
    if (g->n == 1) { g->col[1] = g->col[0]; has[1] = 0; g->n = 2; }
    if (!has[0]) { pos[0] = 0; has[0] = 1; } if (!has[g->n - 1]) { pos[g->n - 1] = 1; has[g->n - 1] = 1; }
    for (int i = 1; i < g->n; i++) { if (has[i] && pos[i] < pos[i - 1]) pos[i] = pos[i - 1];
        if (!has[i]) { int j = i; while (!has[j]) j++; if (pos[j] < pos[i - 1]) pos[j] = pos[i - 1]; float st = (pos[j] - pos[i - 1]) / (j - i + 1); for (int k = i; k < j; k++) { pos[k] = pos[k - 1] + st; has[k] = 1; } } }
    memcpy(g->pos, pos, sizeof pos); return 1;
}
static uint32_t grad_at(const gradspec *g, float t) {
    if (g->repeating) { float a = g->pos[0], l = g->pos[g->n - 1] - a; if (l > 1e-4f) { t = a + fmodf(t - a, l); if (t < a) t += l; } }
    if (!(t > g->pos[0])) return g->col[0];
    for (int i = 1; i < g->n; i++) if (t <= g->pos[i]) {
        float f = g->pos[i] > g->pos[i - 1] ? (t - g->pos[i - 1]) / (g->pos[i] - g->pos[i - 1]) : 1; uint32_t x = g->col[i - 1], y = g->col[i];
        float ax = (float)(x >> 24), ay = (float)(y >> 24), a = ax + (ay - ax) * f; if (a <= 0) return 0;
        uint32_t r = (uint32_t)(a + .5f) << 24;
        for (int sh = 0; sh < 24; sh += 8) { float v = (((x >> sh) & 255) * ax * (1 - f) + ((y >> sh) & 255) * ay * f) / a; r |= (uint32_t)(v > 255 ? 255 : v + .5f) << sh; }
        return r;
    }
    return g->col[g->n - 1];
}
static void grad_tile(P *p, const gradspec *g, int ox, int oy, int tw, int th) {
    int x0 = ox - p->sx, y0 = oy - p->sy, x1 = x0 + tw, y1 = y0 + th;
    if (x0 < p->clip[0]) x0 = p->clip[0]; if (y0 < p->clip[1]) y0 = p->clip[1]; if (x1 > p->clip[2]) x1 = p->clip[2]; if (y1 > p->clip[3]) y1 = p->clip[3];
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > p->cv->w) x1 = p->cv->w; if (y1 > p->cv->h) y1 = p->cv->h;
    if (x0 >= x1 || y0 >= y1) return;
    float ang = g->angle; if (g->corner_x && g->corner_y) { float c = atan2f((float)th, (float)tw) * 57.29578f; ang = g->corner_x > 0 ? (g->corner_y > 0 ? 180 - c : c) : (g->corner_y > 0 ? 180 + c : 360 - c); }
    float rad = ang * 3.14159265f / 180, dx = sinf(rad), dy = -cosf(rad), len = fabsf(tw * dx) + fabsf(th * dy); if (len < 1) len = 1;
    float cx = ox - p->sx + tw / 2.f, cy = oy - p->sy + th / 2.f, rx = tw * .70710678f, ry = th * .70710678f; if (rx < 1) rx = 1; if (ry < 1) ry = 1;
    int horiz = !g->radial && fabsf(dy) < 1e-4f, vert = !g->radial && fabsf(dx) < 1e-4f; uint32_t line = 0;
    for (int y = y0; y < y1; y++) {
        uint32_t *d = &p->cv->px[(size_t)y * p->cv->w + x0]; float py = y + .5f - cy;
        if (vert) line = grad_at(g, .5f + py * dy / len);
        for (int x = x0; x < x1; x++, d++) {
            uint32_t c;
            if (vert) c = line; else { float px = x + .5f - cx; c = grad_at(g, g->radial ? sqrtf(px * px / (rx * rx) + py * py / (ry * ry)) : horiz ? .5f + px * dx / len : .5f + (px * dx + py * dy) / len); }
            uint32_t a = c >> 24; if (a == 255) *d = c; else if (a) {
                uint32_t o = *d, r = 0xff000000u; for (int sh = 0; sh < 24; sh += 8) r |= ((((c >> sh) & 255) * a + ((o >> sh) & 255) * (255 - a) + 127) / 255) << sh; *d = r; }
        }
    }
}
static void bg_picture(P *p, const cstyle *c, const lbox *b, lu X, lu Y, lu W, lu H) {
    if (!c->bg_image) return;
    const char *url = cs_extra(p->L->s, c->bg_image); int iw = 0, ih = 0;
    int grad = strstr(url, "gradient(") != 0 && strncmp(url, "data:", 5) != 0;
    int bx0 = pxr(X + b->bl), by0 = pxr(Y + b->bt), bx1 = pxr(X + W - b->br), by1 = pxr(Y + H - b->bb); int pw = bx1 - bx0, ph = by1 - by0;
    if (pw <= 0 || ph <= 0) return;
    if (!grad && (!p->env || !p->env->image_dims || !p->env->draw_image_region || !p->env->image_dims(p->env->ctx, url, &iw, &ih) || iw <= 0 || ih <= 0)) return;
    int vw = (int)(p->L->vw / 64), vh = (int)(p->L->vh / 64), aw = c->bg_attach ? vw : pw, ah = c->bg_attach ? vh : ph;
    int tw = grad ? aw : iw, th = grad ? ah : ih;
    if (c->bg_size && !grad) { double sx = (double)aw / iw, sy = (double)ah / ih, s = c->bg_size == 1 ? (sx > sy ? sx : sy) : (sx < sy ? sx : sy); tw = (int)(iw * s + .5); th = (int)(ih * s + .5); }
    else if (!c->bg_size && (c->bg_w.t != LT_AUTO || c->bg_h.t != LT_AUTO)) {
        int w = c->bg_w.t == LT_AUTO ? -1 : c->bg_w.t == LT_PCT ? (int)((int64_t)aw * c->bg_w.v / 6400) : c->bg_w.v / 64;
        int h = c->bg_h.t == LT_AUTO ? -1 : c->bg_h.t == LT_PCT ? (int)((int64_t)ah * c->bg_h.v / 6400) : c->bg_h.v / 64;
        if (w >= 0 && h >= 0) tw = w, th = h; else if (w >= 0) { tw = w; th = grad ? ah : (int)((int64_t)w * ih / iw); } else { th = h; tw = grad ? aw : (int)((int64_t)h * iw / ih); }
    }
    if (tw <= 0 || th <= 0) return; if (tw > 16000) tw = 16000; if (th > 16000) th = 16000;
    gradspec g; if (grad && !grad_parse(url, (float)th, &g)) return;
    int ox = c->bg_x.t == LT_PCT ? (int)((int64_t)(aw - tw) * c->bg_x.v / 6400) : c->bg_x.v / 64, oy = c->bg_y.t == LT_PCT ? (int)((int64_t)(ah - th) * c->bg_y.v / 6400) : c->bg_y.v / 64;
    int sv[4]; memcpy(sv, p->clip, sizeof sv);
    if (bx0 - p->sx > p->clip[0]) p->clip[0] = bx0 - p->sx; if (by0 - p->sy > p->clip[1]) p->clip[1] = by0 - p->sy; if (bx1 - p->sx < p->clip[2]) p->clip[2] = bx1 - p->sx; if (by1 - p->sy < p->clip[3]) p->clip[3] = by1 - p->sy;
    int rx = c->bg_repeat == BGR_REPEAT || c->bg_repeat == BGR_REPEAT_X, ry = c->bg_repeat == BGR_REPEAT || c->bg_repeat == BGR_REPEAT_Y;
    if (c->bg_attach) { p->L->view_fixed = 1; ox = p->sx + ox - bx0; oy = p->sy + oy - by0; }
    int startx = bx0 + ox, starty = by0 + oy; if (rx) startx = bx0 + (((ox % tw) - tw) % tw); if (ry) starty = by0 + (((oy % th) - th) % th);
    int tiles = 0;
    for (int yy = starty; yy < by1 + (ry ? 0 : 1) && tiles < 20000; yy += th) {
        for (int xx = startx; xx < bx1 + (rx ? 0 : 1) && tiles < 20000; xx += tw) {
            tiles++; int cl[4] = { p->clip[0], p->clip[1], p->clip[2], p->clip[3] };
            if (xx - p->sx >= cl[2] || yy - p->sy >= cl[3] || xx - p->sx + tw <= cl[0] || yy - p->sy + th <= cl[1]) { if (!rx) break; continue; }
            if (grad) grad_tile(p, &g, xx, yy, tw, th);
            else if (tw == iw && th == ih) p->env->draw_image_region(p->env->ctx, url, p->cv, xx - p->sx, yy - p->sy, cl);
            else if (p->env->draw_image) p->env->draw_image(p->env->ctx, 0, url, p->cv, xx - p->sx, yy - p->sy, tw, th, cl);
            if (!rx) break;
        }
        if (!ry) break;
    }
    memcpy(p->clip, sv, sizeof sv);
}
static void box_deco(P *p, const cstyle *c, const lbox *b, lu X, lu Y, lu W, lu H) {
    int x0 = pxr(X) - p->sx, y0 = pxr(Y) - p->sy, x1 = pxr(X + W) - p->sx, y1 = pxr(Y + H) - p->sy, r[4] = { 0, 0, 0, 0 };
    if (!c->box_shadow && !(c->outline_w > 0) && (y1 <= p->clip[1] || y0 >= p->clip[3] || x1 <= p->clip[0] || x0 >= p->clip[2])) return;
    int round = x1 > x0 && y1 > y0 && radii_of(c, x1 - x0, y1 - y0, r);
    if (c->box_shadow) box_shadows(p, c, x0, y0, x1, y1, r);
    region g = { 0, 0, 0, 0, 0 }; if (round && ((c->bg_color >> 24) || c->bg_image)) region_save(p, &g, x0, y0, x1, y1);
    if (c->bg_color >> 24) {
        lu in[4] = { 0, 0, 0, 0 };
        if (c->bg_clip) { in[0] = b->bt; in[1] = b->br; in[2] = b->bb; in[3] = b->bl; }
        if (c->bg_clip == 2) for (int i = 0; i < 4; i++) if (c->padding[i].t == LT_PX) in[i] += c->padding[i].v;
        fill_lu(p, X + in[3], Y + in[0], W - in[1] - in[3], H - in[0] - in[2], c->bg_color);
    }
    bg_picture(p, c, b, X, Y, W, H);
    if (round) {
        int rect[4] = { x0, y0, x1, y1 }; region_blend(p, &g, 255, rect, r, 0);
        lu wl[4] = { b->bt, b->br, b->bb, b->bl }; int w[4], any = 0;
        for (int i = 0; i < 4; i++) { w[i] = wl[i] <= 0 || b->bs[i] == B_NONE || b->bs[i] == B_HIDDEN ? 0 : wl[i] < 64 ? 1 : (int)(wl[i] / 64); any |= w[i]; }
        if (any) {
            int ri[4] = { r[0] - (w[0] > w[3] ? w[0] : w[3]), r[1] - (w[0] > w[1] ? w[0] : w[1]), r[2] - (w[2] > w[1] ? w[2] : w[1]), r[3] - (w[2] > w[3] ? w[2] : w[3]) };
            for (int i = 0; i < 4; i++) if (ri[i] < 0) ri[i] = 0;
            int rm = rr_max(r), ys = y0 < p->clip[1] ? p->clip[1] : y0, ye = y1 > p->clip[3] ? p->clip[3] : y1;
            for (int y = ys; y < ye; y++) for (int x = x0; x < x1; x++) {
                if (y >= y0 + rm && y < y1 - rm && x >= x0 + w[3] && x < x1 - w[1]) { x = x1 - w[1] - 1; continue; }
                int cov = rr_cov(x, y, x0, y0, x1, y1, r) - rr_cov(x, y, x0 + w[3], y0 + w[0], x1 - w[1], y1 - w[2], ri); if (cov <= 0) continue;
                int side = side_owner(x, y, x0, y0, x1, y1, w[0], w[1], w[2], w[3]);
                if (side < 0) { int m = y - y0; side = 0; if (x1 - 1 - x < m) m = x1 - 1 - x, side = 1; if (y1 - 1 - y < m) m = y1 - 1 - y, side = 2; if (x - x0 < m) side = 3; }
                if (w[side]) plot(p, x + p->sx, y + p->sy, b->bc[side], cov);
            }
        }
    } else draw_borders(p, X, Y, W, H, b);
    if (c->outline_w > 0 && c->outline_style != B_NONE) {
        int t = c->outline_w < 64 ? 1 : (int)(c->outline_w / 64), o = pxr(c->outline_offset); int X0 = pxr(X) - o, Y0 = pxr(Y) - o, X1 = pxr(X + W) + o, Y1 = pxr(Y + H) + o; uint32_t oc = c->outline_c;
        fill(p, X0 - t, Y0 - t, X1 + t, Y0, oc); fill(p, X0 - t, Y1, X1 + t, Y1 + t, oc); fill(p, X0 - t, Y0, X0, Y1, oc); fill(p, X1, Y0, X1 + t, Y1, oc);
    }
}
static void paint_frags(P *p, uint32_t id, lu cx, lu cy) {
    layout *L = p->L; lbox *b = lb_box(L, id);
    for (uint32_t i = 0; i < b->frag_n; i++) {
        lfrag *f = vec_at(&L->frags, sizeof(lfrag), b->frag_first + i); lbox *fb = lb_box(L, f->box); const cstyle *c = cs_style(L->s, fb->style);
        if (f->kind == FR_BOX) {
            if (c->visibility != VIS_VISIBLE) continue;
            lbox tmp = *fb; tmp.bt = (f->flags & 1) ? fb->bt : 0; tmp.bl = (f->flags & 1) ? fb->bl : 0; tmp.br = (f->flags & 2) ? fb->br : 0; tmp.bb = fb->bb;
            lu x = cx + f->x, y = cy + f->y, w = f->w, h = f->h;
            if (w > 0) box_deco(p, c, &tmp, x, y, w, h);
        }
    }
    for (uint32_t i = 0; i < b->frag_n; i++) {
        lfrag *f = vec_at(&L->frags, sizeof(lfrag), b->frag_first + i); lbox *fb = lb_box(L, f->box); const cstyle *c = cs_style(L->s, fb->style);
        if (f->kind == FR_TEXT && f->style) { c = cs_style(L->s, f->style); if ((c->bg_color >> 24) && f->w > 0) fill_lu(p, cx + f->x, cy + f->y, f->w, f->h, c->bg_color); }
        if (c->visibility != VIS_VISIBLE) continue;
        if (f->kind == FR_TEXT) { uint32_t from, to;
            if (p->env && p->env->text_selection && f->len && p->env->text_selection(p->env->ctx, b->frag_first + i, &from, &to) && from < to && to <= f->len) {
                const char *tt = (const char *)L->text.data + f->off; lu xa = lb_text_width(c, tt, from), xb = to == f->len ? f->w : lb_text_width(c, tt, to);
                fill_lu(p, cx + f->x + xa, cy + f->y, xb - xa, f->h, 0xffb4d5fe); } }
        if (f->kind == FR_TEXT) {
            const char *t = (const char *)L->text.data + f->off; float x = (float)(cx + f->x) / 64.0f, base = (float)(cy + f->base) / 64.0f;
            uint32_t len = f->len;
            if (len) {
                const cstyle *bc = cs_style(L->s, b->style);
                if (bc->ellipsis && bc->overflow != OV_VISIBLE) {
                    lu dots = lb_text_width(c, "\xe2\x80\xa6", 3);
                    if (f->x + f->w > b->w) {
                        if (f->x > b->w - dots) continue;
                        while (len && lb_text_width(c, t, len) > b->w - f->x - dots) { len--; while (len && (t[len] & 0xc0) == 0x80) len--; }
                        draw_glyph_run(p, c, x + (float)lb_text_width(c, t, len) / 64.0f, base, "\xe2\x80\xa6", 3, c->color);
                    }
                }
                shadow sh;
                if (c->text_shadow && shadow_parse(cs_extra(L->s, c->text_shadow), c, &sh) && (sh.color >> 24)) draw_glyph_run(p, c, x + sh.x, base + sh.y, t, len, sh.blur > 1 ? (sh.color & 0xffffffu) | ((sh.color >> 24) / 2) << 24 : sh.color);
                draw_glyph_run(p, c, x, base, t, len, c->color);
            }
            int deco; const cstyle *from = c; decorations(p, fb, &deco, &from); if (f->style && c->text_decoration) { deco |= c->text_decoration; from = c; }
            if (deco && f->w > 0) {
                int th = from->deco_thick > 0 ? pxr(from->deco_thick) : (int)(c->font_size / 64 / 14); if (th < 1) th = 1;
                int X0 = pxr(cx + f->x), X1 = pxr(cx + f->x + f->w), by = pxr(cy + f->base); uint32_t dc = from->deco_color ? from->deco_color : from->color; int st = from->deco_style;
                if (deco & TD_UNDERLINE) deco_line(p, X0, by + th + (th > 1 ? 0 : 1) + pxr(c->ul_offset), X1, th, st, dc);
                if (deco & TD_OVERLINE) deco_line(p, X0, pxr(cy + f->y), X1, th, st, dc);
                if (deco & TD_LINE_THROUGH) { int yy = by - (int)(font_xheight((int)lb_font_for(c)) * (c->font_size / 64) / 2048) / 2 - th / 2; deco_line(p, X0, yy, X1, th, st, dc); }
            }
        }
    }
}

static void paint_marker(P *p, lbox *m, lu ox, lu oy, lu w, lu h) {
    const cstyle *c = cs_style(p->L->s, m->style); if (c->visibility != VIS_VISIBLE) return;
    int fs = (int)(c->font_size / 64); lu asc = lb_font_asc(c);
    if (m->text_len == 0) {
        float d = (float)fs * 0.33f; if (d < 3) d = 3; float cx = (float)(ox + w) / 64.0f - (float)fs * 0.55f - d / 2, cy = (float)(oy + asc) / 64.0f - (float)fs * 0.35f;
        if (m->aux == LS_SQUARE) { int x0 = (int)floorf(cx - d / 2 + 0.5f), y0 = (int)floorf(cy - d / 2 + 0.5f); int sz = (int)(d + 0.5f); fill(p, x0, y0, x0 + sz, y0 + sz, c->color); return; }
        int ix0 = (int)floorf(cx - d / 2 - 1), ix1 = (int)ceilf(cx + d / 2 + 1), iy0 = (int)floorf(cy - d / 2 - 1), iy1 = (int)ceilf(cy + d / 2 + 1);
        for (int y = iy0; y <= iy1; y++) for (int x = ix0; x <= ix1; x++) {
            float dx = (float)x + 0.5f - cx, dy = (float)y + 0.5f - cy, r = sqrtf(dx * dx + dy * dy), rad = d / 2; float cov;
            if (m->aux == LS_CIRCLE) { float e = fabsf(r - (rad - 0.5f)); cov = 1.0f - (e - 0.5f); if (cov > 1) cov = 1; if (cov < 0) cov = 0; }
            else { cov = rad + 0.5f - r; if (cov > 1) cov = 1; if (cov < 0) cov = 0; }
            if (cov > 0) plot(p, x, y, c->color, (int)(cov * 255));
        }
        return;
    }
    const char *t = lb_text(p->L, m); float base = (float)(oy + asc) / 64.0f; float x = (float)ox / 64.0f;
    lu tw = lb_text_width(c, t, m->text_len); (void)tw; draw_glyph_run(p, c, x, base, t, m->text_len, c->color); (void)h;
}

static void rect_frame(P *p, int x0, int y0, int x1, int y1, uint32_t c) { fill(p, x0, y0, x1, y0 + 1, c); fill(p, x0, y1 - 1, x1, y1, c); fill(p, x0, y0, x0 + 1, y1, c); fill(p, x1 - 1, y0, x1, y1, c); }
static const char *text_of(layout *L, uint32_t el, int *len) {
    uint32_t t = dom_first_child(L->d, el); static char buf[16384]; buf[0] = 0; size_t n = 0;
    for (; t && n < sizeof buf - 1; t = dom_next_sibling(L->d, t)) if (dom_node_kind(L->d, t) == DOM_TEXT) { const char *s = dom_node_text(L->d, t); size_t m = strlen(s); if (m + n > sizeof buf - 1) m = sizeof buf - 1 - n; memcpy(buf + n, s, m); n += m; }
    buf[n] = 0; *len = (int)n; return buf;
}
const char *rd_wrap_line(const cstyle *c, const char *s, lu width, const char **end) {
    const char *e = s, *brk = 0; lu w = 0;
    while (*e && *e != '\n') {
        const char *n = e + 1; while (((unsigned char)*n & 0xc0) == 0x80) n++;
        lu cw = lb_text_width(c, e, (uint32_t)(n - e)); if (w + cw > width && e > s && *e != ' ') break;
        w += cw; if (*e == ' ') brk = n; e = n;
    }
    if (*e && *e != '\n' && brk) e = brk;
    *end = e;
    return *e == '\n' ? e + 1 : *e ? e : 0;
}
uint32_t rd_offset_at(const cstyle *c, const char *s, uint32_t n, int x) {
    uint32_t i = 0; lu w = 0;
    while (i < n) { uint32_t j = i + 1; while (j < n && ((unsigned char)s[j] & 0xc0) == 0x80) j++; lu cw = lb_text_width(c, s + i, j - i); if (pxr(w + cw / 2) >= x) break; w += cw; i = j; }
    return i;
}
static void field_view(const cstyle *c, const char *val, int multi, lu width, int height, int focused, uint32_t caret, int *first, int *hscroll) {
    *first = *hscroll = 0; if (!focused) return;
    if (multi) { int lh = (int)(lb_line_height(c) / 64), fit = lh > 0 ? height / lh : 1; if (fit < 1) fit = 1;
        int line = 0, at = 0; for (const char *s = val; s && line < 20000; line++) { const char *e, *nx = rd_wrap_line(c, s, width, &e); if (caret >= (uint32_t)(s - val) && (!nx || caret < (uint32_t)(nx - val))) { at = line; break; } s = nx; }
        if (at >= fit) *first = at - fit + 1;
    } else { int cx = pxr(lb_text_width(c, val, caret)), w = pxr(width) - 2; if (cx > w) *hscroll = cx - w; }
}
uint32_t rd_field_offset(const cstyle *c, const char *val, int multi, lu width, int height, int focused, uint32_t caret, int dx, int dy) {
    uint32_t len = (uint32_t)strlen(val); int first, hs; field_view(c, val, multi, width, height, focused, caret, &first, &hs);
    if (!multi) return rd_offset_at(c, val, len, dx + hs);
    int lh = (int)(lb_line_height(c) / 64); if (lh < 1) lh = 1; int want = first + (dy < 0 ? -1 : dy / lh); if (want < 0) want = 0;
    const char *s = val; for (int line = 0; line < 20000; line++) { const char *e, *nx = rd_wrap_line(c, s, width, &e); if (line == want || !nx) return (uint32_t)(s - val) + rd_offset_at(c, s, (uint32_t)(e - s), !nx && line < want ? 0x7fffff : dx); s = nx; }
    return len;
}
uint32_t rd_field_line_move(const cstyle *c, const char *val, lu width, uint32_t caret, int dir) {
    const char *prev = 0, *prev_end = 0, *s = val;
    for (int line = 0; s && line < 20000; line++) {
        const char *e, *nx = rd_wrap_line(c, s, width, &e);
        if (caret >= (uint32_t)(s - val) && (!nx || caret < (uint32_t)(nx - val))) {
            if (dir == -2) return (uint32_t)(s - val);
            if (dir == 2) return (uint32_t)(e - val) - (e > s && e[-1] == ' ' && nx && *e != '\n');
            int x = pxr(lb_text_width(c, s, caret - (uint32_t)(s - val)));
            if (dir < 0) return prev ? (uint32_t)(prev - val) + rd_offset_at(c, prev, (uint32_t)(prev_end - prev), x) : 0;
            if (!nx) return (uint32_t)strlen(val);
            const char *e2; rd_wrap_line(c, nx, width, &e2); return (uint32_t)(nx - val) + rd_offset_at(c, nx, (uint32_t)(e2 - nx), x);
        }
        prev = s; prev_end = e; s = nx;
    }
    return caret;
}
static void paint_field(P *p, const cstyle *c, const char *val, int pw, int multi, int x0, int y0, int y1, lu width, int focused, uint32_t caret, uint32_t anchor) {
    char stars[512];
    if (pw) {
        size_t n = 0; uint32_t cc = 0, ca = 0; for (size_t i = 0; val[i] && n < sizeof stars - 1; i++) if (((unsigned char)val[i] & 0xc0) != 0x80) { if (i < caret) cc++; if (i < anchor) ca++; stars[n++] = '*'; }
        stars[n] = 0; val = stars; caret = cc; anchor = ca;
    }
    uint32_t len = (uint32_t)strlen(val); if (caret > len) caret = len; if (anchor > len) anchor = len;
    uint32_t a = caret < anchor ? caret : anchor, b = caret < anchor ? anchor : caret;
    float asc = (float)lb_font_asc(c) / 64.0f; int lh = multi ? (int)(lb_line_height(c) / 64) : y1 - y0; if (lh < 1) lh = 1;
    int sh = multi ? lh : (int)((lb_font_asc(c) + lb_font_desc(c)) / 64);
    int fit = multi ? (y1 - y0) / lh : 1, first, hscroll; if (fit < 1) fit = 1;
    field_view(c, val, multi, width, y1 - y0, focused, caret, &first, &hscroll);
    int line = 0; const char *s = val;
    while (s && line < 20000 && line - first < fit) {
        const char *e, *nx = multi ? rd_wrap_line(c, s, width, &e) : (e = val + len, (const char *)0);
        uint32_t ls = (uint32_t)(s - val), le = (uint32_t)(e - val);
        if (line >= first) {
            int y = y0 + (line - first) * lh; float x = (float)(x0 - hscroll);
            if (focused && a < b && b > ls && a <= le) { uint32_t from = a > ls ? a : ls, to = b < le ? b : le; int sx0 = (int)x + pxr(lb_text_width(c, s, from - ls)), sx1 = (int)x + pxr(lb_text_width(c, s, to - ls)); if (b > le && multi) sx1 += 4; fill(p, sx0, y, sx1, y + sh, 0xffb4d5fe); }
            uint32_t n = le - ls; if (n && s[n - 1] == '\r') n--; if (n) draw_glyph_run(p, c, x, (float)y + asc, s, n, c->color);
            if (focused && caret >= ls && (!nx || caret < (uint32_t)(nx - val))) { int cx = (int)x + pxr(lb_text_width(c, s, (caret < le ? caret : le) - ls)); fill(p, cx, y, cx + 1, y + sh, c->color | 0xff000000u); }
        }
        line++; s = nx;
    }
}
static double num_attr(const dom_document *d, uint32_t el, const char *name, double def) {
    const char *s = dom_get_attribute((dom_document *)d, el, name); if (!s) return def;
    char *end; double v = strtod(s, &end); return end == s || v != v ? def : v;
}
static void bar(P *p, int x0, int y0, int x1, int y1, double at, double part, uint32_t colour) {
    fill(p, x0, y0, x1, y1, 0xffe4e4e7);
    if (at < 0) at = 0; if (part > 1) part = 1; if (part > at) fill(p, x0 + (int)(at * (x1 - x0)), y0, x0 + (int)(part * (x1 - x0) + 0.5), y1, colour);
}
static void dot(P *p, double cx, double cy, double r, uint32_t colour) {
    for (int yy = (int)(cy - r) - 1; yy <= (int)(cy + r) + 1; yy++) for (int xx = (int)(cx - r) - 1; xx <= (int)(cx + r) + 1; xx++) {
        double dx = xx + 0.5 - cx, dy = yy + 0.5 - cy, cov = r - sqrt(dx * dx + dy * dy) + 0.5;
        if (cov > 0) plot(p, xx, yy, colour, (int)((cov > 1 ? 1 : cov) * 255));
    }
}
static void paint_replaced(P *p, lbox *b, lu X, lu Y) {
    layout *L = p->L; const cstyle *c = cs_style(L->s, b->style); int x0 = pxr(X), y0 = pxr(Y), x1 = pxr(X + b->w), y1 = pxr(Y + b->h);
    uint32_t el = b->node; dom_document *d = L->d; const char *val;
    switch (b->rk) {
    case RK_IMG: case RK_INPUT_IMAGE: {
        char srcbuf[1024]; const char *url = dom_node_atom((dom_document *)d, el) == T_img ? lb_img_src((dom_document *)d, el, (int)(p->L->vw / 64), (int)(p->L->vh / 64), srcbuf, sizeof srcbuf) : dom_attr_a(d, el, dom_a_atom[A_src]); if (!url) url = dom_attr_a(d, el, dom_a_atom[A_data]);
        { const char *nm = dom_node_name(d, el); if (nm && !strcmp(nm, "svg")) url = "x-svg:"; }
        int ok = 0; if (p->env && p->env->draw_image && url && *url) { int clip[4] = { p->clip[0], p->clip[1], p->clip[2], p->clip[3] }; int dx = x0 - p->sx, dy = y0 - p->sy, dw = x1 - x0, dh = y1 - y0;
            int placed = c->obj_x.t != LT_PCT || c->obj_y.t != LT_PCT || c->obj_x.v != 50 * 64 || c->obj_y.v != 50 * 64 || c->obj_x.add || c->obj_y.add;
            if ((c->object_fit || placed) && b->iw > 0 && b->ih > 0 && dw > 0 && dh > 0) {
                double sx = (double)dw / b->iw, sy = (double)dh / b->ih, s = c->object_fit == OF_COVER ? (sx > sy ? sx : sy) : c->object_fit == OF_NONE ? 1 : sx < sy ? sx : sy;
                if (c->object_fit == OF_SCALE_DOWN && s > 1) s = 1;
                if (clip[0] < dx) clip[0] = dx; if (clip[1] < dy) clip[1] = dy; if (clip[2] > dx + dw) clip[2] = dx + dw; if (clip[3] > dy + dh) clip[3] = dy + dh;
                int w = c->object_fit ? (int)(b->iw * s + 0.5) : dw, h = c->object_fit ? (int)(b->ih * s + 0.5) : dh;
                dx += pxr(lb_resolve_len(&c->obj_x, (dw - w) * 64, 0)); dy += pxr(lb_resolve_len(&c->obj_y, (dh - h) * 64, 0)); dw = w; dh = h;
            }
            if (dw > 0 && dh > 0) ok = p->env->draw_image(p->env->ctx, el, url, p->cv, dx, dy, dw, dh, clip); }
        if (!ok && (x1 - x0 > 2) && (y1 - y0 > 2)) {
            rect_frame(p, x0, y0, x1, y1, 0xffc0c0c0);
            if (b->text_len) { draw_glyph_run(p, c, (float)x0 + 2, (float)y0 + (float)lb_font_asc(c) / 64.0f + 1, lb_text(L, b), b->text_len, c->color); }
        }
        break; }
    case RK_INPUT_TEXT: case RK_ISINDEX: case RK_TEXTAREA: {
        val = p->env && p->env->control_value ? p->env->control_value(p->env->ctx, el) : 0;
        int n = 0; const char *tv = b->rk == RK_TEXTAREA ? text_of(L, el, &n) : dom_attr_a(d, el, dom_a_atom[A_value]); if (!val) val = tv;
        const char *tp = dom_attr_a(d, el, dom_a_atom[A_type]); int pw = tp && (tp[0] == 'p' || tp[0] == 'P') && b->rk == RK_INPUT_TEXT;
        if (b->rk == RK_INPUT_TEXT && tp && (tp[0] == 'f' || tp[0] == 'F')) {
            const char *fnm = p->env && p->env->file_name ? p->env->file_name(p->env->ctx, el) : 0, *lab = "Choose file";
            int bw = pxr(lb_text_width(c, lab, (uint32_t)strlen(lab))) + 14; fill(p, x0, y0, x0 + bw, y1, 0xffefefef); rect_frame(p, x0, y0, x0 + bw, y1, 0xff767676);
            draw_glyph_run(p, c, (float)x0 + 7, (float)y0 + (float)lb_font_asc(c) / 64.0f, lab, (uint32_t)strlen(lab), 0xff000000);
            if (!fnm) fnm = "No file"; draw_glyph_run(p, c, (float)(x0 + bw + 6), (float)y0 + (float)lb_font_asc(c) / 64.0f, fnm, (uint32_t)strlen(fnm), c->color); break; }
        uint32_t caret = 0, anchor = 0; int focused = p->env && p->env->control_caret && p->env->control_caret(p->env->ctx, el, &caret, &anchor);
        if (!val) val = "";
        const char *hint = *val ? 0 : dom_get_attribute((dom_document *)d, el, "placeholder");
        if (hint && *hint) {
            int sv[4] = { p->clip[0], p->clip[1], p->clip[2], p->clip[3] }; if (x0 - p->sx > p->clip[0]) p->clip[0] = x0 - p->sx; if (x1 - p->sx < p->clip[2]) p->clip[2] = x1 - p->sx;
            draw_glyph_run(p, c, (float)x0 + 1, (float)y0 + (float)lb_font_asc(c) / 64.0f, hint, (uint32_t)strcspn(hint, "\r\n"), 0xff767676);
            memcpy(p->clip, sv, sizeof sv); }
        if (*val || focused) {
            int sv[4] = { p->clip[0], p->clip[1], p->clip[2], p->clip[3] }; if (x0 - p->sx > p->clip[0]) p->clip[0] = x0 - p->sx; if (x1 - p->sx + 1 < p->clip[2]) p->clip[2] = x1 - p->sx + 1;
            if (b->rk == RK_TEXTAREA) { if (y0 - p->sy > p->clip[1]) p->clip[1] = y0 - p->sy; if (y1 - p->sy < p->clip[3]) p->clip[3] = y1 - p->sy; }
            paint_field(p, c, val, pw, b->rk == RK_TEXTAREA, x0, y0, y1, b->w, focused, caret, anchor);
            memcpy(p->clip, sv, sizeof sv); }
        break; }
    case RK_PROGRESS: case RK_METER: {
        int h = y1 - y0, m = h > 8 ? h / 4 : 0;
        if (b->rk == RK_PROGRESS) {
            double max = num_attr(d, el, "max", 1); if (max <= 0) max = 1;
            if (!dom_get_attribute((dom_document *)d, el, "value")) bar(p, x0, y0 + m, x1, y1 - m, 0.35, 0.65, 0xff1a73e8);
            else bar(p, x0, y0 + m, x1, y1 - m, 0, num_attr(d, el, "value", 0) / max, 0xff1a73e8);
        } else {
            double lo = num_attr(d, el, "min", 0), hi = num_attr(d, el, "max", 1); if (hi < lo) hi = lo;
            double low = num_attr(d, el, "low", lo), high = num_attr(d, el, "high", hi), best = num_attr(d, el, "optimum", (lo + hi) / 2), v = num_attr(d, el, "value", 0);
            if (v < lo) v = lo; if (v > hi) v = hi;
            int vr = v < low ? 0 : v > high ? 2 : 1, br = best < low ? 0 : best > high ? 2 : 1, off = vr > br ? vr - br : br - vr;
            bar(p, x0, y0 + m, x1, y1 - m, 0, hi > lo ? (v - lo) / (hi - lo) : 0, off == 0 ? 0xff107c10 : off == 1 ? 0xfff2b200 : 0xffd13438);
        }
        break; }
    case RK_INPUT_RANGE: {
        double lo = num_attr(d, el, "min", 0), hi = num_attr(d, el, "max", 100); if (hi < lo) hi = lo;
        const char *s = p->env && p->env->control_value ? p->env->control_value(p->env->ctx, el) : 0; if (!s) s = dom_attr_a(d, el, dom_a_atom[A_value]);
        double v = lo + (hi - lo) / 2; if (s && *s) { char *end; double w = strtod(s, &end); if (end != s && w == w) v = w; }
        if (v < lo) v = lo; if (v > hi) v = hi;
        double part = hi > lo ? (v - lo) / (hi - lo) : 0, cy = (y0 + y1) / 2.0; int off = dom_get_attribute((dom_document *)d, el, "disabled") != 0;
        uint32_t accent = off ? 0xffb0b0b0 : 0xff1a73e8;
        bar(p, x0, (int)cy - 2, x1, (int)cy + 2, 0, part, accent);
        dot(p, x0 - p->sx + 7 + part * (x1 - x0 - 14), cy - p->sy, 7, accent);
        break; }
    case RK_INPUT_COLOR: {
        const char *s = p->env && p->env->control_value ? p->env->control_value(p->env->ctx, el) : 0; if (!s) s = dom_attr_a(d, el, dom_a_atom[A_value]);
        uint32_t rgb = 0; if (s && s[0] == '#' && strlen(s) == 7) rgb = (uint32_t)strtoul(s + 1, 0, 16) & 0xffffff;
        fill(p, x0, y0, x1, y1, 0xffefefef); rect_frame(p, x0, y0, x1, y1, 0xff767676); fill(p, x0 + 5, y0 + 5, x1 - 5, y1 - 5, 0xff000000u | rgb);
        break; }
    case RK_INPUT_BUTTON: {
        const char *v = dom_attr_a(d, el, dom_a_atom[A_value]); const char *t = dom_attr_a(d, el, dom_a_atom[A_type]);
        if (!v) v = (t && (t[0] == 'r' || t[0] == 'R')) ? "Reset" : (t && (t[0] == 'b' || t[0] == 'B')) ? "" : "Submit";
        lu tw = lb_text_width(c, v, (uint32_t)strlen(v)), lh = lb_font_lh(c); float tx = (float)x0, ty = (float)y0;
        if (c->text_align == TA_CENTER && b->w > tw) tx += (float)pxr((b->w - tw) / 2); if (b->h > lh) ty += (float)pxr((b->h - lh) / 2);
        int clip[4]; memcpy(clip, p->clip, sizeof clip); if (p->clip[0] < x0 - p->sx) p->clip[0] = x0 - p->sx; if (p->clip[2] > x1 - p->sx) p->clip[2] = x1 - p->sx;
        draw_glyph_run(p, c, tx, ty + (float)lb_font_asc(c) / 64.0f, v, (uint32_t)strlen(v), c->color); memcpy(p->clip, clip, sizeof clip); break; }
    case RK_INPUT_CHECK: case RK_INPUT_RADIO: {
        if (c->appearance_none) break;
        int checked = p->env && p->env->control_checked ? p->env->control_checked(p->env->ctx, el) : dom_attr_a(d, el, dom_a_atom[A_checked]) != 0;
        if (b->rk == RK_INPUT_CHECK) { fill(p, x0, y0, x1, y1, 0xffffffff); rect_frame(p, x0, y0, x1, y1, 0xff767676); if (checked) { for (int i = 0; i < 4; i++) { fill(p, x0 + 3 + i, y0 + 6 + i, x0 + 4 + i, y0 + 7 + i + 1, 0xff202020); } for (int i = 0; i < 6; i++) fill(p, x0 + 6 + i, y0 + 9 - i, x0 + 7 + i, y0 + 10 - i, 0xff202020); } }
        else { float cx = (float)(x0 + x1) / 2 - (float)p->sx - 0, cy = (float)(y0 + y1) / 2 - (float)p->sy, r = (float)(x1 - x0) / 2;
            for (int yy = y0 - 1; yy <= y1; yy++) for (int xx = x0 - 1; xx <= x1; xx++) { float dx = (float)(xx - p->sx) + 0.5f - cx, dy = (float)(yy - p->sy) + 0.5f - cy, rr = sqrtf(dx * dx + dy * dy); float cov = r - rr + 0.5f; if (cov > 1) cov = 1; if (cov > 0) { plot(p, xx, yy, 0xff767676, (int)(cov * 255)); float ci = r - 1 - rr + 0.5f; if (ci > 1) ci = 1; if (ci > 0) plot(p, xx, yy, 0xffffffff, (int)(ci * 255)); if (checked) { float cc = r * 0.45f - rr + 0.5f; if (cc > 1) cc = 1; if (cc > 0) plot(p, xx, yy, 0xff202020, (int)(cc * 255)); } } } }
        break; }
    case RK_SELECT: {
        int size = dom_attr_a(d, el, dom_a_atom[A_size]) ? atoi(dom_attr_a(d, el, dom_a_atom[A_size])) : 0, multiple = dom_attr_a(d, el, dom_a_atom[A_multiple]) != 0;
        if (size > 1 || multiple) {
            int rows = size > 1 ? size : 4, rh = (int)(lb_font_lh(c) / 64) + 2, top = p->env && p->env->list_top ? p->env->list_top(p->env->ctx, el) : 0, idx = 0, focus = (dom_node_flags(d, el) & DOM_F_FOCUS) != 0;
            int sv[4] = { p->clip[0], p->clip[1], p->clip[2], p->clip[3] }; if (x0 - p->sx > p->clip[0]) p->clip[0] = x0 - p->sx; if (x1 - p->sx < p->clip[2]) p->clip[2] = x1 - p->sx;
            uint32_t stk[16]; int sp = 0, total = 0; stk[sp++] = dom_first_child(d, el);
            while (sp) { uint32_t k = stk[--sp]; for (; k; k = dom_next_sibling(d, k)) { if (dom_node_kind(d, k) != DOM_ELEMENT) continue; uint32_t tg = dom_node_atom(d, k);
                    if (tg == T_optgroup && sp < 15) { stk[sp++] = dom_next_sibling(d, k); stk[sp++] = dom_first_child(d, k); break; } if (tg != T_option) continue;
                    if (idx >= top && idx < top + rows) { int y = y0 - 1 + (idx - top) * rh, sel = dom_attr_a(d, k, dom_a_atom[A_selected]) != 0; const char *lab = dom_attr_a(d, k, dom_a_atom[A_label]); int ln = 0; if (!lab) lab = text_of(L, k, &ln);
                        if (sel) fill(p, x0, y, x1, y + rh, focus ? 0xff1967d2 : 0xffcecece);
                        draw_glyph_run(p, c, (float)x0 + 2, (float)y + 1 + (float)lb_font_asc(c) / 64.0f, lab, (uint32_t)strlen(lab), dom_attr_a(d, k, dom_a_atom[A_disabled]) ? 0xff909090 : sel && focus ? 0xffffffff : c->color); }
                    idx++; total++; } }
            if (total > rows) { int h = rows * rh - 2, len = h * rows / total, at = (h - len) * top / (total - rows); fill(p, x1 - 5, y0, x1, y0 + h, 0xffe4e4e4); fill(p, x1 - 5, y0 + at, x1, y0 + at + len, 0xff8a8a8a); }
            memcpy(p->clip, sv, sizeof sv); break; }
        int cxm = x1 - 8, cym = (y0 + y1) / 2;
        if (!c->appearance_none) { fill(p, x1 - 15, y0 + 1, x1 - 1, y1 - 1, 0xffe8e8e8); for (int i = 0; i < 4; i++) fill(p, cxm - 3 + i, cym - 1 + i, cxm + 4 - i, cym + i, 0xff202020); }
        uint32_t t = dom_first_child(d, el); int found = 0; const char *label = "";
        uint32_t stk[16]; int sp = 0; stk[sp++] = t; uint32_t first_opt = 0, sel = 0;
        while (sp && !sel) { uint32_t k = stk[--sp]; for (; k; k = dom_next_sibling(d, k)) { if (dom_node_kind(d, k) != DOM_ELEMENT) continue; uint32_t tg = dom_node_atom(d, k); if (tg == T_optgroup && sp < 15) { stk[sp++] = dom_next_sibling(d, k); stk[sp++] = dom_first_child(d, k); break; } if (tg == T_option) { if (!first_opt) first_opt = k; if (dom_attr_a(d, k, dom_a_atom[A_selected])) { sel = k; break; } } } }
        if (!sel) sel = first_opt; (void)found;
        if (sel) { const char *lab = dom_attr_a(d, sel, dom_a_atom[A_label]); int n; label = lab ? lab : text_of(L, sel, &n); }
        int sv[4] = { p->clip[0], p->clip[1], p->clip[2], p->clip[3] }; if (x1 - 16 - p->sx < p->clip[2]) p->clip[2] = x1 - 16 - p->sx;
        draw_glyph_run(p, c, (float)x0 + 4, (float)y0 + (float)lb_font_asc(c) / 64.0f, label, (uint32_t)strlen(label), c->color); memcpy(p->clip, sv, sizeof sv);
        break; }
    case RK_CANVAS:
        if (p->env && p->env->draw_image && x1 > x0 && y1 > y0) { int clip[4] = { p->clip[0], p->clip[1], p->clip[2], p->clip[3] }; p->env->draw_image(p->env->ctx, el, "x-canvas:", p->cv, x0 - p->sx, y0 - p->sy, x1 - x0, y1 - y0, clip); }
        break;
    case RK_VIDEO: case RK_AUDIO: {
        double t = 0, dur = 0; int playing = 0, have = p->env && p->env->media_state && p->env->media_state(p->env->ctx, el, &t, &dur, &playing);
        if (b->rk == RK_VIDEO) { fill(p, x0, y0, x1, y1, 0xff000000);
            if (p->env && p->env->draw_media) { int cl[4] = { p->clip[0], p->clip[1], p->clip[2], p->clip[3] }; p->env->draw_media(p->env->ctx, el, p->cv, x0 - p->sx, y0 - p->sy, x1 - x0, y1 - y0, cl); } }
        if (b->rk == RK_VIDEO && !dom_get_attribute((dom_document *)d, el, "controls")) break;
        int by = y1 - MEDIA_BAR < y0 ? y0 : y1 - MEDIA_BAR; fill(p, x0, by, x1, y1, 0xff303030);
        int cy = (by + y1) / 2;
        if (playing) { fill(p, x0 + 10, cy - 7, x0 + 14, cy + 7, 0xffffffff); fill(p, x0 + 17, cy - 7, x0 + 21, cy + 7, 0xffffffff); }
        else for (int i = 0; i < 10; i++) fill(p, x0 + 11 + i, cy - 7 + (i * 7) / 10, x0 + 12 + i, cy + 7 - (i * 7) / 10, have ? 0xffffffff : 0xff808080);
        char tm[48]; int a = (int)t, z = (int)dur; snprintf(tm, sizeof tm, "%d:%02d / %d:%02d", a / 60, a % 60, z / 60, z % 60);
        cstyle small = *c; small.font_size = 12 * 64; int tw = pxr(lb_text_width(&small, tm, (uint32_t)strlen(tm)));
        int tx0 = x0 + 30, tx1 = x1 - tw - 16;
        if (tx1 > tx0 + 8) { fill(p, tx0, cy - 2, tx1, cy + 2, 0xff606060); if (dur > 0) fill(p, tx0, cy - 2, tx0 + (int)((tx1 - tx0) * (t / dur > 1 ? 1 : t / dur)), cy + 2, 0xffe0e0e0); }
        draw_glyph_run(p, &small, (float)(x1 - tw - 8), (float)cy + 4, tm, (uint32_t)strlen(tm), 0xffffffff); break; }
    case RK_IFRAME: case RK_FRAME: case RK_EMBED: case RK_OBJECT: break;
    default: break;
    }
}

static void paint_stack(P *p, uint32_t id, lu px_, lu py_, int abs_cb);
static void walk(P *p, uint32_t id, lu cx, lu cy, int phase);

static int is_group(const cstyle *c) { return c->fade || c->mask_image || c->clip_path; }
static int is_stacking_atom(layout *L, lbox *b) {
    const cstyle *c = cs_style(L->s, b->style);
    if (b->flags & (BF_FLOAT | BF_ABS)) return 1;
    if (b->type == BT_ATOMIC || (b->type == BT_REPLACED) || (b->flags & BF_INLINE_LEVEL && b->type != BT_INLINE && b->type != BT_TEXT && b->type != BT_BR && b->type != BT_MARKER)) return 1;
    return (c->overflow != OV_VISIBLE && !(b->flags & BF_VPOV)) || is_group(c);
}
static void own_bg(P *p, lbox *b, lu X, lu Y) {
    const cstyle *c = cs_style(p->L->s, b->style); if (c->visibility != VIS_VISIBLE) return;
    lu W = b->bl + b->pl + b->w + b->pr + b->br, H = b->bt + b->pt + b->h + b->pb + b->bb;
    if (b->type == BT_TABLE) { Y += b->mt_out; H -= b->mt_out + b->mb_out; }
    if (b->type == BT_TROW || b->type == BT_TROWGROUP) { if ((c->bg_color >> 24)) fill_lu(p, X, Y, W, H, c->bg_color); return; }
    box_deco(p, c, b, X, Y, W, H);
}

#define EXT_ALL (1 << 29)
static void ext_add(struct lext *e, int64_t lo, int64_t hi) {
    if (lo < e->lo) e->lo = lo < -EXT_ALL ? -EXT_ALL : (int32_t)lo;
    if (hi > e->hi) e->hi = hi > EXT_ALL ? EXT_ALL : (int32_t)hi;
}
static struct lext extent(layout *L, uint32_t id, int depth) {
    lbox *b = lb_box(L, id); const cstyle *c = cs_style(L->s, b->style); struct lext e = { 0, 0 };
    lu H = b->bt + b->pt + b->h + b->pb + b->bb, slack = 64 * 64 + c->font_size;
    ext_add(&e, -(int64_t)slack, (int64_t)H + slack);
    if (depth > 400 || c->box_shadow || c->text_shadow || c->outline_w > 0 || c->tx.v || c->ty.v || (b->flags & BF_ROOT)) ext_add(&e, -EXT_ALL, EXT_ALL);
    int64_t ox = b->bt + b->pt;
    for (uint32_t i = 0; i < b->frag_n; i++) { const lfrag *f = vec_at(&L->frags, sizeof(lfrag), b->frag_first + i); ext_add(&e, ox + f->y - slack, ox + f->y + f->h + slack); }
    for (uint32_t k = b->first; k; k = lb_box(L, k)->next) {
        const lbox *kb = lb_box(L, k); if (kb->type == BT_TEXT || kb->type == BT_BR || kb->type == BT_ABSPOS_ANCHOR) continue;
        struct lext s = extent(L, k, depth + 1); int64_t top = ox + kb->y + kb->dy;
        if (c->overflow == OV_VISIBLE || (b->flags & (BF_ROOT | BF_VPOV))) ext_add(&e, top + s.lo, top + s.hi);
        if (kb->type == BT_INLINE) { ext_add(&e, ox + s.lo, ox + s.hi); ext_add(&e, kb->y + kb->dy + s.lo, kb->y + kb->dy + s.hi); }
    }
    if (id < L->next) L->ext[id] = e;
    return e;
}

static void walk(P *p, uint32_t id, lu cx, lu cy, int phase) {
    layout *L = p->L; lbox *c = lb_box(L, id);
    if (phase == 2) paint_frags(p, id, cx, cy);
    for (uint32_t k = c->first; k; k = lb_box(L, k)->next) {
        lbox *kb = lb_box(L, k); const cstyle *kc = cs_style(L->s, kb->style);
        if (kb->type == BT_ABSPOS_ANCHOR || kb->type == BT_TEXT || kb->type == BT_BR) continue;
        if (kb->type == BT_MARKER) { if (phase == 2 && !(kb->flags & BF_MARKER_INSIDE)) { paint_marker(p, kb, cx + kb->x, cy + kb->y, kb->w, kb->h); } continue; }
        if (kc->position != POS_STATIC && kb->type != BT_INLINE && kb->node && (kc->sticky || (kb->type != BT_TCELL && kb->type != BT_TROW && kb->type != BT_TROWGROUP))) continue;
        if (k < L->next && kb->type != BT_INLINE) {
            const struct lext *e = &L->ext[k]; int64_t top = (int64_t)cy + kb->y + kb->dy;
            if (e->lo > -EXT_ALL && e->hi < EXT_ALL && ((top + e->hi) / 64 - p->sy < p->clip[1] - 1 || (top + e->lo) / 64 - p->sy > p->clip[3] + 1)) continue;
        }
        if (kb->type == BT_INLINE) { if (kb->flags & BF_FLOAT) { if (phase == 1) paint_stack(p, k, cx, cy, 0); } else walk(p, k, cx, cy, phase); continue; }
        if (kb->flags & BF_FLOAT) { if (phase == 1) paint_stack(p, k, cx, cy, 0); continue; }
        if (is_stacking_atom(L, kb) && !(kb->type == BT_TCELL || kb->type == BT_TCAPTION)) { if (phase == 2) paint_stack(p, k, cx, cy, 0); continue; }
        lu bx = cx + kb->x + kb->dx, by = cy + kb->y + kb->dy;
        if (phase == 0) own_bg(p, kb, bx, by);
        if (kb->type == BT_TCELL || kb->type == BT_TCAPTION) {
            if (kc->overflow != OV_VISIBLE) { if (phase == 2) paint_stack(p, k, cx, cy, 0); continue; }
        }
        walk(p, k, bx + kb->bl + kb->pl, by + kb->bt + kb->pt, phase);
    }
    (void)c;
}
typedef struct { uint32_t id; lu px, py; int32_t z; uint32_t order, seq; int clip[4]; uint8_t ctx; } zent;
typedef struct { zent *v; uint32_t n, cap; } zlist;
static void z_collect(P *p, zlist *zl, uint32_t id, lu X, lu Y, const int clip[4], int depth);
static void z_add(P *p, zlist *zl, uint32_t id, lu px_, lu py_, const int clip[4], int depth) {
    layout *L = p->L; lbox *b = lb_box(L, id); const cstyle *c = cs_style(L->s, b->style);
    if (c->sticky) p->L->view_fixed = 1;
    if (c->position == POS_FIXED) { p->L->view_fixed = 1; px_ += (lu)p->sx * 64; py_ += (lu)p->sy * 64; }
    if (zl->n == zl->cap) { uint32_t nc = zl->cap ? zl->cap * 2 : 16; zent *q = realloc(zl->v, (size_t)nc * sizeof *q); if (!q) return; zl->v = q; zl->cap = nc; }
    zent *e = &zl->v[zl->n]; e->id = id; e->px = px_; e->py = py_; e->z = c->z_auto ? 0 : c->z_index; e->order = b->node; if (!e->order && b->owner) { uint32_t pp = lb_box(L, b->owner)->parent; if (pp) e->order = lb_box(L, pp)->node; }
    e->seq = zl->n; e->ctx = !c->z_auto || is_group(c) || c->position == POS_FIXED || c->sticky; memcpy(e->clip, clip, sizeof e->clip); zl->n++;
    if (!e->ctx) z_collect(p, zl, id, px_ + b->x + b->dx, py_ + b->y + b->dy, clip, depth + 1);
}
static void z_collect(P *p, zlist *zl, uint32_t id, lu X, lu Y, const int clip[4], int depth) {
    layout *L = p->L; lbox *b = lb_box(L, id); const cstyle *c = cs_style(L->s, b->style); if (depth > 200) return;
    int cl[4]; memcpy(cl, clip, sizeof cl);
    if (c->overflow != OV_VISIBLE && !(b->flags & (BF_ROOT | BF_VPOV)) && b->type != BT_INLINE) {
        lu W = b->bl + b->pl + b->w + b->pr + b->br, H = b->bt + b->pt + b->h + b->pb + b->bb;
        int x0 = pxr(X + b->bl) - p->sx, y0 = pxr(Y + b->bt) - p->sy, x1 = pxr(X + W - b->br) - p->sx, y1 = pxr(Y + H - b->bb) - p->sy;
        if (x0 > cl[0]) cl[0] = x0; if (y0 > cl[1]) cl[1] = y0; if (x1 < cl[2]) cl[2] = x1; if (y1 < cl[3]) cl[3] = y1;
    }
    for (uint32_t a = b->abs_first; a; a = lb_box(L, a)->abs_next) z_add(p, zl, a, X + b->bl, Y + b->bt, cl, depth);
    lu cx = b->type == BT_INLINE ? X : X + b->bl + b->pl, cy = b->type == BT_INLINE ? Y : Y + b->bt + b->pt;
    for (uint32_t k = b->first; k; k = lb_box(L, k)->next) {
        lbox *kb = lb_box(L, k); if (kb->type == BT_ABSPOS_ANCHOR || kb->type == BT_TEXT || kb->type == BT_BR) continue;
        const cstyle *kc = cs_style(L->s, kb->style);
        if (kc->position != POS_STATIC && kb->type != BT_INLINE && kb->node && (kc->sticky || (kb->type != BT_TCELL && kb->type != BT_TROW && kb->type != BT_TROWGROUP))) { z_add(p, zl, k, cx, cy, cl, depth); continue; }
        if (is_group(kc) && kb->type != BT_INLINE) continue;
        if (kb->type == BT_INLINE) z_collect(p, zl, k, cx, cy, cl, depth + 1); else z_collect(p, zl, k, cx + kb->x + kb->dx, cy + kb->y + kb->dy, cl, depth + 1);
    }
}
static int cmp_z(const void *a, const void *b) { const zent *x = a, *y = b; if (x->z != y->z) return x->z < y->z ? -1 : 1; if (x->order != y->order) return x->order < y->order ? -1 : 1; return x->seq < y->seq ? -1 : 1; }
static void tree_order(P *p) {
    if (p->ord) return; dom_document *d = p->L->d; p->nord = d->nodes.high + 1; p->ord = calloc(p->nord, sizeof *p->ord); if (!p->ord) return;
    uint32_t root = dom_document_node(d), n = root, i = 0;
    while (n && i < p->nord) {
        if (n < p->nord) p->ord[n] = i++;
        uint32_t x = dom_first_child(d, n); if (x) { n = x; continue; }
        while (n != root && !(x = dom_next_sibling(d, n))) n = dom_parent(d, n);
        n = n == root ? 0 : x;
    }
}
static void z_paint(P *p, const zlist *zl, int neg) {
    int sv[4]; memcpy(sv, p->clip, sizeof sv);
    for (uint32_t i = 0; i < zl->n; i++) { const zent *e = &zl->v[i]; if ((e->z < 0) != neg) continue; memcpy(p->clip, e->clip, sizeof p->clip); paint_stack(p, e->id, e->px, e->py, e->ctx); }
    memcpy(p->clip, sv, sizeof sv);
}
static void paint_box(P *p, uint32_t id, lu px_, lu py_, int context) {
    layout *L = p->L; lbox *b = lb_box(L, id); const cstyle *c = cs_style(L->s, b->style);
    lu X = px_ + b->x + b->dx, Y = py_ + b->y + b->dy; if (b->flags & BF_ROOT) { X = b->x; Y = b->y; }
    int sv[4]; memcpy(sv, p->clip, sizeof sv);
    lu W = b->bl + b->pl + b->w + b->pr + b->br, H = b->bt + b->pt + b->h + b->pb + b->bb;
    if (c->overflow != OV_VISIBLE && !(b->flags & (BF_ROOT | BF_VPOV))) {
        int x0 = pxr(X + b->bl) - p->sx, y0 = pxr(Y + b->bt) - p->sy, x1 = pxr(X + W - b->br) - p->sx, y1 = pxr(Y + H - b->bb) - p->sy;
        if (x0 > p->clip[0]) p->clip[0] = x0; if (y0 > p->clip[1]) p->clip[1] = y0; if (x1 < p->clip[2]) p->clip[2] = x1; if (y1 < p->clip[3]) p->clip[3] = y1;
    }
    if (c->clip_auto != 0xf && c->position == POS_ABSOLUTE) {
        int cl[4]; for (int i = 0; i < 4; i++) cl[i] = c->clip[i] / 64;
        int x0 = pxr(X) - p->sx + ((c->clip_auto & 8) ? 0 : cl[3]), y0 = pxr(Y) - p->sy + ((c->clip_auto & 1) ? 0 : cl[0]);
        int x1 = (c->clip_auto & 2) ? pxr(X + W) - p->sx : pxr(X) - p->sx + cl[1], y1 = (c->clip_auto & 4) ? pxr(Y + H) - p->sy : pxr(Y) - p->sy + cl[2];
        if (x0 > p->clip[0]) p->clip[0] = x0; if (y0 > p->clip[1]) p->clip[1] = y0; if (x1 < p->clip[2]) p->clip[2] = x1; if (y1 < p->clip[3]) p->clip[3] = y1;
    }
    if (b->type == BT_REPLACED) {
        if (id != p->skip_bg1) own_bg(p, b, X, Y);
        if (c->visibility == VIS_VISIBLE) {
            lu cx = X + b->bl + b->pl, cy = Y + b->bt + b->pt;
            if (b->rk == RK_INPUT_TEXT || b->rk == RK_TEXTAREA || b->rk == RK_SELECT || b->rk == RK_INPUT_BUTTON || b->rk == RK_ISINDEX) {
            }
            paint_replaced(p, b, cx, cy);
        }
        memcpy(p->clip, sv, sizeof sv); return;
    }
    if (id != p->skip_bg1 && id != p->skip_bg2) own_bg(p, b, X, Y);
    lu cx = X + b->bl + b->pl, cy = Y + b->bt + b->pt;
    if (b->type == BT_TABLE) {
    }
    zlist zl = { 0, 0, 0 };
    if (context) { z_collect(p, &zl, id, X, Y, sv, 0); if (zl.n > 1) { tree_order(p); for (uint32_t i = 0; i < zl.n; i++) if (p->ord && zl.v[i].order < p->nord) zl.v[i].order = p->ord[zl.v[i].order]; } if (zl.n > 1) qsort(zl.v, zl.n, sizeof *zl.v, cmp_z); z_paint(p, &zl, 1); }
    for (int ph = 0; ph < 3; ph++) walk(p, id, cx, cy, ph);
    if (context) { z_paint(p, &zl, 0); free(zl.v); }
    memcpy(p->clip, sv, sizeof sv);
}

static void bounds(P *p, uint32_t id, lu X, lu Y, int bb[4], int *budget, int depth) {
    layout *L = p->L; lbox *b = lb_box(L, id); if (depth > 60 || --*budget < 0) return;
    lu W = b->bl + b->pl + b->w + b->pr + b->br, H = b->bt + b->pt + b->h + b->pb + b->bb;
    if (b->type != BT_INLINE) { if (pxr(X) < bb[0]) bb[0] = pxr(X); if (pxr(Y) < bb[1]) bb[1] = pxr(Y); if (pxr(X + W) > bb[2]) bb[2] = pxr(X + W); if (pxr(Y + H) > bb[3]) bb[3] = pxr(Y + H); }
    if (cs_style(L->s, b->style)->overflow != OV_VISIBLE && !(b->flags & BF_VPOV)) return;
    for (uint32_t a = b->abs_first; a; a = lb_box(L, a)->abs_next) { lbox *k = lb_box(L, a); bounds(p, a, X + b->bl + k->x + k->dx, Y + b->bt + k->y + k->dy, bb, budget, depth + 1); }
    lu cx = b->type == BT_INLINE ? X : X + b->bl + b->pl, cy = b->type == BT_INLINE ? Y : Y + b->bt + b->pt;
    for (uint32_t k = b->first; k; k = lb_box(L, k)->next) { lbox *kb = lb_box(L, k); if (kb->type == BT_ABSPOS_ANCHOR || kb->type == BT_TEXT || kb->type == BT_BR) continue;
        if (kb->type == BT_INLINE) bounds(p, k, cx, cy, bb, budget, depth + 1); else bounds(p, k, cx + kb->x + kb->dx, cy + kb->y + kb->dy, bb, budget, depth + 1); }
    for (uint32_t i = 0; i < b->frag_n; i++) { lfrag *f = vec_at(&L->frags, sizeof(lfrag), b->frag_first + i);
        if (pxr(cx + f->x + f->w) > bb[2]) bb[2] = pxr(cx + f->x + f->w); if (pxr(cy + f->y + f->h) > bb[3]) bb[3] = pxr(cy + f->y + f->h); }
}
static void paint_stack(P *p, uint32_t id, lu px_, lu py_, int context) {
    layout *L = p->L; lbox *b = lb_box(L, id); const cstyle *c = cs_style(L->s, b->style);
    int clips = (c->radius[0].v || c->radius[1].v || c->radius[2].v || c->radius[3].v) && (c->overflow != OV_VISIBLE || b->type == BT_REPLACED) && !(b->flags & BF_ROOT);
    if (!is_group(c) && !clips) { paint_box(p, id, px_, py_, context); return; }
    lu X = px_ + b->x + b->dx, Y = py_ + b->y + b->dy; if (b->flags & BF_ROOT) { X = b->x; Y = b->y; }
    lu W = b->bl + b->pl + b->w + b->pr + b->br, H = b->bt + b->pt + b->h + b->pb + b->bb;
    int rect[4] = { pxr(X) - p->sx, pxr(Y) - p->sy, pxr(X + W) - p->sx, pxr(Y + H) - p->sy }, r[4] = { 0, 0, 0, 0 };
    int round = radii_of(c, rect[2] - rect[0], rect[3] - rect[1], r) && clips, sv[4]; memcpy(sv, p->clip, sizeof sv);
    int cut = 0;
    if (c->clip_path) {
        const char *cp = cs_extra(L->s, c->clip_path);
        if (!strncmp(cp, "inset(", 6)) {
            float v[4] = { 0, 0, 0, 0 }; int pct[4] = { 0, 0, 0, 0 }, n = 0; const char *q = cp + 6;
            while (n < 4) { while (*q == ' ') q++; char *e; v[n] = strtof(q, &e); if (e == q) break; q = e; if (*q == '%') pct[n] = 1; while (*q && *q != ' ' && *q != ')') q++; if (!(v[n] > -100000 && v[n] < 100000)) v[n] = 0; n++; }
            for (int i = n; n && i < 4; i++) { int k = i == 3 && n > 1 ? 1 : 0; v[i] = v[i == 2 ? 0 : k]; pct[i] = pct[i == 2 ? 0 : k]; }
            int w = rect[2] - rect[0], h = rect[3] - rect[1], t = (int)(pct[0] ? v[0] * h / 100 : v[0]), ri = (int)(pct[1] ? v[1] * w / 100 : v[1]), bo = (int)(pct[2] ? v[2] * h / 100 : v[2]), le = (int)(pct[3] ? v[3] * w / 100 : v[3]);
            if (t + bo >= h || le + ri >= w) return;
            rect[0] += le; rect[1] += t; rect[2] -= ri; rect[3] -= bo; cut = 1;
        } else if (!strncmp(cp, "circle(50%", 10)) { int m = rect[2] - rect[0] < rect[3] - rect[1] ? rect[2] - rect[0] : rect[3] - rect[1]; r[0] = r[1] = r[2] = r[3] = m / 2; round = cut = 1; }
    }
    if (cut) for (int i = 0; i < 4; i++) { if (i < 2 ? rect[i] > p->clip[i] : rect[i] < p->clip[i]) p->clip[i] = rect[i]; }
    int bb[4] = { rect[0] + p->sx, rect[1] + p->sy, rect[2] + p->sx, rect[3] + p->sy };
    if (c->fade && !cut) { int budget = 4000; bounds(p, id, X, Y, bb, &budget, 0); bb[0] -= 24; bb[1] -= 24; bb[2] += 24; bb[3] += 24; }
    region g; int ctx = is_group(c) ? 1 : context;
    if (!region_save(p, &g, bb[0] - p->sx, bb[1] - p->sy, bb[2] - p->sx, bb[3] - p->sy)) { paint_box(p, id, px_, py_, ctx); memcpy(p->clip, sv, sizeof sv); return; }
    paint_box(p, id, px_, py_, ctx);
    uint8_t *m = c->mask_image ? mask_alpha(p, c, &g, rect) : 0;
    region_blend(p, &g, c->mask_image && !m ? 0 : 255 - c->fade, rect, round ? r : 0, m); free(m);
    memcpy(p->clip, sv, sizeof sv);
}

void rd_render(layout *L, canvas *cv, int scroll_x, int scroll_y, const renv *env) {
    P p; memset(&p, 0, sizeof p); p.L = L; p.cv = cv; p.sx = scroll_x; p.sy = scroll_y; p.env = env; p.clip[0] = 0; p.clip[1] = 0; p.clip[2] = cv->w; p.clip[3] = cv->h;
    L->view_fixed = 0;
    lbox *root = lb_box(L, L->root); if (!root) return;
    if (!L->ext && (L->ext = calloc((size_t)L->boxes.high + 1, sizeof *L->ext))) { L->next = L->boxes.high + 1; extent(L, L->root, 0); }
    const cstyle *rc = cs_style(L->s, root->style); uint32_t bg = rc->bg_color; uint32_t bgbox = L->root;
    if (!(bg >> 24)) {
        for (uint32_t k = root->first; k; k = lb_box(L, k)->next) { lbox *kb = lb_box(L, k); if (kb->node && dom_node_atom(L->d, kb->node) == T_body) { const cstyle *bc = cs_style(L->s, kb->style); if (bc->bg_color >> 24) { bg = bc->bg_color; bgbox = k; } break; } }
    }
    if (bg >> 24) { uint32_t v = mix(0xffffffffu, bg, 255); for (int i = 0; i < cv->w * cv->h; i++) cv->px[i] = v; }
    p.skip_bg1 = 0; p.skip_bg2 = 0; (void)bgbox;
    paint_stack(&p, L->root, 0, 0, 1);
    free(p.ord);
}

static uint32_t crc_tab[256]; static int crc_init;
static uint32_t crc32u(uint32_t c, const uint8_t *b, size_t n) { if (!crc_init) { for (uint32_t i = 0; i < 256; i++) { uint32_t v = i; for (int k = 0; k < 8; k++) v = v & 1 ? 0xedb88320u ^ (v >> 1) : v >> 1; crc_tab[i] = v; } crc_init = 1; } c = ~c; while (n--) c = crc_tab[(c ^ *b++) & 255] ^ (c >> 8); return ~c; }
static void put32(uint8_t *o, uint32_t v) { o[0] = (uint8_t)(v >> 24); o[1] = (uint8_t)(v >> 16); o[2] = (uint8_t)(v >> 8); o[3] = (uint8_t)v; }
int rd_write_png(const canvas *cv, const char *path) {
    FILE *f = fopen(path, "wb"); if (!f) return 0;
    size_t rowb = (size_t)cv->w * 3 + 1, rawn = rowb * (size_t)cv->h; uint8_t *raw = malloc(rawn); if (!raw) { fclose(f); return 0; }
    for (int y = 0; y < cv->h; y++) { uint8_t *r = raw + rowb * (size_t)y; r[0] = 0; for (int x = 0; x < cv->w; x++) { uint32_t v = cv->px[(size_t)y * (size_t)cv->w + (size_t)x]; r[1 + x * 3] = (uint8_t)(v >> 16); r[2 + x * 3] = (uint8_t)(v >> 8); r[3 + x * 3] = (uint8_t)v; } }
    size_t nblk = (rawn + 65534) / 65535; size_t zn = 2 + rawn + nblk * 5 + 4; uint8_t *z = malloc(zn); if (!z) { free(raw); fclose(f); return 0; }
    size_t o = 0; z[o++] = 0x78; z[o++] = 0x01; uint32_t a = 1, bb = 0;
    for (size_t i = 0; i < rawn; i++) { a = (a + raw[i]) % 65521u; bb = (bb + a) % 65521u; }
    for (size_t pos = 0; pos < rawn;) { size_t n = rawn - pos > 65535 ? 65535 : rawn - pos; z[o++] = pos + n >= rawn ? 1 : 0; z[o++] = (uint8_t)n; z[o++] = (uint8_t)(n >> 8); z[o++] = (uint8_t)~n; z[o++] = (uint8_t)(~n >> 8); memcpy(z + o, raw + pos, n); o += n; pos += n; }
    put32(z + o, (bb << 16) | a); o += 4;
    static const uint8_t sig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 }; fwrite(sig, 1, 8, f);
    uint8_t ih[13]; put32(ih, (uint32_t)cv->w); put32(ih + 4, (uint32_t)cv->h); ih[8] = 8; ih[9] = 2; ih[10] = ih[11] = ih[12] = 0;
    uint8_t hd[8]; uint8_t cr[4]; uint32_t c;
    put32(hd, 13); memcpy(hd + 4, "IHDR", 4); fwrite(hd, 1, 8, f); fwrite(ih, 1, 13, f); c = crc32u(0, hd + 4, 4); c = crc32u(c, ih, 13); put32(cr, c); fwrite(cr, 1, 4, f);
    put32(hd, (uint32_t)o); memcpy(hd + 4, "IDAT", 4); fwrite(hd, 1, 8, f); fwrite(z, 1, o, f); c = crc32u(0, hd + 4, 4); c = crc32u(c, z, o); put32(cr, c); fwrite(cr, 1, 4, f);
    put32(hd, 0); memcpy(hd + 4, "IEND", 4); fwrite(hd, 1, 8, f); c = crc32u(0, hd + 4, 4); put32(cr, c); fwrite(cr, 1, 4, f);
    free(raw); free(z); fclose(f); return 1;
}

#include "canvas2d.h"
#include "font.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define BAND 16
#define MAXPX (1u << 23)
#define MAXPTS (1u << 18)
#define PI 3.14159265358979f

typedef struct c2d_mask { int ref; uint8_t a[]; } c2d_mask;
struct c2d_paint { int ref, type, n, cap; float p[6]; float *off; uint32_t *col; uint8_t *px; int w, h, rx, ry; c2d_mat m; };
typedef struct { float x, y; } pt;
typedef struct { pt *p; uint32_t n, cap; uint32_t *start; uint8_t *closed; uint32_t ns, scap; } path;
struct c2d {
    int w, h; uint8_t *px;
    c2d_state st, *stack; int nstack, capstack;
    path P;
    float ux, uy;
    int has_pt;
};

static pt map(c2d_mat m, float x, float y) { pt p = { m.a * x + m.c * y + m.e, m.b * x + m.d * y + m.f }; return p; }
static int invert(c2d_mat m, c2d_mat *o) {
    float det = m.a * m.d - m.b * m.c; if (!(fabsf(det) > 1e-12f)) return 0;
    o->a = m.d / det; o->b = -m.b / det; o->c = -m.c / det; o->d = m.a / det; o->e = (m.c * m.f - m.d * m.e) / det; o->f = (m.b * m.e - m.a * m.f) / det; return 1;
}
static float mscale(c2d_mat m) { return sqrtf(fabsf(m.a * m.d - m.b * m.c)); }

static void mask_unref(c2d_mask *m) { if (m && !--m->ref) free(m); }
void c2d_paint_ref(c2d_paint *p) { if (p) p->ref++; }
void c2d_paint_unref(c2d_paint *p) { if (p && !--p->ref) { free(p->off); free(p->col); free(p->px); free(p); } }
static void state_drop(c2d_state *s) { c2d_paint_unref(s->fill_p); c2d_paint_unref(s->stroke_p); mask_unref(s->clip); }
static void state_init(c2d_state *s) {
    memset(s, 0, sizeof *s); s->m.a = s->m.d = 1; s->fill = s->stroke = 0xff000000u; s->lw = 1; s->miter = 10; s->alpha = 1; s->smooth = 1; s->font_px = 10; s->font = FONT_SANS;
}
void c2d_reset(c2d *c) {
    while (c->nstack) state_drop(&c->stack[--c->nstack]);
    state_drop(&c->st); state_init(&c->st); c->P.n = c->P.ns = 0; c->has_pt = 0;
    if (c->px) memset(c->px, 0, (size_t)c->w * c->h * 4);
}
int c2d_resize(c2d *c, int w, int h) {
    if (w < 0) w = 0; if (h < 0) h = 0; if (w > 16384) w = 16384; if (h > 16384) h = 16384;
    if ((uint64_t)w * h > MAXPX) w = h = 0;
    if (w != c->w || h != c->h) {
        uint8_t *n = calloc((size_t)w * h + 1, 4); if (!n) return 0;
        free(c->px); c->px = n; c->w = w; c->h = h;
    }
    c2d_reset(c); return 1;
}
c2d *c2d_new(int w, int h) {
    c2d *c = calloc(1, sizeof *c); if (!c) return 0;
    c->w = c->h = -1; state_init(&c->st); if (!c2d_resize(c, w, h)) { free(c); return 0; }
    return c;
}
void c2d_free(c2d *c) {
    if (!c) return; while (c->nstack) state_drop(&c->stack[--c->nstack]); state_drop(&c->st);
    free(c->stack); free(c->P.p); free(c->P.start); free(c->P.closed); free(c->px); free(c);
}
int c2d_width(const c2d *c) { return c->w; }
int c2d_height(const c2d *c) { return c->h; }
uint8_t *c2d_pixels(c2d *c) { return c->px; }
c2d_state *c2d_st(c2d *c) { return &c->st; }
void c2d_save(c2d *c) {
    if (c->nstack >= 1024) return;
    if (c->nstack == c->capstack) { int n = c->capstack ? c->capstack * 2 : 4; c2d_state *s = realloc(c->stack, (size_t)n * sizeof *s); if (!s) return; c->stack = s; c->capstack = n; }
    c2d_state *s = &c->stack[c->nstack++]; *s = c->st; c2d_paint_ref(s->fill_p); c2d_paint_ref(s->stroke_p); if (s->clip) s->clip->ref++;
}
void c2d_restore(c2d *c) { if (!c->nstack) return; state_drop(&c->st); c->st = c->stack[--c->nstack]; }

static c2d_paint *paint_new(int type) { c2d_paint *p = calloc(1, sizeof *p); if (p) { p->ref = 1; p->type = type; p->m.a = p->m.d = 1; } return p; }
c2d_paint *c2d_gradient(int type, const float *v) { c2d_paint *p = paint_new(type); if (p) memcpy(p->p, v, (size_t)(type == C2D_RADIAL ? 6 : type == C2D_LINEAR ? 4 : 3) * sizeof *v); return p; }
c2d_paint *c2d_pattern(const uint8_t *rgba, int w, int h, int rx, int ry) {
    if (w <= 0 || h <= 0 || (uint64_t)w * h > MAXPX) return 0;
    c2d_paint *p = paint_new(C2D_PATTERN); if (!p) return 0;
    p->px = malloc((size_t)w * h * 4); if (!p->px) { free(p); return 0; }
    memcpy(p->px, rgba, (size_t)w * h * 4); p->w = w; p->h = h; p->rx = rx; p->ry = ry; return p;
}
void c2d_paint_stop(c2d_paint *p, float off, uint32_t argb) {
    if (p->n >= 256) return;
    if (p->n == p->cap) {
        int n = p->cap ? p->cap * 2 : 4;
        float *o = realloc(p->off, (size_t)n * sizeof *o); if (!o) return; p->off = o;
        uint32_t *col = realloc(p->col, (size_t)n * sizeof *col); if (!col) return; p->col = col; p->cap = n;
    }
    int i = p->n; while (i && p->off[i - 1] > off) { p->off[i] = p->off[i - 1]; p->col[i] = p->col[i - 1]; i--; }
    p->off[i] = off; p->col[i] = argb; p->n++;
}
void c2d_paint_matrix(c2d_paint *p, c2d_mat m) { p->m = m; }
void c2d_set_paint(c2d *c, int stroke, c2d_paint *p) {
    c2d_paint **s = stroke ? &c->st.stroke_p : &c->st.fill_p; c2d_paint_ref(p); c2d_paint_unref(*s); *s = p;
}

static uint32_t stop_color(const c2d_paint *p, float t) {
    if (!p->n) return 0;
    if (!(t > p->off[0])) return p->col[0];
    for (int i = 1; i < p->n; i++) if (t < p->off[i]) {
        float f = (t - p->off[i - 1]) / (p->off[i] - p->off[i - 1]); uint32_t a = p->col[i - 1], b = p->col[i], r = 0;
        for (int sh = 0; sh < 32; sh += 8) r |= (uint32_t)(((a >> sh) & 255) + f * ((int)((b >> sh) & 255) - (int)((a >> sh) & 255)) + .5f) << sh;
        return r;
    }
    return p->col[p->n - 1];
}
static uint32_t rgba_argb(const uint8_t *q) { return (uint32_t)q[3] << 24 | (uint32_t)q[0] << 16 | (uint32_t)q[1] << 8 | q[2]; }
static int wrap(int v, int n) { v %= n; return v < 0 ? v + n : v; }
typedef struct { uint32_t argb; const c2d_paint *p; c2d_mat inv; } src_t;
static uint32_t shade(const src_t *s, float x, float y) {
    const c2d_paint *p = s->p; if (!p) return s->argb;
    pt u = map(s->inv, x, y); float t = 0;
    switch (p->type) {
    case C2D_PATTERN: {
        int ix = (int)floorf(u.x), iy = (int)floorf(u.y);
        if ((!p->rx && (ix < 0 || ix >= p->w)) || (!p->ry && (iy < 0 || iy >= p->h))) return 0;
        return rgba_argb(p->px + ((size_t)wrap(iy, p->h) * p->w + wrap(ix, p->w)) * 4); }
    case C2D_LINEAR: {
        float dx = p->p[2] - p->p[0], dy = p->p[3] - p->p[1], l = dx * dx + dy * dy; if (!(l > 0)) return 0;
        t = ((u.x - p->p[0]) * dx + (u.y - p->p[1]) * dy) / l; break; }
    case C2D_CONIC: {
        t = (atan2f(u.y - p->p[2], u.x - p->p[1]) - p->p[0]) / (2 * PI); t -= floorf(t); break; }
    default: {
        float x0 = p->p[0], y0 = p->p[1], r0 = p->p[2], dx = p->p[3] - x0, dy = p->p[4] - y0, dr = p->p[5] - r0;
        float px = u.x - x0, py = u.y - y0, A = dx * dx + dy * dy - dr * dr, B = px * dx + py * dy + r0 * dr, C = px * px + py * py - r0 * r0;
        if (fabsf(A) < 1e-6f) { if (fabsf(B) < 1e-6f) return 0; t = C / (2 * B); }
        else { float D = B * B - A * C; if (D < 0) return 0; float q = sqrtf(D), t1 = (B + q) / A, t2 = (B - q) / A; t = t1 > t2 ? t1 : t2; if (r0 + t * dr < 0) t = t1 > t2 ? t2 : t1; }
        if (r0 + t * dr < 0) return 0; break; }
    }
    return stop_color(p, t);
}
static int make_src(const c2d *c, int stroke, src_t *s) {
    const c2d_paint *p = stroke ? c->st.stroke_p : c->st.fill_p; s->p = p; s->argb = stroke ? c->st.stroke : c->st.fill;
    if (!p) return 1;
    c2d_mat m = c->st.m, n = p->m, t = { m.a * n.a + m.c * n.b, m.b * n.a + m.d * n.b, m.a * n.c + m.c * n.d, m.b * n.c + m.d * n.d, m.a * n.e + m.c * n.f + m.e, m.b * n.e + m.d * n.f + m.f };
    return invert(t, &s->inv);
}

static float blend1(int op, float s, float d) {
    switch (op) {
    case C2D_MULTIPLY: return s * d;
    case C2D_SCREEN: return s + d - s * d;
    case C2D_OVERLAY: return d <= .5f ? 2 * s * d : 1 - 2 * (1 - s) * (1 - d);
    case C2D_HARD_LIGHT: return s <= .5f ? 2 * s * d : 1 - 2 * (1 - s) * (1 - d);
    case C2D_DARKEN: return s < d ? s : d;
    case C2D_LIGHTEN: return s > d ? s : d;
    case C2D_DIFFERENCE: return fabsf(s - d);
    case C2D_EXCLUSION: return s + d - 2 * s * d;
    default: return s;
    }
}
static void composite(uint8_t *q, uint32_t argb, float a, int op) {
    float sa = a * (float)(argb >> 24) / 255.f;
    if (op == C2D_SRC_OVER) {
        if (sa <= 0.002f) return;
        if (sa >= 0.999f) { q[0] = (uint8_t)(argb >> 16); q[1] = (uint8_t)(argb >> 8); q[2] = (uint8_t)argb; q[3] = 255; return; }
    }
    float da = q[3] / 255.f, sc[3] = { ((argb >> 16) & 255) / 255.f, ((argb >> 8) & 255) / 255.f, (argb & 255) / 255.f }, fa = 1, fb = 1 - sa;
    switch (op) {
    case C2D_SRC_IN: fa = da; fb = 0; break;
    case C2D_SRC_OUT: fa = 1 - da; fb = 0; break;
    case C2D_SRC_ATOP: fa = da; fb = 1 - sa; break;
    case C2D_DST_OVER: fa = 1 - da; fb = 1; break;
    case C2D_DST_IN: fa = 0; fb = sa; break;
    case C2D_DST_OUT: fa = 0; fb = 1 - sa; break;
    case C2D_DST_ATOP: fa = 1 - da; fb = sa; break;
    case C2D_LIGHTER: fa = 1; fb = 1; break;
    case C2D_COPY: fa = 1; fb = 0; break;
    case C2D_XOR: fa = 1 - da; fb = 1 - sa; break;
    default: break;
    }
    if (op >= C2D_MULTIPLY) for (int i = 0; i < 3; i++) sc[i] = (1 - da) * sc[i] + da * blend1(op, sc[i], q[i] / 255.f);
    float ra = sa * fa + da * fb; if (ra > 1) ra = 1;
    if (ra <= 0.002f) { q[0] = q[1] = q[2] = q[3] = 0; return; }
    for (int i = 0; i < 3; i++) { float v = (sc[i] * sa * fa + q[i] / 255.f * da * fb) / ra; q[i] = (uint8_t)((v > 1 ? 1 : v) * 255 + .5f); }
    q[3] = (uint8_t)(ra * 255 + .5f);
}
static int unbounded(int op) { return op == C2D_SRC_IN || op == C2D_SRC_OUT || op == C2D_DST_IN || op == C2D_DST_ATOP || op == C2D_COPY; }

typedef struct { float x0, y0, x1, y1; } edge;
typedef struct { edge *e; uint32_t n, cap; float minx, miny, maxx, maxy; } edges;
static void e_init(edges *E) { memset(E, 0, sizeof *E); E->minx = E->miny = 1e30f; E->maxx = E->maxy = -1e30f; }
static void e_add(edges *E, pt a, pt b) {
    if (!(a.x - a.x == 0 && a.y - a.y == 0 && b.x - b.x == 0 && b.y - b.y == 0)) return;
    float lo = a.x < b.x ? a.x : b.x, hi = a.x > b.x ? a.x : b.x;
    if (lo < E->minx) E->minx = lo; if (hi > E->maxx) E->maxx = hi;
    lo = a.y < b.y ? a.y : b.y; hi = a.y > b.y ? a.y : b.y;
    if (lo < E->miny) E->miny = lo; if (hi > E->maxy) E->maxy = hi;
    if (a.y == b.y) return;
    if (E->n == E->cap) { uint32_t nc = E->cap ? E->cap * 2 : 64; if (nc > MAXPTS * 4) return; edge *q = realloc(E->e, nc * sizeof *q); if (!q) return; E->e = q; E->cap = nc; }
    edge *e = &E->e[E->n++]; e->x0 = a.x; e->y0 = a.y; e->x1 = b.x; e->y1 = b.y;
}
static void acc_line(float *a, float xa, float xb, float d) {
    float x0 = xa < xb ? xa : xb, x1 = xa < xb ? xb : xa;
    int i0 = (int)x0, i1 = (int)ceilf(x1);
    if (i1 <= i0 + 1) { float xm = .5f * (xa + xb) - i0; a[i0] += d - d * xm; a[i0 + 1] += d * xm; return; }
    float s = 1 / (x1 - x0), f0 = x0 - i0, a0 = .5f * s * (1 - f0) * (1 - f0), f1 = x1 - i1 + 1, am = .5f * s * f1 * f1;
    a[i0] += d * a0;
    if (i1 == i0 + 2) a[i0 + 1] += d * (1 - a0 - am);
    else {
        float a1 = s * (1.5f - f0); a[i0 + 1] += d * (a1 - a0);
        for (int i = i0 + 2; i < i1 - 1; i++) a[i] += d * s;
        a[i1 - 1] += d * (1 - a1 - (i1 - i0 - 3) * s - am);
    }
    a[i1] += d * am;
}
typedef void (*rowfn)(void *ctx, int y, const uint8_t *cov);
static void raster(const edges *E, int evenodd, int x0, int y0, int x1, int y1, rowfn row, void *ctx) {
    int w = x1 - x0; if (w <= 0 || y1 <= y0) return;
    size_t stride = (size_t)w + 2;
    float *acc = calloc(stride * BAND, sizeof *acc); uint8_t *cov = malloc((size_t)w);
    if (!acc || !cov) { free(acc); free(cov); return; }
    for (int by = y0; by < y1; by += BAND) {
        int bh = y1 - by < BAND ? y1 - by : BAND;
        for (uint32_t i = 0; i < E->n; i++) {
            float ax = E->e[i].x0 - x0, ay = E->e[i].y0 - by, bx = E->e[i].x1 - x0, ey = E->e[i].y1 - by, dir = 1;
            if (ay > ey) { float t = ax; ax = bx; bx = t; t = ay; ay = ey; ey = t; dir = -1; }
            if (ey <= 0 || ay >= bh) continue;
            float dxdy = (bx - ax) / (ey - ay);
            if (ay < 0) { ax -= ay * dxdy; ay = 0; }
            if (ey > bh) ey = (float)bh;
            for (int y = (int)ay; y < ey; y++) {
                float ya = ay > y ? ay : (float)y, yb = ey < y + 1 ? ey : (float)(y + 1), d = (yb - ya) * dir;
                float xa = ax + (ya - ay) * dxdy, xb = ax + (yb - ay) * dxdy;
                float *a = acc + stride * y;
                if (xa > xb) { float t = xa; xa = xb; xb = t; }
                if (xb <= 0) a[0] += d;
                else if (xa >= w) a[w] += d;
                else {
                    if (xa < 0) { float part = d * (-xa / (xb - xa)); a[0] += part; d -= part; xa = 0; }
                    if (xb > w) { float part = d * ((xb - w) / (xb - xa)); a[w] += part; d -= part; xb = (float)w; }
                    if (xa < 0) xa = 0; if (xb > w) xb = (float)w;
                    acc_line(a, xa, xb, d);
                }
            }
        }
        for (int y = 0; y < bh; y++) {
            float *a = acc + stride * y, s = 0;
            for (int x = 0; x < w; x++) {
                s += a[x]; float v = fabsf(s);
                if (evenodd) { v = fmodf(v, 2); if (v > 1) v = 2 - v; } else if (v > 1) v = 1;
                cov[x] = (uint8_t)(v * 255 + .5f);
            }
            row(ctx, by + y, cov);
        }
        memset(acc, 0, stride * BAND * sizeof *acc);
    }
    free(acc); free(cov);
}
static int bounds(const c2d *c, const edges *E, int *x0, int *y0, int *x1, int *y1) {
    if (!(E->maxx > E->minx && E->maxy > E->miny)) return 0;
    *x0 = E->minx <= 0 ? 0 : E->minx >= c->w ? c->w : (int)E->minx; *x1 = E->maxx >= c->w ? c->w : E->maxx <= 0 ? 0 : (int)ceilf(E->maxx);
    *y0 = E->miny <= 0 ? 0 : E->miny >= c->h ? c->h : (int)E->miny; *y1 = E->maxy >= c->h ? c->h : E->maxy <= 0 ? 0 : (int)ceilf(E->maxy);
    return *x1 > *x0 && *y1 > *y0;
}
typedef struct { c2d *c; const src_t *s; int x0, x1; float alpha; int op; } paint_ctx;
static void row_paint(void *ctx, int y, const uint8_t *cov) {
    paint_ctx *P = ctx; c2d *c = P->c; const uint8_t *clip = c->st.clip ? c->st.clip->a + (size_t)y * c->w : 0;
    int all = unbounded(P->op), from = all ? 0 : P->x0, to = all ? c->w : P->x1;
    for (int x = from; x < to; x++) {
        int k = x >= P->x0 && x < P->x1 && cov ? cov[x - P->x0] : 0;
        if (!all && !k) continue;
        float cl = clip ? clip[x] / 255.f : 1; if (cl <= 0) continue;
        uint32_t col = k ? shade(P->s, x + .5f, y + .5f) : 0;
        uint8_t *q = c->px + ((size_t)y * c->w + x) * 4;
        if (P->op == C2D_SRC_OVER) composite(q, col, k / 255.f * P->alpha * cl, P->op);
        else {
            uint8_t old[4]; memcpy(old, q, 4); composite(q, col, P->alpha * (all && !k ? 0 : 1), P->op);
            float t = cl * (all ? 1 : k / 255.f);
            if (t < 1) for (int i = 0; i < 4; i++) q[i] = (uint8_t)(old[i] + (q[i] - old[i]) * t + .5f);
        }
    }
}
typedef struct { uint8_t *m; int w, x0, y0, mx0, my0, mw, mh; } mask_ctx;
static void row_mask(void *ctx, int y, const uint8_t *cov) { mask_ctx *M = ctx; int my = y - M->my0; if (my >= 0 && my < M->mh) memcpy(M->m + (size_t)my * M->mw + (M->x0 - M->mx0), cov, (size_t)M->w); }
static void box_blur(uint8_t *m, int w, int h, int r, uint8_t *tmp) {
    for (int pass = 0; pass < 2; pass++) {
        int lines = pass ? w : h, len = pass ? h : w, step = pass ? w : 1;
        for (int l = 0; l < lines; l++) {
            uint8_t *p = m + (pass ? (size_t)l : (size_t)l * w); uint32_t sum = 0;
            for (int i = 0; i < len; i++) tmp[i] = p[(size_t)i * step];
            for (int i = 0; i <= r && i < len; i++) sum += tmp[i];
            for (int i = 0; i < len; i++) {
                p[(size_t)i * step] = (uint8_t)(sum / (2 * r + 1));
                if (i + r + 1 < len) sum += tmp[i + r + 1]; if (i - r >= 0) sum -= tmp[i - r];
            }
        }
    }
}
static int has_shadow(const c2d_state *s) { return (s->shadow >> 24) && (s->blur > 0 || s->sdx != 0 || s->sdy != 0); }
static void shadow(c2d *c, const edges *E, int evenodd) {
    int r = c->st.blur > 0 ? (int)(c->st.blur / 2 + .5f) : 0; if (r > 100) r = 100;
    float minx = E->minx - 2 * r, maxx = E->maxx + 2 * r, miny = E->miny - 2 * r, maxy = E->maxy + 2 * r;
    float lx = -c->st.sdx - 2 * r, hx = c->w - c->st.sdx + 2 * r, ly = -c->st.sdy - 2 * r, hy = c->h - c->st.sdy + 2 * r;
    if (minx < lx) minx = lx; if (maxx > hx) maxx = hx; if (miny < ly) miny = ly; if (maxy > hy) maxy = hy;
    if (!(maxx > minx && maxy > miny) || (double)(maxx - minx) * (maxy - miny) > MAXPX) return;
    mask_ctx M; M.mx0 = (int)floorf(minx); M.my0 = (int)floorf(miny); M.mw = (int)ceilf(maxx) - M.mx0; M.mh = (int)ceilf(maxy) - M.my0; M.x0 = M.mx0; M.w = M.mw;
    M.m = calloc((size_t)M.mw * M.mh, 1); uint8_t *tmp = malloc((size_t)(M.mw > M.mh ? M.mw : M.mh)); if (!M.m || !tmp) { free(M.m); free(tmp); return; }
    raster(E, evenodd, M.mx0, M.my0, M.mx0 + M.mw, M.my0 + M.mh, row_mask, &M);
    if (r) { box_blur(M.m, M.mw, M.mh, r, tmp); box_blur(M.m, M.mw, M.mh, r, tmp); }
    int ox = (int)lrintf(c->st.sdx), oy = (int)lrintf(c->st.sdy);
    for (int y = 0; y < M.mh; y++) {
        int dy = M.my0 + y + oy; if (dy < 0 || dy >= c->h) continue;
        const uint8_t *clip = c->st.clip ? c->st.clip->a + (size_t)dy * c->w : 0;
        for (int x = 0; x < M.mw; x++) {
            int dx = M.mx0 + x + ox; uint8_t k = M.m[(size_t)y * M.mw + x]; if (!k || dx < 0 || dx >= c->w) continue;
            composite(c->px + ((size_t)dy * c->w + dx) * 4, c->st.shadow, k / 255.f * c->st.alpha * (clip ? clip[dx] / 255.f : 1), C2D_SRC_OVER);
        }
    }
    free(M.m); free(tmp);
}
static void paint_edges(c2d *c, const edges *E, int evenodd, int stroke) {
    src_t s; if (!make_src(c, stroke, &s)) return;
    if (has_shadow(&c->st)) shadow(c, E, evenodd);
    int op = c->st.comp, x0 = 0, y0 = 0, x1 = 0, y1 = 0, any = bounds(c, E, &x0, &y0, &x1, &y1);
    paint_ctx P = { c, &s, x0, any ? x1 : x0, c->st.alpha, op };
    if (any) raster(E, evenodd, x0, y0, x1, y1, row_paint, &P);
    if (unbounded(op)) for (int y = 0; y < c->h; y++) if (!any || y < y0 || y >= y1) row_paint(&P, y, 0);
}

static void p_start(path *P, pt q) {
    if (P->ns && P->n - P->start[P->ns - 1] == 1) { P->p[P->n - 1] = q; P->closed[P->ns - 1] = 0; return; }
    if (P->n >= MAXPTS) return;
    if (P->ns == P->scap) {
        uint32_t n = P->scap ? P->scap * 2 : 8; uint32_t *s = realloc(P->start, n * sizeof *s); if (!s) return; P->start = s;
        uint8_t *cl = realloc(P->closed, n); if (!cl) return; P->closed = cl; P->scap = n;
    }
    if (P->n == P->cap) { uint32_t n = P->cap ? P->cap * 2 : 32; pt *p = realloc(P->p, n * sizeof *p); if (!p) return; P->p = p; P->cap = n; }
    P->start[P->ns] = P->n; P->closed[P->ns] = 0; P->ns++; P->p[P->n++] = q;
}
static void p_add(path *P, pt q) {
    if (!P->ns) { p_start(P, q); return; }
    if (P->n >= MAXPTS) return;
    if (P->n == P->cap) { uint32_t n = P->cap ? P->cap * 2 : 32; pt *p = realloc(P->p, n * sizeof *p); if (!p) return; P->p = p; P->cap = n; }
    P->p[P->n++] = q;
}
static int finite2(float x, float y) { return x - x == 0 && y - y == 0; }
void c2d_begin(c2d *c) { c->P.n = c->P.ns = 0; c->has_pt = 0; }
typedef struct { path P; float ux, uy; int has_pt; } saved_path;
void *c2d_path_take(c2d *c) {
    saved_path *s = malloc(sizeof *s); if (!s) return 0;
    s->P = c->P; s->ux = c->ux; s->uy = c->uy; s->has_pt = c->has_pt; memset(&c->P, 0, sizeof c->P); c->has_pt = 0; return s;
}
void c2d_path_put(c2d *c, void *v) {
    saved_path *s = v; free(c->P.p); free(c->P.start); free(c->P.closed); c->P = s->P; c->ux = s->ux; c->uy = s->uy; c->has_pt = s->has_pt; free(s);
}
static void dev_move(c2d *c, pt q) { p_start(&c->P, q); c->ux = q.x; c->uy = q.y; c->has_pt = 1; }
static void dev_line(c2d *c, pt q) {
    if (!c->has_pt) { dev_move(c, q); return; }
    if (c->P.ns && c->P.closed[c->P.ns - 1]) { pt s = { c->ux, c->uy }; c->P.closed[c->P.ns - 1] |= 2; p_start(&c->P, s); }
    p_add(&c->P, q); c->ux = q.x; c->uy = q.y;
}
void c2d_move(c2d *c, float x, float y) { if (finite2(x, y)) dev_move(c, map(c->st.m, x, y)); }
void c2d_line(c2d *c, float x, float y) { if (finite2(x, y)) dev_line(c, map(c->st.m, x, y)); }
void c2d_close(c2d *c) {
    if (!c->has_pt || !c->P.ns) return; uint32_t s = c->P.start[c->P.ns - 1];
    c->P.closed[c->P.ns - 1] = 1; c->ux = c->P.p[s].x; c->uy = c->P.p[s].y;
}
static void flat(c2d *c, pt a, pt b, pt d, pt e, int depth) {
    float dx = e.x - a.x, dy = e.y - a.y, d1 = fabsf((b.x - e.x) * dy - (b.y - e.y) * dx), d2 = fabsf((d.x - e.x) * dy - (d.y - e.y) * dx);
    if (depth >= 10 || ((d1 + d2) * (d1 + d2) <= .25f * (dx * dx + dy * dy) && dx * dx + dy * dy > 1e-6f)) { dev_line(c, e); return; }
    pt ab = { (a.x + b.x) / 2, (a.y + b.y) / 2 }, bd = { (b.x + d.x) / 2, (b.y + d.y) / 2 }, de = { (d.x + e.x) / 2, (d.y + e.y) / 2 };
    pt l = { (ab.x + bd.x) / 2, (ab.y + bd.y) / 2 }, r = { (bd.x + de.x) / 2, (bd.y + de.y) / 2 }, m = { (l.x + r.x) / 2, (l.y + r.y) / 2 };
    if (depth >= 4 && fabsf(m.x - a.x) + fabsf(m.y - a.y) < .1f && fabsf(e.x - m.x) + fabsf(e.y - m.y) < .1f) { dev_line(c, e); return; }
    flat(c, a, ab, l, m, depth + 1); flat(c, m, r, de, e, depth + 1);
}
void c2d_bezier(c2d *c, float x1, float y1, float x2, float y2, float x, float y) {
    if (!finite2(x1, y1) || !finite2(x2, y2) || !finite2(x, y)) return;
    pt b = map(c->st.m, x1, y1), d = map(c->st.m, x2, y2), e = map(c->st.m, x, y);
    if (!c->has_pt) dev_move(c, b);
    pt a = { c->ux, c->uy }; flat(c, a, b, d, e, 0);
}
void c2d_quad(c2d *c, float cx, float cy, float x, float y) {
    if (!finite2(cx, cy) || !finite2(x, y)) return;
    pt q = map(c->st.m, cx, cy), e = map(c->st.m, x, y);
    if (!c->has_pt) dev_move(c, q);
    pt a = { c->ux, c->uy }, b = { a.x + (q.x - a.x) * 2 / 3, a.y + (q.y - a.y) * 2 / 3 }, d = { e.x + (q.x - e.x) * 2 / 3, e.y + (q.y - e.y) * 2 / 3 };
    flat(c, a, b, d, e, 0);
}
void c2d_rect(c2d *c, float x, float y, float w, float h) {
    if (!finite2(x, y) || !finite2(w, h)) return;
    c2d_move(c, x, y); c2d_line(c, x + w, y); c2d_line(c, x + w, y + h); c2d_line(c, x, y + h); c2d_close(c); c2d_move(c, x, y);
}
static void arc_pts(c2d *c, float x, float y, float rx, float ry, float rot, float a0, float sweep) {
    float rdev = (rx > ry ? rx : ry) * (mscale(c->st.m) + 1e-6f), step = rdev > 1 ? 2 * acosf(1 - .2f / (rdev < .2f ? .2f : rdev)) : PI / 4;
    if (!(step > .005f)) step = .005f; if (step > PI / 4) step = PI / 4;
    int n = (int)ceilf(fabsf(sweep) / step); if (n < 1) n = 1; if (n > 2048) n = 2048;
    float cr = cosf(rot), sr = sinf(rot);
    for (int i = 0; i <= n; i++) {
        float a = a0 + sweep * i / n, ex = rx * cosf(a), ey = ry * sinf(a);
        dev_line(c, map(c->st.m, x + ex * cr - ey * sr, y + ex * sr + ey * cr));
    }
}
void c2d_ellipse(c2d *c, float x, float y, float rx, float ry, float rot, float a0, float a1, int ccw) {
    if (!finite2(x, y) || !finite2(rx, ry) || !finite2(a0, a1) || !finite2(rot, 0) || rx < 0 || ry < 0) return;
    float sweep = a1 - a0, tau = 2 * PI;
    if (!ccw) { if (sweep >= tau) sweep = tau; else { sweep = fmodf(sweep, tau); if (sweep < 0) sweep += tau; } }
    else { if (sweep <= -tau) sweep = -tau; else { sweep = fmodf(sweep, tau); if (sweep > 0) sweep -= tau; } }
    arc_pts(c, x, y, rx, ry, rot, a0, sweep);
}
void c2d_round_rect(c2d *c, float x, float y, float w, float h, const float rr[4]) {
    if (!finite2(x, y) || !finite2(w, h)) return;
    if (w < 0) x += w, w = -w; if (h < 0) y += h, h = -h;
    float r[4], f = 1; for (int i = 0; i < 4; i++) r[i] = rr[i] > 0 ? rr[i] : 0;
    if (r[0] + r[1] > w) f = fminf(f, w / (r[0] + r[1])); if (r[3] + r[2] > w) f = fminf(f, w / (r[3] + r[2]));
    if (r[0] + r[3] > h) f = fminf(f, h / (r[0] + r[3])); if (r[1] + r[2] > h) f = fminf(f, h / (r[1] + r[2]));
    for (int i = 0; i < 4; i++) r[i] *= f;
    c2d_move(c, x + r[0], y);
    arc_pts(c, x + w - r[1], y + r[1], r[1], r[1], 0, -PI / 2, PI / 2);
    arc_pts(c, x + w - r[2], y + h - r[2], r[2], r[2], 0, 0, PI / 2);
    arc_pts(c, x + r[3], y + h - r[3], r[3], r[3], 0, PI / 2, PI / 2);
    arc_pts(c, x + r[0], y + r[0], r[0], r[0], 0, PI, PI / 2);
    c2d_close(c); c2d_move(c, x, y);
}
void c2d_arc_to(c2d *c, float x1, float y1, float x2, float y2, float r) {
    if (!finite2(x1, y1) || !finite2(x2, y2) || !finite2(r, 0) || r < 0) return;
    if (!c->has_pt) { c2d_move(c, x1, y1); return; }
    c2d_mat inv; if (!invert(c->st.m, &inv)) return;
    pt p0 = map(inv, c->ux, c->uy);
    float ax = p0.x - x1, ay = p0.y - y1, bx = x2 - x1, by = y2 - y1, la = sqrtf(ax * ax + ay * ay), lb = sqrtf(bx * bx + by * by);
    float cross = ax * by - ay * bx;
    if (la < 1e-6f || lb < 1e-6f || r == 0 || fabsf(cross) < 1e-6f * la * lb) { c2d_line(c, x1, y1); return; }
    ax /= la; ay /= la; bx /= lb; by /= lb;
    float ang = acosf(fmaxf(-1, fminf(1, ax * bx + ay * by))), t = r / tanf(ang / 2), mx = ax + bx, my = ay + by, ml = sqrtf(mx * mx + my * my), dc = r / sinf(ang / 2);
    float cx = x1 + mx / ml * dc, cy = y1 + my / ml * dc, a0 = atan2f(y1 + ay * t - cy, x1 + ax * t - cx), a1 = atan2f(y1 + by * t - cy, x1 + bx * t - cx), sw = a1 - a0;
    while (sw > PI) sw -= 2 * PI; while (sw < -PI) sw += 2 * PI;
    c2d_line(c, x1 + ax * t, y1 + ay * t); arc_pts(c, cx, cy, r, r, 0, a0, sw);
}

static void path_edges(const path *P, edges *E) {
    for (uint32_t s = 0; s < P->ns; s++) {
        uint32_t a = P->start[s], b = s + 1 < P->ns ? P->start[s + 1] : P->n; if (b - a < 2) continue;
        for (uint32_t i = a; i + 1 < b; i++) e_add(E, P->p[i], P->p[i + 1]);
        e_add(E, P->p[b - 1], P->p[a]);
    }
}
void c2d_fill(c2d *c, int evenodd) { edges E; e_init(&E); path_edges(&c->P, &E); paint_edges(c, &E, evenodd, 0); free(E.e); }

static void poly(edges *E, pt *p, int n) {
    float area = 0; for (int i = 0; i < n; i++) { pt a = p[i], b = p[(i + 1) % n]; area += a.x * b.y - b.x * a.y; }
    for (int i = 0; i < n; i++) { if (area >= 0) e_add(E, p[i], p[(i + 1) % n]); else e_add(E, p[(i + 1) % n], p[i]); }
}
static void disc(edges *E, pt c, float r) {
    pt p[64]; int n = r < 2 ? 8 : r < 8 ? 16 : r < 40 ? 32 : 64;
    for (int i = 0; i < n; i++) { float a = 2 * PI * i / n; p[i].x = c.x + r * cosf(a); p[i].y = c.y + r * sinf(a); }
    poly(E, p, n);
}
static void join_at(edges *E, pt a, pt v, pt b, float hw, int join, float miter) {
    float ux = v.x - a.x, uy = v.y - a.y, wx = b.x - v.x, wy = b.y - v.y, lu = sqrtf(ux * ux + uy * uy), lw = sqrtf(wx * wx + wy * wy);
    if (lu < 1e-4f || lw < 1e-4f) return;
    ux /= lu; uy /= lu; wx /= lw; wy /= lw;
    float cross = ux * wy - uy * wx;
    if (fabsf(cross) < 1e-4f && ux * wx + uy * wy > 0) return;
    if (join == 1) { disc(E, v, hw); return; }
    float s = cross > 0 ? -hw : hw;
    pt p1 = { v.x - uy * s, v.y + ux * s }, p2 = { v.x - wy * s, v.y + wx * s };
    float dot = ux * wx + uy * wy, ratio2 = 2 / fmaxf(1 + dot, 1e-6f);
    if (join == 0 && ratio2 <= miter * miter && 1 + dot > 1e-4f) {
        float nx = -uy - wy, ny = ux + wx, k = s / (1 + dot);
        pt q[4] = { v, p1, { v.x + nx * k, v.y + ny * k }, p2 }; poly(E, q, 4);
    } else { pt t[3] = { v, p1, p2 }; poly(E, t, 3); }
}
static void stroke_line(edges *E, const pt *p, uint32_t n, int closed, float hw, int cap, int join, float miter) {
    pt *q = malloc((n + 1) * sizeof *q); if (!q) return; uint32_t m = 0;
    for (uint32_t i = 0; i < n; i++) if (!m || fabsf(p[i].x - q[m - 1].x) + fabsf(p[i].y - q[m - 1].y) > 1e-3f) q[m++] = p[i];
    if (closed && m > 1 && fabsf(q[0].x - q[m - 1].x) + fabsf(q[0].y - q[m - 1].y) <= 1e-3f) m--;
    if (m == 1 && n > 1 && cap == 1) disc(E, q[0], hw);
    if (m < 2) { free(q); return; }
    for (uint32_t i = 0; i + 1 < m + (closed ? 1u : 0u); i++) {
        pt a = q[i], b = q[(i + 1) % m]; float dx = b.x - a.x, dy = b.y - a.y, l = sqrtf(dx * dx + dy * dy);
        dx /= l; dy /= l;
        if (cap == 2 && !closed) { if (!i) a.x -= dx * hw, a.y -= dy * hw; if (i == m - 2) b.x += dx * hw, b.y += dy * hw; }
        pt r[4] = { { a.x - dy * hw, a.y + dx * hw }, { b.x - dy * hw, b.y + dx * hw }, { b.x + dy * hw, b.y - dx * hw }, { a.x + dy * hw, a.y - dx * hw } };
        poly(E, r, 4);
    }
    for (uint32_t i = closed ? 0 : 1; i < m - (closed ? 0 : 1); i++) join_at(E, q[(i + m - 1) % m], q[i], q[(i + 1) % m], hw, join, miter);
    if (cap == 1 && !closed) { disc(E, q[0], hw); disc(E, q[m - 1], hw); }
    free(q);
}
static void stroke_dashed(edges *E, const pt *p, uint32_t n, int closed, float hw, const c2d_state *st, float sc) {
    float total = 0; for (int i = 0; i < st->ndash; i++) total += st->dash[i] * sc;
    if (!(total > .5f)) { stroke_line(E, p, n, closed, hw, st->cap, st->join, st->miter); return; }
    float off = fmodf(st->dashoff * sc, total); if (off < 0) off += total;
    int k = 0; while (off >= st->dash[k] * sc && st->dash[k] * sc >= 0) { off -= st->dash[k] * sc; k = (k + 1) % st->ndash; if (off <= 0) break; }
    float left = st->dash[k] * sc - off;
    uint32_t cap_ = 16, m = 0, budget = 20000; pt *seg = malloc(cap_ * sizeof *seg); if (!seg) return;
    uint32_t lines = closed ? n : n - 1;
    if (!(k & 1)) seg[m++] = p[0];
    for (uint32_t i = 0; i < lines; i++) {
        pt a = p[i], b = p[(i + 1) % n]; float dx = b.x - a.x, dy = b.y - a.y, l = sqrtf(dx * dx + dy * dy), at = 0;
        while (l - at > left && budget) {
            budget--; at += left; pt q = { a.x + dx * at / l, a.y + dy * at / l };
            if (!(k & 1)) { seg[m++] = q; stroke_line(E, seg, m, 0, hw, st->cap, st->join, st->miter); m = 0; }
            k = (k + 1) % st->ndash; left = st->dash[k] * sc;
            if (!(k & 1)) seg[m++] = q;
        }
        left -= l - at;
        if (!(k & 1)) {
            if (m + 2 > cap_) { pt *s = realloc(seg, (size_t)cap_ * 2 * sizeof *s); if (!s) break; seg = s; cap_ *= 2; }
            seg[m++] = b;
        }
    }
    if (m > 1) stroke_line(E, seg, m, 0, hw, st->cap, st->join, st->miter);
    free(seg);
}
static void stroke_edges(const c2d *c, const path *P, edges *E) {
    float sc = mscale(c->st.m), hw = c->st.lw * sc / 2; if (!(hw > 0)) return;
    if (hw > 4000) hw = 4000;
    for (uint32_t s = 0; s < P->ns; s++) {
        uint32_t a = P->start[s], b = s + 1 < P->ns ? P->start[s + 1] : P->n; if (b - a < 2) continue;
        int closed = P->closed[s] & 1;
        if (c->st.ndash) stroke_dashed(E, P->p + a, b - a, closed, hw, &c->st, sc);
        else stroke_line(E, P->p + a, b - a, closed, hw, c->st.cap, c->st.join, c->st.miter);
    }
}
void c2d_stroke(c2d *c) { edges E; e_init(&E); stroke_edges(c, &c->P, &E); paint_edges(c, &E, 0, 1); free(E.e); }

typedef struct { uint8_t *a; const uint8_t *old; int w, x0, x1; } clip_ctx;
static void row_clip(void *ctx, int y, const uint8_t *cov) {
    clip_ctx *C = ctx; size_t o = (size_t)y * C->w;
    for (int x = C->x0; x < C->x1; x++) C->a[o + x] = C->old ? (uint8_t)((cov[x - C->x0] * C->old[o + x] + 127) / 255) : cov[x - C->x0];
}
void c2d_clip(c2d *c, int evenodd) {
    c2d_mask *m = calloc(1, sizeof *m + (size_t)c->w * c->h); if (!m) return; m->ref = 1;
    edges E; e_init(&E); path_edges(&c->P, &E);
    int x0, y0, x1, y1; if (bounds(c, &E, &x0, &y0, &x1, &y1)) { clip_ctx C = { m->a, c->st.clip ? c->st.clip->a : 0, c->w, x0, x1 }; raster(&E, evenodd, x0, y0, x1, y1, row_clip, &C); }
    free(E.e); mask_unref(c->st.clip); c->st.clip = m;
}
static int winding(const edges *E, float x, float y, int evenodd) {
    int w = 0, n = 0;
    for (uint32_t i = 0; i < E->n; i++) {
        const edge *e = &E->e[i]; if ((e->y0 <= y) == (e->y1 <= y)) continue;
        if (e->x0 + (y - e->y0) * (e->x1 - e->x0) / (e->y1 - e->y0) > x) { w += e->y1 > e->y0 ? 1 : -1; n++; }
    }
    return evenodd ? n & 1 : w != 0;
}
int c2d_point_in_path(c2d *c, float x, float y, int evenodd) { edges E; e_init(&E); path_edges(&c->P, &E); int r = winding(&E, x, y, evenodd); free(E.e); return r; }
int c2d_point_in_stroke(c2d *c, float x, float y) { edges E; e_init(&E); stroke_edges(c, &c->P, &E); int r = winding(&E, x, y, 0); free(E.e); return r; }

static int pixel_rect(const c2d *c, float x, float y, float w, float h, int *x0, int *y0, int *x1, int *y1) {
    if (c->st.m.b != 0 || c->st.m.c != 0) return 0;
    pt a = map(c->st.m, x, y), b = map(c->st.m, x + w, y + h);
    float l = fminf(a.x, b.x), r = fmaxf(a.x, b.x), t = fminf(a.y, b.y), u = fmaxf(a.y, b.y);
    if (l != floorf(l) || r != floorf(r) || t != floorf(t) || u != floorf(u)) return 0;
    *x0 = l < 0 ? 0 : l > c->w ? c->w : (int)l; *x1 = r < 0 ? 0 : r > c->w ? c->w : (int)r;
    *y0 = t < 0 ? 0 : t > c->h ? c->h : (int)t; *y1 = u < 0 ? 0 : u > c->h ? c->h : (int)u;
    return 1;
}
static void rect_edges(const c2d *c, float x, float y, float w, float h, edges *E) {
    pt q[4] = { map(c->st.m, x, y), map(c->st.m, x + w, y), map(c->st.m, x + w, y + h), map(c->st.m, x, y + h) };
    for (int i = 0; i < 4; i++) e_add(E, q[i], q[(i + 1) & 3]);
}
void c2d_fill_rect(c2d *c, float x, float y, float w, float h) {
    if (!finite2(x, y) || !finite2(w, h) || !w || !h) return;
    int x0, y0, x1, y1;
    if (!c->st.fill_p && !c->st.clip && c->st.alpha == 1 && (c->st.fill >> 24) == 255 && c->st.comp == C2D_SRC_OVER && !has_shadow(&c->st) && pixel_rect(c, x, y, w, h, &x0, &y0, &x1, &y1)) {
        if (x1 <= x0 || y1 <= y0) return;
        uint8_t v[4] = { (uint8_t)(c->st.fill >> 16), (uint8_t)(c->st.fill >> 8), (uint8_t)c->st.fill, 255 }; uint32_t w32; memcpy(&w32, v, 4);
        uint32_t *row = (uint32_t *)(void *)(c->px + ((size_t)y0 * c->w + x0) * 4);
        for (int i = 0; i < x1 - x0; i++) row[i] = w32;
        for (int yy = y0 + 1; yy < y1; yy++) memcpy(c->px + ((size_t)yy * c->w + x0) * 4, row, (size_t)(x1 - x0) * 4);
        return;
    }
    edges E; e_init(&E); rect_edges(c, x, y, w, h, &E); paint_edges(c, &E, 0, 0); free(E.e);
}
void c2d_stroke_rect(c2d *c, float x, float y, float w, float h) {
    if (!finite2(x, y) || !finite2(w, h) || (!w && !h)) return;
    path P = { 0 };
    p_start(&P, map(c->st.m, x, y));
    p_add(&P, map(c->st.m, x + w, y)); p_add(&P, map(c->st.m, x + w, y + h)); p_add(&P, map(c->st.m, x, y + h));
    if (P.ns) P.closed[0] = 1;
    edges E; e_init(&E); stroke_edges(c, &P, &E); paint_edges(c, &E, 0, 1); free(E.e); free(P.p); free(P.start); free(P.closed);
}
typedef struct { c2d *c; int x0, x1; } clear_ctx;
static void row_clear(void *ctx, int y, const uint8_t *cov) {
    clear_ctx *C = ctx; c2d *c = C->c; const uint8_t *clip = c->st.clip ? c->st.clip->a + (size_t)y * c->w : 0;
    for (int x = C->x0; x < C->x1; x++) {
        int k = cov[x - C->x0]; if (clip) k = (k * clip[x] + 127) / 255; if (!k) continue;
        uint8_t *q = c->px + ((size_t)y * c->w + x) * 4;
        if (k == 255) memset(q, 0, 4); else q[3] = (uint8_t)(q[3] * (255 - k) / 255);
    }
}
void c2d_clear_rect(c2d *c, float x, float y, float w, float h) {
    if (!finite2(x, y) || !finite2(w, h) || !w || !h) return;
    int x0, y0, x1, y1;
    if (!c->st.clip && pixel_rect(c, x, y, w, h, &x0, &y0, &x1, &y1)) {
        for (int yy = y0; yy < y1 && x1 > x0; yy++) memset(c->px + ((size_t)yy * c->w + x0) * 4, 0, (size_t)(x1 - x0) * 4);
        return;
    }
    edges E; e_init(&E); rect_edges(c, x, y, w, h, &E);
    if (bounds(c, &E, &x0, &y0, &x1, &y1)) { clear_ctx C = { c, x0, x1 }; raster(&E, 0, x0, y0, x1, y1, row_clear, &C); }
    free(E.e);
}

static uint32_t sample(const uint8_t *src, int sw, float u, float v, int lx, int ly, int hx, int hy, int smooth) {
    if (!smooth) {
        int x = (int)floorf(u), y = (int)floorf(v); x = x < lx ? lx : x > hx ? hx : x; y = y < ly ? ly : y > hy ? hy : y;
        return rgba_argb(src + ((size_t)y * sw + x) * 4);
    }
    u -= .5f; v -= .5f; int x = (int)floorf(u), y = (int)floorf(v); float fx = u - x, fy = v - y;
    float acc[4] = { 0 };
    for (int j = 0; j < 2; j++) for (int i = 0; i < 2; i++) {
        float k = (i ? fx : 1 - fx) * (j ? fy : 1 - fy); if (k <= 0) continue;
        int xx = x + i, yy = y + j; xx = xx < lx ? lx : xx > hx ? hx : xx; yy = yy < ly ? ly : yy > hy ? hy : yy;
        const uint8_t *q = src + ((size_t)yy * sw + xx) * 4; float a = q[3] * k;
        acc[0] += q[0] * a; acc[1] += q[1] * a; acc[2] += q[2] * a; acc[3] += a;
    }
    if (acc[3] <= 0) return 0;
    return (uint32_t)(acc[3] + .5f) << 24 | (uint32_t)(acc[0] / acc[3] + .5f) << 16 | (uint32_t)(acc[1] / acc[3] + .5f) << 8 | (uint32_t)(acc[2] / acc[3] + .5f);
}
void c2d_draw_image(c2d *c, const uint8_t *src, int sw, int sh, float sx, float sy, float cw, float ch, float dx, float dy, float dw, float dh) {
    if (!src || sw <= 0 || sh <= 0 || !finite2(sx, sy) || !finite2(cw, ch) || !finite2(dx, dy) || !finite2(dw, dh)) return;
    if (cw < 0) sx += cw, cw = -cw; if (ch < 0) sy += ch, ch = -ch; if (dw < 0) dx += dw, dw = -dw; if (dh < 0) dy += dh, dh = -dh;
    if (!(cw > 0 && ch > 0 && dw > 0 && dh > 0)) return;
    if (sx < 0) { dx += -sx * dw / cw; dw -= -sx * dw / cw; cw += sx; sx = 0; }
    if (sy < 0) { dy += -sy * dh / ch; dh -= -sy * dh / ch; ch += sy; sy = 0; }
    if (sx + cw > sw) { float k = (sw - sx) / cw; cw *= k; dw *= k; }
    if (sy + ch > sh) { float k = (sh - sy) / ch; ch *= k; dh *= k; }
    if (!(cw > 0 && ch > 0 && dw > 0 && dh > 0)) return;
    uint8_t *copy = 0;
    if (src == c->px) { copy = malloc((size_t)sw * sh * 4); if (!copy) return; memcpy(copy, src, (size_t)sw * sh * 4); src = copy; }
    c2d_mat inv; if (!invert(c->st.m, &inv)) { free(copy); return; }
    edges E; e_init(&E); rect_edges(c, dx, dy, dw, dh, &E);
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0, any = bounds(c, &E, &x0, &y0, &x1, &y1), op = c->st.comp, all = unbounded(op);
    if (has_shadow(&c->st)) shadow(c, &E, 0);
    free(E.e);
    if (!any && !all) { free(copy); return; }
    int lx = (int)floorf(sx), ly = (int)floorf(sy), hx = (int)ceilf(sx + cw) - 1, hy = (int)ceilf(sy + ch) - 1;
    if (hx >= sw) hx = sw - 1; if (hy >= sh) hy = sh - 1;
    int smooth = c->st.smooth && !(c->st.m.b == 0 && c->st.m.c == 0 && fabsf(c->st.m.a * dw - cw) < .01f && fabsf(c->st.m.d * dh - ch) < .01f);
    for (int y = all ? 0 : y0; y < (all ? c->h : y1); y++) {
        const uint8_t *clip = c->st.clip ? c->st.clip->a + (size_t)y * c->w : 0;
        for (int x = all ? 0 : x0; x < (all ? c->w : x1); x++) {
            float cl = clip ? clip[x] / 255.f : 1; if (cl <= 0) continue;
            pt u = map(inv, x + .5f, y + .5f); float tx = (u.x - dx) / dw, ty = (u.y - dy) / dh;
            int inside = tx >= 0 && tx < 1 && ty >= 0 && ty < 1; if (!inside && !all) continue;
            uint32_t col = inside ? sample(src, sw, sx + tx * cw, sy + ty * ch, lx, ly, hx, hy, smooth) : 0;
            uint8_t *q = c->px + ((size_t)y * c->w + x) * 4;
            if (op == C2D_SRC_OVER) composite(q, col, c->st.alpha * cl, op);
            else { uint8_t old[4]; memcpy(old, q, 4); composite(q, col, c->st.alpha, op); if (cl < 1) for (int i = 0; i < 4; i++) q[i] = (uint8_t)(old[i] + (q[i] - old[i]) * cl + .5f); }
        }
    }
    free(copy);
}

static uint32_t next_cp(const uint16_t *s, uint32_t n, uint32_t *i) {
    uint32_t c = s[(*i)++];
    if (c >= 0xd800 && c < 0xdc00 && *i < n && s[*i] >= 0xdc00 && s[*i] < 0xe000) c = 0x10000 + ((c - 0xd800) << 10) + (s[(*i)++] - 0xdc00);
    else if (c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v') c = ' ';
    return c;
}
float c2d_measure(const c2d_state *st, const uint16_t *s, uint32_t n) {
    double w = 0; for (uint32_t i = 0; i < n;) w += font_advance(st->font, next_cp(s, n, &i));
    return (float)(w * st->font_px / 2048);
}
void c2d_text(c2d *c, const uint16_t *s, uint32_t n, float x, float y, float maxw, int stroke) {
    if (!finite2(x, y) || !(maxw == maxw) || maxw <= 0 || n > 100000) return;
    float sc = mscale(c->st.m), px = c->st.font_px; if (!(sc > 0) || !(px > 0)) return;
    float dev = px * sc; if (dev > 512) dev = 512;
    src_t src; if (!make_src(c, stroke, &src)) return;
    float w = c2d_measure(&c->st, s, n), squeeze = w > maxw ? maxw / w : 1; w *= squeeze;
    int al = c->st.align; x -= al == 4 ? w / 2 : al == 1 || al == 3 ? w : 0;
    int asc, desc, gap; font_vmetrics(c->st.font, &asc, &desc, &gap); float fa = asc * px / 2048, fd = fabsf(desc * px / 2048.f);
    int bl = c->st.baseline; y += bl == 1 ? fa : bl == 2 ? fa * .8f : bl == 3 ? (fa - fd) / 2 : bl == 4 || bl == 5 ? -fd : 0;
    c2d_mat inv; if (!invert(c->st.m, &inv)) return;
    int plain = c->st.m.b == 0 && c->st.m.c == 0 && c->st.m.a > 0 && fabsf(c->st.m.a - c->st.m.d) < 1e-4f && squeeze == 1;
    float k = dev / px, penx = x;
    int has_sh = has_shadow(&c->st), rad = stroke ? (int)(c->st.lw * sc / 2 + .99f) : 0; if (rad > 4) rad = 4;
    for (uint32_t i = 0; i < n;) {
        uint32_t cp = next_cp(s, n, &i); float adv = font_advance(c->st.font, cp) * px / 2048 * squeeze;
        pt o = map(c->st.m, penx, y); float subx = plain ? o.x - floorf(o.x) : 0;
        glyph_bmp g;
        if (fabsf(o.x) < 1e6f && fabsf(o.y) < 1e6f &&
            font_render(c->st.font, cp, dev, subx, c->st.italic ? .2f : 0, &g) && g.w) {
            float gx0 = g.x0 - rad, gy0 = g.y0 - rad, gx1 = g.x0 + g.w + rad, gy1 = g.y0 + g.h + rad;
            int dx0, dy0, dx1, dy1, ox = (int)floorf(o.x), oy = (int)lrintf(o.y);
            if (plain) { dx0 = ox + (int)gx0; dy0 = oy + (int)gy0; dx1 = ox + (int)gx1; dy1 = oy + (int)gy1; }
            else {
                float mnx = 1e30f, mny = 1e30f, mxx = -1e30f, mxy = -1e30f;
                for (int q = 0; q < 4; q++) {
                    pt d = map(c->st.m, penx + (q & 1 ? gx1 : gx0) / k * squeeze, y + (q & 2 ? gy1 : gy0) / k);
                    mnx = fminf(mnx, d.x); mny = fminf(mny, d.y); mxx = fmaxf(mxx, d.x); mxy = fmaxf(mxy, d.y);
                }
                dx0 = mnx < 0 ? 0 : (int)mnx; dy0 = mny < 0 ? 0 : (int)mny; dx1 = mxx > c->w ? c->w : (int)ceilf(mxx); dy1 = mxy > c->h ? c->h : (int)ceilf(mxy);
            }
            if (dx0 < 0) dx0 = 0; if (dy0 < 0) dy0 = 0; if (dx1 > c->w) dx1 = c->w; if (dy1 > c->h) dy1 = c->h;
            for (int pass = has_sh ? 0 : 1; pass < 2; pass++) {
                int sox = pass ? 0 : (int)lrintf(c->st.sdx), soy = pass ? 0 : (int)lrintf(c->st.sdy);
                for (int yy = dy0; yy < dy1; yy++) {
                    int ty = yy + soy; if (ty < 0 || ty >= c->h) continue;
                    const uint8_t *clip = c->st.clip ? c->st.clip->a + (size_t)ty * c->w : 0;
                    for (int xx = dx0; xx < dx1; xx++) {
                        int tx = xx + sox; if (tx < 0 || tx >= c->w) continue;
                        float gxf, gyf;
                        if (plain) { gxf = (float)(xx - ox - g.x0); gyf = (float)(yy - oy - g.y0); }
                        else { pt u = map(inv, xx + .5f, yy + .5f); gxf = (u.x - penx) / squeeze * k - g.x0 - .5f; gyf = (u.y - y) * k - g.y0 - .5f; }
                        int gxi = (int)lrintf(gxf), gyi = (int)lrintf(gyf), cov = 0;
                        if (gxi >= 0 && gyi >= 0 && gxi < g.w && gyi < g.h) cov = g.a[(size_t)gyi * g.w + gxi];
                        if (stroke) {
                            int mx = 0, mn = 255;
                            for (int b = -rad; b <= rad; b++) for (int a = -rad; a <= rad; a++) {
                                int p = gxi + a, q = gyi + b, v = p >= 0 && q >= 0 && p < g.w && q < g.h ? g.a[(size_t)q * g.w + p] : 0;
                                if (v > mx) mx = v; if (v < mn) mn = v;
                            }
                            cov = mx - mn;
                        }
                        if (!cov) continue;
                        float a = cov / 255.f * c->st.alpha * (clip ? clip[tx] / 255.f : 1);
                        composite(c->px + ((size_t)ty * c->w + tx) * 4, pass ? shade(&src, xx + .5f, yy + .5f) : c->st.shadow, a, pass ? (unbounded(c->st.comp) ? C2D_SRC_OVER : c->st.comp) : C2D_SRC_OVER);
                    }
                }
            }
        }
        penx += adv;
    }
}

void c2d_get_data(c2d *c, int x, int y, int w, int h, uint8_t *out) {
    for (int j = 0; j < h; j++) {
        int sy = y + j; int lo = x < 0 ? -x : 0, hi = w < c->w - x ? w : c->w - x;
        memset(out + (size_t)j * w * 4, 0, (size_t)w * 4);
        if (sy >= 0 && sy < c->h && hi > lo) memcpy(out + ((size_t)j * w + lo) * 4, c->px + ((size_t)sy * c->w + x + lo) * 4, (size_t)(hi - lo) * 4);
    }
}
void c2d_put_data(c2d *c, const uint8_t *src, int w, int h, int x, int y, int dx, int dy, int dw, int dh) {
    if (dw < 0) dx += dw, dw = -dw; if (dh < 0) dy += dh, dh = -dh;
    if (dx < 0) dw += dx, dx = 0; if (dy < 0) dh += dy, dy = 0; if (dw > w - dx) dw = w - dx; if (dh > h - dy) dh = h - dy;
    for (int j = dy; j < dy + dh; j++) {
        long ty = (long)y + j; if (ty < 0 || ty >= c->h) continue;
        long lo = dx, hi = (long)dx + dw; if (x + lo < 0) lo = -(long)x; if (x + hi > c->w) hi = (long)c->w - x;
        if (hi > lo) memcpy(c->px + ((size_t)ty * c->w + (size_t)(x + lo)) * 4, src + ((size_t)j * w + (size_t)lo) * 4, (size_t)(hi - lo) * 4);
    }
}
static uint32_t crc32_(uint32_t c, const uint8_t *p, size_t n) {
    c = ~c; while (n--) { c ^= *p++; for (int i = 0; i < 8; i++) c = c >> 1 ^ (0xedb88320u & (0u - (c & 1))); } return ~c;
}
static void be32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
uint8_t *c2d_png(c2d *c, size_t *outn) {
    if (!c->w || !c->h) return 0;
    size_t row = (size_t)c->w * 4 + 1, raw = row * c->h, blocks = (raw + 65534) / 65535, zn = 2 + raw + blocks * 5 + 4, total = 8 + 25 + 12 + zn + 12;
    uint8_t *o = malloc(total), *lines = malloc(raw); if (!o || !lines) { free(o); free(lines); return 0; }
    for (int y = 0; y < c->h; y++) { lines[row * y] = 0; memcpy(lines + row * y + 1, c->px + (size_t)y * c->w * 4, row - 1); }
    uint8_t *p = o; memcpy(p, "\x89PNG\r\n\x1a\n", 8); p += 8;
    be32(p, 13); memcpy(p + 4, "IHDR", 4); be32(p + 8, (uint32_t)c->w); be32(p + 12, (uint32_t)c->h); memcpy(p + 16, "\x08\x06\0\0\0", 5); be32(p + 21, crc32_(0, p + 4, 17)); p += 25;
    be32(p, (uint32_t)zn); memcpy(p + 4, "IDAT", 4); uint8_t *z = p + 8; *z++ = 0x78; *z++ = 0x01;
    uint32_t a = 1, b = 0;
    for (size_t at = 0; at < raw; at += 65535) {
        size_t n = raw - at < 65535 ? raw - at : 65535; *z++ = at + n == raw; *z++ = (uint8_t)n; *z++ = (uint8_t)(n >> 8); *z++ = (uint8_t)~n; *z++ = (uint8_t)(~n >> 8);
        memcpy(z, lines + at, n); z += n;
    }
    for (size_t i = 0; i < raw; i++) { a = (a + lines[i]) % 65521; b = (b + a) % 65521; }
    be32(z, b << 16 | a); z += 4;
    be32(z, crc32_(0, p + 4, zn + 4)); z += 4;
    be32(z, 0); memcpy(z + 4, "IEND", 4); be32(z + 8, crc32_(0, z + 4, 4)); z += 12;
    free(lines); *outn = (size_t)(z - o); return o;
}

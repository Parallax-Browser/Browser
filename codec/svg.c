#include "svg.h"
#include "../dom/xml.h"
#include "../style/style.h"
#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define SVG_MAX_DIM 2048
#define SVG_MAX_PTS 200000
#define SVG_MAX_DEPTH 32
#define SVG_MAX_ELEMENTS 20000

typedef struct { float a, b, c, d, e, f; } mat;
typedef struct { float x, y; } pt;
typedef struct { pt *p; uint32_t n, cap; uint32_t *start; uint8_t *closed; uint32_t ns, cs; } poly;
typedef struct {
    int kind;
    uint32_t argb; char ref[64];
} paint_t;
typedef struct {
    paint_t fill, stroke;
    float fill_op, stroke_op, opacity, width, miter;
    uint32_t color; uint8_t evenodd, cap, join, visible;
} gstate;
typedef struct { char sel[64]; char *decl; } srule;
typedef struct {
    dom_document *d; const svg_env *env; image *out; int W, H;
    srule *rules; int nrules, crules;
    float *cover; int elements;
    float vw, vh;
} ctx;

static const char *nodename(const ctx *C, uint32_t n) { const char *s = dom_node_name(C->d, n); if (!s) return ""; const char *c = strchr(s, ':'); return c ? c + 1 : s; }
static const char *att(dom_document *d, uint32_t n, const char *name) {
    const char *v = dom_get_attribute(d, n, name); if (v) return v;
    const char *an, *av; for (uint32_t i = 0; dom_attr_at(d, n, i, &an, &av); i++) if (!strcasecmp(an, name)) return av;
    return 0;
}
static const char *href_of(ctx *C, uint32_t n) { const char *h = att(C->d, n, "href"); return h ? h : att(C->d, n, "xlink:href"); }
static float num(const char *s, float def, float pct) {
    if (!s) return def; while (isspace((unsigned char)*s)) s++;
    char *e; float v = strtof(s, &e); if (e == s || !isfinite(v)) return def;
    if (*e == '%') return v * pct / 100.f;
    if (!strncmp(e, "em", 2)) return v * 16; if (!strncmp(e, "pt", 2)) return v * 4 / 3; if (!strncmp(e, "pc", 2)) return v * 16;
    if (!strncmp(e, "mm", 2)) return v * 3.7795f; if (!strncmp(e, "cm", 2)) return v * 37.795f; if (!strncmp(e, "in", 2)) return v * 96;
    return v;
}
static const char *skip_sep(const char *s) { while (*s && (isspace((unsigned char)*s) || *s == ',')) s++; return s; }
static int next_num(const char **s, float *v) {
    const char *p = skip_sep(*s); char *e; *v = strtof(p, &e); if (e == p || !isfinite(*v)) return 0; *s = e; return 1;
}
static uint32_t find_id(ctx *C, const char *id) {
    if (!id || !*id) return 0;
    for (uint32_t i = 1; i <= C->d->nodes.high; i++) if (dom_node_kind(C->d, i) == DOM_ELEMENT) { const char *v = dom_get_attribute(C->d, i, "id"); if (v && !strcmp(v, id)) return i; }
    return 0;
}

static mat mmul(mat m, mat n) { mat r = { m.a * n.a + m.c * n.b, m.b * n.a + m.d * n.b, m.a * n.c + m.c * n.d, m.b * n.c + m.d * n.d, m.a * n.e + m.c * n.f + m.e, m.b * n.e + m.d * n.f + m.f }; return r; }
static pt mapp(mat m, float x, float y) { pt p = { m.a * x + m.c * y + m.e, m.b * x + m.d * y + m.f }; return p; }
static mat mtrans(float x, float y) { mat m = { 1, 0, 0, 1, x, y }; return m; }
static mat mscale(float x, float y) { mat m = { x, 0, 0, y, 0, 0 }; return m; }
static mat parse_transform(const char *s) {
    mat m = { 1, 0, 0, 1, 0, 0 };
    while (s && *s) {
        s = skip_sep(s); const char *nm = s; while (isalpha((unsigned char)*s)) s++; size_t l = (size_t)(s - nm);
        while (isspace((unsigned char)*s)) s++; if (!l || *s != '(') break; s++;
        float v[6] = { 0 }; int k = 0; while (k < 6 && next_num(&s, &v[k])) k++; s = strchr(s, ')'); if (!s) break; s++;
        mat t = { 1, 0, 0, 1, 0, 0 };
        if (l == 6 && !strncmp(nm, "matrix", 6) && k == 6) t = (mat){ v[0], v[1], v[2], v[3], v[4], v[5] };
        else if (l == 9 && !strncmp(nm, "translate", 9)) t = mtrans(v[0], k > 1 ? v[1] : 0);
        else if (l == 5 && !strncmp(nm, "scale", 5)) t = mscale(v[0], k > 1 ? v[1] : v[0]);
        else if (l == 6 && !strncmp(nm, "rotate", 6)) { float a = v[0] * 3.14159265f / 180; mat r = { cosf(a), sinf(a), -sinf(a), cosf(a), 0, 0 }; t = k > 2 ? mmul(mmul(mtrans(v[1], v[2]), r), mtrans(-v[1], -v[2])) : r; }
        else if (l == 5 && !strncmp(nm, "skewX", 5)) t.c = tanf(v[0] * 3.14159265f / 180);
        else if (l == 5 && !strncmp(nm, "skewY", 5)) t.b = tanf(v[0] * 3.14159265f / 180);
        m = mmul(m, t);
    }
    return m;
}
static int view_box(dom_document *d, uint32_t n, float w, float h, mat *out, float *bw, float *bh) {
    const char *vb = att(d, n, "viewBox"); float v[4]; if (!vb) return 0;
    for (int i = 0; i < 4; i++) if (!next_num(&vb, &v[i])) return 0;
    if (v[2] <= 0 || v[3] <= 0) return 0;
    float sx = w / v[2], sy = h / v[3], tx = 0, ty = 0; const char *par = att(d, n, "preserveAspectRatio");
    if (!par || strncmp(skip_sep(par), "none", 4)) {
        float s = par && strstr(par, "slice") ? (sx > sy ? sx : sy) : (sx < sy ? sx : sy);
        float fx = par && strstr(par, "xMin") ? 0 : par && strstr(par, "xMax") ? 1 : .5f, fy = par && strstr(par, "YMin") ? 0 : par && strstr(par, "YMax") ? 1 : .5f;
        tx = (w - v[2] * s) * fx; ty = (h - v[3] * s) * fy; sx = sy = s;
    }
    *out = (mat){ sx, 0, 0, sy, tx - v[0] * sx, ty - v[1] * sy }; *bw = v[2]; *bh = v[3]; return 1;
}

static int parse_color(const char *s, size_t n, uint32_t *argb) {
    char b[64]; while (n && isspace((unsigned char)*s)) s++, n--; while (n && isspace((unsigned char)s[n - 1])) n--;
    if (!n || n >= sizeof b) return 0; memcpy(b, s, n); b[n] = 0;
    if (!strcasecmp(b, "transparent")) { *argb = 0; return 1; }
    if (b[0] == '#' && (n == 5 || n == 9)) {
        uint32_t v = (uint32_t)strtoul(b + 1, 0, 16);
        if (n == 5) *argb = (v & 15) * 17u << 24 | ((v >> 12) & 15) * 17u << 16 | ((v >> 8) & 15) * 17u << 8 | ((v >> 4) & 15) * 17u;
        else *argb = v << 24 | v >> 8;
        return 1;
    }
    return (int)cs_parse_color(b, argb);
}
static void set_paint(paint_t *p, const char *v, size_t n) {
    while (n && isspace((unsigned char)*v)) v++, n--; while (n && isspace((unsigned char)v[n - 1])) n--;
    if (!n) return;
    if (n == 4 && !strncasecmp(v, "none", 4)) { p->kind = 0; return; }
    if (n == 12 && !strncasecmp(v, "currentcolor", 12)) { p->kind = 2; return; }
    if (n == 7 && !strncasecmp(v, "inherit", 7)) return;
    if (n > 4 && !strncmp(v, "url(", 4)) {
        const char *h = memchr(v, '#', n); if (!h) return; h++; size_t l = 0; while (h + l < v + n && h[l] != ')' && h[l] != '"' && h[l] != '\'') l++;
        if (l >= sizeof p->ref) return; memcpy(p->ref, h, l); p->ref[l] = 0; p->kind = 3; return;
    }
    uint32_t c; if (parse_color(v, n, &c)) { p->kind = 1; p->argb = c; }
}
static float opv(const char *v) { float f = num(v, 1, 1); return f < 0 ? 0 : f > 1 ? 1 : f; }
static void apply_prop(ctx *C, gstate *g, const char *name, size_t nl, const char *val, size_t vl) {
    char b[80]; size_t n = vl < sizeof b - 1 ? vl : sizeof b - 1; memcpy(b, val, n); b[n] = 0;
    char *imp = strstr(b, "!important"); if (imp) { *imp = 0; vl = (size_t)(imp - b); }
    const char *t = b; while (isspace((unsigned char)*t)) t++;
#define IS(s) (nl == sizeof s - 1 && !strncasecmp(name, s, sizeof s - 1))
    if (IS("fill")) set_paint(&g->fill, val, vl < strlen(val) ? vl : strlen(val));
    else if (IS("stroke")) set_paint(&g->stroke, val, vl < strlen(val) ? vl : strlen(val));
    else if (IS("color")) { uint32_t c; if (parse_color(t, strlen(t), &c)) g->color = c; }
    else if (IS("fill-opacity")) g->fill_op = opv(t);
    else if (IS("stroke-opacity")) g->stroke_op = opv(t);
    else if (IS("opacity")) g->opacity *= opv(t);
    else if (IS("stroke-width")) g->width = num(t, g->width, C->vw);
    else if (IS("stroke-miterlimit")) g->miter = num(t, g->miter, 1);
    else if (IS("fill-rule")) g->evenodd = !strncmp(t, "evenodd", 7);
    else if (IS("stroke-linecap")) g->cap = !strncmp(t, "round", 5) ? 1 : !strncmp(t, "square", 6) ? 2 : 0;
    else if (IS("stroke-linejoin")) g->join = !strncmp(t, "round", 5) ? 1 : !strncmp(t, "bevel", 5) ? 2 : 0;
    else if (IS("display")) { if (!strncmp(t, "none", 4)) g->visible |= 2; }
    else if (IS("visibility")) g->visible = (uint8_t)((g->visible & 2) | (!strncmp(t, "hidden", 6) || !strncmp(t, "collapse", 8) ? 1 : 0));
#undef IS
}
static void apply_decls(ctx *C, gstate *g, const char *s) {
    while (s && *s) {
        while (isspace((unsigned char)*s) || *s == ';') s++;
        const char *c = strchr(s, ':'); if (!c) break; const char *e = strchr(c, ';'); if (!e) e = c + strlen(c);
        const char *ne = c; while (ne > s && isspace((unsigned char)ne[-1])) ne--;
        apply_prop(C, g, s, (size_t)(ne - s), c + 1, (size_t)(e - c - 1)); s = e;
    }
}
static const char *const pres[] = { "color", "fill", "stroke", "fill-opacity", "stroke-opacity", "opacity", "stroke-width", "stroke-miterlimit", "fill-rule", "stroke-linecap", "stroke-linejoin", "display", "visibility" };
static int has_class(const char *list, const char *w, size_t wl) {
    while (list && *list) { while (isspace((unsigned char)*list)) list++; size_t n = 0; while (list[n] && !isspace((unsigned char)list[n])) n++; if (n == wl && !strncmp(list, w, n)) return 1; list += n; }
    return 0;
}
static void cascade(ctx *C, uint32_t el, gstate *g) {
    const char *an, *av; const char *style = 0;
    for (uint32_t i = 0; dom_attr_at(C->d, el, i, &an, &av); i++) {
        if (!strcasecmp(an, "style")) { style = av; continue; }
        for (size_t k = 0; k < sizeof pres / sizeof *pres; k++) if (!strcasecmp(an, pres[k])) { apply_prop(C, g, an, strlen(an), av, strlen(av)); break; }
    }
    if (C->nrules) {
        const char *cls = dom_get_attribute(C->d, el, "class"), *id = dom_get_attribute(C->d, el, "id"), *tag = nodename(C, el);
        for (int i = 0; i < C->nrules; i++) { const char *s = C->rules[i].sel;
            if (s[0] == '.' ? has_class(cls, s + 1, strlen(s + 1)) : s[0] == '#' ? id && !strcmp(id, s + 1) : !strcmp(s, "*") || !strcasecmp(s, tag)) apply_decls(C, g, C->rules[i].decl); }
    }
    if (C->env && C->env->css) {
        uint32_t fill = 0, stroke = 0, color = g->color; uint8_t set = 0; int hidden = 0; C->env->css(C->env->ctx, el, &fill, &stroke, &set, &hidden, &color);
        if (set & 1) { g->fill.kind = 1; g->fill.argb = fill; } if (set & 2) g->fill.kind = 0; if (set & 4) g->fill.kind = 2;
        if (set & 8) { g->stroke.kind = 1; g->stroke.argb = stroke; } if (set & 16) g->stroke.kind = 0; if (set & 32) g->stroke.kind = 2;
        if (hidden) g->visible |= (uint8_t)hidden; g->color = color;
    }
    if (style) apply_decls(C, g, style);
}
static void collect_rules(ctx *C, uint32_t root) {
    for (uint32_t i = 1; i <= C->d->nodes.high && C->nrules < 256; i++) {
        if (dom_node_kind(C->d, i) != DOM_ELEMENT || strcasecmp(nodename(C, i), "style")) continue;
        uint32_t p = i; while (p && p != root) p = dom_parent(C->d, p); if (!p) continue;
        for (uint32_t t = dom_first_child(C->d, i); t; t = dom_next_sibling(C->d, t)) {
            const char *s = dom_node_text(C->d, t); if (!s) continue;
            while (*s && C->nrules < 256) {
                const char *o = strchr(s, '{'); if (!o) break; const char *e = strchr(o, '}'); if (!e) break;
                const char *a = s;
                while (a < o && C->nrules < 256) {
                    while (a < o && (isspace((unsigned char)*a) || *a == ',')) a++;
                    const char *b = a; while (b < o && *b != ',') b++; const char *be = b; while (be > a && isspace((unsigned char)be[-1])) be--;
                    size_t l = (size_t)(be - a);
                    if (l && l < sizeof C->rules->sel && !memchr(a, ' ', l) && !memchr(a, '/', l)) {
                        if (C->nrules == C->crules) { int nc = C->crules ? C->crules * 2 : 16; srule *q = realloc(C->rules, (size_t)nc * sizeof *q); if (!q) return; C->rules = q; C->crules = nc; }
                        srule *r = &C->rules[C->nrules]; memcpy(r->sel, a, l); r->sel[l] = 0;
                        r->decl = malloc((size_t)(e - o)); if (!r->decl) return; memcpy(r->decl, o + 1, (size_t)(e - o - 1)); r->decl[e - o - 1] = 0; C->nrules++;
                    }
                    a = b;
                }
                s = e + 1;
            }
        }
    }
}

static void p_free(poly *P) { free(P->p); free(P->start); free(P->closed); }
static void p_move(poly *P, pt q) {
    if (P->ns && P->start[P->ns - 1] == P->n) return;
    if (P->ns == P->cs) { uint32_t nc = P->cs ? P->cs * 2 : 16; uint32_t *s = realloc(P->start, nc * sizeof *s); if (!s) return; P->start = s; uint8_t *c = realloc(P->closed, nc); if (!c) return; P->closed = c; P->cs = nc; }
    P->start[P->ns] = P->n; P->closed[P->ns] = 0; P->ns++; (void)q;
}
static void p_add(poly *P, pt q) {
    if (P->n >= SVG_MAX_PTS || !P->ns || !isfinite(q.x) || !isfinite(q.y)) return;
    if (P->n == P->cap) { uint32_t nc = P->cap ? P->cap * 2 : 64; pt *p = realloc(P->p, nc * sizeof *p); if (!p) return; P->p = p; P->cap = nc; }
    P->p[P->n++] = q;
}
typedef struct { poly *P; mat m; float cx, cy, sx, sy; int open; } pen;
static void pen_move(pen *k, float x, float y) { p_move(k->P, mapp(k->m, x, y)); p_add(k->P, mapp(k->m, x, y)); k->cx = k->sx = x; k->cy = k->sy = y; k->open = 1; }
static void pen_line(pen *k, float x, float y) { if (!k->open) pen_move(k, k->cx, k->cy); p_add(k->P, mapp(k->m, x, y)); k->cx = x; k->cy = y; }
static void pen_close(pen *k) { if (k->open && k->P->ns) k->P->closed[k->P->ns - 1] = 1; k->open = 0; k->cx = k->sx; k->cy = k->sy; }
static void flat(poly *P, pt a, pt b, pt c, pt d, int depth) {
    float dx = d.x - a.x, dy = d.y - a.y;
    float d1 = fabsf((b.x - d.x) * dy - (b.y - d.y) * dx), d2 = fabsf((c.x - d.x) * dy - (c.y - d.y) * dx);
    if (depth > 10 || ((d1 + d2) * (d1 + d2) <= .09f * (dx * dx + dy * dy) && (dx * dx + dy * dy) > .01f)) { p_add(P, d); return; }
    pt ab = { (a.x + b.x) / 2, (a.y + b.y) / 2 }, bc = { (b.x + c.x) / 2, (b.y + c.y) / 2 }, cd = { (c.x + d.x) / 2, (c.y + d.y) / 2 };
    pt abc = { (ab.x + bc.x) / 2, (ab.y + bc.y) / 2 }, bcd = { (bc.x + cd.x) / 2, (bc.y + cd.y) / 2 }, m = { (abc.x + bcd.x) / 2, (abc.y + bcd.y) / 2 };
    flat(P, a, ab, abc, m, depth + 1); flat(P, m, bcd, cd, d, depth + 1);
}
static void pen_cubic(pen *k, float x1, float y1, float x2, float y2, float x, float y) {
    if (!k->open) pen_move(k, k->cx, k->cy);
    flat(k->P, mapp(k->m, k->cx, k->cy), mapp(k->m, x1, y1), mapp(k->m, x2, y2), mapp(k->m, x, y), 0); k->cx = x; k->cy = y;
}
static void pen_quad(pen *k, float x1, float y1, float x, float y) {
    pen_cubic(k, k->cx + 2.f / 3 * (x1 - k->cx), k->cy + 2.f / 3 * (y1 - k->cy), x + 2.f / 3 * (x1 - x), y + 2.f / 3 * (y1 - y), x, y);
}
static void pen_arc(pen *k, float rx, float ry, float rot, int large, int sweep, float x, float y) {
    float x0 = k->cx, y0 = k->cy; rx = fabsf(rx); ry = fabsf(ry);
    if (rx < 1e-6f || ry < 1e-6f) { pen_line(k, x, y); return; }
    if (x0 == x && y0 == y) return;
    float phi = rot * 3.14159265f / 180, cp = cosf(phi), sp = sinf(phi);
    float dx = (x0 - x) / 2, dy = (y0 - y) / 2, x1 = cp * dx + sp * dy, y1 = -sp * dx + cp * dy;
    float l = x1 * x1 / (rx * rx) + y1 * y1 / (ry * ry); if (l > 1) { float s = sqrtf(l); rx *= s; ry *= s; }
    float n = rx * rx * ry * ry - rx * rx * y1 * y1 - ry * ry * x1 * x1, den = rx * rx * y1 * y1 + ry * ry * x1 * x1;
    float co = den > 0 && n > 0 ? sqrtf(n / den) : 0; if (large == sweep) co = -co;
    float cxp = co * rx * y1 / ry, cyp = -co * ry * x1 / rx;
    float cx = cp * cxp - sp * cyp + (x0 + x) / 2, cy = sp * cxp + cp * cyp + (y0 + y) / 2;
    float t1 = atan2f((y1 - cyp) / ry, (x1 - cxp) / rx), t2 = atan2f((-y1 - cyp) / ry, (-x1 - cxp) / rx), dt = t2 - t1;
    if (sweep && dt < 0) dt += 6.2831853f; if (!sweep && dt > 0) dt -= 6.2831853f;
    int segs = (int)ceilf(fabsf(dt) / 1.5707964f); if (segs < 1) segs = 1; if (segs > 8) segs = 8;
    float d = dt / segs, a = 4.f / 3 * tanf(d / 4);
    for (int i = 0; i < segs; i++) {
        float s0 = t1 + i * d, s1 = s0 + d;
        float c0 = cosf(s0), n0 = sinf(s0), c1 = cosf(s1), n1 = sinf(s1);
        float e0x = c0 - a * n0, e0y = n0 + a * c0, e1x = c1 + a * n1, e1y = n1 - a * c1;
        pen_cubic(k, cx + cp * rx * e0x - sp * ry * e0y, cy + sp * rx * e0x + cp * ry * e0y,
                     cx + cp * rx * e1x - sp * ry * e1y, cy + sp * rx * e1x + cp * ry * e1y,
                     i == segs - 1 ? x : cx + cp * rx * c1 - sp * ry * n1, i == segs - 1 ? y : cy + sp * rx * c1 + cp * ry * n1);
    }
}
static int flag(const char **s, int *v) { const char *p = skip_sep(*s); if (*p != '0' && *p != '1') return 0; *v = *p - '0'; *s = p + 1; return 1; }
static void path_data(pen *k, const char *s) {
    char cmd = 0, prev = 0; float lx = 0, ly = 0;
    while (s) {
        s = skip_sep(s); if (!*s) break;
        if (isalpha((unsigned char)*s)) cmd = *s++; else if (!cmd || cmd == 'Z' || cmd == 'z') break; else if (cmd == 'M') cmd = 'L'; else if (cmd == 'm') cmd = 'l';
        float v[6]; int rel = islower((unsigned char)cmd); float ox = rel ? k->cx : 0, oy = rel ? k->cy : 0; char up = (char)toupper((unsigned char)cmd);
#define NEED(n) { int i_; for (i_ = 0; i_ < (n); i_++) if (!next_num(&s, &v[i_])) break; if (i_ < (n)) return; }
        switch (up) {
        case 'M': NEED(2) pen_move(k, ox + v[0], oy + v[1]); break;
        case 'L': NEED(2) pen_line(k, ox + v[0], oy + v[1]); break;
        case 'H': NEED(1) pen_line(k, ox + v[0], k->cy); break;
        case 'V': NEED(1) pen_line(k, k->cx, oy + v[0]); break;
        case 'C': NEED(6) lx = ox + v[2]; ly = oy + v[3]; pen_cubic(k, ox + v[0], oy + v[1], lx, ly, ox + v[4], oy + v[5]); break;
        case 'S': { NEED(4) float x1 = k->cx, y1 = k->cy; if (prev == 'C' || prev == 'S') x1 = 2 * k->cx - lx, y1 = 2 * k->cy - ly; lx = ox + v[0]; ly = oy + v[1]; pen_cubic(k, x1, y1, lx, ly, ox + v[2], oy + v[3]); break; }
        case 'Q': NEED(4) lx = ox + v[0]; ly = oy + v[1]; pen_quad(k, lx, ly, ox + v[2], oy + v[3]); break;
        case 'T': { NEED(2) if (prev == 'Q' || prev == 'T') lx = 2 * k->cx - lx, ly = 2 * k->cy - ly; else lx = k->cx, ly = k->cy; pen_quad(k, lx, ly, ox + v[0], oy + v[1]); break; }
        case 'A': { NEED(3) int large, sweep; if (!flag(&s, &large) || !flag(&s, &sweep)) return; float x, y; if (!next_num(&s, &x) || !next_num(&s, &y)) return; pen_arc(k, v[0], v[1], v[2], large, sweep, ox + x, oy + y); break; }
        case 'Z': pen_close(k); break;
        default: return;
        }
#undef NEED
        prev = up;
    }
}

typedef struct { float x0, y0, x1, y1; int dir; } edge;
typedef struct { edge *e; uint32_t n, cap; } edges;
static void e_add(edges *E, pt a, pt b) {
    if (a.y == b.y) return;
    if (E->n == E->cap) { uint32_t nc = E->cap ? E->cap * 2 : 64; edge *q = realloc(E->e, nc * sizeof *q); if (!q) return; E->e = q; E->cap = nc; }
    edge *e = &E->e[E->n++];
    if (a.y < b.y) *e = (edge){ a.x, a.y, b.x, b.y, 1 }; else *e = (edge){ b.x, b.y, a.x, a.y, -1 };
}
typedef struct {
    int grad; uint32_t argb; float alpha;
    int radial; mat inv; float x1, y1, x2, y2, r;
    float off[16]; uint32_t col[16]; int ns;
} shader;
static uint32_t shade(const shader *S, float px, float py) {
    if (!S->grad) return S->argb;
    pt u = mapp(S->inv, px, py); float t;
    if (S->radial) t = S->r > 0 ? sqrtf((u.x - S->x1) * (u.x - S->x1) + (u.y - S->y1) * (u.y - S->y1)) / S->r : 1;
    else { float dx = S->x2 - S->x1, dy = S->y2 - S->y1, l = dx * dx + dy * dy; t = l > 0 ? ((u.x - S->x1) * dx + (u.y - S->y1) * dy) / l : 1; }
    if (!(t > S->off[0])) return S->col[0];
    for (int i = 1; i < S->ns; i++) if (t <= S->off[i]) {
        float f = S->off[i] > S->off[i - 1] ? (t - S->off[i - 1]) / (S->off[i] - S->off[i - 1]) : 1; uint32_t a = S->col[i - 1], b = S->col[i], r = 0;
        for (int sh = 0; sh < 32; sh += 8) r |= (uint32_t)(((a >> sh) & 255) + f * ((int)((b >> sh) & 255) - (int)((a >> sh) & 255)) + .5f) << sh;
        return r;
    }
    return S->col[S->ns - 1];
}
static void put_px(image *o, int x, int y, uint32_t argb, float a) {
    float sa = a * (float)(argb >> 24) / 255.f; if (sa <= 0.002f) return; if (sa > 1) sa = 1;
    uint8_t *q = o->px + ((size_t)y * o->w + (size_t)x) * 4; float da = q[3] / 255.f, ra = sa + da * (1 - sa);
    float c[3] = { (float)((argb >> 16) & 255), (float)((argb >> 8) & 255), (float)(argb & 255) };
    for (int i = 0; i < 3; i++) q[i] = (uint8_t)((c[i] * sa + q[i] * da * (1 - sa)) / ra + .5f);
    q[3] = (uint8_t)(ra * 255 + .5f);
}
static int cmp_cross(const void *a, const void *b) { float x = ((const float *)a)[0], y = ((const float *)b)[0]; return x < y ? -1 : x > y; }
static void fill_edges(ctx *C, edges *E, int evenodd, const shader *S) {
    if (!E->n) return;
    float miny = 1e30f, maxy = -1e30f; for (uint32_t i = 0; i < E->n; i++) { if (E->e[i].y0 < miny) miny = E->e[i].y0; if (E->e[i].y1 > maxy) maxy = E->e[i].y1; }
    int y0 = miny < 0 ? 0 : (int)miny, y1 = maxy >= C->H ? C->H : (int)maxy + 1;
    float *cr = malloc((size_t)E->n * 2 * sizeof *cr); uint32_t *act = malloc((size_t)E->n * sizeof *act); if (!cr || !act) { free(cr); free(act); return; }
    for (int y = y0; y < y1; y++) {
        uint32_t na = 0; for (uint32_t i = 0; i < E->n; i++) if (E->e[i].y1 > y && E->e[i].y0 < y + 1) act[na++] = i;
        if (!na) continue;
        int xmin = C->W, xmax = 0;
        for (int sub = 0; sub < 4; sub++) {
            float sy = y + (sub + .5f) / 4; uint32_t n = 0;
            for (uint32_t k = 0; k < na; k++) { const edge *e = &E->e[act[k]]; if (sy < e->y0 || sy >= e->y1) continue; cr[n * 2] = e->x0 + (sy - e->y0) * (e->x1 - e->x0) / (e->y1 - e->y0); cr[n * 2 + 1] = (float)e->dir; n++; }
            if (n < 2) continue;
            qsort(cr, n, 2 * sizeof *cr, cmp_cross);
            int w = 0;
            for (uint32_t i = 0; i + 1 < n; i++) {
                w += (int)cr[i * 2 + 1];
                if (!(evenodd ? (i & 1) == 0 : w != 0)) continue;
                float a = cr[i * 2], b = cr[i * 2 + 2]; if (a < 0) a = 0; if (b > C->W) b = (float)C->W; if (b <= a) continue;
                int ia = (int)a, ib = (int)b;
                if (ia == ib) C->cover[ia] += (b - a) / 4;
                else { C->cover[ia] += (ia + 1 - a) / 4; for (int x = ia + 1; x < ib; x++) C->cover[x] += .25f; if (ib < C->W) C->cover[ib] += (b - ib) / 4; }
                if (ia < xmin) xmin = ia; int hi = ib < C->W ? ib : C->W - 1; if (hi > xmax) xmax = hi;
            }
        }
        for (int x = xmin; x <= xmax; x++) { float a = C->cover[x]; C->cover[x] = 0; if (a > 0) put_px(C->out, x, y, shade(S, x + .5f, y + .5f), a * S->alpha); }
    }
    free(cr); free(act);
}
static void disc(edges *E, pt c, float r) {
    int n = r < 1.5f ? 8 : r < 6 ? 12 : 24; pt prev = { c.x + r, c.y };
    for (int i = 1; i <= n; i++) { float a = 6.2831853f * i / n; pt q = { c.x + r * cosf(a), c.y + r * sinf(a) }; e_add(E, prev, q); prev = q; }
}
static void segment(edges *E, pt a, pt b, float hw) {
    float dx = b.x - a.x, dy = b.y - a.y, l = sqrtf(dx * dx + dy * dy); if (l < 1e-4f) return;
    float nx = -dy / l * hw, ny = dx / l * hw;
    pt p[4] = { { a.x - nx, a.y - ny }, { b.x - nx, b.y - ny }, { b.x + nx, b.y + ny }, { a.x + nx, a.y + ny } };
    for (int i = 0; i < 4; i++) e_add(E, p[i], p[(i + 1) & 3]);
}
static void stroke_edges(edges *E, const poly *P, float hw, int cap, int join) {
    for (uint32_t s = 0; s < P->ns; s++) {
        uint32_t a = P->start[s], b = s + 1 < P->ns ? P->start[s + 1] : P->n; if (b <= a) continue;
        int closed = P->closed[s];
        for (uint32_t i = a; i + 1 < b; i++) {
            pt p = P->p[i], q = P->p[i + 1];
            if (cap == 2 && !closed && (i == a || i + 2 == b)) { float dx = q.x - p.x, dy = q.y - p.y, l = sqrtf(dx * dx + dy * dy); if (l > 1e-4f) { if (i == a) p.x -= dx / l * hw, p.y -= dy / l * hw; if (i + 2 == b) q.x += dx / l * hw, q.y += dy / l * hw; } }
            segment(E, p, q, hw);
        }
        if (closed) segment(E, P->p[b - 1], P->p[a], hw);
        if (hw > .75f) for (uint32_t i = a + (closed ? 0 : 1); i + (closed ? 0 : 1) < b; i++) if (join != 2) disc(E, P->p[i], hw);
        if (cap == 1 && !closed) { disc(E, P->p[a], hw); disc(E, P->p[b - 1], hw); }
    }
}
static int gradient(ctx *C, const gstate *g, const char *id, float alpha, mat m, const float bbox[4], shader *S) {
    uint32_t n = find_id(C, id); if (!n) return 0;
    const char *tag = nodename(C, n); int radial = !strcasecmp(tag, "radialGradient"); if (!radial && strcasecmp(tag, "linearGradient")) return 0;
    uint32_t chain[8]; int nc = 0; for (uint32_t c = n; c && nc < 8;) { chain[nc++] = c; const char *h = href_of(C, c); c = h && *h == '#' ? find_id(C, h + 1) : 0; }
    const char *a[8] = { 0 }; static const char *const names[] = { "gradientUnits", "gradientTransform", "x1", "y1", "x2", "y2", "cx", "cy" }; const char *rv = 0;
    for (int i = 0; i < nc; i++) { for (int k = 0; k < 8; k++) if (!a[k]) a[k] = att(C->d, chain[i], names[k]); if (!rv) rv = att(C->d, chain[i], "r"); }
    memset(S, 0, sizeof *S); S->grad = 1; S->radial = radial; S->alpha = alpha;
    for (int i = 0; i < nc && !S->ns; i++) for (uint32_t c = dom_first_child(C->d, chain[i]); c && S->ns < 16; c = dom_next_sibling(C->d, c)) {
        if (dom_node_kind(C->d, c) != DOM_ELEMENT || strcasecmp(nodename(C, c), "stop")) continue;
        uint32_t col = 0xff000000u; float op = 1; const char *sc = att(C->d, c, "stop-color"), *so = att(C->d, c, "stop-opacity"), *st = att(C->d, c, "style");
        if (sc) { if (!strcasecmp(sc, "currentColor")) col = g->color; else parse_color(sc, strlen(sc), &col); }
        if (so) op = opv(so);
        if (st) { const char *p = strstr(st, "stop-color:"); if (p) { p += 11; parse_color(p, strcspn(p, ";"), &col); } p = strstr(st, "stop-opacity:"); if (p) op = opv(p + 13); }
        float off = num(att(C->d, c, "offset"), 0, 1); if (off < 0) off = 0; if (off > 1) off = 1; if (S->ns && off < S->off[S->ns - 1]) off = S->off[S->ns - 1];
        S->off[S->ns] = off; S->col[S->ns] = (col & 0xffffffu) | (uint32_t)((col >> 24) * op + .5f) << 24; S->ns++;
    }
    if (!S->ns) return 0;
    int user = a[0] && !strcmp(a[0], "userSpaceOnUse");
    float px = user ? C->vw : 1, py = user ? C->vh : 1;
    if (radial) { S->x1 = num(a[6], .5f * px, px); S->y1 = num(a[7], .5f * py, py); S->r = num(rv, .5f * px, px); }
    else { S->x1 = num(a[2], 0, px); S->y1 = num(a[3], 0, py); S->x2 = num(a[4], px, px); S->y2 = num(a[5], 0, py); }
    mat t = m;
    if (!user) t = mmul(t, mmul(mtrans(bbox[0], bbox[1]), mscale(bbox[2] > 0 ? bbox[2] : 1, bbox[3] > 0 ? bbox[3] : 1)));
    if (a[1]) t = mmul(t, parse_transform(a[1]));
    float det = t.a * t.d - t.b * t.c; if (fabsf(det) < 1e-9f) return 0;
    S->inv = (mat){ t.d / det, -t.b / det, -t.c / det, t.a / det, (t.c * t.f - t.d * t.e) / det, (t.b * t.e - t.a * t.f) / det };
    return 1;
}
static void paint_shape(ctx *C, const gstate *g, poly *P, mat m, const float bbox[4]) {
    if (g->visible) return;
    edges E = { 0 }; shader S;
    const paint_t *f = &g->fill; float fa = g->fill_op * g->opacity;
    if (f->kind && fa > 0) {
        memset(&S, 0, sizeof S); S.alpha = fa; S.argb = f->kind == 2 ? g->color : f->argb; int ok = 1;
        if (f->kind == 3) ok = gradient(C, g, f->ref, fa, m, bbox, &S);
        if (ok) {
            for (uint32_t s = 0; s < P->ns; s++) { uint32_t a = P->start[s], b = s + 1 < P->ns ? P->start[s + 1] : P->n; for (uint32_t i = a; i < b; i++) e_add(&E, P->p[i], P->p[i + 1 < b ? i + 1 : a]); }
            fill_edges(C, &E, g->evenodd, &S);
        }
    }
    const paint_t *k = &g->stroke; float sa = g->stroke_op * g->opacity, scale = sqrtf(fabsf(m.a * m.d - m.b * m.c)), hw = g->width * scale / 2;
    if (k->kind && sa > 0 && hw > 0) {
        if (hw < .35f) { sa *= hw / .35f; hw = .35f; }
        memset(&S, 0, sizeof S); S.alpha = sa; S.argb = k->kind == 2 ? g->color : k->argb; int ok = 1;
        if (k->kind == 3) ok = gradient(C, g, k->ref, sa, m, bbox, &S);
        if (ok) { E.n = 0; stroke_edges(&E, P, hw > 500 ? 500 : hw, g->cap, g->join); fill_edges(C, &E, 0, &S); }
    }
    free(E.e);
}

static void render_node(ctx *C, uint32_t el, mat m, gstate g, int depth, int referenced);
static void render_children(ctx *C, uint32_t el, mat m, gstate g, int depth) {
    for (uint32_t c = dom_first_child(C->d, el); c; c = dom_next_sibling(C->d, c)) if (dom_node_kind(C->d, c) == DOM_ELEMENT) render_node(C, c, m, g, depth + 1, 0);
}
static void rect_path(pen *k, float x, float y, float w, float h, float rx, float ry) {
    if (rx <= 0 || ry <= 0) { pen_move(k, x, y); pen_line(k, x + w, y); pen_line(k, x + w, y + h); pen_line(k, x, y + h); pen_close(k); return; }
    if (rx > w / 2) rx = w / 2; if (ry > h / 2) ry = h / 2;
    pen_move(k, x + rx, y); pen_line(k, x + w - rx, y); pen_arc(k, rx, ry, 0, 0, 1, x + w, y + ry); pen_line(k, x + w, y + h - ry); pen_arc(k, rx, ry, 0, 0, 1, x + w - rx, y + h);
    pen_line(k, x + rx, y + h); pen_arc(k, rx, ry, 0, 0, 1, x, y + h - ry); pen_line(k, x, y + ry); pen_arc(k, rx, ry, 0, 0, 1, x + rx, y); pen_close(k);
}
static void render_node(ctx *C, uint32_t el, mat m, gstate g, int depth, int referenced) {
    if (depth > SVG_MAX_DEPTH || ++C->elements > SVG_MAX_ELEMENTS) return;
    const char *tag = nodename(C, el); dom_document *d = C->d;
    if (!strcasecmp(tag, "symbol") && !referenced) return;
    cascade(C, el, &g); if (g.visible & 2) return;
    const char *tf = att(d, el, "transform"); if (tf) m = mmul(m, parse_transform(tf));
    if (!strcasecmp(tag, "g") || !strcasecmp(tag, "a") || !strcasecmp(tag, "switch") || (!strcasecmp(tag, "symbol") && referenced)) { render_children(C, el, m, g, depth); return; }
    if (!strcasecmp(tag, "svg")) {
        float x = num(att(d, el, "x"), 0, C->vw), y = num(att(d, el, "y"), 0, C->vh), w = num(att(d, el, "width"), C->vw, C->vw), h = num(att(d, el, "height"), C->vh, C->vh), bw = w, bh = h; mat v;
        m = mmul(m, mtrans(x, y)); float ow = C->vw, oh = C->vh; if (view_box(d, el, w, h, &v, &bw, &bh)) m = mmul(m, v);
        C->vw = bw; C->vh = bh; render_children(C, el, m, g, depth); C->vw = ow; C->vh = oh; return;
    }
    if (!strcasecmp(tag, "use")) {
        const char *h = href_of(C, el); if (!h || *h != '#') return; uint32_t t = find_id(C, h + 1); if (!t) return;
        for (uint32_t p = el; p; p = dom_parent(d, p)) if (p == t) return;
        m = mmul(m, mtrans(num(att(d, el, "x"), 0, C->vw), num(att(d, el, "y"), 0, C->vh)));
        const char *tt = nodename(C, t);
        if (!strcasecmp(tt, "symbol") || !strcasecmp(tt, "svg")) {
            float w = num(att(d, el, "width"), C->vw, C->vw), hh = num(att(d, el, "height"), C->vh, C->vh), bw = w, bh = hh; mat v;
            float ow = C->vw, oh = C->vh; if (view_box(d, t, w, hh, &v, &bw, &bh)) m = mmul(m, v);
            C->vw = bw; C->vh = bh; cascade(C, t, &g); render_children(C, t, m, g, depth); C->vw = ow; C->vh = oh;
        } else render_node(C, t, m, g, depth + 1, 1);
        return;
    }
    poly P = { 0 }; pen k = { &P, m, 0, 0, 0, 0, 0 }; float bbox[4] = { 0, 0, C->vw, C->vh };
    if (!strcasecmp(tag, "path")) path_data(&k, att(d, el, "d"));
    else if (!strcasecmp(tag, "rect")) {
        float x = num(att(d, el, "x"), 0, C->vw), y = num(att(d, el, "y"), 0, C->vh), w = num(att(d, el, "width"), 0, C->vw), h = num(att(d, el, "height"), 0, C->vh);
        const char *ax = att(d, el, "rx"), *ay = att(d, el, "ry"); float rx = num(ax ? ax : ay, 0, C->vw), ry = num(ay ? ay : ax, 0, C->vh);
        if (w > 0 && h > 0) rect_path(&k, x, y, w, h, rx, ry);
    } else if (!strcasecmp(tag, "circle") || !strcasecmp(tag, "ellipse")) {
        float cx = num(att(d, el, "cx"), 0, C->vw), cy = num(att(d, el, "cy"), 0, C->vh), rx, ry;
        if (!strcasecmp(tag, "circle")) rx = ry = num(att(d, el, "r"), 0, C->vw); else rx = num(att(d, el, "rx"), 0, C->vw), ry = num(att(d, el, "ry"), 0, C->vh);
        if (rx > 0 && ry > 0) { pen_move(&k, cx + rx, cy); pen_arc(&k, rx, ry, 0, 0, 1, cx - rx, cy); pen_arc(&k, rx, ry, 0, 0, 1, cx + rx, cy); pen_close(&k); }
    } else if (!strcasecmp(tag, "line")) {
        pen_move(&k, num(att(d, el, "x1"), 0, C->vw), num(att(d, el, "y1"), 0, C->vh)); pen_line(&k, num(att(d, el, "x2"), 0, C->vw), num(att(d, el, "y2"), 0, C->vh)); g.fill.kind = 0;
    } else if (!strcasecmp(tag, "polyline") || !strcasecmp(tag, "polygon")) {
        const char *s = att(d, el, "points"); float x, y; int first = 1;
        while (s && next_num(&s, &x) && next_num(&s, &y)) { if (first) pen_move(&k, x, y); else pen_line(&k, x, y); first = 0; }
        if (!strcasecmp(tag, "polygon")) pen_close(&k);
    }
    if (P.n) {
        if (g.fill.kind == 3 || g.stroke.kind == 3) {
            float det = m.a * m.d - m.b * m.c;
            if (fabsf(det) > 1e-9f) { float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
                for (uint32_t i = 0; i < P.n; i++) { float dx = P.p[i].x - m.e, dy = P.p[i].y - m.f, x = (m.d * dx - m.c * dy) / det, y = (-m.b * dx + m.a * dy) / det; if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
                bbox[0] = x0; bbox[1] = y0; bbox[2] = x1 - x0; bbox[3] = y1 - y0; }
        }
        paint_shape(C, &g, &P, m, bbox);
    }
    p_free(&P);
}

int svg_intrinsic(dom_document *d, uint32_t svg, int *w, int *h) {
    const char *aw = att(d, svg, "width"), *ah = att(d, svg, "height"), *vb = att(d, svg, "viewBox");
    float fw = aw && !strchr(aw, '%') ? num(aw, -1, 0) : -1, fh = ah && !strchr(ah, '%') ? num(ah, -1, 0) : -1, v[4] = { 0, 0, 0, 0 };
    if (vb) for (int i = 0; i < 4; i++) if (!next_num(&vb, &v[i])) { v[2] = v[3] = 0; break; }
    if (v[2] > 0 && v[3] > 0) {
        if (fw < 0 && fh < 0) { float s = 1; if (v[2] > 300 || v[3] > 150) s = fminf(300 / v[2], 150 / v[3]); else if (v[2] < 16 && v[3] < 16) s = 16 / fmaxf(v[2], v[3]); fw = v[2] * s; fh = v[3] * s; }
        else if (fw < 0) fw = fh * v[2] / v[3]; else if (fh < 0) fh = fw * v[3] / v[2];
    }
    if (fw < 0) fw = 300; if (fh < 0) fh = 150;
    *w = fw > 8192 ? 8192 : (int)(fw + .5f); *h = fh > 8192 ? 8192 : (int)(fh + .5f); return 1;
}
int svg_render(dom_document *d, uint32_t svg, int w, int h, const svg_env *env, image *out) {
    memset(out, 0, sizeof *out);
    if (w <= 0 || h <= 0) return 0; if (w > SVG_MAX_DIM) w = SVG_MAX_DIM; if (h > SVG_MAX_DIM) h = SVG_MAX_DIM;
    ctx C; memset(&C, 0, sizeof C); C.d = d; C.env = env; C.out = out; C.W = w; C.H = h;
    out->w = (uint32_t)w; out->h = (uint32_t)h; out->nframes = 1; out->has_alpha = 1; out->px = calloc((size_t)w * h, 4); C.cover = calloc((size_t)w + 1, sizeof *C.cover);
    if (!out->px || !C.cover) { free(out->px); free(C.cover); out->px = 0; return 0; }
    collect_rules(&C, svg);
    int iw = 0, ih = 0; svg_intrinsic(d, svg, &iw, &ih);
    mat m = { 1, 0, 0, 1, 0, 0 }, v; float bw, bh;
    if (view_box(d, svg, (float)w, (float)h, &v, &bw, &bh)) { m = v; C.vw = bw; C.vh = bh; }
    else { if (iw > 0 && ih > 0) m = mscale((float)w / iw, (float)h / ih); C.vw = (float)iw; C.vh = (float)ih; }
    gstate g; memset(&g, 0, sizeof g);
    g.fill.kind = 1; g.fill.argb = 0xff000000u; g.fill_op = g.stroke_op = g.opacity = 1; g.width = 1; g.miter = 4; g.color = env ? env->color : 0xff000000u;
    cascade(&C, svg, &g);
    if (!(g.visible & 2)) render_children(&C, svg, m, g, 0);
    for (int i = 0; i < C.nrules; i++) free(C.rules[i].decl);
    free(C.rules); free(C.cover); return 1;
}

int svg_sniff(const uint8_t *b, uint32_t n) {
    uint32_t i = 0; if (n >= 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF) i = 3;
    while (i < n && isspace(b[i])) i++;
    if (i >= n || b[i] != '<') return 0;
    uint32_t lim = n < 4096 ? n : 4096;
    for (; i + 4 <= lim; i++) if (!memcmp(b + i, "<svg", 4) || !memcmp(b + i, ":svg", 4)) return 1; else if (i + 5 <= lim && !strncasecmp((const char *)b + i, "<html", 5)) return 0;
    return 0;
}
static uint32_t parse_file(dom_document *d, const uint8_t *b, uint32_t n) {
    if (!n || n > (2u << 20) || !dom_init(d)) return 0;
    uint32_t root = xml_parse(d, (const char *)b, n);
    for (uint32_t c = root ? dom_first_child(d, root) : 0; c; c = dom_next_sibling(d, c)) {
        if (dom_node_kind(d, c) != DOM_ELEMENT) continue;
        const char *nm = dom_node_name(d, c), *colon = strchr(nm, ':'); if (!strcasecmp(colon ? colon + 1 : nm, "svg")) return c;
    }
    dom_free(d); return 0;
}
int svg_file_size(const uint8_t *b, uint32_t n, uint32_t *w, uint32_t *h) {
    dom_document d; uint32_t r = parse_file(&d, b, n); if (!r) return 0;
    int iw = 0, ih = 0; svg_intrinsic(&d, r, &iw, &ih); dom_free(&d);
    *w = (uint32_t)iw; *h = (uint32_t)ih; return iw > 0 && ih > 0;
}
int svg_file_render(const uint8_t *b, uint32_t n, int w, int h, image *out) {
    dom_document d; uint32_t r = parse_file(&d, b, n); if (!r) return 0;
    if (w <= 0 || h <= 0) svg_intrinsic(&d, r, &w, &h);
    int ok = svg_render(&d, r, w, h, 0, out); dom_free(&d); return ok;
}

#include "jsdom.h"
#include "../paint/canvas2d.h"
#include "../paint/font.h"
#include "../codec/image.h"
#include "../style/style.h"
#include "../js/es3_int.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define ARG(i) ((i) < argc ? argv[i] : JV_UNDEF)
#define M(name) static int name(JS *J, jv self, int argc, jv *argv, jv *ret)
static jsctx *CTX(JS *J) { return (jsctx *)J->user; }

static int grad_get(JS *J, jobj *o, jstr *key, jv *out) { (void)J; (void)o; (void)key; (void)out; return 0; }
static const jhost h_grad = { grad_get, 0, 0, 0, "CanvasGradient" }, h_patt = { grad_get, 0, 0, 0, "CanvasPattern" };
static int ctx_get(JS *J, jobj *o, jstr *key, jv *out);
static int ctx_put(JS *J, jobj *o, jstr *key, jv v);
static const jhost h_ctx = { ctx_get, ctx_put, 0, 0, "CanvasRenderingContext2D" };

void jsx_canvas_finalize(jobj *o) { if (o->host == &h_grad || o->host == &h_patt) { c2d_paint_unref(o->hdata); o->hdata = 0; } }

static jv str(JS *J, const char *s) { jstr *r = js_str_utf8(J, s, (uint32_t)strlen(s)); return r ? jv_fromstr(r) : JV_UNDEF; }
static int cstr(JS *J, jv v, char *buf, size_t cap) { return !js_to_cstr(J, v, buf, (uint32_t)cap); }
static int num(JS *J, jv v, float *out) { double d; if (js_to_number(J, v, &d)) return 1; *out = (float)d; return 0; }
static int nums(JS *J, int argc, jv *argv, float *f, int n) { for (int i = 0; i < n; i++) if (num(J, ARG(i), &f[i])) return 1; return 0; }
static int fin(const float *f, int n) { for (int i = 0; i < n; i++) if (!(f[i] - f[i] == 0)) return 0; return 1; }
static jv hidden(JS *J, jobj *o, const char *name) { jv v = JV_UNDEF; js_get(J, o, js_intern_cstr(J, name), &v); return v; }
static void hide(JS *J, jobj *o, const char *name, jv v) { jstr *k = js_intern_cstr(J, name); if (k) js_define(J, o, k, v, PF_DONTENUM); }

static int self_canvas(JS *J, jv self, jobj **o, c2d **c) {
    if (!jv_isobj(self) || jv_obj(self)->host != &h_ctx) return js_throw(J, 4, "Illegal invocation");
    *o = jv_obj(self); *c = page_canvas(CTX(J)->pg, (uint32_t)(uintptr_t)(*o)->hdata, 1);
    return *c ? 0 : js_throw(J, 1, "Canvas is not available");
}
#define SELF jobj *o; c2d *c; if (self_canvas(J, self, &o, &c)) return 1; c2d_state *st = c2d_st(c); (void)st; (void)argc; (void)argv; (void)ret
#define PAINTED page_mark_paint(CTX(J)->pg)

static void color_str(uint32_t v, char *b, size_t cap) {
    if ((v >> 24) == 255) snprintf(b, cap, "#%06x", v & 0xffffffu);
    else { char a[16]; snprintf(a, sizeof a, "%.3f", (v >> 24) / 255.0); char *e = a + strlen(a) - 1; while (*e == '0') *e-- = 0; if (*e == '.') *e = 0;
        snprintf(b, cap, "rgba(%u, %u, %u, %s)", v >> 16 & 255, v >> 8 & 255, v & 255, a); }
}
static int parse_color(const char *s, uint32_t *v) {
    while (isspace((unsigned char)*s)) s++;
    if (!strcasecmp(s, "transparent")) { *v = 0; return 1; }
    if (!strcasecmp(s, "currentcolor")) { *v = 0xff000000u; return 1; }
    return cs_parse_color(s, v) != 0;
}

static int parse_font(const char *s, c2d_state *st) {
    float px = 0; int bold = 0, italic = 0; const char *p = s;
    while (*p) {
        while (*p == ' ') p++;
        if ((*p >= '0' && *p <= '9') || *p == '.') {
            char *e; double v = strtod(p, &e);
            if (!strncasecmp(e, "px", 2)) px = (float)v, e += 2; else if (!strncasecmp(e, "pt", 2)) px = (float)(v * 4 / 3), e += 2;
            else if (!strncasecmp(e, "rem", 3)) px = (float)(v * 16), e += 3; else if (!strncasecmp(e, "em", 2)) px = (float)(v * 10), e += 2;
            else if (*e == '%') px = (float)(v / 10), e++; else { if (v >= 600) bold = 1; p = e; continue; }
            p = e; if (*p == '/') { p++; while (*p && *p != ' ') p++; }
            break;
        }
        if (!strncasecmp(p, "bold", 4)) bold = 1; else if (!strncasecmp(p, "italic", 6) || !strncasecmp(p, "oblique", 7)) italic = 1;
        while (*p && *p != ' ') p++;
    }
    if (!(px > 0)) return 0;
    while (*p == ' ') p++; if (!*p) return 0;
    char fam[64]; size_t n = 0; if (*p == '"' || *p == '\'') p++;
    while (*p && *p != ',' && *p != '"' && *p != '\'' && n + 1 < sizeof fam) fam[n++] = (char)tolower((unsigned char)*p++); fam[n] = 0;
    int f = FONT_SANS;
    if (strstr(fam, "mono") || strstr(fam, "courier") || strstr(fam, "consol")) f = FONT_MONO;
    else if (!strcmp(fam, "serif") || strstr(fam, "times") || strstr(fam, "georgia") || strstr(fam, "garamond")) f = FONT_SERIF;
    st->font = (uint8_t)(f + bold); st->italic = (uint8_t)italic; st->font_px = px; return 1;
}

static const char *const comp_names[] = { "source-over", "source-in", "source-out", "source-atop", "destination-over", "destination-in", "destination-out", "destination-atop",
    "lighter", "copy", "xor", "multiply", "screen", "overlay", "darken", "lighten", "difference", "exclusion", "hard-light" };
static const char *const cap_names[] = { "butt", "round", "square" }, *const join_names[] = { "miter", "round", "bevel" };
static const char *const align_names[] = { "start", "end", "left", "right", "center" };
static const char *const base_names[] = { "alphabetic", "top", "hanging", "middle", "ideographic", "bottom" };
static int lookup(const char *const *t, int n, const char *s) { for (int i = 0; i < n; i++) if (!strcmp(t[i], s)) return i; return -1; }
#define COUNT(a) ((int)(sizeof a / sizeof *a))

static int key_is(jstr *k, char *b, size_t cap) {
    if (k->len >= cap) return 0;
    for (uint32_t i = 0; i < k->len; i++) { if (k->s[i] > 127) return 0; b[i] = (char)k->s[i]; }
    b[k->len] = 0; return 1;
}
static int ctx_get(JS *J, jobj *o, jstr *key, jv *out) {
    char k[32]; if (!key_is(key, k, sizeof k) || k[0] == '_' || !islower((unsigned char)k[0])) return 0;
    uint32_t node = (uint32_t)(uintptr_t)o->hdata;
    if (!strcmp(k, "canvas")) { jobj *w = jsx_wrap(CTX(J), node); *out = w ? jv_fromobj(w) : JV_NULL; return 1; }
    static const char *const names[] = { "fillStyle", "strokeStyle", "lineWidth", "globalAlpha", "font", "lineCap", "lineJoin", "miterLimit", "textAlign", "textBaseline",
        "globalCompositeOperation", "shadowColor", "shadowBlur", "shadowOffsetX", "shadowOffsetY", "lineDashOffset", "imageSmoothingEnabled", "imageSmoothingQuality", "filter", "direction" };
    int i = lookup(names, COUNT(names), k); if (i < 0) return 0;
    c2d *c = page_canvas(CTX(J)->pg, node, 1); if (!c) return 0; c2d_state *st = c2d_st(c); char b[64];
    switch (i) {
    case 0: case 1: if (i ? st->stroke_p != 0 : st->fill_p != 0) *out = hidden(J, o, i ? "__ss" : "__fs"); else { color_str(i ? st->stroke : st->fill, b, sizeof b); *out = str(J, b); } return 1;
    case 2: *out = jv_num(st->lw); return 1;
    case 3: *out = jv_num(st->alpha); return 1;
    case 4: { jv f = hidden(J, o, "__font"); *out = jv_isstr(f) ? f : str(J, "10px sans-serif"); return 1; }
    case 5: *out = str(J, cap_names[st->cap]); return 1;
    case 6: *out = str(J, join_names[st->join]); return 1;
    case 7: *out = jv_num(st->miter); return 1;
    case 8: *out = str(J, align_names[st->align]); return 1;
    case 9: *out = str(J, base_names[st->baseline]); return 1;
    case 10: *out = str(J, comp_names[st->comp]); return 1;
    case 11: color_str(st->shadow, b, sizeof b); *out = str(J, b); return 1;
    case 12: *out = jv_num(st->blur); return 1;
    case 13: *out = jv_num(st->sdx); return 1;
    case 14: *out = jv_num(st->sdy); return 1;
    case 15: *out = jv_num(st->dashoff); return 1;
    case 16: *out = jv_bool(st->smooth); return 1;
    case 17: *out = str(J, "low"); return 1;
    case 18: *out = str(J, "none"); return 1;
    default: *out = str(J, "ltr"); return 1;
    }
}
static int ctx_put(JS *J, jobj *o, jstr *key, jv v) {
    char k[32]; if (!key_is(key, k, sizeof k) || k[0] == '_') return 0;
    c2d *c = page_canvas(CTX(J)->pg, (uint32_t)(uintptr_t)o->hdata, 1); if (!c) return 0;
    c2d_state *st = c2d_st(c); char b[128]; float f; int i;
    if (!strcmp(k, "fillStyle") || !strcmp(k, "strokeStyle")) {
        int stroke = k[0] == 's';
        if (jv_isobj(v) && (jv_obj(v)->host == &h_grad || jv_obj(v)->host == &h_patt)) { c2d_set_paint(c, stroke, jv_obj(v)->hdata); hide(J, o, stroke ? "__ss" : "__fs", v); return 1; }
        if (cstr(J, v, b, sizeof b)) return -1; uint32_t col;
        if (parse_color(b, &col)) { c2d_set_paint(c, stroke, 0); if (stroke) st->stroke = col; else st->fill = col; }
        return 1;
    }
    if (!strcmp(k, "font")) { if (cstr(J, v, b, sizeof b)) return -1; if (parse_font(b, st)) hide(J, o, "__font", str(J, b)); return 1; }
    if (!strcmp(k, "lineCap")) { if (cstr(J, v, b, sizeof b)) return -1; if ((i = lookup(cap_names, COUNT(cap_names), b)) >= 0) st->cap = (uint8_t)i; return 1; }
    if (!strcmp(k, "lineJoin")) { if (cstr(J, v, b, sizeof b)) return -1; if ((i = lookup(join_names, COUNT(join_names), b)) >= 0) st->join = (uint8_t)i; return 1; }
    if (!strcmp(k, "textAlign")) { if (cstr(J, v, b, sizeof b)) return -1; if ((i = lookup(align_names, COUNT(align_names), b)) >= 0) st->align = (uint8_t)i; return 1; }
    if (!strcmp(k, "textBaseline")) { if (cstr(J, v, b, sizeof b)) return -1; if ((i = lookup(base_names, COUNT(base_names), b)) >= 0) st->baseline = (uint8_t)i; return 1; }
    if (!strcmp(k, "globalCompositeOperation")) { if (cstr(J, v, b, sizeof b)) return -1; if ((i = lookup(comp_names, COUNT(comp_names), b)) >= 0) st->comp = (uint8_t)i; return 1; }
    if (!strcmp(k, "shadowColor")) { if (cstr(J, v, b, sizeof b)) return -1; uint32_t col; if (parse_color(b, &col)) st->shadow = col; return 1; }
    if (!strcmp(k, "imageSmoothingEnabled")) { st->smooth = (uint8_t)js_to_boolean(v); return 1; }
    static const char *const names[] = { "lineWidth", "globalAlpha", "miterLimit", "shadowBlur", "shadowOffsetX", "shadowOffsetY", "lineDashOffset" };
    if ((i = lookup(names, COUNT(names), k)) < 0) return 0;
    if (num(J, v, &f)) return -1; if (!(f - f == 0)) return 1;
    switch (i) {
    case 0: if (f > 0) st->lw = f; break;
    case 1: if (f >= 0 && f <= 1) st->alpha = f; break;
    case 2: if (f > 0) st->miter = f; break;
    case 3: if (f >= 0) st->blur = f; break;
    case 4: st->sdx = f; break;
    case 5: st->sdy = f; break;
    default: st->dashoff = f;
    }
    return 1;
}

M(m_save) {
    SELF;
    jv stack = hidden(J, o, "__st"); if (!jv_isobj(stack)) { jobj *a = js_array_new(J, 0); if (!a) return 0; stack = jv_fromobj(a); hide(J, o, "__st", stack); }
    uint32_t n = jv_obj(stack)->alen; if (n < 3 * 1024) {
        js_put_index(J, jv_obj(stack), n, hidden(J, o, "__fs")); js_put_index(J, jv_obj(stack), n + 1, hidden(J, o, "__ss")); js_put_index(J, jv_obj(stack), n + 2, hidden(J, o, "__font")); }
    c2d_save(c); return 0;
}
M(m_restore) {
    SELF;
    jv stack = hidden(J, o, "__st");
    if (jv_isobj(stack) && jv_obj(stack)->alen >= 3) {
        static const char *const names[] = { "__fs", "__ss", "__font" }; uint32_t n = jv_obj(stack)->alen - 3;
        for (int i = 0; i < 3; i++) { jv v = JV_UNDEF; js_get_index(J, jv_obj(stack), n + (uint32_t)i, &v); hide(J, o, names[i], v); }
        js_put(J, jv_obj(stack), J->a_length, jv_num(n));
    }
    c2d_restore(c); return 0;
}
M(m_reset) { SELF; c2d_reset(c); PAINTED; return 0; }
static c2d_mat mul(c2d_mat m, c2d_mat n) { c2d_mat r = { m.a * n.a + m.c * n.b, m.b * n.a + m.d * n.b, m.a * n.c + m.c * n.d, m.b * n.c + m.d * n.d, m.a * n.e + m.c * n.f + m.e, m.b * n.e + m.d * n.f + m.f }; return r; }
M(m_scale) { SELF; float f[2]; if (nums(J, argc, argv, f, 2)) return 1; if (fin(f, 2)) st->m = mul(st->m, (c2d_mat){ f[0], 0, 0, f[1], 0, 0 }); return 0; }
M(m_translate) { SELF; float f[2]; if (nums(J, argc, argv, f, 2)) return 1; if (fin(f, 2)) st->m = mul(st->m, (c2d_mat){ 1, 0, 0, 1, f[0], f[1] }); return 0; }
M(m_rotate) { SELF; float f[1]; if (nums(J, argc, argv, f, 1)) return 1; if (fin(f, 1)) st->m = mul(st->m, (c2d_mat){ cosf(f[0]), sinf(f[0]), -sinf(f[0]), cosf(f[0]), 0, 0 }); return 0; }
M(m_transform) { SELF; float f[6]; if (nums(J, argc, argv, f, 6)) return 1; if (fin(f, 6)) st->m = mul(st->m, (c2d_mat){ f[0], f[1], f[2], f[3], f[4], f[5] }); return 0; }
static const char *const mat_keys[] = { "a", "b", "c", "d", "e", "f" }, *const mat2d[] = { "m11", "m12", "m21", "m22", "m41", "m42" };
static int mat_arg(JS *J, jv v, float f[6]) {
    for (int i = 0; i < 6; i++) {
        f[i] = i == 0 || i == 3 ? 1 : 0; if (!jv_isobj(v)) continue;
        jv x = JV_UNDEF; if (js_get(J, jv_obj(v), js_intern_cstr(J, mat_keys[i]), &x)) return 1;
        if (x == JV_UNDEF && js_get(J, jv_obj(v), js_intern_cstr(J, mat2d[i]), &x)) return 1;
        if (x != JV_UNDEF && num(J, x, &f[i])) return 1;
    }
    return 0;
}
M(m_setTransform) {
    SELF; float f[6];
    if (argc < 6) { if (mat_arg(J, ARG(0), f)) return 1; } else if (nums(J, argc, argv, f, 6)) return 1;
    if (fin(f, 6)) st->m = (c2d_mat){ f[0], f[1], f[2], f[3], f[4], f[5] }; return 0;
}
M(m_resetTransform) { SELF; st->m = (c2d_mat){ 1, 0, 0, 1, 0, 0 }; return 0; }
M(m_getTransform) {
    SELF; float f[6] = { st->m.a, st->m.b, st->m.c, st->m.d, st->m.e, st->m.f };
    jobj *r = js_obj_new(J, J->objproto, C_OBJECT); if (!r) return 0; *ret = jv_fromobj(r);
    for (int i = 0; i < 6; i++) { js_define_cstr(J, r, mat_keys[i], jv_num(f[i]), 0); js_define_cstr(J, r, mat2d[i], jv_num(f[i]), 0); }
    js_define_cstr(J, r, "is2D", JV_TRUE, 0); js_define_cstr(J, r, "isIdentity", jv_bool(f[0] == 1 && !f[1] && !f[2] && f[3] == 1 && !f[4] && !f[5]), 0); return 0;
}
M(m_setLineDash) {
    SELF; if (!jv_isobj(ARG(0))) return js_throw(J, 4, "setLineDash requires a list");
    jv lv = JV_UNDEF; if (js_get(J, jv_obj(ARG(0)), J->a_length, &lv)) return 1; float n; if (num(J, lv, &n)) return 1;
    float d[16]; int cnt = n > 16 ? 16 : n > 0 ? (int)n : 0;
    for (int i = 0; i < cnt; i++) { jv x = JV_UNDEF; if (js_get_index(J, jv_obj(ARG(0)), (uint32_t)i, &x) || num(J, x, &d[i])) return 1; if (!(d[i] >= 0) || !(d[i] - d[i] == 0)) return 0; }
    if (cnt & 1) { if (cnt > 8) cnt = 8; else { for (int i = 0; i < cnt; i++) d[cnt + i] = d[i]; cnt *= 2; } }
    memcpy(st->dash, d, (size_t)cnt * sizeof *d); st->ndash = (uint8_t)cnt; return 0;
}
M(m_getLineDash) {
    SELF; jobj *a = js_array_new(J, 0); if (!a) return 0; *ret = jv_fromobj(a);
    for (int i = 0; i < st->ndash; i++) js_put_index(J, a, (uint32_t)i, jv_num(st->dash[i])); return 0;
}

M(m_beginPath) { SELF; c2d_begin(c); return 0; }
M(m_closePath) { SELF; c2d_close(c); return 0; }
#define PATH(name, n, call) M(name) { SELF; float f[n]; if (nums(J, argc, argv, f, n)) return 1; call; return 0; }
PATH(m_moveTo, 2, c2d_move(c, f[0], f[1]))
PATH(m_lineTo, 2, c2d_line(c, f[0], f[1]))
PATH(m_quadraticCurveTo, 4, c2d_quad(c, f[0], f[1], f[2], f[3]))
PATH(m_bezierCurveTo, 6, c2d_bezier(c, f[0], f[1], f[2], f[3], f[4], f[5]))
PATH(m_rect, 4, c2d_rect(c, f[0], f[1], f[2], f[3]))
M(m_arc) {
    SELF; float f[5]; if (nums(J, argc, argv, f, 5)) return 1;
    if (f[2] < 0) return js_throw(J, 1, "IndexSizeError: negative radius");
    c2d_ellipse(c, f[0], f[1], f[2], f[2], 0, f[3], f[4], js_to_boolean(ARG(5))); return 0;
}
M(m_ellipse) {
    SELF; float f[7]; if (nums(J, argc, argv, f, 7)) return 1;
    if (f[2] < 0 || f[3] < 0) return js_throw(J, 1, "IndexSizeError: negative radius");
    c2d_ellipse(c, f[0], f[1], f[2], f[3], f[4], f[5], f[6], js_to_boolean(ARG(7))); return 0;
}
M(m_arcTo) { SELF; float f[5]; if (nums(J, argc, argv, f, 5)) return 1; if (f[4] < 0) return js_throw(J, 1, "IndexSizeError: negative radius"); c2d_arc_to(c, f[0], f[1], f[2], f[3], f[4]); return 0; }
M(m_roundRect) {
    SELF; float f[4], r[4] = { 0 }; if (nums(J, argc, argv, f, 4)) return 1;
    jv rv = ARG(4);
    if (jv_isobj(rv) && jv_obj(rv)->cls == C_ARRAY) {
        float v[4] = { 0 }; uint32_t n = jv_obj(rv)->alen; if (!n || n > 4) return js_throw(J, 1, "roundRect: 1 to 4 radii expected");
        for (uint32_t i = 0; i < n; i++) { jv x = JV_UNDEF; if (js_get_index(J, jv_obj(rv), i, &x)) return 1; if (jv_isobj(x)) js_get(J, jv_obj(x), js_intern_cstr(J, "x"), &x); if (num(J, x, &v[i])) return 1; }
        r[0] = v[0]; r[1] = n > 1 ? v[1] : v[0]; r[2] = n > 2 ? v[2] : v[0]; r[3] = n > 3 ? v[3] : r[1];
    } else if (rv != JV_UNDEF) { if (num(J, rv, &r[0])) return 1; r[1] = r[2] = r[3] = r[0]; }
    c2d_round_rect(c, f[0], f[1], f[2], f[3], r); return 0;
}

static int evenodd_arg(JS *J, jv v) { char b[16]; return jv_isstr(v) && !cstr(J, v, b, sizeof b) && !strcmp(b, "evenodd"); }
static int with_path(JS *J, jv self, jv path, c2d *c, void **saved) {
    *saved = 0; if (!jv_isobj(path)) return 0;
    jv play = hidden(J, jv_obj(path), "_play"); if (!jv_isobj(play)) return js_throw(J, 4, "not a Path2D");
    *saved = c2d_path_take(c); jv r; return js_call(J, play, path, 1, &self, &r);
}
M(m_fill) {
    SELF; void *saved; jv path = jv_isobj(ARG(0)) ? ARG(0) : JV_UNDEF; int eo = evenodd_arg(J, path == JV_UNDEF ? ARG(0) : ARG(1));
    int e = with_path(J, self, path, c, &saved); if (!e) { c2d_fill(c, eo); PAINTED; } if (saved) c2d_path_put(c, saved); return e;
}
M(m_stroke) { SELF; void *saved; int e = with_path(J, self, ARG(0), c, &saved); if (!e) { c2d_stroke(c); PAINTED; } if (saved) c2d_path_put(c, saved); return e; }
M(m_clip) {
    SELF; void *saved; jv path = jv_isobj(ARG(0)) ? ARG(0) : JV_UNDEF; int eo = evenodd_arg(J, path == JV_UNDEF ? ARG(0) : ARG(1));
    int e = with_path(J, self, path, c, &saved); if (!e) c2d_clip(c, eo); if (saved) c2d_path_put(c, saved); return e;
}
static int hit(JS *J, jv self, int argc, jv *argv, jv *ret, int stroke) {
    SELF; void *saved; int at = jv_isobj(ARG(0)) ? 1 : 0; float f[2]; if (num(J, ARG(at), &f[0]) || num(J, ARG(at + 1), &f[1])) return 1;
    int e = with_path(J, self, at ? ARG(0) : JV_UNDEF, c, &saved);
    if (!e) *ret = jv_bool(stroke ? c2d_point_in_stroke(c, f[0], f[1]) : c2d_point_in_path(c, f[0], f[1], evenodd_arg(J, ARG(at + 2))));
    if (saved) c2d_path_put(c, saved); return e;
}
M(m_isPointInPath) { return hit(J, self, argc, argv, ret, 0); }
M(m_isPointInStroke) { return hit(J, self, argc, argv, ret, 1); }
#define RECT(name, call) M(name) { SELF; float f[4]; if (nums(J, argc, argv, f, 4)) return 1; call; PAINTED; return 0; }
RECT(m_fillRect, c2d_fill_rect(c, f[0], f[1], f[2], f[3]))
RECT(m_strokeRect, c2d_stroke_rect(c, f[0], f[1], f[2], f[3]))
RECT(m_clearRect, c2d_clear_rect(c, f[0], f[1], f[2], f[3]))

static int text(JS *J, jv self, int argc, jv *argv, jv *ret, int stroke) {
    SELF; jstr *s; if (js_to_string(J, ARG(0), &s)) return 1; js_push(J, jv_fromstr(s));
    float f[3] = { 0, 0, INFINITY }; int e = num(J, ARG(1), &f[0]) || num(J, ARG(2), &f[1]) || (ARG(3) != JV_UNDEF && num(J, ARG(3), &f[2]));
    if (!e) { c2d_text(c, s->s, s->len, f[0], f[1], f[2], stroke); PAINTED; }
    js_pop(J, 1); return e;
}
M(m_fillText) { return text(J, self, argc, argv, ret, 0); }
M(m_strokeText) { return text(J, self, argc, argv, ret, 1); }
M(m_measureText) {
    SELF; jstr *s; if (js_to_string(J, ARG(0), &s)) return 1;
    float w = c2d_measure(st, s->s, s->len); int asc, desc, gap; font_vmetrics(st->font, &asc, &desc, &gap);
    double a = asc * st->font_px / 2048.0, d = fabs(desc * st->font_px / 2048.0);
    jobj *r = js_obj_new(J, J->objproto, C_OBJECT); if (!r) return 0; *ret = jv_fromobj(r);
    static const char *const names[] = { "width", "actualBoundingBoxLeft", "actualBoundingBoxRight", "actualBoundingBoxAscent", "actualBoundingBoxDescent", "fontBoundingBoxAscent", "fontBoundingBoxDescent", "emHeightAscent", "emHeightDescent" };
    double v[] = { w, 0, w, a * .8, d * .5, a, d, a, d };
    for (int i = 0; i < 9; i++) js_define_cstr(J, r, names[i], jv_num(v[i]), 0);
    return 0;
}

static int image_of(JS *J, jv v, image *im, int *taint) {
    memset(im, 0, sizeof *im); *taint = 0;
    uint32_t n = jsx_node_of(CTX(J), v);
    if (!n && jv_isobj(v)) n = jsx_node_of(CTX(J), hidden(J, jv_obj(v), "_canvas"));
    if (!n) return js_throw(J, 4, "The image argument is not an image source");
    page_canvas_source(CTX(J)->pg, n, im, taint); return 0;
}
M(m_drawImage) {
    SELF; image im; int taint; if (image_of(J, ARG(0), &im, &taint)) return 1;
    float f[8]; if (nums(J, argc - 1, argv + 1, f, argc >= 9 ? 8 : argc >= 5 ? 4 : 2)) return 1;
    if (!im.px) return 0;
    float iw = (float)im.w, ih = (float)im.h;
    if (argc >= 9) c2d_draw_image(c, im.px, (int)im.w, (int)im.h, f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7]);
    else c2d_draw_image(c, im.px, (int)im.w, (int)im.h, 0, 0, iw, ih, f[0], f[1], argc >= 5 ? f[2] : iw, argc >= 5 ? f[3] : ih);
    if (taint) page_canvas_taint(CTX(J)->pg, (uint32_t)(uintptr_t)o->hdata);
    PAINTED; return 0;
}
static int new_paint(JS *J, c2d_paint *p, const jhost *h, const char *iface, jv *ret) {
    jv ctor = JV_UNDEF, proto = JV_UNDEF; js_get(J, J->global, js_intern_cstr(J, iface), &ctor); if (jv_isobj(ctor)) js_get(J, jv_obj(ctor), J->a_prototype, &proto);
    jobj *r = js_obj_new(J, jv_isobj(proto) ? jv_obj(proto) : J->objproto, C_HOST); if (!r || !p) { c2d_paint_unref(p); return js_throw(J, 1, "out of memory"); }
    r->host = h; r->hdata = p; *ret = jv_fromobj(r); return 0;
}
M(m_addColorStop) {
    (void)ret; if (!jv_isobj(self) || jv_obj(self)->host != &h_grad) return js_throw(J, 4, "Illegal invocation");
    float off; if (num(J, ARG(0), &off)) return 1; char b[128]; if (cstr(J, ARG(1), b, sizeof b)) return 1;
    if (!(off >= 0 && off <= 1)) return js_throw(J, 1, "IndexSizeError: offset must be between 0 and 1");
    uint32_t col; if (!parse_color(b, &col)) return js_throw(J, 2, "SyntaxError: invalid color");
    c2d_paint_stop(jv_obj(self)->hdata, off, col); return 0;
}
static int gradient(JS *J, jv self, int argc, jv *argv, jv *ret, int type, int n) {
    SELF; float f[6] = { 0 }; if (nums(J, argc, argv, f, n)) return 1;
    if (!fin(f, n)) return js_throw(J, 4, "non-finite gradient coordinates");
    if (type == C2D_RADIAL && (f[2] < 0 || f[5] < 0)) return js_throw(J, 1, "IndexSizeError: negative radius");
    return new_paint(J, c2d_gradient(type, f), &h_grad, "CanvasGradient", ret);
}
M(m_createLinearGradient) { return gradient(J, self, argc, argv, ret, C2D_LINEAR, 4); }
M(m_createRadialGradient) { return gradient(J, self, argc, argv, ret, C2D_RADIAL, 6); }
M(m_createConicGradient) { return gradient(J, self, argc, argv, ret, C2D_CONIC, 3); }
M(m_createPattern) {
    SELF; image im; int taint; if (image_of(J, ARG(0), &im, &taint)) return 1; char b[16] = "repeat";
    if (ARG(1) != JV_UNDEF && ARG(1) != JV_NULL && cstr(J, ARG(1), b, sizeof b)) return 1;
    int rx = !*b || !strcmp(b, "repeat") || !strcmp(b, "repeat-x"), ry = !*b || !strcmp(b, "repeat") || !strcmp(b, "repeat-y");
    if (!rx && !ry && strcmp(b, "no-repeat")) return js_throw(J, 2, "SyntaxError: invalid repetition");
    if (!im.px) { *ret = JV_NULL; return 0; }
    if (taint) page_canvas_taint(CTX(J)->pg, (uint32_t)(uintptr_t)o->hdata);
    return new_paint(J, c2d_pattern(im.px, (int)im.w, (int)im.h, rx, ry), &h_patt, "CanvasPattern", ret);
}
M(m_setPatternTransform) {
    (void)ret; if (!jv_isobj(self) || jv_obj(self)->host != &h_patt) return js_throw(J, 4, "Illegal invocation");
    float f[6]; if (mat_arg(J, ARG(0), f)) return 1;
    if (fin(f, 6)) c2d_paint_matrix(jv_obj(self)->hdata, (c2d_mat){ f[0], f[1], f[2], f[3], f[4], f[5] }); return 0;
}

static int new_image_data(JS *J, uint32_t w, uint32_t h, jv data, uint8_t **bytes, jv *ret) {
    if (data == JV_UNDEF) { data = js_new_u8clamped(J, w * h * 4, bytes); if (data == JV_UNDEF) return 1; }
    js_push(J, data);
    jv ctor = JV_UNDEF, proto = JV_UNDEF; js_get(J, J->global, js_intern_cstr(J, "ImageData"), &ctor); if (jv_isobj(ctor)) js_get(J, jv_obj(ctor), J->a_prototype, &proto);
    jobj *r = js_obj_new(J, jv_isobj(proto) ? jv_obj(proto) : J->objproto, C_OBJECT); if (!r) { js_pop(J, 1); return js_throw(J, 1, "out of memory"); }
    js_define_cstr(J, r, "width", jv_num(w), PF_RO); js_define_cstr(J, r, "height", jv_num(h), PF_RO); js_define_cstr(J, r, "data", data, PF_RO); js_define_cstr(J, r, "colorSpace", str(J, "srgb"), PF_RO);
    *ret = jv_fromobj(r); js_pop(J, 1); return 0;
}
static int data_size(JS *J, float w, float h, uint32_t *ow, uint32_t *oh) {
    w = fabsf(truncf(w)); h = fabsf(truncf(h));
    if (!(w >= 1 && h >= 1)) return js_throw(J, 1, "IndexSizeError: the source width or height is 0");
    if ((double)w * h > 8388608.0) return js_throw(J, 1, "ImageData is too large");
    *ow = (uint32_t)w; *oh = (uint32_t)h; return 0;
}
M(image_data_ctor) {
    (void)self; if (!J->constructing) return js_throw(J, 4, "Constructor ImageData requires 'new'");
    float w, h; uint32_t iw, ih; uint8_t *bytes;
    if (jv_isobj(ARG(0))) {
        uint32_t n; if (!js_typed_bytes(ARG(0), &n)) return js_throw(J, 4, "ImageData: data must be a Uint8ClampedArray");
        if (num(J, ARG(1), &w)) return 1; if (!(w >= 1) || n % 4 || n / 4 % (uint32_t)w) return js_throw(J, 1, "IndexSizeError: data length does not match width");
        h = (float)(n / 4 / (uint32_t)w); if (argc > 2) { float g; if (num(J, ARG(2), &g)) return 1; if (g != h) return js_throw(J, 1, "IndexSizeError: data length does not match height"); }
        if (data_size(J, w, h, &iw, &ih)) return 1;
        return new_image_data(J, iw, ih, ARG(0), &bytes, ret);
    }
    if (num(J, ARG(0), &w) || num(J, ARG(1), &h) || data_size(J, w, h, &iw, &ih)) return 1;
    return new_image_data(J, iw, ih, JV_UNDEF, &bytes, ret);
}
M(m_createImageData) {
    SELF; float w, h; uint32_t iw, ih; uint8_t *bytes;
    if (jv_isobj(ARG(0))) {
        jv a = JV_UNDEF, b = JV_UNDEF; js_get(J, jv_obj(ARG(0)), js_intern_cstr(J, "width"), &a); js_get(J, jv_obj(ARG(0)), js_intern_cstr(J, "height"), &b);
        if (num(J, a, &w) || num(J, b, &h)) return 1;
    } else if (num(J, ARG(0), &w) || num(J, ARG(1), &h)) return 1;
    if (data_size(J, w, h, &iw, &ih)) return 1;
    return new_image_data(J, iw, ih, JV_UNDEF, &bytes, ret);
}
M(m_getImageData) {
    SELF; float f[4]; if (nums(J, argc, argv, f, 4)) return 1; uint32_t w, h; uint8_t *bytes;
    if (!fin(f, 4)) return js_throw(J, 4, "non-finite argument");
    if (page_canvas_tainted(CTX(J)->pg, (uint32_t)(uintptr_t)o->hdata)) return js_throw(J, 4, "SecurityError: the canvas has been tainted by cross-origin data");
    if (data_size(J, f[2], f[3], &w, &h)) return 1;
    if (f[2] < 0) f[0] += f[2]; if (f[3] < 0) f[1] += f[3];
    if (fabsf(f[0]) > 1e7f || fabsf(f[1]) > 1e7f) f[0] = f[1] = 1e7f;
    if (new_image_data(J, w, h, JV_UNDEF, &bytes, ret)) return 1;
    c2d_get_data(c, (int)f[0], (int)f[1], (int)w, (int)h, bytes); return 0;
}
M(m_putImageData) {
    SELF; if (!jv_isobj(ARG(0))) return js_throw(J, 4, "putImageData: ImageData expected");
    jv wv = JV_UNDEF, hv = JV_UNDEF, dv = JV_UNDEF; jobj *d = jv_obj(ARG(0));
    if (js_get(J, d, js_intern_cstr(J, "width"), &wv) || js_get(J, d, js_intern_cstr(J, "height"), &hv) || js_get(J, d, js_intern_cstr(J, "data"), &dv)) return 1;
    float w, h, f[6] = { 0 }; if (num(J, wv, &w) || num(J, hv, &h) || nums(J, argc - 1, argv + 1, f, argc >= 7 ? 6 : 2)) return 1;
    uint32_t n; uint8_t *bytes = js_typed_bytes(dv, &n);
    if (!bytes || !(w >= 1 && h >= 1) || (double)w * h * 4 > n || !fin(f, 6)) return js_throw(J, 4, "putImageData: invalid ImageData");
    if (argc < 7) { f[2] = f[3] = 0; f[4] = w; f[5] = h; }
    for (int i = 0; i < 6; i++) f[i] = f[i] > 1e7f ? 1e7f : f[i] < -1e7f ? -1e7f : f[i];
    c2d_put_data(c, bytes, (int)w, (int)h, (int)f[0], (int)f[1], (int)f[2], (int)f[3], (int)f[4], (int)f[5]); PAINTED; return 0;
}
M(m_getContextAttributes) {
    SELF; jobj *r = js_obj_new(J, J->objproto, C_OBJECT); if (!r) return 0; *ret = jv_fromobj(r);
    js_define_cstr(J, r, "alpha", JV_TRUE, 0); js_define_cstr(J, r, "desynchronized", JV_FALSE, 0); js_define_cstr(J, r, "willReadFrequently", JV_FALSE, 0); js_define_cstr(J, r, "colorSpace", str(J, "srgb"), 0); return 0;
}
M(m_isContextLost) { (void)J; (void)self; (void)argc; (void)argv; *ret = JV_FALSE; return 0; }
M(m_drawFocus) { (void)J; (void)self; (void)argc; (void)argv; (void)ret; return 0; }

static jobj *iface(JS *J, const char *name, jnative fn) {
    jobj *proto = js_obj_new(J, J->objproto, C_OBJECT); jobj *c = js_func_native(J, name, fn, 0); if (!c || !proto) return 0;
    c->ext = 1; js_define(J, c, J->a_prototype, jv_fromobj(proto), PF_RO | PF_DONTENUM | PF_DONTDEL); js_define(J, proto, J->a_constructor, jv_fromobj(c), PF_DONTENUM);
    js_define_cstr(J, J->global, name, jv_fromobj(c), PF_DONTENUM); return proto;
}
M(illegal_ctor) { (void)self; (void)argc; (void)argv; (void)ret; return js_throw(J, 4, "Illegal constructor"); }
void jsx_init_canvas(jsctx *X) {
    JS *J = X->J;
    static const struct { const char *n; jnative f; int a; } fns[] = {
        { "save", m_save, 0 }, { "restore", m_restore, 0 }, { "reset", m_reset, 0 }, { "scale", m_scale, 2 }, { "rotate", m_rotate, 1 }, { "translate", m_translate, 2 }, { "transform", m_transform, 6 },
        { "setTransform", m_setTransform, 6 }, { "resetTransform", m_resetTransform, 0 }, { "getTransform", m_getTransform, 0 }, { "setLineDash", m_setLineDash, 1 }, { "getLineDash", m_getLineDash, 0 },
        { "beginPath", m_beginPath, 0 }, { "closePath", m_closePath, 0 }, { "moveTo", m_moveTo, 2 }, { "lineTo", m_lineTo, 2 }, { "quadraticCurveTo", m_quadraticCurveTo, 4 }, { "bezierCurveTo", m_bezierCurveTo, 6 },
        { "rect", m_rect, 4 }, { "roundRect", m_roundRect, 4 }, { "arc", m_arc, 5 }, { "arcTo", m_arcTo, 5 }, { "ellipse", m_ellipse, 7 }, { "fill", m_fill, 0 }, { "stroke", m_stroke, 0 }, { "clip", m_clip, 0 },
        { "isPointInPath", m_isPointInPath, 2 }, { "isPointInStroke", m_isPointInStroke, 2 }, { "fillRect", m_fillRect, 4 }, { "strokeRect", m_strokeRect, 4 }, { "clearRect", m_clearRect, 4 },
        { "fillText", m_fillText, 3 }, { "strokeText", m_strokeText, 3 }, { "measureText", m_measureText, 1 }, { "drawImage", m_drawImage, 3 }, { "createLinearGradient", m_createLinearGradient, 4 },
        { "createRadialGradient", m_createRadialGradient, 6 }, { "createConicGradient", m_createConicGradient, 3 }, { "createPattern", m_createPattern, 2 }, { "createImageData", m_createImageData, 2 },
        { "getImageData", m_getImageData, 4 }, { "putImageData", m_putImageData, 3 }, { "getContextAttributes", m_getContextAttributes, 0 }, { "isContextLost", m_isContextLost, 0 }, { "drawFocusIfNeeded", m_drawFocus, 1 } };
    X->proto_canvas2d = iface(J, "CanvasRenderingContext2D", illegal_ctor);
    if (!X->proto_canvas2d) return;
    for (size_t i = 0; i < sizeof fns / sizeof *fns; i++) js_define_native(J, X->proto_canvas2d, fns[i].n, fns[i].f, (uint32_t)fns[i].a);
    jobj *g = iface(J, "CanvasGradient", illegal_ctor), *p = iface(J, "CanvasPattern", illegal_ctor);
    if (g) js_define_native(J, g, "addColorStop", m_addColorStop, 2);
    if (p) js_define_native(J, p, "setTransform", m_setPatternTransform, 1);
    iface(J, "ImageData", image_data_ctor);
}

static uint32_t canvas_node(JS *J, jv self) { uint32_t n = jsx_node_of(CTX(J), self); return n; }
M(m_getContext) {
    uint32_t n = canvas_node(J, self); if (!n) return js_throw(J, 4, "Illegal invocation");
    char b[24]; if (cstr(J, ARG(0), b, sizeof b)) return 1; *ret = JV_NULL;
    if (strcmp(b, "2d")) return 0;
    jv have = hidden(J, jv_obj(self), "__ctx"); if (jv_isobj(have)) { *ret = have; return 0; }
    if (!page_canvas(CTX(J)->pg, n, 1)) return 0;
    jobj *r = js_obj_new(J, CTX(J)->proto_canvas2d, C_HOST); if (!r) return 0;
    r->host = &h_ctx; r->hdata = (void *)(uintptr_t)n; hide(J, jv_obj(self), "__ctx", jv_fromobj(r)); *ret = jv_fromobj(r); return 0;
}
static int data_url(JS *J, uint32_t n, jv *ret) {
    jsctx *X = CTX(J);
    if (page_canvas_tainted(X->pg, n)) return js_throw(J, 4, "SecurityError: tainted canvases may not be exported");
    c2d *c = page_canvas(X->pg, n, 1); size_t len = 0; uint8_t *png = c ? c2d_png(c, &len) : 0;
    if (!png) { *ret = str(J, "data:,"); return 0; }
    static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t cap = 22 + (len + 2) / 3 * 4 + 1; char *s = malloc(cap); if (!s) { free(png); return js_throw(J, 1, "out of memory"); }
    memcpy(s, "data:image/png;base64,", 22); size_t o = 22;
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = (uint32_t)png[i] << 16 | (i + 1 < len ? (uint32_t)png[i + 1] << 8 : 0) | (i + 2 < len ? png[i + 2] : 0);
        s[o++] = t[v >> 18]; s[o++] = t[v >> 12 & 63]; s[o++] = i + 1 < len ? t[v >> 6 & 63] : '='; s[o++] = i + 2 < len ? t[v & 63] : '=';
    }
    s[o] = 0; *ret = str(J, s); free(s); free(png); return 0;
}
M(m_toDataURL) { (void)argc; (void)argv; uint32_t n = canvas_node(J, self); if (!n) return js_throw(J, 4, "Illegal invocation"); return data_url(J, n, ret); }
void jsx_canvas_methods(jsctx *X, jobj *o) {
    js_define_native(X->J, o, "getContext", m_getContext, 1);
    js_define_native(X->J, o, "toDataURL", m_toDataURL, 0);
}

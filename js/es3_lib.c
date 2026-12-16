#include "es3_int.h"
#include "../platform/platform.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARG(i) ((i) < argc ? argv[i] : JV_UNDEF)
#define NATIVE(name) static int name(JS *J, jv self, int argc, jv *argv, jv *ret)
void js_init_string(JS *J);

typedef struct { uint16_t *p; uint32_t len, cap; } sbuf;
int js_sb_add(sbuf *b, const uint16_t *s, uint32_t n) {
    if (b->len + n > b->cap) {
        uint32_t nc = b->cap ? b->cap : 64; while (nc < b->len + n) nc *= 2;
        uint16_t *np = realloc(b->p, (size_t)nc * 2); if (!np) return 0;
        b->p = np; b->cap = nc;
    }
    if (n) memcpy(b->p + b->len, s, (size_t)n * 2);
    b->len += n; return 1;
}
int js_sb_adda(sbuf *b, const char *s) { uint32_t n = (uint32_t)strlen(s); for (uint32_t i = 0; i < n; i++) { uint16_t c = (uint8_t)s[i]; if (!js_sb_add(b, &c, 1)) return 0; } return 1; }

static double to_integer(double d) { return d != d ? 0 : (isinf(d) ? d : trunc(d)); }
static int arg_int(JS *J, jv v, double *d) { if (js_to_number(J, v, d)) return 1; *d = to_integer(*d); return 0; }
static jobj *make_ctor(JS *J, const char *name, jnative fn, uint32_t nargs, jobj *proto) {
    jobj *c = js_func_native(J, name, fn, nargs);
    c->ext = 1;
    js_define(J, c, J->a_prototype, jv_fromobj(proto), PF_RO | PF_DONTENUM | PF_DONTDEL);
    js_define(J, proto, J->a_constructor, jv_fromobj(c), PF_DONTENUM);
    js_define_cstr(J, J->global, name, jv_fromobj(c), PF_DONTENUM);
    return c;
}
static int result_str(JS *J, sbuf *b, jv *ret) {
    jstr *s = js_str_new(J, b->p, b->len); free(b->p);
    if (!s) return js_throw(J, -1, "out of memory");
    *ret = jv_fromstr(s); return 0;
}

NATIVE(object_ctor) {
    jv v = ARG(0);
    if (JV_TAGOF(v) == JT_UNDEF || JV_TAGOF(v) == JT_NULL) { *ret = J->constructing ? self : jv_fromobj(js_obj_new(J, J->objproto, C_OBJECT)); return 0; }
    jobj *o; if (js_to_object(J, v, &o)) return 1;
    *ret = jv_fromobj(o); return 0;
}
static const char *class_name(jobj *o) {
    switch (o->cls) {
    case C_ARRAY: return "Array"; case C_FUNCTION: return "Function"; case C_ERROR: return "Error"; case C_BOOLEAN: return "Boolean";
    case C_NUMBER: return "Number"; case C_STRING: return "String"; case C_DATE: return "Date"; case C_REGEXP: return "RegExp";
    case C_ARGUMENTS: return "Arguments"; case C_MATH: return "Math"; case C_JSON: return "JSON"; case C_HOST: return o->host && o->host->cls ? o->host->cls : "Object";
    default: return o->host && o->host->cls ? o->host->cls : "Object";
    }
}
NATIVE(object_toString) {
    (void)argc; (void)argv; char b[64];
    if (JV_TAGOF(self) == JT_UNDEF) snprintf(b, sizeof b, "[object Undefined]");
    else if (JV_TAGOF(self) == JT_NULL) snprintf(b, sizeof b, "[object Null]");
    else { jobj *o; if (js_to_object(J, self, &o)) return 1; snprintf(b, sizeof b, "[object %s]", class_name(o)); }
    *ret = jv_fromstr(js_str_ascii(J, b)); return 0;
}
NATIVE(object_toLocaleString) {
    (void)argc; (void)argv; jv f; jobj *o; if (js_to_object(J, self, &o)) return 1;
    if (js_get(J, o, J->a_toString, &f)) return 1;
    return js_call(J, f, self, 0, 0, ret);
}
NATIVE(object_valueOf) { (void)argc; (void)argv; jobj *o; if (js_to_object(J, self, &o)) return 1; *ret = jv_fromobj(o); return 0; }
NATIVE(object_hasOwn) {
    jobj *o; jstr *k; if (js_to_key(J, ARG(0), &k)) return 1;
    if (js_to_object(J, self, &o)) return 1;
    *ret = jv_bool(js_get_own_flags(J, o, k, 0)); return 0;
}
NATIVE(object_isProto) {
    if (!jv_isobj(ARG(0))) { *ret = JV_FALSE; return 0; }
    jobj *o; if (js_to_object(J, self, &o)) return 1;
    for (jobj *p = jv_obj(ARG(0))->proto; p; p = p->proto) if (p == o) { *ret = JV_TRUE; return 0; }
    *ret = JV_FALSE; return 0;
}
NATIVE(object_propEnum) {
    jobj *o; jstr *k; uint8_t fl; if (js_to_key(J, ARG(0), &k)) return 1;
    if (js_to_object(J, self, &o)) return 1;
    *ret = jv_bool(js_get_own_flags(J, o, k, &fl) && !(fl & PF_DONTENUM)); return 0;
}

NATIVE(function_ctor) {
    (void)self; sbuf pb = {0}; jstr *body = J->a_empty;
    for (int i = 0; i < argc; i++) {
        jstr *s; if (js_to_string(J, argv[i], &s)) { free(pb.p); return 1; }
        if (i == argc - 1) body = s; else { if (i) js_sb_adda(&pb, ","); js_sb_add(&pb, s->s, s->len); }
    }
    jstr *params = js_str_new(J, pb.p, pb.len); free(pb.p);
    js_push(J, jv_fromstr(params)); js_push(J, jv_fromstr(body));
    int e = js_function_from_strings(J, params, body, ret);
    js_pop(J, 2); return e;
}
NATIVE(function_proto_call) { (void)J; (void)argc; (void)argv; (void)self; *ret = JV_UNDEF; return 0; }
NATIVE(function_toString) {
    (void)argc; (void)argv;
    if (!js_typeof_is_callable(self)) return js_throw(J, 4, "Function.prototype.toString called on incompatible object");
    jobj *f = jv_obj(self);
    if (f->code && f->code->src) {
        jstr *src = f->code->src; uint32_t a = f->code->pos, e = f->code->end;
        if (e > src->len) e = src->len;
        *ret = jv_fromstr(js_str_new(J, src->s + a, e - a)); return 0;
    }
    jv nm = JV_UNDEF; js_get(J, f, J->a_name, &nm);
    char b[160], n[96] = ""; if (jv_isstr(nm)) { uint32_t l = js_str_to_utf8(jv_str(nm), n, sizeof n - 1); n[l < sizeof n - 1 ? l : sizeof n - 1] = 0; }
    snprintf(b, sizeof b, "function %s() { [native code] }", n);
    *ret = jv_fromstr(js_str_ascii(J, b)); return 0;
}
NATIVE(function_call) {
    if (!js_typeof_is_callable(self)) return js_throw(J, 4, "Function.prototype.call called on non-function");
    return js_call(J, self, ARG(0), argc > 1 ? argc - 1 : 0, argv + 1, ret);
}
NATIVE(function_apply) {
    if (!js_typeof_is_callable(self)) return js_throw(J, 4, "Function.prototype.apply called on non-function");
    jv a = ARG(1); int n = 0; jv *base = J->sp;
    if (JV_TAGOF(a) != JT_UNDEF && JV_TAGOF(a) != JT_NULL) {
        if (!jv_isobj(a)) return js_throw(J, 4, "Function.prototype.apply: arguments list has wrong type");
        jv lv; double d; if (js_get(J, jv_obj(a), J->a_length, &lv) || js_to_number(J, lv, &d)) return 1;
        if (d < 0 || d > (double)(J->stack_end - J->sp) / 2 - 64) return js_throw(J, 1, "Too many arguments");
        n = (int)d;
        for (int i = 0; i < n; i++) { jv e; if (js_get_index(J, jv_obj(a), (uint32_t)i, &e)) return 1; js_push(J, e); }
    }
    int r = js_call(J, self, ARG(0), n, base, ret);
    J->sp = base; return r;
}

static int len_raw(JS *J, jobj *o, uint32_t *len) {
    jv v; double d;
    if (o->cls == C_ARRAY && !o->host) { *len = o->alen; return 0; }
    if (js_get(J, o, J->a_length, &v) || js_to_number(J, v, &d)) return 1;
    *len = (uint32_t)(int64_t)(d != d || d < 0 ? 0 : (d > 4294967295.0 ? 4294967295.0 : d)); return 0;
}
static int len_of(JS *J, jobj *o, uint32_t *len) {
    if (len_raw(J, o, len)) return 1;
    if (*len > (1u << 26)) return js_throw(J, 1, "Array too large for this operation");
    return 0;
}
static int set_len(JS *J, jobj *o, uint32_t n) { return js_put(J, o, J->a_length, jv_num(n)); }
static int this_obj(JS *J, jv self, jobj **o) { return js_to_object(J, self, o); }
NATIVE(array_ctor) {
    jobj *a = js_array_new(J, 0); if (!a) return js_throw(J, -1, "out of memory");
    *ret = jv_fromobj(a);
    if (argc == 1 && jv_isnum(argv[0])) {
        double d = jv_dbl(argv[0]);
        if (d < 0 || d != (double)(uint32_t)d) return js_throw(J, 1, "Invalid array length");
        a->alen = (uint32_t)d; return 0;
    }
    for (int i = 0; i < argc; i++) if (js_put_index(J, a, (uint32_t)i, argv[i])) return 1;
    (void)self; return 0;
}
typedef struct jlink { jobj *o; struct jlink *up; } jlink;
static int join_impl(JS *J, jobj *o, jstr *sep, jv *ret) {
    for (jlink *l = J->joining; l; l = l->up) if (l->o == o) { uint16_t z = 0; jstr *e = js_str_new(J, &z, 0); if (!e) return js_throw(J, 1, "Out of memory"); *ret = jv_fromstr(e); return 0; }
    if ((uintptr_t)__builtin_frame_address(0) < J->cs_limit) return js_throw(J, 1, "Maximum call stack size exceeded");
    uint32_t len; if (len_of(J, o, &len)) return 1;
    jlink me = { o, J->joining }; J->joining = &me;
    sbuf b = {0};
    for (uint32_t i = 0; i < len; i++) {
        if (i) js_sb_add(&b, sep->s, sep->len);
        jv e; if (js_get_index(J, o, i, &e)) { free(b.p); J->joining = me.up; return 1; }
        if (JV_TAGOF(e) == JT_UNDEF || JV_TAGOF(e) == JT_NULL) continue;
        jstr *s; if (js_to_string(J, e, &s)) { free(b.p); J->joining = me.up; return 1; }
        js_sb_add(&b, s->s, s->len);
    }
    J->joining = me.up;
    return result_str(J, &b, ret);
}
NATIVE(array_join) {
    jobj *o; if (this_obj(J, self, &o)) return 1;
    jstr *sep; uint16_t comma = ',';
    if (JV_TAGOF(ARG(0)) == JT_UNDEF) sep = js_str_new(J, &comma, 1); else if (js_to_string(J, ARG(0), &sep)) return 1;
    js_push(J, jv_fromstr(sep)); int e = join_impl(J, o, sep, ret); js_pop(J, 1); return e;
}
NATIVE(array_toString) {
    (void)argc; (void)argv; jobj *o; if (this_obj(J, self, &o)) return 1;
    uint16_t comma = ','; return join_impl(J, o, js_str_new(J, &comma, 1), ret);
}
NATIVE(array_push) {
    jobj *o; uint32_t n; if (this_obj(J, self, &o) || len_raw(J, o, &n)) return 1;
    for (int i = 0; i < argc; i++) if (js_put_index(J, o, n + (uint32_t)i, argv[i])) return 1;
    n += (uint32_t)argc; if (set_len(J, o, n)) return 1;
    *ret = jv_num(n); return 0;
}
NATIVE(array_pop) {
    (void)argc; (void)argv; jobj *o; uint32_t n; if (this_obj(J, self, &o) || len_raw(J, o, &n)) return 1;
    if (!n) { if (set_len(J, o, 0)) return 1; *ret = JV_UNDEF; return 0; }
    jv e; int ok; if (js_get_index(J, o, n - 1, &e)) return 1;
    js_push(J, e); if (js_delete(J, o, js_str_from_index(J, n - 1), &ok) || set_len(J, o, n - 1)) return 1;
    js_pop(J, 1); *ret = e; return 0;
}
int js_elem(JS *J, jobj *o, uint32_t i, jv *v) {
    if (o->cls == C_ARRAY && !o->host && i < o->ecount && o->el[i] != JV_HOLE) { *v = o->el[i]; return 1; }
    jstr *k = js_str_from_index(J, i); if (!js_has(J, o, k)) return 0;
    return js_get(J, o, k, v) ? -1 : 1;
}
static int move_idx(JS *J, jobj *o, uint32_t from, uint32_t to) {
    jstr *fk = js_str_from_index(J, from); jv e;
    if (js_has(J, o, fk)) { if (js_get(J, o, fk, &e)) return 1; return js_put_index(J, o, to, e); }
    int ok; return js_delete(J, o, js_str_from_index(J, to), &ok);
}
NATIVE(array_shift) {
    (void)argc; (void)argv; jobj *o; uint32_t n; if (this_obj(J, self, &o) || len_of(J, o, &n)) return 1;
    if (!n) { if (set_len(J, o, 0)) return 1; *ret = JV_UNDEF; return 0; }
    jv first; if (js_get_index(J, o, 0, &first)) return 1; js_push(J, first);
    if (o->cls == C_ARRAY && !o->host && n == o->ecount) {
        memmove(o->el, o->el + 1, (size_t)(n - 1) * 8); o->ecount--; o->alen--;
    } else {
        for (uint32_t i = 1; i < n; i++) if (move_idx(J, o, i, i - 1)) return 1;
        int ok; if (js_delete(J, o, js_str_from_index(J, n - 1), &ok) || set_len(J, o, n - 1)) return 1;
    }
    js_pop(J, 1); *ret = first; return 0;
}
NATIVE(array_unshift) {
    jobj *o; uint32_t n; if (this_obj(J, self, &o) || len_of(J, o, &n)) return 1;
    if (o->cls == C_ARRAY && !o->host && argc > 0 && n && n == o->ecount && n == o->alen && !(o->oflags & (OF_NOEXT | OF_LENRO | OF_SLOW))) {
        for (int i = 0; i < argc; i++) if (js_put_index(J, o, n + (uint32_t)i, JV_UNDEF)) return 1;
        if (o->ecount == n + (uint32_t)argc) { memmove(o->el + argc, o->el, (size_t)n * sizeof(jv)); memcpy(o->el, argv, (size_t)argc * sizeof(jv)); *ret = jv_num(o->alen); return 0; }
    }
    for (uint32_t i = n; i > 0; i--) if (move_idx(J, o, i - 1, i - 1 + (uint32_t)argc)) return 1;
    for (int i = 0; i < argc; i++) if (js_put_index(J, o, (uint32_t)i, argv[i])) return 1;
    n += (uint32_t)argc; if (set_len(J, o, n)) return 1;
    *ret = jv_num(n); return 0;
}
NATIVE(array_reverse) {
    (void)argc; (void)argv; jobj *o; uint32_t n; if (this_obj(J, self, &o) || len_of(J, o, &n)) return 1;
    for (uint32_t i = 0; i < n / 2; i++) {
        uint32_t j = n - 1 - i; jstr *ki = js_str_from_index(J, i), *kj = js_str_from_index(J, j);
        int hi = js_has(J, o, ki), hj = js_has(J, o, kj); jv a = JV_UNDEF, b = JV_UNDEF; int ok;
        if (hi && js_get(J, o, ki, &a)) return 1;
        if (hj && js_get(J, o, kj, &b)) return 1;
        js_push(J, a); js_push(J, b);
        if (hj) { if (js_put(J, o, ki, b)) return 1; } else if (js_delete(J, o, ki, &ok)) return 1;
        if (hi) { if (js_put(J, o, kj, a)) return 1; } else if (js_delete(J, o, kj, &ok)) return 1;
        js_pop(J, 2);
    }
    *ret = jv_fromobj(o); return 0;
}
static uint32_t rel_index(double d, uint32_t len) {
    d = to_integer(d);
    if (d < 0) { d += len; return d < 0 ? 0 : (uint32_t)d; }
    return d > len ? len : (uint32_t)d;
}
NATIVE(array_slice) {
    jobj *o; uint32_t n; double s, e; if (this_obj(J, self, &o) || len_of(J, o, &n)) return 1;
    if (js_to_number(J, ARG(0), &s)) return 1;
    uint32_t a = rel_index(s, n), b = n;
    if (JV_TAGOF(ARG(1)) != JT_UNDEF) { if (js_to_number(J, ARG(1), &e)) return 1; b = rel_index(e, n); }
    jobj *r = js_array_new(J, 0); if (!r) return js_throw(J, -1, "out of memory");
    *ret = jv_fromobj(r); uint32_t k = 0;
    for (uint32_t i = a; i < b; i++, k++) { jv v; int h = js_elem(J, o, i, &v); if (h < 0 || (h && js_put_index(J, r, k, v))) return 1; }
    if (r->alen < k) r->alen = k;
    return 0;
}
NATIVE(array_splice) {
    jobj *o; uint32_t n; double st, dc; if (this_obj(J, self, &o) || len_of(J, o, &n)) return 1;
    if (js_to_number(J, ARG(0), &st)) return 1;
    uint32_t a = rel_index(st, n);
    if (argc < 2) dc = argc ? n - a : 0; else { if (arg_int(J, argv[1], &dc)) return 1; }
    if (dc < 0) dc = 0;
    if (dc > n - a) dc = n - a;
    uint32_t del = (uint32_t)dc, ins = argc > 2 ? (uint32_t)argc - 2 : 0;
    jobj *r = js_array_new(J, 0); if (!r) return js_throw(J, -1, "out of memory");
    *ret = jv_fromobj(r);
    for (uint32_t i = 0; i < del; i++) { jv v; int h = js_elem(J, o, a + i, &v); if (h < 0 || (h && js_put_index(J, r, i, v))) return 1; }
    if (r->alen < del) r->alen = del;
    if (o->cls == C_ARRAY && !o->host && n == o->ecount && n == o->alen && !(o->oflags & (OF_NOEXT | OF_LENRO | OF_SLOW))) {
        if (ins > del) for (uint32_t i = 0; i < ins - del; i++) if (js_put_index(J, o, n + i, JV_UNDEF)) return 1;
        uint32_t m = n - del + ins, have = ins > del ? m : n;
        if (o->ecount == have && o->alen == have) {
            if (ins != del) memmove(o->el + a + ins, o->el + a + del, (size_t)(n - a - del) * sizeof(jv));
            if (ins) memcpy(o->el + a, argv + 2, (size_t)ins * sizeof(jv));
            o->ecount = o->alen = m; return 0;
        }
    }
    if (ins < del) {
        for (uint32_t k = a; k < n - del; k++) if (move_idx(J, o, k + del, k + ins)) return 1;
        for (uint32_t k = n; k > n - del + ins; k--) { int ok; if (js_delete(J, o, js_str_from_index(J, k - 1), &ok)) return 1; }
    } else if (ins > del) {
        for (uint32_t k = n - del; k > a; k--) if (move_idx(J, o, k + del - 1, k + ins - 1)) return 1;
    }
    for (uint32_t i = 0; i < ins; i++) if (js_put_index(J, o, a + i, argv[2 + i])) return 1;
    return set_len(J, o, n - del + ins);
}
enum { IT_EACH, IT_MAP, IT_FILTER, IT_SOME, IT_EVERY };
static int array_iter(JS *J, jv self, int argc, jv *argv, jv *ret, int mode) {
    jobj *o; uint32_t n; if (this_obj(J, self, &o) || len_of(J, o, &n)) return 1;
    jv fn = ARG(0), that = ARG(1); if (!js_typeof_is_callable(fn)) return js_throw(J, 4, "callback is not a function");
    jobj *r = 0; uint32_t k = 0;
    if (mode == IT_MAP || mode == IT_FILTER) { r = js_array_new(J, 0); if (!r) return js_throw(J, -1, "out of memory"); *ret = jv_fromobj(r); js_push(J, *ret); }
    else *ret = mode == IT_EACH ? JV_UNDEF : mode == IT_SOME ? JV_FALSE : JV_TRUE;
    for (uint32_t i = 0; i < n; i++) {
        jv v, out; int h = js_elem(J, o, i, &v); if (h < 0) return 1; if (!h) continue; js_push(J, v);
        jv a[3] = { v, jv_num(i), jv_fromobj(o) }; if (js_call(J, fn, that, 3, a, &out)) return 1; js_pop(J, 1);
        if (mode == IT_MAP) { if (js_put_index(J, r, i, out)) return 1; }
        else if (mode == IT_FILTER) { if (js_to_boolean(out) && js_put_index(J, r, k++, v)) return 1; }
        else if (mode == IT_SOME && js_to_boolean(out)) { *ret = JV_TRUE; break; }
        else if (mode == IT_EVERY && !js_to_boolean(out)) { *ret = JV_FALSE; break; }
    }
    if (mode == IT_MAP) r->alen = n; else if (mode == IT_FILTER) r->alen = k;
    if (r) js_pop(J, 1);
    return 0;
}
NATIVE(array_forEach) { return array_iter(J, self, argc, argv, ret, IT_EACH); }
NATIVE(array_map) { return array_iter(J, self, argc, argv, ret, IT_MAP); }
NATIVE(array_filter) { return array_iter(J, self, argc, argv, ret, IT_FILTER); }
NATIVE(array_some) { return array_iter(J, self, argc, argv, ret, IT_SOME); }
NATIVE(array_every) { return array_iter(J, self, argc, argv, ret, IT_EVERY); }
NATIVE(array_indexOf) {
    jobj *o; uint32_t n; if (this_obj(J, self, &o) || len_of(J, o, &n)) return 1;
    double from = 0; if (argc > 1 && js_to_number(J, ARG(1), &from)) return 1;
    *ret = jv_num(-1);
    for (uint32_t i = rel_index(from, n); i < n; i++) { jv v; int h = js_elem(J, o, i, &v); if (h < 0) return 1; if (!h) continue;
        if (js_strict_equals(v, ARG(0))) { *ret = jv_num(i); break; } }
    return 0;
}
NATIVE(array_concat) {
    jobj *r = js_array_new(J, 0); if (!r) return js_throw(J, -1, "out of memory");
    *ret = jv_fromobj(r); js_push(J, *ret);
    uint32_t k = 0;
    for (int i = -1; i < argc; i++) {
        jv it = i < 0 ? self : argv[i];
        if (jv_isobj(it) && jv_obj(it)->cls == C_ARRAY) {
            jobj *a = jv_obj(it); uint32_t n; if (len_of(J, a, &n)) return 1;
            for (uint32_t j = 0; j < n; j++) { jv v; int h = js_elem(J, a, j, &v); if (h < 0 || (h && js_put_index(J, r, k + j, v))) return 1; }
            k += n;
        } else {
            jv v = it; jobj *w; if (i < 0 && js_to_object(J, self, &w)) return 1;
            if (i < 0) v = jv_fromobj(w);
            if (js_put_index(J, r, k++, v)) return 1;
        }
    }
    r->alen = k; js_pop(J, 1); return 0;
}
static int sort_less(JS *J, jv cmp, jv a, jv b, int *res) {
    if (JV_TAGOF(a) == JT_UNDEF || JV_TAGOF(b) == JT_UNDEF) { *res = JV_TAGOF(a) == JT_UNDEF ? (JV_TAGOF(b) == JT_UNDEF ? 0 : 1) : -1; return 0; }
    if (js_typeof_is_callable(cmp)) {
        jv args[2] = { a, b }, r; double d;
        if (js_call(J, cmp, JV_UNDEF, 2, args, &r) || js_to_number(J, r, &d)) return 1;
        *res = d < 0 ? -1 : d > 0 ? 1 : 0; return 0;
    }
    jstr *x, *y; if (js_to_string(J, a, &x)) return 1; js_push(J, jv_fromstr(x)); if (js_to_string(J, b, &y)) return 1; js_pop(J, 1);
    uint32_t m = x->len < y->len ? x->len : y->len;
    for (uint32_t i = 0; i < m; i++) if (x->s[i] != y->s[i]) { *res = x->s[i] < y->s[i] ? -1 : 1; return 0; }
    *res = x->len < y->len ? -1 : x->len > y->len ? 1 : 0; return 0;
}
NATIVE(array_sort) {
    jobj *o; uint32_t n; if (this_obj(J, self, &o) || len_of(J, o, &n)) return 1;
    jv cmp = ARG(0);
    if (JV_TAGOF(cmp) != JT_UNDEF && !js_typeof_is_callable(cmp)) return js_throw(J, 4, "sort comparator must be a function");
    jobj *A = js_array_new(J, 0), *B = js_array_new(J, 0); if (!A || !B) return js_throw(J, -1, "out of memory");
    js_push(J, jv_fromobj(A)); js_push(J, jv_fromobj(B));
    uint32_t m = 0, holes = 0;
    for (uint32_t i = 0; i < n; i++) {
        jv v; int h = js_elem(J, o, i, &v); if (h < 0 || (h && js_put_index(J, A, m++, v))) return 1; if (!h) holes++;
    }
    for (uint32_t i = 0; i < m; i++) js_put_index(J, B, i, JV_UNDEF);
    jobj *src = A, *dst = B;
    for (uint32_t w = 1; w < m; w *= 2) {
        for (uint32_t lo = 0; lo < m; lo += 2 * w) {
            uint32_t mid = lo + w < m ? lo + w : m, hi = lo + 2 * w < m ? lo + 2 * w : m, i = lo, j = mid, k = lo;
            while (i < mid && j < hi) {
                int c; if (sort_less(J, cmp, src->el[i], src->el[j], &c)) return 1;
                dst->el[k++] = c <= 0 ? src->el[i++] : src->el[j++];
            }
            while (i < mid) dst->el[k++] = src->el[i++];
            while (j < hi) dst->el[k++] = src->el[j++];
        }
        jobj *t = src; src = dst; dst = t;
    }
    for (uint32_t i = 0; i < m; i++) if (js_put_index(J, o, i, src->el[i])) return 1;
    for (uint32_t i = m; i < m + holes; i++) { int ok; if (js_delete(J, o, js_str_from_index(J, i), &ok)) return 1; }
    js_pop(J, 2); *ret = jv_fromobj(o); return 0;
}

NATIVE(boolean_ctor) {
    int b = js_to_boolean(ARG(0));
    if (J->constructing) { jv_obj(self)->cls = C_BOOLEAN; jv_obj(self)->prim = jv_bool(b); *ret = self; return 0; }
    *ret = jv_bool(b); return 0;
}
static int this_bool(JS *J, jv self, jv *v) {
    if (JV_TAGOF(self) == JT_BOOL) { *v = self; return 0; }
    if (jv_isobj(self) && jv_obj(self)->cls == C_BOOLEAN) { *v = jv_obj(self)->prim; return 0; }
    return js_throw(J, 4, "Boolean.prototype method called on incompatible receiver");
}
NATIVE(boolean_toString) { (void)argc; (void)argv; jv v; if (this_bool(J, self, &v)) return 1; *ret = jv_fromstr(JV_PAY(v) ? J->a_true : J->a_false); return 0; }
NATIVE(boolean_valueOf) { (void)argc; (void)argv; jv v; if (this_bool(J, self, &v)) return 1; *ret = v; return 0; }

NATIVE(number_ctor) {
    double d = 0; jv a0 = argc ? argv[0] : JV_UNDEF;
    if (jv_isobj(a0) && js_to_primitive(J, a0, 1, &a0)) return 1;
    if (argc && js_is_big(a0)) d = js_big_to_double(a0); else if (argc && js_to_number(J, a0, &d)) return 1;
    if (J->constructing) { jv_obj(self)->cls = C_NUMBER; jv_obj(self)->prim = jv_num(d); *ret = self; return 0; }
    *ret = jv_num(d); return 0;
}
static int this_num(JS *J, jv self, double *d) {
    if (jv_isnum(self)) { *d = jv_dbl(self); return 0; }
    if (jv_isobj(self) && jv_obj(self)->cls == C_NUMBER) { *d = jv_dbl(jv_obj(self)->prim); return 0; }
    return js_throw(J, 4, "Number.prototype method called on incompatible receiver");
}
static jstr *radix_str(JS *J, double d, int radix) {
    static const char dg[] = "0123456789abcdefghijklmnopqrstuvwxyz";
    char buf[1100]; int o = 0; int neg = d < 0; if (neg) d = -d;
    double ip = floor(d), fp = d - ip; char tmp[1100]; int t = 0;
    if (ip == 0) tmp[t++] = '0';
    while (ip > 0 && t < 1080) { double q = floor(ip / radix); int r = (int)(ip - q * radix); tmp[t++] = dg[r]; ip = q; }
    if (neg) buf[o++] = '-';
    while (t) buf[o++] = tmp[--t];
    if (fp > 0) {
        buf[o++] = '.';
        for (int i = 0; i < 52 && fp > 0; i++) { fp *= radix; int dgt = (int)fp; buf[o++] = dg[dgt]; fp -= dgt; }
    }
    buf[o] = 0; return js_str_ascii(J, buf);
}
NATIVE(number_toString) {
    double d, r = 10; if (this_num(J, self, &d)) return 1;
    if (JV_TAGOF(ARG(0)) != JT_UNDEF) { if (arg_int(J, argv[0], &r)) return 1; if (r < 2 || r > 36) return js_throw(J, 1, "toString() radix must be between 2 and 36"); }
    if (r == 10 || d != d || isinf(d)) { *ret = jv_fromstr(js_num_to_str(J, d)); return 0; }
    *ret = jv_fromstr(radix_str(J, d, (int)r)); return 0;
}
NATIVE(number_valueOf) { (void)argc; (void)argv; double d; if (this_num(J, self, &d)) return 1; *ret = jv_num(d); return 0; }
static int round_digits(char *dig, int n, int keep) {
    if (keep >= n) { for (int i = n; i < keep; i++) dig[i] = '0'; return 0; }
    int up = dig[keep] >= '5';
    for (int i = keep - 1; up && i >= 0; i--) { if (dig[i] == '9') dig[i] = '0'; else { dig[i]++; up = 0; } }
    if (up) { memmove(dig + 1, dig, (size_t)keep); dig[0] = '1'; return 1; }
    return 0;
}
NATIVE(number_toFixed) {
    double d, f; if (this_num(J, self, &d) || arg_int(J, ARG(0), &f)) return 1;
    if (f < 0 || f > 20) return js_throw(J, 1, "toFixed() digits argument must be between 0 and 20");
    if (d != d || fabs(d) >= 1e21) { *ret = jv_fromstr(js_num_to_str(J, d)); return 0; }
    int neg = d < 0; if (neg) d = -d; if (d == 0) d = 0;
    char raw[400]; snprintf(raw, sizeof raw, "%.*f", (int)f + 30, d);
    char *pt = strchr(raw, '.'); int ilen = (int)(pt - raw);
    char dig[400]; memcpy(dig, raw, (size_t)ilen); memcpy(dig + ilen, pt + 1, strlen(pt + 1)); int total = ilen + (int)strlen(pt + 1);
    int carry = round_digits(dig, total, ilen + (int)f); if (carry) ilen++;
    char out[420]; int o = 0; if (neg && !(d == 0)) {  }
    int allzero = 1; for (int i = 0; i < ilen + (int)f; i++) if (dig[i] != '0') allzero = 0;
    if (neg && !allzero) out[o++] = '-';
    memcpy(out + o, dig, (size_t)ilen); o += ilen;
    if (f > 0) { out[o++] = '.'; memcpy(out + o, dig + ilen, (size_t)f); o += (int)f; }
    out[o] = 0; *ret = jv_fromstr(js_str_ascii(J, out)); return 0;
}
static void exp_digits(double d, int p, char *dig, int *e10) {
    char raw[400]; snprintf(raw, sizeof raw, "%.*e", p + 30, d);
    char *x = strchr(raw, 'e'); int ex = atoi(x + 1); int n = 0;
    for (char *c = raw; c < x; c++) if (*c >= '0' && *c <= '9') dig[n++] = *c;
    if (round_digits(dig, n, p)) ex++;
    *e10 = ex;
}
NATIVE(number_toExponential) {
    double d, f; if (this_num(J, self, &d) || arg_int(J, ARG(0), &f)) return 1;
    if (d != d || isinf(d)) { *ret = jv_fromstr(js_num_to_str(J, d)); return 0; }
    if (f < 0 || f > 20) return js_throw(J, 1, "toExponential() argument must be between 0 and 20");
    int neg = d < 0; if (neg) d = -d;
    char dig[400], out[120]; int e10 = 0, p;
    if (JV_TAGOF(ARG(0)) == JT_UNDEF) {
        jstr *s = js_num_to_str(J, d); char t[64]; uint32_t l = js_str_to_utf8(s, t, 63); t[l] = 0; (void)t;
        for (p = 1; p <= 17; p++) { char b[64]; snprintf(b, sizeof b, "%.*e", p - 1, d); if (strtod(b, 0) == d) break; }
        if (p > 17) p = 17;
    } else p = (int)f + 1;
    if (d == 0) { memset(dig, '0', (size_t)p); e10 = 0; } else exp_digits(d, p, dig, &e10);
    int o = 0; if (neg) out[o++] = '-';
    out[o++] = dig[0]; if (p > 1) { out[o++] = '.'; memcpy(out + o, dig + 1, (size_t)p - 1); o += p - 1; }
    o += snprintf(out + o, 16, "e%c%d", e10 < 0 ? '-' : '+', abs(e10)); out[o] = 0;
    *ret = jv_fromstr(js_str_ascii(J, out)); return 0;
}
NATIVE(number_toPrecision) {
    double d, pr; if (this_num(J, self, &d)) return 1;
    if (JV_TAGOF(ARG(0)) == JT_UNDEF) { *ret = jv_fromstr(js_num_to_str(J, d)); return 0; }
    if (arg_int(J, ARG(0), &pr)) return 1;
    if (d != d || isinf(d)) { *ret = jv_fromstr(js_num_to_str(J, d)); return 0; }
    if (pr < 1 || pr > 21) return js_throw(J, 1, "toPrecision() argument must be between 1 and 21");
    int p = (int)pr, neg = d < 0; if (neg) d = -d;
    char dig[400], out[160]; int e10 = 0, o = 0;
    if (d == 0) memset(dig, '0', (size_t)p); else exp_digits(d, p, dig, &e10);
    if (neg) out[o++] = '-';
    if (e10 < -6 || e10 >= p) {
        out[o++] = dig[0]; if (p > 1) { out[o++] = '.'; memcpy(out + o, dig + 1, (size_t)p - 1); o += p - 1; }
        o += snprintf(out + o, 16, "e%c%d", e10 < 0 ? '-' : '+', abs(e10));
    } else if (e10 >= 0) {
        memcpy(out + o, dig, (size_t)e10 + 1); o += e10 + 1;
        if (p > e10 + 1) { out[o++] = '.'; memcpy(out + o, dig + e10 + 1, (size_t)(p - e10 - 1)); o += p - e10 - 1; }
    } else {
        out[o++] = '0'; out[o++] = '.'; for (int i = 0; i < -e10 - 1; i++) out[o++] = '0';
        memcpy(out + o, dig, (size_t)p); o += p;
    }
    out[o] = 0; *ret = jv_fromstr(js_str_ascii(J, out)); return 0;
}

#define MATH1(name, expr) NATIVE(math_##name) { (void)self; double x; if (js_to_number(J, ARG(0), &x)) return 1; *ret = jv_num(expr); return 0; }
MATH1(abs, fabs(x)) MATH1(acos, acos(x)) MATH1(asin, asin(x)) MATH1(atan, atan(x)) MATH1(ceil, ceil(x)) MATH1(cos, cos(x))
MATH1(exp, exp(x)) MATH1(floor, floor(x)) MATH1(log, log(x)) MATH1(sin, sin(x)) MATH1(sqrt, sqrt(x)) MATH1(tan, tan(x))
static double round_half_up(double x) {
    if (x != x || isinf(x) || fabs(x) >= 4503599627370496.0) return x;
    double r = floor(x); if (x - r >= 0.5) r += 1;
    return (r == 0 && (x < 0 || signbit(x))) ? -0.0 : r;
}
MATH1(round, round_half_up(x))
NATIVE(math_atan2) { (void)self; double y, x; if (js_to_number(J, ARG(0), &y) || js_to_number(J, ARG(1), &x)) return 1; *ret = jv_num(atan2(y, x)); return 0; }
NATIVE(math_pow) {
    (void)self; double x, y; if (js_to_number(J, ARG(0), &x) || js_to_number(J, ARG(1), &y)) return 1;
    *ret = jv_num((y != y || (isinf(y) && fabs(x) == 1)) ? NAN : y == 0 ? 1 : pow(x, y)); return 0;
}
NATIVE(math_max) {
    (void)self; double r = -INFINITY;
    for (int i = 0; i < argc; i++) { double x; if (js_to_number(J, argv[i], &x)) return 1; if (x != x) r = NAN; else if (r == r && (x > r || (x == 0 && r == 0 && !signbit(x)))) r = x; }
    *ret = jv_num(r); return 0;
}
NATIVE(math_min) {
    (void)self; double r = INFINITY;
    for (int i = 0; i < argc; i++) { double x; if (js_to_number(J, argv[i], &x)) return 1; if (x != x) r = NAN; else if (r == r && (x < r || (x == 0 && r == 0 && signbit(x)))) r = x; }
    *ret = jv_num(r); return 0;
}
#define MH(name, expr) static double mh_##name(double x, double y) { (void)y; return expr; }
MH(abs, fabs(x)) MH(acos, acos(x)) MH(asin, asin(x)) MH(atan, atan(x)) MH(ceil, ceil(x)) MH(cos, cos(x)) MH(exp, exp(x)) MH(floor, floor(x))
MH(log, log(x)) MH(sin, sin(x)) MH(sqrt, sqrt(x)) MH(tan, tan(x)) MH(round, round_half_up(x))
static double mh_atan2(double y, double x) { return atan2(y, x); }
static double mh_pow(double x, double y) { return (y != y || (isinf(y) && fabs(x) == 1)) ? NAN : y == 0 ? 1 : pow(x, y); }
static double mh_max(double r, double x) { if (x != x) return NAN; return r == r && (x > r || (x == 0 && r == 0 && !signbit(x))) ? x : r; }
static double mh_min(double r, double x) { if (x != x) return NAN; return r == r && (x < r || (x == 0 && r == 0 && signbit(x))) ? x : r; }
js_math_fn js_math_direct(const jobj *f, int *nargs) {
    #define M1(n) if (f->native == math_##n) { *nargs = 1; return mh_##n; }
    M1(abs) M1(acos) M1(asin) M1(atan) M1(ceil) M1(cos) M1(exp) M1(floor) M1(log) M1(sin) M1(sqrt) M1(tan) M1(round)
    if (f->native == math_atan2) { *nargs = 2; return mh_atan2; }
    if (f->native == math_pow) { *nargs = 2; return mh_pow; }
    if (f->native == math_max) { *nargs = -1; return mh_max; }
    if (f->native == math_min) { *nargs = -1; return mh_min; }
    return 0;
}
static uint64_t rng_state;
NATIVE(math_random) {
    (void)self; (void)argc; (void)argv; (void)J;
    if (!rng_state) rng_state = (uint64_t)plat_wall_ms() * 6364136223846793005ull + 1442695040888963407ull;
    rng_state ^= rng_state << 13; rng_state ^= rng_state >> 7; rng_state ^= rng_state << 17;
    *ret = jv_num((double)(rng_state >> 11) / 9007199254740992.0); return 0;
}

static int error_make(JS *J, jv self, int argc, jv *argv, jv *ret, jobj *proto) {
    jobj *e;
    if (J->constructing && jv_isobj(self)) { e = jv_obj(self); e->cls = C_ERROR; }
    else { e = js_obj_new(J, proto, C_ERROR); if (!e) return js_throw(J, -1, "out of memory"); }
    if (argc && JV_TAGOF(argv[0]) != JT_UNDEF) {
        jstr *m; js_push(J, jv_fromobj(e)); if (js_to_string(J, argv[0], &m)) return 1; js_pop(J, 1);
        js_define(J, e, J->a_message, jv_fromstr(m), PF_DONTENUM);
    }
    if (argc > 1 && jv_isobj(argv[1])) {
        jstr *ck = js_intern_cstr(J, "cause"); jv c;
        if (js_find_own(jv_obj(argv[1]), ck) || jv_isobj(argv[1])) {
            js_push(J, jv_fromobj(e));
            if (js_get(J, jv_obj(argv[1]), ck, &c)) return 1;
            if (js_find_own(jv_obj(argv[1]), ck)) js_define(J, e, ck, c, PF_DONTENUM);
            js_pop(J, 1);
        }
    }
    *ret = jv_fromobj(e); return 0;
}
#define ERRCTOR(idx, nm) NATIVE(errctor_##idx) { (void)nm; return error_make(J, self, argc, argv, ret, J->errproto_t[idx]); }
ERRCTOR(0, 0) ERRCTOR(1, 0) ERRCTOR(2, 0) ERRCTOR(3, 0) ERRCTOR(4, 0) ERRCTOR(5, 0)
NATIVE(error_ctor) { return error_make(J, self, argc, argv, ret, J->errproto); }
NATIVE(error_toString) {
    (void)argc; (void)argv; jobj *o; if (this_obj(J, self, &o)) return 1;
    jv n, m; jstr *ns, *ms;
    if (js_get(J, o, J->a_name, &n) || js_get(J, o, J->a_message, &m)) return 1;
    js_push(J, n); js_push(J, m);
    ns = JV_TAGOF(n) == JT_UNDEF ? js_str_ascii(J, "Error") : NULL; if (!ns && js_to_string(J, n, &ns)) return 1;
    js_push(J, jv_fromstr(ns));
    ms = JV_TAGOF(m) == JT_UNDEF ? J->a_empty : NULL; if (!ms && js_to_string(J, m, &ms)) return 1;
    js_pop(J, 3);
    if (!ms->len) { *ret = jv_fromstr(ns); return 0; }
    sbuf b = {0}; js_sb_add(&b, ns->s, ns->len); js_sb_adda(&b, ": "); js_sb_add(&b, ms->s, ms->len);
    return result_str(J, &b, ret);
}

NATIVE(g_eval) {
    (void)self; if (!argc || !jv_isstr(argv[0])) { *ret = ARG(0); return 0; }
    return js_eval_string(J, jv_str(argv[0]), ret, 0);
}
jnative js_eval_native = g_eval;
static int is_ws16(uint16_t c) { return c == 9 || c == 10 || c == 11 || c == 12 || c == 13 || c == 32 || c == 0xA0 || c == 0x2028 || c == 0x2029 || c == 0xFEFF || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x202F || c == 0x205F || c == 0x3000; }
NATIVE(g_parseInt) {
    (void)self; jstr *s; double rd; if (js_to_string(J, ARG(0), &s) || arg_int(J, ARG(1), &rd)) return 1;
    uint32_t i = 0; int neg = 0; int32_t radix = (int32_t)(rd != rd ? 0 : rd);
    while (i < s->len && is_ws16(s->s[i])) i++;
    if (i < s->len && (s->s[i] == '+' || s->s[i] == '-')) { neg = s->s[i] == '-'; i++; }
    int strip = 1;
    if (radix) { if (radix < 2 || radix > 36) { *ret = jv_num(NAN); return 0; } if (radix != 16) strip = 0; } else radix = 10;
    if (strip && i + 1 < s->len && s->s[i] == '0' && (s->s[i + 1] == 'x' || s->s[i + 1] == 'X')) { i += 2; radix = 16; }
    double v = 0; int any = 0;
    for (; i < s->len; i++) {
        int c = s->s[i], d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'z' ? c - 'a' + 10 : c >= 'A' && c <= 'Z' ? c - 'A' + 10 : 99;
        if (d >= radix) break;
        v = v * radix + d; any = 1;
    }
    *ret = jv_num(any ? (neg ? -v : v) : NAN); return 0;
}
NATIVE(g_parseFloat) {
    (void)self; jstr *s; if (js_to_string(J, ARG(0), &s)) return 1;
    uint32_t i = 0; while (i < s->len && is_ws16(s->s[i])) i++;
    char buf[400]; uint32_t o = 0, st = i;
    if (i < s->len && (s->s[i] == '+' || s->s[i] == '-')) { buf[o++] = (char)s->s[i++]; }
    static const char inf[] = "Infinity"; int m = 1;
    for (int k = 0; k < 8; k++) if (i + k >= s->len || s->s[i + k] != (uint16_t)inf[k]) m = 0;
    if (m) { *ret = jv_num(o && buf[0] == '-' ? -INFINITY : INFINITY); return 0; }
    int digs = 0;
    while (i < s->len && s->s[i] >= '0' && s->s[i] <= '9' && o < 380) { buf[o++] = (char)s->s[i++]; digs++; }
    if (i < s->len && s->s[i] == '.') { buf[o++] = '.'; i++; while (i < s->len && s->s[i] >= '0' && s->s[i] <= '9' && o < 380) { buf[o++] = (char)s->s[i++]; digs++; } }
    if (!digs) { *ret = jv_num(NAN); return 0; }
    if (i < s->len && (s->s[i] == 'e' || s->s[i] == 'E')) {
        uint32_t sv = i, so = o; buf[o++] = 'e'; i++;
        if (i < s->len && (s->s[i] == '+' || s->s[i] == '-')) buf[o++] = (char)s->s[i++];
        int ed = 0; while (i < s->len && s->s[i] >= '0' && s->s[i] <= '9' && o < 390) { buf[o++] = (char)s->s[i++]; ed++; }
        if (!ed) { i = sv; o = so; }
    }
    (void)st; buf[o] = 0; *ret = jv_num(strtod(buf, 0)); return 0;
}
NATIVE(g_isNaN) { (void)self; double d; if (js_to_number(J, ARG(0), &d)) return 1; *ret = jv_bool(d != d); return 0; }
NATIVE(g_isFinite) { (void)self; double d; if (js_to_number(J, ARG(0), &d)) return 1; *ret = jv_bool(d == d && !isinf(d)); return 0; }

static const char *URI_RESERVED = ";/?:@&=+$,", *URI_MARK = "-_.!~*'()";
static int uri_encode(JS *J, jv arg, const char *unescaped_extra, jv *ret) {
    jstr *s; if (js_to_string(J, arg, &s)) return 1;
    sbuf b = {0}; static const char hex[] = "0123456789ABCDEF";
    for (uint32_t i = 0; i < s->len; i++) {
        uint32_t c = s->s[i];
        if ((c && c < 128 && (isalnum((int)c) || strchr(URI_MARK, (int)c))) || (c < 128 && c && strchr(unescaped_extra, (int)c))) { js_sb_add(&b, s->s + i, 1); continue; }
        if (c >= 0xDC00 && c <= 0xDFFF) { free(b.p); return js_throw(J, 5, "URI malformed"); }
        if (c >= 0xD800 && c <= 0xDBFF) {
            if (i + 1 >= s->len || s->s[i + 1] < 0xDC00 || s->s[i + 1] > 0xDFFF) { free(b.p); return js_throw(J, 5, "URI malformed"); }
            c = 0x10000 + ((c - 0xD800) << 10) + (s->s[++i] - 0xDC00);
        }
        uint8_t o[4]; int n;
        if (c < 0x80) { o[0] = (uint8_t)c; n = 1; } else if (c < 0x800) { o[0] = 0xC0 | (uint8_t)(c >> 6); o[1] = 0x80 | (uint8_t)(c & 63); n = 2; }
        else if (c < 0x10000) { o[0] = 0xE0 | (uint8_t)(c >> 12); o[1] = 0x80 | (uint8_t)((c >> 6) & 63); o[2] = 0x80 | (uint8_t)(c & 63); n = 3; }
        else { o[0] = 0xF0 | (uint8_t)(c >> 18); o[1] = 0x80 | (uint8_t)((c >> 12) & 63); o[2] = 0x80 | (uint8_t)((c >> 6) & 63); o[3] = 0x80 | (uint8_t)(c & 63); n = 4; }
        for (int k = 0; k < n; k++) { uint16_t t[3] = { '%', (uint16_t)hex[o[k] >> 4], (uint16_t)hex[o[k] & 15] }; js_sb_add(&b, t, 3); }
    }
    return result_str(J, &b, ret);
}
static int uri_decode(JS *J, jv arg, const char *reserved, jv *ret) {
    jstr *s; if (js_to_string(J, arg, &s)) return 1;
    sbuf b = {0};
    #define BAD do { free(b.p); return js_throw(J, 5, "URI malformed"); } while (0)
    for (uint32_t i = 0; i < s->len; i++) {
        if (s->s[i] != '%') { js_sb_add(&b, s->s + i, 1); continue; }
        uint32_t st = i; int h1, h2;
        #define HX(c) ((c) >= '0' && (c) <= '9' ? (c) - '0' : (c) >= 'a' && (c) <= 'f' ? (c) - 'a' + 10 : (c) >= 'A' && (c) <= 'F' ? (c) - 'A' + 10 : -1)
        if (i + 2 >= s->len || (h1 = HX(s->s[i + 1])) < 0 || (h2 = HX(s->s[i + 2])) < 0) BAD;
        uint32_t B = (uint32_t)(h1 * 16 + h2); i += 2;
        if (B < 0x80) { if (strchr(reserved, (int)B) && B) js_sb_add(&b, s->s + st, 3); else { uint16_t c = (uint16_t)B; js_sb_add(&b, &c, 1); } continue; }
        int n = (B & 0xE0) == 0xC0 ? 2 : (B & 0xF0) == 0xE0 ? 3 : (B & 0xF8) == 0xF0 ? 4 : 0;
        if (!n) BAD;
        uint32_t cp = B & (0xFF >> (n + 1));
        if (i + 3 * (uint32_t)(n - 1) >= s->len) BAD;
        for (int k = 1; k < n; k++) {
            if (s->s[i + 1] != '%' || (h1 = HX(s->s[i + 2])) < 0 || (h2 = HX(s->s[i + 3])) < 0) BAD;
            uint32_t bb = (uint32_t)(h1 * 16 + h2); if ((bb & 0xC0) != 0x80) BAD;
            cp = (cp << 6) | (bb & 63); i += 3;
        }
        if ((n == 2 && cp < 0x80) || (n == 3 && cp < 0x800) || (n == 4 && cp < 0x10000) || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) BAD;
        if (cp >= 0x10000) { cp -= 0x10000; uint16_t t[2] = { (uint16_t)(0xD800 + (cp >> 10)), (uint16_t)(0xDC00 + (cp & 1023)) }; js_sb_add(&b, t, 2); }
        else { uint16_t c = (uint16_t)cp; js_sb_add(&b, &c, 1); }
    }
    return result_str(J, &b, ret);
}
NATIVE(g_encodeURI) { (void)self; (void)argc; static char ex[32]; if (!ex[0]) { snprintf(ex, sizeof ex, "%s#", URI_RESERVED); } return uri_encode(J, ARG(0), ex, ret); }
NATIVE(g_encodeURIComponent) { (void)self; return uri_encode(J, ARG(0), "", ret); }
NATIVE(g_decodeURI) { (void)self; static char ex[32]; if (!ex[0]) snprintf(ex, sizeof ex, "%s#", URI_RESERVED); return uri_decode(J, ARG(0), ex, ret); }
NATIVE(g_decodeURIComponent) { (void)self; return uri_decode(J, ARG(0), "", ret); }
NATIVE(g_escape) {
    (void)self; jstr *s; if (js_to_string(J, ARG(0), &s)) return 1; sbuf b = {0}; static const char hex[] = "0123456789ABCDEF";
    for (uint32_t i = 0; i < s->len; i++) {
        uint16_t c = s->s[i];
        if (c < 128 && (isalnum(c) || strchr("@*_+-./", c))) js_sb_add(&b, &c, 1);
        else if (c < 256) { uint16_t t[3] = { '%', (uint16_t)hex[c >> 4], (uint16_t)hex[c & 15] }; js_sb_add(&b, t, 3); }
        else { uint16_t t[6] = { '%', 'u', (uint16_t)hex[c >> 12], (uint16_t)hex[(c >> 8) & 15], (uint16_t)hex[(c >> 4) & 15], (uint16_t)hex[c & 15] }; js_sb_add(&b, t, 6); }
    }
    return result_str(J, &b, ret);
}
NATIVE(g_unescape) {
    (void)self; jstr *s; if (js_to_string(J, ARG(0), &s)) return 1; sbuf b = {0};
    for (uint32_t i = 0; i < s->len; i++) {
        uint16_t c = s->s[i];
        if (c == '%') {
            int v = 0, ok = 0;
            if (i + 5 < s->len + 0 && s->s[i + 1] == 'u') { ok = 1; for (int k = 2; k < 6; k++) { int h = HX(s->s[i + k]); if (h < 0) { ok = 0; break; } v = v * 16 + h; } if (ok) i += 5; }
            if (!ok && i + 2 < s->len + 0) { int h1 = HX(s->s[i + 1]), h2 = HX(s->s[i + 2]); if (h1 >= 0 && h2 >= 0) { v = h1 * 16 + h2; i += 2; ok = 1; } }
            if (ok) c = (uint16_t)v;
        }
        js_sb_add(&b, &c, 1);
    }
    return result_str(J, &b, ret);
}

void js_init_builtins(JS *J) {
    jobj *G = J->global;
    J->funcproto->native = function_proto_call;
    js_define(J, J->funcproto, J->a_length, jv_num(0), PF_RO | PF_DONTENUM | PF_DONTDEL);
    jobj *oc = make_ctor(J, "Object", object_ctor, 1, J->objproto);
    (void)oc;
    js_define_native(J, J->objproto, "toString", object_toString, 0);
    js_define_native(J, J->objproto, "toLocaleString", object_toLocaleString, 0);
    js_define_native(J, J->objproto, "valueOf", object_valueOf, 0);
    js_define_native(J, J->objproto, "hasOwnProperty", object_hasOwn, 1);
    js_define_native(J, J->objproto, "isPrototypeOf", object_isProto, 1);
    js_define_native(J, J->objproto, "propertyIsEnumerable", object_propEnum, 1);
    make_ctor(J, "Function", function_ctor, 1, J->funcproto);
    js_define_native(J, J->funcproto, "toString", function_toString, 0);
    js_define_native(J, J->funcproto, "call", function_call, 1);
    js_define_native(J, J->funcproto, "apply", function_apply, 2);
    J->arrproto = js_obj_new(J, J->objproto, C_ARRAY);
    J->ctor_array = make_ctor(J, "Array", array_ctor, 1, J->arrproto);
    js_define_native(J, J->arrproto, "toString", array_toString, 0);
    js_define_native(J, J->arrproto, "toLocaleString", array_toString, 0);
    js_define_native(J, J->arrproto, "join", array_join, 1);
    js_define_native(J, J->arrproto, "push", array_push, 1);
    js_define_native(J, J->arrproto, "pop", array_pop, 0);
    js_define_native(J, J->arrproto, "shift", array_shift, 0);
    js_define_native(J, J->arrproto, "unshift", array_unshift, 1);
    js_define_native(J, J->arrproto, "reverse", array_reverse, 0);
    js_define_native(J, J->arrproto, "slice", array_slice, 2);
    js_define_native(J, J->arrproto, "splice", array_splice, 2);
    js_define_native(J, J->arrproto, "concat", array_concat, 1);
    js_define_native(J, J->arrproto, "sort", array_sort, 1);
    js_define_native(J, J->arrproto, "forEach", array_forEach, 1); js_define_native(J, J->arrproto, "map", array_map, 1); js_define_native(J, J->arrproto, "filter", array_filter, 1);
    js_define_native(J, J->arrproto, "some", array_some, 1); js_define_native(J, J->arrproto, "every", array_every, 1); js_define_native(J, J->arrproto, "indexOf", array_indexOf, 1);
    J->boolproto = js_obj_new(J, J->objproto, C_BOOLEAN); J->boolproto->prim = JV_FALSE;
    make_ctor(J, "Boolean", boolean_ctor, 1, J->boolproto);
    js_define_native(J, J->boolproto, "toString", boolean_toString, 0);
    js_define_native(J, J->boolproto, "valueOf", boolean_valueOf, 0);
    J->numproto = js_obj_new(J, J->objproto, C_NUMBER); J->numproto->prim = jv_num(0);
    jobj *nc = make_ctor(J, "Number", number_ctor, 1, J->numproto);
    js_define_native(J, J->numproto, "toString", number_toString, 1);
    js_define_native(J, J->numproto, "toLocaleString", number_toString, 0);
    js_define_native(J, J->numproto, "valueOf", number_valueOf, 0);
    js_define_native(J, J->numproto, "toFixed", number_toFixed, 1);
    js_define_native(J, J->numproto, "toExponential", number_toExponential, 1);
    js_define_native(J, J->numproto, "toPrecision", number_toPrecision, 1);
    uint8_t cf = PF_RO | PF_DONTENUM | PF_DONTDEL;
    js_define_cstr(J, nc, "MAX_VALUE", jv_num(1.7976931348623157e308), cf);
    js_define_cstr(J, nc, "MIN_VALUE", jv_num(5e-324), cf);
    js_define_cstr(J, nc, "NaN", jv_num(NAN), cf);
    js_define_cstr(J, nc, "NEGATIVE_INFINITY", jv_num(-INFINITY), cf);
    js_define_cstr(J, nc, "POSITIVE_INFINITY", jv_num(INFINITY), cf);
    jobj *M = js_obj_new(J, J->objproto, C_MATH);
    js_define_cstr(J, G, "Math", jv_fromobj(M), PF_DONTENUM);
    static const struct { const char *n; double v; } mc[] = { {"E", 2.718281828459045}, {"LN10", 2.302585092994046}, {"LN2", 0.6931471805599453},
        {"LOG2E", 1.4426950408889634}, {"LOG10E", 0.4342944819032518}, {"PI", 3.141592653589793}, {"SQRT1_2", 0.7071067811865476}, {"SQRT2", 1.4142135623730951} };
    for (size_t i = 0; i < sizeof mc / sizeof mc[0]; i++) js_define_cstr(J, M, mc[i].n, jv_num(mc[i].v), cf);
    #define MF(n, a) js_define_native(J, M, #n, math_##n, a)
    MF(abs, 1); MF(acos, 1); MF(asin, 1); MF(atan, 1); MF(atan2, 2); MF(ceil, 1); MF(cos, 1); MF(exp, 1); MF(floor, 1); MF(log, 1);
    MF(max, 2); MF(min, 2); MF(pow, 2); MF(random, 0); MF(round, 1); MF(sin, 1); MF(sqrt, 1); MF(tan, 1);
    J->errproto = js_obj_new(J, J->objproto, C_OBJECT);
    jobj *errc = make_ctor(J, "Error", error_ctor, 1, J->errproto);
    js_define_cstr(J, J->errproto, "name", jv_fromstr(js_str_ascii(J, "Error")), PF_DONTENUM);
    js_define_cstr(J, J->errproto, "message", jv_fromstr(J->a_empty), PF_DONTENUM);
    js_define_native(J, J->errproto, "toString", error_toString, 0);
    static const char *en[6] = { "EvalError", "RangeError", "ReferenceError", "SyntaxError", "TypeError", "URIError" };
    jnative ec[6] = { errctor_0, errctor_1, errctor_2, errctor_3, errctor_4, errctor_5 };
    for (int i = 0; i < 6; i++) {
        J->errproto_t[i] = js_obj_new(J, J->errproto, C_OBJECT);
        make_ctor(J, en[i], ec[i], 1, J->errproto_t[i])->proto = errc;
        js_define_cstr(J, J->errproto_t[i], "name", jv_fromstr(js_str_ascii(J, en[i])), PF_DONTENUM);
        js_define_cstr(J, J->errproto_t[i], "message", jv_fromstr(J->a_empty), PF_DONTENUM);
    }
    js_define_cstr(J, G, "NaN", jv_num(NAN), cf); js_define_cstr(J, G, "Infinity", jv_num(INFINITY), cf);
    js_define_cstr(J, G, "undefined", JV_UNDEF, cf);
    js_define_native(J, G, "eval", g_eval, 1); js_define_native(J, G, "parseInt", g_parseInt, 2);
    js_define_native(J, G, "parseFloat", g_parseFloat, 1); js_define_native(J, G, "isNaN", g_isNaN, 1);
    js_define_native(J, G, "isFinite", g_isFinite, 1); js_define_native(J, G, "encodeURI", g_encodeURI, 1);
    js_define_native(J, G, "encodeURIComponent", g_encodeURIComponent, 1); js_define_native(J, G, "decodeURI", g_decodeURI, 1);
    js_define_native(J, G, "decodeURIComponent", g_decodeURIComponent, 1); js_define_native(J, G, "escape", g_escape, 1);
    js_define_native(J, G, "unescape", g_unescape, 1);
    js_init_string(J);
}

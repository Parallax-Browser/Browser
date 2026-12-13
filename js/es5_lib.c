#include "es3_int.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARG(i) ((i) < argc ? argv[i] : JV_UNDEF)
#define NATIVE(name) static int name(JS *J, jv self, int argc, jv *argv, jv *ret)
#define OOM(x) do { if (!(x)) return js_throw(J, -1, "out of memory"); } while (0)

static int is_index(const jstr *k, uint32_t *ix) { return js_str_index(k, ix); }
static int same_value(jv a, jv b) {
    if (jv_isnum(a) && jv_isnum(b)) {
        double x = jv_dbl(a), y = jv_dbl(b);
        if (x != x) return y != y;
        return x == y && !signbit(x) == !signbit(y);
    }
    return js_strict_equals(a, b);
}
static jstr *intern(JS *J, const char *s) { return js_intern_cstr(J, s); }
static int need_obj(JS *J, jv v, jobj **o) {
    if (!jv_isobj(v)) return js_throw(J, 4, "Argument is not an object");
    *o = jv_obj(v); return 0;
}
static int to_name(JS *J, jv v, jstr **k) { return js_to_key(J, v, k); }

enum { D_VALUE = 1, D_WRITABLE = 2, D_GET = 4, D_SET = 8, D_ENUM = 16, D_CONF = 32 };
typedef struct { int has, w, e, c; jv value, get, set; } pdesc;

static int to_desc(JS *J, jv v, pdesc *d) {
    jobj *o; if (need_obj(J, v, &o)) return 1;
    memset(d, 0, sizeof *d); d->value = d->get = d->set = JV_UNDEF;
    static const struct { const char *n; int bit; } f[] = { {"enumerable", D_ENUM}, {"configurable", D_CONF}, {"value", D_VALUE}, {"writable", D_WRITABLE}, {"get", D_GET}, {"set", D_SET} };
    for (int i = 0; i < 6; i++) {
        jstr *k = intern(J, f[i].n);
        if (!js_has(J, o, k)) continue;
        jv x; if (js_get(J, o, k, &x)) return 1;
        js_push(J, x); d->has |= f[i].bit;
        switch (f[i].bit) {
        case D_ENUM: d->e = js_to_boolean(x); break;
        case D_CONF: d->c = js_to_boolean(x); break;
        case D_WRITABLE: d->w = js_to_boolean(x); break;
        case D_VALUE: d->value = x; break;
        case D_GET: case D_SET:
            if (JV_TAGOF(x) != JT_UNDEF && !js_typeof_is_callable(x)) return js_throw(J, 4, "Getter and setter must be functions");
            if (f[i].bit == D_GET) d->get = x; else d->set = x;
            break;
        }
    }
    if ((d->has & (D_GET | D_SET)) && (d->has & (D_VALUE | D_WRITABLE))) return js_throw(J, 4, "Property descriptor mixes accessor and data");
    return 0;
}
static int reject(JS *J, jstr *k) {
    char b[96]; uint32_t n = js_str_to_utf8(k, b, sizeof b - 1); b[n < sizeof b - 1 ? n : sizeof b - 1] = 0;
    return js_throw(J, 4, "Cannot redefine property: %s", b);
}
static int define_own(JS *J, jobj *o, jstr *key, const pdesc *d) {
    uint32_t ix = 0; int isidx = o->cls == C_ARRAY && is_index(key, &ix);
    if (o->cls == C_ARRAY && key == J->a_length) {
        if ((d->has & (D_GET | D_SET)) || ((d->has & D_CONF) && d->c) || ((d->has & D_ENUM) && d->e)) return reject(J, key);
        uint32_t n = o->alen;
        if (d->has & D_VALUE) {
            double a, b; if (js_to_number(J, d->value, &a) || js_to_number(J, d->value, &b)) return 1;
            n = b >= 0 && b <= 4294967295.0 ? (uint32_t)b : 0;
            if (a != (double)n) return js_throw(J, 1, "Invalid array length");
        }
        if ((o->oflags & OF_LENRO) && (((d->has & D_WRITABLE) && d->w) || n != o->alen)) return reject(J, key);
        int full = n == o->alen ? 1 : js_array_set_length(J, o, n);
        if ((d->has & D_WRITABLE) && !d->w) o->oflags |= OF_LENRO;
        return full ? 0 : reject(J, key);
    }
    if (isidx && ix >= o->alen && (o->oflags & OF_LENRO)) return reject(J, key);
    jv cur = JV_UNDEF; uint8_t fl = 0;
    int exists = js_get_own(J, o, key, &cur, &fl);
    int acc = (d->has & (D_GET | D_SET)) != 0, data = (d->has & (D_VALUE | D_WRITABLE)) != 0;
    uint8_t nf; jv nv, ng = JV_UNDEF, ns = JV_UNDEF;
    if (!exists) {
        if (o->oflags & OF_NOEXT) return reject(J, key);
        nf = (uint8_t)(((d->has & D_ENUM) && d->e ? 0 : PF_DONTENUM) | ((d->has & D_CONF) && d->c ? 0 : PF_DONTDEL));
        if (acc) { nf |= PF_ACCESSOR; ng = d->get; ns = d->set; nv = JV_UNDEF; }
        else { if (!((d->has & D_WRITABLE) && d->w)) nf |= PF_RO; nv = d->value; }
    } else {
        int cacc = (fl & PF_ACCESSOR) != 0;
        if (cacc) { ng = jv_obj(cur)->el[0]; ns = jv_obj(cur)->el[1]; }
        if (fl & PF_DONTDEL) {
            if ((d->has & D_CONF) && d->c) return reject(J, key);
            if ((d->has & D_ENUM) && !d->e != !!(fl & PF_DONTENUM)) return reject(J, key);
            if ((acc && !cacc) || (data && cacc)) return reject(J, key);
            if (!cacc && (fl & PF_RO)) {
                if ((d->has & D_WRITABLE) && d->w) return reject(J, key);
                if ((d->has & D_VALUE) && !same_value(cur, d->value)) return reject(J, key);
            }
            if (cacc && (((d->has & D_GET) && !same_value(ng, d->get)) || ((d->has & D_SET) && !same_value(ns, d->set)))) return reject(J, key);
        }
        nf = (uint8_t)(fl & (PF_RO | PF_DONTENUM | PF_DONTDEL | PF_ACCESSOR));
        if (acc && !cacc) { nf = (uint8_t)((nf & ~PF_RO) | PF_ACCESSOR); ng = ns = JV_UNDEF; }
        if (data && cacc) { nf = (uint8_t)((nf & ~PF_ACCESSOR) | PF_RO); cur = JV_UNDEF; }
        if (d->has & D_ENUM) nf = (uint8_t)(d->e ? nf & ~PF_DONTENUM : nf | PF_DONTENUM);
        if (d->has & D_CONF) nf = (uint8_t)(d->c ? nf & ~PF_DONTDEL : nf | PF_DONTDEL);
        if (d->has & D_WRITABLE) nf = (uint8_t)(d->w ? nf & ~PF_RO : nf | PF_RO);
        if (d->has & D_GET) ng = d->get;
        if (d->has & D_SET) ns = d->set;
        nv = (d->has & D_VALUE) ? d->value : cur;
        if (nf == fl && ((nf & PF_ACCESSOR) ? same_value(ng, jv_obj(cur)->el[0]) && same_value(ns, jv_obj(cur)->el[1]) : same_value(nv, cur))) return 0;
    }
    if (nf & PF_ACCESSOR) { jobj *pair = js_accessor_pair(J, ng, ns); OOM(pair); nv = jv_fromobj(pair); }
    if (o->cls == C_ARRAY && isidx) {
        if (!nf && !(o->oflags & OF_SLOW)) return js_put_index(J, o, ix, nv);
        js_make_slow(J, o);
    }
    if (js_define(J, o, key, nv, nf)) return 1;
    if (isidx && ix >= o->alen) o->alen = ix + 1;
    return 0;
}

static int cmp_ix(const void *a, const void *b) { uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b; return x < y ? -1 : x > y; }
static jobj *own_keys(JS *J, jobj *o, int all);
jobj *js_string_keys(JS *J, jobj *o, int all) { return own_keys(J, o, all); }
static jobj *own_keys(JS *J, jobj *o, int all) {
    jobj *r = js_array_new(J, 0); if (!r) return 0;
    uint32_t n = 0, ix, ni = 0, cap = o->ecount + o->np + (o->cls == C_STRING && jv_isstr(o->prim) ? jv_str(o->prim)->len : 0);
    uint32_t *idx = malloc((size_t)(cap ? cap : 1) * sizeof *idx); if (!idx) return 0;
    jv t; uint8_t fl;
    js_get_own(J, o, J->a_prototype, &t, &fl);
    for (uint32_t i = 0; i < o->ecount; i++) if (o->el[i] != JV_HOLE && o->cls == C_ARRAY) idx[ni++] = i;
    if (o->cls == C_STRING && jv_isstr(o->prim)) for (uint32_t i = 0; i < jv_str(o->prim)->len; i++) idx[ni++] = i;
    for (uint32_t i = 0; i < o->np; i++) if (is_index(o->props[i].key, &ix) && (all || !(o->props[i].flags & PF_DONTENUM))) idx[ni++] = ix;
    qsort(idx, ni, sizeof *idx, cmp_ix);
    for (uint32_t i = 0; i < ni; i++) if (!i || idx[i] != idx[i - 1]) js_put_index(J, r, n++, jv_fromstr(js_str_from_index(J, idx[i])));
    free(idx);
    if (all && (o->cls == C_ARRAY || (o->cls == C_STRING && jv_isstr(o->prim)))) js_put_index(J, r, n++, jv_fromstr(J->a_length));
    for (uint32_t i = 0; i < o->np; i++) if (!(o->props[i].key->h.flags & SF_SYMBOL) && !is_index(o->props[i].key, &ix) && (all || !(o->props[i].flags & PF_DONTENUM))) js_put_index(J, r, n++, jv_fromstr(o->props[i].key));
    r->alen = n;
    return r;
}

NATIVE(o_getPrototypeOf) {
    (void)self; jobj *o; if (js_to_object(J, ARG(0), &o)) return 1;
    *ret = o->proto ? jv_fromobj(o->proto) : JV_NULL; return 0;
}
static int set_field(JS *J, jobj *r, const char *n, jv v) { return js_define(J, r, intern(J, n), v, 0); }
NATIVE(o_getOwnPropertyDescriptor) {
    (void)self; jobj *o; if (js_to_object(J, ARG(0), &o)) return 1;
    js_push(J, jv_fromobj(o));
    jstr *k; if (to_name(J, ARG(1), &k)) return 1;
    jv v; uint8_t fl = 0; *ret = JV_UNDEF;
    if (!js_get_own(J, o, k, &v, &fl)) {
        if (!o->host || !o->host->has || o->host->has(J, o, k) <= 0) { js_pop(J, 1); return 0; }
        if (js_get(J, o, k, &v)) return 1;
        fl = 0;
    }
    js_push(J, v);
    jobj *r = js_obj_new(J, J->objproto, C_OBJECT); OOM(r);
    *ret = jv_fromobj(r);
    if (fl & PF_ACCESSOR) { if (set_field(J, r, "get", jv_obj(v)->el[0]) || set_field(J, r, "set", jv_obj(v)->el[1])) return 1; }
    else if (set_field(J, r, "value", v) || set_field(J, r, "writable", jv_bool(!(fl & PF_RO)))) return 1;
    if (set_field(J, r, "enumerable", jv_bool(!(fl & PF_DONTENUM))) || set_field(J, r, "configurable", jv_bool(!(fl & PF_DONTDEL)))) return 1;
    js_pop(J, 2); return 0;
}
static int define_one(JS *J, jobj *o, jstr *k, jv desc) {
    jv *b = J->sp; pdesc d;
    if (to_desc(J, desc, &d)) return 1;
    int e = define_own(J, o, k, &d);
    J->sp = b; return e;
}
NATIVE(o_defineProperty) {
    (void)self; jobj *o; if (need_obj(J, ARG(0), &o)) return 1;
    jstr *k; if (to_name(J, ARG(1), &k)) return 1;
    js_push(J, jv_fromstr(k));
    if (define_one(J, o, k, ARG(2))) return 1;
    js_pop(J, 1); *ret = ARG(0); return 0;
}
static int define_all(JS *J, jobj *o, jv props) {
    jobj *p; if (js_to_object(J, props, &p)) return 1;
    jv *base = J->sp; js_push(J, jv_fromobj(p));
    jobj *keys = own_keys(J, p, 0); OOM(keys);
    js_push(J, jv_fromobj(keys));
    uint32_t n = keys->alen;
    pdesc *ds = calloc(n ? n : 1, sizeof *ds); OOM(ds);
    for (uint32_t i = 0; i < n; i++) {
        jv k, v; js_get_index(J, keys, i, &k);
        if (js_get(J, p, jv_str(k), &v)) { free(ds); return 1; }
        js_push(J, v);
        if (to_desc(J, v, &ds[i])) { free(ds); return 1; }
    }
    for (uint32_t i = 0; i < n; i++) {
        jv k; js_get_index(J, keys, i, &k);
        if (define_own(J, o, jv_str(k), &ds[i])) { free(ds); return 1; }
    }
    free(ds); J->sp = base; return 0;
}
NATIVE(o_defineProperties) {
    (void)self; jobj *o; if (need_obj(J, ARG(0), &o)) return 1;
    if (define_all(J, o, ARG(1))) return 1;
    *ret = ARG(0); return 0;
}
NATIVE(o_create) {
    (void)self; jv p = ARG(0);
    if (!jv_isobj(p) && JV_TAGOF(p) != JT_NULL) return js_throw(J, 4, "Object prototype may only be an object or null");
    jobj *o = js_obj_new(J, jv_isobj(p) ? jv_obj(p) : 0, C_OBJECT); OOM(o);
    *ret = jv_fromobj(o); js_push(J, *ret);
    if (JV_TAGOF(ARG(1)) != JT_UNDEF && define_all(J, o, ARG(1))) return 1;
    js_pop(J, 1); return 0;
}
static int keys_common(JS *J, jv v, int all, jv *ret) {
    jobj *o; if (js_to_object(J, v, &o)) return 1;
    js_push(J, jv_fromobj(o));
    jobj *r = own_keys(J, o, all); OOM(r);
    *ret = jv_fromobj(r); js_pop(J, 1); return 0;
}
NATIVE(o_keys) { (void)self; return keys_common(J, ARG(0), 0, ret); }
NATIVE(o_getOwnPropertyNames) { (void)self; return keys_common(J, ARG(0), 1, ret); }

static int integrity(JS *J, jv v, int level, jv *ret) {
    if (!jv_isobj(v)) { *ret = v; return 0; }
    jobj *o = jv_obj(v);
    jv t; uint8_t fl; js_get_own(J, o, J->a_prototype, &t, &fl);
    if (o->cls == C_ARRAY) js_make_slow(J, o);
    o->oflags |= OF_NOEXT;
    if (level >= 2) for (uint32_t i = 0; i < o->np; i++) {
        o->props[i].flags |= PF_DONTDEL;
        if (level == 3 && !(o->props[i].flags & PF_ACCESSOR)) o->props[i].flags |= PF_RO;
    }
    if (level == 3 && o->cls == C_ARRAY) o->oflags |= OF_LENRO;
    *ret = v; return 0;
}
NATIVE(o_preventExtensions) { (void)self; return integrity(J, ARG(0), 1, ret); }
NATIVE(o_seal) { (void)self; return integrity(J, ARG(0), 2, ret); }
NATIVE(o_freeze) { (void)self; return integrity(J, ARG(0), 3, ret); }
static int test_level(JS *J, jv v, int level, jv *ret) {
    if (!jv_isobj(v)) { *ret = JV_TRUE; return 0; }
    jobj *o = jv_obj(v);
    jv t; uint8_t fl; js_get_own(J, o, J->a_prototype, &t, &fl);
    int ok = (o->oflags & OF_NOEXT) != 0;
    for (uint32_t i = 0; ok && i < o->np; i++) {
        uint8_t f = o->props[i].flags;
        if (!(f & PF_DONTDEL) || (level == 3 && !(f & (PF_RO | PF_ACCESSOR)))) ok = 0;
    }
    if (ok && level == 3 && o->cls == C_ARRAY && !(o->oflags & OF_LENRO)) ok = 0;
    *ret = jv_bool(ok); return 0;
}
NATIVE(o_isExtensible) { (void)J; (void)self; *ret = jv_bool(jv_isobj(ARG(0)) && !(jv_obj(ARG(0))->oflags & OF_NOEXT)); return 0; }
NATIVE(o_isSealed) { (void)self; return test_level(J, ARG(0), 2, ret); }
NATIVE(o_isFrozen) { (void)self; return test_level(J, ARG(0), 3, ret); }

static int legacy_define(JS *J, jv self, int argc, jv *argv, int is_set) {
    jobj *o; if (js_to_object(J, self, &o)) return 1;
    if (!js_typeof_is_callable(ARG(1))) return js_throw(J, 4, "Getter and setter must be functions");
    jstr *k; if (to_name(J, ARG(0), &k)) return 1;
    pdesc d; memset(&d, 0, sizeof d); d.value = d.get = d.set = JV_UNDEF;
    d.has = (is_set ? D_SET : D_GET) | D_ENUM | D_CONF; d.e = d.c = 1;
    if (is_set) d.set = argv[1]; else d.get = argv[1];
    return define_own(J, o, k, &d);
}
NATIVE(o_defineGetter) { *ret = JV_UNDEF; return legacy_define(J, self, argc, argv, 0); }
NATIVE(o_defineSetter) { *ret = JV_UNDEF; return legacy_define(J, self, argc, argv, 1); }
static int legacy_lookup(JS *J, jv self, int argc, jv *argv, jv *ret, int is_set) {
    jobj *o; if (js_to_object(J, self, &o)) return 1;
    jstr *k; if (to_name(J, ARG(0), &k)) return 1;
    *ret = JV_UNDEF;
    for (; o; o = o->proto) {
        jv v; uint8_t fl = 0;
        if (js_get_own(J, o, k, &v, &fl)) { if (fl & PF_ACCESSOR) *ret = jv_obj(v)->el[is_set]; return 0; }
    }
    return 0;
}
NATIVE(o_lookupGetter) { return legacy_lookup(J, self, argc, argv, ret, 0); }
NATIVE(o_lookupSetter) { return legacy_lookup(J, self, argc, argv, ret, 1); }

static int bound_call(JS *J, jv self, int argc, jv *argv, jv *ret) {
    (void)self;
    jobj *st = jv_obj(argv[-2])->scope;
    int construct = J->constructing, n = (int)st->alen - 2;
    if (J->sp + n + argc + 8 >= J->stack_end) return js_throw(J, 1, "Stack overflow");
    jv *args = J->sp, target, that;
    js_get_index(J, st, 0, &target); js_get_index(J, st, 1, &that);
    for (int i = 0; i < n; i++) { jv v; js_get_index(J, st, (uint32_t)i + 2, &v); js_push(J, v); }
    for (int i = 0; i < argc; i++) js_push(J, argv[i]);
    int e = construct ? js_construct(J, target, n + argc, args, ret) : js_call(J, target, that, n + argc, args, ret);
    J->sp = args; return e;
}
jobj *js_bound_target(jobj *f) { jv t; if (f->native != bound_call) return f; t = f->scope->el[0]; return js_bound_target(jv_obj(t)); }
NATIVE(f_bind) {
    if (!js_typeof_is_callable(self)) return js_throw(J, 4, "Function.prototype.bind called on non-function");
    jv lv; double d = 0;
    if (js_get(J, jv_obj(self), J->a_length, &lv) || js_to_number(J, lv, &d)) return 1;
    int n = argc > 1 ? argc - 1 : 0;
    jobj *f = js_func_native(J, "bound", bound_call, d > n ? (uint32_t)d - (uint32_t)n : 0); OOM(f);
    *ret = jv_fromobj(f); js_push(J, *ret);
    jobj *st = js_array_new(J, 0); OOM(st);
    f->scope = st; f->ext = 1;
    js_put_index(J, st, 0, self); js_put_index(J, st, 1, ARG(0));
    for (int i = 0; i < n; i++) js_put_index(J, st, (uint32_t)i + 2, argv[i + 1]);
    js_pop(J, 1); return 0;
}

static int array_len(JS *J, jobj *o, uint32_t *len) {
    jv v; double d;
    if (js_get(J, o, J->a_length, &v) || js_to_number(J, v, &d)) return 1;
    *len = (uint32_t)(int64_t)(d != d || d < 0 ? 0 : (d > 4294967295.0 ? 4294967295.0 : d));
    if (*len > (1u << 26)) return js_throw(J, 1, "Array too large for this operation");
    return 0;
}
NATIVE(a_isArray) { (void)self; (void)J; *ret = jv_bool(jv_isobj(ARG(0)) && jv_obj(ARG(0))->cls == C_ARRAY); return 0; }
static int reduce(JS *J, jv self, int argc, jv *argv, jv *ret, int right) {
    jobj *o; uint32_t n; if (js_to_object(J, self, &o)) return 1;
    js_push(J, jv_fromobj(o));
    if (array_len(J, o, &n)) return 1;
    jv fn = ARG(0); if (!js_typeof_is_callable(fn)) return js_throw(J, 4, "reduce callback is not a function");
    uint32_t i = 0; int have = argc > 1;
    jv *acc = J->sp; js_push(J, ARG(1));
    for (; i < n; i++) {
        uint32_t k = right ? n - 1 - i : i; jstr *key = js_str_from_index(J, k);
        if (!js_has(J, o, key)) continue;
        jv v; if (js_get(J, o, key, &v)) return 1;
        if (!have) { *acc = v; have = 1; continue; }
        js_push(J, v);
        jv a[4] = { *acc, v, jv_num(k), jv_fromobj(o) }, out;
        if (js_call(J, fn, JV_UNDEF, 4, a, &out)) return 1;
        js_pop(J, 1); *acc = out;
    }
    if (!have) return js_throw(J, 4, "Reduce of empty array with no initial value");
    *ret = *acc; js_pop(J, 2); return 0;
}
NATIVE(a_reduce) { return reduce(J, self, argc, argv, ret, 0); }
NATIVE(a_reduceRight) { return reduce(J, self, argc, argv, ret, 1); }
NATIVE(a_lastIndexOf) {
    jobj *o; uint32_t n; if (js_to_object(J, self, &o) || array_len(J, o, &n)) return 1;
    double from = (double)n - 1;
    if (argc > 1) { if (js_to_number(J, argv[1], &from)) return 1; from = from != from ? 0 : trunc(from); if (from < 0) from += n; else if (from > (double)n - 1) from = (double)n - 1; }
    *ret = jv_num(-1);
    for (double i = from; n && i >= 0; i--) {
        jstr *key = js_str_from_index(J, (uint32_t)i); if (!js_has(J, o, key)) continue;
        jv v; if (js_get(J, o, key, &v)) return 1;
        if (js_strict_equals(v, ARG(0))) { *ret = jv_num(i); break; }
    }
    return 0;
}

typedef struct { JS *J; const uint16_t *s; uint32_t n, i; int depth; } jp;
static int bad_json(jp *p) { return js_throw(p->J, 3, "Unexpected token in JSON at position %u", p->i); }
static void jws(jp *p) { while (p->i < p->n && (p->s[p->i] == 9 || p->s[p->i] == 10 || p->s[p->i] == 13 || p->s[p->i] == 32)) p->i++; }
static int jhex(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
static int jstring(jp *p, jstr **out) {
    uint32_t i = p->i + 1, o = 0;
    uint16_t *b = malloc((size_t)(p->n - i + 1) * 2); if (!b) return js_throw(p->J, -1, "out of memory");
    for (;;) {
        if (i >= p->n || p->s[i] < 32) { free(b); p->i = i; return bad_json(p); }
        uint16_t c = p->s[i++];
        if (c == '"') break;
        if (c == '\\') {
            if (i >= p->n) { free(b); return bad_json(p); }
            c = p->s[i++];
            switch (c) {
            case '"': case '\\': case '/': break;
            case 'b': c = 8; break; case 'f': c = 12; break; case 'n': c = 10; break; case 'r': c = 13; break; case 't': c = 9; break;
            case 'u': {
                int v = 0;
                for (int k = 0; k < 4; k++) { int h = i < p->n ? jhex(p->s[i]) : -1; if (h < 0) { free(b); p->i = i; return bad_json(p); } v = v * 16 + h; i++; }
                c = (uint16_t)v; break; }
            default: free(b); p->i = i; return bad_json(p);
            }
        }
        b[o++] = c;
    }
    *out = js_str_new(p->J, b, o); free(b); p->i = i;
    return *out ? 0 : js_throw(p->J, -1, "out of memory");
}
static int digit(jp *p, uint32_t i) { return i < p->n && p->s[i] >= '0' && p->s[i] <= '9'; }
static int jvalue(jp *p, jv *out);
static int jvalue_(jp *p, jv *out) {
    JS *J = p->J;
    jws(p);
    if (p->i >= p->n) return bad_json(p);
    uint16_t c = p->s[p->i];
    if (c == '"') { jstr *s; if (jstring(p, &s)) return 1; *out = jv_fromstr(s); js_push(J, *out); return 0; }
    if (c == '[' || c == '{') {
        int arr = c == '[';
        jobj *o = arr ? js_array_new(J, 0) : js_obj_new(J, J->objproto, C_OBJECT); OOM(o);
        *out = jv_fromobj(o); js_push(J, *out);
        p->i++; jws(p);
        if (p->i < p->n && p->s[p->i] == (arr ? ']' : '}')) { p->i++; return 0; }
        for (uint32_t k = 0;; k++) {
            jstr *key = 0; jv v; jv *b = J->sp;
            if (!arr) {
                jws(p);
                if (p->i >= p->n || p->s[p->i] != '"') return bad_json(p);
                if (jstring(p, &key)) return 1;
                key = js_intern(J, key); js_push(J, jv_fromstr(key));
                jws(p);
                if (p->i >= p->n || p->s[p->i] != ':') return bad_json(p);
                p->i++;
            }
            if (jvalue(p, &v)) return 1;
            if (arr ? js_put_index(J, o, k, v) : js_define(J, o, key, v, 0)) return 1;
            J->sp = b;
            jws(p);
            if (p->i < p->n && p->s[p->i] == ',') { p->i++; continue; }
            if (p->i < p->n && p->s[p->i] == (arr ? ']' : '}')) { p->i++; return 0; }
            return bad_json(p);
        }
    }
    static const struct { const char *w; int v; } lit[] = { {"true", 1}, {"false", 0}, {"null", 2} };
    for (int k = 0; k < 3; k++) {
        size_t l = strlen(lit[k].w), m = 0;
        while (m < l && p->i + m < p->n && p->s[p->i + m] == (uint8_t)lit[k].w[m]) m++;
        if (m == l) { p->i += (uint32_t)l; *out = lit[k].v == 2 ? JV_NULL : jv_bool(lit[k].v); js_push(J, *out); return 0; }
    }
    uint32_t i = p->i;
    if (c == '-') i++;
    if (!digit(p, i)) return bad_json(p);
    if (p->s[i] == '0') i++; else while (digit(p, i)) i++;
    if (i < p->n && p->s[i] == '.') { i++; if (!digit(p, i)) return bad_json(p); while (digit(p, i)) i++; }
    if (i < p->n && (p->s[i] == 'e' || p->s[i] == 'E')) { i++; if (i < p->n && (p->s[i] == '+' || p->s[i] == '-')) i++; if (!digit(p, i)) return bad_json(p); while (digit(p, i)) i++; }
    uint32_t len = i - p->i;
    char sm[64], *b = len < sizeof sm ? sm : malloc((size_t)len + 1); OOM(b);
    for (uint32_t k = 0; k < len; k++) b[k] = (char)p->s[p->i + k];
    b[len] = 0; *out = jv_num(strtod(b, 0)); if (b != sm) free(b);
    p->i = i; js_push(J, *out); return 0;
}
static int jvalue(jp *p, jv *out) {
    if (++p->depth > 500) return js_throw(p->J, 1, "JSON nested too deeply");
    int e = jvalue_(p, out); p->depth--; return e;
}
static int revive(JS *J, jv reviver, jobj *holder, jstr *key, int depth, jv *ret) {
    if (depth > 300) return js_throw(J, 1, "JSON nested too deeply");
    jv *base = J->sp; jv val;
    js_push(J, jv_fromstr(key));
    if (js_get(J, holder, key, &val)) return 1;
    js_push(J, val);
    if (jv_isobj(val)) {
        jobj *o = jv_obj(val), *keys;
        if (o->cls == C_ARRAY) {
            uint32_t n; if (array_len(J, o, &n)) return 1;
            keys = js_array_new(J, 0); OOM(keys);
            for (uint32_t i = 0; i < n; i++) js_put_index(J, keys, i, jv_fromstr(js_str_from_index(J, i)));
        } else { keys = own_keys(J, o, 0); OOM(keys); }
        js_push(J, jv_fromobj(keys));
        for (uint32_t i = 0; i < keys->alen; i++) {
            jv k, nv; js_get_index(J, keys, i, &k);
            if (revive(J, reviver, o, jv_str(k), depth + 1, &nv)) return 1;
            if (JV_TAGOF(nv) == JT_UNDEF) { int ok; if (js_delete(J, o, jv_str(k), &ok)) return 1; }
            else { js_push(J, nv); if (js_put_ex(J, o, jv_str(k), nv, 0)) return 1; js_pop(J, 1); }
        }
    }
    jv a[2] = { jv_fromstr(key), val };
    if (js_call(J, reviver, jv_fromobj(holder), 2, a, ret)) return 1;
    J->sp = base; return 0;
}
NATIVE(json_parse) {
    (void)self; jstr *s; if (js_to_string(J, ARG(0), &s)) return 1;
    jv *base = J->sp; js_push(J, jv_fromstr(s));
    jp p = { J, s->s, s->len, 0, 0 };
    jv v; if (jvalue(&p, &v)) return 1;
    jws(&p); if (p.i < p.n) return bad_json(&p);
    if (js_typeof_is_callable(ARG(1))) {
        jobj *root = js_obj_new(J, J->objproto, C_OBJECT); OOM(root);
        js_push(J, jv_fromobj(root));
        if (js_define(J, root, J->a_empty, v, 0)) return 1;
        if (revive(J, argv[1], root, J->a_empty, 0, &v)) return 1;
    }
    *ret = v; J->sp = base; return 0;
}

typedef struct { uint16_t *p; uint32_t len, cap; int oom; } jbuf;
static void jadd(jbuf *b, const uint16_t *s, uint32_t n) {
    if (b->oom) return;
    if (b->len + n > b->cap) {
        uint32_t nc = b->cap ? b->cap : 128; while (nc < b->len + n && nc < (1u << 26)) nc *= 2;
        uint16_t *np = nc < b->len + n ? 0 : realloc(b->p, (size_t)nc * 2);
        if (!np) { b->oom = 1; return; }
        b->p = np; b->cap = nc;
    }
    if (n) memcpy(b->p + b->len, s, (size_t)n * 2);
    b->len += n;
}
static void jadda(jbuf *b, const char *s) { for (; *s; s++) { uint16_t c = (uint8_t)*s; jadd(b, &c, 1); } }
static void jquote(jbuf *b, const jstr *s) {
    jadda(b, "\"");
    for (uint32_t i = 0; i < s->len; i++) {
        uint16_t c = s->s[i];
        if (c == '"') jadda(b, "\\\""); else if (c == '\\') jadda(b, "\\\\");
        else if (c == 8) jadda(b, "\\b"); else if (c == 12) jadda(b, "\\f"); else if (c == 10) jadda(b, "\\n"); else if (c == 13) jadda(b, "\\r"); else if (c == 9) jadda(b, "\\t");
        else if (c < 32) { char e[8]; snprintf(e, sizeof e, "\\u%04x", c); jadda(b, e); }
        else jadd(b, &c, 1);
    }
    jadda(b, "\"");
}
typedef struct { JS *J; jv fn; jobj *list; jbuf b; uint16_t gap[10]; uint32_t ngap; jobj **stack; int depth; } js_ser;
#define JSER_DEPTH 500
static void newline(js_ser *S, int level) {
    if (!S->ngap) return;
    jadda(&S->b, "\n");
    for (int i = 0; i < level; i++) jadd(&S->b, S->gap, S->ngap);
}
static int ser(js_ser *S, jobj *holder, jstr *key, int *emitted) {
    JS *J = S->J; jv *base = J->sp; jv v;
    *emitted = 0;
    js_push(J, jv_fromstr(key));
    if (js_get(J, holder, key, &v)) return 1;
    js_push(J, v);
    if (jv_isobj(v)) {
        jv tj; if (js_get(J, jv_obj(v), intern(J, "toJSON"), &tj)) return 1;
        if (js_typeof_is_callable(tj)) { jv a = jv_fromstr(key); if (js_call(J, tj, v, 1, &a, &v)) return 1; js_push(J, v); }
    }
    if (JV_TAGOF(S->fn) != JT_UNDEF) { jv a[2] = { jv_fromstr(key), v }; if (js_call(J, S->fn, jv_fromobj(holder), 2, a, &v)) return 1; js_push(J, v); }
    if (jv_isobj(v)) {
        jobj *o = jv_obj(v);
        if (o->cls == C_NUMBER) { double d; if (js_to_number(J, v, &d)) return 1; v = jv_num(d); }
        else if (o->cls == C_STRING) { jstr *s; if (js_to_string(J, v, &s)) return 1; v = jv_fromstr(s); }
        else if (o->cls == C_BOOLEAN) v = o->prim;
        js_push(J, v);
    }
    if (js_is_big(v)) return js_throw(J, 4, "Do not know how to serialize a BigInt");
    switch (JV_TAGOF(v)) {
    case JT_NULL: jadda(&S->b, "null"); break;
    case JT_BOOL: jadda(&S->b, JV_PAY(v) ? "true" : "false"); break;
    case JT_STR: jquote(&S->b, jv_str(v)); break;
    case JT_NUM: {
        double d = jv_dbl(v);
        if (d != d || isinf(d)) jadda(&S->b, "null");
        else { jstr *s = js_num_to_str(J, d); OOM(s); jadd(&S->b, s->s, s->len); }
        break; }
    case JT_OBJ: {
        jobj *o = jv_obj(v);
        if (o->cls == C_FUNCTION) { J->sp = base; return 0; }
        for (int i = 0; i < S->depth; i++) if (S->stack[i] == o) return js_throw(J, 4, "Converting circular structure to JSON");
        if (S->depth >= JSER_DEPTH) return js_throw(J, 1, "JSON nested too deeply");
        S->stack[S->depth++] = o;
        if (o->cls == C_ARRAY) {
            uint32_t n; if (array_len(J, o, &n)) return 1;
            jadda(&S->b, "[");
            for (uint32_t i = 0; i < n; i++) {
                if (i) jadda(&S->b, ",");
                newline(S, S->depth);
                int em; if (ser(S, o, js_str_from_index(J, i), &em)) return 1;
                if (!em) jadda(&S->b, "null");
                if (S->b.oom) return js_throw(J, 1, "JSON text too long");
            }
            if (n) newline(S, S->depth - 1);
            jadda(&S->b, "]");
        } else {
            jobj *keys = S->list ? S->list : own_keys(J, o, 0); OOM(keys);
            js_push(J, jv_fromobj(keys));
            jadda(&S->b, "{");
            int any = 0;
            for (uint32_t i = 0; i < keys->alen; i++) {
                jv k; js_get_index(J, keys, i, &k);
                uint32_t mark = S->b.len;
                if (any) jadda(&S->b, ",");
                newline(S, S->depth);
                jquote(&S->b, jv_str(k)); jadda(&S->b, S->ngap ? ": " : ":");
                int em; if (ser(S, o, jv_str(k), &em)) return 1;
                if (em) any = 1; else S->b.len = mark;
                if (S->b.oom) return js_throw(J, 1, "JSON text too long");
            }
            if (any) newline(S, S->depth - 1);
            jadda(&S->b, "}");
        }
        S->depth--;
        break; }
    default: J->sp = base; return 0;
    }
    *emitted = 1; J->sp = base; return 0;
}
NATIVE(json_stringify) {
    (void)self; jv *base = J->sp;
    js_ser S; memset(&S, 0, sizeof S); S.J = J; S.fn = JV_UNDEF;
    jv rep = ARG(1), sp = ARG(2);
    if (js_typeof_is_callable(rep)) S.fn = rep;
    else if (jv_isobj(rep) && jv_obj(rep)->cls == C_ARRAY) {
        jobj *a = jv_obj(rep); uint32_t n, m = 0; if (array_len(J, a, &n)) return 1;
        S.list = js_array_new(J, 0); OOM(S.list); js_push(J, jv_fromobj(S.list));
        for (uint32_t i = 0; i < n; i++) {
            jv v; if (js_get_index(J, a, i, &v)) return 1;
            int use = jv_isstr(v) || jv_isnum(v) || (jv_isobj(v) && (jv_obj(v)->cls == C_STRING || jv_obj(v)->cls == C_NUMBER));
            if (!use) continue;
            jstr *k; if (to_name(J, v, &k)) return 1;
            int dup = 0; for (uint32_t j = 0; j < m && !dup; j++) { jv t; js_get_index(J, S.list, j, &t); dup = jv_str(t) == k; }
            if (!dup) js_put_index(J, S.list, m++, jv_fromstr(k));
        }
    }
    if (jv_isobj(sp) && jv_obj(sp)->cls == C_NUMBER) { double d; if (js_to_number(J, sp, &d)) return 1; sp = jv_num(d); }
    else if (jv_isobj(sp) && jv_obj(sp)->cls == C_STRING) { jstr *s; if (js_to_string(J, sp, &s)) return 1; sp = jv_fromstr(s); }
    if (jv_isnum(sp)) { double d = jv_dbl(sp); d = d != d ? 0 : d < 0 ? 0 : d > 10 ? 10 : floor(d); for (S.ngap = 0; S.ngap < (uint32_t)d; S.ngap++) S.gap[S.ngap] = ' '; }
    else if (jv_isstr(sp)) { jstr *s = jv_str(sp); S.ngap = s->len > 10 ? 10 : s->len; memcpy(S.gap, s->s, (size_t)S.ngap * 2); }
    jobj *root = js_obj_new(J, J->objproto, C_OBJECT); OOM(root);
    js_push(J, jv_fromobj(root));
    if (js_define(J, root, J->a_empty, ARG(0), 0)) return 1;
    S.stack = malloc(JSER_DEPTH * sizeof *S.stack); OOM(S.stack);
    int em, e = ser(&S, root, J->a_empty, &em);
    free(S.stack);
    if (!e && S.b.oom) e = js_throw(J, 1, "JSON text too long");
    if (!e) {
        *ret = JV_UNDEF;
        if (em) { jstr *s = js_str_new(J, S.b.p, S.b.len); if (!s) e = js_throw(J, -1, "out of memory"); else *ret = jv_fromstr(s); }
    }
    free(S.b.p); J->sp = base; return e;
}

NATIVE(restricted_get) {
    (void)argc; (void)argv;
    if (jv_isobj(self)) {
        jobj *f = jv_obj(self);
        if (f->cls == C_FUNCTION && f->code && !(f->code->flags & 8)) { *ret = JV_NULL; return 0; }
    }
    return js_throw(J, 4, "'caller' and 'arguments' may not be accessed on this function");
}
NATIVE(restricted_set) {
    jv v; int e = restricted_get(J, self, argc, argv, &v); *ret = JV_UNDEF; return e;
}
NATIVE(throw_type_error) { (void)self; (void)argc; (void)argv; (void)ret; return js_throw(J, 4, "'caller', 'callee' and 'arguments' may not be accessed in strict mode"); }
void js_init_es5(JS *J) {
    jv v; jobj *c;
    #define F(o, n, fn, a) js_define_native(J, o, n, fn, a)
    if (js_get(J, J->global, intern(J, "Object"), &v) || !jv_isobj(v)) return;
    c = jv_obj(v);
    F(c, "getPrototypeOf", o_getPrototypeOf, 1); F(c, "getOwnPropertyDescriptor", o_getOwnPropertyDescriptor, 2);
    F(c, "getOwnPropertyNames", o_getOwnPropertyNames, 1); F(c, "create", o_create, 2); F(c, "defineProperty", o_defineProperty, 3);
    F(c, "defineProperties", o_defineProperties, 2); F(c, "seal", o_seal, 1); F(c, "freeze", o_freeze, 1); F(c, "preventExtensions", o_preventExtensions, 1);
    F(c, "isSealed", o_isSealed, 1); F(c, "isFrozen", o_isFrozen, 1); F(c, "isExtensible", o_isExtensible, 1); F(c, "keys", o_keys, 1);
    F(J->objproto, "__defineGetter__", o_defineGetter, 2); F(J->objproto, "__defineSetter__", o_defineSetter, 2);
    F(J->objproto, "__lookupGetter__", o_lookupGetter, 1); F(J->objproto, "__lookupSetter__", o_lookupSetter, 1);
    F(J->funcproto, "bind", f_bind, 1);
    F(J->ctor_array, "isArray", a_isArray, 1);
    F(J->arrproto, "reduce", a_reduce, 1); F(J->arrproto, "reduceRight", a_reduceRight, 1); F(J->arrproto, "lastIndexOf", a_lastIndexOf, 1);
    jobj *json = js_obj_new(J, J->objproto, C_JSON);
    if (!json) return;
    js_define_cstr(J, J->global, "JSON", jv_fromobj(json), PF_DONTENUM);
    F(json, "parse", json_parse, 2); F(json, "stringify", json_stringify, 3);
    jobj *g = js_func_native(J, "get", restricted_get, 0), *s = js_func_native(J, "set", restricted_set, 1);
    if (g && s) {
        static const char *const nm[] = { "caller", "arguments" };
        for (int i = 0; i < 2; i++) {
            jobj *pair = js_accessor_pair(J, jv_fromobj(g), jv_fromobj(s));
            if (pair) js_define_cstr(J, J->funcproto, nm[i], jv_fromobj(pair), PF_ACCESSOR | PF_DONTENUM);
        }
    }
    jobj *t = js_func_native(J, "ThrowTypeError", throw_type_error, 0);
    if (t) J->thrower = js_accessor_pair(J, jv_fromobj(t), jv_fromobj(t));
}

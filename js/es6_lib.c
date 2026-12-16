#include "es3_int.h"
#include "../core/mem.h"
#include "../core/unicode.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARG(i) ((i) < argc ? argv[i] : JV_UNDEF)
#define NATIVE(name) static int name(JS *J, jv self, int argc, jv *argv, jv *ret)
#define OOMR() js_throw(J, -1, "out of memory")
#define UNUSED() ((void)J, (void)self, (void)argc, (void)argv)
#define PUSHO(o) js_push(J, jv_fromobj(o))

jobj *js_string_keys(JS *J, jobj *o, int all);

static jstr *atom(JS *J, const char *s) { jstr *r = js_intern_cstr(J, s); r->h.flags |= SF_PERM; return r; }
static int callable(jv v) { return js_typeof_is_callable(v); }
static void def_val(JS *J, jobj *o, const char *name, jv v, uint8_t fl) { js_define(J, o, atom(J, name), v, fl); }
static jobj *fn_sym(JS *J, jobj *o, jstr *sym, const char *name, jnative fn, uint32_t n) {
    jobj *f = js_func_native(J, name, fn, n); if (f) js_define(J, o, sym, jv_fromobj(f), PF_DONTENUM); return f;
}
static void getter(JS *J, jobj *o, jstr *key, jnative fn) {
    jobj *f = js_func_native(J, "get", fn, 0); if (f) js_define_accessor(J, o, key, jv_fromobj(f), 0, PF_DONTENUM);
}
static void tag(JS *J, jobj *o, const char *name) { js_define(J, o, J->sym_tostringtag, jv_fromstr(atom(J, name)), PF_DONTENUM | PF_RO); }
static jv global_get(JS *J, const char *name) { jv v = JV_UNDEF; js_get(J, J->global, atom(J, name), &v); return v; }
static jobj *ctor(JS *J, const char *name, jnative fn, uint32_t nargs, jobj *proto) {
    jobj *c = js_func_native(J, name, fn, nargs); if (!c) return 0;
    c->ext = 1;
    if (proto) { js_define(J, c, J->a_prototype, jv_fromobj(proto), PF_RO | PF_DONTENUM | PF_DONTDEL); js_define(J, proto, J->a_constructor, jv_fromobj(c), PF_DONTENUM); }
    js_define_cstr(J, J->global, name, jv_fromobj(c), PF_DONTENUM);
    return c;
}
static int el_reserve(JS *J, jobj *o, uint32_t n) {
    if (n <= o->ecap) return 0;
    uint32_t nc = o->ecap ? o->ecap : 4; while (nc < n) nc *= 2;
    jv *e = realloc(o->el, (size_t)nc * sizeof(jv)); if (!e) return OOMR();
    size_t d = (size_t)(nc - o->ecap) * sizeof(jv); J->heap_bytes += d; mem_track(MEM_JS, (ptrdiff_t)d);
    o->el = e; o->ecap = nc; return 0;
}
static int el_set(JS *J, jobj *o, uint32_t i, jv v) {
    if (el_reserve(J, o, i + 1)) return 1;
    while (o->ecount <= i) o->el[o->ecount++] = JV_UNDEF;
    o->el[i] = v; return 0;
}
static int el_num(const jobj *o, uint32_t i) { return i < o->ecount && jv_isnum(o->el[i]) ? (int)jv_dbl(o->el[i]) : 0; }

jobj *js_native_data(JS *J, const char *name, jnative fn, uint32_t nargs, jv data) {
    jobj *f = js_func_native(J, name, fn, nargs); if (f) f->prim = data; return f;
}
#define DATA() (jv_obj(jv_obj(J->callee)->prim))
jobj *js_array_of(JS *J, int n, const jv *v) {
    jobj *a = js_array_new(J, 0); if (!a) return 0;
    for (int i = 0; i < n; i++) if (js_put_index(J, a, (uint32_t)i, v[i])) return 0;
    return a;
}
static jobj *obj_new(JS *J, jobj *proto, uint8_t cls) { return js_obj_new(J, proto, cls); }

static int get_method(JS *J, jv v, jstr *key, jv *out) {
    if (jv_isobj(v)) return js_get(J, jv_obj(v), key, out);
    if (JV_TAGOF(v) == JT_UNDEF || JV_TAGOF(v) == JT_NULL) { *out = JV_UNDEF; return 0; }
    jobj *o; if (js_to_object(J, v, &o)) return 1;
    jv *b = J->sp; PUSHO(o); int e = js_get_recv(J, o, key, v, out); J->sp = b; return e;
}
int js_get_iterator(JS *J, jv src, jv *it, jv *next) {
    jv m; if (get_method(J, src, J->sym_iterator, &m)) return 1;
    if (!callable(m)) return js_throw(J, 4, "%s is not iterable", JV_TAGOF(src) == JT_UNDEF ? "undefined" : JV_TAGOF(src) == JT_NULL ? "null" : "object");
    jv *b = J->sp;
    if (js_call(J, m, src, 0, 0, it)) return 1;
    if (!jv_isobj(*it)) return js_throw(J, 4, "Result of the Symbol.iterator method is not an object");
    js_push(J, *it);
    if (js_get(J, jv_obj(*it), J->a_next, next)) { J->sp = b; return 1; }
    J->sp = b; return 0;
}
int js_iter_step(JS *J, jv it, jv next, int *done, jv *value) {
    jv r; if (js_call(J, next, it, 0, 0, &r)) return 1;
    if (!jv_isobj(r)) return js_throw(J, 4, "Iterator result is not an object");
    jv *b = J->sp; js_push(J, r);
    jv d; if (js_get(J, jv_obj(r), J->a_done, &d)) return 1;
    *done = js_to_boolean(d); *value = JV_UNDEF;
    if (!*done && js_get(J, jv_obj(r), J->a_value, value)) return 1;
    J->sp = b; return 0;
}
void js_iter_close(JS *J, jv it) {
    if (!jv_isobj(it) || J->halted) return;
    jv exc = J->exc, m, r; jv *b = J->sp; js_push(J, exc);
    if (!js_get(J, jv_obj(it), J->a_return, &m) && callable(m)) js_call(J, m, it, 0, 0, &r);
    J->sp = b; J->exc = exc;
}
int js_iterate(JS *J, jv src, int (*cb)(JS *J, void *ud, jv v), void *ud) {
    jv it, next; if (js_get_iterator(J, src, &it, &next)) return 1;
    jv *b = J->sp; js_push(J, it); js_push(J, next);
    uint32_t n = 0;
    for (;;) {
        int done; jv v; if (js_iter_step(J, it, next, &done, &v)) return 1;
        if (done) break;
        jv *m = J->sp; js_push(J, v);
        if (cb(J, ud, v)) { js_iter_close(J, it); return 1; }
        J->sp = m;
        if (++n > 5000000u) return js_throw(J, 1, "Iterator too long");
        js_gc_safepoint(J);
    }
    J->sp = b; return 0;
}
jobj *js_iter_result(JS *J, jv value, int done) {
    jv *b = J->sp; js_push(J, value);
    jobj *o = obj_new(J, J->objproto, C_OBJECT);
    if (o) { js_define(J, o, J->a_value, value, 0); js_define(J, o, J->a_done, jv_bool(done), 0); }
    J->sp = b; return o;
}
NATIVE(return_this) { (void)J; (void)argc; (void)argv; *ret = self; return 0; }

static int make_iter(JS *J, jobj *proto, jv src, int kind, jv *ret) {
    jobj *it = obj_new(J, proto, C_ITERATOR); if (!it) return OOMR();
    if (el_set(J, it, 0, src) || el_set(J, it, 1, jv_num(0)) || el_set(J, it, 2, jv_num(kind))) return 1;
    *ret = jv_fromobj(it); return 0;
}
NATIVE(arriter_next) {
    (void)argc; (void)argv;
    if (!jv_isobj(self) || jv_obj(self)->cls != C_ITERATOR || jv_obj(self)->ecount < 3) return js_throw(J, 4, "next method called on incompatible receiver");
    jobj *it = jv_obj(self); jv src = it->el[0]; jobj *r;
    if (!jv_isobj(src)) { r = js_iter_result(J, JV_UNDEF, 1); if (!r) return OOMR(); *ret = jv_fromobj(r); return 0; }
    jobj *o = jv_obj(src); uint32_t i = (uint32_t)jv_dbl(it->el[1]), len; int kind = el_num(it, 2);
    if (o->cls == C_ARRAY) len = o->alen;
    else { jv l; double d; if (js_get(J, o, J->a_length, &l) || js_to_number(J, l, &d)) return 1; len = d > 0 ? (uint32_t)(d > 4294967295.0 ? 4294967295.0 : d) : 0; }
    if (i >= len) { it->el[0] = JV_UNDEF; r = js_iter_result(J, JV_UNDEF, 1); if (!r) return OOMR(); *ret = jv_fromobj(r); return 0; }
    it->el[1] = jv_num((double)i + 1);
    jv v = jv_num(i);
    if (kind != 1) {
        jv x; if (js_get_index(J, o, i, &x)) return 1;
        if (kind == 2) { js_push(J, x); jv pair[2] = { jv_num(i), x }; jobj *a = js_array_of(J, 2, pair); if (!a) return OOMR(); v = jv_fromobj(a); }
        else v = x;
    }
    r = js_iter_result(J, v, 0); if (!r) return OOMR(); *ret = jv_fromobj(r); return 0;
}
NATIVE(striter_next) {
    (void)argc; (void)argv;
    if (!jv_isobj(self) || jv_obj(self)->cls != C_ITERATOR || jv_obj(self)->ecount < 2) return js_throw(J, 4, "next method called on incompatible receiver");
    jobj *it = jv_obj(self); jobj *r;
    jstr *s = jv_isstr(it->el[0]) ? jv_str(it->el[0]) : 0; uint32_t i = (uint32_t)jv_dbl(it->el[1]);
    if (!s || i >= s->len) { r = js_iter_result(J, JV_UNDEF, 1); if (!r) return OOMR(); *ret = jv_fromobj(r); return 0; }
    uint32_t n = s->s[i] >= 0xD800 && s->s[i] < 0xDC00 && i + 1 < s->len && s->s[i + 1] >= 0xDC00 && s->s[i + 1] < 0xE000 ? 2 : 1;
    jstr *c = js_str_new(J, s->s + i, n); if (!c) return OOMR();
    it->el[1] = jv_num(i + n);
    r = js_iter_result(J, jv_fromstr(c), 0); if (!r) return OOMR(); *ret = jv_fromobj(r); return 0;
}
static int array_iter(JS *J, jv self, int kind, jv *ret) { jobj *o; if (js_to_object(J, self, &o)) return 1; js_push(J, jv_fromobj(o)); return make_iter(J, J->arriterproto, jv_fromobj(o), kind, ret); }
NATIVE(array_values) { (void)argc; (void)argv; return array_iter(J, self, 0, ret); }
NATIVE(array_keys) { (void)argc; (void)argv; return array_iter(J, self, 1, ret); }
NATIVE(array_entries) { (void)argc; (void)argv; return array_iter(J, self, 2, ret); }
static int this_str(JS *J, jv self, jstr **s) {
    if (JV_TAGOF(self) == JT_UNDEF || JV_TAGOF(self) == JT_NULL) return js_throw(J, 4, "String.prototype method called on null or undefined");
    if (js_to_string(J, self, s)) return 1;
    js_push(J, jv_fromstr(*s)); return 0;
}
NATIVE(string_iterator) {
    (void)argc; (void)argv; jstr *s; if (this_str(J, self, &s)) return 1;
    jobj *it = obj_new(J, J->striterproto, C_ITERATOR); if (!it) return OOMR();
    if (el_set(J, it, 0, jv_fromstr(s)) || el_set(J, it, 1, jv_num(0))) return 1;
    *ret = jv_fromobj(it); return 0;
}

static jobj *g_registry(JS *J) {
    jstr *k = atom(J, "*symbols*"); prop *p = js_find_own(J->keep, k);
    if (p) return jv_obj(p->val);
    jobj *o = obj_new(J, 0, C_OBJECT); if (o) js_define(J, J->keep, k, jv_fromobj(o), 0);
    return o;
}
NATIVE(symbol_ctor) {
    (void)self; if (J->constructing) return js_throw(J, 4, "Symbol is not a constructor");
    jstr *d = 0; if (JV_TAGOF(ARG(0)) != JT_UNDEF && js_to_string(J, ARG(0), &d)) return 1;
    jstr *s = js_symbol_new(J, d); if (!s) return OOMR();
    if (!d) s->h.flags |= SF_PERM * 0;
    *ret = jv_fromsym(s); return 0;
}
NATIVE(symbol_for) {
    (void)self; jstr *k; if (js_to_string(J, ARG(0), &k)) return 1; k = js_intern(J, k);
    jobj *r = g_registry(J); if (!r) return OOMR();
    prop *p = js_find_own(r, k); if (p) { *ret = p->val; return 0; }
    jstr *s = js_symbol_new(J, k); if (!s) return OOMR();
    if (js_define(J, r, k, jv_fromsym(s), 0)) return 1;
    *ret = jv_fromsym(s); return 0;
}
NATIVE(symbol_keyFor) {
    (void)self; if (!(jv_issym(ARG(0)) && !js_is_big(ARG(0)))) return js_throw(J, 4, "not a symbol");
    jobj *r = g_registry(J); *ret = JV_UNDEF;
    if (r) for (uint32_t i = 0; i < r->np; i++) if (r->props[i].val == ARG(0)) *ret = jv_fromstr(r->props[i].key);
    return 0;
}
#define issym(v) (jv_issym(v) && !js_is_big(v))
static int this_sym(JS *J, jv self, jstr **s) {
    if (issym(self)) { *s = jv_str(self); return 0; }
    if (jv_isobj(self) && jv_obj(self)->cls == C_SYMBOL && issym(jv_obj(self)->prim)) { *s = jv_str(jv_obj(self)->prim); return 0; }
    return js_throw(J, 4, "not a symbol");
}
static jstr *sym_text(JS *J, jstr *d) {
    jstr *a = js_str_ascii(J, "Symbol("), *b = js_str_ascii(J, ")");
    jstr *t = a ? js_str_concat(J, a, d) : 0; return t && b ? js_str_concat(J, t, b) : 0;
}
NATIVE(symbol_toString) { (void)argc; (void)argv; jstr *s; if (this_sym(J, self, &s)) return 1; jstr *t = sym_text(J, s); if (!t) return OOMR(); *ret = jv_fromstr(t); return 0; }
NATIVE(symbol_valueOf) { (void)argc; (void)argv; jstr *s; if (this_sym(J, self, &s)) return 1; *ret = jv_fromsym(s); return 0; }
NATIVE(symbol_desc) { (void)argc; (void)argv; jstr *s; if (this_sym(J, self, &s)) return 1; jstr *d = js_str_new(J, s->s, s->len); if (!d) return OOMR(); *ret = jv_fromstr(d); return 0; }
NATIVE(string_wrapper) {
    jobj *orig = DATA();
    if (!J->constructing && argc && jv_issym(argv[0]) && !js_is_big(argv[0])) { jstr *t = sym_text(J, jv_str(argv[0])); if (!t) return OOMR(); *ret = jv_fromstr(t); return 0; }
    if (J->constructing) return js_construct_nt(J, jv_fromobj(orig), J->new_target, argc, argv, ret);
    return js_call(J, jv_fromobj(orig), self, argc, argv, ret);
}

jobj *js_generator_new(JS *J, jobj *proto, coro *co, int async) {
    jobj *g = obj_new(J, proto, C_GENERATOR); if (!g) return 0;
    g->hdata = co; g->ext = async ? 2 : 0;
    return g;
}
static int gen_this(JS *J, jv self, int ext, jobj **g) {
    if (!jv_isobj(self) || jv_obj(self)->cls != C_GENERATOR || jv_obj(self)->ext != ext || !jv_obj(self)->hdata) return js_throw(J, 4, "not a generator object");
    *g = jv_obj(self); return 0;
}
static int gen_resume(JS *J, jv self, int mode, jv v, jv *ret) {
    jobj *g; if (gen_this(J, self, 0, &g)) return 1;
    coro *co = g->hdata;
    if (co_running(co)) return js_throw(J, 4, "Generator is already running");
    if (co_done(co)) {
        if (mode == RS_THROW) { J->exc = v; return 1; }
        jobj *r = js_iter_result(J, mode == RS_RETURN ? v : JV_UNDEF, 1); if (!r) return OOMR(); *ret = jv_fromobj(r); return 0;
    }
    jv out; int k = co_resume(J, co, mode, v, &out);
    if (k == CO_THROW) { J->exc = out; return 1; }
    jobj *r = js_iter_result(J, out, k == CO_RETURN); if (!r) return OOMR(); *ret = jv_fromobj(r); return 0;
}
NATIVE(gen_next) { return gen_resume(J, self, RS_NEXT, ARG(0), ret); }
NATIVE(gen_return) { return gen_resume(J, self, RS_RETURN, ARG(0), ret); }
NATIVE(gen_throw) { return gen_resume(J, self, RS_THROW, ARG(0), ret); }

NATIVE(cont_fulfil);
NATIVE(cont_reject);
static int await_on(JS *J, jobj *g, jv v) {
    jobj *p = js_promise_of(J, v); if (!p) return 1;
    PUSHO(p);
    jobj *f = js_native_data(J, "", cont_fulfil, 1, jv_fromobj(g)); if (!f) return OOMR(); PUSHO(f);
    jobj *r = js_native_data(J, "", cont_reject, 1, jv_fromobj(g)); if (!r) return OOMR(); PUSHO(r);
    js_promise_then(J, p, jv_fromobj(f), jv_fromobj(r));
    J->sp -= 3; return 0;
}
static void async_step(JS *J, jobj *g, int mode, jv v) {
    coro *co = g->hdata; if (!co || co_done(co) || g->ecount < 1) return;
    jv *b = J->sp; PUSHO(g); js_push(J, v);
    jobj *p = jv_obj(g->el[0]);
    for (;;) {
        jv out; int k = co_resume(J, co, mode, v, &out);
        js_push(J, out);
        if (k == CO_AWAIT) {
            if (!await_on(J, g, out)) break;
            v = J->exc; mode = RS_THROW; js_push(J, v); continue;
        }
        js_promise_settle(J, p, k == CO_THROW, out);
        break;
    }
    J->exc = JV_UNDEF; J->sp = b;
}
static void agen_drain(JS *J, jobj *g);
static void agen_step(JS *J, jobj *g, int mode, jv v) {
    coro *co = g->hdata;
    jobj *q = jv_obj(g->el[0]); uint32_t at = (uint32_t)el_num(g, 2);
    jv pv; js_get_index(J, q, at * 3 + 2, &pv); jobj *p = jv_obj(pv);
    jv *b = J->sp; PUSHO(g); js_push(J, v);
    for (;;) {
        jv out; int k = co_resume(J, co, mode, v, &out);
        js_push(J, out);
        if (k == CO_AWAIT) {
            if (!await_on(J, g, out)) { J->sp = b; return; }
            v = J->exc; mode = RS_THROW; js_push(J, v); continue;
        }
        if (k == CO_THROW) js_promise_settle(J, p, 1, out);
        else { jobj *r = js_iter_result(J, out, k == CO_RETURN); if (r) { PUSHO(r); js_promise_settle(J, p, 0, jv_fromobj(r)); } }
        break;
    }
    J->exc = JV_UNDEF; J->sp = b;
    g->el[1] = JV_FALSE; g->el[2] = jv_num(at + 1);
}
static void agen_drain(JS *J, jobj *g) {
    jobj *q = jv_obj(g->el[0]);
    while (!js_to_boolean(g->el[1])) {
        uint32_t at = (uint32_t)el_num(g, 2);
        if (at * 3 >= q->alen) { q->ecount = 0; q->alen = 0; g->el[2] = jv_num(0); return; }
        jv mode, v, pv; js_get_index(J, q, at * 3, &mode); js_get_index(J, q, at * 3 + 1, &v); js_get_index(J, q, at * 3 + 2, &pv);
        coro *co = g->hdata;
        if (co_done(co)) {
            int m = (int)jv_dbl(mode);
            if (m == RS_THROW) js_promise_settle(J, jv_obj(pv), 1, v);
            else { jobj *r = js_iter_result(J, m == RS_RETURN ? v : JV_UNDEF, 1); if (r) { jv *b = J->sp; PUSHO(r); js_promise_settle(J, jv_obj(pv), 0, jv_fromobj(r)); J->sp = b; } }
            g->el[2] = jv_num(at + 1); continue;
        }
        g->el[1] = JV_TRUE;
        agen_step(J, g, (int)jv_dbl(mode), v);
    }
}
static int agen_request(JS *J, jv self, int mode, jv v, jv *ret) {
    jobj *g; if (gen_this(J, self, 2, &g)) return 1;
    if (g->ecount < 3) {
        jobj *q = js_array_new(J, 0); if (!q) return OOMR();
        if (el_set(J, g, 0, jv_fromobj(q)) || el_set(J, g, 1, JV_FALSE) || el_set(J, g, 2, jv_num(0))) return 1;
    }
    jobj *p = js_promise_new(J); if (!p) return OOMR(); PUSHO(p);
    jobj *q = jv_obj(g->el[0]); uint32_t n = q->alen;
    if (js_put_index(J, q, n, jv_num(mode)) || js_put_index(J, q, n + 1, v) || js_put_index(J, q, n + 2, jv_fromobj(p))) return 1;
    if (!co_running(g->hdata)) agen_drain(J, g);
    *ret = jv_fromobj(p); return 0;
}
NATIVE(agen_next) { return agen_request(J, self, RS_NEXT, ARG(0), ret); }
NATIVE(agen_return) { return agen_request(J, self, RS_RETURN, ARG(0), ret); }
NATIVE(agen_throw) { return agen_request(J, self, RS_THROW, ARG(0), ret); }
static void cont_run(JS *J, int mode, jv v) {
    jobj *g = DATA();
    if (g->ext == 1) async_step(J, g, mode, v);
    else if (g->ext == 2 && g->ecount >= 3) { PUSHO(g); agen_step(J, g, mode, v); agen_drain(J, g); }
}
NATIVE(cont_fulfil) { (void)self; *ret = JV_UNDEF; cont_run(J, RS_NEXT, ARG(0)); return 0; }
NATIVE(cont_reject) { (void)self; *ret = JV_UNDEF; cont_run(J, RS_THROW, ARG(0)); return 0; }
jv js_async_start(JS *J, coro *co) {
    jobj *g = obj_new(J, 0, C_GENERATOR);
    if (!g) { co_free(co); return JV_UNDEF; }
    g->hdata = co; g->ext = 1;
    jv *b = J->sp; PUSHO(g);
    jobj *p = js_promise_new(J);
    if (!p || el_set(J, g, 0, jv_fromobj(p))) { J->sp = b; return JV_UNDEF; }
    PUSHO(p);
    async_step(J, g, RS_NEXT, JV_UNDEF);
    J->sp = b; return jv_fromobj(p);
}

enum { PS_PENDING, PS_FULFILLED, PS_REJECTED, PS_LOCKED };
jobj *js_promise_new(JS *J) {
    jobj *p = obj_new(J, J->promiseproto, C_PROMISE);
    if (p && (el_set(J, p, 0, jv_num(PS_PENDING)) || el_set(J, p, 1, JV_UNDEF) || el_set(J, p, 2, JV_UNDEF))) return 0;
    return p;
}
NATIVE(reaction_job);
static void enqueue_reaction(JS *J, jv handler, jv next, int state, jv value) {
    jv d[4] = { handler, next, jv_num(state), value };
    jv *b = J->sp;
    jobj *a = js_array_of(J, 4, d); if (!a) return; PUSHO(a);
    jobj *f = js_native_data(J, "", reaction_job, 0, jv_fromobj(a)); if (f) { PUSHO(f); js_enqueue_job(J, jv_fromobj(f), JV_UNDEF); }
    J->sp = b;
}
static void fulfil(JS *J, jobj *p, int state, jv v) {
    p->el[0] = jv_num(state); p->el[1] = v;
    jv r = p->el[2]; p->el[2] = JV_UNDEF;
    if (!jv_isobj(r)) {
        if (state == PS_REJECTED && J->unhandled_hook && p->ecount < 4) {
            jstr *k = js_intern_cstr(J, "*rejq*"); jv q;
            if (js_get(J, J->keep, k, &q) || !jv_isobj(q)) { jobj *a = js_array_new(J, 0); if (!a) return; q = jv_fromobj(a); js_define(J, J->keep, k, q, 0); }
            js_put_index(J, jv_obj(q), jv_obj(q)->alen, jv_fromobj(p));
        }
        return;
    }
    jv *b = J->sp; js_push(J, r);
    jobj *l = jv_obj(r);
    for (uint32_t i = 0; i + 2 < l->alen; i += 3) {
        jv f, rj, q; js_get_index(J, l, i, &f); js_get_index(J, l, i + 1, &rj); js_get_index(J, l, i + 2, &q);
        enqueue_reaction(J, state == PS_FULFILLED ? f : rj, q, state, v);
    }
    J->sp = b;
}
NATIVE(resolve_fn);
NATIVE(reject_fn);
static int resolving_pair(JS *J, jobj *p, jv *res, jv *rej) {
    jv d[2] = { jv_fromobj(p), JV_FALSE };
    jobj *a = js_array_of(J, 2, d); if (!a) return OOMR(); PUSHO(a);
    jobj *f = js_native_data(J, "", resolve_fn, 1, jv_fromobj(a)); if (!f) return OOMR(); PUSHO(f);
    jobj *g = js_native_data(J, "", reject_fn, 1, jv_fromobj(a)); if (!g) return OOMR(); PUSHO(g);
    *res = jv_fromobj(f); *rej = jv_fromobj(g); return 0;
}
NATIVE(thenable_job) {
    (void)self; (void)argc; (void)argv; *ret = JV_UNDEF;
    jobj *d = DATA(); jv thenable, then, pv; js_get_index(J, d, 0, &thenable); js_get_index(J, d, 1, &then); js_get_index(J, d, 2, &pv);
    jv res, rej; if (resolving_pair(J, jv_obj(pv), &res, &rej)) return 1;
    jv args[2] = { res, rej }, r;
    if (js_call(J, then, thenable, 2, args, &r)) { jv x = J->exc; js_push(J, x); jv rr; js_call(J, rej, JV_UNDEF, 1, &x, &rr); J->exc = JV_UNDEF; }
    return 0;
}
static void settle_unlocked(JS *J, jobj *p, int rejected, jv v) {
    if (el_num(p, 0) == PS_FULFILLED || el_num(p, 0) == PS_REJECTED) return;
    jv *b = J->sp; PUSHO(p); js_push(J, v);
    if (!rejected && jv_isobj(v)) {
        if (jv_obj(v) == p) { js_throw(J, 4, "Chaining cycle detected for promise"); fulfil(J, p, PS_REJECTED, J->exc); J->exc = JV_UNDEF; J->sp = b; return; }
        jv then;
        if (js_get(J, jv_obj(v), J->a_then, &then)) { jv x = J->exc; J->exc = JV_UNDEF; js_push(J, x); fulfil(J, p, PS_REJECTED, x); J->sp = b; return; }
        if (callable(then)) {
            p->el[0] = jv_num(PS_LOCKED);
            jv d[3] = { v, then, jv_fromobj(p) };
            jobj *a = js_array_of(J, 3, d);
            if (a) { PUSHO(a); jobj *f = js_native_data(J, "", thenable_job, 0, jv_fromobj(a)); if (f) { PUSHO(f); js_enqueue_job(J, jv_fromobj(f), JV_UNDEF); } }
            J->sp = b; return;
        }
    }
    fulfil(J, p, rejected ? PS_REJECTED : PS_FULFILLED, v);
    J->sp = b;
}
void js_promise_settle(JS *J, jobj *p, int rejected, jv v) { if (el_num(p, 0) == PS_PENDING) settle_unlocked(J, p, rejected, v); }
static int resolve_common(JS *J, int argc, jv *argv, int rejected) {
    jobj *d = DATA(); jv pv, done; js_get_index(J, d, 0, &pv); js_get_index(J, d, 1, &done);
    if (js_to_boolean(done)) return 0;
    js_put_index(J, d, 1, JV_TRUE);
    settle_unlocked(J, jv_obj(pv), rejected, ARG(0)); return 0;
}
NATIVE(resolve_fn) { (void)self; *ret = JV_UNDEF; return resolve_common(J, argc, argv, 0); }
NATIVE(reject_fn) { (void)self; *ret = JV_UNDEF; return resolve_common(J, argc, argv, 1); }
NATIVE(reaction_job) {
    (void)self; (void)argc; (void)argv; *ret = JV_UNDEF;
    jobj *d = DATA(); jv h, next, st, v; js_get_index(J, d, 0, &h); js_get_index(J, d, 1, &next); js_get_index(J, d, 2, &st); js_get_index(J, d, 3, &v);
    int rejected = (int)jv_dbl(st) == PS_REJECTED;
    if (callable(h)) {
        jv r;
        if (js_call(J, h, JV_UNDEF, 1, &v, &r)) {
            if (J->halted || !jv_isobj(next)) return 1;
            r = J->exc; J->exc = JV_UNDEF; rejected = 1;
        } else rejected = 0;
        v = r;
    }
    if (jv_isobj(next)) { js_push(J, v); js_promise_settle(J, jv_obj(next), rejected, v); }
    return 0;
}
static void react(JS *J, jobj *p, jv onf, jv onr, jv next) {
    int st = el_num(p, 0);
    if (st == PS_FULFILLED || st == PS_REJECTED) { if (st == PS_REJECTED && p->ecount < 4) el_set(J, p, 3, JV_TRUE); enqueue_reaction(J, st == PS_FULFILLED ? onf : onr, next, st, p->el[1]); return; }
    if (!jv_isobj(p->el[2])) { jobj *l = js_array_new(J, 0); if (!l) return; p->el[2] = jv_fromobj(l); }
    jobj *l = jv_obj(p->el[2]); uint32_t n = l->alen;
    js_put_index(J, l, n, onf); js_put_index(J, l, n + 1, onr); js_put_index(J, l, n + 2, next);
}
void js_promise_then(JS *J, jobj *p, jv onf, jv onr) { react(J, p, onf, onr, JV_UNDEF); }
jobj *js_promise_of(JS *J, jv v) {
    if (jv_isobj(v) && jv_obj(v)->cls == C_PROMISE) return jv_obj(v);
    jv *b = J->sp; js_push(J, v);
    jobj *p = js_promise_new(J);
    if (p) { PUSHO(p); js_promise_settle(J, p, 0, v); }
    J->sp = b; return p;
}
static int this_promise(JS *J, jv self, jobj **p) {
    if (!jv_isobj(self) || jv_obj(self)->cls != C_PROMISE || jv_obj(self)->ecount < 3) return js_throw(J, 4, "not a promise");
    *p = jv_obj(self); return 0;
}
NATIVE(promise_ctor_fn) {
    if (!J->constructing) return js_throw(J, 4, "Promise constructor cannot be invoked without 'new'");
    if (!callable(ARG(0))) return js_throw(J, 4, "Promise resolver is not a function");
    (void)self; jv nt = J->new_target;
    jobj *p = js_promise_new(J); if (!p) return OOMR(); PUSHO(p);
    if (jv_isobj(nt) && jv_obj(nt) != J->promise_ctor) { jv pr; if (js_get(J, jv_obj(nt), J->a_prototype, &pr)) return 1; if (jv_isobj(pr)) p->proto = jv_obj(pr); }
    jv res, rej; if (resolving_pair(J, p, &res, &rej)) return 1;
    jv args[2] = { res, rej }, r;
    if (js_call(J, argv[0], JV_UNDEF, 2, args, &r)) {
        if (J->halted) return 1;
        jv x = J->exc; J->exc = JV_UNDEF; js_push(J, x); if (js_call(J, rej, JV_UNDEF, 1, &x, &r)) return 1;
    }
    *ret = jv_fromobj(p); return 0;
}
static int then_impl(JS *J, jv self, jv onf, jv onr, jv *ret) {
    jobj *p; if (this_promise(J, self, &p)) return 1;
    jobj *q = js_promise_new(J); if (!q) return OOMR(); PUSHO(q);
    q->proto = p->proto;
    react(J, p, onf, onr, jv_fromobj(q));
    *ret = jv_fromobj(q); return 0;
}
NATIVE(promise_then) { return then_impl(J, self, ARG(0), ARG(1), ret); }
static int invoke_then(JS *J, jv self, jv onf, jv onr, jv *ret) {
    jv then; if (get_method(J, self, J->a_then, &then)) return 1;
    jv a[2] = { onf, onr }; return js_call(J, then, self, 2, a, ret);
}
NATIVE(promise_catch) { return invoke_then(J, self, JV_UNDEF, ARG(0), ret); }
NATIVE(finally_restore) {
    (void)self; (void)argc; (void)argv;
    jobj *d = DATA(); jv v, rej; js_get_index(J, d, 1, &v); js_get_index(J, d, 2, &rej);
    if (js_to_boolean(rej)) { J->exc = v; return 1; }
    *ret = v; return 0;
}
static int finally_common(JS *J, jv v, int rejected, jv *ret) {
    jobj *d = DATA(); jv cb; js_get_index(J, d, 0, &cb);
    jv r; if (js_call(J, cb, JV_UNDEF, 0, 0, &r)) return 1;
    js_push(J, r);
    jobj *p = js_promise_of(J, r); if (!p) return OOMR(); PUSHO(p);
    jv dd[3] = { cb, v, jv_bool(rejected) };
    jobj *a = js_array_of(J, 3, dd); if (!a) return OOMR(); PUSHO(a);
    jobj *f = js_native_data(J, "", finally_restore, 0, jv_fromobj(a)); if (!f) return OOMR(); PUSHO(f);
    return then_impl(J, jv_fromobj(p), jv_fromobj(f), JV_UNDEF, ret);
}
NATIVE(finally_fulfil) { (void)self; return finally_common(J, ARG(0), 0, ret); }
NATIVE(finally_reject) { (void)self; return finally_common(J, ARG(0), 1, ret); }
NATIVE(promise_finally) {
    jv cb = ARG(0);
    if (!callable(cb)) return invoke_then(J, self, cb, cb, ret);
    jv d[1] = { cb };
    jobj *a = js_array_of(J, 1, d); if (!a) return OOMR(); PUSHO(a);
    jobj *f = js_native_data(J, "", finally_fulfil, 1, jv_fromobj(a)); if (!f) return OOMR(); PUSHO(f);
    jobj *g = js_native_data(J, "", finally_reject, 1, jv_fromobj(a)); if (!g) return OOMR(); PUSHO(g);
    return invoke_then(J, self, jv_fromobj(f), jv_fromobj(g), ret);
}
NATIVE(promise_resolve) { (void)self; jobj *p = js_promise_of(J, ARG(0)); if (!p) return OOMR(); *ret = jv_fromobj(p); return 0; }
NATIVE(promise_reject) { (void)self; jobj *p = js_promise_new(J); if (!p) return OOMR(); PUSHO(p); js_promise_settle(J, p, 1, ARG(0)); *ret = jv_fromobj(p); return 0; }
enum { AG_ALL, AG_SETTLED, AG_ANY, AG_RACE };
static int ag_finish(JS *J, jobj *st) {
    jv res, tgt, kind; js_get_index(J, st, 0, &res); js_get_index(J, st, 2, &tgt); js_get_index(J, st, 3, &kind);
    if ((int)jv_dbl(kind) == AG_ANY) {
        js_throw(J, -1, "All promises were rejected");
        jv e = J->exc; J->exc = JV_UNDEF; js_push(J, e);
        js_define_cstr(J, jv_obj(e), "errors", res, PF_DONTENUM);
        js_define_cstr(J, jv_obj(e), "name", jv_fromstr(atom(J, "AggregateError")), PF_DONTENUM);
        jv ag, pr; if (!js_get(J, J->global, atom(J, "AggregateError"), &ag) && jv_isobj(ag) && !js_get(J, jv_obj(ag), J->a_prototype, &pr) && jv_isobj(pr)) jv_obj(e)->proto = jv_obj(pr);
        js_promise_settle(J, jv_obj(tgt), 1, e);
    } else js_promise_settle(J, jv_obj(tgt), 0, res);
    return 0;
}
static int ag_element(JS *J, int rejected, jv v) {
    jobj *d = DATA(); jv sv, idx, done; js_get_index(J, d, 0, &sv); js_get_index(J, d, 1, &idx); js_get_index(J, d, 2, &done);
    if (js_to_boolean(done)) return 0;
    js_put_index(J, d, 2, JV_TRUE);
    jobj *st = jv_obj(sv); jv res, left, kind; js_get_index(J, st, 0, &res); js_get_index(J, st, 1, &left); js_get_index(J, st, 3, &kind);
    if ((int)jv_dbl(kind) == AG_SETTLED) {
        jobj *o = obj_new(J, J->objproto, C_OBJECT); if (!o) return OOMR(); PUSHO(o);
        def_val(J, o, "status", jv_fromstr(atom(J, rejected ? "rejected" : "fulfilled")), 0);
        def_val(J, o, rejected ? "reason" : "value", v, 0);
        v = jv_fromobj(o);
    }
    if (js_put_index(J, jv_obj(res), (uint32_t)jv_dbl(idx), v)) return 1;
    double n = jv_dbl(left) - 1; js_put_index(J, st, 1, jv_num(n));
    return n == 0 ? ag_finish(J, st) : 0;
}
NATIVE(ag_fulfil) { (void)self; *ret = JV_UNDEF; return ag_element(J, 0, ARG(0)); }
NATIVE(ag_reject) { (void)self; *ret = JV_UNDEF; return ag_element(J, 1, ARG(0)); }
typedef struct { jobj *st, *target; uint32_t i; int kind; } agctx;
static int ag_each(JS *J, void *ud, jv v) {
    agctx *c = ud;
    jobj *p = js_promise_of(J, v); if (!p) return OOMR(); PUSHO(p);
    jv res, rej;
    if (c->kind == AG_RACE) {
        if (resolving_pair(J, c->target, &res, &rej)) return 1;
    } else {
        jv d[3] = { jv_fromobj(c->st), jv_num(c->i), JV_FALSE };
        jobj *a = js_array_of(J, 3, d); if (!a) return OOMR(); PUSHO(a);
        jobj *f = 0, *g = 0;
        if (c->kind != AG_ANY) { f = js_native_data(J, "", ag_fulfil, 1, jv_fromobj(a)); if (!f) return OOMR(); PUSHO(f); }
        if (c->kind != AG_ALL) { g = js_native_data(J, "", ag_reject, 1, jv_fromobj(a)); if (!g) return OOMR(); PUSHO(g); }
        jv tr, tj; if (resolving_pair(J, c->target, &tr, &tj)) return 1;
        res = f ? jv_fromobj(f) : tr; rej = g ? jv_fromobj(g) : tj;
        jv left; js_get_index(J, c->st, 1, &left); js_put_index(J, c->st, 1, jv_num(jv_dbl(left) + 1));
        jv rs; js_get_index(J, c->st, 0, &rs); js_put_index(J, jv_obj(rs), c->i, JV_UNDEF);
        c->i++;
    }
    jv r; return invoke_then(J, jv_fromobj(p), res, rej, &r);
}
static int aggregate(JS *J, int kind, jv src, jv *ret) {
    jobj *target = js_promise_new(J); if (!target) return OOMR(); PUSHO(target);
    jobj *results = js_array_new(J, 0); if (!results) return OOMR(); PUSHO(results);
    jv d[4] = { jv_fromobj(results), jv_num(1), jv_fromobj(target), jv_num(kind) };
    jobj *st = js_array_of(J, 4, d); if (!st) return OOMR(); PUSHO(st);
    agctx c = { st, target, 0, kind };
    if (js_iterate(J, src, ag_each, &c)) {
        if (J->halted) return 1;
        jv x = J->exc; J->exc = JV_UNDEF; js_push(J, x); js_promise_settle(J, target, 1, x);
    } else if (kind != AG_RACE) {
        jv left; js_get_index(J, st, 1, &left); js_put_index(J, st, 1, jv_num(jv_dbl(left) - 1));
        if (jv_dbl(left) - 1 == 0 && ag_finish(J, st)) return 1;
    }
    *ret = jv_fromobj(target); return 0;
}
NATIVE(promise_all) { (void)self; return aggregate(J, AG_ALL, ARG(0), ret); }
NATIVE(promise_allSettled) { (void)self; return aggregate(J, AG_SETTLED, ARG(0), ret); }
NATIVE(promise_any) { (void)self; return aggregate(J, AG_ANY, ARG(0), ret); }
NATIVE(promise_race) { (void)self; return aggregate(J, AG_RACE, ARG(0), ret); }
NATIVE(queue_microtask) { (void)self; *ret = JV_UNDEF; if (!callable(ARG(0))) return js_throw(J, 4, "queueMicrotask needs a function"); js_enqueue_job(J, argv[0], JV_UNDEF); return 0; }

typedef struct { uint32_t *h; uint32_t cap, used, live; } mtab;
typedef struct { uint32_t len; uint8_t d[]; } abuf;
void js_es6_free(JS *J, jobj *o) {
    if (o->cls == C_BUFFER && o->hdata) { uint32_t n = ((abuf *)o->hdata)->len; J->heap_bytes -= n; mem_track(MEM_JS, -(ptrdiff_t)n); free(o->hdata); }
    else if (o->cls == C_BUFFER) ;
    else if (o->hdata) { mtab *t = o->hdata; free(t->h); free(t); }
    o->hdata = 0;
}
static uint32_t jv_hash(jv k) {
    if (jv_isstr(k)) { jstr *s = jv_str(k); uint32_t h = 2166136261u; for (uint32_t i = 0; i < s->len; i++) { h ^= s->s[i]; h *= 16777619u; } return h; }
    return (uint32_t)((k ^ (k >> 32)) * 2654435761u);
}
static int same_zero(jv a, jv b) {
    if (a == b) return 1;
    if (jv_isstr(a) && jv_isstr(b)) return js_strict_equals(a, b);
    return 0;
}
static jv norm_key(jv k) { return jv_isnum(k) && jv_dbl(k) == 0 ? jv_num(0) : k; }
static long map_find(const jobj *o, jv k) {
    const mtab *t = o->hdata; if (!t || !t->cap) return -1;
    for (uint32_t i = jv_hash(k) & (t->cap - 1); t->h[i]; i = (i + 1) & (t->cap - 1)) { uint32_t e = t->h[i] - 1; if (e < o->ecount && same_zero(o->el[e], k)) return (long)e; }
    return -1;
}
static void map_index(mtab *t, const jobj *o, uint32_t e) {
    uint32_t i = jv_hash(o->el[e]) & (t->cap - 1); while (t->h[i]) i = (i + 1) & (t->cap - 1);
    t->h[i] = e + 1; t->used++;
}
static int map_rehash(JS *J, jobj *o, int compact) {
    mtab *t = o->hdata;
    if (compact) { uint32_t w = 0; for (uint32_t r = 0; r < o->ecount; r += 2) if (o->el[r] != JV_HOLE) { o->el[w] = o->el[r]; o->el[w + 1] = o->el[r + 1]; w += 2; } o->ecount = w; }
    uint32_t cap = 16; while (cap < (t->live + 1) * 4) cap *= 2;
    uint32_t *h = calloc(cap, 4); if (!h) return OOMR();
    free(t->h); t->h = h; t->cap = cap; t->used = 0;
    for (uint32_t e = 0; e < o->ecount; e += 2) if (o->el[e] != JV_HOLE) map_index(t, o, e);
    return 0;
}
static int map_set(JS *J, jobj *o, jv k, jv v) {
    k = norm_key(k);
    long at = map_find(o, k);
    if (at >= 0) { o->el[at + 1] = v; return 0; }
    mtab *t = o->hdata;
    if (!t) { t = calloc(1, sizeof *t); if (!t) return OOMR(); o->hdata = t; }
    if ((t->used + 1) * 2 > t->cap && map_rehash(J, o, o->ecount / 2 > t->live * 4 + 64)) return 1;
    uint32_t e = o->ecount;
    if (el_set(J, o, e, k) || el_set(J, o, e + 1, v)) return 1;
    t->live++; map_index(t, o, e);
    return 0;
}
static int map_delete(jobj *o, jv k) {
    long at = map_find(o, norm_key(k)); if (at < 0) return 0;
    o->el[at] = o->el[at + 1] = JV_HOLE; ((mtab *)o->hdata)->live--; return 1;
}
static int this_coll(JS *J, jv self, int cls, jobj **o) {
    if (!jv_isobj(self) || jv_obj(self)->cls != cls) return js_throw(J, 4, "Method called on incompatible receiver");
    *o = jv_obj(self); return 0;
}
typedef struct { jobj *o; jv adder; int pairs; } collctx;
static int coll_fill(JS *J, void *ud, jv v) {
    collctx *c = ud; jv args[2] = { v, JV_UNDEF }, r; int n = 1;
    if (c->pairs) {
        if (!jv_isobj(v)) return js_throw(J, 4, "Iterator value is not an entry object");
        if (js_get_index(J, jv_obj(v), 0, &args[0]) || js_get_index(J, jv_obj(v), 1, &args[1])) return 1;
        n = 2;
    }
    js_push(J, args[0]); js_push(J, args[1]);
    return js_call(J, c->adder, jv_fromobj(c->o), n, args, &r);
}
static int coll_new(JS *J, int cls, const char *name, jv src, jv *ret) {
    if (!J->constructing) return js_throw(J, 4, "Constructor %s requires 'new'", name);
    jv nt = J->new_target, pr = JV_UNDEF;
    if (jv_isobj(nt) && js_get(J, jv_obj(nt), J->a_prototype, &pr)) return 1;
    jobj *o = obj_new(J, jv_isobj(pr) ? jv_obj(pr) : J->objproto, (uint8_t)cls); if (!o) return OOMR(); PUSHO(o);
    if (JV_TAGOF(src) != JT_UNDEF && JV_TAGOF(src) != JT_NULL) {
        collctx c = { o, JV_UNDEF, cls == C_MAP || cls == C_WEAKMAP };
        if (js_get(J, o, atom(J, c.pairs ? "set" : "add"), &c.adder)) return 1;
        js_push(J, c.adder);
        if (js_iterate(J, src, coll_fill, &c)) return 1;
    }
    *ret = jv_fromobj(o); return 0;
}
NATIVE(map_ctor) { (void)self; return coll_new(J, C_MAP, "Map", ARG(0), ret); }
NATIVE(set_ctor) { (void)self; return coll_new(J, C_SET, "Set", ARG(0), ret); }
NATIVE(weakmap_ctor) { (void)self; return coll_new(J, C_WEAKMAP, "WeakMap", ARG(0), ret); }
NATIVE(weakset_ctor) { (void)self; return coll_new(J, C_WEAKSET, "WeakSet", ARG(0), ret); }
#define COLL(nm, cls, body) NATIVE(nm) { jobj *o; (void)argc; (void)argv; if (this_coll(J, self, cls, &o)) return 1; body }
COLL(map_get, C_MAP, long at = map_find(o, norm_key(ARG(0))); *ret = at >= 0 ? o->el[at + 1] : JV_UNDEF; return 0;)
COLL(map_setm, C_MAP, if (map_set(J, o, ARG(0), ARG(1))) return 1; *ret = self; return 0;)
COLL(map_has, C_MAP, *ret = jv_bool(map_find(o, norm_key(ARG(0))) >= 0); return 0;)
COLL(map_del, C_MAP, *ret = jv_bool(map_delete(o, ARG(0))); return 0;)
COLL(wm_get, C_WEAKMAP, long at = map_find(o, ARG(0)); *ret = at >= 0 ? o->el[at + 1] : JV_UNDEF; return 0;)
COLL(wm_set, C_WEAKMAP, if (!jv_isobj(ARG(0)) && !jv_issym(ARG(0))) return js_throw(J, 4, "Invalid value used as weak map key"); if (map_set(J, o, ARG(0), ARG(1))) return 1; *ret = self; return 0;)
COLL(wm_has, C_WEAKMAP, *ret = jv_bool(map_find(o, ARG(0)) >= 0); return 0;)
COLL(wm_del, C_WEAKMAP, *ret = jv_bool(map_delete(o, ARG(0))); return 0;)
COLL(set_add, C_SET, if (map_set(J, o, ARG(0), norm_key(ARG(0)))) return 1; *ret = self; return 0;)
COLL(set_has, C_SET, *ret = jv_bool(map_find(o, norm_key(ARG(0))) >= 0); return 0;)
COLL(set_del, C_SET, *ret = jv_bool(map_delete(o, ARG(0))); return 0;)
COLL(ws_add, C_WEAKSET, if (!jv_isobj(ARG(0)) && !jv_issym(ARG(0))) return js_throw(J, 4, "Invalid value used in weak set"); if (map_set(J, o, ARG(0), ARG(0))) return 1; *ret = self; return 0;)
COLL(ws_has, C_WEAKSET, *ret = jv_bool(map_find(o, ARG(0)) >= 0); return 0;)
COLL(ws_del, C_WEAKSET, *ret = jv_bool(map_delete(o, ARG(0))); return 0;)
static int coll_clear(jobj *o) { mtab *t = o->hdata; o->ecount = 0; if (t) { if (t->h) memset(t->h, 0, (size_t)t->cap * 4); t->used = t->live = 0; } return 0; }
COLL(map_clear, C_MAP, coll_clear(o); *ret = JV_UNDEF; return 0;)
COLL(set_clear, C_SET, coll_clear(o); *ret = JV_UNDEF; return 0;)
COLL(map_size, C_MAP, mtab *t = o->hdata; *ret = jv_num(t ? t->live : 0); return 0;)
COLL(set_size, C_SET, mtab *t = o->hdata; *ret = jv_num(t ? t->live : 0); return 0;)
static int coll_foreach(JS *J, jv self, int cls, int argc, jv *argv, jv *ret) {
    jobj *o; if (this_coll(J, self, cls, &o)) return 1;
    if (!callable(ARG(0))) return js_throw(J, 4, "callback is not a function");
    for (uint32_t i = 0; i < o->ecount; i += 2) {
        if (o->el[i] == JV_HOLE) continue;
        jv a[3] = { o->el[i + 1], o->el[i], self }, r;
        if (js_call(J, argv[0], ARG(1), 3, a, &r)) return 1;
    }
    *ret = JV_UNDEF; return 0;
}
NATIVE(map_forEach) { return coll_foreach(J, self, C_MAP, argc, argv, ret); }
NATIVE(set_forEach) { return coll_foreach(J, self, C_SET, argc, argv, ret); }
static int coll_iter(JS *J, jv self, int cls, int kind, jv *ret) {
    jobj *o; if (this_coll(J, self, cls, &o)) return 1;
    jstr *k = atom(J, cls == C_MAP ? "*mapiter*" : "*setiter*");
    prop *p = js_find_own(J->keep, k);
    return make_iter(J, jv_obj(p->val), self, kind, ret);
}
NATIVE(colliter_next) {
    (void)argc; (void)argv;
    if (!jv_isobj(self) || jv_obj(self)->cls != C_ITERATOR || jv_obj(self)->ecount < 3) return js_throw(J, 4, "next method called on incompatible receiver");
    jobj *it = jv_obj(self), *r; uint32_t i = (uint32_t)jv_dbl(it->el[1]); int kind = el_num(it, 2);
    jobj *o = jv_isobj(it->el[0]) ? jv_obj(it->el[0]) : 0;
    while (o && i < o->ecount && o->el[i] == JV_HOLE) i += 2;
    if (!o || i >= o->ecount) { it->el[0] = JV_UNDEF; r = js_iter_result(J, JV_UNDEF, 1); if (!r) return OOMR(); *ret = jv_fromobj(r); return 0; }
    it->el[1] = jv_num(i + 2);
    jv v = kind == 1 ? o->el[i] : o->el[i + 1];
    if (kind == 2) { jv pair[2] = { o->el[i], o->el[i + 1] }; jobj *a = js_array_of(J, 2, pair); if (!a) return OOMR(); v = jv_fromobj(a); }
    r = js_iter_result(J, v, 0); if (!r) return OOMR(); *ret = jv_fromobj(r); return 0;
}
NATIVE(map_entries) { (void)argc; (void)argv; return coll_iter(J, self, C_MAP, 2, ret); }
NATIVE(map_keys) { (void)argc; (void)argv; return coll_iter(J, self, C_MAP, 1, ret); }
NATIVE(map_values) { (void)argc; (void)argv; return coll_iter(J, self, C_MAP, 0, ret); }
NATIVE(set_values) { (void)argc; (void)argv; return coll_iter(J, self, C_SET, 1, ret); }
NATIVE(set_entries) { (void)argc; (void)argv; return coll_iter(J, self, C_SET, 2, ret); }
NATIVE(weakref_ctor) {
    (void)self; if (!J->constructing || !jv_isobj(ARG(0))) return js_throw(J, 4, "WeakRef: target must be an object");
    jv pr = JV_UNDEF; if (js_get(J, jv_obj(J->new_target), J->a_prototype, &pr)) return 1;
    jobj *o = obj_new(J, jv_isobj(pr) ? jv_obj(pr) : J->objproto, C_OBJECT); if (!o) return OOMR();
    o->prim = argv[0]; *ret = jv_fromobj(o); return 0;
}
NATIVE(weakref_deref) { (void)J; (void)argc; (void)argv; *ret = jv_isobj(self) ? jv_obj(self)->prim : JV_UNDEF; return 0; }
NATIVE(registry_ctor) {
    (void)self; (void)argc; (void)argv; if (!J->constructing) return js_throw(J, 4, "requires new");
    jv pr = JV_UNDEF; if (js_get(J, jv_obj(J->new_target), J->a_prototype, &pr)) return 1;
    jobj *o = obj_new(J, jv_isobj(pr) ? jv_obj(pr) : J->objproto, C_OBJECT); if (!o) return OOMR(); *ret = jv_fromobj(o); return 0;
}
NATIVE(noop) { UNUSED(); *ret = JV_UNDEF; return 0; }

static int len_of(JS *J, jobj *o, uint32_t *len) {
    if (o->cls == C_ARRAY) { *len = o->alen; }
    else { jv l; double d; if (js_get(J, o, J->a_length, &l) || js_to_number(J, l, &d)) return 1; *len = d > 0 ? (uint32_t)(d > 4294967295.0 ? 4294967295.0 : d) : 0; }
    if (*len > (1u << 24)) return js_throw(J, 1, "Invalid array length");
    return 0;
}
static int rel_index(JS *J, jv v, uint32_t len, double dflt, uint32_t *out) {
    double d = dflt; if (JV_TAGOF(v) != JT_UNDEF && js_to_number(J, v, &d)) return 1;
    d = d != d ? 0 : trunc(d); if (d < 0) d += len; if (d < 0) d = 0; if (d > len) d = len;
    *out = (uint32_t)d; return 0;
}
typedef struct { jobj *a; uint32_t n; jv fn, thisv; } collect_t;
static int collect_cb(JS *J, void *ud, jv v) {
    collect_t *c = ud; jv r = v;
    if (callable(c->fn)) { jv a[2] = { v, jv_num(c->n) }; if (js_call(J, c->fn, c->thisv, 2, a, &r)) return 1; js_push(J, r); }
    return js_put_index(J, c->a, c->n++, r);
}
static int new_like(JS *J, jv self, jobj **out) {
    if (callable(self) && jv_obj(self) != J->ctor_array && jv_obj(self)->ext) { jv r; if (js_construct(J, self, 0, 0, &r)) return 1; *out = jv_obj(r); return 0; }
    *out = js_array_new(J, 0); return *out ? 0 : OOMR();
}
NATIVE(array_from) {
    jv src = ARG(0);
    if (JV_TAGOF(src) == JT_UNDEF || JV_TAGOF(src) == JT_NULL) return js_throw(J, 4, "Array.from requires an array-like or iterable object");
    if (JV_TAGOF(ARG(1)) != JT_UNDEF && !callable(ARG(1))) return js_throw(J, 4, "Array.from: mapper is not a function");
    collect_t c = { 0, 0, ARG(1), ARG(2) };
    if (new_like(J, self, &c.a)) return 1;
    PUSHO(c.a);
    jv m; if (get_method(J, src, J->sym_iterator, &m)) return 1;
    if (callable(m)) { if (js_iterate(J, src, collect_cb, &c)) return 1; }
    else {
        jobj *o; if (js_to_object(J, src, &o)) return 1; PUSHO(o);
        uint32_t len; if (len_of(J, o, &len)) return 1;
        for (uint32_t i = 0; i < len; i++) { jv *b = J->sp; jv v; if (js_get_index(J, o, i, &v)) return 1; js_push(J, v); if (collect_cb(J, &c, v)) return 1; J->sp = b; js_gc_safepoint(J); }
    }
    if (js_put(J, c.a, J->a_length, jv_num(c.n))) return 1;
    *ret = jv_fromobj(c.a); return 0;
}
NATIVE(array_of_fn) {
    jobj *a; if (new_like(J, self, &a)) return 1; PUSHO(a);
    for (int i = 0; i < argc; i++) if (js_put_index(J, a, (uint32_t)i, argv[i])) return 1;
    if (js_put(J, a, J->a_length, jv_num(argc))) return 1;
    *ret = jv_fromobj(a); return 0;
}
static int find_impl(JS *J, jv self, int argc, jv *argv, jv *ret, int last, int index) {
    jobj *o; if (js_to_object(J, self, &o)) return 1; PUSHO(o);
    uint32_t len; if (len_of(J, o, &len)) return 1;
    if (!callable(ARG(0))) return js_throw(J, 4, "predicate is not a function");
    for (uint32_t k = 0; k < len; k++) {
        uint32_t i = last ? len - 1 - k : k; jv *b = J->sp;
        jv v, r; if (js_get_index(J, o, i, &v)) return 1; js_push(J, v);
        jv a[3] = { v, jv_num(i), jv_fromobj(o) };
        if (js_call(J, argv[0], ARG(1), 3, a, &r)) return 1;
        if (js_to_boolean(r)) { *ret = index ? jv_num(i) : v; return 0; }
        J->sp = b; js_gc_safepoint(J);
    }
    *ret = index ? jv_num(-1) : JV_UNDEF; return 0;
}
NATIVE(array_find) { return find_impl(J, self, argc, argv, ret, 0, 0); }
NATIVE(array_findIndex) { return find_impl(J, self, argc, argv, ret, 0, 1); }
NATIVE(array_findLast) { return find_impl(J, self, argc, argv, ret, 1, 0); }
NATIVE(array_findLastIndex) { return find_impl(J, self, argc, argv, ret, 1, 1); }
NATIVE(array_includes) {
    jobj *o; if (js_to_object(J, self, &o)) return 1; PUSHO(o);
    uint32_t len, i; if (len_of(J, o, &len)) return 1;
    *ret = JV_FALSE; if (!len) return 0;
    if (rel_index(J, ARG(1), len, 0, &i)) return 1;
    for (; i < len; i++) { jv v; if (js_get_index(J, o, i, &v)) return 1; if (same_zero(v, ARG(0)) || (jv_isnum(v) && jv_isnum(ARG(0)) && jv_dbl(v) == jv_dbl(ARG(0))) || (jv_isnum(v) && jv_isnum(ARG(0)) && jv_dbl(v) != jv_dbl(v) && jv_dbl(ARG(0)) != jv_dbl(ARG(0)))) { *ret = JV_TRUE; break; } }
    return 0;
}
NATIVE(array_fill) {
    jobj *o; if (js_to_object(J, self, &o)) return 1; PUSHO(o);
    uint32_t len, i, e; if (len_of(J, o, &len) || rel_index(J, ARG(1), len, 0, &i) || rel_index(J, ARG(2), len, len, &e)) return 1;
    for (; i < e; i++) if (js_put_index(J, o, i, ARG(0))) return 1;
    *ret = jv_fromobj(o); return 0;
}
NATIVE(array_copyWithin) {
    jobj *o; if (js_to_object(J, self, &o)) return 1; PUSHO(o);
    uint32_t len, to, from, e; if (len_of(J, o, &len) || rel_index(J, ARG(0), len, 0, &to) || rel_index(J, ARG(1), len, 0, &from) || rel_index(J, ARG(2), len, len, &e)) return 1;
    uint32_t n = e > from ? e - from : 0; if (n > len - to) n = len - to;
    int back = from < to && to < from + n;
    for (uint32_t k = 0; k < n; k++) {
        uint32_t s = back ? from + n - 1 - k : from + k, d = back ? to + n - 1 - k : to + k;
        jv v; int h = js_elem(J, o, s, &v); if (h < 0) return 1;
        if (h) { if (js_put_index(J, o, d, v)) return 1; }
        else { int ok; if (js_delete(J, o, js_str_from_index(J, d), &ok)) return 1; }
    }
    *ret = jv_fromobj(o); return 0;
}
static int flatten(JS *J, jobj *out, uint32_t *n, jobj *src, double depth, jv fn, jv thisv, int level) {
    uint32_t len; if (len_of(J, src, &len)) return 1;
    for (uint32_t i = 0; i < len; i++) {
        jv *b = J->sp; jv v; int h = js_elem(J, src, i, &v); if (h < 0) return 1; if (!h) continue; js_push(J, v);
        if (callable(fn)) { jv a[3] = { v, jv_num(i), jv_fromobj(src) }; if (js_call(J, fn, thisv, 3, a, &v)) return 1; js_push(J, v); }
        if (depth >= 1 && jv_isobj(v) && jv_obj(v)->cls == C_ARRAY) { if (level > 200) return js_throw(J, 1, "Maximum call stack size exceeded"); if (flatten(J, out, n, jv_obj(v), depth - 1, JV_UNDEF, JV_UNDEF, level + 1)) return 1; }
        else if (js_put_index(J, out, (*n)++, v)) return 1;
        J->sp = b;
    }
    return 0;
}
NATIVE(array_flat) {
    jobj *o; if (js_to_object(J, self, &o)) return 1; PUSHO(o);
    double d = 1; if (JV_TAGOF(ARG(0)) != JT_UNDEF && js_to_number(J, ARG(0), &d)) return 1;
    jobj *out = js_array_new(J, 0); if (!out) return OOMR(); PUSHO(out);
    uint32_t n = 0; if (flatten(J, out, &n, o, d, JV_UNDEF, JV_UNDEF, 0)) return 1;
    *ret = jv_fromobj(out); return 0;
}
NATIVE(array_flatMap) {
    jobj *o; if (js_to_object(J, self, &o)) return 1; PUSHO(o);
    if (!callable(ARG(0))) return js_throw(J, 4, "flatMap: mapper is not a function");
    jobj *out = js_array_new(J, 0); if (!out) return OOMR(); PUSHO(out);
    uint32_t n = 0; if (flatten(J, out, &n, o, 1, argv[0], ARG(1), 0)) return 1;
    *ret = jv_fromobj(out); return 0;
}
NATIVE(array_at) {
    jobj *o; if (js_to_object(J, self, &o)) return 1; PUSHO(o);
    uint32_t len; double d; if (len_of(J, o, &len) || js_to_number(J, ARG(0), &d)) return 1;
    d = d != d ? 0 : trunc(d); if (d < 0) d += len;
    *ret = JV_UNDEF; if (d >= 0 && d < len) return js_get_index(J, o, (uint32_t)d, ret);
    return 0;
}
static int array_copy(JS *J, jv self, jobj **out) {
    jobj *o; if (js_to_object(J, self, &o)) return 1; PUSHO(o);
    uint32_t len; if (len_of(J, o, &len)) return 1;
    jobj *a = js_array_new(J, 0); if (!a) return OOMR(); PUSHO(a);
    for (uint32_t i = 0; i < len; i++) { jv v; if (js_get_index(J, o, i, &v) || js_put_index(J, a, i, v)) return 1; }
    *out = a; return 0;
}
static int copy_then(JS *J, jv self, const char *method, int argc, jv *argv, jv *ret) {
    jobj *a; if (array_copy(J, self, &a)) return 1;
    jv f, r; if (js_get(J, a, atom(J, method), &f) || js_call(J, f, jv_fromobj(a), argc, argv, &r)) return 1;
    *ret = jv_fromobj(a); return 0;
}
NATIVE(array_toSorted) { return copy_then(J, self, "sort", argc, argv, ret); }
NATIVE(array_toReversed) { return copy_then(J, self, "reverse", argc, argv, ret); }
NATIVE(array_toSpliced) { return copy_then(J, self, "splice", argc, argv, ret); }
NATIVE(array_with) {
    jobj *a; if (array_copy(J, self, &a)) return 1;
    double d; if (js_to_number(J, ARG(0), &d)) return 1; d = d != d ? 0 : trunc(d); if (d < 0) d += a->alen;
    if (d < 0 || d >= a->alen) return js_throw(J, 1, "Invalid index");
    if (js_put_index(J, a, (uint32_t)d, ARG(1))) return 1;
    *ret = jv_fromobj(a); return 0;
}
NATIVE(array_isArray) {
    (void)self; jv v = ARG(0);
    while (jv_isobj(v) && jv_obj(v)->ext == 3 && jv_obj(v)->ecount) v = jv_obj(v)->el[0];
    *ret = jv_bool(jv_isobj(v) && jv_obj(v)->cls == C_ARRAY); return 0;
}

jobj *js_own_keys(JS *J, jobj *o, int which);
static int proxy_keys(JS *J, jobj *o, jobj **out);
jobj *js_own_keys(JS *J, jobj *o, int which) {
    if (o->ext == 3 && o->ecount >= 2) { jobj *k; return proxy_keys(J, o, &k) ? 0 : k; }
    jobj *r = js_string_keys(J, o, !which); if (!r) return 0;
    jv *b = J->sp; PUSHO(r);
    uint32_t n = r->alen;
    for (uint32_t i = 0; i < o->np; i++) if ((o->props[i].key->h.flags & (SF_SYMBOL | SF_PRIVATE)) == SF_SYMBOL && (!which || !(o->props[i].flags & PF_DONTENUM))) js_put_index(J, r, n++, jv_fromsym(o->props[i].key));
    J->sp = b; return r;
}
static int call_global(JS *J, const char *obj, const char *method, int argc, jv *argv, jv *ret) {
    jv o = global_get(J, obj), f;
    if (!jv_isobj(o) || js_get(J, jv_obj(o), atom(J, method), &f)) return 1;
    return js_call(J, f, o, argc, argv, ret);
}
static int obj_arg(JS *J, jv v, jobj **o) { if (!jv_isobj(v)) return js_throw(J, 4, "Argument is not an object"); *o = jv_obj(v); return 0; }
NATIVE(object_assign) {
    (void)self; jobj *to; if (js_to_object(J, ARG(0), &to)) return 1; PUSHO(to);
    for (int a = 1; a < argc; a++) {
        if (JV_TAGOF(argv[a]) == JT_UNDEF || JV_TAGOF(argv[a]) == JT_NULL) continue;
        jobj *from; if (js_to_object(J, argv[a], &from)) return 1; PUSHO(from);
        jobj *keys = js_own_keys(J, from, 1); if (!keys) return 1; PUSHO(keys);
        for (uint32_t i = 0; i < keys->alen; i++) {
            jv kv, v; js_get_index(J, keys, i, &kv);
            if (js_get(J, from, jv_str(kv), &v)) return 1;
            js_push(J, v);
            if (js_put(J, to, jv_str(kv), v)) return 1;
            J->sp--;
        }
        J->sp -= 2;
    }
    *ret = jv_fromobj(to); return 0;
}
NATIVE(object_is) {
    (void)J; (void)self; jv a = ARG(0), b = ARG(1);
    if (jv_isnum(a) && jv_isnum(b)) { double x = jv_dbl(a), y = jv_dbl(b); *ret = jv_bool(x != x ? y != y : x == y && !signbit(x) == !signbit(y)); }
    else *ret = jv_bool(js_strict_equals(a, b));
    return 0;
}
static int entries_impl(JS *J, jv v, int pairs, jv *ret) {
    jobj *o; if (js_to_object(J, v, &o)) return 1; PUSHO(o);
    jobj *keys = js_own_keys(J, o, 1); if (!keys) return 1; PUSHO(keys);
    jobj *out = js_array_new(J, 0); if (!out) return OOMR(); PUSHO(out);
    uint32_t n = 0;
    for (uint32_t i = 0; i < keys->alen; i++) {
        jv kv, x; js_get_index(J, keys, i, &kv); if (jv_issym(kv)) continue;
        if (js_get(J, o, jv_str(kv), &x)) return 1;
        jv *b = J->sp; js_push(J, x);
        if (pairs) { jv p[2] = { kv, x }; jobj *a = js_array_of(J, 2, p); if (!a) return OOMR(); x = jv_fromobj(a); js_push(J, x); }
        if (js_put_index(J, out, n++, x)) return 1;
        J->sp = b;
    }
    *ret = jv_fromobj(out); return 0;
}
NATIVE(object_entries) { (void)self; return entries_impl(J, ARG(0), 1, ret); }
NATIVE(object_values) { (void)self; return entries_impl(J, ARG(0), 0, ret); }
static int fromentry(JS *J, void *ud, jv v) {
    jobj *o = ud; if (!jv_isobj(v)) return js_throw(J, 4, "Iterator value is not an entry object");
    jv k, x; if (js_get_index(J, jv_obj(v), 0, &k)) return 1; js_push(J, k);
    if (js_get_index(J, jv_obj(v), 1, &x)) return 1; js_push(J, x);
    jstr *key; if (js_to_key(J, k, &key)) return 1;
    return js_define(J, o, key, x, 0);
}
NATIVE(object_fromEntries) {
    (void)self; jobj *o = obj_new(J, J->objproto, C_OBJECT); if (!o) return OOMR(); PUSHO(o);
    if (js_iterate(J, ARG(0), fromentry, o)) return 1;
    *ret = jv_fromobj(o); return 0;
}
static int set_proto(jobj *o, jobj *p) {
    for (jobj *q = p; q; q = q->proto) if (q == o) return 0;
    if ((o->oflags & OF_NOEXT) && o->proto != p) return 0;
    o->proto = p; return 1;
}
NATIVE(object_get_dunder) {
    (void)argc; (void)argv;
    if (jv_isobj(self)) { jobj *o = jv_obj(self); *ret = o->proto ? jv_fromobj(o->proto) : JV_NULL; return 0; }
    jobj *p;
    switch (JV_TAGOF(self)) { case JT_STR: p = J->strproto; break; case JT_NUM: p = J->numproto; break; case JT_BOOL: p = J->boolproto; break; case JT_SYM: p = js_is_big(self) ? J->bigproto : J->symproto; break;
        default: return js_throw(J, 4, "__proto__ of null or undefined"); }
    *ret = jv_fromobj(p); return 0;
}
NATIVE(object_set_dunder) {
    jv p = ARG(0); *ret = JV_UNDEF;
    if (JV_TAGOF(self) == JT_UNDEF || JV_TAGOF(self) == JT_NULL) return js_throw(J, 4, "__proto__ of null or undefined");
    if (jv_isobj(self) && (jv_isobj(p) || JV_TAGOF(p) == JT_NULL) && !set_proto(jv_obj(self), jv_isobj(p) ? jv_obj(p) : 0)) return js_throw(J, 4, "Cyclic __proto__ value");
    return 0;
}
NATIVE(object_setPrototypeOf) {
    (void)self; jv v = ARG(0), p = ARG(1);
    if (JV_TAGOF(v) == JT_UNDEF || JV_TAGOF(v) == JT_NULL || (!jv_isobj(p) && JV_TAGOF(p) != JT_NULL)) return js_throw(J, 4, "Object.setPrototypeOf: invalid argument");
    if (jv_isobj(v) && !set_proto(jv_obj(v), jv_isobj(p) ? jv_obj(p) : 0)) return js_throw(J, 4, "Cyclic __proto__ value");
    *ret = v; return 0;
}
NATIVE(object_getOwnSymbols) {
    (void)self; jobj *o; if (js_to_object(J, ARG(0), &o)) return 1; PUSHO(o);
    jobj *out = js_array_new(J, 0); if (!out) return OOMR(); PUSHO(out);
    uint32_t n = 0;
    for (uint32_t i = 0; i < o->np; i++) if ((o->props[i].key->h.flags & (SF_SYMBOL | SF_PRIVATE)) == SF_SYMBOL) js_put_index(J, out, n++, jv_fromsym(o->props[i].key));
    *ret = jv_fromobj(out); return 0;
}
NATIVE(object_hasOwn) {
    (void)self; jobj *o; jstr *k; if (js_to_object(J, ARG(0), &o)) return 1; PUSHO(o); if (js_to_key(J, ARG(1), &k)) return 1;
    *ret = jv_bool(js_get_own_flags(J, o, k, 0)); return 0;
}
NATIVE(object_getOwnDescriptors) {
    (void)self; jobj *o; if (js_to_object(J, ARG(0), &o)) return 1; PUSHO(o);
    jobj *keys = js_own_keys(J, o, 0); if (!keys) return 1; PUSHO(keys);
    jobj *out = obj_new(J, J->objproto, C_OBJECT); if (!out) return OOMR(); PUSHO(out);
    for (uint32_t i = 0; i < keys->alen; i++) {
        jv kv, d; js_get_index(J, keys, i, &kv);
        jv a[2] = { jv_fromobj(o), kv };
        if (call_global(J, "Object", "getOwnPropertyDescriptor", 2, a, &d)) return 1;
        js_push(J, d);
        if (JV_TAGOF(d) != JT_UNDEF && js_define(J, out, jv_str(kv), d, 0)) return 1;
        J->sp--;
    }
    *ret = jv_fromobj(out); return 0;
}
static int group_impl(JS *J, jv items, jv fn, int map, jv *ret) {
    if (!callable(fn)) return js_throw(J, 4, "groupBy: callback is not a function");
    jobj *list = js_array_new(J, 0); if (!list) return OOMR(); PUSHO(list);
    collect_t c = { list, 0, JV_UNDEF, JV_UNDEF }; if (js_iterate(J, items, collect_cb, &c)) return 1;
    jobj *out;
    if (map) { jv r; if (js_construct(J, global_get(J, "Map"), 0, 0, &r)) return 1; out = jv_obj(r); }
    else out = obj_new(J, 0, C_OBJECT);
    if (!out) return OOMR();
    PUSHO(out);
    for (uint32_t i = 0; i < c.n; i++) {
        jv *b = J->sp; jv v, k; js_get_index(J, list, i, &v); js_push(J, v);
        jv a[2] = { v, jv_num(i) }; if (js_call(J, fn, JV_UNDEF, 2, a, &k)) return 1;
        js_push(J, k);
        jobj *bucket;
        if (map) {
            long at = map_find(out, norm_key(k));
            if (at >= 0) bucket = jv_obj(out->el[at + 1]); else { bucket = js_array_new(J, 0); if (!bucket || map_set(J, out, k, jv_fromobj(bucket))) return 1; }
        } else {
            jstr *key; if (js_to_key(J, k, &key)) return 1;
            prop *p = js_find_own(out, key);
            if (p) bucket = jv_obj(p->val); else { bucket = js_array_new(J, 0); if (!bucket || js_define(J, out, key, jv_fromobj(bucket), 0)) return 1; }
        }
        if (js_put_index(J, bucket, bucket->alen, v)) return 1;
        J->sp = b;
    }
    *ret = jv_fromobj(out); return 0;
}
NATIVE(object_groupBy) { (void)self; return group_impl(J, ARG(0), ARG(1), 0, ret); }
NATIVE(map_groupBy) { (void)self; return group_impl(J, ARG(0), ARG(1), 1, ret); }
NATIVE(object_toString2) {
    jobj *orig = DATA();
    if (jv_isobj(self)) {
        jv t; if (js_get(J, jv_obj(self), J->sym_tostringtag, &t)) return 1;
        if (jv_isstr(t)) {
            jstr *a = js_str_ascii(J, "[object "), *b = js_str_ascii(J, "]");
            jstr *r = a && b ? js_str_concat(J, a, jv_str(t)) : 0; r = r ? js_str_concat(J, r, b) : 0;
            if (!r) return OOMR(); *ret = jv_fromstr(r); return 0;
        }
    }
    if (js_is_big(self)) { *ret = jv_fromstr(atom(J, "[object BigInt]")); return 0; }
    if (jv_issym(self)) { *ret = jv_fromstr(atom(J, "[object Symbol]")); return 0; }
    return js_call(J, jv_fromobj(orig), self, argc, argv, ret);
}

NATIVE(reflect_apply) {
    (void)self; if (!callable(ARG(0))) return js_throw(J, 4, "Reflect.apply: not a function");
    jv a[2] = { ARG(1), ARG(2) };
    jv f, call; if (js_get(J, J->funcproto, atom(J, "apply"), &call)) return 1;
    f = argv[0]; return js_call(J, call, f, 2, a, ret);
}
static int spread_list(JS *J, jv list, int *n, jv **first) {
    jobj *l; if (obj_arg(J, list, &l)) return 1;
    uint32_t len; if (len_of(J, l, &len)) return 1;
    if (len > 48000 || J->sp + len + 8 >= J->stack_end) return js_throw(J, 1, "Too many arguments");
    *first = J->sp;
    for (uint32_t i = 0; i < len; i++) { jv v; if (js_get_index(J, l, i, &v)) return 1; js_push(J, v); }
    *n = (int)len; return 0;
}
NATIVE(reflect_construct) {
    (void)self; jv nt = argc > 2 ? argv[2] : ARG(0);
    if (!callable(ARG(0)) || !callable(nt)) return js_throw(J, 4, "Reflect.construct: not a constructor");
    int n; jv *a; if (spread_list(J, ARG(1), &n, &a)) return 1;
    return js_construct_nt(J, argv[0], nt, n, a, ret);
}
NATIVE(reflect_get) {
    (void)self; jobj *o; jstr *k; if (obj_arg(J, ARG(0), &o) || js_to_key(J, ARG(1), &k)) return 1;
    return js_get_recv(J, o, k, argc > 2 ? argv[2] : argv[0], ret);
}
NATIVE(reflect_set) {
    (void)self; jobj *o; jstr *k; if (obj_arg(J, ARG(0), &o) || js_to_key(J, ARG(1), &k)) return 1;
    if (js_put_ex(J, o, k, ARG(2), 1)) { if (J->halted) return 1; J->exc = JV_UNDEF; *ret = JV_FALSE; return 0; }
    *ret = JV_TRUE; return 0;
}
NATIVE(reflect_has) { (void)self; jobj *o; jstr *k; if (obj_arg(J, ARG(0), &o) || js_to_key(J, ARG(1), &k)) return 1; *ret = jv_bool(js_has(J, o, k)); return 0; }
NATIVE(reflect_delete) { (void)self; jobj *o; jstr *k; int ok = 0; if (obj_arg(J, ARG(0), &o) || js_to_key(J, ARG(1), &k) || js_delete(J, o, k, &ok)) return 1; *ret = jv_bool(ok); return 0; }
NATIVE(reflect_ownKeys) { (void)self; jobj *o; if (obj_arg(J, ARG(0), &o)) return 1; jobj *k = js_own_keys(J, o, 0); if (!k) return 1; *ret = jv_fromobj(k); return 0; }
NATIVE(reflect_getProto) { (void)self; jobj *o; if (obj_arg(J, ARG(0), &o)) return 1; *ret = o->proto ? jv_fromobj(o->proto) : JV_NULL; return 0; }
NATIVE(reflect_setProto) {
    (void)self; jobj *o; jv p = ARG(1); if (obj_arg(J, ARG(0), &o)) return 1;
    if (!jv_isobj(p) && JV_TAGOF(p) != JT_NULL) return js_throw(J, 4, "Object prototype may only be an Object or null");
    *ret = jv_bool(set_proto(o, jv_isobj(p) ? jv_obj(p) : 0)); return 0;
}
NATIVE(reflect_isExtensible) { (void)self; jobj *o; if (obj_arg(J, ARG(0), &o)) return 1; *ret = jv_bool(!(o->oflags & OF_NOEXT)); return 0; }
NATIVE(reflect_preventExtensions) { (void)self; jobj *o; if (obj_arg(J, ARG(0), &o)) return 1; jv r; if (call_global(J, "Object", "preventExtensions", 1, argv, &r)) return 1; *ret = JV_TRUE; return 0; }
NATIVE(reflect_getOwnDesc) { (void)self; jobj *o; if (obj_arg(J, ARG(0), &o)) return 1; return call_global(J, "Object", "getOwnPropertyDescriptor", argc, argv, ret); }
NATIVE(reflect_defineProperty) {
    (void)self; jobj *o; jv r; if (obj_arg(J, ARG(0), &o)) return 1;
    if (call_global(J, "Object", "defineProperty", argc, argv, &r)) { if (J->halted) return 1; J->exc = JV_UNDEF; *ret = JV_FALSE; return 0; }
    *ret = JV_TRUE; return 0;
}

static int trap(JS *J, jobj *p, const char *name, jv *target, jv *handler, jv *fn) {
    *target = p->el[0]; *handler = p->el[1];
    if (!jv_isobj(*handler)) return js_throw(J, 4, "Cannot perform '%s' on a proxy that has been revoked", name);
    return js_get(J, jv_obj(*handler), atom(J, name), fn);
}
static int px_get(JS *J, jobj *o, jstr *key, jv *out) {
    jv t, h, f; if (o->ecount < 2 || trap(J, o, "get", &t, &h, &f)) return -1;
    if (callable(f)) { jv a[3] = { t, jv_fromkey(key), jv_fromobj(o) }; return js_call(J, f, h, 3, a, out) ? -1 : 1; }
    return js_get_recv(J, jv_obj(t), key, jv_fromobj(o), out) ? -1 : 1;
}
static int px_put(JS *J, jobj *o, jstr *key, jv v) {
    jv t, h, f; if (o->ecount < 2 || trap(J, o, "set", &t, &h, &f)) return -1;
    if (callable(f)) {
        jv a[4] = { t, jv_fromkey(key), v, jv_fromobj(o) }, r; if (js_call(J, f, h, 4, a, &r)) return -1;
        if (!js_to_boolean(r) && J->strict) { js_throw(J, 4, "'set' on proxy: trap returned falsish"); return -1; }
        return 1;
    }
    return js_put_ex(J, jv_obj(t), key, v, J->strict) ? -1 : 1;
}
static int px_has(JS *J, jobj *o, jstr *key) {
    jv t, h, f; jv exc = J->exc; if (o->ecount < 2 || trap(J, o, "has", &t, &h, &f)) { J->exc = exc; return 0; }
    if (callable(f)) { jv a[2] = { t, jv_fromkey(key) }, r; if (js_call(J, f, h, 2, a, &r)) { J->exc = exc; return 0; } return js_to_boolean(r); }
    return js_has(J, jv_obj(t), key);
}
static int px_del(JS *J, jobj *o, jstr *key) {
    jv t, h, f; if (o->ecount < 2 || trap(J, o, "deleteProperty", &t, &h, &f)) return -1;
    if (callable(f)) { jv a[2] = { t, jv_fromkey(key) }, r; return js_call(J, f, h, 2, a, &r) ? -1 : 1; }
    int ok; return js_delete(J, jv_obj(t), key, &ok) ? -1 : 1;
}
static const jhost proxy_host = { px_get, px_put, px_has, px_del, 0 };
static int proxy_keys(JS *J, jobj *o, jobj **out) {
    jv t, h, f; if (trap(J, o, "ownKeys", &t, &h, &f)) return 1;
    if (callable(f)) { jv r; if (js_call(J, f, h, 1, &t, &r)) return 1; if (!jv_isobj(r)) return js_throw(J, 4, "ownKeys trap must return an object"); *out = jv_obj(r); return 0; }
    *out = js_own_keys(J, jv_obj(t), 1); return *out ? 0 : 1;
}
static int list_args(JS *J, int argc, jv *argv, jv *out) { jobj *a = js_array_of(J, argc, argv); if (!a) return OOMR(); PUSHO(a); *out = jv_fromobj(a); return 0; }
NATIVE(proxy_fn) {
    jobj *p = jv_obj(J->callee); int construct = J->constructing; jv nt = J->new_target;
    jv t, h, f, list; if (trap(J, p, construct ? "construct" : "apply", &t, &h, &f)) return 1;
    if (!callable(f)) return construct ? js_construct_nt(J, t, nt == jv_fromobj(p) ? t : nt, argc, argv, ret) : js_call(J, t, self, argc, argv, ret);
    if (list_args(J, argc, argv, &list)) return 1;
    if (construct) { jv a[3] = { t, list, nt }; return js_call(J, f, h, 3, a, ret); }
    jv a[3] = { t, self, list }; return js_call(J, f, h, 3, a, ret);
}
static int proxy_make(JS *J, jv target, jv handler, jv *ret) {
    jobj *t, *h; if (obj_arg(J, target, &t) || obj_arg(J, handler, &h)) return 1;
    jobj *p;
    if (callable(target)) { p = js_func_native(J, 0, proxy_fn, 0); if (p) { p->np = 0; p->proto = t->proto; } }
    else p = obj_new(J, t->proto, C_OBJECT);
    if (!p) return OOMR();
    PUSHO(p);
    if (el_set(J, p, 0, target) || el_set(J, p, 1, handler)) return 1;
    p->ext = 3; p->host = &proxy_host;
    *ret = jv_fromobj(p); return 0;
}
NATIVE(proxy_ctor) { (void)self; if (!J->constructing) return js_throw(J, 4, "Constructor Proxy requires 'new'"); return proxy_make(J, ARG(0), ARG(1), ret); }
NATIVE(proxy_revoke) { (void)self; (void)argc; (void)argv; *ret = JV_UNDEF; jobj *p = DATA(); if (p->ecount >= 2) p->el[1] = JV_NULL; return 0; }
NATIVE(proxy_revocable) {
    (void)self; jv p; if (proxy_make(J, ARG(0), ARG(1), &p)) return 1;
    jobj *o = obj_new(J, J->objproto, C_OBJECT); if (!o) return OOMR(); PUSHO(o);
    jobj *r = js_native_data(J, "revoke", proxy_revoke, 0, p); if (!r) return OOMR();
    def_val(J, o, "proxy", p, 0); def_val(J, o, "revoke", jv_fromobj(r), 0);
    *ret = jv_fromobj(o); return 0;
}

static int arg_str(JS *J, jv v, jstr **s) { if (js_to_string(J, v, s)) return 1; js_push(J, jv_fromstr(*s)); return 0; }
static long str_find(const jstr *h, const jstr *n, uint32_t from) {
    if (n->len > h->len) return -1;
    for (uint32_t i = from; i + n->len <= h->len; i++) if (!memcmp(h->s + i, n->s, (size_t)n->len * 2)) return (long)i;
    return -1;
}
static int str_pred(JS *J, jv self, int argc, jv *argv, jv *ret, int mode) {
    jstr *s, *q; if (this_str(J, self, &s)) return 1;
    if (js_is_regexp(ARG(0))) return js_throw(J, 4, "First argument must not be a regular expression");
    if (arg_str(J, ARG(0), &q)) return 1;
    double d = mode == 2 ? s->len : 0; if (JV_TAGOF(ARG(1)) != JT_UNDEF && js_to_number(J, ARG(1), &d)) return 1;
    d = d != d ? 0 : d < 0 ? 0 : d > s->len ? s->len : trunc(d);
    uint32_t p = (uint32_t)d;
    if (mode == 0) *ret = jv_bool(str_find(s, q, p) >= 0);
    else if (mode == 1) *ret = jv_bool(p + q->len <= s->len && !memcmp(s->s + p, q->s, (size_t)q->len * 2));
    else *ret = jv_bool(q->len <= p && !memcmp(s->s + p - q->len, q->s, (size_t)q->len * 2));
    return 0;
}
NATIVE(str_includes) { return str_pred(J, self, argc, argv, ret, 0); }
NATIVE(str_startsWith) { return str_pred(J, self, argc, argv, ret, 1); }
NATIVE(str_endsWith) { return str_pred(J, self, argc, argv, ret, 2); }
static int new_str(JS *J, const uint16_t *s, uint32_t n, jv *ret) { jstr *r = js_str_new(J, s, n); if (!r) return OOMR(); *ret = jv_fromstr(r); return 0; }
NATIVE(str_repeat) {
    jstr *s; double d; if (this_str(J, self, &s) || js_to_number(J, ARG(0), &d)) return 1;
    d = d != d ? 0 : trunc(d);
    if (d < 0 || isinf(d)) return js_throw(J, 1, "Invalid count value");
    if (s->len && d * s->len > (1u << 24)) return js_throw(J, 1, "Invalid string length");
    uint32_t n = (uint32_t)d * s->len; uint16_t *b = malloc((size_t)n * 2 + 2); if (!b) return OOMR();
    for (uint32_t i = 0; i < n; i += s->len) memcpy(b + i, s->s, (size_t)s->len * 2);
    int e = new_str(J, b, n, ret); free(b); return e;
}
static int str_pad(JS *J, jv self, int argc, jv *argv, jv *ret, int end) {
    jstr *s, *f; double d; if (this_str(J, self, &s) || js_to_number(J, ARG(0), &d)) return 1;
    if (JV_TAGOF(ARG(1)) == JT_UNDEF) f = atom(J, " "); else if (arg_str(J, ARG(1), &f)) return 1;
    if (!(d > s->len) || !f->len) { *ret = jv_fromstr(s); return 0; }
    if (d > (1u << 24)) return js_throw(J, 1, "Invalid string length");
    uint32_t n = (uint32_t)d, pad = n - s->len; uint16_t *b = malloc((size_t)n * 2); if (!b) return OOMR();
    uint32_t at = end ? s->len : 0;
    for (uint32_t i = 0; i < pad; i++) b[at + i] = f->s[i % f->len];
    memcpy(b + (end ? 0 : pad), s->s, (size_t)s->len * 2);
    int e = new_str(J, b, n, ret); free(b); return e;
}
NATIVE(str_padStart) { return str_pad(J, self, argc, argv, ret, 0); }
NATIVE(str_padEnd) { return str_pad(J, self, argc, argv, ret, 1); }
static int is_space16(uint16_t c) { return c == 9 || c == 10 || c == 11 || c == 12 || c == 13 || c == 32 || c == 0xA0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000 || c == 0xFEFF; }
static int str_trim_side(JS *J, jv self, jv *ret, int end) {
    jstr *s; if (this_str(J, self, &s)) return 1;
    uint32_t a = 0, b = s->len;
    if (!end) while (a < b && is_space16(s->s[a])) a++; else while (b > a && is_space16(s->s[b - 1])) b--;
    return new_str(J, s->s + a, b - a, ret);
}
NATIVE(str_trimStart) { (void)argc; (void)argv; return str_trim_side(J, self, ret, 0); }
NATIVE(str_trimEnd) { (void)argc; (void)argv; return str_trim_side(J, self, ret, 1); }
NATIVE(str_codePointAt) {
    jstr *s; double d; if (this_str(J, self, &s) || js_to_number(J, ARG(0), &d)) return 1;
    d = d != d ? 0 : trunc(d); *ret = JV_UNDEF;
    if (d < 0 || d >= s->len) return 0;
    uint32_t i = (uint32_t)d; double c = s->s[i];
    if (s->s[i] >= 0xD800 && s->s[i] < 0xDC00 && i + 1 < s->len && s->s[i + 1] >= 0xDC00 && s->s[i + 1] < 0xE000) c = 0x10000 + ((s->s[i] - 0xD800) << 10) + (s->s[i + 1] - 0xDC00);
    *ret = jv_num(c); return 0;
}
NATIVE(str_at) {
    jstr *s; double d; if (this_str(J, self, &s) || js_to_number(J, ARG(0), &d)) return 1;
    d = d != d ? 0 : trunc(d); if (d < 0) d += s->len; *ret = JV_UNDEF;
    if (d < 0 || d >= s->len) return 0;
    return new_str(J, s->s + (uint32_t)d, 1, ret);
}
NATIVE(str_replaceAll) {
    jv what = ARG(0);
    if (js_is_regexp(what)) {
        jv fl, f; if (js_get(J, jv_obj(what), atom(J, "global"), &fl)) return 1;
        if (!js_to_boolean(fl)) return js_throw(J, 4, "replaceAll must be called with a global RegExp");
        if (js_get(J, J->strproto, atom(J, "replace"), &f)) return 1;
        return js_call(J, f, self, argc, argv, ret);
    }
    jstr *s, *q, *r = 0; if (this_str(J, self, &s) || arg_str(J, what, &q)) return 1;
    int fn = callable(ARG(1)); if (!fn && arg_str(J, ARG(1), &r)) return 1;
    jstr *acc = J->a_empty; js_push(J, jv_fromstr(acc));
    jv *slot = J->sp - 1;
    uint32_t last = 0; long at = str_find(s, q, 0);
    while (at >= 0) {
        jstr *head = js_str_new(J, s->s + last, (uint32_t)at - last); if (!head) return OOMR();
        acc = js_str_concat(J, jv_str(*slot), head); if (!acc) return OOMR(); *slot = jv_fromstr(acc);
        jstr *rep;
        if (fn) {
            jv a[3] = { jv_fromstr(q), jv_num((double)at), jv_fromstr(s) }, res;
            if (js_call(J, argv[1], JV_UNDEF, 3, a, &res) || js_to_string(J, res, &rep)) return 1;
        } else {
            jstr *out = J->a_empty; uint32_t from = 0;
            for (uint32_t i = 0; i + 1 < r->len; i++) {
                if (r->s[i] != '$') continue;
                uint16_t c = r->s[i + 1]; jstr *ins = 0;
                if (c == '$') ins = js_str_new(J, r->s + i, 1);
                else if (c == '&') ins = q;
                else if (c == '`') ins = js_str_new(J, s->s, (uint32_t)at);
                else if (c == '\'') ins = js_str_new(J, s->s + at + q->len, s->len - (uint32_t)at - q->len);
                if (!ins) continue;
                jstr *lit = js_str_new(J, r->s + from, i - from);
                out = js_str_concat(J, js_str_concat(J, out, lit), ins);
                i++; from = i + 1;
            }
            rep = from ? js_str_concat(J, out, js_str_new(J, r->s + from, r->len - from)) : r;
        }
        acc = js_str_concat(J, jv_str(*slot), rep); if (!acc) return OOMR(); *slot = jv_fromstr(acc);
        last = (uint32_t)at + q->len;
        at = str_find(s, q, q->len ? last : (uint32_t)at + 1);
        if (!q->len && at >= (long)s->len + 1) break;
        js_gc_safepoint(J);
    }
    if (last < s->len) { jstr *tail = js_str_new(J, s->s + last, s->len - last); acc = js_str_concat(J, jv_str(*slot), tail); if (!acc) return OOMR(); *slot = jv_fromstr(acc); }
    *ret = *slot; return 0;
}
NATIVE(str_matchAll) {
    jstr *s; if (this_str(J, self, &s)) return 1;
    jv src = ARG(0), flags = JV_UNDEF, pat = src;
    if (js_is_regexp(src)) {
        if (js_get(J, jv_obj(src), atom(J, "flags"), &flags)) return 1;
        jstr *f; if (arg_str(J, flags, &f)) return 1; int g = 0; for (uint32_t i = 0; i < f->len; i++) if (f->s[i] == 'g') g = 1;
        if (!g) return js_throw(J, 4, "matchAll must be called with a global RegExp");
        if (js_get(J, jv_obj(src), J->a_source, &pat)) return 1;
        flags = jv_fromstr(f);
    } else flags = jv_fromstr(atom(J, "g"));
    js_push(J, pat);
    jv a[2] = { pat, flags }, rx; if (js_construct(J, jv_fromobj(J->ctor_regexp), 2, a, &rx)) return 1;
    js_push(J, rx);
    jobj *out = js_array_new(J, 0); if (!out) return OOMR(); PUSHO(out);
    jv exec; if (js_get(J, jv_obj(rx), atom(J, "exec"), &exec)) return 1; js_push(J, exec);
    for (uint32_t n = 0; n < 100000; n++) {
        jv m, arg = jv_fromstr(s); if (js_call(J, exec, rx, 1, &arg, &m)) return 1;
        if (!jv_isobj(m)) break;
        if (js_put_index(J, out, n, m)) return 1;
        jv m0; if (js_get_index(J, jv_obj(m), 0, &m0)) return 1;
        if (jv_isstr(m0) && !jv_str(m0)->len) { jv li; double d; js_get(J, jv_obj(rx), J->a_lastIndex, &li); js_to_number(J, li, &d); js_put(J, jv_obj(rx), J->a_lastIndex, jv_num(d + 1)); }
    }
    return make_iter(J, J->arriterproto, jv_fromobj(out), 0, ret);
}
NATIVE(str_normalize) {
    jstr *s; if (this_str(J, self, &s)) return 1;
    int compose = 1, compat = 0;
    if (ARG(0) != JV_UNDEF) {
        char f[8]; if (!js_to_cstr(J, ARG(0), f, sizeof f)) return 1;
        if (strcmp(f, "NFC") && strcmp(f, "NFD") && strcmp(f, "NFKC") && strcmp(f, "NFKD")) return js_throw(J, 3, "The normalization form should be one of NFC, NFD, NFKC, NFKD");
        compose = f[strlen(f) - 1] == 'C'; compat = f[2] == 'K';
    }
    uint32_t i = 0; while (i < s->len && s->s[i] < 0xA0) i++;
    if (i == s->len) { *ret = jv_fromstr(s); return 0; }
    uint32_t *in = malloc((size_t)s->len * sizeof *in), n = 0, outn = 0; if (!in) return OOMR();
    for (i = 0; i < s->len; i++) { uint32_t c = s->s[i]; if (c >= 0xD800 && c < 0xDC00 && i + 1 < s->len && s->s[i + 1] >= 0xDC00 && s->s[i + 1] < 0xE000) c = 0x10000 + ((c - 0xD800) << 10) + (s->s[++i] - 0xDC00); in[n++] = c; }
    uint32_t *out = uni_normalize(in, n, compose, compat, &outn); free(in); if (!out) return OOMR();
    uint16_t *u = malloc(((size_t)outn * 2 + 1) * sizeof *u); uint32_t w = 0;
    if (u) for (i = 0; i < outn; i++) { uint32_t c = out[i]; if (c > 0xFFFF) { c -= 0x10000; u[w++] = (uint16_t)(0xD800 + (c >> 10)); u[w++] = (uint16_t)(0xDC00 + (c & 0x3FF)); } else u[w++] = (uint16_t)c; }
    free(out); if (!u) return OOMR();
    jstr *r = js_str_new(J, u, w); free(u); if (!r) return OOMR(); *ret = jv_fromstr(r); return 0;
}
NATIVE(str_fromCodePoint) {
    (void)self; uint16_t *b = malloc((size_t)argc * 4 + 2); if (!b) return OOMR();
    uint32_t n = 0;
    for (int i = 0; i < argc; i++) {
        double d; if (js_to_number(J, argv[i], &d)) { free(b); return 1; }
        if (d != trunc(d) || d < 0 || d > 0x10FFFF) { free(b); return js_throw(J, 1, "Invalid code point"); }
        uint32_t c = (uint32_t)d;
        if (c >= 0x10000) { c -= 0x10000; b[n++] = (uint16_t)(0xD800 + (c >> 10)); b[n++] = (uint16_t)(0xDC00 + (c & 1023)); } else b[n++] = (uint16_t)c;
    }
    int e = new_str(J, b, n, ret); free(b); return e;
}
NATIVE(str_raw) {
    (void)self; jobj *cooked; if (js_to_object(J, ARG(0), &cooked)) return 1; PUSHO(cooked);
    jv rv; if (js_get(J, cooked, atom(J, "raw"), &rv)) return 1;
    jobj *raw; if (js_to_object(J, rv, &raw)) return 1; PUSHO(raw);
    uint32_t len; if (len_of(J, raw, &len)) return 1;
    js_push(J, jv_fromstr(J->a_empty)); jv *slot = J->sp - 1;
    for (uint32_t i = 0; i < len; i++) {
        jv v; jstr *x; if (js_get_index(J, raw, i, &v) || js_to_string(J, v, &x)) return 1;
        *slot = jv_fromstr(js_str_concat(J, jv_str(*slot), x));
        if (i + 1 < len && (int)i + 1 < argc) { if (js_to_string(J, argv[i + 1], &x)) return 1; *slot = jv_fromstr(js_str_concat(J, jv_str(*slot), x)); }
    }
    *ret = *slot; return 0;
}

NATIVE(num_isInteger) { (void)J; (void)self; jv v = ARG(0); double d = jv_isnum(v) ? jv_dbl(v) : NAN; *ret = jv_bool(!isnan(d) && !isinf(d) && d == trunc(d)); return 0; }
NATIVE(num_isSafeInteger) { (void)J; (void)self; jv v = ARG(0); double d = jv_isnum(v) ? jv_dbl(v) : NAN; *ret = jv_bool(!isnan(d) && !isinf(d) && d == trunc(d) && fabs(d) <= 9007199254740991.0); return 0; }
NATIVE(num_isFinite) { (void)J; (void)self; jv v = ARG(0); *ret = jv_bool(jv_isnum(v) && isfinite(jv_dbl(v))); return 0; }
NATIVE(num_isNaN) { (void)J; (void)self; jv v = ARG(0); *ret = jv_bool(jv_isnum(v) && jv_dbl(v) != jv_dbl(v)); return 0; }
#define MATH1(nm, expr) NATIVE(nm) { (void)self; double x; if (js_to_number(J, ARG(0), &x)) return 1; *ret = jv_num(expr); return 0; }
MATH1(m_sign, x > 0 ? 1 : x < 0 ? -1 : x)
MATH1(m_trunc, trunc(x)) MATH1(m_cbrt, cbrt(x)) MATH1(m_log2, log2(x)) MATH1(m_log10, log10(x)) MATH1(m_log1p, log1p(x)) MATH1(m_expm1, expm1(x))
MATH1(m_sinh, sinh(x)) MATH1(m_cosh, cosh(x)) MATH1(m_tanh, tanh(x)) MATH1(m_asinh, asinh(x)) MATH1(m_acosh, acosh(x)) MATH1(m_atanh, atanh(x))
MATH1(m_fround, (double)(float)x)
static uint32_t u32(double d) { if (!isfinite(d)) return 0; d = fmod(trunc(d), 4294967296.0); if (d < 0) d += 4294967296.0; return (uint32_t)d; }
MATH1(m_clz32, u32(x) ? __builtin_clz(u32(x)) : 32)
NATIVE(m_hypot) { (void)self; double s = 0; int inf = 0; for (int i = 0; i < argc; i++) { double x; if (js_to_number(J, argv[i], &x)) return 1; if (isinf(x)) inf = 1; s = hypot(s, x); } *ret = jv_num(inf ? INFINITY : s); return 0; }
NATIVE(m_imul) { (void)self; double a, b; if (js_to_number(J, ARG(0), &a) || js_to_number(J, ARG(1), &b)) return 1; *ret = jv_num((double)(int32_t)(u32(a) * u32(b))); return 0; }

enum { TA_I8, TA_U8, TA_U8C, TA_I16, TA_U16, TA_I32, TA_U32, TA_F32, TA_F64, TA_N };
static const uint8_t ta_size[TA_N] = { 1, 1, 1, 2, 2, 4, 4, 4, 8 };
static const char *const ta_name[TA_N] = { "Int8Array", "Uint8Array", "Uint8ClampedArray", "Int16Array", "Uint16Array", "Int32Array", "Uint32Array", "Float32Array", "Float64Array" };
#define TA_HOST (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
static double ta_read(const uint8_t *p, int kind, int little) {
    uint8_t t[8]; int n = ta_size[kind]; for (int i = 0; i < n; i++) t[i] = !little == !TA_HOST ? p[i] : p[n - 1 - i];
    switch (kind) {
    case TA_I8: return (int8_t)t[0]; case TA_U8: case TA_U8C: return t[0];
    case TA_I16: { int16_t v; memcpy(&v, t, 2); return v; } case TA_U16: { uint16_t v; memcpy(&v, t, 2); return v; }
    case TA_I32: { int32_t v; memcpy(&v, t, 4); return v; } case TA_U32: { uint32_t v; memcpy(&v, t, 4); return v; }
    case TA_F32: { float v; memcpy(&v, t, 4); return v; } default: { double v; memcpy(&v, t, 8); return v; }
    }
}
static void ta_write(uint8_t *p, int kind, double d, int little) {
    uint8_t t[8]; int n = ta_size[kind];
    if (kind == TA_F32) { float v = (float)d; memcpy(t, &v, 4); }
    else if (kind == TA_F64) memcpy(t, &d, 8);
    else if (kind == TA_U8C) t[0] = d != d || d < 0 ? 0 : d > 255 ? 255 : (uint8_t)nearbyint(d);
    else { uint32_t v = u32(d); if (n == 1) t[0] = (uint8_t)v; else if (n == 2) { uint16_t w = (uint16_t)v; memcpy(t, &w, 2); } else memcpy(t, &v, 4); }
    for (int i = 0; i < n; i++) p[i] = !little == !TA_HOST ? t[i] : t[n - 1 - i];
}
static uint8_t *view_base(const jobj *v) { abuf *b = jv_obj(v->el[0])->hdata; return b->d + (uint32_t)jv_dbl(v->el[2]); }
static int ta_get(JS *J, jobj *o, jstr *key, jv *out) {
    uint32_t i; if (o->ecount < 4) return 0;
    if (!js_str_index(key, &i)) return 0;
    *out = i < (uint32_t)el_num(o, 3) ? jv_num(ta_read(view_base(o) + (size_t)i * ta_size[el_num(o, 1)], el_num(o, 1), TA_HOST)) : JV_UNDEF;
    (void)J; return 1;
}
static int ta_put(JS *J, jobj *o, jstr *key, jv v) {
    uint32_t i; if (o->ecount < 4 || !js_str_index(key, &i)) return 0;
    double d; if (js_to_number(J, v, &d)) return -1;
    if (i < (uint32_t)el_num(o, 3)) ta_write(view_base(o) + (size_t)i * ta_size[el_num(o, 1)], el_num(o, 1), d, TA_HOST);
    return 1;
}
int js_typed_get(const jobj *o, double d, jv *out) {
    if (o->cls != C_TYPED || o->ecount < 4 || !(d >= 0 && d < el_num(o, 3) && d == (double)(uint32_t)d)) return 0;
    *out = jv_num(ta_read(view_base(o) + (size_t)(uint32_t)d * ta_size[el_num(o, 1)], el_num(o, 1), TA_HOST)); return 1;
}
int js_typed_set(jobj *o, double d, double v) {
    if (o->cls != C_TYPED || o->ecount < 4 || !(d >= 0 && d < el_num(o, 3) && d == (double)(uint32_t)d)) return 0;
    ta_write(view_base(o) + (size_t)(uint32_t)d * ta_size[el_num(o, 1)], el_num(o, 1), v, TA_HOST); return 1;
}
static int ta_has(JS *J, jobj *o, jstr *key) { uint32_t i; (void)J; return o->ecount >= 4 && js_str_index(key, &i) && i < (uint32_t)el_num(o, 3); }
static const jhost ta_host = { ta_get, ta_put, ta_has, 0, 0 };
static jobj *buf_new(JS *J, uint32_t len, jobj *proto) {
    if (len > (1u << 27)) { js_throw(J, 1, "Array buffer allocation failed"); return 0; }
    abuf *b = calloc(1, sizeof *b + (size_t)len + 1); if (!b) { OOMR(); return 0; }
    b->len = len;
    jobj *o = obj_new(J, proto, C_BUFFER); if (!o) { free(b); OOMR(); return 0; }
    o->hdata = b; J->heap_bytes += len; mem_track(MEM_JS, (ptrdiff_t)len); return o;
}
static jobj *proto_of(JS *J, const char *cname) {
    jv c = global_get(J, cname), p = JV_UNDEF; if (jv_isobj(c)) js_get(J, jv_obj(c), J->a_prototype, &p);
    return jv_isobj(p) ? jv_obj(p) : J->objproto;
}
static int nt_proto(JS *J, jobj **proto) { jv nt = J->new_target, p = JV_UNDEF; if (jv_isobj(nt) && js_get(J, jv_obj(nt), J->a_prototype, &p)) return 1; if (jv_isobj(p)) *proto = jv_obj(p); return 0; }
static int to_len(JS *J, jv v, uint32_t *out) {
    double d = 0; if (JV_TAGOF(v) != JT_UNDEF && js_to_number(J, v, &d)) return 1;
    d = d != d ? 0 : trunc(d); if (d < 0 || d > (1u << 27)) return js_throw(J, 1, "Invalid typed array length");
    *out = (uint32_t)d; return 0;
}
NATIVE(arraybuffer_ctor) {
    (void)self; if (!J->constructing) return js_throw(J, 4, "Constructor ArrayBuffer requires 'new'");
    jobj *pr = J->objproto; uint32_t n; if (nt_proto(J, &pr) || to_len(J, ARG(0), &n)) return 1;
    jobj *b = buf_new(J, n, pr); if (!b) return 1; *ret = jv_fromobj(b); return 0;
}
static int this_buf(JS *J, jv self, abuf **b) { if (!jv_isobj(self) || jv_obj(self)->cls != C_BUFFER) return js_throw(J, 4, "not an ArrayBuffer"); *b = jv_obj(self)->hdata; return 0; }
NATIVE(buf_byteLength) { (void)argc; (void)argv; abuf *b; if (this_buf(J, self, &b)) return 1; *ret = jv_num(b->len); return 0; }
NATIVE(buf_slice) {
    abuf *b; uint32_t s, e; if (this_buf(J, self, &b) || rel_index(J, ARG(0), b->len, 0, &s) || rel_index(J, ARG(1), b->len, b->len, &e)) return 1;
    jobj *r = buf_new(J, e > s ? e - s : 0, jv_obj(self)->proto); if (!r) return 1;
    if (e > s) memcpy(((abuf *)r->hdata)->d, b->d + s, e - s);
    *ret = jv_fromobj(r); return 0;
}
NATIVE(buf_isView) { (void)J; (void)self; jv v = ARG(0); *ret = jv_bool(jv_isobj(v) && (jv_obj(v)->cls == C_TYPED || jv_obj(v)->cls == C_DATAVIEW)); return 0; }
int js_get_bytes(JS *J, jv v, const uint8_t **p, size_t *n) {
    (void)J; if (!jv_isobj(v)) return 0; jobj *o = jv_obj(v); size_t off = 0, len;
    if (o->cls == C_BUFFER) { abuf *b = o->hdata; if (!b) return 0; *p = b->d; *n = b->len; return 1; }
    if ((o->cls != C_TYPED && o->cls != C_DATAVIEW) || o->ecount < 4) return 0;
    jv bv = o->el[0]; if (!jv_isobj(bv) || jv_obj(bv)->cls != C_BUFFER) return 0; abuf *b = jv_obj(bv)->hdata; if (!b) return 0;
    off = (size_t)el_num(o, 2); len = (size_t)el_num(o, 3) * (o->cls == C_TYPED ? ta_size[(int)el_num(o, 1)] : 1);
    if (off > b->len || len > b->len - off) return 0; *p = b->d + off; *n = len; return 1;
}
static jobj *view_new(JS *J, jobj *proto, int cls, jobj *buf, int kind, uint32_t off, uint32_t len) {
    jv *b = J->sp; PUSHO(buf);
    jobj *v = obj_new(J, proto, (uint8_t)cls);
    if (v) { PUSHO(v); if (el_set(J, v, 0, jv_fromobj(buf)) || el_set(J, v, 1, jv_num(kind)) || el_set(J, v, 2, jv_num(off)) || el_set(J, v, 3, jv_num(len))) v = 0; else if (cls == C_TYPED) v->host = &ta_host; }
    J->sp = b; return v;
}
static void typed_copy(uint8_t *dst, int kind, const jobj *src, uint32_t len) {
    int sk = el_num(src, 1); const uint8_t *sp = view_base(src);
    if (sk == kind || (ta_size[sk] == 1 && ta_size[kind] == 1 && kind != TA_U8C)) { memmove(dst, sp, (size_t)len * ta_size[kind]); return; }
    for (uint32_t i = 0; i < len; i++) ta_write(dst + (size_t)i * ta_size[kind], kind, ta_read(sp + (size_t)i * ta_size[sk], sk, TA_HOST), TA_HOST);
}
NATIVE(typed_ctor) {
    (void)self; int kind = (int)jv_dbl(jv_obj(J->callee)->prim);
    if (!J->constructing) return js_throw(J, 4, "Constructor %s requires 'new'", ta_name[kind]);
    jobj *pr = proto_of(J, ta_name[kind]); if (nt_proto(J, &pr)) return 1;
    uint32_t sz = ta_size[kind]; jv a = ARG(0);
    if (jv_isobj(a) && jv_obj(a)->cls == C_BUFFER) {
        abuf *b = jv_obj(a)->hdata; uint32_t off, len;
        if (to_len(J, ARG(1), &off)) return 1;
        if (off % sz || off > b->len) return js_throw(J, 1, "Start offset is out of range");
        if (JV_TAGOF(ARG(2)) == JT_UNDEF) { if ((b->len - off) % sz) return js_throw(J, 1, "Byte length should be a multiple of the element size"); len = (b->len - off) / sz; }
        else { if (to_len(J, ARG(2), &len)) return 1; if ((uint64_t)off + (uint64_t)len * sz > b->len) return js_throw(J, 1, "Invalid typed array length"); }
        jobj *v = view_new(J, pr, C_TYPED, jv_obj(a), kind, off, len); if (!v) return OOMR(); *ret = jv_fromobj(v); return 0;
    }
    jobj *src = 0; uint32_t len = 0;
    if (jv_isobj(a)) {
        jv m; if (get_method(J, a, J->sym_iterator, &m)) return 1;
        if (callable(m) && jv_obj(a)->cls != C_TYPED && !(jv_isobj(m) && jv_obj(m) == J->arr_values_fn && jv_obj(a)->cls == C_ARRAY)) {
            src = js_array_new(J, 0); if (!src) return OOMR(); PUSHO(src);
            collect_t c = { src, 0, JV_UNDEF, JV_UNDEF }; if (js_iterate(J, a, collect_cb, &c)) return 1; len = c.n;
        } else { src = jv_obj(a); if (src->cls == C_TYPED) len = (uint32_t)el_num(src, 3); else if (len_of(J, src, &len)) return 1; }
    } else if (to_len(J, a, &len)) return 1;
    if ((uint64_t)len * sz > (1u << 27)) return js_throw(J, 1, "Invalid typed array length");
    jobj *b = buf_new(J, len * sz, proto_of(J, "ArrayBuffer")); if (!b) return 1; PUSHO(b);
    jobj *v = view_new(J, pr, C_TYPED, b, kind, 0, len); if (!v) return OOMR(); PUSHO(v);
    if (src && src->cls == C_TYPED) typed_copy(((abuf *)b->hdata)->d, kind, src, len);
    else if (src) for (uint32_t i = 0; i < len; i++) { jv x; double d; if (js_get_index(J, src, i, &x) || js_to_number(J, x, &d)) return 1; ta_write(((abuf *)b->hdata)->d + (size_t)i * sz, kind, d, TA_HOST); }
    *ret = jv_fromobj(v); return 0;
}
NATIVE(typed_from) {
    if (!callable(self)) return js_throw(J, 4, "TypedArray.from: this is not a constructor");
    jv list; if (array_from(J, JV_UNDEF, argc, argv, &list)) return 1;
    js_push(J, list);
    return js_construct(J, self, 1, &list, ret);
}
NATIVE(typed_of) {
    if (!callable(self)) return js_throw(J, 4, "TypedArray.of: this is not a constructor");
    jobj *a = js_array_of(J, argc, argv); if (!a) return OOMR(); PUSHO(a);
    jv list = jv_fromobj(a); return js_construct(J, self, 1, &list, ret);
}
static int this_view(JS *J, jv self, int cls, jobj **v) { if (!jv_isobj(self) || jv_obj(self)->cls != cls || jv_obj(self)->ecount < 4) return js_throw(J, 4, "not a typed array"); *v = jv_obj(self); return 0; }
static int view_cls(jv self) { return jv_isobj(self) && jv_obj(self)->cls == C_DATAVIEW ? C_DATAVIEW : C_TYPED; }
NATIVE(view_length) { (void)argc; (void)argv; jobj *v; if (this_view(J, self, C_TYPED, &v)) return 1; *ret = jv_num(el_num(v, 3)); return 0; }
NATIVE(view_byteLength) { (void)argc; (void)argv; jobj *v; if (this_view(J, self, view_cls(self), &v)) return 1; *ret = jv_num(v->cls == C_TYPED ? (double)el_num(v, 3) * ta_size[el_num(v, 1)] : el_num(v, 3)); return 0; }
NATIVE(view_byteOffset) { (void)argc; (void)argv; jobj *v; if (this_view(J, self, view_cls(self), &v)) return 1; *ret = jv_num(el_num(v, 2)); return 0; }
NATIVE(view_buffer) { (void)argc; (void)argv; jobj *v; if (this_view(J, self, view_cls(self), &v)) return 1; *ret = v->el[0]; return 0; }
NATIVE(typed_set) {
    jobj *v; if (this_view(J, self, C_TYPED, &v)) return 1;
    uint32_t off; if (to_len(J, ARG(1), &off)) return 1;
    jobj *src; if (js_to_object(J, ARG(0), &src)) return 1; PUSHO(src);
    uint32_t len; if (src->cls == C_TYPED) len = (uint32_t)el_num(src, 3); else if (len_of(J, src, &len)) return 1;
    if ((uint64_t)off + len > (uint32_t)el_num(v, 3)) return js_throw(J, 1, "offset is out of bounds");
    int kind = el_num(v, 1);
    if (src->cls == C_TYPED) { typed_copy(view_base(v) + (size_t)off * ta_size[kind], kind, src, len); *ret = JV_UNDEF; return 0; }
    double *tmp = malloc((size_t)len * sizeof(double) + 8); if (!tmp) return OOMR();
    for (uint32_t i = 0; i < len; i++) { jv x; if (js_get_index(J, src, i, &x) || js_to_number(J, x, &tmp[i])) { free(tmp); return 1; } }
    for (uint32_t i = 0; i < len; i++) ta_write(view_base(v) + (size_t)(off + i) * ta_size[kind], kind, tmp[i], TA_HOST);
    free(tmp); *ret = JV_UNDEF; return 0;
}
NATIVE(typed_subarray) {
    jobj *v; if (this_view(J, self, C_TYPED, &v)) return 1;
    uint32_t len = (uint32_t)el_num(v, 3), s, e; if (rel_index(J, ARG(0), len, 0, &s) || rel_index(J, ARG(1), len, len, &e)) return 1;
    int kind = el_num(v, 1);
    jobj *r = view_new(J, v->proto, C_TYPED, jv_obj(v->el[0]), kind, (uint32_t)el_num(v, 2) + s * ta_size[kind], e > s ? e - s : 0); if (!r) return OOMR();
    *ret = jv_fromobj(r); return 0;
}
static int typed_like(JS *J, jobj *v, uint32_t len, jobj **out) {
    int kind = el_num(v, 1);
    jobj *b = buf_new(J, len * ta_size[kind], proto_of(J, "ArrayBuffer")); if (!b) return 1; PUSHO(b);
    *out = view_new(J, v->proto, C_TYPED, b, kind, 0, len); if (!*out) return OOMR(); PUSHO(*out); return 0;
}
NATIVE(typed_slice) {
    jobj *v; if (this_view(J, self, C_TYPED, &v)) return 1;
    uint32_t len = (uint32_t)el_num(v, 3), s, e; if (rel_index(J, ARG(0), len, 0, &s) || rel_index(J, ARG(1), len, len, &e)) return 1;
    jobj *r; if (typed_like(J, v, e > s ? e - s : 0, &r)) return 1;
    int sz = ta_size[el_num(v, 1)]; if (e > s) memcpy(view_base(r), view_base(v) + (size_t)s * (size_t)sz, (size_t)(e - s) * (size_t)sz);
    *ret = jv_fromobj(r); return 0;
}
static int typed_via_array(JS *J, jv self, const char *method, int argc, jv *argv, jv *ret) {
    jobj *v; if (this_view(J, self, C_TYPED, &v)) return 1;
    jv f, r; if (js_get(J, J->arrproto, atom(J, method), &f) || js_call(J, f, self, argc, argv, &r)) return 1;
    js_push(J, r);
    jobj *a = jv_obj(r), *out; if (typed_like(J, v, a->alen, &out)) return 1;
    for (uint32_t i = 0; i < a->alen; i++) { jv x; double d; if (js_get_index(J, a, i, &x) || js_to_number(J, x, &d)) return 1; int k = el_num(v, 1); ta_write(view_base(out) + (size_t)i * ta_size[k], k, d, TA_HOST); }
    *ret = jv_fromobj(out); return 0;
}
NATIVE(typed_map) { return typed_via_array(J, self, "map", argc, argv, ret); }
NATIVE(typed_filter) { return typed_via_array(J, self, "filter", argc, argv, ret); }
static int cmp_double(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y ? 1 : 0; }
NATIVE(typed_sort) {
    jobj *v; if (this_view(J, self, C_TYPED, &v)) return 1;
    if (callable(ARG(0))) { jv f, r; if (js_get(J, J->arrproto, atom(J, "sort"), &f) || js_call(J, f, self, argc, argv, &r)) return 1; *ret = self; return 0; }
    uint32_t len = (uint32_t)el_num(v, 3); int k = el_num(v, 1);
    double *t = malloc((size_t)len * 8 + 8); if (!t) return OOMR();
    for (uint32_t i = 0; i < len; i++) t[i] = ta_read(view_base(v) + (size_t)i * ta_size[k], k, TA_HOST);
    qsort(t, len, 8, cmp_double);
    for (uint32_t i = 0; i < len; i++) ta_write(view_base(v) + (size_t)i * ta_size[k], k, t[i], TA_HOST);
    free(t); *ret = self; return 0;
}
NATIVE(dataview_ctor) {
    (void)self; if (!J->constructing) return js_throw(J, 4, "Constructor DataView requires 'new'");
    jv a = ARG(0); if (!jv_isobj(a) || jv_obj(a)->cls != C_BUFFER) return js_throw(J, 4, "First argument to DataView constructor must be an ArrayBuffer");
    abuf *b = jv_obj(a)->hdata; uint32_t off, len;
    if (to_len(J, ARG(1), &off)) return 1; if (off > b->len) return js_throw(J, 1, "Start offset is outside the bounds of the buffer");
    if (JV_TAGOF(ARG(2)) == JT_UNDEF) len = b->len - off; else if (to_len(J, ARG(2), &len)) return 1;
    if ((uint64_t)off + len > b->len) return js_throw(J, 1, "Invalid DataView length");
    jobj *pr = J->objproto; if (nt_proto(J, &pr)) return 1;
    jobj *v = view_new(J, pr, C_DATAVIEW, jv_obj(a), 0, off, len); if (!v) return OOMR(); *ret = jv_fromobj(v); return 0;
}
static int dv_access(JS *J, jv self, int argc, jv *argv, jv *ret, int set) {
    jobj *v; if (this_view(J, self, C_DATAVIEW, &v)) return 1;
    int kind = (int)jv_dbl(jv_obj(J->callee)->prim);
    uint32_t off; if (to_len(J, ARG(0), &off)) return 1;
    if ((uint64_t)off + ta_size[kind] > (uint32_t)el_num(v, 3)) return js_throw(J, 1, "Offset is outside the bounds of the DataView");
    if (set) { double d; if (js_to_number(J, ARG(1), &d)) return 1; ta_write(view_base(v) + off, kind, d, js_to_boolean(ARG(2))); *ret = JV_UNDEF; }
    else *ret = jv_num(ta_read(view_base(v) + off, kind, js_to_boolean(ARG(1))));
    return 0;
}
NATIVE(dv_get) { return dv_access(J, self, argc, argv, ret, 0); }
NATIVE(dv_set) { return dv_access(J, self, argc, argv, ret, 1); }

NATIVE(error_set_stack) {
    if (jv_isobj(self)) js_define(J, jv_obj(self), atom(J, "stack"), argc ? argv[0] : JV_UNDEF, PF_DONTENUM);
    (void)ret; return 0;
}
NATIVE(error_stack) {
    (void)argc; (void)argv; *ret = JV_UNDEF; if (!jv_isobj(self)) return 0;
    jv n, m; jstr *ns = J->a_empty, *ms = J->a_empty;
    if (!js_get(J, jv_obj(self), J->a_name, &n) && jv_isstr(n)) ns = jv_str(n);
    if (!js_get(J, jv_obj(self), J->a_message, &m) && jv_isstr(m)) ms = jv_str(m);
    jstr *sep = js_str_ascii(J, ": "), *at = js_str_ascii(J, "\n    at <anonymous>");
    jstr *r = js_str_concat(J, js_str_concat(J, js_str_concat(J, ns, ms->len ? sep : J->a_empty), ms), at);
    if (!r) return OOMR(); *ret = jv_fromstr(r); return 0;
}

static jobj *plain(JS *J) { return obj_new(J, J->objproto, C_OBJECT); }
typedef struct { const char *n; jnative f; uint8_t a; } natdef;
static void defs(JS *J, jobj *o, const natdef *l) { for (; l->n; l++) js_define_native(J, o, l->n, l->f, l->a); }
static jobj *global_obj(JS *J, const char *name) { jv v = global_get(J, name); return jv_isobj(v) ? jv_obj(v) : 0; }

void js_init_es6(JS *J) {
    J->jobs = js_array_new(J, 0);
    J->symproto = plain(J);
    static const char *const wk[] = { "iterator", "asyncIterator", "hasInstance", "toPrimitive", "toStringTag", "species", "match", "matchAll", "replace", "search", "split", "isConcatSpreadable", "unscopables" };
    jobj *sym = ctor(J, "Symbol", symbol_ctor, 0, J->symproto);
    for (size_t i = 0; i < sizeof wk / sizeof *wk; i++) {
        char d[48]; snprintf(d, sizeof d, "Symbol.%s", wk[i]);
        jstr *s = js_symbol_new(J, js_str_ascii(J, d)); s->h.flags |= SF_PERM;
        js_define(J, sym, atom(J, wk[i]), jv_fromsym(s), PF_RO | PF_DONTENUM | PF_DONTDEL);
        if (i == 0) J->sym_iterator = s; else if (i == 1) J->sym_asynciterator = s; else if (i == 2) J->sym_hasinstance = s; else if (i == 3) J->sym_toprimitive = s; else if (i == 4) J->sym_tostringtag = s;
    }
    js_define_native(J, sym, "for", symbol_for, 1); js_define_native(J, sym, "keyFor", symbol_keyFor, 1);
    js_define_native(J, J->symproto, "toString", symbol_toString, 0); js_define_native(J, J->symproto, "valueOf", symbol_valueOf, 0);
    getter(J, J->symproto, atom(J, "description"), symbol_desc); tag(J, J->symproto, "Symbol");
    jobj *strc = global_obj(J, "String");
    if (strc) {
        jobj *w = js_native_data(J, "String", string_wrapper, 1, jv_fromobj(strc));
        w->ext = 1;
        for (uint32_t i = 0; i < strc->np; i++) if (strc->props[i].key != J->a_length && strc->props[i].key != J->a_name) js_define(J, w, strc->props[i].key, strc->props[i].val, strc->props[i].flags);
        js_define(J, J->strproto, J->a_constructor, jv_fromobj(w), PF_DONTENUM);
        js_define(J, J->global, atom(J, "String"), jv_fromobj(w), PF_DONTENUM);
        strc = w;
    }
    J->iterproto = plain(J); fn_sym(J, J->iterproto, J->sym_iterator, "[Symbol.iterator]", return_this, 0);
    J->arriterproto = obj_new(J, J->iterproto, C_OBJECT); js_define_native(J, J->arriterproto, "next", arriter_next, 0); tag(J, J->arriterproto, "Array Iterator");
    J->striterproto = obj_new(J, J->iterproto, C_OBJECT); js_define_native(J, J->striterproto, "next", striter_next, 0); tag(J, J->striterproto, "String Iterator");
    jobj *mapit = obj_new(J, J->iterproto, C_OBJECT); js_define_native(J, mapit, "next", colliter_next, 0); tag(J, mapit, "Map Iterator"); js_define(J, J->keep, atom(J, "*mapiter*"), jv_fromobj(mapit), 0);
    jobj *setit = obj_new(J, J->iterproto, C_OBJECT); js_define_native(J, setit, "next", colliter_next, 0); tag(J, setit, "Set Iterator"); js_define(J, J->keep, atom(J, "*setiter*"), jv_fromobj(setit), 0);
    J->arr_values_fn = js_define_native(J, J->arrproto, "values", array_values, 0);
    js_define(J, J->arrproto, J->sym_iterator, jv_fromobj(J->arr_values_fn), PF_DONTENUM);
    static const natdef arr[] = { { "keys", array_keys, 0 }, { "entries", array_entries, 0 }, { "find", array_find, 1 }, { "findIndex", array_findIndex, 1 }, { "findLast", array_findLast, 1 },
        { "findLastIndex", array_findLastIndex, 1 }, { "includes", array_includes, 1 }, { "fill", array_fill, 1 }, { "copyWithin", array_copyWithin, 2 }, { "flat", array_flat, 0 }, { "flatMap", array_flatMap, 1 },
        { "at", array_at, 1 }, { "toSorted", array_toSorted, 1 }, { "toReversed", array_toReversed, 0 }, { "toSpliced", array_toSpliced, 2 }, { "with", array_with, 2 }, { 0, 0, 0 } };
    defs(J, J->arrproto, arr);
    jobj *arrc = J->ctor_array;
    js_define_native(J, arrc, "from", array_from, 1); js_define_native(J, arrc, "of", array_of_fn, 0); js_define_native(J, arrc, "isArray", array_isArray, 1);
    fn_sym(J, J->strproto, J->sym_iterator, "[Symbol.iterator]", string_iterator, 0);
    static const natdef str[] = { { "includes", str_includes, 1 }, { "startsWith", str_startsWith, 1 }, { "endsWith", str_endsWith, 1 }, { "repeat", str_repeat, 1 }, { "padStart", str_padStart, 2 }, { "padEnd", str_padEnd, 2 },
        { "trimStart", str_trimStart, 0 }, { "trimEnd", str_trimEnd, 0 }, { "trimLeft", str_trimStart, 0 }, { "trimRight", str_trimEnd, 0 }, { "codePointAt", str_codePointAt, 1 }, { "at", str_at, 1 },
        { "replaceAll", str_replaceAll, 2 }, { "matchAll", str_matchAll, 1 }, { "normalize", str_normalize, 0 }, { 0, 0, 0 } };
    defs(J, J->strproto, str);
    if (strc) { js_define_native(J, strc, "fromCodePoint", str_fromCodePoint, 1); js_define_native(J, strc, "raw", str_raw, 1); }
    J->genproto = obj_new(J, J->iterproto, C_OBJECT);
    static const natdef gen[] = { { "next", gen_next, 1 }, { "return", gen_return, 1 }, { "throw", gen_throw, 1 }, { 0, 0, 0 } };
    defs(J, J->genproto, gen); tag(J, J->genproto, "Generator");
    J->asyncgenproto = plain(J);
    static const natdef agen[] = { { "next", agen_next, 1 }, { "return", agen_return, 1 }, { "throw", agen_throw, 1 }, { 0, 0, 0 } };
    defs(J, J->asyncgenproto, agen); fn_sym(J, J->asyncgenproto, J->sym_asynciterator, "[Symbol.asyncIterator]", return_this, 0); tag(J, J->asyncgenproto, "AsyncGenerator");
    J->promiseproto = plain(J);
    J->promise_ctor = ctor(J, "Promise", promise_ctor_fn, 1, J->promiseproto);
    static const natdef pp[] = { { "then", promise_then, 2 }, { "catch", promise_catch, 1 }, { "finally", promise_finally, 1 }, { 0, 0, 0 } };
    defs(J, J->promiseproto, pp); tag(J, J->promiseproto, "Promise");
    static const natdef ps[] = { { "resolve", promise_resolve, 1 }, { "reject", promise_reject, 1 }, { "all", promise_all, 1 }, { "allSettled", promise_allSettled, 1 }, { "any", promise_any, 1 }, { "race", promise_race, 1 }, { 0, 0, 0 } };
    defs(J, J->promise_ctor, ps);
    js_define_native(J, J->global, "queueMicrotask", queue_microtask, 1);
    static const natdef mapm[] = { { "get", map_get, 1 }, { "set", map_setm, 2 }, { "has", map_has, 1 }, { "delete", map_del, 1 }, { "clear", map_clear, 0 }, { "forEach", map_forEach, 1 }, { "keys", map_keys, 0 }, { "values", map_values, 0 }, { 0, 0, 0 } };
    static const natdef setm[] = { { "add", set_add, 1 }, { "has", set_has, 1 }, { "delete", set_del, 1 }, { "clear", set_clear, 0 }, { "forEach", set_forEach, 1 }, { "entries", set_entries, 0 }, { 0, 0, 0 } };
    static const natdef wmm[] = { { "get", wm_get, 1 }, { "set", wm_set, 2 }, { "has", wm_has, 1 }, { "delete", wm_del, 1 }, { 0, 0, 0 } };
    static const natdef wsm[] = { { "add", ws_add, 1 }, { "has", ws_has, 1 }, { "delete", ws_del, 1 }, { 0, 0, 0 } };
    jobj *mp = plain(J), *mc = ctor(J, "Map", map_ctor, 0, mp); defs(J, mp, mapm); tag(J, mp, "Map");
    jobj *me = js_define_native(J, mp, "entries", map_entries, 0); js_define(J, mp, J->sym_iterator, jv_fromobj(me), PF_DONTENUM); getter(J, mp, atom(J, "size"), map_size);
    js_define_native(J, mc, "groupBy", map_groupBy, 2);
    jobj *sp = plain(J); ctor(J, "Set", set_ctor, 0, sp); defs(J, sp, setm); tag(J, sp, "Set");
    jobj *sv = js_define_native(J, sp, "values", set_values, 0); js_define(J, sp, atom(J, "keys"), jv_fromobj(sv), PF_DONTENUM); js_define(J, sp, J->sym_iterator, jv_fromobj(sv), PF_DONTENUM); getter(J, sp, atom(J, "size"), set_size);
    jobj *wmp = plain(J); ctor(J, "WeakMap", weakmap_ctor, 0, wmp); defs(J, wmp, wmm); tag(J, wmp, "WeakMap");
    jobj *wsp = plain(J); ctor(J, "WeakSet", weakset_ctor, 0, wsp); defs(J, wsp, wsm); tag(J, wsp, "WeakSet");
    jobj *wrp = plain(J); ctor(J, "WeakRef", weakref_ctor, 1, wrp); js_define_native(J, wrp, "deref", weakref_deref, 0); tag(J, wrp, "WeakRef");
    jobj *frp = plain(J); ctor(J, "FinalizationRegistry", registry_ctor, 1, frp); js_define_native(J, frp, "register", noop, 2); js_define_native(J, frp, "unregister", noop, 1);
    jobj *objc = global_obj(J, "Object");
    if (objc) {
        static const natdef ob[] = { { "assign", object_assign, 2 }, { "is", object_is, 2 }, { "entries", object_entries, 1 }, { "values", object_values, 1 }, { "fromEntries", object_fromEntries, 1 },
            { "setPrototypeOf", object_setPrototypeOf, 2 }, { "getOwnPropertySymbols", object_getOwnSymbols, 1 }, { "hasOwn", object_hasOwn, 2 }, { "getOwnPropertyDescriptors", object_getOwnDescriptors, 1 },
            { "groupBy", object_groupBy, 2 }, { 0, 0, 0 } };
        defs(J, objc, ob);
    }
    jobj *pg = js_func_native(J, "get __proto__", object_get_dunder, 0), *pst = js_func_native(J, "set __proto__", object_set_dunder, 1);
    if (pg && pst) { js_define_accessor(J, J->objproto, atom(J, "__proto__"), jv_fromobj(pg), 0, PF_DONTENUM); js_define_accessor(J, J->objproto, atom(J, "__proto__"), jv_fromobj(pst), 1, PF_DONTENUM); }
    prop *ots = js_find_own(J->objproto, J->a_toString);
    if (ots) { jobj *f = js_native_data(J, "toString", object_toString2, 0, ots->val); js_define(J, J->objproto, J->a_toString, jv_fromobj(f), PF_DONTENUM); }
    jobj *rf = plain(J); js_define_cstr(J, J->global, "Reflect", jv_fromobj(rf), PF_DONTENUM);
    static const natdef rfl[] = { { "apply", reflect_apply, 3 }, { "construct", reflect_construct, 2 }, { "defineProperty", reflect_defineProperty, 3 }, { "deleteProperty", reflect_delete, 2 }, { "get", reflect_get, 2 },
        { "getOwnPropertyDescriptor", reflect_getOwnDesc, 2 }, { "getPrototypeOf", reflect_getProto, 1 }, { "has", reflect_has, 2 }, { "isExtensible", reflect_isExtensible, 1 }, { "ownKeys", reflect_ownKeys, 1 },
        { "preventExtensions", reflect_preventExtensions, 1 }, { "set", reflect_set, 3 }, { "setPrototypeOf", reflect_setProto, 2 }, { 0, 0, 0 } };
    defs(J, rf, rfl); tag(J, rf, "Reflect");
    jobj *px = ctor(J, "Proxy", proxy_ctor, 2, 0); js_define_native(J, px, "revocable", proxy_revocable, 2);
    jobj *numc = global_obj(J, "Number");
    if (numc) {
        static const natdef nm[] = { { "isInteger", num_isInteger, 1 }, { "isSafeInteger", num_isSafeInteger, 1 }, { "isFinite", num_isFinite, 1 }, { "isNaN", num_isNaN, 1 }, { 0, 0, 0 } };
        defs(J, numc, nm);
        js_define(J, numc, atom(J, "EPSILON"), jv_num(2.220446049250313e-16), PF_RO | PF_DONTENUM | PF_DONTDEL);
        js_define(J, numc, atom(J, "MAX_SAFE_INTEGER"), jv_num(9007199254740991.0), PF_RO | PF_DONTENUM | PF_DONTDEL);
        js_define(J, numc, atom(J, "MIN_SAFE_INTEGER"), jv_num(-9007199254740991.0), PF_RO | PF_DONTENUM | PF_DONTDEL);
        js_define(J, numc, atom(J, "parseFloat"), global_get(J, "parseFloat"), PF_DONTENUM);
        js_define(J, numc, atom(J, "parseInt"), global_get(J, "parseInt"), PF_DONTENUM);
    }
    jobj *math = global_obj(J, "Math");
    if (math) {
        static const natdef mm[] = { { "sign", m_sign, 1 }, { "trunc", m_trunc, 1 }, { "cbrt", m_cbrt, 1 }, { "log2", m_log2, 1 }, { "log10", m_log10, 1 }, { "log1p", m_log1p, 1 }, { "expm1", m_expm1, 1 }, { "sinh", m_sinh, 1 },
            { "cosh", m_cosh, 1 }, { "tanh", m_tanh, 1 }, { "asinh", m_asinh, 1 }, { "acosh", m_acosh, 1 }, { "atanh", m_atanh, 1 }, { "fround", m_fround, 1 }, { "clz32", m_clz32, 1 }, { "hypot", m_hypot, 2 }, { "imul", m_imul, 2 }, { 0, 0, 0 } };
        defs(J, math, mm);
    }
    jobj *abp = plain(J), *abc = ctor(J, "ArrayBuffer", arraybuffer_ctor, 1, abp);
    getter(J, abp, atom(J, "byteLength"), buf_byteLength); js_define_native(J, abp, "slice", buf_slice, 2); js_define_native(J, abc, "isView", buf_isView, 1); tag(J, abp, "ArrayBuffer");
    jobj *tap = plain(J);
    getter(J, tap, J->a_length, view_length); getter(J, tap, atom(J, "byteLength"), view_byteLength); getter(J, tap, atom(J, "byteOffset"), view_byteOffset); getter(J, tap, atom(J, "buffer"), view_buffer);
    static const natdef tam[] = { { "set", typed_set, 1 }, { "subarray", typed_subarray, 2 }, { "slice", typed_slice, 2 }, { "map", typed_map, 1 }, { "filter", typed_filter, 1 }, { "sort", typed_sort, 1 }, { 0, 0, 0 } };
    defs(J, tap, tam);
    static const char *const shared[] = { "join", "forEach", "reduce", "reduceRight", "indexOf", "lastIndexOf", "every", "some", "find", "findIndex", "findLast", "findLastIndex", "includes", "fill", "reverse", "keys", "values", "entries", "at", "copyWithin", "toString", "toLocaleString" };
    for (size_t i = 0; i < sizeof shared / sizeof *shared; i++) { jstr *k = atom(J, shared[i]); prop *p = js_find_own(J->arrproto, k); if (p) js_define(J, tap, k, p->val, PF_DONTENUM); }
    js_define(J, tap, J->sym_iterator, jv_fromobj(J->arr_values_fn), PF_DONTENUM);
    for (int k = 0; k < TA_N; k++) {
        jobj *p = obj_new(J, tap, C_OBJECT), *c = js_native_data(J, ta_name[k], typed_ctor, 3, jv_num(k));
        c->ext = 1;
        js_define(J, c, J->a_prototype, jv_fromobj(p), PF_RO | PF_DONTENUM | PF_DONTDEL); js_define(J, p, J->a_constructor, jv_fromobj(c), PF_DONTENUM);
        js_define(J, c, atom(J, "BYTES_PER_ELEMENT"), jv_num(ta_size[k]), PF_RO | PF_DONTENUM); js_define(J, p, atom(J, "BYTES_PER_ELEMENT"), jv_num(ta_size[k]), PF_RO | PF_DONTENUM);
        js_define_native(J, c, "from", typed_from, 1); js_define_native(J, c, "of", typed_of, 0);
        js_define_cstr(J, J->global, ta_name[k], jv_fromobj(c), PF_DONTENUM);
    }
    jobj *dvp = plain(J); ctor(J, "DataView", dataview_ctor, 1, dvp);
    getter(J, dvp, atom(J, "byteLength"), view_byteLength); getter(J, dvp, atom(J, "byteOffset"), view_byteOffset); getter(J, dvp, atom(J, "buffer"), view_buffer);
    static const struct { const char *n; int k; } dv[] = { { "Int8", TA_I8 }, { "Uint8", TA_U8 }, { "Int16", TA_I16 }, { "Uint16", TA_U16 }, { "Int32", TA_I32 }, { "Uint32", TA_U32 }, { "Float32", TA_F32 }, { "Float64", TA_F64 } };
    for (size_t i = 0; i < sizeof dv / sizeof *dv; i++) {
        char nm[24]; snprintf(nm, sizeof nm, "get%s", dv[i].n); js_define(J, dvp, atom(J, nm), jv_fromobj(js_native_data(J, nm, dv_get, 1, jv_num(dv[i].k))), PF_DONTENUM);
        snprintf(nm, sizeof nm, "set%s", dv[i].n); js_define(J, dvp, atom(J, nm), jv_fromobj(js_native_data(J, nm, dv_set, 2, jv_num(dv[i].k))), PF_DONTENUM);
    }
    js_define_cstr(J, J->global, "globalThis", jv_fromobj(J->global), PF_DONTENUM);
    {
        jobj *g = js_func_native(J, "get", error_stack, 0), *s = js_func_native(J, "set", error_set_stack, 1);
        if (g && s) js_define_accessor(J, J->errproto, atom(J, "stack"), jv_fromobj(g), jv_fromobj(s), PF_DONTENUM);
    }
    js_init_bigint(J);
}

jv js_new_u8clamped(JS *J, uint32_t n, uint8_t **data) {
    jobj *b = buf_new(J, n, proto_of(J, "ArrayBuffer")); if (!b) return JV_UNDEF;
    js_push(J, jv_fromobj(b));
    jobj *v = view_new(J, proto_of(J, "Uint8ClampedArray"), C_TYPED, b, 2, 0, n);
    js_pop(J, 1); if (!v) return JV_UNDEF;
    *data = ((abuf *)b->hdata)->d; return jv_fromobj(v);
}
jv js_new_u8(JS *J, uint32_t n, uint8_t **data) {
    jobj *b = buf_new(J, n, proto_of(J, "ArrayBuffer")); if (!b) return JV_UNDEF;
    js_push(J, jv_fromobj(b));
    jobj *v = view_new(J, proto_of(J, "Uint8Array"), C_TYPED, b, 1, 0, n);
    js_pop(J, 1); if (!v) return JV_UNDEF;
    *data = ((abuf *)b->hdata)->d; return jv_fromobj(v);
}
uint8_t *js_typed_bytes(jv v, uint32_t *n) {
    static const uint8_t size[TA_N] = { 1, 1, 1, 2, 2, 4, 4, 4, 8 };
    if (!jv_isobj(v) || jv_obj(v)->cls != C_TYPED || jv_obj(v)->ecount < 4) return 0;
    jobj *o = jv_obj(v); int kind = (int)el_num(o, 1); uint32_t off = (uint32_t)el_num(o, 2), len = (uint32_t)el_num(o, 3);
    abuf *b = jv_obj(o->el[0])->hdata; if (kind < 0 || kind >= TA_N || off > b->len || (size_t)len * size[kind] > b->len - off) return 0;
    *n = len * size[kind]; return b->d + off;
}

void js_promise_flush_unhandled(JS *J) {
    static int busy;
    jv q; jstr *k = js_intern_cstr(J, "*rejq*");
    if (busy || !J->unhandled_hook || js_get(J, J->keep, k, &q) || !jv_isobj(q)) return;
    jobj *a = jv_obj(q); if (!a->alen) return;
    busy = 1;
    js_define(J, J->keep, k, JV_UNDEF, 0);
    jv *b = J->sp; js_push(J, q);
    for (uint32_t i = 0; i < a->alen && !J->halted; i++) {
        jv pv; js_get_index(J, a, i, &pv);
        if (!jv_isobj(pv)) continue;
        jobj *p = jv_obj(pv);
        if (p->ecount >= 4) continue;
        el_set(J, p, 3, JV_TRUE);
        J->unhandled_hook(J, pv, p->el[1]);
    }
    J->sp = b; busy = 0;
}

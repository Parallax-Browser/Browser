#define _DEFAULT_SOURCE 1
#include "es3_int.h"
#include "../core/mem.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { X_NORMAL = 0, X_BREAK, X_CONTINUE, X_RETURN, X_THROW };
typedef struct lset { jstr *name; struct lset *up; } lset;
struct js_module { struct js_module *next; char *url; jobj *env, *ns; node *prog; int state; };
enum { MD_ASSIGN, MD_INIT };

static int ev(JS *J, node *n);
static int exec(JS *J, node *n, lset *ls);
static int exec_list(JS *J, node *n);
static int bind_pattern(JS *J, node *t, jv v, int mode);
static int call_script(JS *J, jobj *fo, jv self, jv nt, int argc, jv *argv, jv *ret);
static int make_closure(JS *J, node *f, jv *out);
static int eval_class(JS *J, node *c, jstr *infer);
static int module_load(JS *J, const char *spec, const char *base, struct js_module **out);
static char *utf8_dup(const jstr *s) { size_t cap = (size_t)s->len * 3 + 1; char *b = malloc(cap); if (!b) return 0; uint32_t n = js_str_to_utf8(s, b, (uint32_t)cap - 1); b[n < cap - 1 ? n : cap - 1] = 0; return b; }
static int super_call(JS *J, int argc, jv *argv, jv *out);

#define JIT_HOT 64
#define TOP (J->sp[-1])
#define TICK(J) ((J)->ops_limit && (++(J)->ops > (J)->ops_limit || (!((J)->ops & 2047) && (J)->breathe && (J)->breathe(J))))
static int halt(JS *J) { int low = J->no_memory; J->halted = 1; J->no_memory = 0; return js_throw(J, 1, low ? "Script halted: out of memory" : "Script halted: operation limit exceeded"); }
#define NEED(k) do { if (J->sp + (k) >= J->stack_end) return js_throw(J, 1, "Maximum call stack size exceeded"); } while (0)
#define PUSH(v) (*J->sp++ = (v))
#define OOM() js_throw(J, -1, "out of memory")

static int c_deep(JS *J) { return (uintptr_t)__builtin_frame_address(0) < J->cs_limit; }
static void kname(jstr *k, char *b, size_t cap) { uint32_t n = js_str_to_utf8(k, b, (uint32_t)cap - 1); b[n < cap - 1 ? n : cap - 1] = 0; }
static jstr *atom(JS *J, const char *s) { jstr *r = js_intern_cstr(J, s); r->h.flags |= SF_PERM; return r; }

static int32_t to_int32(double d) {
    if (d >= -2147483648.0 && d <= 2147483647.0) return (int32_t)d;
    if (d != d || isinf(d)) return 0;
    d = trunc(d); d = fmod(d, 4294967296.0); if (d < 0) d += 4294967296.0;
    return (int32_t)(uint32_t)d;
}
static uint32_t to_uint32(double d) { return (uint32_t)to_int32(d); }
int js_to_key(JS *J, jv v, jstr **k) {
    if (jv_isnum(v)) {
        double d = jv_dbl(v);
        if (d >= 0 && d < 4294967295.0 && d == (double)(uint32_t)d) { *k = js_str_from_index(J, (uint32_t)d); return 0; }
    }
    if (jv_issym(v) && !(jv_str(v)->h.flags & SF_BIG)) { *k = jv_str(v); return 0; }
    if (jv_isobj(v)) { jv p; if (js_to_primitive(J, v, 2, &p)) return 1; if (jv_issym(p) && !(jv_str(p)->h.flags & SF_BIG)) { *k = jv_str(p); return 0; } v = p; }
    jstr *s; if (js_to_string(J, v, &s)) return 1;
    *k = js_intern(J, s); return 0;
}
const char *js_typeof_name(JS *J, jv v, jstr **out) {
    switch (JV_TAGOF(v)) {
    case JT_UNDEF: *out = J->a_undefined; break;
    case JT_NULL: *out = J->a_object; break;
    case JT_BOOL: *out = J->a_boolean; break;
    case JT_NUM: *out = J->a_number; break;
    case JT_STR: *out = J->a_string; break;
    case JT_SYM: *out = js_intern_cstr(J, js_is_big(v) ? "bigint" : "symbol"); break;
    default: *out = jv_obj(v)->cls == C_FUNCTION ? J->a_function : J->a_object; break;
    }
    return 0;
}

static int get_prop(JS *J, jv base, jstr *key, jv *out) {
    switch (JV_TAGOF(base)) {
    case JT_OBJ: return js_get(J, jv_obj(base), key, out);
    case JT_STR: {
        if (key == J->a_length) { *out = jv_num(jv_strlen(base)); return 0; }
        jstr *s = jv_str(base); uint32_t ix;
        if (js_str_index(key, &ix) && ix < s->len) { uint16_t c[1] = { s->s[ix] }; *out = jv_fromstr(js_intern(J, js_str_new(J, c, 1))); return 0; }
        return js_get_recv(J, J->strproto, key, base, out); }
    case JT_NUM: return js_get_recv(J, J->numproto, key, base, out);
    case JT_BOOL: return js_get_recv(J, J->boolproto, key, base, out);
    case JT_SYM: return js_get_recv(J, js_is_big(base) ? J->bigproto : J->symproto, key, base, out);
    default: {
        char b[96]; kname(key, b, sizeof b);
        return js_throw(J, 4, "Cannot read property '%s' of %s", b, JV_TAGOF(base) == JT_NULL ? "null" : "undefined"); }
    }
}
static int put_prop(JS *J, jv base, jstr *key, jv v) {
    if (jv_isobj(base)) return js_put_ex(J, jv_obj(base), key, v, J->strict);
    if (JV_TAGOF(base) == JT_UNDEF || JV_TAGOF(base) == JT_NULL) {
        char b[96]; kname(key, b, sizeof b);
        return js_throw(J, 4, "Cannot set property '%s' of %s", b, JV_TAGOF(base) == JT_NULL ? "null" : "undefined");
    }
    jobj *o; if (js_to_object(J, base, &o)) return 1;
    jv *b = J->sp; js_push(J, jv_fromobj(o));
    int e = js_put_ex(J, o, key, v, J->strict);
    J->sp = b; return e;
}

static jobj *new_scope(JS *J, jobj *parent, int ext) {
    jobj *o = js_obj_new(J, 0, C_ACT);
    if (o) { o->scope = parent; o->ext = (uint8_t)ext; }
    return o;
}
static int recyclable(int flags) { return (flags & (FN_SIMPLE | FN_CLOSES | FN_ARGS | FN_GEN | FN_ASYNC | FN_DERIVED | FN_CTOR)) == FN_SIMPLE; }
static void recycle(JS *J, jobj *act) {
    if (J->npool >= JS_POOL || act->cap > 32) return;
    if (act->hidx) { js_free_index(J, act); }
    act->np = 0; act->ecount = 0; act->alen = 0; act->prim = JV_UNDEF; act->scope = 0; act->hdata = 0; act->oflags = 0;
    J->pool[J->npool++] = act;
}
static int scope_has(JS *J, jobj *s, jstr *name) {
    if (s->ext == 2 && s->cls == C_ACT) return jv_isobj(s->prim) && js_has(J, jv_obj(s->prim), name);
    return js_has(J, s, name);
}
static void lookup(JS *J, jstr *name, prop **pp, jobj **holder) {
    for (jobj *s = J->scope; s; s = s->scope) {
        if (s->cls == C_ACT && s->ext != 2) { prop *p = js_find_own(s, name); if (p) { *pp = p; *holder = s; return; } }
        else if (s == J->global) {
            prop *p = js_find_own(s, name); if (p && !s->host) { *pp = p; *holder = s; return; }
            if (js_has(J, s, name)) { *pp = 0; *holder = s; return; }
        } else if (scope_has(J, s, name)) { *pp = 0; *holder = s; return; }
    }
    *pp = 0; *holder = 0;
}
jv *js_ident_slot(JS *J, jstr *name, int write) {
    prop *p; jobj *s; lookup(J, name, &p, &s);
    if (!p && s && s == J->global && s->host && !(s->host->has && s->host->has(J, s, name)) && !(name->len == 5 && name->s[0] == 'e' && name->s[1] == 'v'))
        p = js_find_own(s, name);
    if (!p || (p->flags & PF_ACCESSOR) || p->val == JV_HOLE || (write && (p->flags & (PF_RO | PF_CONST)))) return 0;
    return &p->val;
}
static int tdz_error(JS *J, jstr *name) { char b[96]; kname(name, b, sizeof b); return js_throw(J, 2, "Cannot access '%s' before initialization", b); }
static int ident_get(JS *J, jstr *name, jv *out, jobj **holder) {
    prop *p; jobj *s; lookup(J, name, &p, &s);
    if (p) {
        if (p->flags & PF_ACCESSOR) { jv g = jv_obj(p->val)->el[0]; *out = JV_UNDEF; if (holder) *holder = s; return js_typeof_is_callable(g) ? js_call(J, g, jv_fromobj(s), 0, 0, out) : 0; }
        if (p->val == JV_HOLE) return tdz_error(J, name);
        *out = p->val; if (holder) *holder = s; return 0;
    }
    if (!s) { if (J->named && J->named(J, name, out)) return 0; char b[96]; kname(name, b, sizeof b); return js_throw(J, 2, "%s is not defined", b); }
    if (holder) *holder = s;
    return js_get(J, s->ext == 2 && s->cls == C_ACT ? jv_obj(s->prim) : s, name, out);
}
static int holder_put(JS *J, jobj *s, jstr *name, jv v) {
    if (s->cls == C_ACT && s->ext == 2) return js_put_ex(J, jv_obj(s->prim), name, v, J->strict);
    prop *p = js_find_own(s, name);
    if (p) {
        if (p->flags & PF_CONST) return js_throw(J, 4, "Assignment to constant variable.");
        if (s->cls == C_ACT) {
            if (p->val == JV_HOLE) return tdz_error(J, name);
            if (p->flags & PF_ACCESSOR) return js_throw(J, 4, "Assignment to constant variable.");
            if (!(p->flags & PF_RO)) p->val = v; else if (J->strict) return js_throw(J, 4, "Assignment to constant variable.");
            return 0;
        }
    }
    return js_put_ex(J, s, name, v, J->strict);
}
static int ident_put(JS *J, jstr *name, jv v) {
    prop *p; jobj *s; lookup(J, name, &p, &s);
    if (!s) {
        if (J->strict) { char b[96]; kname(name, b, sizeof b); return js_throw(J, 2, "%s is not defined", b); }
        return js_put_ex(J, J->global, name, v, 0);
    }
    return holder_put(J, s, name, v);
}
static jobj *var_object(JS *J) {
    jobj *s = J->scope;
    while (s && s->cls == C_ACT && s->ext) s = s->scope;
    return s ? s : J->global;
}
static int lex_init(JS *J, jstr *name, jv v) {
    jobj *s = J->scope;
    if (s->cls == C_ACT) { prop *p = js_find_own(s, name); if (p) { p->val = v; return 0; } return js_define(J, s, name, v, PF_DONTDEL); }
    prop *p = js_find_own(s, name); if (p) { p->val = v; return 0; }
    return js_define(J, s, name, v, PF_DONTDEL);
}
static int declare_lex(JS *J, jobj *s, node *lex) {
    for (node *v = lex; v; v = v->next) {
        uint8_t fl = (uint8_t)(PF_DONTDEL | (v->op == DK_CONST ? PF_CONST : 0));
        if (s == J->global) { if (js_define(J, s, v->s, JV_UNDEF, fl)) return 1; }
        else if (js_define(J, s, v->s, JV_HOLE, fl)) return 1;
    }
    return 0;
}

static int set_el(JS *J, jobj *o, uint32_t i, jv v) {
    if (i >= o->ecap) {
        uint32_t nc = i < 2 ? 2 : i + 1; jv *ne = realloc(o->el, (size_t)nc * sizeof(jv)); if (!ne) return OOM();
        J->heap_bytes += (size_t)(nc - o->ecap) * sizeof(jv); mem_track(MEM_JS, (ptrdiff_t)((size_t)(nc - o->ecap) * sizeof(jv))); o->el = ne; o->ecap = nc;
    }
    while (o->ecount <= i) o->el[o->ecount++] = JV_UNDEF;
    o->el[i] = v; return 0;
}
static jv home_of(const jobj *fo) { return fo->cls == C_FUNCTION && fo->ecount > 0 ? fo->el[0] : JV_UNDEF; }
static void define_name(JS *J, jobj *fo, jstr *key, const char *prefix) {
    jstr *nm = key;
    if ((key->h.flags & (SF_SYMBOL | SF_PRIVATE)) == SF_SYMBOL) {
        uint16_t b[130]; uint32_t n = 0; if (key->len) { b[n++] = '['; for (uint32_t i = 0; i < key->len && n < 128; i++) b[n++] = key->s[i]; b[n++] = ']'; }
        nm = js_str_new(J, b, n);
    }
    if (prefix) { jstr *pre = js_str_ascii(J, prefix); nm = js_str_concat(J, pre, nm); }
    if (nm) js_define(J, fo, J->a_name, jv_fromstr(nm), PF_RO | PF_DONTENUM);
}
static int make_closure(JS *J, node *f, jv *out) {
    jobj *scope = J->scope;
    int self_scope = f->s && !(f->flags & (FN_DECL | FN_METHOD | FN_ARROW));
    if (self_scope) {
        scope = new_scope(J, J->scope, 1);
        if (!scope) return OOM();
        js_push(J, jv_fromobj(scope));
    }
    jobj *fo = js_obj_new(J, J->funcproto, C_FUNCTION);
    if (!fo) return OOM();
    fo->code = f; fo->scope = scope;
    js_define(J, fo, J->a_length, jv_num(f->n), PF_RO | PF_DONTENUM);
    js_define(J, fo, J->a_name, jv_fromstr(f->s ? f->s : J->a_empty), PF_RO | PF_DONTENUM);
    if (self_scope) { js_define(J, scope, f->s, jv_fromobj(fo), PF_RO | PF_DONTDEL); js_pop(J, 1); }
    *out = jv_fromobj(fo); return 0;
}
static int anon_fn(const node *n) { return (n->type == N_FUNC && !n->s) || (n->type == N_CLASS && !n->s); }
static int ev_named(JS *J, node *n, jstr *name) {
    if (name && n->type == N_CLASS && !n->s) return eval_class(J, n, name);
    if (ev(J, n)) return 1;
    if (name && anon_fn(n) && jv_isobj(TOP)) define_name(J, jv_obj(TOP), name, 0);
    return 0;
}
static void bind_hoisted(JS *J, jobj *vo, node *prog, uint8_t varflags) {
    for (node *v = prog->c; v; v = v->next) if (!js_find_own(vo, v->s) && !(vo == J->global && !js_find_own(J->objproto, v->s) && js_has(J, vo, v->s))) js_define(J, vo, v->s, JV_UNDEF, varflags);
}
static int bind_funcs(JS *J, jobj *vo, node *prog, uint8_t varflags) {
    for (node *it = prog->d; it; it = it->next) {
        jv f; if (make_closure(J, it->a, &f)) return 1;
        js_define(J, vo, it->a->s, f, varflags);
    }
    return 0;
}

static int bind_name(JS *J, jstr *name, jv v, int mode) { return mode == MD_INIT ? lex_init(J, name, v) : ident_put(J, name, v); }
static int ref_target(JS *J, node *t, jv *base, jstr **key) {
    if (t->a->type == N_SUPER) {
        if (!J->fenv) return js_throw(J, 3, "'super' outside method");
        PUSH(J->fenv->prim); *base = TOP;
    } else { if (ev(J, t->a)) return 1; *base = TOP; }
    if (t->flags & MF_COMPUTED) {
        if (ev(J, t->b)) return 1;
        if (js_to_key(J, TOP, key)) return 1;
        J->sp--; js_push(J, jv_fromkey(*key));
    } else { *key = t->b->s; js_push(J, jv_fromstr(*key)); }
    return 0;
}
static int pat_next(JS *J, jv it, jv next, int *done, jv *v) {
    if (*done) { *v = JV_UNDEF; return 0; }
    if (js_iter_step(J, it, next, done, v)) { *done = 1; return 1; }
    if (*done) *v = JV_UNDEF;
    return 0;
}
static int bind_pattern(JS *J, node *t, jv v, int mode) {
    NEED(16);
    jv *base = J->sp;
    PUSH(v);
    switch (t->type) {
    case N_IDENT: if (bind_name(J, t->s, v, mode)) return 1; break;
    case N_MEMBER: { jv bv; jstr *k; if (ref_target(J, t, &bv, &k)) return 1; if (put_prop(J, bv, k, v)) return 1; break; }
    case N_DEFAULT:
        if (JV_TAGOF(v) == JT_UNDEF) { if (ev_named(J, t->b, t->a->type == N_IDENT ? t->a->s : 0)) return 1; v = TOP; }
        if (bind_pattern(J, t->a, v, mode)) return 1;
        break;
    case N_ARRPAT: {
        jv it, next; if (js_get_iterator(J, v, &it, &next)) return 1;
        PUSH(it); PUSH(next);
        int done = 0;
        for (node *e = t->a; e; e = e->next) {
            jv x;
            if (e->type == N_ELISION) { if (pat_next(J, it, next, &done, &x)) return 1; continue; }
            if (e->type == N_REST) {
                jobj *arr = js_array_new(J, 0); if (!arr) return OOM(); PUSH(jv_fromobj(arr));
                uint32_t i = 0;
                while (!done) { if (pat_next(J, it, next, &done, &x)) return 1; if (done) break; if (js_put_index(J, arr, i++, x)) return 1; }
                if (bind_pattern(J, e->a, jv_fromobj(arr), mode)) return 1;
                break;
            }
            if (pat_next(J, it, next, &done, &x)) return 1;
            PUSH(x);
            if (bind_pattern(J, e, x, mode)) { if (!done) js_iter_close(J, it); return 1; }
            J->sp--;
        }
        if (!done) js_iter_close(J, it);
        break; }
    case N_OBJPAT: {
        if (JV_TAGOF(v) == JT_UNDEF || JV_TAGOF(v) == JT_NULL) return js_throw(J, 4, "Cannot destructure '%s'", JV_TAGOF(v) == JT_NULL ? "null" : "undefined");
        jobj *used = js_array_new(J, 0); if (!used) return OOM(); PUSH(jv_fromobj(used)); uint32_t nu = 0;
        for (node *p = t->a; p; p = p->next) {
            jv *mark = J->sp;
            if (p->type == N_REST) {
                jobj *src; if (js_to_object(J, v, &src)) return 1; PUSH(jv_fromobj(src));
                jobj *o = js_obj_new(J, J->objproto, C_OBJECT); if (!o) return OOM(); PUSH(jv_fromobj(o));
                extern jobj *js_own_keys(JS *J, jobj *o, int which);
                jobj *keys = js_own_keys(J, src, 1); if (!keys) return 1; PUSH(jv_fromobj(keys));
                for (uint32_t i = 0; i < keys->alen; i++) {
                    jv kv, x; js_get_index(J, keys, i, &kv); jstr *k = jv_str(kv); int skip = 0;
                    for (uint32_t u = 0; u < nu; u++) { jv uv; js_get_index(J, used, u, &uv); if (jv_str(uv) == k) skip = 1; }
                    if (skip) continue;
                    if (js_get(J, src, k, &x)) return 1;
                    if (js_define(J, o, k, x, 0)) return 1;
                }
                if (bind_pattern(J, p->a, jv_fromobj(o), mode)) return 1;
            } else {
                jstr *k;
                if (p->flags & PP_COMPUTED) { if (ev(J, p->a)) return 1; if (js_to_key(J, TOP, &k)) return 1; }
                else if (p->a->type == N_NUM) { if (js_to_key(J, jv_num(p->a->num), &k)) return 1; }
                else k = p->a->s;
                js_put_index(J, used, nu++, jv_fromkey(k));
                jv x; if (get_prop(J, v, k, &x)) return 1;
                PUSH(x);
                if (bind_pattern(J, p->b, x, mode)) return 1;
            }
            J->sp = mark;
        }
        break; }
    default: return js_throw(J, 3, "Invalid destructuring target");
    }
    J->sp = base; return 0;
}

static jobj *env_of(jobj *s) {
    for (; s; s = s->scope) if (s->cls == C_ACT && s->hdata) return s;
    return 0;
}
int js_exec_body(JS *J, node *f, jv *ret) {
    jv *b = J->sp;
    *ret = JV_UNDEF;
    J->retval = JV_UNDEF;
    int compiled = js_bc_body(J, f, ret);
    if (compiled >= 0) return compiled;
    if (f->flags & FN_EXPRBODY) {
        if (ev(J, f->b)) { J->sp = b; return 1; }
        *ret = TOP; J->sp = b; return 0;
    }
    J->retval = JV_UNDEF;
    int r = exec_list(J, f->b);
    J->sp = b;
    if (r == X_THROW) return 1;
    if (r == X_RETURN) { *ret = J->retval; J->retval = JV_UNDEF; }
    return 0;
}
static int init_fields(JS *J, jobj *ctor, jv obj) {
    if (ctor->ecount < 2 || !jv_isobj(ctor->el[1])) return 0;
    jobj *list = jv_obj(ctor->el[1]);
    for (uint32_t i = 0; i + 1 < list->alen; i += 2) {
        jv kv, fn, v = JV_UNDEF; js_get_index(J, list, i, &kv); js_get_index(J, list, i + 1, &fn);
        jstr *k = jv_str(kv);
        if (jv_isobj(fn)) { if (js_call(J, fn, obj, 0, 0, &v)) return 1; }
        jv *b = J->sp; PUSH(v);
        uint8_t fl = k->h.flags & SF_PRIVATE ? PF_DONTENUM : 0;
        if (jv_isobj(obj) && !fl && (jv_obj(obj)->host || jv_obj(obj)->cls == C_ARRAY)) { if (js_put(J, jv_obj(obj), k, v)) return 1; }
        else if (jv_isobj(obj) && js_define(J, jv_obj(obj), k, v, fl)) return 1;
        J->sp = b;
    }
    return 0;
}
static int bind_params(JS *J, jobj *act, node *f, int argc, jv *args) {
    int i = 0;
    if (f->flags & FN_SIMPLE) {
        if (!act->np && !(f->flags & FN_DUPNAMES)) { for (node *p = f->a; p; p = p->next, i++) if (js_add_fresh(J, act, p->s, i < argc ? args[i] : JV_UNDEF, PF_DONTDEL)) return 1; return 0; }
        for (node *p = f->a; p; p = p->next, i++) if (js_define(J, act, p->s, i < argc ? args[i] : JV_UNDEF, PF_DONTDEL)) return 1;
        return 0;
    }
    for (node *p = f->a; p; p = p->next, i++) {
        if (p->type == N_REST) {
            jobj *arr = js_array_new(J, 0); if (!arr) return OOM(); PUSH(jv_fromobj(arr));
            for (int k = i; k < argc; k++) if (js_put_index(J, arr, (uint32_t)(k - i), args[k])) return 1;
            if (bind_pattern(J, p->a, jv_fromobj(arr), MD_INIT)) return 1;
            J->sp--;
        } else if (bind_pattern(J, p, i < argc ? args[i] : JV_UNDEF, MD_INIT)) return 1;
    }
    return 0;
}
static void predeclare(JS *J, jobj *act, node *t) {
    if (!t) return;
    switch (t->type) {
    case N_IDENT: if (!js_find_own(act, t->s)) js_define(J, act, t->s, JV_HOLE, PF_DONTDEL); break;
    case N_DEFAULT: case N_REST: predeclare(J, act, t->a); break;
    case N_ARRPAT: for (node *e = t->a; e; e = e->next) if (e->type != N_ELISION) predeclare(J, act, e); break;
    case N_OBJPAT: for (node *e = t->a; e; e = e->next) predeclare(J, act, e->type == N_REST ? e : e->b); break;
    }
}
static int call_script(JS *J, jobj *fo, jv self, jv nt, int argc, jv *argv, jv *ret) {
    node *f = fo->code;
    if ((f->flags & FN_LAZY) && js_parse_lazy(J, f)) return 1;
    int flags = f->flags, isnew = JV_TAGOF(nt) != JT_UNDEF;
    if ((flags & FN_CTOR) && !isnew) return js_throw(J, 4, "Class constructor %s cannot be invoked without 'new'", "");
    if (J->depth > 2500 || c_deep(J)) return js_throw(J, 1, "Maximum call stack size exceeded");
    if (TICK(J)) return halt(J);
    if (J->sp + argc + 64 >= J->stack_end) return js_throw(J, 1, "Maximum call stack size exceeded");
    jv *base = J->sp;
    PUSH(jv_fromobj(fo)); PUSH(self); PUSH(nt);
    jv *args = J->sp;
    for (int i = 0; i < argc; i++) PUSH(argv[i]);
    js_gc_safepoint(J);
    jobj *act;
    if (J->npool && recyclable(flags)) { act = J->pool[--J->npool]; act->scope = fo->scope; act->ext = 0; }
    else act = new_scope(J, fo->scope, 0);
    if (!act) { J->sp = base; return OOM(); }
    PUSH(jv_fromobj(act));
    jobj *saved_scope = J->scope, *saved_fenv = J->fenv; int saved_strict = J->strict;
    J->scope = act; J->strict = (flags & FN_STRICT) != 0;
    int e = 0;
    if (!(flags & FN_ARROW)) {
        jobj *tho = 0;
        if (J->strict || (flags & FN_CTOR)) act->prim = self;
        else if (JV_TAGOF(self) == JT_UNDEF || JV_TAGOF(self) == JT_NULL) act->prim = jv_fromobj(J->global);
        else if (!jv_isobj(self)) { if (js_to_object(J, self, &tho)) e = 1; else act->prim = jv_fromobj(tho); }
        else act->prim = self;
        act->hdata = fo;
        if (isnew) set_el(J, act, 0, nt);
        J->fenv = act;
    } else J->fenv = env_of(fo->scope);
    J->depth++;
    *ret = JV_UNDEF;
    if (!e) {
        if (!(flags & FN_SIMPLE)) for (node *p = f->a; p; p = p->next) predeclare(J, act, p);
        if (flags & FN_ARGS && !(flags & FN_ARROW)) {
            jobj *ao = js_obj_new(J, J->objproto, C_ARGUMENTS);
            if (!ao) e = OOM();
            else {
                js_define(J, act, J->a_arguments, jv_fromobj(ao), 0);
                for (int k = 0; k < argc; k++) js_define(J, ao, js_str_from_index(J, (uint32_t)k), args[k], 0);
                js_define(J, ao, J->a_length, jv_num(argc), PF_DONTENUM);
                js_define(J, ao, J->sym_iterator, jv_fromobj(J->arr_values_fn), PF_DONTENUM);
                if (J->strict) js_define(J, ao, J->a_callee, jv_fromobj(J->thrower), PF_ACCESSOR | PF_DONTENUM | PF_DONTDEL);
                else js_define(J, ao, J->a_callee, jv_fromobj(fo), PF_DONTENUM);
            }
        }
        if (!e) e = bind_params(J, act, f, argc, args);
        if (!e) {
            bind_hoisted(J, act, f, PF_DONTDEL);
            e = declare_lex(J, act, f->lex) || bind_funcs(J, act, f, PF_DONTDEL);
        }
    }
    int asyn = flags & FN_ASYNC, gen = flags & FN_GEN;
    if (!e) {
        if (gen || (asyn && (flags & FN_AWAITS))) {
            coro *co = co_new(J, act, J->fenv, f);
            if (!co) e = OOM();
            else if (gen) {
                jv pr; jobj *g = 0;
                if (!js_get(J, fo, J->a_prototype, &pr)) g = js_generator_new(J, jv_isobj(pr) ? jv_obj(pr) : asyn ? J->asyncgenproto : J->genproto, co, asyn != 0);
                if (!g) { co_free(co); e = OOM(); } else *ret = jv_fromobj(g);
            } else *ret = js_async_start(J, co);
        } else if (f->op == 1) {
            if (flags & FN_DERIVED) { jv r; e = super_call(J, argc, args, &r); }
        } else if (asyn) {
            jv r; int x = js_exec_body(J, f, &r);
            if (x && J->halted) e = 1;
            else { PUSH(x ? J->exc : r); jobj *p = js_promise_new(J); if (!p) e = OOM(); else { PUSH(jv_fromobj(p)); js_promise_settle(J, p, x, x ? J->exc : r); *ret = jv_fromobj(p); J->exc = JV_UNDEF; } }
        } else e = js_exec_body(J, f, ret);
    }
    if (asyn && !gen && e && !J->halted) {
        jv x = J->exc; PUSH(x); jobj *p = js_promise_new(J);
        if (p) { PUSH(jv_fromobj(p)); js_promise_settle(J, p, 1, x); *ret = jv_fromobj(p); e = 0; J->exc = JV_UNDEF; }
    }
    if (!e && isnew && !jv_isobj(*ret)) {
        if (act->prim == JV_HOLE) e = js_throw(J, 2, "Must call super constructor in derived class before accessing 'this' or returning from derived constructor");
        else *ret = act->prim;
    }
    J->depth--;
    J->scope = saved_scope; J->fenv = saved_fenv; J->strict = saved_strict;
    J->sp = base;
    if (recyclable(flags)) recycle(J, act);
    return e;
}
#ifndef JS_STACK_ROOM
#define JS_STACK_ROOM (5u << 20)
#endif
static void set_cs_limit(JS *J) { J->cs_limit = (uintptr_t)__builtin_frame_address(0) - JS_STACK_ROOM; }
int js_call(JS *J, jv fn, jv self, int argc, jv *argv, jv *ret) {
    if (!jv_isobj(fn) || jv_obj(fn)->cls != C_FUNCTION) return js_throw(J, 4, "not a function");
    jobj *fo = jv_obj(fn);
    if (!J->depth && !J->co) set_cs_limit(J);
    if (fo->code) return call_script(J, fo, self, JV_UNDEF, argc, argv, ret);
    if (!fo->native) return js_throw(J, 4, "not a function");
    if (J->sp + argc + 8 >= J->stack_end || c_deep(J)) return js_throw(J, 1, "Maximum call stack size exceeded");
    jv *base = J->sp;
    PUSH(fn); PUSH(self);
    jv *args = J->sp;
    for (int i = 0; i < argc; i++) PUSH(argv[i]);
    *ret = JV_UNDEF;
    J->constructing = 0; J->callee = fn;
    int e = fo->native(J, self, argc, args, ret);
    J->sp = base;
    return e;
}
int js_construct_nt(JS *J, jv fn, jv nt, int argc, jv *argv, jv *ret) {
    if (!jv_isobj(fn) || jv_obj(fn)->cls != C_FUNCTION) return js_throw(J, 4, "not a constructor");
    jobj *fo = jv_obj(fn);
    if (!J->depth && !J->co) set_cs_limit(J);
    if (fo->code ? (fo->code->flags & (FN_ARROW | FN_GEN | FN_ASYNC | FN_METHOD)) && !(fo->code->flags & FN_CTOR) : !fo->ext) return js_throw(J, 4, "not a constructor");
    jv *base = J->sp;
    PUSH(fn); PUSH(nt);
    int e;
    if (fo->code) {
        jv self = JV_HOLE;
        if (!(fo->code->flags & FN_DERIVED)) {
            jv pr; if (!jv_isobj(nt) || js_get(J, jv_obj(nt), J->a_prototype, &pr)) { J->sp = base; return 1; }
            jobj *o = js_obj_new(J, jv_isobj(pr) ? jv_obj(pr) : J->objproto, C_OBJECT);
            if (!o) { J->sp = base; return OOM(); }
            self = jv_fromobj(o); PUSH(self);
            if (init_fields(J, fo, self)) { J->sp = base; return 1; }
        }
        e = call_script(J, fo, self, nt, argc, argv, ret);
    } else {
        jv pr;
        if (!jv_isobj(nt) || js_get(J, jv_obj(nt), J->a_prototype, &pr)) { J->sp = base; return 1; }
        jobj *o = js_obj_new(J, jv_isobj(pr) ? jv_obj(pr) : J->objproto, C_OBJECT);
        if (!o) { J->sp = base; return OOM(); }
        PUSH(jv_fromobj(o));
        if (J->sp + argc + 8 >= J->stack_end) { J->sp = base; return js_throw(J, 1, "Maximum call stack size exceeded"); }
        jv *args = J->sp;
        for (int i = 0; i < argc; i++) PUSH(argv[i]);
        jv r = JV_UNDEF; J->constructing = 1; J->new_target = nt; J->callee = fn;
        e = fo->native(J, jv_fromobj(o), argc, args, &r);
        J->constructing = 0;
        if (!e) {
            if (!jv_isobj(r)) r = jv_fromobj(o);
            else if (nt != fn && jv_isobj(pr) && jv_obj(r) != o) jv_obj(r)->proto = jv_obj(pr);
            *ret = r;
        }
    }
    J->sp = base;
    return e;
}
int js_construct(JS *J, jv fn, int argc, jv *argv, jv *ret) { return js_construct_nt(J, fn, fn, argc, argv, ret); }
static int super_call(JS *J, int argc, jv *argv, jv *out) {
    jobj *env = J->fenv;
    if (!env) return js_throw(J, 3, "'super' keyword unexpected here");
    jobj *ctor = env->hdata;
    if (env->prim != JV_HOLE) return js_throw(J, 2, "Super constructor may only be called once");
    jv parent = ctor->proto ? jv_fromobj(ctor->proto) : JV_NULL, r;
    if (js_construct_nt(J, parent, env->ecount ? env->el[0] : jv_fromobj(ctor), argc, argv, &r)) return 1;
    env->prim = r; *out = r;
    return init_fields(J, ctor, r);
}

static int compare(JS *J, jv a, jv b, int leftfirst, int *res) {
    jv pa, pb;
    if (leftfirst) { if (js_to_primitive(J, a, 1, &pa)) return 1; js_push(J, pa); if (js_to_primitive(J, b, 1, &pb)) return 1; js_pop(J, 1); }
    else { if (js_to_primitive(J, b, 1, &pb)) return 1; js_push(J, pb); if (js_to_primitive(J, a, 1, &pa)) return 1; js_pop(J, 1); }
    if (jv_isstr(pa) && jv_isstr(pb)) {
        jstr *x = jv_str(pa), *y = jv_str(pb);
        uint32_t m = x->len < y->len ? x->len : y->len;
        for (uint32_t i = 0; i < m; i++) if (x->s[i] != y->s[i]) { *res = x->s[i] < y->s[i]; return 0; }
        *res = x->len < y->len; return 0;
    }
    if (js_is_big(pa) || js_is_big(pb)) return js_big_compare(J, pa, pb, res);
    double x, y;
    if (js_to_number(J, pa, &x) || js_to_number(J, pb, &y)) return 1;
    if (x != x || y != y) { *res = -1; return 0; }
    *res = x < y; return 0;
}
static int instance_of(JS *J, jv v, jv ctor, int *res) {
    if (!jv_isobj(ctor)) return js_throw(J, 4, "Right-hand side of 'instanceof' is not callable");
    jv hi; if (js_get(J, jv_obj(ctor), J->sym_hasinstance, &hi)) return 1;
    if (jv_isobj(hi) && js_typeof_is_callable(hi)) { jv r; if (js_call(J, hi, ctor, 1, &v, &r)) return 1; *res = js_to_boolean(r); return 0; }
    if (jv_obj(ctor)->cls != C_FUNCTION) return js_throw(J, 4, "Right-hand side of 'instanceof' is not callable");
    *res = 0;
    if (!jv_isobj(v)) return 0;
    if (jv_obj(ctor)->cls == C_FUNCTION) ctor = jv_fromobj(js_bound_target(jv_obj(ctor)));
    jv pr; if (js_get(J, jv_obj(ctor), J->a_prototype, &pr)) return 1;
    if (!jv_isobj(pr)) return js_throw(J, 4, "Function has non-object prototype in instanceof check");
    for (jobj *o = jv_obj(v)->proto; o; o = o->proto) if (o == jv_obj(pr)) { *res = 1; return 0; }
    return 0;
}
static int binop_num(int op, double x, double y, jv *out) {
    switch (op) {
    case OP_ADD: *out = jv_num(x + y); return 1;
    case OP_SUB: *out = jv_num(x - y); return 1;
    case OP_MUL: *out = jv_num(x * y); return 1;
    case OP_DIV: *out = jv_num(x / y); return 1;
    case OP_MOD:
        if (x > 0 && x <= 2147483647.0 && y > 0 && y <= 2147483647.0 && x == (double)(int32_t)x && y == (double)(int32_t)y) *out = jv_num((double)((int32_t)x % (int32_t)y));
        else *out = jv_num(isinf(y) && !isinf(x) ? x : fmod(x, y));
        return 1;
    case OP_LT: *out = jv_bool(x < y); return 1;
    case OP_GT: *out = jv_bool(x > y); return 1;
    case OP_LE: *out = jv_bool(x <= y); return 1;
    case OP_GE: *out = jv_bool(x >= y); return 1;
    case OP_EQ: case OP_SEQ: *out = jv_bool(x == y); return 1;
    case OP_NE: case OP_SNE: *out = jv_bool(x != y); return 1;
    case OP_AND: *out = jv_num((double)(to_int32(x) & to_int32(y))); return 1;
    case OP_OR: *out = jv_num((double)(to_int32(x) | to_int32(y))); return 1;
    case OP_XOR: *out = jv_num((double)(to_int32(x) ^ to_int32(y))); return 1;
    case OP_SHL: *out = jv_num((double)(int32_t)((uint32_t)to_int32(x) << (to_uint32(y) & 31))); return 1;
    case OP_SHR: *out = jv_num((double)(to_int32(x) >> (to_uint32(y) & 31))); return 1;
    case OP_USHR: *out = jv_num((double)(to_uint32(x) >> (to_uint32(y) & 31))); return 1;
    default: return 0;
    }
}
static int binop(JS *J, int op, jv a, jv b, jv *out) {
    double x, y; int r;
    if (jv_isnum(a) && jv_isnum(b) && binop_num(op, jv_dbl(a), jv_dbl(b), out)) return 0;
    switch (op) {
    case OP_ADD: {
        jv pa, pb;
        if (jv_isnum(a) && jv_isnum(b)) { *out = jv_num(jv_dbl(a) + jv_dbl(b)); return 0; }
        if (js_to_primitive(J, a, 0, &pa)) return 1;
        js_push(J, pa);
        if (js_to_primitive(J, b, 0, &pb)) return 1;
        js_push(J, pb);
        if (jv_isstr(pa) || jv_isstr(pb)) {
            jv va = pa, vb = pb; jstr *t;
            if (!jv_isstr(va)) { if (js_to_string(J, va, &t)) return 1; va = jv_fromstr(t); }
            js_push(J, va);
            if (!jv_isstr(vb)) { if (js_to_string(J, vb, &t)) return 1; vb = jv_fromstr(t); }
            js_push(J, vb);
            if (js_concat(J, va, vb, out)) return js_throw(J, 1, "Invalid string length");
            js_pop(J, 4); return 0;
        }
        if (js_is_big(pa) || js_is_big(pb)) { if (js_big_binop(J, op, pa, pb, out)) return 1; js_pop(J, 2); return 0; }
        if (js_to_number(J, pa, &x) || js_to_number(J, pb, &y)) return 1;
        js_pop(J, 2); *out = jv_num(x + y); return 0; }
    case OP_SUB: case OP_MUL: case OP_DIV: case OP_MOD: case OP_EXP:
        if (!jv_isnum(a) || !jv_isnum(b)) { jv pa = a, pb = b; if (jv_isobj(a) && js_to_primitive(J, a, 1, &pa)) return 1; js_push(J, pa); if (jv_isobj(b) && js_to_primitive(J, b, 1, &pb)) return 1; js_pop(J, 1);
            if (js_is_big(pa) || js_is_big(pb)) return js_big_binop(J, op, pa, pb, out); a = pa; b = pb; }
        if (js_to_number(J, a, &x)) return 1;
        js_push(J, jv_num(x));
        if (js_to_number(J, b, &y)) return 1;
        js_pop(J, 1);
        *out = jv_num(op == OP_SUB ? x - y : op == OP_MUL ? x * y : op == OP_DIV ? x / y : op == OP_EXP ? (isnan(y) || (fabs(x) == 1 && isinf(y)) ? NAN : pow(x, y)) : (isinf(y) && !isinf(x) ? x : fmod(x, y)));
        return 0;
    case OP_SHL: case OP_SHR: case OP_USHR: case OP_AND: case OP_OR: case OP_XOR: {
        if (!jv_isnum(a) || !jv_isnum(b)) { jv pa = a, pb = b; if (jv_isobj(a) && js_to_primitive(J, a, 1, &pa)) return 1; js_push(J, pa); if (jv_isobj(b) && js_to_primitive(J, b, 1, &pb)) return 1; js_pop(J, 1);
            if (js_is_big(pa) || js_is_big(pb)) return js_big_binop(J, op, pa, pb, out); a = pa; b = pb; }
        if (js_to_number(J, a, &x)) return 1;
        if (js_to_number(J, b, &y)) return 1;
        int32_t l = to_int32(x); uint32_t sh = to_uint32(y) & 31;
        switch (op) {
        case OP_SHL: *out = jv_num((double)(int32_t)((uint32_t)l << sh)); break;
        case OP_SHR: *out = jv_num((double)(l >> sh)); break;
        case OP_USHR: *out = jv_num((double)((uint32_t)l >> sh)); break;
        case OP_AND: *out = jv_num((double)(l & to_int32(y))); break;
        case OP_OR: *out = jv_num((double)(l | to_int32(y))); break;
        default: *out = jv_num((double)(l ^ to_int32(y))); break;
        }
        return 0; }
    case OP_LT: if (compare(J, a, b, 1, &r)) return 1; *out = jv_bool(r == 1); return 0;
    case OP_GT: if (compare(J, b, a, 0, &r)) return 1; *out = jv_bool(r == 1); return 0;
    case OP_LE: if (compare(J, b, a, 0, &r)) return 1; *out = jv_bool(r == 0); return 0;
    case OP_GE: if (compare(J, a, b, 1, &r)) return 1; *out = jv_bool(r == 0); return 0;
    case OP_EQ: if (js_loose_equals(J, a, b, &r)) return 1; *out = jv_bool(r); return 0;
    case OP_NE: if (js_loose_equals(J, a, b, &r)) return 1; *out = jv_bool(!r); return 0;
    case OP_SEQ: *out = jv_bool(js_strict_equals(a, b)); return 0;
    case OP_SNE: *out = jv_bool(!js_strict_equals(a, b)); return 0;
    case OP_INSTANCEOF: if (instance_of(J, a, b, &r)) return 1; *out = jv_bool(r); return 0;
    case OP_IN: {
        if (!jv_isobj(b)) return js_throw(J, 4, "Cannot use 'in' operator on a non-object");
        jstr *k; if (js_to_key(J, a, &k)) return 1;
        *out = jv_bool(js_has(J, jv_obj(b), k)); return 0; }
    }
    return js_throw(J, -1, "bad operator");
}

static int eval_class(JS *J, node *c, jstr *infer) {
    NEED(32);
    jv *base = J->sp;
    jobj *scope = new_scope(J, J->scope, 1); if (!scope) return OOM();
    PUSH(jv_fromobj(scope));
    jobj *saved_scope = J->scope; int saved_strict = J->strict;
    J->scope = scope; J->strict = 1;
    int e = 1;
    jstr *name = c->s ? c->s : infer;
    if (c->s) js_define(J, scope, c->s, JV_HOLE, PF_CONST | PF_DONTDEL);
    jobj *pproto = J->objproto, *cparent = J->funcproto;
    if (c->a) {
        if (ev(J, c->a)) goto done;
        if (JV_TAGOF(TOP) == JT_NULL) pproto = 0;
        else {
            if (!jv_isobj(TOP) || jv_obj(TOP)->cls != C_FUNCTION) { js_throw(J, 4, "Class extends value is not a constructor or null"); goto done; }
            cparent = jv_obj(TOP);
            jv pp; if (js_get(J, cparent, J->a_prototype, &pp)) goto done;
            if (jv_isobj(pp)) pproto = jv_obj(pp); else if (JV_TAGOF(pp) == JT_NULL) pproto = 0; else { js_throw(J, 4, "Class extends value does not have valid prototype property"); goto done; }
            PUSH(pp);
        }
    }
    jobj *proto = js_obj_new(J, pproto, C_OBJECT); if (!proto) { OOM(); goto done; }
    PUSH(jv_fromobj(proto));
    jv ctor; if (make_closure(J, c->b, &ctor)) goto done;
    PUSH(ctor);
    jobj *co = jv_obj(ctor);
    co->proto = cparent;
    if (name) define_name(J, co, name, 0);
    if (set_el(J, co, 0, jv_fromobj(proto))) goto done;
    js_define(J, co, J->a_prototype, jv_fromobj(proto), PF_RO | PF_DONTENUM | PF_DONTDEL);
    js_define(J, proto, J->a_constructor, ctor, PF_DONTENUM);
    jobj *fields = 0, *statics = js_array_new(J, 0); if (!statics) goto done;
    PUSH(jv_fromobj(statics)); uint32_t ns = 0, nf = 0;
    for (node *m = c->c; m; m = m->next) {
        jv *mark = J->sp;
        jobj *target = (m->flags & CM_STATIC) ? co : proto;
        if (m->flags & CM_BLOCK) {
            jv fn; if (make_closure(J, m->b, &fn)) goto done;
            set_el(J, jv_obj(fn), 0, ctor);
            js_put_index(J, statics, ns++, JV_UNDEF); js_put_index(J, statics, ns++, fn); continue;
        }
        jstr *k;
        if (m->flags & CM_COMPUTED) { if (ev(J, m->a)) goto done; if (js_to_key(J, TOP, &k)) goto done; J->sp = mark; }
        else if (m->a->type == N_NUM) { if (js_to_key(J, jv_num(m->a->num), &k)) goto done; }
        else k = m->a->s;
        PUSH(jv_fromkey(k));
        if (m->flags & CM_FIELD) {
            jv fn = JV_UNDEF;
            if (m->b) { if (make_closure(J, m->b, &fn)) goto done; set_el(J, jv_obj(fn), 0, jv_fromobj(target)); }
            PUSH(fn);
            if (m->flags & CM_STATIC) { js_put_index(J, statics, ns++, jv_fromkey(k)); js_put_index(J, statics, ns++, fn); }
            else {
                if (!fields) { fields = js_array_new(J, 0); if (!fields) goto done; if (set_el(J, co, 1, jv_fromobj(fields))) goto done; }
                js_put_index(J, fields, nf++, jv_fromkey(k)); js_put_index(J, fields, nf++, fn);
            }
        } else {
            jv fn; if (make_closure(J, m->b, &fn)) goto done;
            PUSH(fn);
            if (set_el(J, jv_obj(fn), 0, jv_fromobj(target))) goto done;
            define_name(J, jv_obj(fn), k, (m->flags & CM_GET) ? "get " : (m->flags & CM_SET) ? "set " : 0);
            uint8_t fl = PF_DONTENUM;
            if ((k->h.flags & SF_PRIVATE) && !(m->flags & (CM_GET | CM_SET))) fl |= PF_CONST;
            if (m->flags & (CM_GET | CM_SET)) { if (js_define_accessor(J, target, k, fn, (m->flags & CM_SET) != 0, fl)) goto done; }
            else if (js_define(J, target, k, fn, fl)) goto done;
        }
        J->sp = mark;
    }
    if (c->s) lex_init(J, c->s, ctor);
    for (uint32_t i = 0; i + 1 < ns; i += 2) {
        jv kv, fn, v = JV_UNDEF; js_get_index(J, statics, i, &kv); js_get_index(J, statics, i + 1, &fn);
        if (jv_isobj(fn)) { if (js_call(J, fn, ctor, 0, 0, &v)) goto done; }
        if (JV_TAGOF(kv) != JT_UNDEF) { jv *mark = J->sp; PUSH(v); jstr *k = jv_str(kv); if (js_define(J, co, k, v, k->h.flags & SF_PRIVATE ? PF_DONTENUM : 0)) goto done; J->sp = mark; }
    }
    e = 0;
done:
    J->scope = saved_scope; J->strict = saved_strict;
    if (e) return 1;
    J->sp = base; PUSH(ctor); return 0;
}

static int collect_arg(JS *J, void *ud, jv v) { jobj *a = ud; if (a->alen > 48000) return js_throw(J, 1, "Too many arguments"); return js_put_index(J, a, a->alen, v); }
static int ev_args(JS *J, node *a, int *argc) {
    jv *first = J->sp; int spread = 0;
    for (node *p = a; p; p = p->next) if (p->type == N_SPREAD) spread = 1;
    if (!spread) {
        for (; a; a = a->next) { NEED(4); if (ev(J, a)) return 1; }
        *argc = (int)(J->sp - first); return 0;
    }
    jobj *tmp = js_array_new(J, 0); if (!tmp) return OOM(); PUSH(jv_fromobj(tmp));
    for (; a; a = a->next) {
        NEED(4);
        if (ev(J, a->type == N_SPREAD ? a->a : a)) return 1;
        if (a->type == N_SPREAD ? js_iterate(J, TOP, collect_arg, tmp) : collect_arg(J, tmp, TOP)) return 1;
        J->sp--;
    }
    uint32_t n = tmp->alen;
    if (J->sp + n + 8 >= J->stack_end) return js_throw(J, 1, "Maximum call stack size exceeded");
    for (uint32_t i = 0; i < n; i++) { jv x; js_get_index(J, tmp, i, &x); J->sp[i] = x; }
    memmove(J->sp - 1, J->sp, (size_t)n * sizeof(jv)); J->sp += (int)n - 1;
    *argc = (int)n; return 0;
}
static int new_regexp(JS *J, node *n, jv *out) {
    jv args[2] = { jv_fromstr(n->s), jv_fromstr(n->s2) };
    return js_construct(J, jv_fromobj(J->ctor_regexp), 2, args, out);
}
static int template_object(JS *J, node *n, jv *out) {
    char key[40]; snprintf(key, sizeof key, "tpl:%p", (void *)n);
    jstr *k = js_intern_cstr(J, key); k->h.flags |= SF_PERM;
    prop *p = js_find_own(J->keep, k); if (p) { *out = p->val; return 0; }
    jobj *cooked = js_array_new(J, 0); if (!cooked) return OOM(); PUSH(jv_fromobj(cooked));
    jobj *raw = js_array_new(J, 0); if (!raw) return OOM(); PUSH(jv_fromobj(raw));
    uint32_t i = 0;
    for (node *s = n->a; s; s = s->next, i++) { js_put_index(J, cooked, i, s->s ? jv_fromstr(s->s) : JV_UNDEF); js_put_index(J, raw, i, jv_fromstr(s->s2)); }
    js_define_cstr(J, cooked, "raw", jv_fromobj(raw), PF_DONTENUM | PF_RO);
    if (js_define(J, J->keep, k, jv_fromobj(cooked), 0)) return 1;
    J->sp -= 2; *out = jv_fromobj(cooked); return 0;
}
static int finish_call(JS *J, node *n, jv *base, jv fn, jv self, jstr *k) {
    int argc = 0; jv v;
    jv *args = J->sp;
    if (ev_args(J, n->b, &argc)) return 1;
    if (!js_typeof_is_callable(fn)) {
        char b[96]; if (k) kname(k, b, sizeof b); else snprintf(b, sizeof b, "expression");
        return js_throw(J, 4, "%s is not a function", b);
    }
    jobj *fo = jv_obj(fn);
    if (n->a->type == N_IDENT && fo->native == js_eval_native && argc >= 1 && jv_isstr(args[0])) {
        if (js_eval_string(J, jv_str(args[0]), &v, 1)) return 1;
    } else if (js_call(J, fn, self, argc, args, &v)) return 1;
    J->sp = base; PUSH(v); return 0;
}
static int ev_call(JS *J, node *n) {
    node *c = n->a; jv self = JV_UNDEF, fn; jstr *k = 0;
    jv *base = J->sp;
    if (c->type == N_MEMBER) {
        jv bv;
        if (c->a->type == N_SUPER) {
            if (!J->fenv) return js_throw(J, 3, "'super' keyword unexpected here");
            jv home = home_of((jobj *)J->fenv->hdata);
            if (c->flags & MF_COMPUTED) { if (ev(J, c->b)) return 1; if (js_to_key(J, TOP, &k)) return 1; J->sp--; } else k = c->b->s;
            jobj *hp = jv_isobj(home) ? jv_obj(home)->proto : 0;
            self = J->fenv->prim; if (self == JV_HOLE) return js_throw(J, 2, "Must call super constructor before accessing 'this'");
            if (hp) { if (js_get_recv(J, hp, k, self, &fn)) return 1; } else fn = JV_UNDEF;
        } else {
            if (ev(J, c->a)) return 1;
            bv = TOP;
            if ((c->flags & MF_OPT) && (JV_TAGOF(bv) == JT_UNDEF || JV_TAGOF(bv) == JT_NULL)) { J->shorting = 1; return 1; }
            if (c->flags & MF_COMPUTED) { if (ev(J, c->b)) return 1; if (js_to_key(J, TOP, &k)) return 1; J->sp--; } else k = c->b->s;
            if (get_prop(J, bv, k, &fn)) return 1;
            self = bv;
        }
        J->sp = base; PUSH(fn); PUSH(self);
    } else if (c->type == N_IDENT) {
        jobj *holder = 0; k = c->s;
        if (ident_get(J, c->s, &fn, &holder)) return 1;
        if (holder && holder->cls == C_ACT && holder->ext == 2) self = holder->prim;
        PUSH(fn); PUSH(self);
    } else {
        if (ev(J, c)) return 1;
        fn = TOP; PUSH(self);
    }
    if ((n->flags & MF_OPT) && (JV_TAGOF(fn) == JT_UNDEF || JV_TAGOF(fn) == JT_NULL)) { J->shorting = 1; return 1; }
    return finish_call(J, n, base, fn, self, k);
}
static int ev_await(JS *J, jv v, jv *out) {
    if (J->co) {
        jv sent; int m = co_yield_(J, CO_AWAIT, v, &sent);
        if (m == RS_THROW) { J->exc = sent; return 1; }
        *out = sent; return 0;
    }
    jobj *p = js_promise_of(J, v); if (!p) return 1;
    jv *b = J->sp; PUSH(jv_fromobj(p));
    js_run_jobs(J);
    J->sp = b;
    int st = p->ecount > 0 ? (int)jv_dbl(p->el[0]) : 0;
    if (st == 2) { J->exc = p->el[1]; return 1; }
    *out = st == 1 ? p->el[1] : JV_UNDEF; return 0;
}
static int ev_delegate(JS *J, jv src) {
    int asyn = J->co && J->fenv && ((jobj *)J->fenv->hdata)->code && (((jobj *)J->fenv->hdata)->code->flags & FN_ASYNC);
    jv it, next;
    if (asyn) {
        jv m; if (get_prop(J, src, J->sym_asynciterator, &m)) return 1;
        if (jv_isobj(m)) { if (js_call(J, m, src, 0, 0, &it)) return 1; PUSH(it); if (get_prop(J, it, J->a_next, &next)) return 1; J->sp--; }
        else if (js_get_iterator(J, src, &it, &next)) return 1;
    } else if (js_get_iterator(J, src, &it, &next)) return 1;
    jv *b = J->sp; PUSH(it); PUSH(next);
    int mode = RS_NEXT; jv sent = JV_UNDEF;
    for (;;) {
        jv r, m = next;
        if (mode == RS_THROW) { if (get_prop(J, it, js_intern_cstr(J, "throw"), &m)) return 1; if (!jv_isobj(m)) { js_iter_close(J, it); return js_throw(J, 4, "The iterator does not provide a 'throw' method"); } }
        else if (mode == RS_RETURN) { if (get_prop(J, it, J->a_return, &m)) return 1; if (!jv_isobj(m)) { J->retval = sent; J->returning = 1; J->sp = b; return 1; } }
        if (js_call(J, m, it, 1, &sent, &r)) return 1;
        PUSH(r);
        if (asyn) { jv rr; if (ev_await(J, r, &rr)) return 1; r = rr; TOP = r; }
        if (!jv_isobj(r)) return js_throw(J, 4, "Iterator result is not an object");
        jv done, val;
        if (js_get(J, jv_obj(r), J->a_done, &done) || js_get(J, jv_obj(r), J->a_value, &val)) return 1;
        TOP = val;
        if (js_to_boolean(done)) {
            if (mode == RS_RETURN) { J->retval = val; J->returning = 1; J->sp = b; return 1; }
            J->sp = b; PUSH(val); return 0;
        }
        mode = co_yield_(J, CO_YIELD, val, &sent);
        J->sp--;
    }
}
static int ev_(JS *J, node *n);
static int ev(JS *J, node *n) {
    if (++J->edepth > 30000 || c_deep(J)) { J->edepth--; return js_throw(J, 1, "Maximum call stack size exceeded"); }
    int r = ev_(J, n); J->edepth--; return r;
}
static int ev_member(JS *J, node *n) {
    jv v; jstr *k;
    if (n->a->type == N_SUPER) {
        if (!J->fenv) return js_throw(J, 3, "'super' keyword unexpected here");
        jv home = home_of((jobj *)J->fenv->hdata);
        if (n->flags & MF_COMPUTED) { if (ev(J, n->b)) return 1; if (js_to_key(J, TOP, &k)) return 1; J->sp--; } else k = n->b->s;
        jobj *hp = jv_isobj(home) ? jv_obj(home)->proto : 0;
        if (!hp) { PUSH(JV_UNDEF); return 0; }
        if (js_get_recv(J, hp, k, J->fenv->prim, &v)) return 1;
        PUSH(v); return 0;
    }
    if (ev(J, n->a)) return 1;
    if ((n->flags & MF_OPT) && (JV_TAGOF(TOP) == JT_UNDEF || JV_TAGOF(TOP) == JT_NULL)) { J->shorting = 1; return 1; }
    if (n->flags & MF_COMPUTED) {
        if (ev(J, n->b)) return 1;
        jv base = J->sp[-2], idx = TOP;
        if (jv_isobj(base) && jv_obj(base)->cls == C_ARRAY && jv_isnum(idx)) {
            double d = jv_dbl(idx); jobj *ao = jv_obj(base);
            if (d >= 0 && d < ao->ecount && d == (double)(uint32_t)d && ao->el[(uint32_t)d] != JV_HOLE) { J->sp -= 2; PUSH(ao->el[(uint32_t)d]); return 0; }
        }
        if (jv_isobj(base) && jv_isnum(idx) && js_typed_get(jv_obj(base), jv_dbl(idx), &v)) { J->sp -= 2; PUSH(v); return 0; }
        if (js_to_key(J, idx, &k)) return 1;
        J->sp--;
    } else k = n->b->s;
    if (get_prop(J, TOP, k, &v)) return 1;
    TOP = v; return 0;
}
static int ev_object(JS *J, node *n) {
    jobj *o = js_obj_new(J, J->objproto, C_OBJECT); if (!o) return OOM();
    PUSH(jv_fromobj(o));
    for (node *p = n->a; p; p = p->next) {
        jv *mark = J->sp;
        if (p->flags & PP_SPREAD) {
            if (ev(J, p->a)) return 1;
            if (JV_TAGOF(TOP) != JT_UNDEF && JV_TAGOF(TOP) != JT_NULL) {
                jobj *src; if (js_to_object(J, TOP, &src)) return 1; TOP = jv_fromobj(src);
                extern jobj *js_own_keys(JS *J, jobj *o, int which);
                jobj *keys = js_own_keys(J, src, 1); if (!keys) return 1; PUSH(jv_fromobj(keys));
                for (uint32_t i = 0; i < keys->alen; i++) {
                    jv kv, x; js_get_index(J, keys, i, &kv);
                    if (js_get(J, src, jv_str(kv), &x)) return 1;
                    if (js_define(J, o, jv_str(kv), x, 0)) return 1;
                }
            }
            J->sp = mark; continue;
        }
        jstr *k;
        if (p->flags & PP_COMPUTED) { if (ev(J, p->a)) return 1; if (js_to_key(J, TOP, &k)) return 1; TOP = jv_fromkey(k); }
        else if (p->a->type == N_NUM) { if (js_to_key(J, jv_num(p->a->num), &k)) return 1; } else k = p->a->s;
        if (p->flags & PP_PROTO) { if (ev(J, p->b)) return 1; if (jv_isobj(TOP)) o->proto = jv_obj(TOP); else if (JV_TAGOF(TOP) == JT_NULL) o->proto = 0; J->sp = mark; continue; }
        if (p->flags & (PP_GET | PP_SET | PP_METHOD)) {
            if (ev(J, p->b)) return 1;
            jobj *fo = jv_obj(TOP);
            if (set_el(J, fo, 0, jv_fromobj(o))) return 1;
            define_name(J, fo, k, (p->flags & PP_GET) ? "get " : (p->flags & PP_SET) ? "set " : 0);
            if (p->flags & PP_METHOD ? js_define(J, o, k, TOP, 0) : js_define_accessor(J, o, k, TOP, (p->flags & PP_SET) != 0, 0)) return 1;
        } else {
            if (ev_named(J, p->b, k)) return 1;
            if (js_define(J, o, k, TOP, 0)) return 1;
        }
        J->sp = mark;
    }
    return 0;
}
static int ev_assign(JS *J, node *n) {
    node *t = n->a; jv v, a;
    int logical = n->op == OP_LAND || n->op == OP_LOR || n->op == OP_NULLISH;
    #define KEEP(x) (n->op == OP_LAND ? !js_to_boolean(x) : n->op == OP_LOR ? js_to_boolean(x) : (JV_TAGOF(x) != JT_UNDEF && JV_TAGOF(x) != JT_NULL))
    if (t->type == N_IDENT) {
        prop *p; jobj *h; lookup(J, t->s, &p, &h);
        if (n->op) { if (ident_get(J, t->s, &a, 0)) return 1; PUSH(a); if (logical) { if (KEEP(a)) return 0; J->sp--; } }
        if (logical || !n->op ? ev_named(J, n->b, t->s) : ev(J, n->b)) return 1;
        if (n->op && !logical) { if (binop(J, n->op, J->sp[-2], J->sp[-1], &v)) return 1; J->sp -= 2; PUSH(v); }
        return h ? holder_put(J, h, t->s, TOP) : ident_put(J, t->s, TOP);
    }
    if (t->type == N_MEMBER) {
        jv bv, *base = J->sp; jstr *k;
        if (ref_target(J, t, &bv, &k)) return 1;
        if (n->op) { if (get_prop(J, bv, k, &a)) return 1; PUSH(a); if (logical) { if (KEEP(a)) { J->sp = base; PUSH(a); return 0; } J->sp--; } }
        if (ev(J, n->b)) return 1;
        if (n->op && !logical) { if (binop(J, n->op, J->sp[-2], J->sp[-1], &v)) return 1; J->sp -= 2; PUSH(v); }
        v = TOP;
        if (put_prop(J, bv, k, v)) return 1;
        J->sp = base; PUSH(v); return 0;
    }
    if (t->type == N_ARRPAT || t->type == N_OBJPAT) {
        if (ev(J, n->b)) return 1;
        return bind_pattern(J, t, TOP, MD_ASSIGN);
    }
    return js_throw(J, 2, "Invalid left-hand side in assignment");
    #undef KEEP
}
static int ev_(JS *J, node *n) {
    NEED(8);
    jv v, a;
    switch (n->type) {
    case N_NUM: if (n->s) { if (js_big_literal(J, n->s, &v)) return 1; PUSH(v); return 0; } PUSH(jv_num(n->num)); return 0;
    case N_STR: PUSH(jv_fromstr(n->s)); return 0;
    case N_NULL: PUSH(JV_NULL); return 0;
    case N_TRUE: PUSH(JV_TRUE); return 0;
    case N_FALSE: PUSH(JV_FALSE); return 0;
    case N_THIS:
        if (!J->fenv) { PUSH(J->this_v); return 0; }
        if (J->fenv->prim == JV_HOLE) return js_throw(J, 2, "Must call super constructor in derived class before accessing 'this'");
        PUSH(J->fenv->prim); return 0;
    case N_IDENT: if (ident_get(J, n->s, &v, 0)) return 1; PUSH(v); return 0;
    case N_REGEX: if (new_regexp(J, n, &v)) return 1; PUSH(v); return 0;
    case N_FUNC: if (make_closure(J, n, &v)) return 1; PUSH(v); return 0;
    case N_CLASS: return eval_class(J, n, 0);
    case N_ARRAY: {
        jobj *arr = js_array_new(J, 0); if (!arr) return OOM();
        PUSH(jv_fromobj(arr)); uint32_t i = 0;
        for (node *e = n->a; e; e = e->next) {
            if (e->type == N_ELISION) { i++; if (i > arr->alen) arr->alen = i; continue; }
            if (e->type == N_SPREAD) {
                if (ev(J, e->a)) return 1;
                jv it, next; if (js_get_iterator(J, TOP, &it, &next)) return 1;
                PUSH(it); PUSH(next); int done = 0;
                for (;;) { jv x; if (js_iter_step(J, it, next, &done, &x)) return 1; if (done) break; if (js_put_index(J, arr, i++, x)) return 1; if (i > 10000000u) return js_throw(J, 1, "Invalid array length"); }
                J->sp -= 3; continue;
            }
            if (ev(J, e)) return 1;
            if (js_put_index(J, arr, i++, TOP)) return 1;
            J->sp--;
        }
        if (arr->alen < i) arr->alen = i;
        return 0; }
    case N_OBJECT: return ev_object(J, n);
    case N_TEMPLATE: {
        jstr *acc = n->a->s;
        PUSH(jv_fromstr(acc));
        node *s = n->a->next;
        for (node *e = n->b; e; e = e->next, s = s->next) {
            if (ev(J, e)) return 1;
            jstr *x; if (jv_issym(TOP) && !js_is_big(TOP)) return js_throw(J, 4, "Cannot convert a Symbol value to a string");
            if (js_to_string(J, TOP, &x)) return 1;
            TOP = jv_fromstr(x);
            jstr *c = js_str_concat(J, jv_str(J->sp[-2]), x); if (!c) return js_throw(J, 1, "Invalid string length");
            J->sp[-2] = jv_fromstr(c); J->sp--;
            if (s && s->s && s->s->len) { c = js_str_concat(J, jv_str(TOP), s->s); if (!c) return js_throw(J, 1, "Invalid string length"); TOP = jv_fromstr(c); }
        }
        return 0; }
    case N_TAGGED: {
        node *tag = n->a, *t = n->b; jv self = JV_UNDEF, fn; jv *base = J->sp;
        if (tag->type == N_MEMBER && tag->a->type != N_SUPER) {
            jstr *k; if (ev(J, tag->a)) return 1; self = TOP;
            if (tag->flags & MF_COMPUTED) { if (ev(J, tag->b)) return 1; if (js_to_key(J, TOP, &k)) return 1; J->sp--; } else k = tag->b->s;
            if (get_prop(J, self, k, &fn)) return 1;
        } else { if (ev(J, tag)) return 1; fn = TOP; }
        PUSH(fn);
        if (template_object(J, t, &v)) return 1;
        jv *args = J->sp; PUSH(v); int argc = 1;
        for (node *e = t->b; e; e = e->next, argc++) if (ev(J, e)) return 1;
        if (js_call(J, fn, self, argc, args, &v)) return 1;
        J->sp = base; PUSH(v); return 0; }
    case N_SEQ: if (ev(J, n->a)) return 1; J->sp--; return ev(J, n->b);
    case N_COND: if (ev(J, n->a)) return 1; { int t = js_to_boolean(TOP); J->sp--; return ev(J, t ? n->b : n->c); }
    case N_LOGAND: case N_LOGOR:
        if (ev(J, n->a)) return 1;
        if (js_to_boolean(TOP) == (n->type == N_LOGOR)) return 0;
        J->sp--; return ev(J, n->b);
    case N_NULLISH:
        if (ev(J, n->a)) return 1;
        if (JV_TAGOF(TOP) != JT_UNDEF && JV_TAGOF(TOP) != JT_NULL) return 0;
        J->sp--; return ev(J, n->b);
    case N_MEMBER: return ev_member(J, n);
    case N_CALL: return ev_call(J, n);
    case N_OPTCHAIN: {
        jv *b = J->sp; jobj *sc = J->scope;
        if (ev(J, n->a)) { if (!J->shorting) return 1; J->shorting = 0; J->sp = b; J->scope = sc; PUSH(JV_UNDEF); }
        return 0; }
    case N_SUPERCALL: {
        jv *b = J->sp; int argc = 0;
        jv *args = J->sp;
        if (ev_args(J, n->a, &argc)) return 1;
        if (super_call(J, argc, args, &v)) return 1;
        J->sp = b; PUSH(v); return 0; }
    case N_NEWTARGET: PUSH(J->fenv && J->fenv->ecount ? J->fenv->el[0] : JV_UNDEF); return 0;
    case N_NEW: {
        jv *base = J->sp; int argc = 0;
        if (ev(J, n->a)) return 1;
        jv fn = TOP; jv *args = J->sp;
        if (ev_args(J, n->b, &argc)) return 1;
        if (!jv_isobj(fn) || jv_obj(fn)->cls != C_FUNCTION) {
            char nm[96] = "expression"; if (n->a->type == N_IDENT) kname(n->a->s, nm, sizeof nm); else if (n->a->type == N_MEMBER && !(n->a->flags & MF_COMPUTED)) kname(n->a->b->s, nm, sizeof nm);
            return js_throw(J, 4, "%s is not a constructor", nm);
        }
        if (js_construct(J, fn, argc, args, &v)) return 1;
        J->sp = base; PUSH(v); return 0; }
    case N_UNARY: {
        if (n->op == OP_TYPEOF && n->a->type == N_IDENT) {
            jstr *t; prop *p; jobj *h; lookup(J, n->a->s, &p, &h);
            if (!h) { PUSH(jv_fromstr(J->named && J->named(J, n->a->s, &v) ? J->a_object : J->a_undefined)); return 0; }
            if (ident_get(J, n->a->s, &v, 0)) return 1;
            js_typeof_name(J, v, &t); PUSH(jv_fromstr(t)); return 0;
        }
        if (n->op == OP_DELETE) {
            int ok = 1;
            node *x = n->a->type == N_OPTCHAIN ? n->a->a : n->a;
            if (x->type == N_MEMBER) {
                jv bv, *base = J->sp; jstr *k; jobj *o;
                if (ref_target(J, x, &bv, &k)) { if (!J->shorting) return 1; J->shorting = 0; J->sp = base; PUSH(JV_TRUE); return 0; }
                if (js_to_object(J, bv, &o)) return 1;
                if (js_delete(J, o, k, &ok)) return 1;
                if (!ok && J->strict) { char b[96]; kname(k, b, sizeof b); return js_throw(J, 4, "Cannot delete property '%s'", b); }
                J->sp = base;
            } else if (x->type == N_IDENT) {
                prop *p; jobj *s; lookup(J, x->s, &p, &s);
                if (s && s->cls == C_ACT && s->ext != 2) ok = 0;
                else if (s && js_delete(J, s->cls == C_ACT ? jv_obj(s->prim) : s, x->s, &ok)) return 1;
            } else { if (ev(J, n->a)) return 1; J->sp--; }
            PUSH(jv_bool(ok)); return 0;
        }
        if (ev(J, n->a)) return 1;
        a = TOP;
        switch (n->op) {
        case OP_TYPEOF: { jstr *t; js_typeof_name(J, a, &t); TOP = jv_fromstr(t); return 0; }
        case OP_VOID: TOP = JV_UNDEF; return 0;
        case OP_NOT: TOP = jv_bool(!js_to_boolean(a)); return 0;
        case OP_NEG: { if (jv_isobj(a)) { if (js_to_primitive(J, a, 1, &a)) return 1; TOP = a; } if (js_is_big(a)) { if (js_big_unary(J, OP_NEG, a, &v)) return 1; TOP = v; return 0; } double d; if (js_to_number(J, a, &d)) return 1; TOP = jv_num(-d); return 0; }
        case OP_POS: { double d; if (js_to_number(J, a, &d)) return 1; TOP = jv_num(d); return 0; }
        default: { if (jv_isobj(a)) { if (js_to_primitive(J, a, 1, &a)) return 1; TOP = a; } if (js_is_big(a)) { if (js_big_unary(J, OP_BNOT, a, &v)) return 1; TOP = v; return 0; } double d; if (js_to_number(J, a, &d)) return 1; TOP = jv_num((double)~to_int32(d)); return 0; }
        } }
    case N_UPDATE: {
        node *t = n->a; double d; jv old, nv; int inc = n->op == OP_INC;
        if (t->type == N_IDENT) {
            jobj *h = 0;
            if (ident_get(J, t->s, &old, &h)) return 1;
            if (jv_isnum(old)) { d = jv_dbl(old); nv = jv_num(inc ? d + 1 : d - 1); }
            else if (js_is_big(old)) { if (js_big_unary(J, inc ? OP_INC : OP_DEC, old, &nv)) return 1; }
            else { if (js_to_number(J, old, &d)) return 1; nv = jv_num(inc ? d + 1 : d - 1); old = jv_num(d); }
            if (holder_put(J, h, t->s, nv)) return 1;
        } else if (t->type == N_MEMBER) {
            jv bv, *base = J->sp; jstr *k;
            if (ref_target(J, t, &bv, &k)) return 1;
            if (get_prop(J, bv, k, &old)) return 1;
            if (js_is_big(old)) { if (js_big_unary(J, inc ? OP_INC : OP_DEC, old, &nv)) return 1; }
            else { if (js_to_number(J, old, &d)) return 1; nv = jv_num(inc ? d + 1 : d - 1); old = jv_num(d); }
            if (put_prop(J, bv, k, nv)) return 1;
            J->sp = base;
        } else return js_throw(J, 2, "Invalid left-hand side expression in %s operation", n->flags ? "postfix" : "prefix");
        PUSH(n->flags ? old : nv); return 0; }
    case N_BINARY: {
        if (ev(J, n->a)) return 1;
        if (ev(J, n->b)) return 1;
        if (jv_isnum(J->sp[-2]) && jv_isnum(J->sp[-1]) && binop_num(n->op, jv_dbl(J->sp[-2]), jv_dbl(J->sp[-1]), &v)) { J->sp -= 2; PUSH(v); return 0; }
        if (binop(J, n->op, J->sp[-2], J->sp[-1], &v)) return 1;
        J->sp -= 2; PUSH(v); return 0; }
    case N_ASSIGN: return ev_assign(J, n);
    case N_YIELD: {
        if (!J->co) return js_throw(J, 3, "yield outside generator");
        if (n->a) { if (ev(J, n->a)) return 1; } else PUSH(JV_UNDEF);
        if (n->flags & 1) { jv src = TOP; return ev_delegate(J, src) ? 1 : (J->sp[-2] = TOP, J->sp--, 0); }
        jv sent; int asyn = J->fenv && (((jobj *)J->fenv->hdata)->code->flags & FN_ASYNC);
        if (asyn) { jv w; if (ev_await(J, TOP, &w)) return 1; TOP = w; }
        int m = co_yield_(J, CO_YIELD, TOP, &sent);
        if (m == RS_THROW) { J->exc = sent; return 1; }
        if (m == RS_RETURN) { J->retval = sent; J->returning = 1; return 1; }
        TOP = sent; return 0; }
    case N_AWAIT:
        if (ev(J, n->a)) return 1;
        if (ev_await(J, TOP, &v)) return 1;
        TOP = v; return 0;
    case N_IMPORTMETA: {
        jobj *m = js_obj_new(J, J->objproto, C_OBJECT); if (!m) return OOM(); PUSH(jv_fromobj(m));
        jv url = JV_UNDEF; prop *p; jobj *h; lookup(J, atom(J, "*url*"), &p, &h); if (p) url = p->val;
        js_define_cstr(J, m, "url", url, 0); return 0; }
    case N_IMPORTCALL: {
        if (ev(J, n->a)) return 1;
        jstr *spec; if (js_to_string(J, TOP, &spec)) return 1; TOP = jv_fromstr(spec);
        jobj *p = js_promise_new(J); if (!p) return OOM(); PUSH(jv_fromobj(p));
        char *sb = utf8_dup(spec), *bb = 0; prop *pp; jobj *h; lookup(J, atom(J, "*url*"), &pp, &h);
        if (pp && jv_isstr(pp->val)) bb = utf8_dup(jv_str(pp->val));
        struct js_module *m = 0;
        jobj *sc = J->scope, *fe = J->fenv; int st = J->strict;
        int e = sb ? module_load(J, sb, bb && bb[0] ? bb : 0, &m) : OOM();
        free(sb); free(bb);
        J->scope = sc; J->fenv = fe; J->strict = st;
        if (e && J->halted) return 1;
        js_promise_settle(J, p, e, e ? J->exc : jv_fromobj(m->ns));
        J->exc = JV_UNDEF;
        J->sp[-2] = J->sp[-1]; J->sp--; return 0; }
    case N_PRIVATE: PUSH(jv_fromkey(n->s)); return 0;
    }
    return js_throw(J, -1, "internal error: bad expression node %d", n->type);
}

static int exec_list(JS *J, node *n) {
    for (; n; n = n->next) { int r = exec(J, n, 0); if (r) return r; }
    return X_NORMAL;
}
static int loop_cont(JS *J, int r, lset *ls) {
    if (r == X_CONTINUE) {
        if (!J->label) return 1;
        for (lset *l = ls; l; l = l->up) if (l->name == J->label) { J->label = 0; return 1; }
    }
    return 0;
}
static int loop_exit(JS *J, int r) {
    if (r == X_BREAK && !J->label) return X_NORMAL;
    return r;
}
static int collect_keys(JS *J, jobj *o, jobj *out) {
    uint32_t n = 0;
    for (jobj *c = o; c; c = c->proto) {
        uint32_t base = n;
        if (c->ext == 3) {
            extern jobj *js_own_keys(JS *J, jobj *o, int which);
            jobj *k = js_own_keys(J, c, 1); if (!k) return 1;
            for (uint32_t i = 0; i < k->alen; i++) { jv t; js_get_index(J, k, i, &t); if (jv_isstr(t)) js_put_index(J, out, n++, t); }
            break;
        }
        if (c->cls == C_ARRAY) for (uint32_t i = 0; i < c->ecount; i++) if (c->el[i] != JV_HOLE) {
            jstr *k = js_str_from_index(J, i); int dup = 0;
            for (uint32_t j = 0; j < base && !dup; j++) { jv t; js_get_index(J, out, j, &t); dup = jv_str(t) == k; }
            if (!dup) js_put_index(J, out, n++, jv_fromstr(k));
        }
        if (c->cls == C_STRING && jv_isstr(c->prim)) for (uint32_t i = 0; i < jv_str(c->prim)->len; i++) js_put_index(J, out, n++, jv_fromstr(js_str_from_index(J, i)));
        for (uint32_t i = 0; i < c->np; i++) {
            if ((c->props[i].flags & PF_DONTENUM) || (c->props[i].key->h.flags & SF_SYMBOL)) continue;
            jstr *k = c->props[i].key; int dup = 0;
            for (uint32_t j = 0; j < base && !dup; j++) { jv t; js_get_index(J, out, j, &t); dup = jv_str(t) == k; }
            if (!dup) js_put_index(J, out, n++, jv_fromstr(k));
        }
    }
    return 0;
}
static jobj *enter_block(JS *J, node *n) {
    jobj *s = new_scope(J, J->scope, 1);
    if (!s) { OOM(); return 0; }
    PUSH(jv_fromobj(s)); J->scope = s;
    if (declare_lex(J, s, n->lex)) return 0;
    return s;
}
static int hoist_block_funcs(JS *J, node *list) {
    for (node *it = list; it; it = it->next) {
        jv f; if (make_closure(J, it->a, &f)) return 1;
        if (js_define(J, J->scope, it->a->s, f, PF_DONTDEL)) return 1;
        if (!it->op) continue;
        jobj *vo = var_object(J);
        if (vo == J->global) { if (js_put(J, vo, it->a->s, f)) return 1; }
        else { prop *p = js_find_own(vo, it->a->s); if (p && !(p->flags & (PF_CONST | PF_ACCESSOR)) && p->val != JV_HOLE) p->val = f; }
    }
    return 0;
}
static int copy_scope(JS *J, jv *slot) {
    jobj *old = J->scope, *s = new_scope(J, old->scope, 1);
    if (!s) return OOM();
    for (uint32_t i = 0; i < old->np; i++) if (js_define(J, s, old->props[i].key, old->props[i].val, old->props[i].flags)) return 1;
    *slot = jv_fromobj(s); J->scope = s; return 0;
}
static int bind_lhs(JS *J, node *lhs, jv value) {
    if (lhs->type == N_VAR) {
        node *d = lhs->a; int mode = lhs->op == DK_VAR ? MD_ASSIGN : MD_INIT;
        if (d->b) return bind_pattern(J, d->b, value, mode);
        return bind_name(J, d->s, value, mode);
    }
    return bind_pattern(J, lhs, value, MD_ASSIGN);
}
static int exec_for(JS *J, node *n, lset *ls) {
    jv *b = J->sp; jobj *saved = J->scope; int r = X_NORMAL;
    jv *slot = 0;
    if (n->lex) { slot = J->sp; if (!enter_block(J, n)) { J->scope = saved; return X_THROW; } }
    jv *mark = J->sp;
    if (n->a) {
        if (n->a->type == N_VAR) r = exec(J, n->a, 0);
        else if (ev(J, n->a)) r = X_THROW;
        J->sp = mark;
        if (r) goto out;
    }
    uint32_t turns = 0;
    for (;;) {
        if (++turns == JIT_HOT && !(slot && (n->flags & BF_CLOSES))) {
            int jr = js_jit_loop(J, n);
            if (jr == 1) break;
            if (jr < 0) { halt(J); r = X_THROW; goto out; }
        }
        if (n->b) {
            if (ev(J, n->b)) { r = X_THROW; goto out; }
            int t = js_to_boolean(TOP); J->sp = mark; if (!t) break;
        }
        r = exec(J, n->d, 0);
        if (r && !loop_cont(J, r, ls)) { r = loop_exit(J, r); goto out; }
        r = X_NORMAL;
        if (slot && (n->flags & BF_CLOSES) && copy_scope(J, slot)) { r = X_THROW; goto out; }
        if (n->c) { if (ev(J, n->c)) { r = X_THROW; goto out; } J->sp = mark; }
        js_gc_safepoint(J); if (TICK(J)) { halt(J); r = X_THROW; goto out; }
    }
out:
    J->scope = saved; if (r != X_THROW) J->sp = b;
    return r;
}
static int exec_forin(JS *J, node *n, lset *ls) {
    jv *b = J->sp; jobj *saved = J->scope, *o; int r = X_NORMAL;
    int lex = n->lex != 0;
    jv *mark;
    if (lex && !enter_block(J, n)) { J->scope = saved; return X_THROW; }
    if (ev(J, n->b)) { J->scope = saved; return X_THROW; }
    J->scope = saved;
    if (JV_TAGOF(TOP) == JT_UNDEF || JV_TAGOF(TOP) == JT_NULL) { J->sp = b; return X_NORMAL; }
    if (js_to_object(J, TOP, &o)) return X_THROW;
    J->sp = b; PUSH(jv_fromobj(o));
    jobj *keys = js_array_new(J, 0); if (!keys) { OOM(); return X_THROW; }
    PUSH(jv_fromobj(keys)); if (collect_keys(J, o, keys)) return X_THROW;
    node *lhs = n->a;
    if (lhs->type == N_VAR && lhs->op == DK_VAR && lhs->a->a) { if (ev(J, lhs->a->a)) return X_THROW; if (ident_put(J, lhs->a->s, TOP)) return X_THROW; J->sp--; }
    mark = J->sp;
    for (uint32_t i = 0; i < keys->alen; i++) {
        jv key; js_get_index(J, keys, i, &key);
        if (o->ext != 3 && !js_has(J, o, jv_str(key))) continue;
        if (lex && !enter_block(J, n)) { r = X_THROW; break; }
        if (bind_lhs(J, lhs, key)) { r = X_THROW; break; }
        r = exec(J, n->d, 0);
        J->scope = saved;
        if (r && !loop_cont(J, r, ls)) { r = loop_exit(J, r); break; }
        r = X_NORMAL; J->sp = mark;
        js_gc_safepoint(J); if (TICK(J)) { halt(J); r = X_THROW; break; }
    }
    J->scope = saved; if (r != X_THROW) J->sp = b;
    return r;
}
static int exec_forof(JS *J, node *n, lset *ls) {
    jv *b = J->sp; jobj *saved = J->scope; int r = X_NORMAL;
    int lex = n->lex != 0, await = n->flags & BF_AWAIT, sync_src = 0;
    if (lex && !enter_block(J, n)) { J->scope = saved; return X_THROW; }
    if (ev(J, n->b)) { J->scope = saved; return X_THROW; }
    J->scope = saved;
    jv src = TOP, it, next;
    if (await) {
        jv m; if (get_prop(J, src, J->sym_asynciterator, &m)) return X_THROW;
        if (jv_isobj(m)) { if (js_call(J, m, src, 0, 0, &it)) return X_THROW; PUSH(it); if (get_prop(J, it, J->a_next, &next)) return X_THROW; J->sp--; }
        else { sync_src = 1; if (js_get_iterator(J, src, &it, &next)) return X_THROW; }
    } else if (js_get_iterator(J, src, &it, &next)) return X_THROW;
    PUSH(it); PUSH(next);
    jv *mark = J->sp;
    int fast = !await && jv_isobj(src) && jv_obj(src)->cls == C_ARRAY && jv_isobj(next) && jv_obj(it)->cls == C_ITERATOR;
    (void)fast;
    for (;;) {
        int done = 0; jv v;
        if (await) {
            jv res; if (js_call(J, next, it, 0, 0, &res)) { r = X_THROW; break; }
            PUSH(res);
            if (!sync_src) { if (ev_await(J, res, &v)) { r = X_THROW; break; } res = v; TOP = res; }
            if (!jv_isobj(res)) { js_throw(J, 4, "Iterator result is not an object"); r = X_THROW; break; }
            jv d; if (js_get(J, jv_obj(res), J->a_done, &d)) { r = X_THROW; break; }
            if (js_to_boolean(d)) break;
            if (js_get(J, jv_obj(res), J->a_value, &v)) { r = X_THROW; break; }
            if (sync_src) { jv w; TOP = v; if (ev_await(J, v, &w)) { r = X_THROW; break; } v = w; }
            TOP = v;
        } else {
            if (js_iter_step(J, it, next, &done, &v)) { r = X_THROW; break; }
            if (done) break;
            PUSH(v);
        }
        if (lex && !enter_block(J, n)) { r = X_THROW; break; }
        if (bind_lhs(J, n->a, v)) { r = X_THROW; J->scope = saved; js_iter_close(J, it); break; }
        r = exec(J, n->d, 0);
        J->scope = saved;
        if (r && !loop_cont(J, r, ls)) {
            if (r != X_THROW) { jv keep = J->retval; PUSH(keep); jstr *lb = J->label; if (lb) PUSH(jv_fromstr(lb)); js_iter_close(J, it); J->retval = keep; J->label = lb; }
            else if (!J->halted) js_iter_close(J, it);
            r = loop_exit(J, r); break;
        }
        r = X_NORMAL; J->sp = mark;
        js_gc_safepoint(J); if (TICK(J)) { halt(J); r = X_THROW; break; }
    }
    J->scope = saved; if (r != X_THROW) J->sp = b;
    return r;
}
static int exec_(JS *J, node *n, lset *ls);
static int exec(JS *J, node *n, lset *ls) {
    if (c_deep(J)) { js_throw(J, 1, "Maximum call stack size exceeded"); return X_THROW; }
    return exec_(J, n, ls);
}
static int exec_(JS *J, node *n, lset *ls) {
    switch (n->type) {
    case N_EMPTY: case N_FUNCDECL: case N_IMPORT: return X_NORMAL;
    case N_EXPR: { jv *b = J->sp; if (ev(J, n->a)) return X_THROW; J->compl_v = TOP; J->sp = b; return X_NORMAL; }
    case N_EXPORT: if (n->a && n->a->type != N_FUNCDECL) return exec(J, n->a, 0); return X_NORMAL;
    case N_VAR:
        for (node *d = n->a; d; d = d->next) {
            if (!d->a && n->op == DK_VAR) continue;
            jv *b = J->sp;
            if (d->a) { if (ev_named(J, d->a, d->s)) return X_THROW; } else PUSH(JV_UNDEF);
            if (n->op == DK_VAR) {
                if (d->b) { if (bind_pattern(J, d->b, TOP, MD_ASSIGN)) return X_THROW; }
                else if (ident_put(J, d->s, TOP)) return X_THROW;
            } else {
                if (d->b) { if (bind_pattern(J, d->b, TOP, MD_INIT)) return X_THROW; }
                else if (lex_init(J, d->s, TOP)) return X_THROW;
            }
            J->sp = b;
        }
        return X_NORMAL;
    case N_BLOCK: {
        if (!n->lex && !n->d) return exec_list(J, n->a);
        jv *b = J->sp; jobj *saved = J->scope;
        if (!enter_block(J, n) || hoist_block_funcs(J, n->d)) { J->scope = saved; return X_THROW; }
        int r = exec_list(J, n->a);
        J->scope = saved; if (r != X_THROW) J->sp = b;
        return r; }
    case N_IF: {
        jv *b = J->sp; if (ev(J, n->a)) return X_THROW;
        int t = js_to_boolean(TOP); J->sp = b;
        if (t) return exec(J, n->b, 0);
        return n->c ? exec(J, n->c, 0) : X_NORMAL; }
    case N_WHILE:
        for (uint32_t turns = 0;;) {
            if (++turns == JIT_HOT) { int jr = js_jit_loop(J, n); if (jr == 1) return X_NORMAL; if (jr < 0) { halt(J); return X_THROW; } }
            jv *b = J->sp; if (ev(J, n->a)) return X_THROW;
            int t = js_to_boolean(TOP); J->sp = b;
            if (!t) return X_NORMAL;
            int r = exec(J, n->b, 0);
            if (r && !loop_cont(J, r, ls)) return loop_exit(J, r);
            js_gc_safepoint(J); if (TICK(J)) { halt(J); return X_THROW; }
        }
    case N_DOWHILE:
        for (;;) {
            int r = exec(J, n->b, 0);
            if (r && !loop_cont(J, r, ls)) return loop_exit(J, r);
            jv *b = J->sp; if (ev(J, n->a)) return X_THROW;
            int t = js_to_boolean(TOP); J->sp = b;
            if (!t) return X_NORMAL;
            js_gc_safepoint(J); if (TICK(J)) { halt(J); return X_THROW; }
        }
    case N_FOR: return exec_for(J, n, ls);
    case N_FORIN: return exec_forin(J, n, ls);
    case N_FOROF: return exec_forof(J, n, ls);
    case N_CONTINUE: J->label = n->s; return X_CONTINUE;
    case N_BREAK: J->label = n->s; return X_BREAK;
    case N_RETURN: {
        jv *b = J->sp;
        if (n->a) { if (ev(J, n->a)) return X_THROW; J->retval = TOP; } else J->retval = JV_UNDEF;
        J->sp = b; return X_RETURN; }
    case N_WITH: {
        J->dynscope = 1;
        jv *b = J->sp; jobj *o;
        if (ev(J, n->a)) return X_THROW;
        if (js_to_object(J, TOP, &o)) return X_THROW;
        jobj *sc = new_scope(J, J->scope, 2);
        if (!sc) { OOM(); return X_THROW; }
        sc->prim = jv_fromobj(o);
        J->sp = b; PUSH(jv_fromobj(sc));
        jobj *saved = J->scope; J->scope = sc;
        int r = exec(J, n->b, 0);
        J->scope = saved; J->sp = b; return r; }
    case N_LABEL: {
        lset me = { n->s, ls };
        int r = exec(J, n->a, &me);
        if (r == X_BREAK && J->label == n->s) { J->label = 0; return X_NORMAL; }
        return r; }
    case N_THROW: { jv *b = J->sp; if (ev(J, n->a)) return X_THROW; J->exc = TOP; J->sp = b; return X_THROW; }
    case N_SWITCH: {
        jv *b = J->sp; jobj *saved = J->scope; int r = X_NORMAL;
        if (ev(J, n->a)) return X_THROW;
        if (n->lex || n->d) { if (!enter_block(J, n) || hoist_block_funcs(J, n->d)) { J->scope = saved; return X_THROW; } }
        node *start = 0, *def = 0;
        for (node *c = n->b; c && !start; c = c->next) {
            if (c->flags & 1) { def = c; continue; }
            jv *bb = J->sp; if (ev(J, c->a)) { J->scope = saved; return X_THROW; }
            int eq = js_strict_equals(b[0], TOP); J->sp = bb;
            if (eq) start = c;
        }
        if (!start) start = def;
        for (node *c = start; c && !r; c = c->next) r = exec_list(J, c->b);
        J->scope = saved;
        if (r == X_THROW) return r;
        J->sp = b;
        if (r == X_BREAK && !J->label) return X_NORMAL;
        return r; }
    case N_TRY: {
        jv *b = J->sp; jobj *saved_scope = J->scope, *saved_fenv = J->fenv; int sdepth = J->depth, sed = J->edepth;
        int r = exec(J, n->a, 0);
        if (r == X_THROW && J->halted) return r;
        if (r == X_THROW && J->returning) {
            J->sp = b; J->scope = saved_scope;
        } else if (r == X_THROW && (n->flags & 1)) {
            J->sp = b; J->scope = saved_scope; J->fenv = saved_fenv; J->depth = sdepth; J->edepth = sed; J->shorting = 0;
            jobj *cs = new_scope(J, J->scope, 1);
            if (!cs) { OOM(); r = X_THROW; }
            else {
                PUSH(jv_fromobj(cs)); PUSH(J->exc); J->scope = cs;
                jv ex = J->exc; J->exc = JV_UNDEF;
                if (declare_lex(J, cs, n->b->lex) || (n->d && bind_pattern(J, n->d, ex, MD_INIT))) r = X_THROW;
                else r = hoist_block_funcs(J, n->b->d) ? X_THROW : exec_list(J, n->b->a);
                J->scope = saved_scope; if (r != X_THROW) J->sp = b;
                if (r == X_THROW && J->halted) return r;
            }
        }
        if (n->flags & 2) {
            J->sp = b; J->scope = saved_scope; J->fenv = saved_fenv; J->depth = sdepth; J->edepth = sed; J->shorting = 0;
            jv se = J->exc, sr = J->retval; jstr *sl = J->label; int ret = J->returning;
            J->returning = 0;
            PUSH(se); PUSH(sr); if (sl) PUSH(jv_fromstr(sl));
            int fr = exec(J, n->c, 0);
            J->sp = b;
            if (fr) return fr;
            J->exc = se; J->retval = sr; J->label = sl; J->returning = ret;
        }
        return r; }
    }
    js_throw(J, -1, "internal error: bad statement node %d", n->type);
    return X_THROW;
}

static void reset_state(JS *J) {
    J->scope = J->global; J->fenv = 0; J->co = 0; J->ctxs = 0; J->this_v = jv_fromobj(J->global); J->depth = 0; J->edepth = 0; J->joining = 0; J->sp = J->stack; J->label = 0;
    J->ops = 0; J->halted = 0; J->strict = J->parse_strict = 0; J->shorting = J->returning = 0;
    set_cs_limit(J);
}
int js_exec_program(JS *J, node *prog, jv *out) {
    jv *b = J->sp;
    jobj *vo = var_object(J);
    int saved_strict = J->strict; J->strict = (prog->flags & FN_STRICT) != 0;
    bind_hoisted(J, vo, prog, PF_DONTDEL);
    if (declare_lex(J, vo, prog->lex) || bind_funcs(J, vo, prog, PF_DONTDEL)) { J->sp = b; J->strict = saved_strict; return 1; }
    J->compl_v = JV_UNDEF;
    jv unused;
    int bc = js_bc_body(J, prog, &unused);
    int r = bc < 0 ? exec_list(J, prog->b) : bc ? X_THROW : X_NORMAL;
    J->sp = b; J->strict = saved_strict;
    if (r == X_THROW) return 1;
    if (out) *out = J->compl_v;
    return 0;
}
void js_run_jobs(JS *J) {
    if (!J->jobs) return;
    int guard = 0;
    while (J->job_head * 2 < J->jobs->alen && !J->halted) {
        jv fn, arg, r; js_get_index(J, J->jobs, J->job_head * 2, &fn); js_get_index(J, J->jobs, J->job_head * 2 + 1, &arg);
        jv *b = J->sp; PUSH(fn); PUSH(arg);
        J->jobs->el[J->job_head * 2] = J->jobs->el[J->job_head * 2 + 1] = JV_UNDEF;
        J->job_head++;
        if (js_call(J, fn, JV_UNDEF, 1, &arg, &r)) { if (J->error_hook) J->error_hook(J, "Promise"); J->exc = JV_UNDEF; }
        J->sp = b;
        js_gc_safepoint(J);
        if (++guard > 200000) break;
    }
    if (J->job_head * 2 >= J->jobs->alen) { J->jobs->ecount = 0; J->jobs->alen = 0; J->job_head = 0; }
    if (!J->halted) { js_promise_flush_unhandled(J); if (J->job_head * 2 < J->jobs->alen) js_run_jobs(J); }
}
void js_enqueue_job(JS *J, jv fn, jv arg) {
    if (!J->jobs) return;
    uint32_t n = J->jobs->alen;
    js_put_index(J, J->jobs, n, fn); js_put_index(J, J->jobs, n + 1, arg);
}
int js_run(JS *J, const char *src, uint32_t len, jv *out) {
    node *prog; jv dummy;
    if (!out) out = &dummy;
    *out = JV_UNDEF;
    reset_state(J);
    if (js_parse_program(J, src, len, &prog)) return 1;
    int e = js_exec_program(J, prog, out);
    if (!J->halted) {
        jv x = J->exc; jv *b = J->sp; PUSH(x); PUSH(*out);
        js_run_jobs(J);
        J->sp = b; J->exc = x;
    }
    return e;
}
int js_eval_string(JS *J, jstr *src, jv *out, int direct) {
    char *buf = malloc((size_t)src->len * 3 + 4);
    if (!buf) return OOM();
    uint32_t n = js_str_to_utf8(src, buf, src->len * 3 + 4);
    if (direct) J->dynscope = 1;
    J->parse_strict = direct && J->strict;
    node *prog; int e = js_parse_program(J, buf, n, &prog);
    free(buf);
    if (e) return 1;
    jobj *saved_scope = J->scope, *saved_fenv = J->fenv; jv saved_this = J->this_v; int saved_strict = J->strict;
    if (!direct) { J->scope = J->global; J->this_v = jv_fromobj(J->global); J->fenv = 0; if (!J->depth && !J->co) set_cs_limit(J); }
    J->strict = (prog->flags & FN_STRICT) != 0;
    jv *b = J->sp;
    jobj *vo;
    J->in_eval++;
    if (J->strict) {
        vo = new_scope(J, J->scope, 0);
        if (!vo) { J->scope = saved_scope; J->this_v = saved_this; J->fenv = saved_fenv; J->strict = saved_strict; J->in_eval--; return OOM(); }
        js_push(J, jv_fromobj(vo)); J->scope = vo;
    } else vo = var_object(J);
    bind_hoisted(J, vo, prog, 0);
    if (prog->lex) {
        jobj *ls = new_scope(J, J->scope, 1);
        if (!ls) e = OOM(); else { PUSH(jv_fromobj(ls)); J->scope = ls; e = declare_lex(J, ls, prog->lex); }
    }
    if (!e) e = bind_funcs(J, vo, prog, 0);
    if (!e) {
        J->compl_v = JV_UNDEF;
        int r = exec_list(J, prog->b);
        e = r == X_THROW;
        if (!e) *out = J->compl_v;
    }
    J->sp = b; J->scope = saved_scope; J->this_v = saved_this; J->fenv = saved_fenv; J->strict = saved_strict;
    J->in_eval--;
    return e;
}
int js_function_from_strings(JS *J, jstr *params, jstr *body, jv *out) {
    static const char pre[] = "(function anonymous(", mid[] = "\n) {\n", post[] = "\n})";
    uint32_t pl = params->len * 3 + 1, bl = body->len * 3 + 1;
    char *buf = malloc(sizeof pre + pl + sizeof mid + bl + sizeof post);
    if (!buf) return OOM();
    uint32_t o = 0;
    memcpy(buf + o, pre, sizeof pre - 1); o += sizeof pre - 1;
    o += js_str_to_utf8(params, buf + o, pl);
    memcpy(buf + o, mid, sizeof mid - 1); o += sizeof mid - 1;
    o += js_str_to_utf8(body, buf + o, bl);
    memcpy(buf + o, post, sizeof post - 1); o += sizeof post - 1;
    node *prog; int e = js_parse_program(J, buf, o, &prog);
    free(buf);
    if (e) return 1;
    jobj *saved = J->scope, *sf = J->fenv; J->scope = J->global; J->fenv = 0;
    jv *b = J->sp;
    J->compl_v = JV_UNDEF;
    int r = exec_list(J, prog->b);
    J->sp = b; J->scope = saved; J->fenv = sf;
    if (r == X_THROW) return 1;
    *out = J->compl_v; return 0;
}

static int export_get(JS *J, jv self, int argc, jv *argv, jv *ret) {
    (void)self; (void)argc; (void)argv;
    jobj *d = jv_obj(jv_obj(J->callee)->prim);
    jv env, name; js_get_index(J, d, 0, &env); js_get_index(J, d, 1, &name);
    prop *p = js_find_own(jv_obj(env), jv_str(name));
    if (!p) { *ret = JV_UNDEF; return 0; }
    if (p->flags & PF_ACCESSOR) { jv g = jv_obj(p->val)->el[0]; return js_call(J, g, JV_UNDEF, 0, 0, ret); }
    if (p->val == JV_HOLE) return tdz_error(J, jv_str(name));
    *ret = p->val; return 0;
}
static int add_export(JS *J, struct js_module *m, jobj *env, jstr *local, jstr *exported) {
    jv d[2] = { jv_fromobj(env), jv_fromstr(local) };
    jv *b = J->sp;
    jobj *arr = js_array_of(J, 2, d); if (!arr) return OOM(); PUSH(jv_fromobj(arr));
    jobj *g = js_native_data(J, "get", export_get, 0, jv_fromobj(arr)); if (!g) return OOM(); PUSH(jv_fromobj(g));
    int e = js_define_accessor(J, m->ns, exported, jv_fromobj(g), 0, PF_DONTDEL);
    J->sp = b; return e;
}
static void pattern_names(JS *J, struct js_module *m, node *t) {
    if (!t) return;
    switch (t->type) {
    case N_IDENT: add_export(J, m, m->env, t->s, t->s); break;
    case N_DEFAULT: case N_REST: pattern_names(J, m, t->a); break;
    case N_ARRPAT: for (node *e = t->a; e; e = e->next) if (e->type != N_ELISION) pattern_names(J, m, e); break;
    case N_OBJPAT: for (node *e = t->a; e; e = e->next) pattern_names(J, m, e->type == N_REST ? e : e->b); break;
    }
}
static int link_import(JS *J, struct js_module *m, node *st) {
    struct js_module *dep = 0; char *sb = utf8_dup(st->s); if (!sb) return OOM();
    int le = module_load(J, sb, m->url, &dep); free(sb); if (le) return 1;
    char spec[256]; kname(st->s, spec, sizeof spec);
    if (st->type == N_IMPORT) {
        for (node *sp = st->a; sp; sp = sp->next) {
            if (sp->s->len == 1 && sp->s->s[0] == '*') { if (js_define(J, m->env, sp->s2, jv_fromobj(dep->ns), PF_CONST | PF_DONTDEL)) return 1; continue; }
            prop *p = js_find_own(dep->ns, sp->s);
            if (!p) { char nm[96]; kname(sp->s, nm, sizeof nm); return js_throw(J, 3, "The requested module '%s' does not provide an export named '%s'", spec, nm); }
            if (js_define(J, m->env, sp->s2, p->val, PF_ACCESSOR | PF_DONTDEL)) return 1;
        }
    } else {
        if (!st->b->s2 && st->b->s->len == 1 && st->b->s->s[0] == '*') {
            for (uint32_t i = 0; i < dep->ns->np; i++) { prop p = dep->ns->props[i]; if (p.key == atom(J, "default") || (p.key->h.flags & SF_SYMBOL) || js_find_own(m->ns, p.key)) continue; if (js_define(J, m->ns, p.key, p.val, p.flags)) return 1; }
            return 0;
        }
        for (node *sp = st->b; sp; sp = sp->next) {
            if (sp->s->len == 1 && sp->s->s[0] == '*') { if (js_define(J, m->ns, sp->s2, jv_fromobj(dep->ns), PF_DONTDEL)) return 1; continue; }
            prop *p = js_find_own(dep->ns, sp->s);
            if (!p) { char nm[96]; kname(sp->s, nm, sizeof nm); return js_throw(J, 3, "The requested module '%s' does not provide an export named '%s'", spec, nm); }
            if (js_define(J, m->ns, sp->s2, p->val, p->flags)) return 1;
        }
    }
    return 0;
}
static int module_eval(JS *J, struct js_module *m) {
    node *prog = m->prog;
    jobj *sc = J->scope, *fe = J->fenv; int st = J->strict; jv tv = J->this_v;
    jv *b = J->sp;
    J->scope = m->env; J->fenv = 0; J->strict = 1;
    int e = 0;
    bind_hoisted(J, m->env, prog, PF_DONTDEL);
    e = declare_lex(J, m->env, prog->lex) || bind_funcs(J, m->env, prog, PF_DONTDEL);
    for (node *s = prog->b; s && !e; s = s->next) {
        if (s->type != N_EXPORT || s->s) continue;
        if (s->op == 1) {
            jstr *local = atom(J, "*default*");
            if (s->a->type == N_FUNCDECL) local = s->a->a->s; else if (s->a->type == N_VAR) local = s->a->a->s;
            e = add_export(J, m, m->env, local, atom(J, "default"));
        } else if (s->a) {
            if (s->a->type == N_FUNCDECL) e = add_export(J, m, m->env, s->a->a->s, s->a->a->s);
            else for (node *d = s->a->a; d; d = d->next) { if (d->b) pattern_names(J, m, d->b); else e = add_export(J, m, m->env, d->s, d->s); }
        } else for (node *sp = s->b; sp && !e; sp = sp->next) e = add_export(J, m, m->env, sp->s, sp->s2);
    }
    for (node *s = prog->b; s && !e; s = s->next) if (s->type == N_IMPORT || (s->type == N_EXPORT && s->s)) e = link_import(J, m, s);
    if (!e) {
        J->scope = m->env; J->fenv = 0; J->strict = 1; J->this_v = JV_UNDEF;
        e = exec_list(J, prog->b) == X_THROW;
    }
    J->sp = b; J->scope = sc; J->fenv = fe; J->strict = st; J->this_v = tv;
    return e;
}
static int module_create(JS *J, const char *src, uint32_t len, const char *url, struct js_module **out) {
    node *prog; if (js_parse_module(J, src, len, &prog)) return 1;
    struct js_module *m = calloc(1, sizeof *m); if (!m) return OOM();
    m->url = strdup(url ? url : ""); m->prog = prog;
    m->env = new_scope(J, J->global, 0);
    jobj *ns = js_obj_new(J, 0, C_MODULE);
    if (!m->env || !ns || !m->url) { free(m->url); free(m); return OOM(); }
    m->ns = ns;
    js_define(J, J->keep, js_str_from_index(J, J->keep->np + 1000000u), jv_fromobj(m->env), PF_DONTENUM);
    js_define(J, J->keep, js_str_from_index(J, J->keep->np + 1000000u), jv_fromobj(ns), PF_DONTENUM);
    js_define(J, m->env, atom(J, "*url*"), jv_fromstr(js_str_utf8(J, m->url, (uint32_t)strlen(m->url))), PF_DONTENUM);
    m->next = J->modules; J->modules = m;
    *out = m;
    m->state = 1;
    int e = module_eval(J, m);
    m->state = e ? 3 : 2;
    return e;
}
static int module_load(JS *J, const char *spec, const char *base, struct js_module **out) {
    if (!J->load_module) return js_throw(J, 4, "Cannot load module '%s'", spec);
    char *src = 0, *url = 0; uint32_t len = 0;
    if (J->load_module(J, spec, base, 0, 0, &url) || !url) { free(url); return js_throw(J, 4, "Cannot resolve module '%s'", spec); }
    for (struct js_module *m = J->modules; m; m = m->next) if (!strcmp(m->url, url)) { free(url); *out = m; if (m->state == 3) return js_throw(J, -1, "Module failed to load"); return 0; }
    char *u2 = 0;
    if (J->load_module(J, spec, base, &src, &len, &u2) || !src) { free(url); free(src); free(u2); return js_throw(J, 4, "Failed to fetch module '%s'", spec); }
    int depth = J->depth++;
    int e = depth > 200 ? js_throw(J, 1, "Module graph too deep") : module_create(J, src, len, u2 ? u2 : url, out);
    J->depth--;
    free(src); free(url); free(u2);
    return e;
}
int js_run_module(JS *J, const char *src, uint32_t len, const char *url) {
    reset_state(J);
    struct js_module *m = 0;
    for (struct js_module *k = J->modules; k; k = k->next) if (url && *url && !strcmp(k->url, url)) return 0;
    int e = module_create(J, src, len, url, &m);
    if (!J->halted) { jv x = J->exc; jv *b = J->sp; PUSH(x); js_run_jobs(J); J->sp = b; J->exc = x; }
    return e;
}
void js_modules_free(JS *J) {
    for (struct js_module *m = J->modules, *n; m; m = n) { n = m->next; free(m->url); free(m); }
    J->modules = 0;
}

int js_x_eval(JS *J, node *n) { return ev(J, n); }
int js_x_exec(JS *J, node *n) { return exec(J, n, 0); }
int js_x_named(JS *J, node *n, jstr *name) { return ev_named(J, n, name); }
int js_x_load(JS *J, jstr *name, jv *out, jobj **holder) { return ident_get(J, name, out, holder); }
int js_x_store(JS *J, jstr *name, jv v) { return ident_put(J, name, v); }
int js_x_put_holder(JS *J, jobj *s, jstr *name, jv v) { return holder_put(J, s, name, v); }
int js_x_lexinit(JS *J, jstr *name, jv v) { return lex_init(J, name, v); }
int js_x_getprop(JS *J, jv base, jstr *key, jv *out) { return get_prop(J, base, key, out); }
int js_x_putprop(JS *J, jv base, jstr *key, jv v) { return put_prop(J, base, key, v); }
int js_x_binop(JS *J, int op, jv a, jv b, jv *out) {
    if (jv_isnum(a) && jv_isnum(b) && binop_num(op, jv_dbl(a), jv_dbl(b), out)) return 0;
    return binop(J, op, a, b, out);
}
jobj *js_x_enter(JS *J, node *n) { return enter_block(J, n); }
int js_x_hoist(JS *J, node *list) { return hoist_block_funcs(J, list); }
int js_x_copyscope(JS *J, jv *slot) { return copy_scope(J, slot); }
int js_x_catch(JS *J, node *t) {
    jobj *cs = new_scope(J, J->scope, 1);
    if (!cs) return OOM();
    PUSH(jv_fromobj(cs)); PUSH(J->exc); J->scope = cs;
    jv ex = J->exc; J->exc = JV_UNDEF;
    if (declare_lex(J, cs, t->b->lex) || (t->d && bind_pattern(J, t->d, ex, MD_INIT)) || hoist_block_funcs(J, t->b->d)) return 1;
    J->sp--;
    return 0;
}
int js_x_await(JS *J, jv v, jv *out) { return ev_await(J, v, out); }
void js_x_halt(JS *J) { halt(J); }
void js_x_not_constructor(JS *J, node *n) {
    char nm[96] = "expression"; if (n->a->type == N_IDENT) kname(n->a->s, nm, sizeof nm); else if (n->a->type == N_MEMBER && !(n->a->flags & MF_COMPUTED)) kname(n->a->b->s, nm, sizeof nm);
    js_throw(J, 4, "%s is not a constructor", nm);
}

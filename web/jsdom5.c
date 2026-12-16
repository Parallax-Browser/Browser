#define _POSIX_C_SOURCE 200809L
#include "jsdom.h"
#include "storage.h"
#include "../style/style.h"
#include "../style/media.h"
#include "../parse/tree.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define ARG(i) ((i) < argc ? argv[i] : JV_UNDEF)
#define M(name) static int name(JS *J, jv self, int argc, jv *argv, jv *ret)
#define BEGIN jsctx *X = (jsctx *)J->user; (void)X; (void)self; (void)argc; (void)argv; (void)ret
#define SELFN uint32_t n = jsx_node_of(X, self); if (!n) return js_throw(J, 4, "Illegal invocation")
#define STR(var, v) char *var = jsx_tostr(X, v, 0); if (!var) return 1

static jv jvs(jsctx *X, const char *s) { jstr *r = jsx_s(X, s ? s : ""); return r ? jv_fromstr(r) : JV_UNDEF; }
static void def(jsctx *X, jobj *o, const char *name, jnative f, int n) { js_define_native(X->J, o, name, f, (uint32_t)n); }
static int is_el(jsctx *X, uint32_t n) { return n && dom_node_kind(X->d, n) == DOM_ELEMENT; }
static int is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\f' || c == '\r'; }

static int token_at(const char *s, uint32_t i, const char **tok, size_t *len) {
    uint32_t k = 0; const char *p = s;
    while (*p) {
        while (is_space(*p)) p++; const char *a = p; while (*p && !is_space(*p)) p++; size_t l = (size_t)(p - a); if (!l) break;
        int dup = 0; const char *q = s; while (q < a) { while (is_space(*q)) q++; const char *b = q; while (*q && !is_space(*q)) q++; if (b < a && (size_t)(q - b) == l && !memcmp(a, b, l)) dup = 1; }
        if (!dup && k++ == i) { *tok = a; *len = l; return 1; }
    }
    return 0;
}
static const char *class_of(jsctx *X, uint32_t n) { const char *c = dom_get_attribute(X->d, n, "class"); return c ? c : ""; }
static int has_token(const char *s, const char *t) { const char *a; size_t l, tl = strlen(t); for (uint32_t i = 0; token_at(s, i, &a, &l); i++) if (l == tl && !memcmp(a, t, l)) return 1; return 0; }
static void rewrite(jsctx *X, uint32_t n, const char *drop, const char *add) {
    strbuf o; strbuf_init(&o, MEM_JS); const char *s = class_of(X, n), *a; size_t l; int placed = 0, had = dom_get_attribute(X->d, n, "class") != 0;
    size_t dl = drop ? strlen(drop) : 0, al = add ? strlen(add) : 0;
    for (uint32_t i = 0; token_at(s, i, &a, &l); i++) {
        int isd = drop && l == dl && !memcmp(a, drop, l), isa = drop && add && l == al && !memcmp(a, add, l);
        if (isd || isa) { if (!placed && add) { placed = 1; if (!has_token(strbuf_cstr(&o), add)) { if (o.len) strbuf_append(&o, " ", 1); strbuf_append(&o, add, (uint32_t)al); } } continue; }
        char *t = malloc(l + 1); if (!t) continue; memcpy(t, a, l); t[l] = 0;
        if (!has_token(strbuf_cstr(&o), t)) { if (o.len) strbuf_append(&o, " ", 1); strbuf_append(&o, a, (uint32_t)l); }
        free(t);
    }
    if (!drop && add && !has_token(strbuf_cstr(&o), add)) { if (o.len) strbuf_append(&o, " ", 1); strbuf_append_cstr(&o, add); }
    if (had || o.len) jsx_set_attr(X, n, "class", strbuf_cstr(&o));
    strbuf_free(&o);
}
static int token_empty(JS *J, const char *t) { return *t ? 0 : jsx_err_dom(J, "SYNTAX_ERR"); }
static int token_ws(JS *J, const char *t) { for (; *t; t++) if (is_space(*t)) return jsx_err_dom(J, "INVALID_CHARACTER_ERR"); return 0; }
static int token_ok(JS *J, const char *t) { if (!*t) return jsx_err_dom(J, "SYNTAX_ERR"); for (; *t; t++) if (is_space(*t)) return jsx_err_dom(J, "INVALID_CHARACTER_ERR"); return 0; }
static const jhost h_tokens;
static uint32_t tokens_node(jv self) { return jv_isobj(self) && jv_obj(self)->host == &h_tokens ? (uint32_t)(uintptr_t)jv_obj(self)->hdata : 0; }
#define SELFT uint32_t n = tokens_node(self); if (!n) return js_throw(J, 4, "Illegal invocation")
M(t_contains) { BEGIN; SELFT; STR(s, ARG(0)); *ret = jv_bool(has_token(class_of(X, n), s)); free(s); return 0; }
static int t_modify(JS *J, jv self, int argc, jv *argv, int add) {
    jsctx *X = J->user; SELFT;
    for (int pass = 0; pass < 2; pass++) for (int i = 0; i < argc; i++) { STR(s, argv[i]); int bad = pass ? token_ws(J, s) : token_empty(J, s); free(s); if (bad) return 1; }
    if (!argc) rewrite(X, n, 0, 0);
    for (int i = 0; i < argc; i++) { STR(s, argv[i]); if (add) rewrite(X, n, 0, s); else rewrite(X, n, s, 0); free(s); }
    return 0;
}
M(t_add) { (void)ret; return t_modify(J, self, argc, argv, 1); }
M(t_remove) { (void)ret; return t_modify(J, self, argc, argv, 0); }
M(t_toggle) { BEGIN; SELFT; STR(s, ARG(0)); if (token_ok(J, s)) { free(s); return 1; }
    int has = has_token(class_of(X, n), s), want = argc > 1 ? js_to_boolean(argv[1]) : !has;
    if (want && !has) rewrite(X, n, 0, s); else if (!want && has) rewrite(X, n, s, 0); free(s); *ret = jv_bool(want); return 0; }
M(t_replace) { BEGIN; SELFT; STR(a, ARG(0)); char *b = jsx_tostr(X, ARG(1), 0); if (!b) { free(a); return 1; }
    if (token_empty(J, a) || token_empty(J, b) || token_ws(J, a) || token_ws(J, b)) { free(a); free(b); return 1; }
    int has = has_token(class_of(X, n), a); if (has) rewrite(X, n, a, b); free(a); free(b); *ret = jv_bool(has); return 0; }
M(t_item) { BEGIN; SELFT; double d = 0; if (js_to_number(J, ARG(0), &d)) return 1; const char *a; size_t l; *ret = JV_NULL;
    if (d >= 0 && d < 1e6 && token_at(class_of(X, n), (uint32_t)d, &a, &l)) { strbuf o; strbuf_init(&o, MEM_JS); strbuf_append(&o, a, (uint32_t)l); *ret = jvs(X, strbuf_cstr(&o)); strbuf_free(&o); } return 0; }
M(t_toString) { BEGIN; SELFT; *ret = jvs(X, class_of(X, n)); return 0; }
static int tokens_get(JS *J, jobj *o, jstr *key, jv *out) {
    jsctx *X = J->user; uint32_t n = (uint32_t)(uintptr_t)o->hdata, ix; const char *a; size_t l;
    if (js_str_index(key, &ix)) { *out = JV_UNDEF; if (token_at(class_of(X, n), ix, &a, &l)) { strbuf s; strbuf_init(&s, MEM_JS); strbuf_append(&s, a, (uint32_t)l); *out = jvs(X, strbuf_cstr(&s)); strbuf_free(&s); } return 1; }
    if (key == J->a_length) { uint32_t c = 0; while (token_at(class_of(X, n), c, &a, &l)) c++; *out = jv_num(c); return 1; }
    char k[8]; uint32_t kn = js_str_to_utf8(key, k, sizeof k - 1); if (kn == 5 && !memcmp(k, "value", 5)) { *out = jvs(X, class_of(X, n)); return 1; }
    return 0;
}
static int tokens_put(JS *J, jobj *o, jstr *key, jv v) {
    jsctx *X = J->user; char k[8]; uint32_t kn = js_str_to_utf8(key, k, sizeof k - 1); if (kn != 5 || memcmp(k, "value", 5)) return 0;
    char *s = jsx_tostr(X, v, 0); if (!s) return -1; jsx_set_attr(X, (uint32_t)(uintptr_t)o->hdata, "class", s); free(s); return 1;
}
static const jhost h_tokens = { tokens_get, tokens_put, 0, 0, "DOMTokenList" };

static int data_name(jsctx *X, jstr *key, char *out, size_t cap) {
    char *k = jsx_tostr(X, jv_fromstr(key), 0); if (!k) return 0; size_t n = 5; memcpy(out, "data-", 5);
    for (const char *p = k; *p; p++) { if (n + 3 > cap) { free(k); return 0; } if (*p >= 'A' && *p <= 'Z') { out[n++] = '-'; out[n++] = (char)(*p + 32); } else out[n++] = *p; }
    out[n] = 0; free(k); return 1;
}
static int data_get(JS *J, jobj *o, jstr *key, jv *out) {
    jsctx *X = J->user; char a[256]; if (!data_name(X, key, a, sizeof a)) return 0;
    const char *v = dom_get_attribute(X->d, (uint32_t)(uintptr_t)o->hdata, a); if (!v) return 0; *out = jvs(X, v); return 1;
}
static int data_put(JS *J, jobj *o, jstr *key, jv v) {
    jsctx *X = J->user; char a[256]; if (!data_name(X, key, a, sizeof a)) return 1;
    char *s = jsx_tostr(X, v, 0); if (!s) return -1; jsx_set_attr(X, (uint32_t)(uintptr_t)o->hdata, a, s); free(s); return 1;
}
static int data_has(JS *J, jobj *o, jstr *key) { jv t; return data_get(J, o, key, &t); }
static int data_del(JS *J, jobj *o, jstr *key) { jsctx *X = J->user; char a[256]; if (data_name(X, key, a, sizeof a)) { dom_remove_attribute(X->d, (uint32_t)(uintptr_t)o->hdata, a); page_mark_dirty(X->pg); } return 1; }
static const jhost h_dataset = { data_get, data_put, data_has, data_del, "DOMStringMap" };

static jv host_for(jsctx *X, jobj *proto, const jhost *h, uint32_t n) {
    jobj *o = js_obj_new(X->J, proto, C_HOST); if (!o) return JV_UNDEF; o->host = h; o->hdata = (void *)(uintptr_t)n; return jv_fromobj(o);
}
static jv host_cached(jsctx *X, jobj *proto, const jhost *h, uint32_t n, const char *key) {
    jobj *w = jsx_wrap(X, n); if (!w) return host_for(X, proto, h, n);
    jstr *k = js_intern_cstr(X->J, key); jv v;
    if (k && !js_get(X->J, w, k, &v) && jv_isobj(v) && jv_obj(v)->host == h) return v;
    v = host_for(X, proto, h, n);
    if (k && jv_isobj(v)) js_define(X->J, w, k, v, PF_DONTENUM);
    return v;
}
jv jsx_classlist(jsctx *X, uint32_t n) { return host_cached(X, X->proto_tokens, &h_tokens, n, "\001classList"); }
jv jsx_dataset(jsctx *X, uint32_t n) { return host_cached(X, X->J->objproto, &h_dataset, n, "\001dataset"); }

static int match_common(JS *J, jv self, int argc, jv *argv, jv *ret, int walk) {
    jsctx *X = J->user; SELFN; STR(s, ARG(0)); uint32_t found = 0;
    int ok = cs_closest(X->d, s, (uint32_t)strlen(s), n, walk, &found); free(s);
    if (!ok) return jsx_err_dom(J, "SYNTAX_ERR");
    if (walk) *ret = found ? jv_fromobj(jsx_wrap(X, found)) : JV_NULL; else *ret = jv_bool(found != 0);
    return 0;
}
M(m_matches) { return match_common(J, self, argc, argv, ret, 0); }
M(m_closest) { return match_common(J, self, argc, argv, ret, 1); }

static uint32_t arg_node(jsctx *X, jv v) {
    uint32_t c = jsx_node_of(X, v); if (c) return c;
    char *s = jsx_tostr(X, v, 0); if (!s) return 0; c = dom_create_text(X->d, s); free(s); return c;
}
static int place(JS *J, jv self, int argc, jv *argv, int where) {
    jsctx *X = J->user; SELFN; uint32_t parent = where < 2 ? n : dom_parent(X->d, n); if (!parent) return 0;
    uint32_t ref = where == 1 ? dom_first_child(X->d, parent) : where == 2 || where == 4 ? n : where == 3 ? dom_next_sibling(X->d, n) : 0;
    for (;;) { int in = 0; for (int i = 0; ref && i < argc; i++) if (jsx_node_of(X, argv[i]) == ref) in = 1; if (!in) break; ref = dom_next_sibling(X->d, ref); }
    int keep = 0;
    for (int i = 0; i < argc; i++) { uint32_t c = arg_node(X, argv[i]); if (!c) return 1; if (c == n) keep = 1; if (jsx_insert_node(X, parent, c, ref)) return 1; }
    if (where == 4 && !keep && dom_parent(X->d, n) == parent) dom_remove(X->d, n);
    page_mark_dirty(X->pg); return 0;
}
M(m_append) { (void)ret; return place(J, self, argc, argv, 0); }
M(m_prepend) { (void)ret; return place(J, self, argc, argv, 1); }
M(m_before) { (void)ret; return place(J, self, argc, argv, 2); }
M(m_after) { (void)ret; return place(J, self, argc, argv, 3); }
M(m_replaceWith) { (void)ret; return place(J, self, argc, argv, 4); }

static int adjacent(jsctx *X, uint32_t n, const char *pos, uint32_t *parent, uint32_t *ref, int *ok) {
    *ok = 1;
    if (!strcasecmp(pos, "beforebegin")) { *parent = dom_parent(X->d, n); *ref = n; }
    else if (!strcasecmp(pos, "afterbegin")) { *parent = n; *ref = dom_first_child(X->d, n); }
    else if (!strcasecmp(pos, "beforeend")) { *parent = n; *ref = 0; }
    else if (!strcasecmp(pos, "afterend")) { *parent = dom_parent(X->d, n); *ref = dom_next_sibling(X->d, n); }
    else *ok = 0;
    return *ok && *parent && dom_node_kind(X->d, *parent) != DOM_DOCUMENT;
}
M(m_insertAdjacentHTML) { BEGIN; SELFN; STR(pos, ARG(0)); char *html = jsx_tostr(X, ARG(1), 0); if (!html) { free(pos); return 1; }
    uint32_t p = 0, ref = 0; int ok, can = adjacent(X, n, pos, &p, &ref, &ok); free(pos);
    if (can) { uint32_t cx = is_el(X, p) && dom_node_atom(X->d, p) != T_html ? p : 0;
        uint32_t fr = html_parse_fragment_ns(X->d, cx ? dom_node_atom(X->d, cx) : T_body, cx ? dom_element_ns(X->d, cx) : 0, html, (uint32_t)strlen(html)), c;
        while (fr && (c = dom_first_child(X->d, fr))) { dom_remove(X->d, c); if (jsx_insert_node(X, p, c, ref)) { free(html); return 1; } }
        page_mark_dirty(X->pg); }
    free(html); return ok && can ? 0 : js_throw(J, 1, ok ? "NO_MODIFICATION_ALLOWED_ERR" : "SYNTAX_ERR"); }
static int adjacent_node(JS *J, jsctx *X, uint32_t n, jv where, uint32_t c) {
    STR(pos, where); uint32_t p = 0, ref = 0; int ok, can = adjacent(X, n, pos, &p, &ref, &ok); free(pos);
    if (!ok) return jsx_err_dom(J, "SYNTAX_ERR");
    if (can && c) { if (jsx_insert_node(X, p, c, ref)) return 1; page_mark_dirty(X->pg); }
    return 0;
}
M(m_insertAdjacentElement) { BEGIN; SELFN; uint32_t c = jsx_node_of(X, ARG(1)); if (!is_el(X, c)) return js_throw(J, 4, "Argument is not an Element"); if (adjacent_node(J, X, n, ARG(0), c)) return 1; *ret = ARG(1); return 0; }
M(m_insertAdjacentText) { BEGIN; SELFN; STR(t, ARG(1)); uint32_t c = dom_create_text(X->d, t); free(t); return adjacent_node(J, X, n, ARG(0), c); }
M(m_toggleAttribute) { BEGIN; SELFN; STR(a, ARG(0)); int has = dom_get_attribute(X->d, n, a) != 0, want = argc > 1 ? js_to_boolean(argv[1]) : !has;
    if (is_el(X, n)) { if (want && !has) dom_set_attribute(X->d, n, a, ""); else if (!want && has) dom_remove_attribute(X->d, n, a); page_mark_dirty(X->pg); }
    free(a); *ret = jv_bool(want); return 0; }

static const jhost h_storage;
static web_storage *store_of(jsctx *X, jobj *o) { return page_storage(X->pg, (int)(uintptr_t)o->hdata); }
#define SELFS if (!jv_isobj(self) || jv_obj(self)->host != &h_storage) return js_throw(J, 4, "Illegal invocation"); web_storage *s = store_of(X, jv_obj(self))
M(s_getItem) { BEGIN; SELFS; STR(k, ARG(0)); const char *v = web_storage_get(s, k); free(k); *ret = v ? jvs(X, v) : JV_NULL; return 0; }
M(s_setItem) { BEGIN; SELFS; STR(k, ARG(0)); char *v = jsx_tostr(X, ARG(1), 0); if (!v) { free(k); return 1; } int ok = !s || web_storage_set(s, k, v, 0); free(k); free(v); return ok ? 0 : js_throw(J, -1, "QUOTA_EXCEEDED_ERR"); }
M(s_removeItem) { BEGIN; SELFS; STR(k, ARG(0)); web_storage_remove(s, k, 0); free(k); return 0; }
M(s_clear) { BEGIN; SELFS; web_storage_clear(s); return 0; }
M(s_key) { BEGIN; SELFS; double d = 0; if (js_to_number(J, ARG(0), &d)) return 1; const char *k = d >= 0 && d < 1e6 ? web_storage_key(s, (uint32_t)d) : 0; *ret = k ? jvs(X, k) : JV_NULL; return 0; }
static int storage_method(const char *k) {
    static const char *const m[] = { "getItem", "setItem", "removeItem", "clear", "key", "toString", "valueOf", "hasOwnProperty", "constructor", 0 };
    for (int i = 0; m[i]; i++) if (!strcmp(k, m[i])) return 1; return 0;
}
static int storage_get(JS *J, jobj *o, jstr *key, jv *out) {
    jsctx *X = J->user; web_storage *s = store_of(X, o); if (key == J->a_length) { *out = jv_num(web_storage_length(s)); return 1; }
    char *k = jsx_tostr(X, jv_fromstr(key), 0); if (!k) return 0; const char *v = storage_method(k) ? 0 : web_storage_get(s, k); free(k); if (!v) return 0; *out = jvs(X, v); return 1;
}
static int storage_put(JS *J, jobj *o, jstr *key, jv val) {
    jsctx *X = J->user; web_storage *s = store_of(X, o); char *k = jsx_tostr(X, jv_fromstr(key), 0); if (!k) return -1;
    char *v = jsx_tostr(X, val, 0); if (!v) { free(k); return -1; } int ok = !s || web_storage_set(s, k, v, 0); free(k); free(v);
    return ok ? 1 : (js_throw(J, -1, "QUOTA_EXCEEDED_ERR"), -1);
}
static int storage_has(JS *J, jobj *o, jstr *key) { jv t; return storage_get(J, o, key, &t); }
static int storage_del(JS *J, jobj *o, jstr *key) { jsctx *X = J->user; char *k = jsx_tostr(X, jv_fromstr(key), 0); if (k) { web_storage_remove(store_of(X, o), k, 0); free(k); } return 1; }
static const jhost h_storage = { storage_get, storage_put, storage_has, storage_del, "Storage" };

static jv json_call(jsctx *X, const char *fname, jv arg, int *err) {
    JS *J = X->J; jv json = JV_UNDEF, f = JV_UNDEF, r = JV_UNDEF; *err = 1;
    if (js_get(J, J->global, js_intern_cstr(J, "JSON"), &json) || !jv_isobj(json)) return r;
    if (js_get(J, jv_obj(json), js_intern_cstr(J, fname), &f) || !js_typeof_is_callable(f)) return r;
    *err = js_call(J, f, json, 1, &arg, &r); return r;
}
static int push_common(JS *J, jv self, int argc, jv *argv, int replace) {
    jsctx *X = J->user; (void)self; char *state = 0, *u = 0; int err;
    jv s = json_call(X, "stringify", ARG(0), &err); if (err) return 1;
    if (JV_TAGOF(s) != JT_UNDEF) { state = jsx_tostr(X, s, 0); if (!state) return 1; }
    if (argc > 2 && JV_TAGOF(argv[2]) != JT_NULL && JV_TAGOF(argv[2]) != JT_UNDEF) { u = jsx_tostr(X, argv[2], 0); if (!u) { free(state); return 1; } }
    int ok = page_push_state(X->pg, u, state, replace); free(state); free(u);
    return ok ? 0 : js_throw(J, -1, "SECURITY_ERR");
}
M(h_pushState) { (void)ret; return push_common(J, self, argc, argv, 0); }
M(h_replaceState) { (void)ret; return push_common(J, self, argc, argv, 1); }
static jv parse_state(jsctx *X, const char *json) {
    if (!json) return JV_NULL; int err; jv r = json_call(X, "parse", jvs(X, json), &err); if (err) { X->J->exc = JV_UNDEF; return JV_NULL; } return r;
}
M(h_state) { BEGIN; *ret = parse_state(X, page_history_state(X->pg)); return 0; }
M(h_length) { BEGIN; *ret = jv_num(page_history_length(X->pg)); return 0; }

static void fire_window(jsctx *X, jobj *e) {
    JS *J = X->J; jv *sp0 = J->sp; js_push(J, jv_fromobj(e)); J->ops = 0; J->halted = 0; J->exc = JV_UNDEF; jsx_dispatch_event_obj(X, 0, e); J->sp = sp0;
}
void jsx_fire_popstate(jsctx *X, const char *json) {
    jobj *e = jsx_make_event(X, "popstate", 1, 0); if (!e) return; jv *sp0 = X->J->sp; js_push(X->J, jv_fromobj(e));
    js_define_cstr(X->J, e, "state", parse_state(X, json), 0); fire_window(X, e); X->J->sp = sp0;
}
void jsx_fire_resize(jsctx *X) {
    jobj *e = jsx_make_event(X, "resize", 0, 0); if (!e) return; jv *sp0 = X->J->sp; js_push(X->J, jv_fromobj(e)); fire_window(X, e); X->J->sp = sp0;
}
void jsx_fire_hashchange(jsctx *X, const char *old_url, const char *new_url) {
    jobj *e = jsx_make_event(X, "hashchange", 0, 0); if (!e) return; jv *sp0 = X->J->sp; js_push(X->J, jv_fromobj(e));
    js_define_cstr(X->J, e, "oldURL", jvs(X, old_url), 0); js_define_cstr(X->J, e, "newURL", jvs(X, new_url), 0); fire_window(X, e); X->J->sp = sp0;
}

M(mm_noop) { (void)J; (void)self; (void)argc; (void)argv; (void)ret; return 0; }
M(w_matchMedia) { BEGIN; STR(q, ARG(0)); int w, h; page_viewport(X->pg, &w, &h);
    jobj *o = js_obj_new(J, J->objproto, C_OBJECT); if (!o) { free(q); return 0; } *ret = jv_fromobj(o);
    js_define_cstr(J, o, "media", jvs(X, q), 0); js_define_cstr(J, o, "matches", jv_bool(cs_media_matches(q, w, h)), 0); free(q);
    js_define_cstr(J, o, "onchange", JV_NULL, 0);
    def(X, o, "addListener", mm_noop, 1); def(X, o, "removeListener", mm_noop, 1); def(X, o, "addEventListener", mm_noop, 2); def(X, o, "removeEventListener", mm_noop, 2); return 0; }

static int event_new(JS *J, int argc, jv *argv, jv *ret, int custom) {
    jsctx *X = J->user; if (!argc) return js_throw(J, 4, "1 argument required"); STR(t, argv[0]);
    jv b = JV_UNDEF, c = JV_UNDEF, d = JV_NULL, cmp = JV_UNDEF;
    if (argc > 1 && jv_isobj(argv[1])) { jobj *o = jv_obj(argv[1]); if (js_get(J, o, js_intern_cstr(J, "bubbles"), &b) || js_get(J, o, js_intern_cstr(J, "cancelable"), &c) || js_get(J, o, js_intern_cstr(J, "composed"), &cmp) || (custom && js_get(J, o, js_intern_cstr(J, "detail"), &d))) { free(t); return 1; } }
    jobj *e = jsx_make_event(X, t, js_to_boolean(b), js_to_boolean(c)); free(t); if (!e) return 0; *ret = jv_fromobj(e);
    js_define_cstr(J, e, "composed", jv_bool(js_to_boolean(cmp)), PF_DONTENUM);
    if (custom) js_define_cstr(J, e, "detail", JV_TAGOF(d) == JT_UNDEF ? JV_NULL : d, 0);
    return 0;
}
M(w_Event) { (void)self; return event_new(J, argc, argv, ret, 0); }
M(w_CustomEvent) { (void)self; return event_new(J, argc, argv, ret, 1); }
M(ev_initCustomEvent) { BEGIN; if (!jv_isobj(self)) return 0; jobj *e = jv_obj(self);
    js_put(J, e, js_intern_cstr(J, "type"), ARG(0)); js_put(J, e, js_intern_cstr(J, "bubbles"), jv_bool(js_to_boolean(ARG(1)))); js_put(J, e, js_intern_cstr(J, "cancelable"), jv_bool(js_to_boolean(ARG(2)))); js_put(J, e, js_intern_cstr(J, "detail"), ARG(3)); return 0; }

void jsx_init_html5(jsctx *X) {
    JS *J = X->J; jobj *p = X->proto_node, *g = J->global;
    X->proto_tokens = js_obj_new(J, J->objproto, C_OBJECT); X->proto_storage = js_obj_new(J, J->objproto, C_OBJECT);
    jobj *t = X->proto_tokens;
    def(X, t, "contains", t_contains, 1); def(X, t, "add", t_add, 1); def(X, t, "remove", t_remove, 1); def(X, t, "toggle", t_toggle, 1); def(X, t, "replace", t_replace, 2); def(X, t, "item", t_item, 1); def(X, t, "toString", t_toString, 0);
    def(X, p, "matches", m_matches, 1); def(X, p, "webkitMatchesSelector", m_matches, 1); def(X, p, "msMatchesSelector", m_matches, 1); def(X, p, "closest", m_closest, 1);
    def(X, p, "append", m_append, 0); def(X, p, "prepend", m_prepend, 0); def(X, p, "before", m_before, 0); def(X, p, "after", m_after, 0); def(X, p, "replaceWith", m_replaceWith, 0);
    def(X, p, "insertAdjacentHTML", m_insertAdjacentHTML, 2); def(X, p, "insertAdjacentElement", m_insertAdjacentElement, 2); def(X, p, "insertAdjacentText", m_insertAdjacentText, 2);
    def(X, p, "toggleAttribute", m_toggleAttribute, 1);
    jobj *s = X->proto_storage;
    def(X, s, "getItem", s_getItem, 1); def(X, s, "setItem", s_setItem, 2); def(X, s, "removeItem", s_removeItem, 1); def(X, s, "clear", s_clear, 0); def(X, s, "key", s_key, 1);
    for (int i = 0; i < 2; i++) { jv v = host_for(X, s, &h_storage, (uint32_t)i); js_define_cstr(J, g, i ? "sessionStorage" : "localStorage", v, PF_DONTENUM); }
    def(X, X->history, "pushState", h_pushState, 2); def(X, X->history, "replaceState", h_replaceState, 2);
    jobj *tmp = js_obj_new(J, J->objproto, C_OBJECT);
    jobj *f = js_define_native(J, tmp, "state", h_state, 0); if (f) js_define_accessor(J, X->history, js_intern_cstr(J, "state"), jv_fromobj(f), 0, PF_DONTENUM);
    f = js_define_native(J, tmp, "length", h_length, 0); if (f) js_define_accessor(J, X->history, js_intern_cstr(J, "length"), jv_fromobj(f), 0, PF_DONTENUM);
    def(X, g, "matchMedia", w_matchMedia, 1);
    def(X, X->proto_event, "initCustomEvent", ev_initCustomEvent, 4);
    for (int i = 0; i < 2; i++) { f = js_define_native(J, g, i ? "CustomEvent" : "Event", i ? w_CustomEvent : w_Event, 1); if (f) { f->ext = 1; js_define_cstr(J, f, "prototype", jv_fromobj(X->proto_event), PF_DONTENUM); } }
}

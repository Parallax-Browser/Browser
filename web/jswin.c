#define _POSIX_C_SOURCE 200809L
#include "jsdom.h"
static void slow_note(const char *what, uint64_t t0);
#include "../net/url.h"
#include "../platform/platform.h"
#include "../parse/tree.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <math.h>
#include <sys/random.h>
#if !defined(GEKKO) && !defined(__wii__) && !defined(DISABLE_NODE) && (defined(__linux__) || defined(__APPLE__))
#define NODE_MODE 1
#include <signal.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#endif
#define ARG(i) ((i) < argc ? argv[i] : JV_UNDEF)
#define M(name) static int name(JS *J, jv self, int argc, jv *argv, jv *ret)
#define BEGIN jsctx *X = (jsctx *)J->user; (void)X; (void)self; (void)argc; (void)argv; (void)ret

static jv jvs(jsctx *X, const char *s) { jstr *r = jsx_s(X, s ? s : ""); return r ? jv_fromstr(r) : JV_UNDEF; }
static void report(jsctx *X, const char *what) {
    char b[300]; if (!js_exc_text(X->J, b, sizeof b)) snprintf(b, sizeof b, "unknown error"); snprintf(X->err, sizeof X->err, "%.255s", b);
    char m[420]; snprintf(m, sizeof m, "[js] %s: %s", what, b); plat_log(m);
}

#include "../style/style.h"
#include "../media/mse.h"
#include "../parse/charset.h"
#include "webapi.inc"
typedef struct { uint32_t target, node; uint8_t type; char attr[31]; } jmut;
static void on_mutation(void *ctx, int type, uint32_t target, uint32_t node, const char *attr) {
    jsctx *X = ctx; if (!target || X->muts.len >= 20000) return;
    jmut *m = vec_push(&X->muts, sizeof *m); if (!m) return;
    m->type = (uint8_t)type; m->target = target; m->node = node; snprintf(m->attr, sizeof m->attr, "%s", attr ? attr : "");
}
static jobj *mutation_list(jsctx *X, uint32_t from) {
    JS *J = X->J; jobj *a = js_array_new(J, 0); if (!a) return 0;
    js_push(J, jv_fromobj(a));
    uint32_t n = X->muts.len, k = 0;
    for (uint32_t i = from; i < n; i++) {
        const jmut *m = (const jmut *)X->muts.data + i; jmut c = *m;
        js_put_index(J, a, k++, jv_num(c.type));
        js_put_index(J, a, k++, jv_fromobj(jsx_wrap(X, c.target)));
        js_put_index(J, a, k++, c.node ? jv_fromobj(jsx_wrap(X, c.node)) : JV_NULL);
        js_put_index(J, a, k++, c.attr[0] ? jvs(X, c.attr) : JV_NULL);
    }
    return a;
}
void jsx_ce_flush(jsctx *X) {
    JS *J = X->J; jv cb;
    if (!X->ce_sync || X->ce_seen >= X->muts.len || J->halted) return;
    if (js_get(J, J->keep, js_intern_cstr(J, "*mutcb*"), &cb) || !js_typeof_is_callable(cb)) return;
    jv *base = J->sp; jobj *a = mutation_list(X, X->ce_seen); if (!a) return;
    X->ce_seen = X->muts.len;
    jv argv[2] = { jv_fromobj(a), jv_bool(1) }, r;
    if (js_call(J, cb, JV_UNDEF, 2, argv, &r)) { report(X, "custom element"); J->exc = JV_UNDEF; }
    J->sp = base;
}
void jsx_geometry(jsctx *X) {
    JS *J = X->J; jv cb;
    X->geo_pending = 0;
    if (!X->geo_obs || js_get(J, J->keep, js_intern_cstr(J, "*geocb*"), &cb) || !js_typeof_is_callable(cb)) return;
    J->sp = J->stack; J->ops = 0; J->halted = 0; jv r;
    if (js_call(J, cb, JV_UNDEF, 0, 0, &r)) { report(X, "observer"); J->exc = JV_UNDEF; }
    J->sp = J->stack;
}
static int is_js_script(dom_document *d, uint32_t n);
static int js_mime(const char *t, int strip) {
    static const char *const known[] = { "application/ecmascript", "application/javascript", "application/x-ecmascript", "application/x-javascript", "text/ecmascript", "text/javascript", "text/javascript1.0", "text/javascript1.1", "text/javascript1.2", "text/javascript1.3", "text/javascript1.4", "text/javascript1.5", "text/jscript", "text/livescript", "text/x-ecmascript", "text/x-javascript" };
    char b[64]; if (strip) while (*t == ' ' || *t == '\t' || *t == '\n' || *t == '\f' || *t == '\r') t++;
    size_t n = strcspn(t, ";"); if (strip) while (n && strchr(" \t\n\f\r", t[n - 1])) n--;
    if (n >= sizeof b) return 0; memcpy(b, t, n); b[n] = 0;
    for (size_t k = 0; k < sizeof known / sizeof *known; k++) if (!strcasecmp(b, known[k])) return 1;
    return 0;
}
static void deliver_mutations(jsctx *X) {
    JS *J = X->J;
    for (int round = 0; round < 4 && X->muts.len; round++) {
        prop *p; jv cb = JV_UNDEF; jv h; if (!js_get(J, J->keep, js_intern_cstr(J, "*mutcb*"), &h)) cb = h; (void)p;
        if (!js_typeof_is_callable(cb)) { X->muts.len = 0; return; }
        J->sp = J->stack; J->ops = 0; J->halted = 0;
        jobj *a = mutation_list(X, 0); if (!a) return;
        uint32_t seen = X->ce_seen; X->muts.len = 0; X->ce_seen = 0;
        jv argv[3] = { jv_fromobj(a), jv_bool(0), jv_num(seen) }, r;
        if (js_call(J, cb, JV_UNDEF, 3, argv, &r)) { report(X, "MutationObserver"); J->exc = JV_UNDEF; }
        J->sp = J->stack; page_mark_dirty(X->pg);
    }
}
M(n_utf8) {
    BEGIN; const uint8_t *d; size_t n; strbuf o; strbuf_init(&o, MEM_JS); if (js_get_bytes(J, ARG(0), &d, &n) && n < (1u << 28)) charset_decode_page(d, (uint32_t)n, "utf-8", &o, 0);
    jstr *r = js_str_utf8(J, strbuf_cstr(&o), o.len); strbuf_free(&o); *ret = r ? jv_fromstr(r) : JV_UNDEF; return 0;
}
M(n_encname) {
    BEGIN; char *l = jsx_tostr(X, ARG(0), 0); if (!l) return 1; const char *nm = charset_name(l); free(l);
    *ret = nm ? jvs(X, nm) : JV_NULL; return 0;
}
M(n_decode) {
    BEGIN; const uint8_t *d; size_t n; char name[32]; if (!js_get_bytes(J, ARG(0), &d, &n) || n >= (1u << 28) || !js_to_cstr(J, ARG(1), name, sizeof name)) return 0;
    strbuf o; strbuf_init(&o, MEM_JS); int err = 0; uint32_t used = charset_decode_as(d, (uint32_t)n, name, js_to_boolean(ARG(2)), &o, &err);
    jstr *r = js_str_utf8(J, strbuf_cstr(&o), o.len); strbuf_free(&o); if (!r) return 1;
    jobj *a = js_array_new(J, 3); if (!a) return 1; *ret = jv_fromobj(a);
    js_define_cstr(J, a, "0", jv_fromstr(r), 0); js_define_cstr(J, a, "1", jv_num(used), 0); js_define_cstr(J, a, "2", jv_num(err), 0); return 0;
}
M(n_mse) {
    BEGIN; double op = 0, id = 0, a = 0, b = 0; js_to_number(J, ARG(0), &op); js_to_number(J, ARG(1), &id); *ret = jv_num(0);
    if (op == 0) { *ret = jv_num(page_mse_new(X->pg)); return 0; }
    if (op == 8) { char *m = jsx_tostr(X, ARG(1), 0); *ret = jv_num(m && mse_type_supported(m)); free(m); return 0; }
    mse *s = page_mse(X->pg, (int)id); if (!s) return 0; if (argc > 2) js_to_number(J, ARG(2), &a); if (argc > 3 && !jv_isobj(ARG(3))) js_to_number(J, ARG(3), &b);
    if (op == 1) { char *m = jsx_tostr(X, ARG(2), 0); *ret = jv_num(m ? mse_add_buffer(s, m) : -1); free(m); }
    else if (op == 2) { const uint8_t *d; size_t n; uint64_t ma = plat_now_ms(); *ret = jv_num(js_get_bytes(J, ARG(3), &d, &n) ? mse_append(s, (int)a, d, n) : -1); slow_note("mse appendBuffer (native)", ma); }
    else if (op == 3) mse_abort(s, (int)a);
    else if (op == 4) { double c = 0; if (argc > 4) js_to_number(J, ARG(4), &c); mse_remove(s, (int)a, b, c); }
    else if (op == 5) { double r[32]; int n = mse_buffered(s, (int)a, r, 16); jobj *arr = js_array_new(J, (uint32_t)n * 2); if (!arr) return 0; *ret = jv_fromobj(arr); for (int i = 0; i < n * 2; i++) { char k[12]; snprintf(k, sizeof k, "%d", i); js_define_cstr(J, arr, k, jv_num(r[i]), 0); } }
    else if (op == 6) mse_end(s, (int)a);
    else if (op == 7) { if (argc > 2) mse_set_duration(s, a); *ret = jv_num(mse_duration(s)); }
    return 0;
}
M(n_cssKnown) { BEGIN; char *n = jsx_tostr(X, ARG(0), 0); *ret = jv_num(n ? cs_property_support(n) : 0); free(n); return 0; }
M(n_observe) {
    BEGIN; double how = 0; js_to_number(J, ARG(0), &how);
    if (how == 3) { X->geo_obs = X->geo_pending = 1; return 0; }
    X->d->mutated = on_mutation; X->d->mutated_ctx = X;
    if (how == 2 && !X->ce_sync) { X->ce_sync = 1; X->ce_seen = X->muts.len; }
    return 0;
}
M(n_pending) { BEGIN; if (!X->muts.len) { *ret = JV_NULL; return 0; } jobj *a = mutation_list(X, 0); if (!a) return 1; uint32_t seen = X->ce_seen; X->muts.len = 0; X->ce_seen = 0; js_define_cstr(J, a, "seen", jv_num(seen), PF_DONTENUM); *ret = jv_fromobj(a); return 0; }
M(n_deliver) { BEGIN; return js_define(J, J->keep, js_intern_cstr(J, "*mutcb*"), ARG(0), 0); }
M(n_eventProtos) { BEGIN; return js_define(J, J->keep, js_intern_cstr(J, "*evproto*"), ARG(0), 0); }
M(n_unreflect) { BEGIN; jstr *k; char tag[24]; if (js_to_string(J, ARG(0), &k) || !js_to_cstr(J, ARG(1), tag, sizeof tag)) return 1; k = js_intern(J, k); jsx_unreflect(X, k, strcmp(tag, "*") ? tag : ""); return 0; }
M(n_attrNames) { BEGIN; uint32_t n = jsx_node_of(X, ARG(0)); jobj *a = js_array_new(J, 0); if (!a) return 1; *ret = jv_fromobj(a); const char *an, *av; uint32_t k = 0;
    for (uint32_t i = 0; n && dom_attr_at(X->d, n, i, &an, &av); i++) js_put_index(J, a, k++, jvs(X, an)); return 0; }
M(n_geometry) { BEGIN; return js_define(J, J->keep, js_intern_cstr(J, "*geocb*"), ARG(0), 0); }
M(n_inert) {
    BEGIN; uint32_t n = jsx_node_of(X, ARG(0)), p; *ret = JV_FALSE; if (!n) return 0;
    while ((p = dom_parent(X->d, n))) n = p;
    if (dom_node_kind(X->d, n) != DOM_DOCUMENT_FRAGMENT) return 0;
    for (uint32_t i = 0; i < X->d->templates.len; i++) if (((const uint32_t *)X->d->templates.data)[2 * i + 1] == n) { *ret = JV_TRUE; break; }
    return 0;
}
M(n_root) {
    BEGIN; uint32_t n = jsx_node_of(X, ARG(0)), p; *ret = JV_UNDEF; if (!n) return 0;
    while ((p = dom_parent(X->d, n))) n = p;
    jobj *o = jsx_wrap(X, n); if (o) *ret = jv_fromobj(o); return 0;
}
M(n_random) { BEGIN; unsigned char b = 0; if (getrandom(&b, 1, 0) != 1) return js_throw(J, -1, "no random source"); *ret = jv_num(b); return 0; }
M(n_newDocument) { BEGIN; uint32_t n = dom_create_document_node(X->d); if (n && argc && jsx_node_of(X, ARG(0))) page_set_frame_doc(X->pg, n, jsx_node_of(X, ARG(0))); *ret = n ? jv_fromobj(jsx_wrap(X, n)) : JV_NULL; return 0; }
M(n_currentScript) { BEGIN; *ret = X->in_script && X->cur_script ? jv_fromobj(jsx_wrap(X, X->cur_script)) : JV_NULL; return 0; }
M(n_attachShadow) { BEGIN; uint32_t h = jsx_node_of(X, ARG(0)); uint32_t f = h ? dom_shadow_root(X->d, h, 1) : 0; *ret = f ? jv_fromobj(jsx_wrap(X, f)) : JV_NULL; return 0; }
M(n_shadowOf) { BEGIN; uint32_t h = jsx_node_of(X, ARG(0)); uint32_t f = h && X->d->shadows.len ? dom_shadow_root(X->d, h, 0) : 0; *ret = f ? jv_fromobj(jsx_wrap(X, f)) : JV_NULL; return 0; }
M(n_hit) {
    BEGIN; double x = 0, y = 0; if (js_to_number(J, ARG(0), &x) || js_to_number(J, ARG(1), &y)) return 1; *ret = JV_NULL;
    if (x >= 0 && y >= 0 && x < 1e7 && y < 1e7) { uint32_t n = page_hit_test(X->pg, (int)(x * cs_zoom) + X->scroll_x, (int)(y * cs_zoom) + X->scroll_y); if (n) *ret = jv_fromobj(jsx_wrap(X, n)); }
    return 0;
}
M(n_shadowHost) { BEGIN; uint32_t f = jsx_node_of(X, ARG(0)); uint32_t h = f ? dom_shadow_host(X->d, f) : 0; *ret = h ? jv_fromobj(jsx_wrap(X, h)) : JV_NULL; return 0; }
M(w_dispatchEvent) { BEGIN; if (!jv_isobj(ARG(0))) return js_throw(J, 4, "dispatchEvent needs an Event"); *ret = jv_bool(jsx_dispatch_event_obj(X, 0, jv_obj(argv[0]))); return 0; }
M(n_framed) { BEGIN; *ret = jv_bool(page_is_framed(X->pg)); return 0; }
M(n_post) {
    BEGIN; int where = jv_isobj(ARG(0)) ? 2 : js_to_boolean(ARG(0)) ? 1 : 0; uint32_t node = where == 2 ? jsx_node_of(X, ARG(0)) : 0;
    char *json = jsx_tostr(X, ARG(1), 0), *to = jsx_tostr(X, ARG(2), 0); if (json && to) page_post(X->pg, where, node, json, to); free(json); free(to); return 0;
}
M(n_onunhandled) { BEGIN; return js_define(J, J->keep, js_intern_cstr(J, "*unhcb*"), ARG(0), 0); }
M(n_onmessage) { BEGIN; return js_define(J, J->keep, js_intern_cstr(J, "*msgcb*"), ARG(0), 0); }
static void run_jobs(jsctx *X);
void jsx_message(jsctx *X, const char *json, const char *origin, uint32_t node) {
    JS *J = X->J; jv fn = JV_UNDEF; if (js_get(J, J->keep, js_intern_cstr(J, "*msgcb*"), &fn) || !js_typeof_is_callable(fn)) return;
    J->ops = 0; J->halted = 0; J->exc = JV_UNDEF; J->sp = J->stack;
    jv *b = J->sp; jv a[3]; a[0] = json ? jv_fromstr(jsx_s(X, json)) : JV_NULL; js_push(J, a[0]); a[1] = jv_fromstr(jsx_s(X, origin)); js_push(J, a[1]); a[2] = node ? jv_fromobj(jsx_wrap(X, node)) : JV_NULL; js_push(J, a[2]);
    jv r = JV_UNDEF; if (js_call(J, fn, JV_UNDEF, 3, a, &r)) { report(X, "message"); J->exc = JV_UNDEF; } J->sp = b; run_jobs(X);
}
static void init_webapi(jsctx *X) {
    JS *J = X->J; jobj *nat = js_obj_new(J, J->objproto, C_OBJECT); if (!nat) return;
    js_define_cstr(J, J->global, "__native", jv_fromobj(nat), PF_DONTENUM);
    jsx_define_value(X, nat); js_define_native(J, nat, "framed", n_framed, 0); js_define_native(J, nat, "post", n_post, 3); js_define_native(J, nat, "onmessage", n_onmessage, 1); js_define_native(J, nat, "onunhandled", n_onunhandled, 1); js_define_native(J, nat, "observe", n_observe, 1); js_define_native(J, nat, "deliver", n_deliver, 1); js_define_native(J, nat, "pending", n_pending, 0); js_define_native(J, nat, "geometry", n_geometry, 1); js_define_native(J, nat, "eventProtos", n_eventProtos, 1); js_define_native(J, nat, "unreflect", n_unreflect, 2); js_define_native(J, nat, "attrNames", n_attrNames, 1);
    js_define_native(J, nat, "random", n_random, 0); js_define_native(J, nat, "root", n_root, 1); js_define_native(J, nat, "inert", n_inert, 1); js_define_native(J, nat, "cssKnown", n_cssKnown, 1); js_define_native(J, nat, "mse", n_mse, 5); js_define_native(J, nat, "utf8", n_utf8, 1); js_define_native(J, nat, "encname", n_encname, 1); js_define_native(J, nat, "decode", n_decode, 3); js_define_native(J, nat, "currentScript", n_currentScript, 0); js_define_native(J, nat, "newDocument", n_newDocument, 0); js_define_native(J, nat, "attachShadow", n_attachShadow, 1); js_define_native(J, nat, "shadowOf", n_shadowOf, 1); js_define_native(J, nat, "shadowHost", n_shadowHost, 1); js_define_native(J, nat, "hit", n_hit, 2);
    js_define_native(J, J->global, "dispatchEvent", w_dispatchEvent, 1);
    jv r; J->ops = 0;
    if (js_run(J, webapi_js, sizeof webapi_js - 1, &r)) { report(X, "webapi"); J->exc = JV_UNDEF; }
    int ok; js_delete(J, J->global, js_intern_cstr(J, "__native"), &ok);
    js_gc(J);
}

static int import_mapped(jsctx *X, const char *spec, strbuf *out) {
    JS *J = X->J; dom_document *d = X->d; jv map = JV_UNDEF;
    if (js_get(J, J->keep, js_intern_cstr(J, "*importmap*"), &map)) return 0;
    if (!jv_isobj(map)) {
        uint32_t n = 0;
        for (uint32_t i = 1; i <= d->nodes.high && !n; i++) if (dom_node_kind(d, i) == DOM_ELEMENT && dom_node_atom(d, i) == T_script) { const char *t = dom_get_attribute(d, i, "type"); if (t && !strcasecmp(t, "importmap")) n = i; }
        if (!n) return 0;
        uint32_t tx = dom_first_child(d, n); const char *text = tx ? dom_node_text(d, tx) : 0; if (!text) return 0;
        jstr *s = js_str_utf8(J, text, (uint32_t)strlen(text)); if (!s) return 0;
        jv json, parse; if (js_get(J, J->global, js_intern_cstr(J, "JSON"), &json) || !jv_isobj(json) || js_get(J, jv_obj(json), js_intern_cstr(J, "parse"), &parse)) return 0;
        jv arg = jv_fromstr(s), whole, *sp0 = J->sp; js_push(J, arg);
        int bad = js_call(J, parse, json, 1, &arg, &whole); J->sp = sp0; if (bad) { J->exc = JV_UNDEF; return 0; }
        if (!jv_isobj(whole) || js_get(J, jv_obj(whole), js_intern_cstr(J, "imports"), &map) || !jv_isobj(map)) return 0;
        js_define(J, J->keep, js_intern_cstr(J, "*importmap*"), map, PF_DONTENUM);
    }
    size_t L = strlen(spec);
    for (size_t l = L; l; l--) {
        if (l < L && spec[l - 1] != '/') continue;
        jv v; if (js_get(J, jv_obj(map), js_intern(J, js_str_utf8(J, spec, (uint32_t)l)), &v) || JV_TAGOF(v) != JT_STR) continue;
        char *to = jsx_tostr(X, v, 0); if (!to) return 0; strbuf_append_cstr(out, to); strbuf_append_cstr(out, spec + l); free(to); return 1;
    }
    return 0;
}
static int load_module(JS *J, const char *spec, const char *base, char **src, uint32_t *len, char **url) {
    jsctx *X = (jsctx *)J->user;
    strbuf m; strbuf_init(&m, MEM_NET); int mapped = import_mapped(X, spec, &m); if (mapped) { spec = strbuf_cstr(&m); base = page_url(X->pg); }
    if (!mapped && strncmp(spec, "./", 2) && strncmp(spec, "../", 3) && spec[0] != '/' && !strstr(spec, "://") && strncmp(spec, "data:", 5)) { strbuf_free(&m); return 1; }
    strbuf o; strbuf_init(&o, MEM_NET);
    if (!url_resolve(base && *base ? base : page_url(X->pg), spec, &o)) { strbuf_free(&o); strbuf_free(&m); return 1; }
    strbuf_free(&m);
    *url = strdup(strbuf_cstr(&o)); strbuf_free(&o); if (!*url) return 1;
    if (src) { *src = page_fetch_text(X->pg, *url, len); if (!*src) return 1; }
    return 0;
}
static void report(jsctx *X, const char *what);
static void job_error(JS *J, const char *what) { report((jsctx *)J->user, what); }
static void job_unhandled(JS *J, jv promise, jv reason) {
    jv cb, r; if (js_get(J, J->keep, js_intern_cstr(J, "*unhcb*"), &cb) || !js_typeof_is_callable(cb)) return;
    jv av[2] = { promise, reason };
    if (js_call(J, cb, JV_UNDEF, 2, av, &r)) { report((jsctx *)J->user, "unhandledrejection"); J->exc = JV_UNDEF; }
}
static int jobs_pending(const jsctx *X) { const JS *J = X->J; return J->jobs && (uint32_t)J->job_head * 2 < J->jobs->alen; }
static void slow_note(const char *what, uint64_t t0) { static int on = -1; if (on < 0) on = getenv("PARALLAX_TIMING") != 0; if (on && plat_now_ms() - t0 >= 25) fprintf(stderr, "[js] %s %u ms\n", what, (unsigned)(plat_now_ms() - t0)); }
static void run_jobs_impl(jsctx *X);
static void run_jobs(jsctx *X) { uint64_t a = plat_now_ms(); run_jobs_impl(X); slow_note("promise jobs and mutation observers", a); }
static void run_jobs_impl(jsctx *X) { if (X->muts.len) deliver_mutations(X); if (jobs_pending(X)) { X->J->ops = 0; X->J->halted = 0; X->J->sp = X->J->stack; js_run_jobs(X->J); X->J->exc = JV_UNDEF; X->J->sp = X->J->stack; page_mark_dirty(X->pg); if (X->muts.len) deliver_mutations(X); } }

static jobj *event_proto(jsctx *X, const char *type) {
    JS *J = X->J; jv map, p;
    if (!*type || js_get(J, J->keep, js_intern_cstr(J, "*evproto*"), &map) || !jv_isobj(map) || js_get(J, jv_obj(map), js_intern_cstr(J, type), &p) || !jv_isobj(p)) return X->proto_event;
    return jv_obj(p);
}
jobj *jsx_make_event(jsctx *X, const char *type, int bubbles, int cancelable) {
    JS *J = X->J; jobj *e = js_obj_new(J, event_proto(X, type), C_OBJECT); if (!e) return 0;
    js_define_cstr(J, e, "type", jvs(X, type), 0); js_define_cstr(J, e, "bubbles", jv_bool(bubbles), 0); js_define_cstr(J, e, "cancelable", jv_bool(cancelable), 0);
    js_define_cstr(J, e, "target", JV_NULL, 0); js_define_cstr(J, e, "srcElement", JV_NULL, 0); js_define_cstr(J, e, "currentTarget", JV_NULL, 0); js_define_cstr(J, e, "eventPhase", jv_num(0), 0);
    js_define_cstr(J, e, "defaultPrevented", JV_FALSE, 0); js_define_cstr(J, e, "returnValue", JV_TRUE, 0); js_define_cstr(J, e, "cancelBubble", JV_FALSE, 0); js_define_cstr(J, e, "timeStamp", jv_num(X->now_ms), 0);
    return e;
}
static void prevent(JS *J, jobj *e) { js_put(J, e, js_intern_cstr(J, "defaultPrevented"), JV_TRUE); js_put(J, e, js_intern_cstr(J, "returnValue"), JV_FALSE); }
M(ev_preventDefault) { BEGIN; if (!jv_isobj(self) || X->in_passive) return 0; jv c; if (js_get(J, jv_obj(self), js_intern_cstr(J, "cancelable"), &c)) return 1; if (js_to_boolean(c)) prevent(J, jv_obj(self)); return 0; }
M(ev_stopPropagation) { BEGIN; if (jv_isobj(self)) js_put(J, jv_obj(self), js_intern_cstr(J, "cancelBubble"), JV_TRUE); return 0; }
M(ev_stopImmediate) { BEGIN; if (jv_isobj(self)) { js_put(J, jv_obj(self), js_intern_cstr(J, "cancelBubble"), JV_TRUE); js_put(J, jv_obj(self), js_intern_cstr(J, "immediateStop"), JV_TRUE); } return 0; }
M(ev_initEvent) { BEGIN; if (!jv_isobj(self)) return 0; jobj *e = jv_obj(self); js_put(J, e, js_intern_cstr(J, "type"), ARG(0)); js_put(J, e, js_intern_cstr(J, "bubbles"), jv_bool(js_to_boolean(ARG(1)))); js_put(J, e, js_intern_cstr(J, "cancelable"), jv_bool(js_to_boolean(ARG(2)))); return 0; }

static void motion_wanted(jsctx *X, jstr *type) {
    if (X->motion) return; char b[16]; uint32_t n = js_str_to_utf8(type, b, sizeof b - 1); b[n < sizeof b - 1 ? n : sizeof b - 1] = 0;
    if (strncmp(b, "animation", 9) && strncmp(b, "transition", 10)) return;
    X->motion = 1; page_motion_arm(X->pg);
}
int jsx_add_listener(jsctx *X, uint32_t node, jstr *type, jv fn, int capture, int ie) {
    motion_wanted(X, type);
    jlisten *ls = (void *)X->listeners.data; for (uint32_t i = 0; i < X->listeners.len; i++) if (ls[i].node == node && ls[i].type == type && ls[i].fn == fn && ls[i].capture == capture && ls[i].ie == ie) return 0;
    jlisten *l = vec_push(&X->listeners, sizeof(jlisten)); if (!l) return 0; l->node = node; l->type = type; l->fn = fn; l->capture = capture; l->ie = ie; l->once = l->passive = 0; l->signal = JV_UNDEF; return 1;
}
int jsx_remove_listener(jsctx *X, uint32_t node, jstr *type, jv fn, int capture, int ie) {
    jlisten *ls = (void *)X->listeners.data; for (uint32_t i = 0; i < X->listeners.len; i++) if (ls[i].node == node && ls[i].type == type && ls[i].fn == fn && ls[i].capture == capture && ls[i].ie == ie) { ls[i].fn = JV_UNDEF; ls[i].type = 0; return 1; } return 0;
}
static int option(jsctx *X, jv options, const char *name, jv *v) {
    *v = JV_UNDEF; return jv_isobj(options) ? js_get(X->J, jv_obj(options), js_intern_cstr(X->J, name), v) : 0;
}
int jsx_listen(jsctx *X, uint32_t node, jv type, jv fn, jv options) {
    JS *J = X->J; jstr *ty; jv cap = options, once = JV_UNDEF, passive = JV_UNDEF, signal = JV_UNDEF;
    if (js_to_string(J, type, &ty)) return 1; ty = js_intern(J, ty);
    if (jv_isobj(options) && (option(X, options, "capture", &cap) || option(X, options, "once", &once) || option(X, options, "passive", &passive) || option(X, options, "signal", &signal))) return 1;
    if (!jv_isobj(fn)) return 0;
    if (jv_isobj(signal)) { jv a; if (option(X, signal, "aborted", &a)) return 1; if (js_to_boolean(a)) return 0; }
    if (jsx_add_listener(X, node, ty, fn, js_to_boolean(cap), 0)) {
        jlisten *l = (jlisten *)X->listeners.data + X->listeners.len - 1; l->once = js_to_boolean(once); l->passive = js_to_boolean(passive); l->signal = signal;
    }
    return 0;
}
int jsx_unlisten(jsctx *X, uint32_t node, jv type, jv fn, jv options) {
    jstr *ty; jv cap = options; if (js_to_string(X->J, type, &ty)) return 1;
    if (jv_isobj(options) && option(X, options, "capture", &cap)) return 1;
    jsx_remove_listener(X, node, js_intern(X->J, ty), fn, js_to_boolean(cap), 0); return 0;
}
jv jsx_node_event_get(jsctx *X, uint32_t node, const char *ev) {
    jstr *t = js_intern_cstr(X->J, ev); jlisten *ls = (void *)X->listeners.data; for (uint32_t i = 0; i < X->listeners.len; i++) if (ls[i].node == node && ls[i].type == t && ls[i].capture == -1) return ls[i].fn;
    if (node) { char an[64]; snprintf(an, sizeof an, "on%s", ev); const char *src = dom_get_attribute(X->d, node, an); if (src && dom_node_kind(X->d, node) == DOM_ELEMENT) { jstr *p = jsx_s(X, "event"), *b = jsx_s(X, src); jv f; if (!js_function_from_strings(X->J, p, b, &f)) { jsx_node_event_put(X, node, ev, f); return f; } X->J->exc = JV_UNDEF; } }
    return JV_NULL;
}
int jsx_node_event_put(jsctx *X, uint32_t node, const char *ev, jv fn) {
    jstr *t = js_intern_cstr(X->J, ev); motion_wanted(X, t); jlisten *ls = (void *)X->listeners.data; for (uint32_t i = 0; i < X->listeners.len; i++) if (ls[i].node == node && ls[i].type == t && ls[i].capture == -1) { ls[i].fn = fn; return 1; }
    jlisten *l = vec_push(&X->listeners, sizeof(jlisten)); if (!l) return 0; l->node = node; l->type = t; l->fn = fn; l->capture = -1; l->ie = 0; l->once = l->passive = 0; l->signal = JV_UNDEF; return 1;
}
static int get_flag(jsctx *X, jobj *e, const char *n) { jv v; js_get(X->J, e, js_intern_cstr(X->J, n), &v); return js_to_boolean(v); }
static void call_listener(jsctx *X, jlisten *l, uint32_t cur, jobj *ev) {
    JS *J = X->J; jv fn = l->fn; if (!jv_isobj(fn)) return; jv thisv = cur ? jv_fromobj(jsx_wrap(X, cur)) : jv_fromobj(X->window); jv arg = jv_fromobj(ev), r = JV_UNDEF;
    if (jv_isobj(l->signal)) { jv a = JV_UNDEF; if (!option(X, l->signal, "aborted", &a) && js_to_boolean(a)) { jsx_remove_listener(X, l->node, l->type, l->fn, l->capture, l->ie); return; } }
    if (l->once) jsx_remove_listener(X, l->node, l->type, l->fn, l->capture, l->ie);
    js_define_cstr(J, ev, "currentTarget", thisv, 0);
    int was_passive = X->in_passive; X->in_passive = l->passive;
    jv saved = X->cur_event; int sh = X->have_event; X->cur_event = arg; X->have_event = 1;
    if (jv_obj(fn)->cls != C_FUNCTION) { jv he; js_get(J, jv_obj(fn), js_intern_cstr(J, "handleEvent"), &he); if (js_typeof_is_callable(he)) { thisv = fn; fn = he; } else { X->cur_event = saved; X->have_event = sh; X->in_passive = was_passive; return; } }
    if (js_call(J, fn, l->ie ? jv_fromobj(X->window) : thisv, 1, &arg, &r)) { report(X, "event handler"); J->exc = JV_UNDEF; }
    int cancel = l->capture == -1 && JV_TAGOF(r) == JT_BOOL && r == JV_FALSE;
    if (cancel || (!get_flag(X, ev, "returnValue") && !get_flag(X, ev, "defaultPrevented"))) {
        if (get_flag(X, ev, "cancelable") && !X->in_passive) prevent(J, ev); else js_put(J, ev, js_intern_cstr(J, "returnValue"), JV_TRUE);
    }
    X->in_passive = was_passive; X->cur_event = saved; X->have_event = sh;
}
static void fire_at(jsctx *X, uint32_t node, jobj *ev, jstr *type, int phase ) {
    js_define_cstr(X->J, ev, "eventPhase", jv_num(phase), 0);
    uint32_t n0 = X->listeners.len;
    for (uint32_t i = 0; i < n0 && i < X->listeners.len; i++) {
        jlisten l = ((jlisten *)X->listeners.data)[i]; if (l.node != node || l.type != type || !l.type) continue;
        if (phase == 1 && l.capture != 1) continue;
        if (phase == 3 && l.capture == 1) continue;
        call_listener(X, &l, node, ev); if (get_flag(X, ev, "immediateStop")) break;
    }
    if (!node && phase >= 2) {
        int dom0 = 0; jlisten *ls = (void *)X->listeners.data; for (uint32_t i = 0; i < X->listeners.len; i++) if (!ls[i].node && ls[i].type == type && ls[i].capture == -1) dom0 = 1;
        if (!dom0) { char b[40] = "on"; uint32_t len = js_str_to_utf8(type, b + 2, sizeof b - 3); if (len < sizeof b - 3) { b[len + 2] = 0; jv f; if (!js_get(X->J, X->window, js_intern_cstr(X->J, b), &f) && js_typeof_is_callable(f)) { jlisten l = { 0, type, f, -1, 0 }; call_listener(X, &l, 0, ev); } } }
    }
}
int jsx_dispatch_event_obj(jsctx *X, uint32_t node, jobj *ev) {
    JS *J = X->J; uint32_t path[256]; int np = 0;
    uint32_t retg[256]; uint32_t tgt = node; int composed = 1;
    if (X->d->shadows.len) { jv cp; if (!js_get(J, ev, js_intern_cstr(J, "composed"), &cp) && JV_TAGOF(cp) != JT_UNDEF) composed = js_to_boolean(cp);
        jv ty0; if (!composed && !js_get(J, ev, js_intern_cstr(J, "type"), &ty0)) { char b[24]; js_to_cstr(J, ty0, b, sizeof b); static const char *const ua[] = { "click", "dblclick", "mousedown", "mouseup", "mousemove", "mouseover", "mouseout", "keydown", "keyup", "keypress", "input", "focus", "blur", "focusin", "focusout", "pointerdown", "pointerup", "wheel", "contextmenu", 0 }; for (int i = 0; ua[i]; i++) if (!strcmp(b, ua[i])) composed = 1; } }
    for (uint32_t c = node, p; (p = dom_composed_parent(X->d, c)) && np < 254; c = p) {
        if (!dom_parent(X->d, c)) { if (!composed) break; tgt = p; }
        retg[np] = tgt; path[np++] = p; }
    if (node) retg[np] = tgt, path[np++] = 0;
    jv tv = node ? jv_fromobj(jsx_wrap(X, node)) : jv_fromobj(X->window); js_define_cstr(J, ev, "target", tv, 0); js_define_cstr(J, ev, "srcElement", tv, 0);
    jv t; js_get(J, ev, js_intern_cstr(J, "type"), &t); jstr *ty; if (js_to_string(J, t, &ty)) return 1; ty = js_intern(J, ty); char tn[64]; js_to_cstr(J, t, tn, sizeof tn);
    jv bj; js_get(J, ev, js_intern_cstr(J, "bubbles"), &bj); int bubbles = js_to_boolean(bj);
    if (node) jsx_node_event_get(X, node, tn);
    for (int i = 0; i < np; i++) if (path[i]) jsx_node_event_get(X, path[i], tn);
#define RETARGET(n) do { if (X->d->shadows.len && (n)) { jv rv = jv_fromobj(jsx_wrap(X, (n))); js_define_cstr(J, ev, "target", rv, 0); js_define_cstr(J, ev, "srcElement", rv, 0); } } while (0)
    for (int i = np - 1; i >= 0 && !get_flag(X, ev, "cancelBubble"); i--) { RETARGET(retg[i]); fire_at(X, path[i], ev, ty, 1); }
    RETARGET(node);
    if (!get_flag(X, ev, "cancelBubble")) fire_at(X, node, ev, ty, 2);
    if (bubbles) for (int i = 0; i < np && !get_flag(X, ev, "cancelBubble"); i++) { RETARGET(retg[i]); fire_at(X, path[i], ev, ty, 3); }
#undef RETARGET
    return !get_flag(X, ev, "defaultPrevented");
}
void jsx_drop_attr_handler(jsctx *X, uint32_t node, const char *an) {
    if (strncasecmp(an, "on", 2) || !an[2]) return; char ev[64]; size_t i = 0; for (const char *p = an + 2; *p && i < 63; p++) ev[i++] = (char)tolower((unsigned char)*p); ev[i] = 0;
    jstr *t = js_intern_cstr(X->J, ev); jlisten *ls = (void *)X->listeners.data; for (uint32_t k = 0; k < X->listeners.len; k++) if (ls[k].node == node && ls[k].type == t && ls[k].capture == -1) { ls[k].fn = JV_UNDEF; ls[k].type = 0; }
}
#ifdef NODE_MODE
#include "nodebridge.inc"
#include "nodehost.inc"
M(n_node_send) {
    BEGIN; uint32_t n = 0; char *s = jsx_tostr(X, ARG(0), &n); if (!s) return js_throw(J, 1, "node bridge: out of memory");
    s[n] = '\n'; size_t o = 0; int bad = 0;
    while (o < n + 1) { ssize_t w = send(X->node_fd, s + o, n + 1 - o, MSG_NOSIGNAL); if (w <= 0) { bad = 1; break; } o += (size_t)w; }
    free(s); *ret = JV_UNDEF; return bad ? js_throw(J, 1, "node bridge: node exited") : 0;
}
M(n_node_recv) {
    BEGIN; *ret = JV_UNDEF;
    for (size_t scan = 0;;) {
        char *nl = X->node_len > scan ? memchr(X->node_buf + scan, '\n', X->node_len - scan) : 0;
        if (nl) {
            size_t n = (size_t)(nl - X->node_buf); jstr *t = js_str_utf8(J, X->node_buf, (uint32_t)n);
            memmove(X->node_buf, nl + 1, X->node_len - n - 1); X->node_len -= n + 1;
            if (t) *ret = jv_fromstr(t); return t ? 0 : js_throw(J, 1, "node bridge: out of memory");
        }
        scan = X->node_len;
        if (X->node_cap - X->node_len < 65536) { size_t c = X->node_cap ? X->node_cap * 2 : 131072; char *b = realloc(X->node_buf, c); if (!b) return js_throw(J, 1, "node bridge: out of memory"); X->node_buf = b; X->node_cap = c; }
        ssize_t r = recv(X->node_fd, X->node_buf + X->node_len, X->node_cap - X->node_len - 1, 0);
        if (r <= 0) return 0;
        X->node_len += (size_t)r;
    }
}
M(n_node_hook) { BEGIN; jstr *k = jv_isstr(ARG(0)) ? jv_str(argv[0]) : 0; if (!k) return 0; return js_define(J, J->keep, js_intern(J, k), ARG(1), 0); }
static void node_stop(jsctx *X) {
    if (!X->node_pid) return;
    close(X->node_fd); kill(X->node_pid, SIGTERM); waitpid(X->node_pid, 0, 0); X->node_pid = 0; X->node_fd = -1;
    free(X->node_buf); X->node_buf = 0; X->node_len = X->node_cap = 0;
}
static jv node_hook(jsctx *X, const char *name) { jv fn = JV_UNDEF; if (!X->node_pid || js_get(X->J, X->J->keep, js_intern_cstr(X->J, name), &fn) || !js_typeof_is_callable(fn)) return JV_UNDEF; return fn; }
static void init_node(jsctx *X) {
    const char *e = getenv("USE_NODE_TESTING"); if (!e || strcmp(e, "1")) return;
    int sv[2]; if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv)) return;
    posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, sv[1], 0); posix_spawn_file_actions_adddup2(&fa, sv[1], 1);
    posix_spawn_file_actions_addclose(&fa, sv[0]); posix_spawn_file_actions_addclose(&fa, sv[1]);
    char *args[] = { "node", "-e", (char *)nodehost_js, 0 }; pid_t pid = 0;
    int bad = posix_spawnp(&pid, "node", &fa, 0, args, environ); posix_spawn_file_actions_destroy(&fa); close(sv[1]);
    if (bad) { close(sv[0]); fprintf(stderr, "USE_NODE_TESTING: cannot start node, using the built-in engine\n"); return; }
    X->node_fd = sv[0]; X->node_pid = (int)pid;
    JS *J = X->J; jobj *nat = js_obj_new(J, J->objproto, C_OBJECT); if (!nat) { node_stop(X); return; }
    js_define_cstr(J, J->global, "__native", jv_fromobj(nat), PF_DONTENUM);
    js_define_native(J, nat, "send", n_node_send, 1); js_define_native(J, nat, "recv", n_node_recv, 0); js_define_native(J, nat, "hook", n_node_hook, 2);
    jv r; J->ops = 0;
    if (js_run(J, nodebridge_js, sizeof nodebridge_js - 1, &r)) { report(X, "node bridge"); J->exc = JV_UNDEF; }
    int ok; js_delete(J, J->global, js_intern_cstr(J, "__native"), &ok);
    if ((node_hook(X, "*noderun*") == JV_UNDEF)) { fprintf(stderr, "USE_NODE_TESTING: node bridge failed, using the built-in engine\n"); node_stop(X); return; }
    J->ops_limit = 0; fprintf(stderr, "USE_NODE_TESTING: page scripts run in node (pid %d)\n", X->node_pid);
}
static int node_eval(jsctx *X, const char *src, uint32_t len, const char *what) {
    jv fn = node_hook(X, "*noderun*"); if (fn == JV_UNDEF) return 0;
    JS *J = X->J; jstr *s = js_str_utf8(J, src, len), *w = jsx_s(X, what ? what : "script"); if (!s || !w) return 0;
    jv *b = J->sp; jv a[2] = { jv_fromstr(s), jv_fromstr(w) }, r; js_push(J, a[0]); js_push(J, a[1]);
    if (js_call(J, fn, JV_UNDEF, 2, a, &r)) { report(X, what); J->exc = JV_UNDEF; }
    J->sp = b; return 1;
}
static int node_named(jsctx *X, const char *name, jv *out) {
    jv fn = node_hook(X, "*nodename*"); if (fn == JV_UNDEF) return 0;
    JS *J = X->J; jstr *k = jsx_s(X, name); if (!k) return 0;
    jv *b = J->sp; jv a = jv_fromstr(k), r = JV_UNDEF, v = JV_UNDEF, len = JV_UNDEF; js_push(J, a);
    int found = 0;
    if (js_call(J, fn, JV_UNDEF, 1, &a, &r)) J->exc = JV_UNDEF;
    else { js_push(J, r); found = jv_isobj(r) && !js_get(J, jv_obj(r), js_intern_cstr(J, "length"), &len) && jv_isnum(len) && jv_dbl(len) >= 1 && !js_get(J, jv_obj(r), js_intern_cstr(J, "0"), &v); }
    J->sp = b; if (found) *out = v; return found;
}
#endif
static void begin_call(jsctx *X) { X->J->ops = 0; X->J->halted = 0; X->J->exc = JV_UNDEF; }

void jsx_eval(jsctx *X, const char *src, uint32_t len, const char *what) {
#ifdef NODE_MODE
    if (X->node_pid && node_eval(X, src, len, what)) return;
#endif
    uint64_t t0 = plat_now_ms(); jv r; if (js_run(X->J, src, len, &r)) { report(X, what); X->J->exc = JV_UNDEF; }
    if (getenv("PARALLAX_TIMING") && plat_now_ms() - t0 >= 25) fprintf(stderr, "[js] script %.60s (%u bytes) %u ms\n", what ? what : "", (unsigned)len, (unsigned)(plat_now_ms() - t0));
}

static int is_module(dom_document *d, uint32_t n) { const char *t = dom_get_attribute(d, n, "type"); return t && !strcasecmp(t, "module"); }
static void eval_module(jsctx *X, uint32_t n, const char *src, uint32_t len) {
    const char *ref = dom_get_attribute(X->d, n, "src"); strbuf u; strbuf_init(&u, MEM_NET);
    if (ref && *ref) { if (!url_resolve(page_url(X->pg), ref, &u)) strbuf_append_cstr(&u, ref); }
    else { char tmp[2200]; snprintf(tmp, sizeof tmp, "%.2100s#inline-%u", page_url(X->pg), (unsigned)n); strbuf_append_cstr(&u, tmp); }
    uint64_t t0 = plat_now_ms(); int mr = js_run_module(X->J, src, len, strbuf_cstr(&u));
    if (getenv("PARALLAX_TIMING") && plat_now_ms() - t0 >= 25) fprintf(stderr, "[js] module %.60s (%u bytes) %u ms\n", strbuf_cstr(&u), (unsigned)len, (unsigned)(plat_now_ms() - t0));
    if (mr) { report(X, ref && *ref ? ref : "module"); X->J->exc = JV_UNDEF; }
    strbuf_free(&u);
}

static int add_timer(jsctx *X, int argc, jv *argv, int repeat, jv *ret) {
    JS *J = X->J; jv fn = ARG(0); jstr *code = 0; if (!js_typeof_is_callable(fn)) { if (js_to_string(J, fn, &code)) return 1; fn = JV_UNDEF; }
    double ms = 0; if (argc > 1 && js_to_number(J, ARG(1), &ms)) return 1; if (!(ms >= 0)) ms = 0; if (ms > 2147483647.0) ms = 2147483647.0; if (repeat && ms < 4) ms = 4;
    if (X->timers.len >= 10000) { *ret = jv_num(0); return 0; }
    jtimer *t = 0, *a = (void *)X->timers.data; for (uint32_t i = 0; i < X->timers.len; i++) if (a[i].dead) { t = &a[i]; break; }
    if (!t) t = vec_push(&X->timers, sizeof(jtimer)); if (!t) return 0;
    memset(t, 0, sizeof *t); t->id = ++X->next_timer; t->due = X->now_ms + ms; t->interval = repeat ? ms : 0; t->fn = fn; t->code = code; t->dead = 0; *ret = jv_num(t->id); return 0;
}
M(w_requestAnimationFrame) { BEGIN; if (!js_typeof_is_callable(ARG(0))) return js_throw(J, 4, "not a function");
    jv a[2] = { ARG(0), jv_num(16) }; if (add_timer(X, 2, a, 0, ret)) return 1; double id; if (js_to_number(J, *ret, &id)) return 1;
    jtimer *t = (void *)X->timers.data; for (uint32_t i = 0; i < X->timers.len; i++) if (!t[i].dead && t[i].id == (int)id) t[i].raf = 1; return 0; }
M(w_performance_now) { BEGIN; *ret = jv_num(X->now_ms); return 0; }
M(w_setTimeout) { BEGIN; return add_timer(X, argc, argv, 0, ret); }
M(w_setInterval) { BEGIN; return add_timer(X, argc, argv, 1, ret); }
M(w_clearTimeout) { BEGIN; double id; if (js_to_number(J, ARG(0), &id)) return 1; jtimer *a = (void *)X->timers.data; for (uint32_t i = 0; id >= 1 && id < 2147483647.0 && i < X->timers.len; i++) if (!a[i].dead && a[i].id == (int)id) { a[i].dead = 1; a[i].fn = JV_UNDEF; a[i].code = 0; } return 0; }
void jsx_queue_img(jsctx *X, uint32_t node) {
    if (X->timers.len >= 10000) return;
    jtimer *t = 0, *a = (void *)X->timers.data; for (uint32_t i = 0; i < X->timers.len; i++) { if (!a[i].dead && a[i].img == node) return; if (a[i].dead && !t) t = &a[i]; }
    if (!t) t = vec_push(&X->timers, sizeof(jtimer)); if (!t) return;
    memset(t, 0, sizeof *t); t->fn = JV_UNDEF; t->due = X->now_ms; t->img = node;
}
void jsx_queue_xhr(jsctx *X, jobj *o, int seq) {
    if (X->timers.len >= 10000) return;
    jtimer *t = 0, *a = (void *)X->timers.data; for (uint32_t i = 0; i < X->timers.len; i++) if (a[i].dead) { t = &a[i]; break; }
    if (!t) t = vec_push(&X->timers, sizeof(jtimer)); if (!t) return;
    memset(t, 0, sizeof *t); t->fn = jv_fromobj(o); t->due = X->now_ms; t->xhr = seq;
}
void jsx_run_scripts(jsctx *X) {
    for (uint32_t i = 0; i < X->newscripts.len; i++) {
        uint32_t n = ((uint32_t *)X->newscripts.data)[i]; if (!n) continue;
        uint32_t a = n; while (a && a != dom_document_node(X->d)) a = dom_composed_parent(X->d, a); if (!a) continue;
        const char *src = dom_get_attribute(X->d, n, "src"), *type = dom_get_attribute(X->d, n, "type");
        int isjs = is_js_script(X->d, n); (void)type;
        uint32_t first = dom_first_child(X->d, n); if (!(src && *src) && !first) continue;
        ((uint32_t *)X->newscripts.data)[i] = 0; if (!isjs) continue;
        if (!(src && *src) && is_module(X->d, n)) { const char *tx = dom_node_text(X->d, first); if (tx) eval_module(X, n, tx, (uint32_t)strlen(tx)); continue; }
        if (src && *src) { jtimer *t = 0, *tm = (void *)X->timers.data; for (uint32_t k = 0; k < X->timers.len; k++) if (tm[k].dead) { t = &tm[k]; break; } if (!t && X->timers.len < 10000) t = vec_push(&X->timers, sizeof(jtimer)); if (!t) continue;
            memset(t, 0, sizeof *t); t->fn = JV_UNDEF; t->due = X->now_ms; t->script = n; t->id = -1000000000 + X->script_seq++; page_res_ready(X->pg, src); }
        else if (dom_node_kind(X->d, first) == DOM_TEXT) {
            const char *tx = dom_node_text(X->d, first); jstr *code = tx ? jsx_s(X, tx) : 0; jv r;
            if (code && js_eval_string(X->J, code, &r, 0)) { report(X, "inline script"); X->J->exc = JV_UNDEF; } }
    }
    uint32_t live = 0; for (uint32_t i = 0; i < X->newscripts.len; i++) if (((uint32_t *)X->newscripts.data)[i]) live = 1; if (!live) X->newscripts.len = 0;
}
int jsx_has_pending_timers(const jsctx *X) { if (jobs_pending(X) || X->muts.len) return 1; const jtimer *a = (void *)X->timers.data; for (uint32_t i = 0; i < X->timers.len; i++) if (!a[i].dead) return 1; return 0; }
double jsx_next_timer_ms(const jsctx *X) { if (jobs_pending(X) || X->muts.len) return 0; const jtimer *a = (void *)X->timers.data; double best = -1; for (uint32_t i = 0; i < X->timers.len; i++) if (!a[i].dead) { double d = a[i].due - X->now_ms; if (a[i].job || a[i].script) d = 15; if (d < 0) d = 0; if (best < 0 || d < best) best = d; } return best; }
static int fire_simple(jsctx *X, uint32_t node, const char *type, int bubbles, int cancelable);
int jsx_animating(const jsctx *X) { const jtimer *a = (const void *)X->timers.data; for (uint32_t i = 0; i < X->timers.len; i++) if (!a[i].dead && a[i].raf) return 1; return 0; }
int jsx_tick(jsctx *X, double elapsed) {
    double target = X->now_ms + (elapsed > 0 ? elapsed : 0); int did = 0;
    if (jobs_pending(X) || X->muts.len) { run_jobs(X); did = 1; }
    for (int guard = 0; guard < 1000; guard++) {
        run_jobs(X);
        jtimer *a = (void *)X->timers.data; int best = -1; int wait_script = 0;
        for (uint32_t i = 0; i < X->timers.len; i++) if (!a[i].dead && a[i].script && (!wait_script || a[i].id < wait_script)) { const char *src = dom_get_attribute(X->d, a[i].script, "src"); if (src && *src && !page_res_ready(X->pg, src)) wait_script = a[i].id; }
        for (uint32_t i = 0; i < X->timers.len; i++) if (!a[i].dead && !(a[i].script && wait_script && a[i].id >= wait_script) && !(a[i].job && !page_xhr_ready(a[i].job)) && a[i].due <= target && (best < 0 || a[i].due < a[best].due || (a[i].due == a[best].due && a[i].id < a[best].id))) best = (int)i;
        if (best < 0) break;
        if (a[best].xhr && !a[best].job) { a[best].job = jsx_xhr_begin(X, jv_obj(a[best].fn), a[best].xhr); if (a[best].job) continue; }
        jtimer t = a[best]; a[best].job = 0; X->now_ms = t.due > X->now_ms ? t.due : X->now_ms; if (t.interval > 0) a[best].due = (X->no_catch_up ? target : X->now_ms) + t.interval; else { a[best].dead = 1; a[best].fn = JV_UNDEF; a[best].code = 0; }
        if (t.img) { const char *src = dom_get_attribute(X->d, t.img, "src"); int w = 0, h = 0; int ok = src && *src && page_image_size(X->pg, src, &w, &h); fire_simple(X, t.img, ok ? "load" : "error", 0, 0); did = 1; continue; }
        if (t.script) {
            const char *src = dom_get_attribute(X->d, t.script, "src"); uint32_t len = 0; char *code = src && *src ? page_fetch_text(X->pg, src, &len) : 0;
            if (code) { begin_call(X); int in0 = X->in_script; uint32_t cur0 = X->cur_script; X->in_script = 1; X->cur_script = t.script; if (is_module(X->d, t.script)) eval_module(X, t.script, code, len); else jsx_eval(X, code, len, src); X->in_script = in0; X->cur_script = cur0; free(code); page_mark_dirty(X->pg); }
            fire_simple(X, t.script, code ? "load" : "error", 0, 0); did = 1; continue; }
        if (t.xhr) { uint64_t xa = plat_now_ms(); begin_call(X); X->J->sp = X->J->stack; js_push(X->J, t.fn); jsx_xhr_perform(X, jv_obj(t.fn), t.xhr, t.job); X->J->sp = X->J->stack; did = 1; slow_note("xhr/fetch completion handler", xa); continue; }
        uint64_t ta = plat_now_ms(); JS *J = X->J; begin_call(X); J->sp = J->stack; js_push(J, t.fn); if (t.code) js_push(J, jv_fromstr(t.code));
        jv r; int e = 0; if (t.code) e = js_eval_string(J, t.code, &r, 0); else { jv self = jv_fromobj(X->window), stamp = jv_num(X->now_ms); e = js_call(J, t.fn, self, t.raf ? 1 : 0, t.raf ? &stamp : 0, &r); }
        if (e) { report(X, "timer"); J->exc = JV_UNDEF; } J->sp = J->stack; did = 1; slow_note(t.raf ? "requestAnimationFrame callback" : t.interval > 0 ? "setInterval callback" : "setTimeout callback", ta);
    }
    run_jobs(X);
    X->now_ms = target; return did;
}

static char *arg_str(jsctx *X, int argc, jv *argv, int i) { if (i >= argc) return strdup(""); char *s = jsx_tostr(X, argv[i], 0); return s; }
M(w_alert) { BEGIN; char *s = arg_str(X, argc, argv, 0); if (!s) return 1; page_ui_alert(X->pg, s); free(s); return 0; }
M(w_confirm) { BEGIN; char *s = arg_str(X, argc, argv, 0); if (!s) return 1; *ret = jv_bool(page_ui_confirm(X->pg, s)); free(s); return 0; }
M(w_prompt) { BEGIN; char *s = arg_str(X, argc, argv, 0), *d = arg_str(X, argc, argv, 1); if (!s || !d) { free(s); free(d); return 1; } char out[1024]; int ok = page_ui_prompt(X->pg, s, d, out, sizeof out); *ret = ok ? jvs(X, out) : JV_NULL; free(s); free(d); return 0; }
M(w_noop) { BEGIN; return 0; }
M(w_open) { BEGIN; *ret = JV_NULL;
    char u[1024] = "", nm[64] = "";
    if (argc > 0 && ARG(0) != JV_UNDEF && !js_to_cstr(J, ARG(0), u, sizeof u)) return 1;
    if (argc > 1 && ARG(1) != JV_UNDEF && !js_to_cstr(J, ARG(1), nm, sizeof nm)) return 1;
    if (u[0]) page_open_window(X->pg, u, nm);
    static const char stub[] = "(function(){function n(){} return {closed:false,name:'',location:{href:'',replace:n,reload:n},document:{write:n,writeln:n,open:n,close:n},focus:n,blur:n,moveTo:n,moveBy:n,resizeTo:n,resizeBy:n,scrollTo:n,print:n,close:function(){this.closed=true}}})()";
    jstr *src = js_intern_cstr(J, stub); jv w; if (!src || js_eval_string(J, src, &w, 0)) return 1; *ret = w;
    return 0; }
static int scroll_args(jsctx *X, int argc, jv *argv, int by) {
    JS *J = X->J; double x = 0, y = 0;
    if (argc == 1 && jv_isobj(argv[0])) {
        jv a, b; if (js_get(J, jv_obj(argv[0]), js_intern_cstr(J, "left"), &a) || js_get(J, jv_obj(argv[0]), js_intern_cstr(J, "top"), &b)) return 1;
        x = by ? 0 : X->scroll_x / cs_zoom; y = by ? 0 : X->scroll_y / cs_zoom;
        if (JV_TAGOF(a) != JT_UNDEF && js_to_number(J, a, &x)) return 1;
        if (JV_TAGOF(b) != JT_UNDEF && js_to_number(J, b, &y)) return 1;
    } else if (argc >= 2) { if (js_to_number(J, argv[0], &x) || js_to_number(J, argv[1], &y)) return 1; }
    else return 0;
    if (x != x) x = 0; if (y != y) y = 0; if (by) { x += X->scroll_x / cs_zoom; y += X->scroll_y / cs_zoom; }
    int vw, vh; page_viewport(X->pg, &vw, &vh); double mx = page_doc_width_css(X->pg) - vw, my = page_doc_height_css(X->pg) - vh;
    if (mx < 0) mx = 0; if (my < 0) my = 0; if (x > mx) x = mx; if (y > my) y = my;
    int nx = x > 0 ? (int)(x * cs_zoom) : 0, ny = y > 0 ? (int)(y * cs_zoom) : 0;
    if (nx != X->scroll_x || ny != X->scroll_y) { X->scroll_x = nx; X->scroll_y = ny; X->scroll_dirty = 1; }
    return 0;
}
M(w_scrollTo) { BEGIN; (void)self; return scroll_args(X, argc, argv, 0); }
M(w_scrollBy) { BEGIN; (void)self; return scroll_args(X, argc, argv, 1); }
M(w_addEventListener) { BEGIN; return jsx_listen(X, 0, ARG(0), ARG(1), ARG(2)); }
M(w_removeEventListener) { BEGIN; return jsx_unlisten(X, 0, ARG(0), ARG(1), ARG(2)); }
static jstr *strip_on(jsctx *X, jv v) { char *s = jsx_tostr(X, v, 0); if (!s) return 0; jstr *r = js_intern_cstr(X->J, strncmp(s, "on", 2) ? s : s + 2); free(s); return r; }
M(w_attachEvent) { BEGIN; jstr *t = strip_on(X, ARG(0)); if (!t) return 1; if (jv_isobj(ARG(1))) jsx_add_listener(X, 0, t, ARG(1), 0, 1); *ret = JV_TRUE; return 0; }
M(w_detachEvent) { BEGIN; jstr *t = strip_on(X, ARG(0)); if (!t) return 1; jsx_remove_listener(X, 0, t, ARG(1), 0, 1); return 0; }
static void add_el_attr(jsctx *X, uint32_t el, const char *n, jv v) { char *s = jsx_tostr(X, v, 0); if (s) { dom_set_attribute(X->d, el, n, s); free(s); } }
M(w_Image) { BEGIN; uint32_t e = dom_create_element(X->d, "img"); if (argc > 0) add_el_attr(X, e, "width", argv[0]); if (argc > 1) add_el_attr(X, e, "height", argv[1]); jobj *o = jsx_wrap(X, e); if (o) *ret = jv_fromobj(o); return 0; }
M(w_Audio) { BEGIN; uint32_t e = dom_create_element(X->d, "audio"); if (argc > 0) add_el_attr(X, e, "src", argv[0]); jobj *o = jsx_wrap(X, e); if (o) *ret = jv_fromobj(o); return 0; }
M(w_Option) { BEGIN; uint32_t e = dom_create_element(X->d, "option"); if (argc > 0) { char *s = jsx_tostr(X, argv[0], 0); if (s) { dom_append(X->d, e, dom_create_text(X->d, s)); free(s); } } if (argc > 1) add_el_attr(X, e, "value", argv[1]); if ((argc > 2 && js_to_boolean(argv[2])) || (argc > 3 && js_to_boolean(argv[3]))) dom_set_attribute(X->d, e, "selected", "selected"); jobj *o = jsx_wrap(X, e); if (o) *ret = jv_fromobj(o); return 0; }

static void request_nav(jsctx *X, const char *u, int replace) {
    if (!strncasecmp(u, "javascript:", 11)) { jsx_eval(X, u + 11, (uint32_t)strlen(u + 11), "javascript: URL"); return; }
    if (u[0] == '#') {
        const char *cur = page_url(X->pg); snprintf(X->nav_url, sizeof X->nav_url, "%.*s%s", (int)strcspn(cur, "#"), cur, u); X->pending_nav = 1; X->nav_replace = replace; return; }
    strbuf o; strbuf_init(&o, MEM_JS); if (url_resolve(page_url(X->pg), u, &o)) snprintf(X->nav_url, sizeof X->nav_url, "%s", strbuf_cstr(&o)); else snprintf(X->nav_url, sizeof X->nav_url, "%s", u); strbuf_free(&o);
    X->pending_nav = 1; X->nav_replace = replace;
}
M(l_assign) { BEGIN; char *s = arg_str(X, argc, argv, 0); if (!s) return 1; request_nav(X, s, 0); free(s); return 0; }
M(l_replace) { BEGIN; char *s = arg_str(X, argc, argv, 0); if (!s) return 1; request_nav(X, s, 1); free(s); return 0; }
M(l_reload) { BEGIN; request_nav(X, page_url(X->pg), 1); return 0; }
static int loc_get(JS *J, jobj *o, jstr *key, jv *out) {
    jsctx *X = J->user; char k[16]; uint32_t n = js_str_to_utf8(key, k, sizeof k - 1); if (n >= sizeof k) return 0; k[n] = 0; (void)o;
    static const char *const names[] = { "href", "protocol", "host", "hostname", "port", "pathname", "search", "hash", "origin", "toString", "valueOf", 0 };
    int w = -1; for (int i = 0; names[i]; i++) if (!strcmp(k, names[i])) w = i; if (w < 0 || w >= 9) return 0;
    const char *full = page_url(X->pg); if (w == 0) { *out = jvs(X, full); return 1; }
    url u; url_init(&u); char b[1200]; b[0] = 0;
    if (url_parse(&u, 0, full)) {
        switch (w) {
        case 1: snprintf(b, sizeof b, "%s:", strbuf_cstr(&u.scheme)); break;
        case 2: if (u.has_port) snprintf(b, sizeof b, "%s:%u", strbuf_cstr(&u.host), (unsigned)u.port); else snprintf(b, sizeof b, "%s", strbuf_cstr(&u.host)); break;
        case 3: snprintf(b, sizeof b, "%s", strbuf_cstr(&u.host)); break;
        case 4: if (u.has_port) snprintf(b, sizeof b, "%u", (unsigned)u.port); break;
        case 5: snprintf(b, sizeof b, "%s", strbuf_cstr(&u.path)); break;
        case 6: if (u.query.len) snprintf(b, sizeof b, "?%s", strbuf_cstr(&u.query)); break;
        case 7: if (u.fragment.len) snprintf(b, sizeof b, "#%s", strbuf_cstr(&u.fragment)); break;
        case 8: { const char *sc = strbuf_cstr(&u.scheme); if (!strcmp(sc, "http") || !strcmp(sc, "https") || !strcmp(sc, "ws") || !strcmp(sc, "wss") || !strcmp(sc, "ftp")) { if (u.has_port) snprintf(b, sizeof b, "%s://%s:%u", sc, strbuf_cstr(&u.host), (unsigned)u.port); else snprintf(b, sizeof b, "%s://%s", sc, strbuf_cstr(&u.host)); } else snprintf(b, sizeof b, "null"); break; }
        }
    }
    url_free(&u); *out = jvs(X, b); return 1;
}
static int loc_put(JS *J, jobj *o, jstr *key, jv v) {
    jsctx *X = J->user; char k[16]; uint32_t n = js_str_to_utf8(key, k, sizeof k - 1); if (n >= sizeof k) return 0; k[n] = 0; (void)o;
    if (strcmp(k, "href") && strcmp(k, "hash") && strcmp(k, "search") && strcmp(k, "pathname")) return 0;
    char *s = jsx_tostr(X, v, 0); if (!s) return -1; char b[1100];
    if (!strcmp(k, "hash")) snprintf(b, sizeof b, "#%s", s[0] == '#' ? s + 1 : s); else if (!strcmp(k, "search")) snprintf(b, sizeof b, "?%s", s[0] == '?' ? s + 1 : s); else snprintf(b, sizeof b, "%s", s);
    free(s); request_nav(X, b, 0); return 1;
}
static const jhost h_location = { loc_get, loc_put, 0, 0, "Location" };
M(l_toString) { BEGIN; *ret = jvs(X, page_url(X->pg)); return 0; }
M(h_back) { BEGIN; X->nav_delta = -1; return 0; }
M(h_forward) { BEGIN; X->nav_delta = 1; return 0; }
M(h_go) { BEGIN; double d = 0; if (argc > 0 && js_to_number(J, ARG(0), &d)) return 1; if (d == 0 || d != d) request_nav(X, page_url(X->pg), 1); else X->nav_delta = (int)d; return 0; }
M(n_javaEnabled) { BEGIN; *ret = JV_FALSE; return 0; }

static const char *const win_names[] = { "location", "innerWidth", "innerHeight", "pageXOffset", "pageYOffset", "event", "onload", "onunload", "onresize", "onscroll", "onclick", "onkeydown", "onerror", "onfocus", "onblur", "onmousemove" };
enum { WK_LOCATION, WK_IW, WK_IH, WK_PX, WK_PY, WK_EVENT, WK_FIRST_ON };
static int win_index(jsctx *X, jstr *key) { for (int i = 0; i < 16; i++) if (X->wk[i] == key) return i; return -1; }
static int win_get(JS *J, jobj *o, jstr *key, jv *out) {
    jsctx *X = J->user; (void)o; int i = win_index(X, key); if (i < 0) return 0;
    switch (i) {
    case WK_LOCATION: *out = jv_fromobj(X->location); return 1;
    case WK_IW: case WK_IH: { int w, h; page_viewport(X->pg, &w, &h); *out = jv_num(i == WK_IW ? w : h); return 1; }
    case WK_PX: *out = jv_num(X->scroll_x / cs_zoom); return 1; case WK_PY: *out = jv_num(X->scroll_y / cs_zoom); return 1;
    case WK_EVENT: if (!X->have_event) return 0; *out = X->cur_event; return 1;
    default: { jlisten *ls = (void *)X->listeners.data; for (uint32_t k = 0; k < X->listeners.len; k++) if (ls[k].node == 0 && ls[k].capture == -1 && ls[k].type) { char b[32]; uint32_t n = js_str_to_utf8(ls[k].type, b, sizeof b - 1); if (n < sizeof b) { b[n] = 0; if (!strcmp(b, win_names[i] + 2)) { *out = ls[k].fn; return 1; } } } return 0; }
    }
}
static int win_put(JS *J, jobj *o, jstr *key, jv v) {
    jsctx *X = J->user; (void)o; int i = win_index(X, key); if (i < 0) return 0;
    if (i == WK_LOCATION) { char *s = jsx_tostr(X, v, 0); if (!s) return -1; request_nav(X, s, 0); free(s); return 1; }
    if (i >= WK_FIRST_ON) { jsx_node_event_put(X, 0, win_names[i] + 2, v); return 1; }
    return 0;
}
static int win_has(JS *J, jobj *o, jstr *key) { jv t; return win_get(J, o, key, &t) > 0; }
static const jhost h_window = { win_get, win_put, win_has, 0, "Window" };

static jobj *plain(jsctx *X) { return js_obj_new(X->J, X->J->objproto, C_OBJECT); }
static void sprop(jsctx *X, jobj *o, const char *n, jv v) { js_define_cstr(X->J, o, n, v, PF_DONTENUM); }
static void fn(jsctx *X, jobj *o, const char *n, jnative f, int a) { js_define_native(X->J, o, n, f, (uint32_t)a); }
static void console_out(jsctx *X, const char *kind, int argc, jv *argv, int always) {
    if (!always && !getenv("PARALLAX_CONSOLE")) return;
    fprintf(stderr, "[console.%s]", kind);
    for (int i = 0; i < argc; i++) { char *s = jsx_tostr(X, argv[i], 0); if (!s) break; fprintf(stderr, " %.500s", s); free(s); }
    fputc('\n', stderr);
}
#define CONSOLE(n, a) M(c_##n) { BEGIN; console_out(X, #n, argc, argv, a); *ret = JV_UNDEF; return 0; }
CONSOLE(log, 0) CONSOLE(info, 0) CONSOLE(warn, 0) CONSOLE(error, 0) CONSOLE(debug, 0) CONSOLE(trace, 0) CONSOLE(dir, 0) CONSOLE(table, 0) CONSOLE(group, 0)
void jsx_init_window(jsctx *X) {
    JS *J = X->J; jobj *g = J->global; X->window = g;
    for (int i = 0; i < 16; i++) X->wk[i] = js_intern_cstr(J, win_names[i]);
    X->location = plain(X); X->navigator = plain(X); X->history = plain(X); X->screen = plain(X);
    fn(X, X->location, "assign", l_assign, 1); fn(X, X->location, "replace", l_replace, 1); fn(X, X->location, "reload", l_reload, 0); fn(X, X->location, "toString", l_toString, 0); X->location->host = &h_location;
    fn(X, X->history, "back", h_back, 0); fn(X, X->history, "forward", h_forward, 0); fn(X, X->history, "go", h_go, 1);
    jobj *nv = X->navigator; const char *ua = page_user_agent(X->pg);
    sprop(X, nv, "userAgent", jvs(X, ua)); sprop(X, nv, "appName", jvs(X, "Netscape")); sprop(X, nv, "appCodeName", jvs(X, "Mozilla")); sprop(X, nv, "appVersion", jvs(X, "5.0 (compatible)")); sprop(X, nv, "platform", jvs(X, "Linux"));
    sprop(X, nv, "language", jvs(X, "en-US")); sprop(X, nv, "cookieEnabled", JV_TRUE); sprop(X, nv, "onLine", JV_TRUE); sprop(X, nv, "plugins", jv_fromobj(js_array_new(J, 0))); sprop(X, nv, "mimeTypes", jv_fromobj(js_array_new(J, 0))); fn(X, nv, "javaEnabled", n_javaEnabled, 0);
    int vw, vh; page_viewport(X->pg, &vw, &vh);
    sprop(X, X->screen, "width", jv_num(vw)); sprop(X, X->screen, "height", jv_num(vh)); sprop(X, X->screen, "availWidth", jv_num(vw)); sprop(X, X->screen, "availHeight", jv_num(vh)); sprop(X, X->screen, "colorDepth", jv_num(24)); sprop(X, X->screen, "pixelDepth", jv_num(24));
    sprop(X, g, "window", jv_fromobj(g)); sprop(X, g, "self", jv_fromobj(g)); sprop(X, g, "top", jv_fromobj(g)); sprop(X, g, "parent", jv_fromobj(g)); sprop(X, g, "frames", jv_fromobj(g));
    sprop(X, g, "navigator", jv_fromobj(nv)); sprop(X, g, "history", jv_fromobj(X->history)); sprop(X, g, "screen", jv_fromobj(X->screen));
    sprop(X, g, "name", jvs(X, "")); sprop(X, g, "status", jvs(X, "")); sprop(X, g, "defaultStatus", jvs(X, "")); sprop(X, g, "closed", JV_FALSE); sprop(X, g, "opener", JV_NULL); sprop(X, g, "length", jv_num(0));
    jsx_init_xhr(X, g);
    { jobj *co = plain(X); sprop(X, g, "console", jv_fromobj(co));
      fn(X, co, "log", c_log, 0); fn(X, co, "info", c_info, 0); fn(X, co, "warn", c_warn, 0); fn(X, co, "error", c_error, 0); fn(X, co, "debug", c_debug, 0); fn(X, co, "trace", c_trace, 0); fn(X, co, "dir", c_dir, 0); fn(X, co, "table", c_table, 0); fn(X, co, "group", c_group, 0); fn(X, co, "groupCollapsed", c_group, 0);
      static const char *const quiet[] = { "groupEnd", "time", "timeEnd", "timeLog", "timeStamp", "count", "countReset", "assert", "clear", "profile", "profileEnd", "dirxml" };
      for (unsigned i = 0; i < sizeof quiet / sizeof *quiet; i++) fn(X, co, quiet[i], w_noop, 0); }
    fn(X, g, "requestAnimationFrame", w_requestAnimationFrame, 1); fn(X, g, "cancelAnimationFrame", w_clearTimeout, 1);
    { jobj *pf = plain(X); fn(X, pf, "now", w_performance_now, 0); sprop(X, g, "performance", jv_fromobj(pf)); }
    fn(X, g, "alert", w_alert, 1); fn(X, g, "confirm", w_confirm, 1); fn(X, g, "prompt", w_prompt, 2);
    fn(X, g, "setTimeout", w_setTimeout, 2); fn(X, g, "setInterval", w_setInterval, 2); fn(X, g, "clearTimeout", w_clearTimeout, 1); fn(X, g, "clearInterval", w_clearTimeout, 1);
    fn(X, g, "open", w_open, 3); fn(X, g, "close", w_noop, 0); fn(X, g, "focus", w_noop, 0); fn(X, g, "blur", w_noop, 0); fn(X, g, "print", w_noop, 0); fn(X, g, "stop", w_noop, 0);
    fn(X, g, "moveTo", w_noop, 2); fn(X, g, "moveBy", w_noop, 2); fn(X, g, "resizeTo", w_noop, 2); fn(X, g, "resizeBy", w_noop, 2);
    fn(X, g, "scrollTo", w_scrollTo, 2); fn(X, g, "scroll", w_scrollTo, 2); fn(X, g, "scrollBy", w_scrollBy, 2);
    fn(X, g, "addEventListener", w_addEventListener, 3); fn(X, g, "removeEventListener", w_removeEventListener, 3); fn(X, g, "attachEvent", w_attachEvent, 2); fn(X, g, "detachEvent", w_detachEvent, 2);
    jobj *f = js_define_native(J, g, "Audio", w_Audio, 1); if (f) f->ext = 1;
    f = js_define_native(J, g, "Image", w_Image, 0); if (f) f->ext = 1; f = js_define_native(J, g, "Option", w_Option, 0); if (f) f->ext = 1;
    g->host = &h_window;
}

static int named(JS *J, jstr *name, jv *out) {
    char k[96]; uint32_t n = js_str_to_utf8(name, k, sizeof k - 1); if (!n || n >= sizeof k - 1) return 0; k[n] = 0;
    if (jsx_named(J->user, k, out)) return 1;
#ifdef NODE_MODE
    if (((jsctx *)J->user)->node_pid) return node_named(J->user, k, out);
#endif
    return 0;
}
static int breathe(JS *J) { return page_busy(((jsctx *)J->user)->pg); }
static void mark_chain(jobj *o) { for (; o && !(o->oflags & OF_BUILTIN); o = o->proto) o->oflags |= OF_BUILTIN; }
static void mark_builtins(jsctx *X) {
    JS *J = X->J; jobj *gl = J->global;
    for (uint32_t i = 0; i < gl->np; i++) {
        jv v = gl->props[i].val; if ((gl->props[i].flags & PF_ACCESSOR) || !jv_isobj(v)) continue;
        jobj *f = jv_obj(v); prop *p = js_find_own(f, J->a_prototype);
        if (p && !(p->flags & PF_ACCESSOR) && jv_isobj(p->val)) mark_chain(jv_obj(p->val));
    }
    jobj *own[] = { X->proto_node, X->proto_list, X->proto_style, X->proto_event, X->proto_xhr, X->proto_tokens, X->proto_storage, X->proto_canvas2d, gl->proto };
    for (size_t i = 0; i < sizeof own / sizeof *own; i++) mark_chain(own[i]);
    X->builtins_marked = 1;
}
jsctx *jsx_new(page *p) {
    jsctx *X = calloc(1, sizeof *X); if (!X) return 0; X->pg = p; X->d = page_dom(p); X->J = js_new(); if (!X->J) { free(X); return 0; }
    X->J->load_module = load_module; X->J->error_hook = job_error; X->J->unhandled_hook = job_unhandled;
    JS *J = X->J; J->user = X; J->ops_limit = page_ops_limit(p); J->breathe = breathe; J->named = named; X->cur_event = JV_UNDEF;
    vec_init(&X->listeners, MEM_JS); vec_init(&X->timers, MEM_JS); vec_init(&X->newscripts, MEM_JS); vec_init(&X->files, MEM_JS); vec_init(&X->origs, MEM_JS); strbuf_init(&X->wbuf, MEM_JS);
    X->proto_event = plain(X); fn(X, X->proto_event, "preventDefault", ev_preventDefault, 0); fn(X, X->proto_event, "stopPropagation", ev_stopPropagation, 0); fn(X, X->proto_event, "stopImmediatePropagation", ev_stopImmediate, 0); fn(X, X->proto_event, "initEvent", ev_initEvent, 3);
    vec_init(&X->muts, MEM_JS); vec_init(&X->named, MEM_JS); vec_init(&X->unrefl, MEM_JS);
    jsx_init_window(X); jsx_init_dom(X); init_webapi(X); mark_builtins(X);
#ifdef NODE_MODE
    init_node(X);
#endif
    return X;
}
typedef struct { uint32_t node; uint8_t has_value, checked, selected, is_text; char *value; } jorig_free;
void jsx_free(jsctx *X) { if (X) for (int i = 0; i < 4; i++) if (X->lc[i].used) vec_free(&X->lc[i].v, sizeof(uint32_t)); if (X) free(X->focus_val);
    if (!X) return;
#ifdef NODE_MODE
    node_stop(X);
#endif
    jorig_free *o = (void *)X->origs.data; for (uint32_t i = 0; i < X->origs.len; i++) free(o[i].value);
    for (uint32_t i = 0; i < X->timers.len; i++) { jtimer *t = (jtimer *)X->timers.data + i; if (!t->dead && t->job) page_xhr_drop(t->job); }
    X->J->mark_hook = 0; if (X->d) X->d->mutated = 0; vec_free(&X->muts, sizeof(jmut)); vec_free(&X->named, 4); vec_free(&X->unrefl, sizeof(jsx_unrefl)); js_free(X->J);
    vec_free(&X->listeners, sizeof(jlisten)); vec_free(&X->timers, sizeof(jtimer)); vec_free(&X->newscripts, 4); jsx_files_free(X); vec_free(&X->origs, sizeof(jorig_free)); strbuf_free(&X->wbuf);
    free(X->wrap); free(X->atoms); free(X->hash); free(X);
}

static uint32_t next_node(dom_document *d, uint32_t n) {
    uint32_t c = dom_first_child(d, n); if (c) return c;
    while (n) { uint32_t s = dom_next_sibling(d, n); if (s) return s; n = dom_parent(d, n); }
    return 0;
}
static int is_js_script(dom_document *d, uint32_t n) {
    const char *t = dom_get_attribute(d, n, "type"), *l = dom_get_attribute(d, n, "language");
    if (dom_get_attribute(d, n, "nomodule")) return 0;
    if (t && !strcasecmp(t, "module")) return 1;
    if (t && *t) return js_mime(t, 1);
    if (l && *l) { char b[64]; if (strlen(l) + 6 >= sizeof b) return 0; snprintf(b, sizeof b, "text/%s", l); return js_mime(b, 0); }
    return 1;
}
static void exec_script(jsctx *X, uint32_t n) {
    dom_document *d = X->d; const char *src = dom_get_attribute(d, n, "src"); X->in_script = 1; X->cur_script = n;
    if (src && *src) { uint32_t len; char *txt = page_fetch_text(X->pg, src, &len); if (txt) { if (is_module(d, n)) eval_module(X, n, txt, len); else jsx_eval(X, txt, len, src); free(txt); } }
    else { strbuf code; strbuf_init(&code, MEM_JS); for (uint32_t c = dom_first_child(d, n); c; c = dom_next_sibling(d, c)) if (dom_node_kind(d, c) == DOM_TEXT) strbuf_append_cstr(&code, dom_node_text(d, c)); if (code.len) { if (is_module(d, n)) eval_module(X, n, strbuf_cstr(&code), code.len); else jsx_eval(X, strbuf_cstr(&code), code.len, "script"); } strbuf_free(&code); }
    X->in_script = 0;
}
void jsx_parser_script(jsctx *X, uint32_t n, strbuf *written) {
    if (!is_js_script(X->d, n) || dom_get_attribute(X->d, n, "defer") || is_module(X->d, n) || X->nscripts >= 2000) return;
    X->nscripts++; page_parse_progress(X->pg); exec_script(X, n);
    if (X->wbuf.len) { strbuf_append(written, strbuf_cstr(&X->wbuf), X->wbuf.len); strbuf_truncate(&X->wbuf, 0); }
}
static int fire_simple(jsctx *X, uint32_t node, const char *type, int bubbles, int cancelable) {
    JS *J = X->J; jobj *e = jsx_make_event(X, type, bubbles, cancelable); if (!e) return 1;
    jv *sp0 = J->sp; js_push(J, jv_fromobj(e)); begin_call(X); int r = jsx_dispatch_event_obj(X, node, e); J->sp = sp0; return r;
}
void jsx_parser_done(jsctx *X) {
    dom_document *d = X->d;
    for (uint32_t n = next_node(d, dom_document_node(d)); n && X->nscripts < 2000; n = next_node(d, n)) {
        if (dom_node_kind(d, n) != DOM_ELEMENT || dom_node_atom(d, n) != T_script || (!dom_get_attribute(d, n, "defer") && !is_module(d, n)) || !is_js_script(d, n)) continue;
        X->nscripts++; exec_script(X, n); strbuf_truncate(&X->wbuf, 0);
    }
    X->ready = 1;
    fire_simple(X, dom_document_node(d), "DOMContentLoaded", 1, 0);
}
void jsx_fire_load(jsctx *X) {
    dom_document *d = X->d; uint32_t body = 0;
    for (uint32_t n = next_node(d, dom_document_node(d)); n; n = next_node(d, n)) { if (dom_node_kind(d, n) == DOM_ELEMENT && (dom_node_atom(d, n) == T_body || dom_node_atom(d, n) == T_frameset)) { body = n; break; } }
    if (body) {
        static const char *const ev[] = { "load", "unload", "resize", "scroll" };
        for (int i = 0; i < 4; i++) { char an[16]; snprintf(an, sizeof an, "on%s", ev[i]); const char *src = dom_get_attribute(d, body, an); if (!src) continue;
            jv cur; js_get(X->J, X->window, js_intern_cstr(X->J, an), &cur); if (jv_isobj(cur)) continue;
            jstr *pa = jsx_s(X, "event"), *bo = jsx_s(X, src); jv f; if (!js_function_from_strings(X->J, pa, bo, &f)) jsx_node_event_put(X, 0, ev[i], f); else { report(X, an); X->J->exc = JV_UNDEF; } }
    }
    for (uint32_t n = next_node(d, dom_document_node(d)); n; n = next_node(d, n)) if (dom_node_kind(d, n) == DOM_ELEMENT && dom_node_atom(d, n) == T_img && (dom_get_attribute(d, n, "onload") || dom_get_attribute(d, n, "onerror"))) {
        const char *src = dom_get_attribute(d, n, "src"); int w = 0, h = 0; int ok = src && page_image_size(X->pg, src, &w, &h); fire_simple(X, n, ok ? "load" : "error", 0, 0); }
    X->ready = 2;
    fire_simple(X, 0, "load", 0, 0);
}

static uint32_t ancestor_tag(jsctx *X, uint32_t n, uint32_t tag) { for (; n; n = dom_composed_parent(X->d, n)) if (dom_node_kind(X->d, n) == DOM_ELEMENT && dom_node_atom(X->d, n) == tag) return n; return 0; }
static const char *lc_type(jsctx *X, uint32_t n, char *b, size_t cap) { const char *t = dom_get_attribute(X->d, n, "type"); size_t i = 0; for (; t && t[i] && i + 1 < cap; i++) b[i] = (char)tolower((unsigned char)t[i]); b[i] = 0; return b; }
static void toggle_control(jsctx *X, uint32_t n, int on) { jobj *o = jsx_wrap(X, n); if (o) js_put(X->J, o, js_intern_cstr(X->J, "checked"), jv_bool(on)); }
static void submit_form(jsctx *X, uint32_t form, uint32_t submitter) { if (fire_simple(X, form, "submit", 1, 1)) page_submit_form(X->pg, form, submitter); }
static void set_key_names(jsctx *X, jobj *e, const char *type, int keycode) {
    JS *J = X->J; int ch = !strcmp(type, "keypress") ? keycode : X->key_ch; char key[16] = "Unidentified", code[24] = "";
    static const struct { int k; const char *key, *code; } named[] = { {8,"Backspace",0}, {9,"Tab",0}, {13,"Enter",0}, {16,"Shift","ShiftLeft"}, {17,"Control","ControlLeft"}, {18,"Alt","AltLeft"}, {19,"Pause",0}, {20,"CapsLock",0},
        {27,"Escape",0}, {32," ","Space"}, {33,"PageUp",0}, {34,"PageDown",0}, {35,"End",0}, {36,"Home",0}, {37,"ArrowLeft",0}, {38,"ArrowUp",0}, {39,"ArrowRight",0}, {40,"ArrowDown",0}, {45,"Insert",0}, {46,"Delete",0} };
    int kc = !strcmp(type, "keypress") ? (ch == 13 ? 13 : ch == 32 ? 32 : 0) : keycode, found = 0;
    for (size_t i = 0; i < sizeof named / sizeof *named && !found; i++) if (named[i].k == kc) { snprintf(key, sizeof key, "%s", named[i].key); snprintf(code, sizeof code, "%s", named[i].code ? named[i].code : named[i].key); found = 1; }
    if (!found && kc >= 112 && kc <= 123) { snprintf(key, sizeof key, "F%d", kc - 111); snprintf(code, sizeof code, "%s", key); found = 1; }
    if (kc >= 65 && kc <= 90) snprintf(code, sizeof code, "Key%c", kc); else if (kc >= 48 && kc <= 57) snprintf(code, sizeof code, "Digit%c", kc);
    if (!found) {
        uint32_t c = ch >= 32 && ch != 127 ? (uint32_t)ch : kc >= 65 && kc <= 90 ? (uint32_t)kc + 32 : kc >= 48 && kc <= 57 ? (uint32_t)kc : 0;
        if (c) { uint32_t n = 0; if (c < 0x80) key[n++] = (char)c; else if (c < 0x800) { key[n++] = (char)(0xc0 | c >> 6); key[n++] = (char)(0x80 | (c & 63)); }
            else if (c < 0x10000) { key[n++] = (char)(0xe0 | c >> 12); key[n++] = (char)(0x80 | (c >> 6 & 63)); key[n++] = (char)(0x80 | (c & 63)); }
            else { key[n++] = (char)(0xf0 | c >> 18); key[n++] = (char)(0x80 | (c >> 12 & 63)); key[n++] = (char)(0x80 | (c >> 6 & 63)); key[n++] = (char)(0x80 | (c & 63)); }
            key[n] = 0; }
    }
    js_define_cstr(J, e, "key", jvs(X, key), 0); js_define_cstr(J, e, "code", jvs(X, code), 0);
}
void jsx_motion_event(jsctx *X, uint32_t node, const char *type, const char *name, double seconds) {
    JS *J = X->J; int anim = type[0] == 'a'; jobj *e = jsx_make_event(X, anim ? "animationevent" : "transitionevent", 1, anim ? 0 : 0); if (!e) return;
    jv *sp0 = J->sp; js_push(J, jv_fromobj(e)); begin_call(X);
    js_put(J, e, js_intern_cstr(J, "type"), jvs(X, type));
    js_define_cstr(J, e, anim ? "animationName" : "propertyName", jvs(X, name), 0);
    js_define_cstr(J, e, "elapsedTime", jv_num(seconds), 0); js_define_cstr(J, e, "pseudoElement", jvs(X, ""), 0);
    jsx_dispatch_event_obj(X, node, e); J->sp = sp0;
}
int jsx_dispatch(jsctx *X, uint32_t node, const char *type, double x, double y, int button, int key, int mods) {
    JS *J = X->J; dom_document *d = X->d; if (node && dom_node_kind(d, node) == DOM_TEXT) node = dom_parent(d, node);
    int isclick = !strcmp(type, "click"); uint32_t ctrl = 0; char tb[16]; int was = 0, pre = 0;
    if (isclick && node) {
        uint32_t lab = ancestor_tag(X, node, T_label);
        ctrl = ancestor_tag(X, node, T_input); if (!ctrl) ctrl = ancestor_tag(X, node, T_button);
        if (!ctrl && lab) { const char *f = dom_get_attribute(d, lab, "for"); for (uint32_t n = next_node(d, dom_document_node(d)); n; n = next_node(d, n)) { if (dom_node_kind(d, n) != DOM_ELEMENT) continue; const char *id = f ? dom_get_attribute(d, n, "id") : 0; uint32_t t = dom_node_atom(d, n); if (f ? (id && !strcmp(id, f)) : (t == T_input && ancestor_tag(X, n, T_label) == lab)) { ctrl = n; node = n; break; } } }
        if (ctrl && dom_get_attribute(d, ctrl, "disabled")) return 0;
        if (ctrl && dom_node_atom(d, ctrl) == T_input) { lc_type(X, ctrl, tb, sizeof tb); if (!strcmp(tb, "checkbox") || !strcmp(tb, "radio")) { was = dom_get_attribute(d, ctrl, "checked") != 0; toggle_control(X, ctrl, !strcmp(tb, "radio") ? 1 : !was); pre = 1; } }
    }
    int bubbles = strcmp(type, "focus") && strcmp(type, "blur") && strcmp(type, "load") && strcmp(type, "unload");
    jobj *e = jsx_make_event(X, type, bubbles, 1); if (!e) return 1;
    jv *sp0 = J->sp; js_push(J, jv_fromobj(e)); begin_call(X);
    static const char *const nm[] = { "clientX", "clientY", "pageX", "pageY", "screenX", "screenY", "button", "which", "keyCode", "charCode" };
    double vals[] = { x / cs_zoom, y / cs_zoom, (x + X->scroll_x) / cs_zoom, (y + X->scroll_y) / cs_zoom, x / cs_zoom, y / cs_zoom, button, button + 1, key, key };
    int iskey = !strncmp(type, "key", 3); if (iskey) { vals[7] = key; if (strcmp(type, "keypress")) vals[9] = 0; set_key_names(X, e, type, key); }
    if (isclick || !strcmp(type, "dblclick") || !strcmp(type, "mousedown") || !strcmp(type, "mouseup")) js_define_cstr(J, e, "detail", jv_num(!strcmp(type, "dblclick") ? 2 : 1), 0);
    if (!strcmp(type, "mousedown")) js_define_cstr(J, e, "buttons", jv_num(button == 2 ? 2 : button == 1 ? 4 : 1), 0);
    for (int i = 0; i < 10; i++) js_define_cstr(J, e, nm[i], jv_num(vals[i]), 0);
    js_define_cstr(J, e, "isTrusted", JV_TRUE, PF_RO);
    js_define_cstr(J, e, "shiftKey", jv_bool(mods & 1), 0); js_define_cstr(J, e, "ctrlKey", jv_bool(mods & 2), 0); js_define_cstr(J, e, "altKey", jv_bool(mods & 4), 0); js_define_cstr(J, e, "metaKey", JV_FALSE, 0); js_define_cstr(J, e, "relatedTarget", JV_NULL, 0);
    int ok = jsx_dispatch_event_obj(X, node, e); J->sp = sp0;
    if (!isclick || !node) return ok;
    if (pre) { if (!ok) { if (was) toggle_control(X, ctrl, 1); else { dom_remove_attribute(d, ctrl, "checked"); page_mark_dirty(X->pg); } } else if (was != (dom_get_attribute(d, ctrl, "checked") != 0)) fire_simple(X, ctrl, "change", 1, 0); return ok; }
    if (!ok) return 0;
    if (ctrl) {
        uint32_t t = dom_node_atom(d, ctrl); lc_type(X, ctrl, tb, sizeof tb); uint32_t form = ancestor_tag(X, ctrl, T_form);
        if (form && ((t == T_input && (!strcmp(tb, "submit") || !strcmp(tb, "image"))) || (t == T_button && (!tb[0] || !strcmp(tb, "submit"))))) submit_form(X, form, ctrl);
        else if (form && !strcmp(tb, "reset") && (t == T_input || t == T_button)) { if (fire_simple(X, form, "reset", 1, 1)) jsx_form_reset(X, form); }
        return ok;
    }
    uint32_t a = ancestor_tag(X, node, T_a); if (!a) a = ancestor_tag(X, node, T_area);
    if (a) {
        const char *h = dom_get_attribute(d, a, "href"), *tg = dom_get_attribute(d, a, "target");
        if (!tg) for (uint32_t n = next_node(d, dom_document_node(d)); n; n = next_node(d, n)) if (dom_node_kind(d, n) == DOM_ELEMENT && dom_node_atom(d, n) == T_base) { tg = dom_get_attribute(d, n, "target"); break; }
        if (h) { snprintf(X->nav_target, sizeof X->nav_target, "%s", tg ? tg : ""); request_nav(X, h, 0); } }
    return ok;
}

static int is_text_field(jsctx *X, uint32_t n) {
    uint32_t t = dom_node_atom(X->d, n); if (t == T_textarea) return 1; if (t != T_input) return 0;
    const char *ty = dom_get_attribute(X->d, n, "type"); if (!ty) return 1;
    static const char *const other[] = { "button", "submit", "reset", "checkbox", "radio", "image", "range", "color", "hidden", "date", "month", "week", "time", "datetime-local" };
    for (size_t i = 0; i < sizeof other / sizeof *other; i++) if (!strcasecmp(ty, other[i])) return 0;
    return 1;
}
static int focusable(jsctx *X, uint32_t n) {
    if (dom_node_kind(X->d, n) != DOM_ELEMENT || dom_get_attribute(X->d, n, "disabled")) return 0; uint32_t t = dom_node_atom(X->d, n);
    if (t == T_input) { const char *ty = dom_get_attribute(X->d, n, "type"); return !ty || strcasecmp(ty, "hidden"); }
    return t == T_select || t == T_textarea || t == T_button || ((t == T_a || t == T_area) && dom_get_attribute(X->d, n, "href")) || dom_get_attribute(X->d, n, "tabindex");
}
uint32_t jsx_focusable_ancestor(jsctx *X, uint32_t n) { for (; n; n = dom_composed_parent(X->d, n)) if (focusable(X, n)) return n; return 0; }
void jsx_set_focus(jsctx *X, uint32_t n) {
    uint32_t old = X->focus; if (old == n) return;
    if (old && dom_node_kind(X->d, old) == DOM_ELEMENT) {
        if (X->focus_val) { char *now = jsx_control_get(X, old); if (now && strcmp(now, X->focus_val)) { free(X->focus_val); X->focus_val = 0; jsx_dispatch(X, old, "change", 0, 0, 0, 0, 0); } free(now); }
        dom_node_set_flag(X->d, old, DOM_F_FOCUS, 0); X->focus = 0; jsx_dispatch(X, old, "blur", 0, 0, 0, 0, 0);
    }
    free(X->focus_val); X->focus_val = 0; X->focus = n;
    if (n) { dom_node_set_flag(X->d, n, DOM_F_FOCUS, 1); if (is_text_field(X, n) || dom_node_atom(X->d, n) == T_select) X->focus_val = jsx_control_get(X, n); X->caret = X->anchor = X->focus_val ? (uint32_t)strlen(X->focus_val) : 0; jsx_dispatch(X, n, "focus", 0, 0, 0, 0, 0); }
    page_mark_dirty(X->pg);
}
static uint32_t tab_next(jsctx *X, uint32_t from, int back) {
    dom_document *d = X->d; uint32_t first = 0, last = 0, prev = 0, best = 0; long fk = 0, lk = 0, pk = 0, bk = 0, cur = -1; long pos = 0;
    for (uint32_t n = next_node(d, dom_document_node(d)); n; n = next_node(d, n)) { pos++; if (n == from) { const char *ti = dom_get_attribute(d, n, "tabindex"); long v = ti ? atol(ti) : 0; cur = (v > 0 ? v : 1000000L) * 1000000L + pos; } }
    pos = 0;
    for (uint32_t n = next_node(d, dom_document_node(d)); n; n = next_node(d, n)) {
        pos++; if (!focusable(X, n)) continue; const char *ti = dom_get_attribute(d, n, "tabindex"); long v = ti ? atol(ti) : 0; if (v < 0) continue; long k = (v > 0 ? v : 1000000L) * 1000000L + pos;
        if (!first || k < fk) { first = n; fk = k; } if (!last || k > lk) { last = n; lk = k; }
        if (cur >= 0 && k > cur && (!best || k < bk)) { best = n; bk = k; } if (cur >= 0 && k < cur && (!prev || k > pk)) { prev = n; pk = k; }
    }
    return back ? (prev ? prev : last) : (best ? best : first);
}
static uint32_t u8_prev(const char *v, uint32_t i) { if (i) { i--; while (i && ((unsigned char)v[i] & 0xc0) == 0x80) i--; } return i; }
static uint32_t u8_next(const char *v, uint32_t l, uint32_t i) { if (i < l) { i++; while (i < l && ((unsigned char)v[i] & 0xc0) == 0x80) i++; } return i; }
static int wordc(unsigned char c) { return c >= 0x80 || isalnum(c) || c == '_'; }
static uint32_t word_left(const char *v, uint32_t i) { while (i && !wordc((unsigned char)v[i - 1])) i--; while (i && wordc((unsigned char)v[i - 1])) i--; return i; }
static uint32_t word_right(const char *v, uint32_t l, uint32_t i) { while (i < l && wordc((unsigned char)v[i])) i++; while (i < l && !wordc((unsigned char)v[i])) i++; return i; }
static void clamp_sel(jsctx *X, const char *v, uint32_t l) {
    if (X->caret > l) X->caret = l;
    if (X->anchor > l) X->anchor = l;
    while (X->caret && X->caret < l && ((unsigned char)v[X->caret] & 0xc0) == 0x80) X->caret--;
    while (X->anchor && X->anchor < l && ((unsigned char)v[X->anchor] & 0xc0) == 0x80) X->anchor--;
}
static void field_replace(jsctx *X, uint32_t n, uint32_t a, uint32_t b, const char *ins) {
    if (dom_get_attribute(X->d, n, "readonly") || dom_get_attribute(X->d, n, "disabled")) return;
    char *v = jsx_control_get(X, n); if (!v) return; size_t l = strlen(v), il = strlen(ins); if (b > l) b = (uint32_t)l; if (a > b) a = b;
    const char *ml = dom_get_attribute(X->d, n, "maxlength");
    if (ml && il) { long chars = 0; for (size_t i = 0; i < l; i++) if ((i < a || i >= b) && ((unsigned char)v[i] & 0xc0) != 0x80) chars++; if (chars >= atol(ml)) { free(v); return; } }
    if (l + il > (1u << 20) || (a == b && !il)) { free(v); return; }
    char *nv = malloc(l - (b - a) + il + 1);
    if (nv) { memcpy(nv, v, a); memcpy(nv + a, ins, il); memcpy(nv + a + il, v + b, l - b); nv[l - (b - a) + il] = 0; jsx_control_set(X, n, nv); free(nv); X->caret = X->anchor = a + (uint32_t)il; jsx_dispatch(X, n, "input", 0, 0, 0, 0, 0); }
    free(v);
}
static void type_char(jsctx *X, uint32_t n, uint32_t c) {
    char u[5]; int k = 0;
    if (c < 0x80) u[k++] = (char)c; else if (c < 0x800) { u[k++] = (char)(0xc0 | (c >> 6)); u[k++] = (char)(0x80 | (c & 63)); }
    else if (c < 0x10000) { u[k++] = (char)(0xe0 | (c >> 12)); u[k++] = (char)(0x80 | ((c >> 6) & 63)); u[k++] = (char)(0x80 | (c & 63)); }
    else { u[k++] = (char)(0xf0 | ((c >> 18) & 7)); u[k++] = (char)(0x80 | ((c >> 12) & 63)); u[k++] = (char)(0x80 | ((c >> 6) & 63)); u[k++] = (char)(0x80 | (c & 63)); }
    u[k] = 0; uint32_t a = X->caret < X->anchor ? X->caret : X->anchor, b = X->caret < X->anchor ? X->anchor : X->caret; field_replace(X, n, a, b, u);
}
static int field_key(jsctx *X, uint32_t n, uint32_t tag, int keycode, int mods) {
    char *v = jsx_control_get(X, n); if (!v) return 0; uint32_t l = (uint32_t)strlen(v); clamp_sel(X, v, l);
    uint32_t c = X->caret, a = c < X->anchor ? c : X->anchor, b = c < X->anchor ? X->anchor : c; int shift = mods & 1, ctrl = mods & 2, sel = a != b, moved = 0, used = 1;
    switch (keycode) {
    case 8: case 46:
        if (!sel) { if (keycode == 8) a = ctrl ? word_left(v, c) : u8_prev(v, c); else b = ctrl ? word_right(v, l, c) : u8_next(v, l, c); }
        field_replace(X, n, a, b, ""); break;
    case 37: c = sel && !shift ? a : ctrl ? word_left(v, c) : u8_prev(v, c); moved = 1; break;
    case 39: c = sel && !shift ? b : ctrl ? word_right(v, l, c) : u8_next(v, l, c); moved = 1; break;
    case 36: c = ctrl || tag != T_textarea ? 0 : page_field_line_move(X->pg, n, v, c, -2); moved = 1; break;
    case 35: c = ctrl || tag != T_textarea ? l : page_field_line_move(X->pg, n, v, c, 2); moved = 1; break;
    case 38: case 40:
        if (tag != T_textarea) { c = keycode == 38 ? 0 : l; moved = 1; break; }
        c = page_field_line_move(X->pg, n, v, c, keycode == 38 ? -1 : 1); moved = 1; break;
    case 'A': if (ctrl) { X->anchor = 0; X->caret = l; page_mark_dirty(X->pg); } else used = 0; break;
    default: used = 0; break;
    }
    if (moved) { X->caret = c; if (!shift) X->anchor = c; page_mark_dirty(X->pg); }
    free(v); return used;
}
int jsx_field_sel(jsctx *X, uint32_t node, uint32_t *caret, uint32_t *anchor) {
    if (!node || X->focus != node || dom_node_kind(X->d, node) != DOM_ELEMENT || !is_text_field(X, node)) return 0;
    *caret = X->caret; *anchor = X->anchor; return 1;
}
void jsx_field_set_sel(jsctx *X, uint32_t caret, uint32_t anchor) { X->caret = caret; X->anchor = anchor; page_mark_dirty(X->pg); }
char *jsx_field_selected(jsctx *X, int cut) {
    uint32_t n = X->focus; if (!n || dom_node_kind(X->d, n) != DOM_ELEMENT || !is_text_field(X, n) || X->caret == X->anchor) return 0;
    const char *ty = dom_get_attribute(X->d, n, "type"); if (ty && !strcasecmp(ty, "password")) return 0;
    char *v = jsx_control_get(X, n); if (!v) return 0; uint32_t l = (uint32_t)strlen(v); clamp_sel(X, v, l);
    uint32_t a = X->caret < X->anchor ? X->caret : X->anchor, b = X->caret < X->anchor ? X->anchor : X->caret;
    char *r = a < b ? strndup(v + a, b - a) : 0; free(v); if (r && cut) field_replace(X, n, a, b, ""); return r;
}
int jsx_key(jsctx *X, int keycode, int ch, int mods, int down) {
    if (X->focus && dom_node_kind(X->d, X->focus) != DOM_ELEMENT) X->focus = 0;
    uint32_t t = X->focus; if (!t) for (uint32_t n = next_node(X->d, dom_document_node(X->d)); n; n = next_node(X->d, n)) if (dom_node_atom(X->d, n) == T_body) { t = n; break; }
    X->key_ch = ch;
    if (!down) { jsx_dispatch(X, t, "keyup", 0, 0, 0, keycode, mods); return 0; }
    if (!jsx_dispatch(X, t, "keydown", 0, 0, 0, keycode, mods)) return 1;
    if ((ch || keycode == 13) && !jsx_dispatch(X, t, "keypress", 0, 0, 0, ch ? ch : 13, mods)) return 1;
    if (keycode == 9) { jsx_set_focus(X, tab_next(X, X->focus, mods & 1)); return 1; }
    uint32_t f = X->focus; if (!f || dom_node_kind(X->d, f) != DOM_ELEMENT) return 0; uint32_t tag = dom_node_atom(X->d, f);
    int text = is_text_field(X, f);
    if (text) {
        if (keycode == 13 && tag == T_textarea) type_char(X, f, '\n');
        else if (keycode != 13 && field_key(X, f, tag, keycode, mods)) {}
        else if (keycode == 13) {
            uint32_t form = ancestor_tag(X, f, T_form); if (!form) return 1;
            if (X->focus_val) { char *now = jsx_control_get(X, f); if (now && strcmp(now, X->focus_val)) { free(X->focus_val); X->focus_val = now; jsx_dispatch(X, f, "change", 0, 0, 0, 0, 0); } else free(now); }
            for (uint32_t n = next_node(X->d, form); n && ancestor_tag(X, n, T_form) == form; n = next_node(X->d, n)) { char tb[16]; uint32_t k = dom_node_atom(X->d, n); if (k != T_input && k != T_button) continue; lc_type(X, n, tb, sizeof tb); if (!strcmp(tb, "submit") || !strcmp(tb, "image") || (k == T_button && !tb[0])) { jsx_dispatch(X, n, "click", 0, 0, 0, 0, 0); return 1; } }
            submit_form(X, form, 0);
        } else if (ch >= 32 && ch != 127 && !(mods & 6)) type_char(X, f, (uint32_t)ch);
    } else if (tag == T_select && (keycode == 38 || keycode == 40)) { if (jsx_select_step(X, f, keycode == 38 ? -1 : 1)) { jsx_dispatch(X, f, "change", 0, 0, 0, 0, 0); free(X->focus_val); X->focus_val = jsx_control_get(X, f); } }
    else if (keycode == 13 || (keycode == 32 && tag != T_a)) jsx_dispatch(X, f, "click", 0, 0, 0, 0, 0);
    return text ? keycode != 33 && keycode != 34 : tag == T_select ? keycode == 38 || keycode == 40 : keycode == 13 || (keycode == 32 && tag != T_a && tag != T_body);
}

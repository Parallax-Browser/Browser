#include "jsdom.h"
#include "../js/es3_int.h"
#include "../dom/xml.h"
#include "../platform/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>

static int is_xml_type(const char *headers) {
    for (const char *p = headers; p && *p; p = strchr(p, '\n'), p = p ? p + 1 : 0)
        if (!strncasecmp(p, "content-type:", 13)) { const char *e = strchr(p, '\n'); size_t l = e ? (size_t)(e - p) : strlen(p); for (size_t i = 13; i + 3 <= l; i++) if (!strncasecmp(p + i, "xml", 3)) return 1; return 0; }
    return 0;
}
#define ARG(i) ((i) < argc ? argv[i] : JV_UNDEF)
#define M(name) static int name(JS *J, jv self, int argc, jv *argv, jv *ret)
#define BEGIN jsctx *X = (jsctx *)J->user; (void)X; (void)argc; (void)argv; (void)ret; if (!jv_isobj(self)) return 0; jobj *o = jv_obj(self)

static jv xs(jsctx *X, const char *s) { jstr *r = jsx_s(X, s ? s : ""); return r ? jv_fromstr(r) : JV_UNDEF; }
static jv get(jsctx *X, jobj *o, const char *k) { jv v = JV_UNDEF; js_get(X->J, o, js_intern_cstr(X->J, k), &v); return v; }
static void put(jsctx *X, jobj *o, const char *k, jv v) { js_put(X->J, o, js_intern_cstr(X->J, k), v); }
static void hidden(jsctx *X, jobj *o, const char *k, jv v) { js_define_cstr(X->J, o, k, v, PF_DONTENUM); }
static void call(jsctx *X, jobj *o, jv fn, jv ev) {
    if (!js_typeof_is_callable(fn)) return; jv r = JV_UNDEF;
    if (js_call(X->J, fn, jv_fromobj(o), 1, &ev, &r)) { char b[300], m[400]; if (!js_exc_text(X->J, b, sizeof b)) b[0] = 0; snprintf(m, sizeof m, "[js] XMLHttpRequest: %s", b); plat_log(m); X->J->exc = JV_UNDEF; }
}
static void handler(jsctx *X, jobj *o, const char *name) {
    jobj *ev = js_obj_new(X->J, X->J->objproto, C_OBJECT); if (!ev) return; jv e = jv_fromobj(ev); js_push(X->J, e);
    put(X, ev, "type", xs(X, name + 2)); put(X, ev, "target", jv_fromobj(o)); put(X, ev, "currentTarget", jv_fromobj(o));
    call(X, o, get(X, o, name), e);
    char key[48]; snprintf(key, sizeof key, "_l%s", name + 2); jv l = get(X, o, key);
    if (jv_isobj(l)) for (uint32_t i = 0; i < jv_obj(l)->alen; i++) { jv fn; if (!js_get_index(X->J, jv_obj(l), i, &fn)) call(X, o, fn, e); }
    js_pop(X->J, 1);
}
M(x_addEventListener) {
    BEGIN; char *t = jsx_tostr(X, ARG(0), 0), key[48]; if (!t || !js_typeof_is_callable(ARG(1)) || strlen(t) > 32) { free(t); return 0; }
    snprintf(key, sizeof key, "_l%s", t); free(t); jv l = get(X, o, key);
    if (!jv_isobj(l)) { jobj *a = js_array_new(J, 0); if (!a) return 0; l = jv_fromobj(a); hidden(X, o, key, l); }
    for (uint32_t i = 0; i < jv_obj(l)->alen; i++) { jv fn; if (!js_get_index(J, jv_obj(l), i, &fn) && js_strict_equals(fn, argv[1])) return 0; }
    return js_put_index(J, jv_obj(l), jv_obj(l)->alen, argv[1]);
}
M(x_removeEventListener) {
    BEGIN; char *t = jsx_tostr(X, ARG(0), 0), key[48]; if (!t || strlen(t) > 32) { free(t); return 0; }
    snprintf(key, sizeof key, "_l%s", t); free(t); jv l = get(X, o, key);
    if (jv_isobj(l)) for (uint32_t i = 0; i < jv_obj(l)->alen; i++) { jv fn; if (!js_get_index(J, jv_obj(l), i, &fn) && js_strict_equals(fn, ARG(1))) return js_put_index(J, jv_obj(l), i, JV_UNDEF); }
    return 0;
}
static void state(jsctx *X, jobj *o, int s) { put(X, o, "readyState", jv_num(s)); handler(X, o, "onreadystatechange"); }

M(x_open) {
    BEGIN; char *m = jsx_tostr(X, ARG(0), 0), *u = jsx_tostr(X, ARG(1), 0);
    if (m && u) {
        for (char *c = m; *c; c++) *c = (char)toupper((unsigned char)*c);
        hidden(X, o, "_method", xs(X, m)); hidden(X, o, "_url", xs(X, u)); hidden(X, o, "_async", jv_bool(argc < 3 || js_to_boolean(argv[2]))); hidden(X, o, "_headers", xs(X, "")); hidden(X, o, "_resp", xs(X, "")); hidden(X, o, "_seq", jv_num(0));
        put(X, o, "status", jv_num(0)); put(X, o, "statusText", xs(X, "")); put(X, o, "responseText", xs(X, "")); put(X, o, "responseXML", JV_NULL);
        state(X, o, 1);
    }
    free(m); free(u); return 0;
}
M(x_setRequestHeader) {
    BEGIN; char *k = jsx_tostr(X, ARG(0), 0), *v = jsx_tostr(X, ARG(1), 0); jv h = get(X, o, "_headers"); char *old = jsx_tostr(X, h, 0);
    static const char *const deny[] = { "host", "cookie", "cookie2", "content-length", "connection", "referer", "origin", "transfer-encoding", "user-agent", "accept-encoding", "keep-alive", "te", "trailer", "upgrade", "via", "expect", "date" };
    int ok = k && v && old && *k && !strpbrk(k, " \r\n:") && !strpbrk(v, "\r\n") && strncasecmp(k, "proxy-", 6) && strncasecmp(k, "sec-", 4);
    for (size_t i = 0; ok && i < sizeof deny / sizeof *deny; i++) if (!strcasecmp(k, deny[i])) ok = 0;
    if (ok) { size_t n = strlen(old) + strlen(k) + strlen(v) + 5; char *b = n < 32768 ? malloc(n) : 0; if (b) { snprintf(b, n, "%s%s: %s\r\n", old, k, v); hidden(X, o, "_headers", xs(X, b)); free(b); } }
    free(k); free(v); free(old); return 0;
}
static jobj *xml_document(jsctx *X, const char *s, size_t n) {
    uint32_t r = n && n < (1u << 20) ? xml_parse(X->d, s, n) : 0; jobj *o = r ? jsx_wrap(X, r) : 0; if (!o) return 0;
    uint32_t first = dom_first_child(X->d, r); while (first && dom_node_kind(X->d, first) != DOM_ELEMENT) first = dom_next_sibling(X->d, first);
    jobj *fo = first ? jsx_wrap(X, first) : 0; if (fo) put(X, o, "documentElement", jv_fromobj(fo)); return o;
}
M(x_parseFromString) {
    jsctx *X = (jsctx *)J->user; (void)self; jstr *t; if (js_to_string(J, ARG(0), &t)) return 1;
    char *s = jsx_tostr(X, jv_fromstr(t), 0); jobj *doc = s ? xml_document(X, s, strlen(s)) : 0; free(s); *ret = doc ? jv_fromobj(doc) : JV_NULL; return 0;
}
M(x_parser_ctor) {
    (void)self; (void)argc; (void)argv; jobj *dp = js_obj_new(J, J->objproto, C_OBJECT); if (!dp) return 0; js_define_native(J, dp, "parseFromString", x_parseFromString, 2); *ret = jv_fromobj(dp); return 0;
}
static char *request_body(jsctx *X, jobj *o, uint32_t *len) {
    jv v = get(X, o, "_body"); const uint8_t *p; size_t n;
    if (!js_get_bytes(X->J, v, &p, &n)) return jsx_tostr(X, v, len);
    if (n > (64u << 20)) return 0;
    char *b = malloc(n + 1); if (!b) return 0; memcpy(b, p, n); b[n] = 0; *len = (uint32_t)n; return b;
}
static int xhr_user_defined(jsctx *X, jobj *o) {
    char *t = jsx_tostr(X, get(X, o, "_override"), 0); int r = t && strstr(t, "x-user-defined") != 0; free(t); return r;
}
static int xhr_has_progress(jsctx *X, jobj *o) {
    if (js_typeof_is_callable(get(X, o, "onprogress"))) return 1;
    jv l = get(X, o, "_lprogress"); return jv_isobj(l) && jv_obj(l)->alen > 0;
}
static char *xhr_headers(jsctx *X, jobj *o, const char *method, const char *h) {
    size_t n = strlen(h); char *r = malloc(n + 40); if (!r) return 0; memcpy(r, h, n + 1);
    int has_range = 0; for (const char *l = h; l && *l; l = strstr(l, "\r\n"), l = l ? l + 2 : 0) if (!strncasecmp(l, "range:", 6)) has_range = 1;
    if (method && !strcmp(method, "GET") && !has_range && xhr_user_defined(X, o) && xhr_has_progress(X, o)) strcpy(r + n, "Range: bytes=0-65535\r\n");
    return r;
}
void *jsx_xhr_begin(jsctx *X, jobj *o, int seq) {
    double cur = 0; js_to_number(X->J, get(X, o, "_seq"), &cur); if ((int)cur != seq) return 0;
    char *m = jsx_tostr(X, get(X, o, "_method"), 0), *u = jsx_tostr(X, get(X, o, "_url"), 0), *h0 = jsx_tostr(X, get(X, o, "_headers"), 0), *h = h0 ? xhr_headers(X, o, m, h0) : 0; free(h0);
    uint32_t blen = 0; char *body = request_body(X, o, &blen);
    void *job = m && u && h && body ? page_xhr_begin(X->pg, m, u, h, body, blen, js_to_boolean(get(X, o, "withCredentials"))) : 0;
    free(m); free(u); free(h); free(body); return job;
}
void jsx_xhr_perform(jsctx *X, jobj *o, int seq, void *job) {
    double cur = 0; js_to_number(X->J, get(X, o, "_seq"), &cur); if ((int)cur != seq) { if (job) page_xhr_drop(job); return; }
    char *m = jsx_tostr(X, get(X, o, "_method"), 0), *u = jsx_tostr(X, get(X, o, "_url"), 0), *h0 = jsx_tostr(X, get(X, o, "_headers"), 0), *h = h0 ? xhr_headers(X, o, m, h0) : 0; free(h0);
    uint32_t blen = 0; char *body = request_body(X, o, &blen);
    strbuf rh, data; strbuf_init(&rh, MEM_NET); strbuf_init(&data, MEM_NET); int status = 0;
    char *rt = jsx_tostr(X, get(X, o, "responseType"), 0); int binary = rt && (!strcmp(rt, "arraybuffer") || !strcmp(rt, "blob")), typed = binary || (rt && (!strcmp(rt, "json") || !strcmp(rt, "document"))); free(rt);
    int xud = xhr_user_defined(X, o); page_xhr_raw(X->pg, binary || xud);
    uint64_t xt0 = plat_now_ms();
    int ok = job ? page_xhr_take(X->pg, job, &status, &rh, &data) : m && u && h && body && page_xhr(X->pg, m, u, h, body, blen, js_to_boolean(get(X, o, "withCredentials")), &status, &rh, &data);
    uint64_t xt1 = plat_now_ms();
    if (ok) {
        hidden(X, o, "_resp", xs(X, strbuf_cstr(&rh))); put(X, o, "status", jv_num(status));
        put(X, o, "statusText", xs(X, status == 200 ? "OK" : status == 201 ? "Created" : status == 204 ? "No Content" : status == 404 ? "Not Found" : status == 403 ? "Forbidden" : status == 500 ? "Internal Server Error" : ""));
        state(X, o, 2); state(X, o, 3);
        jstr *s; int bin_done = 0;
        if (binary && !xud) {
            const uint8_t *b = (const uint8_t *)strbuf_cstr(&data); uint32_t cnt = 0;
            for (uint32_t i = 0; i < data.len; i++) if ((b[i] & 0xc0) != 0x80) cnt++;
            uint8_t *dst = 0; jv u = js_new_u8(X->J, cnt, &dst);
            if (u != JV_UNDEF && dst) {
                uint32_t k = 0;
                for (uint32_t i = 0; i < data.len && k < cnt; i++) { if (b[i] < 0x80) dst[k++] = b[i]; else if (i + 1 < data.len) { dst[k++] = (uint8_t)(((b[i] & 3) << 6) | (b[i + 1] & 63)); i++; } }
                hidden(X, o, "_bin", u); bin_done = 1;
            }
        }
        if (bin_done) s = 0; else if (xud) { strbuf u8; strbuf_init(&u8, MEM_JS); const uint8_t *b = (const uint8_t *)strbuf_cstr(&data); for (uint32_t i = 0; i < data.len; i++) { if (b[i] < 0x80) strbuf_append(&u8, (const char *)b + i, 1); else if (i + 1 < data.len) { uint32_t cp = 0xf700u + (((uint32_t)(b[i] & 0x1f) << 6) | (b[i + 1] & 0x3f)); i++; char e[3] = { (char)(0xe0 | cp >> 12), (char)(0x80 | (cp >> 6 & 63)), (char)(0x80 | (cp & 63)) }; strbuf_append(&u8, e, 3); } } s = js_str_utf8(X->J, strbuf_cstr(&u8), u8.len); strbuf_free(&u8); }
        else s = js_str_utf8(X->J, strbuf_cstr(&data), data.len); put(X, o, "responseText", s ? jv_fromstr(s) : JV_UNDEF); put(X, o, "response", s ? jv_fromstr(s) : JV_UNDEF);
        jobj *xo = is_xml_type(strbuf_cstr(&rh)) ? xml_document(X, strbuf_cstr(&data), data.len) : 0;
        put(X, o, "responseXML", xo ? jv_fromobj(xo) : JV_NULL);
        if (typed) { jv fn = get(X, X->J->global, "__xhrResponse"), arg = jv_fromobj(o), r; if (fn != JV_UNDEF) js_call(X->J, fn, JV_UNDEF, 1, &arg, &r); }
        uint64_t xt2 = plat_now_ms(); handler(X, o, "onprogress"); { double now = 0; js_to_number(X->J, get(X, o, "_seq"), &now); if ((int)now != seq) goto finish; }
        uint64_t xt3 = plat_now_ms(); state(X, o, 4); handler(X, o, "onload"); handler(X, o, "onloadend");
        if (getenv("PARALLAX_TIMING") && plat_now_ms() - xt0 >= 25) fprintf(stderr, "[xhr] take %u ms, body %u ms, onprogress %u ms, onload %u ms, %u bytes\n", (unsigned)(xt1 - xt0), (unsigned)(xt2 - xt1), (unsigned)(xt3 - xt2), (unsigned)(plat_now_ms() - xt3), (unsigned)data.len);
    } else { state(X, o, 4); handler(X, o, "onerror"); handler(X, o, "onloadend"); }
finish:
    strbuf_free(&rh); strbuf_free(&data); free(m); free(u); free(h); free(body);
}
M(x_send) {
    BEGIN; double rs = 0; js_to_number(J, get(X, o, "readyState"), &rs); if (rs != 1) return js_throw(J, -1, "%s", "InvalidStateError: open() missing");
    jv b = ARG(0); hidden(X, o, "_body", b == JV_UNDEF || b == JV_NULL ? xs(X, "") : b);
    double seq = 0; js_to_number(J, get(X, o, "_seq"), &seq); seq += 1; hidden(X, o, "_seq", jv_num(seq));
    if (js_to_boolean(get(X, o, "_async"))) jsx_queue_xhr(X, o, (int)seq); else jsx_xhr_perform(X, o, (int)seq, 0);
    return 0;
}
M(x_abort) { BEGIN; double seq = 0; js_to_number(J, get(X, o, "_seq"), &seq); int active = jv_isnum(get(X, o, "readyState")) && jv_dbl(get(X, o, "readyState")) != 0 && jv_dbl(get(X, o, "readyState")) != 4; hidden(X, o, "_seq", jv_num(seq + 1)); put(X, o, "readyState", jv_num(0)); put(X, o, "status", jv_num(0)); if (active) { state(X, o, 4); put(X, o, "readyState", jv_num(0)); handler(X, o, "onabort"); handler(X, o, "onloadend"); } return 0; }
M(x_getAllResponseHeaders) { BEGIN; *ret = get(X, o, "_resp"); if (*ret == JV_UNDEF) *ret = xs(X, ""); return 0; }
M(x_getResponseHeader) {
    BEGIN; char *k = jsx_tostr(X, ARG(0), 0), *all = jsx_tostr(X, get(X, o, "_resp"), 0); *ret = JV_NULL;
    if (k && all) { size_t kl = strlen(k); for (char *l = all; l && *l; l = strstr(l, "\r\n"), l = l ? l + 2 : 0) if (!strncasecmp(l, k, kl) && l[kl] == ':') { char *v = l + kl + 1; while (*v == ' ') v++; char *e = strstr(v, "\r\n"); if (e) *e = 0; if (strncasecmp(k, "set-cookie", 10)) *ret = xs(X, v); break; } }
    free(k); free(all); return 0;
}
M(x_noop) { BEGIN; (void)o; return 0; }
M(x_overrideMimeType) { BEGIN; hidden(X, o, "_override", ARG(0)); return 0; }
M(x_ctor) {
    jsctx *X = (jsctx *)J->user; (void)self; (void)argc; (void)argv;
    jobj *o = js_obj_new(J, X->proto_xhr, C_OBJECT); if (!o) return 0; *ret = jv_fromobj(o);
    put(X, o, "readyState", jv_num(0)); put(X, o, "status", jv_num(0)); put(X, o, "responseText", xs(X, "")); put(X, o, "onreadystatechange", JV_NULL);
    return 0;
}
void jsx_init_xhr(jsctx *X, jobj *global) {
    JS *J = X->J; X->proto_xhr = js_obj_new(J, J->objproto, C_OBJECT); if (!X->proto_xhr) return;
    static const struct { const char *n; int (*f)(JS *, jv, int, jv *, jv *); int a; } m[] = { { "open", x_open, 3 }, { "setRequestHeader", x_setRequestHeader, 2 }, { "send", x_send, 1 }, { "abort", x_abort, 0 },
        { "getAllResponseHeaders", x_getAllResponseHeaders, 0 }, { "getResponseHeader", x_getResponseHeader, 1 }, { "overrideMimeType", x_overrideMimeType, 1 },
        { "addEventListener", x_addEventListener, 2 }, { "removeEventListener", x_removeEventListener, 2 } };
    for (size_t i = 0; i < sizeof m / sizeof *m; i++) js_define_native(J, X->proto_xhr, m[i].n, m[i].f, m[i].a);
    jobj *pc = js_define_native(J, global, "DOMParser", x_parser_ctor, 0); if (pc) pc->ext = 1;
    jobj *f = js_define_native(J, global, "XMLHttpRequest", x_ctor, 0); if (!f) return; f->ext = 1;
    js_define_cstr(J, f, "prototype", jv_fromobj(X->proto_xhr), PF_DONTENUM); js_define_cstr(J, X->proto_xhr, "constructor", jv_fromobj(f), PF_DONTENUM);
    static const char *const c[] = { "UNSENT", "OPENED", "HEADERS_RECEIVED", "LOADING", "DONE" };
    for (int i = 0; i < 5; i++) { js_define_cstr(J, f, c[i], jv_num(i), PF_DONTENUM); js_define_cstr(J, X->proto_xhr, c[i], jv_num(i), PF_DONTENUM); }
}

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "../include/parallax.h"
#include "page.h"
#include "../js/es3.h"
#include "../platform/platform.h"
#include "../paint/font.h"
#include "../tools/ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#ifdef GEKKO
#include "../platform/wii/wii.h"
#include <malloc.h>
#include <ucontext.h>
#define OWN_STACK (1u << 20)
#endif

#define NAME_MAX_LEN 64

typedef struct { char name[NAME_MAX_LEN]; plx_function fn; void *user; } binding;
typedef struct { char *source, *match; int at_start; } userscript;
typedef struct { int x, y, w, kind; char s[8]; } kbkey;
enum { K_CHAR, K_SHIFT, K_SYM, K_TEXT, K_SPACE, K_BACK, K_ENTER, K_CLOSE };

struct plx_view {
    plx_config cfg; page *pg; canvas cv;
    binding *binds; int nbinds;
    char **queue; int nqueue;
    int loading_own, bridged, in_script, dirty, sx, sy, over_link;
    JS *J;
    char *html, *base; size_t html_len;
    userscript *scripts; int nscripts;
    char **blocked; int nblocked;
    canvas view; int kb, kbh, keyh, shift, sym, hot, nkey, redraw_keys; double since_click; int tap_x, tap_y; kbkey key[64];
#ifdef GEKKO
    void *stack;
#endif
};

static const char BRIDGE[] =
    "(function(send,call){var parse=JSON.parse,text=JSON.stringify;"
    "var p={onmessage:null,postMessage:function(v){send(text(v===undefined?null:v))},"
    "call:function(n){var a=[];for(var i=1;i<arguments.length;i++)a[i-1]=arguments[i];var r=call(n,text(a));return r===undefined?undefined:parse(r)}};"
    "Object.defineProperty(p,'_bind',{value:function(n){window[n]=function(){var a=[];for(var i=0;i<arguments.length;i++)a[i]=arguments[i];"
    "var r=call(n,text(a));return r===undefined?undefined:parse(r)}}});"
    "Object.defineProperty(p,'_receive',{value:function(s,open){var d=parse(s);if(typeof p.onmessage==='function')p.onmessage({data:d});"
    "if(open)dispatchEvent(new CustomEvent('parallaxmessage',{detail:d}))}});"
    "Object.defineProperty(p,'_start',{value:function(fn,now){var run=function(){try{fn()}catch(e){console.error('userscript: '+e)}};"
    "if(now)run();else document.addEventListener('DOMContentLoaded',run)}});"
    "Object.defineProperty(p,'_style',{value:function(css){var s=document.createElement('style');s.textContent=css;"
    "var put=function(){(document.head||document.documentElement).appendChild(s)};"
    "if(document.documentElement)put();else document.addEventListener('DOMContentLoaded',put);return s}});"
    "return p})";

static plx_view *g_current;
static plx_view *view_of(JS *J) { return g_current && g_current->J == J ? g_current : 0; }

#ifdef GEKKO
typedef struct { void (*fn)(void *); void *arg; ucontext_t back, ctx; } hop;
static hop *g_hop;
static int g_on_own;
static void hop_entry(void) { hop *h = g_hop; h->fn(h->arg); swapcontext(&h->ctx, &h->back); }
static void on_stack(plx_view *v, void (*fn)(void *), void *arg) {
    if (g_on_own || !v->stack) { fn(arg); return; }
    hop h; h.fn = fn; h.arg = arg; getcontext(&h.ctx); h.ctx.uc_stack.ss_sp = v->stack; h.ctx.uc_stack.ss_size = OWN_STACK; h.ctx.uc_link = 0;
    makecontext(&h.ctx, hop_entry, 0); g_hop = &h; g_on_own = 1; swapcontext(&h.back, &h.ctx); g_on_own = 0;
}
#else
static void on_stack(plx_view *v, void (*fn)(void *), void *arg) { (void)v; fn(arg); }
#endif

static int arg_utf8(JS *J, jv v, char **out) {
    jstr *s; if (js_to_string(J, v, &s)) return 1;
    uint32_t cap = s->len * 3 + 1; *out = malloc(cap); if (!*out) return js_throw(J, -1, "out of memory");
    uint32_t n = js_str_to_utf8(s, *out, cap - 1); (*out)[n < cap - 1 ? n : cap - 1] = 0; return 0;
}
static int n_send(JS *J, jv self, int argc, jv *argv, jv *ret) {
    (void)self; (void)ret; plx_view *v = view_of(J); char *s;
    if (!v || argc < 1) return 0;
    if (arg_utf8(J, argv[0], &s)) return 1;
    char **q = v->nqueue < 1024 ? realloc(v->queue, sizeof *q * (size_t)(v->nqueue + 1)) : 0;
    if (!q) { free(s); return js_throw(J, -1, "message queue is full"); }
    v->queue = q; q[v->nqueue++] = s; return 0;
}
static int n_call(JS *J, jv self, int argc, jv *argv, jv *ret) {
    (void)self; plx_view *v = view_of(J); char *name, *args;
    if (!v || argc < 2) return 0;
    if (arg_utf8(J, argv[0], &name)) return 1;
    if (arg_utf8(J, argv[1], &args)) { free(name); return 1; }
    for (int i = 0; i < v->nbinds; i++) if (!strcmp(v->binds[i].name, name)) {
        const char *r = v->binds[i].fn(v->binds[i].user, v, args);
        if (r) *ret = jv_fromstr(js_str_utf8(J, r, (uint32_t)strlen(r)));
        break;
    }
    free(name); free(args); return 0;
}

static int is_own(const plx_view *v, const char *url) { return v->loading_own || v->cfg.bridge_for_any_page || !strncmp(url, "file:", 5); }

static int glob(const char *p, const char *s) {
    const char *star = 0, *back = 0;
    while (*s) {
        if (*p == '*') { star = ++p; back = s; }
        else if (*p == *s) { p++; s++; }
        else if (star) { p = star; s = ++back; }
        else return 0;
    }
    while (*p == '*') p++;
    return !*p;
}
static int match_one(const char *pattern, const char *url) {
    if (!strcmp(pattern, "<all_urls>") || glob(pattern, url)) return 1;
    const char *sub = strstr(pattern, "://*."); if (!sub) return 0;
    char bare[512]; snprintf(bare, sizeof bare, "%.*s%s", (int)(sub - pattern) + 3, pattern, sub + 5);
    return glob(bare, url);
}
static int matches(const char *list, const char *url) {
    if (!list || !*list) return 1;
    for (const char *p = list; *p;) {
        size_t n = strcspn(p, "\n"); char one[512]; snprintf(one, sizeof one, "%.*s", (int)n, p);
        if (n && match_one(one, url)) return 1;
        p += n; if (*p) p++;
    }
    return 0;
}

static int get_bridge(JS *J, jv *out) { return !js_get(J, J->keep, js_intern_cstr(J, "*plx*"), out) && jv_isobj(*out); }
static int method(JS *J, jv host, const char *name, int argc, jv *argv) {
    jv fn, r;
    if (js_get(J, jv_obj(host), js_intern_cstr(J, name), &fn) || !js_typeof_is_callable(fn)) return 0;
    js_push(J, fn); int ok = !js_call(J, fn, host, argc, argv, &r); js_pop(J, 1);
    if (!ok) J->exc = JV_UNDEF;
    return ok;
}
static int n_style(JS *J, jv self, int argc, jv *argv, jv *ret) {
    (void)self; jv host; if (argc < 1 || !get_bridge(J, &host)) return 0;
    jv fn; if (js_get(J, jv_obj(host), js_intern_cstr(J, "_style"), &fn)) return 1;
    return js_call(J, fn, host, 1, argv, ret);
}
static void run_script(JS *J, const userscript *s, jv host, jv style) {
    static const char head[] = "(function(parallax,GM_addStyle){var unsafeWindow=window;return function(){\n", tail[] = "\n}})";
    size_t n = strlen(s->source); char *code = malloc(sizeof head + n + sizeof tail); if (!code) return;
    memcpy(code, head, sizeof head - 1); memcpy(code + sizeof head - 1, s->source, n); memcpy(code + sizeof head - 1 + n, tail, sizeof tail);
    jv wrap, fn, a[2];
    if (js_run(J, code, (uint32_t)(sizeof head - 1 + n + sizeof tail - 1), &wrap)) {
        char msg[200] = "userscript: "; js_exc_text(J, msg + 12, sizeof msg - 12); plat_log(msg); J->exc = JV_UNDEF; free(code); return;
    }
    free(code); js_push(J, wrap);
    a[0] = host; a[1] = style;
    if (!js_call(J, wrap, jv_fromobj(J->global), 2, a, &fn)) {
        js_push(J, fn); a[0] = fn; a[1] = jv_bool(s->at_start); method(J, host, "_start", 2, a); js_pop(J, 1);
    } else J->exc = JV_UNDEF;
    js_pop(J, 1);
}
static void on_context(void *ui, page *p, JS *J) {
    plx_view *v = ui; g_current = v; v->bridged = 0; v->J = 0;
    const char *url = page_url(p); int own = is_own(v, url), wanted = 0;
    for (int i = 0; i < v->nscripts; i++) wanted |= matches(v->scripts[i].match, url);
    if (!own && !wanted) return;
    jv boot, host, a[2], style; J->ops = 0;
    if (js_run(J, BRIDGE, (uint32_t)(sizeof BRIDGE - 1), &boot)) { J->exc = JV_UNDEF; return; }
    js_push(J, boot);
    jobj *send = js_func_native(J, "send", n_send, 1); a[0] = jv_fromobj(send); js_push(J, a[0]);
    jobj *call = js_func_native(J, "call", n_call, 2); a[1] = jv_fromobj(call); js_push(J, a[1]);
    if (js_call(J, boot, jv_fromobj(J->global), 2, a, &host) || !jv_isobj(host)) { J->exc = JV_UNDEF; js_pop(J, 3); return; }
    js_define(J, J->keep, js_intern_cstr(J, "*plx*"), host, PF_DONTENUM);
    js_pop(J, 3); v->J = J;
    if (own) {
        v->bridged = 1;
        js_define_cstr(J, J->global, "parallax", host, 0);
        for (int i = 0; i < v->nbinds; i++) { jv name = jv_fromstr(js_str_ascii(J, v->binds[i].name)); js_push(J, name); method(J, host, "_bind", 1, &name); js_pop(J, 1); }
    }
    if (!wanted) return;
    style = jv_fromobj(js_func_native(J, "GM_addStyle", n_style, 1)); js_define(J, J->keep, js_intern_cstr(J, "*plxstyle*"), style, PF_DONTENUM);
    for (int i = 0; i < v->nscripts; i++) if (matches(v->scripts[i].match, url)) run_script(J, &v->scripts[i], host, style);
}
static int v_allow_url(void *ui, const char *url) {
    plx_view *v = ui;
    for (int i = 0; i < v->nblocked; i++) if (glob(v->blocked[i], url)) return 0;
    return !v->cfg.allow_request || v->cfg.allow_request(v->cfg.user, v, url);
}

static void v_alert(void *ui, const char *m) { plx_view *v = ui; if (v->cfg.on_alert) v->cfg.on_alert(v->cfg.user, v, m); }

static void deliver(plx_view *v) {
    while (v->nqueue) {
        char *m = v->queue[0]; memmove(v->queue, v->queue + 1, sizeof *v->queue * (size_t)(--v->nqueue));
        if (v->cfg.on_message) v->cfg.on_message(v->cfg.user, v, m);
        free(m);
    }
}
static void follow(plx_view *v) {
    const char *u = page_pending_url(v->pg, 0); if (!u) return;
    if (v->cfg.allow_navigation && !v->cfg.allow_navigation(v->cfg.user, v, u)) { page_drop_pending(v->pg); return; }
    page_follow(v->pg); v->dirty = 1;
}

typedef struct { plx_view *v; const char *s, *base; size_t n; char *out; double ms; int a, b, c, d, result; } call_args;
#define ENTER(v_) do { g_current = (v_); (v_)->in_script++; } while (0)
#define LEAVE(v_) ((v_)->in_script--)

static void do_create(void *p) {
    call_args *a = p; plx_view *v = a->v;
    page_opts o; memset(&o, 0, sizeof o); o.js = !v->cfg.no_javascript; o.images = !v->cfg.no_images; o.user_agent = v->cfg.user_agent;
    o.ui = v; o.on_alert = v_alert; o.on_context = on_context; o.async = 1;
    o.allow_url = v_allow_url; o.no_cors = v->cfg.disable_cors; o.allow_mixed = v->cfg.allow_mixed_content;
#ifdef GEKKO
    o.img_max_px = 640 * 480; o.img_budget = 8u << 20;
#endif
    v->pg = page_open(&o); if (v->pg) page_set_viewport(v->pg, v->cv.w, v->cv.h);
}
plx_view *plx_create(const plx_config *config) {
    if (!config) return 0;
#ifdef GEKKO
    static int started; if (!started) { plat_wii_init(); started = 1; }
#endif
    plx_view *v = calloc(1, sizeof *v); if (!v) return 0;
    v->cfg = *config; int w = config->width > 0 ? config->width : 640, h = config->height > 0 ? config->height : 480;
#ifdef GEKKO
    v->stack = memalign(32, OWN_STACK); if (!v->stack) { free(v); return 0; }
#endif
    if (!rd_canvas_init(&v->cv, w, h)) { plx_destroy(v); return 0; }
    call_args a = { .v = v }; on_stack(v, do_create, &a);
    if (!v->pg) { plx_destroy(v); return 0; }
    return v;
}
static void do_destroy(void *p) { plx_view *v = ((call_args *)p)->v; ENTER(v); page_close(v->pg); v->pg = 0; LEAVE(v); }
void plx_destroy(plx_view *v) {
    if (!v || v->in_script) return;
    if (v->pg) { call_args a = { .v = v }; on_stack(v, do_destroy, &a); }
    for (int i = 0; i < v->nqueue; i++) free(v->queue[i]);
    for (int i = 0; i < v->nscripts; i++) { free(v->scripts[i].source); free(v->scripts[i].match); }
    for (int i = 0; i < v->nblocked; i++) free(v->blocked[i]);
    free(v->queue); free(v->binds); free(v->scripts); free(v->blocked); free(v->html); free(v->base); rd_canvas_free(&v->cv); rd_canvas_free(&v->view);
#ifdef GEKKO
    free(v->stack);
#endif
    if (g_current == v) g_current = 0;
    free(v);
}

static void do_load_html(void *p) {
    call_args *a = p; plx_view *v = a->v; ENTER(v); v->loading_own = 1;
    a->result = page_set_html(v->pg, a->base ? a->base : "about:blank", a->s, (uint32_t)a->n);
    v->loading_own = 0; v->dirty = 1; LEAVE(v);
}
int plx_load_html(plx_view *v, const char *html, size_t length, const char *base_url) {
    if (!v || !html || v->in_script || length > UINT32_MAX) return 0;
    char *copy = malloc(length ? length : 1), *base = strdup(base_url ? base_url : "about:blank");
    if (!copy || !base) { free(copy); free(base); return 0; }
    memcpy(copy, html, length); free(v->html); free(v->base); v->html = copy; v->base = base; v->html_len = length;
    call_args a = { .v = v, .s = copy, .n = length, .base = base }; on_stack(v, do_load_html, &a); return a.result;
}
static void do_load_url(void *p) {
    call_args *a = p; plx_view *v = a->v; ENTER(v);
    char full[2048]; const char *u = a->s; size_t first = strcspn(u, "/:?#");
    FILE *f = u[first] == ':' || u[0] == '/' || u[0] == '.' ? 0 : fopen(u, "rb");
    if (f) fclose(f);
    else if (u[first] != ':' && u[0] != '/' && u[0] != '.' && memchr(u, '.', first)) { snprintf(full, sizeof full, "https://%s", u); u = full; }
    a->result = page_load(v->pg, u); v->dirty = 1; LEAVE(v);
}
int plx_load_url(plx_view *v, const char *url) {
    if (!v || !url || v->in_script) return 0;
    call_args a = { .v = v, .s = url }; on_stack(v, do_load_url, &a); return a.result;
}
int plx_reload(plx_view *v) {
    if (!v || v->in_script) return 0;
    if (v->html && !strcmp(page_url(v->pg), v->base)) { call_args a = { .v = v, .s = v->html, .n = v->html_len, .base = v->base }; on_stack(v, do_load_html, &a); return a.result; }
    return plx_load_url(v, page_url(v->pg));
}
static void do_go(void *p) { call_args *a = p; plx_view *v = a->v; ENTER(v); a->result = page_history(v->pg, a->a); v->dirty = 1; LEAVE(v); }
int plx_go(plx_view *v, int delta) {
    if (!v || v->in_script || !page_can_history(v->pg, delta)) return 0;
    call_args a = { .v = v, .a = delta }; on_stack(v, do_go, &a); return a.result;
}
int plx_loading(const plx_view *v) { return v ? page_loading(v->pg) != 0 : 0; }
const char *plx_url(const plx_view *v) { return v ? page_url(v->pg) : ""; }
const char *plx_title(plx_view *v) { const char *t = v ? page_title(v->pg) : 0; return t ? t : ""; }

static const char *const KEY_ROWS[3][4] = {
    { "1234567890-", "qwertzuiop@", "asdfghjkl:/", "yxcvbnm,._?" },
    { "!\"#$%&'()=+", "QWERTZUIOP*", "ASDFGHJKL;\\", "YXCVBNM<>|~" },
    { "[]{}^`´°§€£", "äöüÄÖÜßéèáà", "íìóòúùñçâêî", "ôû«»„“”…•×÷" } };
static void keys_build(plx_view *v) {
    int w = v->cv.w, pad = w > 400 ? 16 : 4, kw = (w - 2 * pad) / 11, left = (w - 11 * kw) / 2, top = v->cv.h - v->kbh + 6, layer = v->sym ? 2 : v->shift ? 1 : 0;
    v->nkey = 0; v->hot = -1; v->redraw_keys = 1;
    for (int r = 0; r < 4; r++) {
        const char *s = KEY_ROWS[layer][r];
        for (int c = 0; c < 11 && *s; c++) {
            kbkey *k = &v->key[v->nkey++]; const char *b = s; utf8_next(&s);
            k->x = left + c * kw; k->y = top + r * (v->keyh + 4); k->w = kw - 4; k->kind = K_CHAR; memcpy(k->s, b, (size_t)(s - b)); k->s[s - b] = 0;
        }
    }
    static const struct { int kind, units; const char *s; } last[] = { { K_SHIFT, 3, "Shift" }, { K_SYM, 3, "#+=" }, { K_TEXT, 3, ".com" }, { K_SPACE, 6, "Space" }, { K_BACK, 3, "Del" }, { K_ENTER, 4, "Enter" }, { K_CLOSE, 3, "Hide" } };
    int x = left, total = 11 * kw;
    for (int i = 0; i < 7; i++) { kbkey *k = &v->key[v->nkey++]; int kww = total * last[i].units / 25; k->x = x; k->y = top + 4 * (v->keyh + 4); k->w = kww - 4; k->kind = last[i].kind; snprintf(k->s, sizeof k->s, "%s", last[i].s); x += kww; }
}
static void keys_draw(plx_view *v) {
    canvas *cv = &v->cv; int top = cv->h - v->kbh;
    fill(cv, 0, top, cv->w, v->kbh, UI_BAR); fill(cv, 0, top, cv->w, 1, UI_LINE);
    for (int i = 0; i < v->nkey; i++) {
        const kbkey *k = &v->key[i]; int on = (k->kind == K_SHIFT && v->shift) || (k->kind == K_SYM && v->sym) || k->kind == K_ENTER;
        round_box(cv, k->x, k->y, k->w, v->keyh, 6, UI_LINE, on ? UI_ACCENT : i == v->hot ? UI_HOVER : 0xffffff);
        float px = (float)v->keyh * (k->kind == K_CHAR ? 0.52f : 0.38f); int tw = text(0, 0, 0, k->s, 0, px, 0, 0, 0);
        text(cv, k->x + (k->w - tw) / 2, k->y + v->keyh * 2 / 3, k->s, 0, px, on ? 0xffffff : UI_TEXT, k->x, k->x + k->w);
    }
    v->redraw_keys = 0;
}
static int key_at(const plx_view *v, int x, int y) { for (int i = 0; i < v->nkey; i++) { const kbkey *k = &v->key[i]; if (x >= k->x && x < k->x + k->w + 4 && y >= k->y && y < k->y + v->keyh + 4) return i; } return -1; }
static int keyboard_wanted(const plx_view *v) {
#ifdef GEKKO
    return v->cfg.keyboard != PLX_KEYBOARD_OFF;
#else
    return v->cfg.keyboard == PLX_KEYBOARD_ON;
#endif
}
static void keyboard_show(plx_view *v, int on) {
    if (on == v->kb) return;
    int w = v->cv.w, h = v->cv.h;
    if (on) {
        v->keyh = (h / 2 - 8) / 5 - 4; if (v->keyh > 36) v->keyh = 36; if (v->keyh < 18) v->keyh = 18;
        v->kbh = 5 * (v->keyh + 4) + 8; if (v->kbh >= h - 20) return;
        rd_canvas_free(&v->view); if (!rd_canvas_init(&v->view, w, h - v->kbh)) return;
    }
    v->kb = on; v->shift = v->sym = 0; v->dirty = 1;
    page_set_viewport(v->pg, w, on ? h - v->kbh : h);
    if (!on) { rd_canvas_free(&v->view); return; }
    keys_build(v);
    double r[4]; int sx, sy; page_sync(v->pg); page_scroll(v->pg, &sx, &sy);
    if (page_focus_rect(v->pg, r) && (r[1] + r[3] > sy + h - v->kbh || r[1] < sy)) page_set_scroll(v->pg, sx, (int)r[1] - (h - v->kbh) / 2);
}
static int on_field(plx_view *v, int x, int y) { int sx, sy; page_sync(v->pg); page_scroll(v->pg, &sx, &sy); return page_editable_at(v->pg, x + sx, y + sy); }
static void send_key(plx_view *v, int code, int ch) { page_key(v->pg, code, ch, 0, 1); page_key(v->pg, code, ch, 0, 0); v->dirty = 1; }
static void type_text(plx_view *v, const char *s) {
    while (*s) {
        uint32_t cp = utf8_next(&s);
        int code = cp >= 'a' && cp <= 'z' ? (int)cp - 32 : (cp >= 'A' && cp <= 'Z') || (cp >= '0' && cp <= '9') || cp == ' ' ? (int)cp : 0;
        send_key(v, code, (int)cp);
    }
}
static void key_press(plx_view *v, const kbkey *k) {
    switch (k->kind) {
    case K_CHAR: case K_TEXT: type_text(v, k->s); if (v->shift) { v->shift = 0; keys_build(v); } break;
    case K_SPACE: type_text(v, " "); break;
    case K_SHIFT: v->shift = !v->shift; v->sym = 0; keys_build(v); break;
    case K_SYM: v->sym = !v->sym; v->shift = 0; keys_build(v); break;
    case K_BACK: send_key(v, 8, 0); break;
    case K_ENTER: send_key(v, 13, 0); follow(v); break;
    case K_CLOSE: v->since_click = 1e9; keyboard_show(v, 0); break;
    }
}

static void do_update(void *p) {
    call_args *a = p; plx_view *v = a->v; ENTER(v);
    if (page_loading(v->pg) && page_load_poll(v->pg)) v->dirty = 1;
    page_tick(v->pg, a->ms);
    follow(v);
    v->since_click += a->ms;
    if (v->kb && !page_editing(v->pg)) keyboard_show(v, 0);
    else if (!v->kb && keyboard_wanted(v) && v->since_click < 1500 && on_field(v, v->tap_x, v->tap_y)) keyboard_show(v, 1);
    int sx, sy; page_scroll(v->pg, &sx, &sy);
    if (v->dirty || sx != v->sx || sy != v->sy || page_needs_paint(v->pg)) {
        page_sync(v->pg); page_scroll(v->pg, &sx, &sy);
        canvas *to = v->kb ? &v->view : &v->cv; page_render_view(v->pg, to, sx, sy);
        if (v->kb) { memcpy(v->cv.px, v->view.px, (size_t)v->view.w * (size_t)v->view.h * 4); v->redraw_keys = 1; }
        v->sx = sx; v->sy = sy; v->dirty = 0; a->result = 1;
    }
    if (v->kb && v->redraw_keys) { keys_draw(v); a->result = 1; }
    LEAVE(v);
}
int plx_update(plx_view *v, double elapsed_ms) {
    if (!v || v->in_script) return 0;
    call_args a = { .v = v, .ms = elapsed_ms }; on_stack(v, do_update, &a); deliver(v); return a.result;
}
const uint32_t *plx_pixels(const plx_view *v) { return v ? v->cv.px : 0; }
int plx_width(const plx_view *v) { return v ? v->cv.w : 0; }
int plx_height(const plx_view *v) { return v ? v->cv.h : 0; }
static void do_resize(void *p) { call_args *a = p; plx_view *v = a->v; ENTER(v); v->kb = 0; rd_canvas_free(&v->view); page_set_viewport(v->pg, a->a, a->b); v->dirty = 1; LEAVE(v); }
void plx_set_zoom(float zoom) { page_set_zoom(zoom); }
int plx_resize(plx_view *v, int width, int height) {
    if (!v || v->in_script || width <= 0 || height <= 0) return 0;
    canvas n; if (!rd_canvas_init(&n, width, height)) return 0;
    rd_canvas_free(&v->cv); v->cv = n;
    call_args a = { .v = v, .a = width, .b = height }; on_stack(v, do_resize, &a); return 1;
}

static void do_pointer(void *p) {
    call_args *a = p; plx_view *v = a->v; ENTER(v);
    if (v->kb && a->c >= v->cv.h - v->kbh) {
        int i = key_at(v, a->b, a->c);
        if (i != v->hot) { v->hot = i; v->redraw_keys = 1; }
        v->over_link = 0;
        if (a->a == PLX_POINTER_DOWN && i >= 0) { kbkey k = v->key[i]; key_press(v, &k); }
        LEAVE(v); return;
    }
    if (v->kb && v->hot >= 0) { v->hot = -1; v->redraw_keys = 1; }
    int sx, sy; page_scroll(v->pg, &sx, &sy); page_pointer(v->pg, a->a, a->b + sx, a->c + sy);
    if (a->a == PLX_POINTER_MOVE) { char link[2048]; v->over_link = page_link_at(v->pg, a->b + sx, a->c + sy, link, sizeof link); }
    else {
        v->dirty = 1; follow(v);
        if (a->a == PLX_POINTER_UP) { v->since_click = 0; v->tap_x = a->b; v->tap_y = a->c; if (keyboard_wanted(v) && on_field(v, a->b, a->c)) keyboard_show(v, 1); }
    }
    LEAVE(v);
}
void plx_pointer(plx_view *v, int type, int x, int y) {
    if (!v || v->in_script || type < PLX_POINTER_MOVE || type > PLX_POINTER_UP) return;
    call_args a = { .v = v, .a = type, .b = x, .c = y }; on_stack(v, do_pointer, &a); deliver(v);
}
static void do_scroll(void *p) {
    call_args *a = p; plx_view *v = a->v; ENTER(v);
    int sx, sy; page_scroll(v->pg, &sx, &sy); page_wheel(v->pg, a->a + sx, a->b + sy, a->c, a->d); v->dirty = 1; LEAVE(v);
}
void plx_scroll(plx_view *v, int x, int y, int dx, int dy) {
    if (!v || v->in_script) return;
    call_args a = { .v = v, .a = x, .b = y, .c = dx, .d = dy }; on_stack(v, do_scroll, &a); deliver(v);
}
static void do_key(void *p) {
    call_args *a = p; plx_view *v = a->v; ENTER(v);
    page_set_modifiers(v->pg, a->c); page_key(v->pg, a->a, a->b, a->c, a->d); v->dirty = 1; follow(v); LEAVE(v);
}
void plx_key(plx_view *v, int keycode, int character, int mods, int down) {
    if (!v || v->in_script) return;
    call_args a = { .v = v, .a = keycode, .b = character, .c = mods, .d = down }; on_stack(v, do_key, &a); deliver(v);
}
static void do_text(void *p) { call_args *a = p; plx_view *v = a->v; ENTER(v); type_text(v, a->s); LEAVE(v); }
void plx_text(plx_view *v, const char *utf8) {
    if (!v || !utf8 || v->in_script) return;
    call_args a = { .v = v, .s = utf8 }; on_stack(v, do_text, &a); deliver(v);
}
int plx_editing(plx_view *v) { return v ? page_editing(v->pg) : 0; }
int plx_over_link(const plx_view *v) { return v ? v->over_link : 0; }

static void do_eval(void *p) {
    call_args *a = p; plx_view *v = a->v; ENTER(v);
    a->result = page_eval(v->pg, a->s, a->out, a->a); v->dirty = 1; LEAVE(v);
}
int plx_eval(plx_view *v, const char *script, char *out, size_t cap) {
    if (out && cap) out[0] = 0;
    if (!v || !script || v->in_script) return 0;
    call_args a = { .v = v, .s = script, .out = out, .a = cap > INT32_MAX ? INT32_MAX : (int)cap }; on_stack(v, do_eval, &a); deliver(v); return a.result;
}

static void do_parallax(void *p) {
    call_args *a = p; plx_view *v = a->v; JS *J = v->J; ENTER(v); J->ops = 0;
    jv host, arg[2];
    if (get_bridge(J, &host)) {
        js_push(J, host); arg[0] = jv_fromstr(js_str_utf8(J, a->s, (uint32_t)strlen(a->s))); js_push(J, arg[0]); arg[1] = jv_bool(v->bridged);
        a->result = method(J, host, a->base, 2, arg); js_pop(J, 2); js_run_jobs(J);
    }
    J->exc = JV_UNDEF; v->dirty = 1; LEAVE(v);
}
static int to_page(plx_view *v, const char *method, const char *arg) {
    call_args a = { .v = v, .base = method, .s = arg }; on_stack(v, do_parallax, &a); return a.result;
}
int plx_post_message(plx_view *v, const char *json) {
    if (!v || !json || v->in_script || !v->J) return 0;
    int r = to_page(v, "_receive", json); deliver(v); return r;
}
int plx_bind(plx_view *v, const char *name, plx_function function, void *user) {
    if (!v || !name || !function) return 0;
    size_t n = strlen(name); if (!n || n >= NAME_MAX_LEN || (name[0] >= '0' && name[0] <= '9')) return 0;
    for (size_t i = 0; i < n; i++) { char c = name[i]; if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '$')) return 0; }
    binding *b = 0; for (int i = 0; i < v->nbinds; i++) if (!strcmp(v->binds[i].name, name)) b = &v->binds[i];
    if (!b) {
        binding *g = realloc(v->binds, sizeof *g * (size_t)(v->nbinds + 1)); if (!g) return 0;
        v->binds = g; b = &g[v->nbinds++]; memcpy(b->name, name, n + 1);
    }
    b->fn = function; b->user = user;
    if (v->bridged && !v->in_script) to_page(v, "_bind", name);
    return 1;
}

int plx_keyboard_visible(const plx_view *v) { return v ? v->kb : 0; }
int plx_block(plx_view *v, const char *pattern) {
    if (!v || !pattern || !*pattern) return 0;
    char **g = realloc(v->blocked, sizeof *g * (size_t)(v->nblocked + 1)); if (!g) return 0;
    v->blocked = g; g[v->nblocked] = strdup(pattern); if (!g[v->nblocked]) return 0;
    v->nblocked++; return 1;
}
static char *header_values(const char *source) {
    size_t cap = strlen(source) + 1, n = 0; char *out = malloc(cap); if (!out) return 0;
    for (const char *p = source; *p;) {
        size_t len = strcspn(p, "\r\n"); const char *at = 0;
        for (const char *q = p; q + 8 < p + len && !at; q++) if (!strncmp(q, "@match ", 7)) at = q + 7; else if (!strncmp(q, "@include ", 9)) at = q + 9;
        if (at) {
            while (*at == ' ' || *at == '\t') at++;
            size_t m = (size_t)(p + len - at); while (m && (at[m - 1] == ' ' || at[m - 1] == '\t')) m--;
            memcpy(out + n, at, m); n += m; out[n++] = '\n';
        }
        p += len; while (*p == '\r' || *p == '\n') p++;
    }
    out[n] = 0; return out;
}
int plx_add_user_script(plx_view *v, const char *source, const char *pattern, int run_at) {
    if (!v || !source || v->in_script) return 0;
    userscript *g = realloc(v->scripts, sizeof *g * (size_t)(v->nscripts + 1)); if (!g) return 0;
    v->scripts = g; userscript *s = &g[v->nscripts];
    s->source = strdup(source); s->match = pattern ? strdup(pattern) : header_values(source);
    s->at_start = run_at == PLX_DOCUMENT_START || (!pattern && strstr(source, "@run-at") && strstr(source, "document-start"));
    if (!s->source || !s->match) { free(s->source); free(s->match); return 0; }
    v->nscripts++; return 1;
}
int plx_audio(plx_view *v, int16_t *out, int frames) {
    if (!v || !out || frames <= 0 || v->in_script) return 0;
    return page_media_audio(v->pg, out, frames);
}
void plx_add_entropy(const void *data, size_t length) {
#ifdef GEKKO
    plat_wii_stir(data, length);
#else
    (void)data; (void)length;
#endif
}
void plx_to_yuyv(const uint32_t *pixels, int width, int height, uint32_t *out) {
    for (int y = 0; y < height; y++) for (int x = 0; x + 1 < width; x += 2) {
        uint32_t a = pixels[(size_t)y * width + x], b = pixels[(size_t)y * width + x + 1];
        int r1 = (a >> 16) & 255, g1 = (a >> 8) & 255, b1 = a & 255, r2 = (b >> 16) & 255, g2 = (b >> 8) & 255, b2 = b & 255;
        int y1 = (66 * r1 + 129 * g1 + 25 * b1 + 4224) >> 8, y2 = (66 * r2 + 129 * g2 + 25 * b2 + 4224) >> 8;
        int r = r1 + r2, g = g1 + g2, bl = b1 + b2;
        int u = (-38 * r - 74 * g + 112 * bl + 65792) >> 9, v = (112 * r - 94 * g - 18 * bl + 65792) >> 9;
        out[(size_t)y * (width / 2) + x / 2] = (uint32_t)y1 << 24 | (uint32_t)u << 16 | (uint32_t)y2 << 8 | (uint32_t)v;
    }
}

const plx_api *plx_get_api(void) {
    static const plx_api api = {
        PLX_API_VERSION, plx_create, plx_destroy, plx_load_html, plx_load_url, plx_reload, plx_go, plx_loading, plx_url, plx_title,
        plx_update, plx_pixels, plx_width, plx_height, plx_resize, plx_pointer, plx_scroll, plx_key, plx_text, plx_editing, plx_over_link,
        plx_eval, plx_bind, plx_post_message, plx_add_entropy, plx_to_yuyv, plx_keyboard_visible, plx_block, plx_add_user_script, plx_audio };
    return &api;
}

#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE 1
#include "../paint/font.h"
#include "../paint/canvas2d.h"
#include "../web/storage.h"
#include "../style/media.h"
#include "page.h"
#include "../codec/svg.h"
#include "../media/media.h"
#include "../media/mse.h"
#include "../codec/image.h"
#include "../net/http.h"
#include "../net/url.h"
#include "../net/cookie.h"
#include "../platform/tls.h"
#include "../parse/charset.h"
#include "../style/style.h"
#include "../layout/ldump.h"
#include "../web/jsdom.h"
#include "../platform/platform.h"
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <limits.h>
#include <setjmp.h>
#include "../core/oom.h"

int res_to_url(const char *in, char *out, int cap) {
    if (!strncasecmp(in, "http:", 5) || !strncasecmp(in, "https:", 6) || !strncasecmp(in, "file:", 5) || !strncasecmp(in, "data:", 5)) { snprintf(out, (size_t)cap, "%s", in); return 1; }
    char rp[PATH_MAX]; if (!realpath(in, rp)) snprintf(rp, sizeof rp, "%s", in);
    return snprintf(out, (size_t)cap, "file://%s", rp) < cap;
}
static int hexv(int c) { return isdigit(c) ? c - '0' : (tolower(c) - 'a' + 10); }
static uint8_t *pct_dec(const char *s, size_t n, uint32_t *len) {
    uint8_t *o = malloc(n + 1); size_t k = 0; if (!o) return 0;
    for (size_t i = 0; i < n; i++) { if (s[i] == '%' && i + 2 < n + 0 && isxdigit((unsigned char)s[i + 1]) && isxdigit((unsigned char)s[i + 2])) { o[k++] = (uint8_t)(hexv(s[i + 1]) * 16 + hexv(s[i + 2])); i += 2; } else o[k++] = (uint8_t)s[i]; }
    *len = (uint32_t)k; return o;
}
static uint8_t *b64_dec(const char *s, size_t n, uint32_t *len) {
    uint8_t *o = malloc(n * 3 / 4 + 4); size_t k = 0; uint32_t acc = 0; int bits = 0; if (!o) return 0;
    for (size_t i = 0; i < n; i++) { int c = (unsigned char)s[i], v; if (c >= 'A' && c <= 'Z') v = c - 'A'; else if (c >= 'a' && c <= 'z') v = c - 'a' + 26; else if (c >= '0' && c <= '9') v = c - '0' + 52; else if (c == '+' || c == '-') v = 62; else if (c == '/' || c == '_') v = 63; else continue; acc = acc << 6 | (uint32_t)v; bits += 6; if (bits >= 8) { bits -= 8; o[k++] = (uint8_t)(acc >> bits); } }
    *len = (uint32_t)k; return o;
}
static uint8_t *load_data(const char *u, uint32_t *len, char *ct, int ctc) {
    const char *comma = strchr(u + 5, ','); if (!comma) return 0; size_t mh = (size_t)(comma - (u + 5)); char meta[256]; snprintf(meta, sizeof meta, "%.*s", (int)(mh > 255 ? 255 : mh), u + 5);
    int b64 = 0; char *sc = strstr(meta, ";base64"); if (sc) { b64 = 1; *sc = 0; } snprintf(ct, (size_t)ctc, "%s", meta[0] ? meta : "text/plain");
    const char *d = comma + 1; uint32_t pl = 0; uint8_t *raw = pct_dec(d, strlen(d), &pl); if (!b64 || !raw) { *len = pl; return raw; }
    uint8_t *r = b64_dec((const char *)raw, pl, len); free(raw); return r;
}
static uint8_t *load_file(const char *u, uint32_t *len, char *ct, int ctc) {
    char path[PATH_MAX]; const char *p = u + 5; if (p[0] == '/' && p[1] == '/') p += 2; const char *q = strpbrk(p, "?#"); size_t pl = q ? (size_t)(q - p) : strlen(p); if (pl >= sizeof path) return 0;
    uint32_t dl; uint8_t *dec = pct_dec(p, pl, &dl); if (!dec) return 0; memcpy(path, dec, dl); path[dl] = 0; free(dec);
    FILE *f = fopen(path, "rb"); if (!f) return 0; fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET); if (n < 0 || n > 256L * 1024 * 1024) { fclose(f); return 0; }
    uint8_t *b = malloc((size_t)n + 1); if (!b) { fclose(f); return 0; } size_t r = fread(b, 1, (size_t)n, f); fclose(f); b[r] = 0; *len = (uint32_t)r;
    const char *ext = strrchr(path, '.'); const char *t = "application/octet-stream";
    if (ext) { if (!strcasecmp(ext, ".html") || !strcasecmp(ext, ".htm")) t = "text/html"; else if (!strcasecmp(ext, ".css")) t = "text/css"; else if (!strcasecmp(ext, ".js")) t = "text/javascript"; else if (!strcasecmp(ext, ".png")) t = "image/png"; else if (!strcasecmp(ext, ".gif")) t = "image/gif"; else if (!strcasecmp(ext, ".jpg") || !strcasecmp(ext, ".jpeg")) t = "image/jpeg"; else if (!strcasecmp(ext, ".txt")) t = "text/plain"; }
    snprintf(ct, (size_t)ctc, "%s", t); return b;
}
static PLAT_TL char g_load_error_tl[PLAT_TL_SLOTS][240];
#define g_load_error g_load_error_tl[plat_tl_slot()]
typedef struct { const char *method, *headers; int status; strbuf *resp_headers; } load_meta;
static PLAT_TL load_meta *g_meta_tl[PLAT_TL_SLOTS];
#define g_meta g_meta_tl[plat_tl_slot()]
const char *res_last_error(void) { return g_load_error; }
static uint64_t now_s(void) { return (uint64_t)(plat_wall_ms() / 1000.0); }
static int response_complete(const strbuf *in) {
    const char *s = strbuf_cstr(in), *e = strstr(s, "\r\n\r\n"); if (!e) return 0; uint32_t body = (uint32_t)(e + 4 - s); long long cl = -1; int chunked = 0;
    for (const char *h = strstr(s, "\r\n"); h && h < e; h = strstr(h + 2, "\r\n")) {
        const char *l = h + 2; if (!strncasecmp(l, "content-length:", 15)) cl = strtoll(l + 15, 0, 10); else if (!strncasecmp(l, "transfer-encoding:", 18)) { const char *end = strstr(l, "\r\n"), *c = strstr(l, "chunked"); chunked = c && end && c < end; }
    }
    if (chunked) return in->len >= body + 5 && !memcmp(s + in->len - 5, "0\r\n\r\n", 5) && (in->len == body + 5 || !memcmp(s + in->len - 7, "\r\n", 2));
    return cl >= 0 && (long long)(in->len - body) >= cl;
}
static const char *ua_override(void) { const char *e = getenv("USERAGENT_OVERRIDE"); return e && *e && !strpbrk(e, "\r\n") ? e : 0; }
static int decode_body(http_response *hr) {
    const char *ce = http_response_header(hr, "content-encoding"); if (!ce || !hr->body.len) return 1;
    int gz = strstr(ce, "gzip") != 0, df = !gz && strstr(ce, "deflate") != 0; if (!gz && !df) return 1;
    const uint8_t *s = hr->body.data; size_t n = hr->body.len, outn = 0; uint8_t *out = 0;
    if (gz) {
        if (n < 18 || s[0] != 0x1f || s[1] != 0x8b || s[2] != 8) return 0;
        size_t i = 10; int fl = s[3];
        if (fl & 4) i += 2 + (size_t)(s[10] | s[11] << 8);
        for (int k = 8; k <= 16; k <<= 1) if (fl & k) { while (i < n && s[i]) i++; i++; }
        if (fl & 2) i += 2;
        if (i < n) out = img_inflate(s + i, n - i, 0, 64u * 1024 * 1024, &outn);
    } else { out = img_inflate(s, n, 1, 64u * 1024 * 1024, &outn); if (!out) out = img_inflate(s, n, 0, 64u * 1024 * 1024, &outn); }
    if (!out) return 0;
    strbuf_truncate(&hr->body, 0); strbuf_append(&hr->body, out, (uint32_t)outn); free(out);
    return 1;
}
static uint8_t *load_once(const char *u, const char *post_type, const char *post, uint32_t postlen, uint32_t *len, char *ct, int ctc, char *fin, int finc, const char *ua, int depth, cookie_jar *jar, int want_errors, int *again);
static uint8_t *load_http(const char *u, const char *post_type, const char *post, uint32_t postlen, uint32_t *len, char *ct, int ctc, char *fin, int finc, const char *ua, int depth, cookie_jar *jar, int want_errors) {
    int safe = !post && (!g_meta || !strcmp(g_meta->method, "GET") || !strcmp(g_meta->method, "HEAD"));
    for (int attempt = 1;; attempt++) {
        int again = 0; uint8_t *r = load_once(u, post_type, post, postlen, len, ct, ctc, fin, finc, ua, depth, jar, want_errors, &again);
        if (r || !again || !safe || attempt >= 3) return r;
        plat_sleep_ms(250u * (unsigned)attempt);
    }
}
static uint8_t *load_once(const char *u, const char *post_type, const char *post, uint32_t postlen, uint32_t *len, char *ct, int ctc, char *fin, int finc, const char *ua, int depth, cookie_jar *jar, int want_errors, int *again) {
    if (depth > 8) { snprintf(g_load_error, sizeof g_load_error, "too many redirects"); return 0; }
    char raw[4096]; const char *w = strstr(u, "web.archive.org/web/"), *js = w ? strstr(w + 20, "js_/") : 0;
    if (js && js - (w + 20) == 14 && strlen(u) < sizeof raw) { snprintf(raw, sizeof raw, "%s", u); memcpy(raw + (js - u), "id_", 3); u = raw; }
    url pu; url_init(&pu); if (!url_parse(&pu, 0, u)) { url_free(&pu); return 0; }
    int https = !strncasecmp(u, "https:", 6);
    const char *host = strbuf_cstr(&pu.host); uint16_t port = pu.has_port ? pu.port : https ? 443 : 80; strbuf path; strbuf_init(&path, MEM_NET); strbuf_append_cstr(&path, pu.path.len ? strbuf_cstr(&pu.path) : "/");
    strbuf only_path; strbuf_init(&only_path, MEM_NET); strbuf_append_cstr(&only_path, strbuf_cstr(&path));
    if (pu.query.len) { strbuf_append_cstr(&path, "?"); strbuf_append_cstr(&path, strbuf_cstr(&pu.query)); }
    char hostport[300]; if (pu.has_port) snprintf(hostport, sizeof hostport, "%s:%u", host, (unsigned)pu.port); else snprintf(hostport, sizeof hostport, "%s", host);
    if (ua_override()) ua = ua_override();
    int netlog = getenv("PARALLAX_NETLOG") != 0; uint64_t t_start = netlog ? plat_now_ms() : 0, t_conn = 0;
    plat_socket *s = plat_socket_open(host, port); plat_tls *tls = 0; uint8_t *res = 0;
    if (!s) { snprintf(g_load_error, sizeof g_load_error, "no connection to %s", host); *again = 1; }
    else if (https && !(tls = plat_tls_open(s, host))) { snprintf(g_load_error, sizeof g_load_error, "%s: %s", host, plat_tls_error()); plat_socket_close(s); s = 0; *again = strcmp(plat_tls_error(), "invalid certificate") != 0; }
    if (s) {
        strbuf req; strbuf_init(&req, MEM_NET); strbuf_append_cstr(&req, g_meta ? g_meta->method : post ? "POST" : "GET"); strbuf_append_cstr(&req, " "); strbuf_append_cstr(&req, strbuf_cstr(&path)); strbuf_append_cstr(&req, " HTTP/1.1\r\nHost: "); strbuf_append_cstr(&req, hostport);
        strbuf_append_cstr(&req, "\r\nConnection: close\r\nAccept: */*\r\nAccept-Encoding: "); strbuf_append_cstr(&req, g_meta && g_meta->headers && !strncmp(g_meta->headers, "Range:", 6) ? "identity" : "gzip, deflate"); strbuf_append_cstr(&req, "\r\nUser-Agent: "); strbuf_append_cstr(&req, ua ? ua : "Parallax");
        if (jar) { strbuf c; strbuf_init(&c, MEM_NET); plat_lock(PLAT_LOCK_COOKIES); cookie_header(jar, host, strbuf_cstr(&only_path), https, 0, now_s(), &c); plat_unlock(PLAT_LOCK_COOKIES); if (c.len) { strbuf_append_cstr(&req, "\r\nCookie: "); strbuf_append_cstr(&req, strbuf_cstr(&c)); } strbuf_free(&c); }
        if (post) { char cl[96]; snprintf(cl, sizeof cl, "\r\nContent-Length: %u", (unsigned)postlen); strbuf_append_cstr(&req, "\r\nContent-Type: "); strbuf_append_cstr(&req, post_type ? post_type : "application/x-www-form-urlencoded"); strbuf_append_cstr(&req, cl); }
        if (g_meta && g_meta->headers && *g_meta->headers) { strbuf_append_cstr(&req, "\r\n"); strbuf_append(&req, g_meta->headers, (uint32_t)strlen(g_meta->headers) - 2); }
        strbuf_append_cstr(&req, "\r\n\r\n"); if (post) strbuf_append(&req, post, postlen);
        if (tls) plat_tls_write(tls, strbuf_cstr(&req), req.len);
        else for (uint32_t off = 0; off < req.len;) { int64_t w = plat_socket_write(s, strbuf_cstr(&req) + off, req.len - off); if (w <= 0) break; off += (uint32_t)w; }
        strbuf_free(&req);
        uint64_t t_first = 0; if (netlog) t_conn = plat_now_ms();
        strbuf in; strbuf_init(&in, MEM_NET); uint8_t buf[8192]; int64_t r; int guard = 0;
        while ((r = tls ? plat_tls_read(tls, buf, sizeof buf) : plat_socket_read(s, buf, sizeof buf)) != 0 && guard++ < 100000) { if (r < 0) break; if (netlog && !t_first) t_first = plat_now_ms(); if (in.len + (uint32_t)r > 64u * 1024 * 1024) break; strbuf_append(&in, buf, (uint32_t)r); if (response_complete(&in)) break; }
        plat_tls_close(tls); plat_socket_close(s);
        int broken = r < 0 && !response_complete(&in);
        if (netlog) fprintf(stderr, "[net] connect %u ms, request to first byte %u ms, rest %u ms, %u B  %s\n", (unsigned)(t_conn - t_start), (unsigned)(t_first ? t_first - t_conn : 0), (unsigned)(t_first ? plat_now_ms() - t_first : 0), (unsigned)in.len, u);
        http_response hr; http_response_init(&hr);
        if (!broken && http_response_parse(&hr, (const uint8_t *)strbuf_cstr(&in), in.len) && decode_body(&hr)) {
            if (jar) for (uint32_t i = 0; i < hr.headers.len; i++) { http_header *h = vec_at(&hr.headers, sizeof(http_header), i); if (!strcasecmp(strbuf_cstr(&h->name), "set-cookie")) { plat_lock(PLAT_LOCK_COOKIES); cookie_store(jar, strbuf_cstr(&h->value), host, strbuf_cstr(&only_path), https, 0, now_s()); plat_unlock(PLAT_LOCK_COOKIES); } }
            if (hr.status >= 300 && hr.status < 400 && hr.location.len) {
                int keep = hr.status == 307 || hr.status == 308;
                strbuf nu; strbuf_init(&nu, MEM_NET);
                if (url_resolve(u, strbuf_cstr(&hr.location), &nu) && (!strncasecmp(strbuf_cstr(&nu), "http:", 5) || !strncasecmp(strbuf_cstr(&nu), "https:", 6)))
                    res = load_http(strbuf_cstr(&nu), keep ? post_type : 0, keep ? post : 0, keep ? postlen : 0, len, ct, ctc, fin, finc, ua, depth + 1, jar, want_errors);
                strbuf_free(&nu);
            }
            else if (g_meta) {
                g_meta->status = hr.status;
                if (g_meta->resp_headers) for (uint32_t i = 0; i < hr.headers.len; i++) { http_header *h = vec_at(&hr.headers, sizeof(http_header), i); if (!strncasecmp(strbuf_cstr(&h->name), "set-cookie", 10)) continue; strbuf_append_cstr(g_meta->resp_headers, strbuf_cstr(&h->name)); strbuf_append_cstr(g_meta->resp_headers, ": "); strbuf_append_cstr(g_meta->resp_headers, strbuf_cstr(&h->value)); strbuf_append_cstr(g_meta->resp_headers, "\r\n"); }
                res = malloc(hr.body.len + 1); if (res) { memcpy(res, strbuf_cstr(&hr.body), hr.body.len); res[hr.body.len] = 0; *len = hr.body.len; snprintf(ct, (size_t)ctc, "%s", hr.content_type.len ? strbuf_cstr(&hr.content_type) : ""); if (fin) snprintf(fin, (size_t)finc, "%s", u); }
            }
            else if ((hr.status >= 200 && hr.status < 300) || (want_errors && hr.status >= 400 && hr.body.len && hr.content_type.len && strstr(strbuf_cstr(&hr.content_type), "html"))) {
                res = malloc(hr.body.len + 1); if (res) { memcpy(res, strbuf_cstr(&hr.body), hr.body.len); res[hr.body.len] = 0; *len = hr.body.len; snprintf(ct, (size_t)ctc, "%s", hr.content_type.len ? strbuf_cstr(&hr.content_type) : ""); if (fin) snprintf(fin, (size_t)finc, "%s", u); }
            }
            else snprintf(g_load_error, sizeof g_load_error, "HTTP-Status %u", (unsigned)hr.status);
        } else { snprintf(g_load_error, sizeof g_load_error, "%s from %s", broken ? "connection lost: incomplete response" : "no valid response", host); *again = 1; }
        http_response_free(&hr); strbuf_free(&in);
    }
    strbuf_free(&path); strbuf_free(&only_path); url_free(&pu); return res;
}
static int is_net(const char *u) { return !strncasecmp(u, "http:", 5) || !strncasecmp(u, "https:", 6); }
uint8_t *res_load(const char *u, uint32_t *len, char *ct, int ctc, char *fin, int finc, const char *ua) {
    *len = 0; ct[0] = 0; if (fin) snprintf(fin, (size_t)finc, "%s", u);
    if (!strncasecmp(u, "data:", 5)) return load_data(u, len, ct, ctc);
    if (!strncasecmp(u, "file:", 5)) return load_file(u, len, ct, ctc);
    if (is_net(u)) return load_http(u, 0, 0, 0, len, ct, ctc, fin, finc, ua, 0, 0, 0);
    return 0;
}

uint8_t *res_post(const char *u, const char *ctype, const char *body, uint32_t blen, uint32_t *len, char *ct, int ctc, char *fin, int finc, const char *ua) {
    *len = 0; ct[0] = 0; if (fin) snprintf(fin, (size_t)finc, "%s", u); return is_net(u) ? load_http(u, ctype, body, blen, len, ct, ctc, fin, finc, ua, 0, 0, 0) : 0;
}

typedef struct { char *url; uint8_t *raw; uint32_t rawn; image im; int ok; uint8_t *scaled; const uint8_t *scaled_of; int sw, sh; int svg; uint32_t pw, ph, used; } icache;
typedef struct { uint32_t node; uint64_t sig; image im; } svgcache;
typedef struct { char *url; uint8_t *data; uint32_t len; char ct[128]; } tcache;
typedef struct { double x, y, w, h; uint8_t set; } nrect;
#define MAX_FRAMES 32
#define MAX_FRAME_DEPTH 3
typedef struct { uint32_t node; page *pg; char *src; int x, y, w, h; } pframe;
struct page {
    page_opts o; dom_document d; cs_set s; layout L; int have_dom, have_s, have_L;
    char url[4096], base[4096]; icache *imgs; int nimg, capimg; svgcache *svgs; int nsvg, capsvg; size_t svg_bytes; char title[256]; int vw, vh;
    tcache *texts; int ntext, captext;
    unsigned geo_gen, geo_seen; int geo_sx, geo_sy;
    struct motion *mo; uint32_t nmo, mocap; unsigned mo_gen;
    int oomed; char charset[32]; jsctx *js; uint8_t television, font_wait, resized; int dirty; nrect *rects; uint32_t nrects; int rects_ok;
    struct jarbox *jb; strbuf cookie_text;
    char nav_url[4096], nav_ctype[96]; strbuf nav_body; int nav_pending, nav_post; char nav_target[64];
    uint32_t hover, active, down_on; double clock_ms; uint32_t img_clock; int repaint, scrolled; const uint32_t *view_px; int view_w, view_h, view_sx, view_sy;
    struct { uint32_t node; int taint; struct c2d *c; } *canvases; int ncanvas, capcanvas;
    struct elscroll { uint32_t node; int x, y; } *scrolls; int nscroll;
    struct pmedia { uint32_t node; char *src; uint8_t *data; media *m; struct mstream *st; double t, dur, fired_t; int w, h, playing, ended, muted, loop, has_audio, events, tried, fresh, external, stalled, ready_fired; double seek_req; double vol; } *media; int nmedia;
    int xhr_raw, mods, drag, sel_on; mse *mses[8]; uint32_t sel_a, sel_ao, sel_f, sel_fo, sel_frags, *sel_map, sel_nmap;
#define HIST_MAX 64
    char *hist[HIST_MAX]; int nhist, hpos, traversing;
    char *hstate[HIST_MAX]; uint32_t hdoc[HIST_MAX], doc_serial;
    struct origin_store { char *origin; web_storage area[2]; } *stores; int nstores; int scroll_to_frag;
    page *parent; int depth; pframe frames[MAX_FRAMES]; int nframes;
    uint32_t fnode;
    uint64_t busy_at; int js_stop;
    struct pmsg { char *json, *origin; uint32_t node; } *msgs; int nmsg;
    vec borders;
    struct flist *pre;
    struct navload *nav; int reflow; double reflow_at; unsigned reflow_cost; struct fetch *img_wait;
    uint32_t rs[32]; int nrs, rs_done;
    uint64_t sheet_sig, env_sig; uint64_t *sig_list; uint32_t sig_n; int css_wait; cs_set s2; int have_s2; uint32_t dframes[16][2]; int ndframes;    unsigned js_cost; int in_script; double held_ms; size_t idle_heap;       unsigned style_cost; uint64_t styled_at;
};
typedef struct jarbox { cookie_jar jar; int refs; } jarbox;
typedef struct fetch {
    char *url, *fin, *ua, *post_type, *post, *headers; uint32_t postlen; jarbox *jb; int status; long long total;
    uint8_t *data; uint32_t len; char ct[128], err[240];
    int done, refs; uint8_t used, seen, blocking, want_errors;
    uint8_t sizes;
    char *method, *rhdr;
    char *origin; uint8_t cred;
} fetch;
#define MAX_PREFETCH 512
typedef struct flist { int n; fetch *v[MAX_PREFETCH]; } flist;
typedef struct navload { fetch *doc; flist *pre; char *html; uint32_t hlen; char req[4096], fin[4096]; int phase, traversing, old_hpos; } navload;
static void jar_release(jarbox *j) { if (j && __atomic_sub_fetch(&j->refs, 1, __ATOMIC_ACQ_REL) == 0) { cookie_jar_free(&j->jar); free(j); } }
static void fetch_release(fetch *f) {
    if (!f || __atomic_sub_fetch(&f->refs, 1, __ATOMIC_ACQ_REL)) return;
    jar_release(f->jb); free(f->headers); free(f->url); free(f->fin); free(f->ua); free(f->post_type); free(f->post); free(f->data); free(f->method); free(f->rhdr); free(f->origin); free(f);
}
static void flist_free(flist *l) { if (!l) return; for (int i = 0; i < l->n; i++) fetch_release(l->v[i]); free(l); }
static void origin_of(const char *u, char *out, size_t cap) {
    if (!strncasecmp(u, "file:", 5) || !strstr(u, "://")) { snprintf(out, cap, "file:"); return; }
    const char *h = strstr(u, "://") + 3; size_t n = (size_t)(h - u) + strcspn(h, "/?#"); snprintf(out, cap, "%.*s", (int)n, u);
}
static int head_value(const char *h, const char *name, char *out, size_t cap) {
    size_t n = strlen(name);
    for (; h && *h; h = strstr(h, "\r\n"), h = h ? h + 2 : 0) if (!strncasecmp(h, name, n) && h[n] == ':') { const char *v = h + n + 1; while (*v == ' ') v++; snprintf(out, cap, "%.*s", (int)strcspn(v, "\r"), v); return 1; }
    return 0;
}
static int in_list(const char *list, const char *name, size_t n) {
    for (const char *p = list; *p;) { while (*p == ' ' || *p == ',') p++; size_t l = strcspn(p, ", "); if (l == n && !strncasecmp(p, name, n)) return 1; p += l; }
    return 0;
}
static int cors_granted(const char *rh, const char *origin, int cred) {
    char v[300], c[16]; if (!head_value(rh, "access-control-allow-origin", v, sizeof v)) return 0;
    if (!cred && !strcmp(v, "*")) return 1;
    return !strcmp(v, origin) && (!cred || (head_value(rh, "access-control-allow-credentials", c, sizeof c) && !strcmp(c, "true")));
}
static int simple_header(const char *h, size_t nl) {
    if ((nl == 6 && !strncasecmp(h, "accept", 6)) || (nl == 15 && !strncasecmp(h, "accept-language", 15)) || (nl == 16 && !strncasecmp(h, "content-language", 16))) return 1;
    if (nl == 12 && !strncasecmp(h, "content-type", 12)) { const char *v = h + nl + 1; while (*v == ' ') v++; return !strncasecmp(v, "application/x-www-form-urlencoded", 33) || !strncasecmp(v, "multipart/form-data", 19) || !strncasecmp(v, "text/plain", 10); }
    return 0;
}
static uint8_t *cors_load(const char *url, const char *origin, const char *method, const char *headers, const char *body, uint32_t blen, int cred, cookie_jar *jar, const char *ua, uint32_t *len, char *ct, int ctc, char *fin, int finc, int *status, strbuf *resp) {
    strbuf send, names, rh; strbuf_init(&send, MEM_NET); strbuf_init(&names, MEM_NET); strbuf_init(&rh, MEM_NET);
    char type[256] = ""; uint8_t *res = 0; load_meta *saved = g_meta;
    for (const char *h = headers; h && *h;) {
        const char *e = strstr(h, "\r\n"), *c = e ? memchr(h, ':', (size_t)(e - h)) : 0; if (!c) break;
        size_t nl = (size_t)(c - h);
        if (!simple_header(h, nl)) { if (names.len) strbuf_append_cstr(&names, ","); for (size_t i = 0; i < nl; i++) { char l = (char)tolower((unsigned char)h[i]); strbuf_append(&names, &l, 1); } }
        if (nl == 12 && !strncasecmp(h, "content-type", 12)) { const char *v = c + 1; while (*v == ' ') v++; snprintf(type, sizeof type, "%.*s", (int)(e - v), v); }
        else strbuf_append(&send, h, (uint32_t)(e + 2 - h));
        h = e + 2;
    }
    strbuf_append_cstr(&send, "Origin: "); strbuf_append_cstr(&send, origin); strbuf_append_cstr(&send, "\r\n");
    int simple_method = !strcmp(method, "GET") || !strcmp(method, "HEAD") || !strcmp(method, "POST");
    if (!simple_method || names.len) {
        strbuf pre; strbuf_init(&pre, MEM_NET); strbuf_append_cstr(&pre, "Origin: "); strbuf_append_cstr(&pre, origin); strbuf_append_cstr(&pre, "\r\nAccess-Control-Request-Method: "); strbuf_append_cstr(&pre, method);
        if (names.len) { strbuf_append_cstr(&pre, "\r\nAccess-Control-Request-Headers: "); strbuf_append_cstr(&pre, strbuf_cstr(&names)); }
        strbuf_append_cstr(&pre, "\r\n");
        load_meta m = { "OPTIONS", strbuf_cstr(&pre), 0, &rh }; g_meta = &m;
        char pct[128], pfin[4096]; uint32_t pn = 0; uint8_t *b = load_http(url, 0, 0, 0, &pn, pct, sizeof pct, pfin, sizeof pfin, ua, 0, 0, 0);
        g_meta = saved; strbuf_free(&pre);
        char allow[4096] = ""; int ok = b && m.status >= 200 && m.status < 300 && cors_granted(strbuf_cstr(&rh), origin, cred); free(b);
        if (ok && !simple_method) { head_value(strbuf_cstr(&rh), "access-control-allow-methods", allow, sizeof allow); ok = in_list(allow, method, strlen(method)) || (!cred && !strcmp(allow, "*")); }
        if (ok && names.len) {
            allow[0] = 0; head_value(strbuf_cstr(&rh), "access-control-allow-headers", allow, sizeof allow);
            for (const char *n = strbuf_cstr(&names); ok && *n;) { size_t l = strcspn(n, ","); ok = in_list(allow, n, l) || (!cred && !strcmp(allow, "*") && !(l == 13 && !strncmp(n, "authorization", 13))); n += l; if (*n) n++; }
        }
        if (!ok) goto done;
        strbuf_truncate(&rh, 0);
    }
    {
        load_meta m = { method, strbuf_cstr(&send), 0, &rh }; g_meta = &m;
        int has_body = !strcmp(method, "POST") || !strcmp(method, "PUT") || !strcmp(method, "PATCH");
        res = load_http(url, has_body ? (type[0] ? type : "text/plain;charset=UTF-8") : 0, has_body ? body : 0, has_body ? blen : 0, len, ct, ctc, fin, finc, ua, 0, cred ? jar : 0, 0);
        g_meta = saved; *status = m.status;
        if (res && !cors_granted(strbuf_cstr(&rh), origin, cred)) { free(res); res = 0; }
    }
    if (res && resp) {
        char expose[1024] = ""; head_value(strbuf_cstr(&rh), "access-control-expose-headers", expose, sizeof expose);
        for (const char *h = strbuf_cstr(&rh); h && *h;) {
            const char *e = strstr(h, "\r\n"), *c = e ? memchr(h, ':', (size_t)(e - h)) : 0; if (!c) break;
            static const char safe[] = "cache-control,content-language,content-length,content-type,expires,last-modified,pragma";
            if (in_list(safe, h, (size_t)(c - h)) || in_list(expose, h, (size_t)(c - h)) || (!cred && !strcmp(expose, "*"))) strbuf_append(resp, h, (uint32_t)(e + 2 - h));
            h = e + 2;
        }
    }
done:
    g_meta = saved; strbuf_free(&send); strbuf_free(&names); strbuf_free(&rh); return res;
}
static void fetch_run(void *ctx) {
    fetch *f = ctx; char fin[4096]; snprintf(fin, sizeof fin, "%s", f->url);
    if (__atomic_load_n(&f->refs, __ATOMIC_ACQUIRE) > 1) {
        g_load_error[0] = 0;
        if (f->origin) {
            strbuf resp; strbuf_init(&resp, MEM_NET);
            f->data = cors_load(f->url, f->origin, f->method, f->headers, f->post, f->postlen, f->cred, f->jb ? &f->jb->jar : 0, f->ua, &f->len, f->ct, sizeof f->ct, fin, sizeof fin, &f->status, &resp);
            if (resp.len) f->rhdr = strdup(strbuf_cstr(&resp));
            strbuf_free(&resp); plat_flag_set(&f->done); fetch_release(f); return;
        }
        strbuf rh; strbuf_init(&rh, MEM_NET); load_meta m = { f->method ? f->method : "GET", f->headers, 0, &rh }; if (f->headers) g_meta = &m;
        f->data = load_http(f->url, f->post_type, f->post, f->postlen, &f->len, f->ct, sizeof f->ct, fin, sizeof fin, f->ua, 0, f->jb ? &f->jb->jar : 0, f->want_errors);
        if (f->headers) { g_meta = 0; f->status = m.status; for (const char *h = strbuf_cstr(&rh); h && *h; h = strstr(h, "\r\n"), h = h ? h + 2 : 0) if (!strncasecmp(h, "content-range:", 14)) { const char *sl = strchr(h, '/'); if (sl) f->total = strtoll(sl + 1, 0, 10); } }
        if (f->method && rh.len) f->rhdr = strdup(strbuf_cstr(&rh));
        strbuf_free(&rh);
        if (!f->data) snprintf(f->err, sizeof f->err, "%s", g_load_error);
        else if (strcmp(fin, f->url)) f->fin = strdup(fin);
    }
    plat_flag_set(&f->done); fetch_release(f);
}
static fetch *fetch_start_h(const char *url, const char *ua, jarbox *jb, const char *post_type, const char *post, uint32_t postlen, int want_errors, const char *headers);
static fetch *fetch_start(const char *url, const char *ua, jarbox *jb, const char *post_type, const char *post, uint32_t postlen, int want_errors) { return fetch_start_h(url, ua, jb, post_type, post, postlen, want_errors, 0); }
static fetch *fetch_start_h(const char *url, const char *ua, jarbox *jb, const char *post_type, const char *post, uint32_t postlen, int want_errors, const char *headers) {
    fetch *f = calloc(1, sizeof *f); if (!f) return 0;
    f->url = strdup(url); f->ua = ua ? strdup(ua) : 0; f->headers = headers ? strdup(headers) : 0; f->want_errors = (uint8_t)want_errors;
    if (post) { f->post_type = post_type ? strdup(post_type) : 0; f->post = malloc(postlen + 1); if (f->post) { memcpy(f->post, post, postlen); f->post[postlen] = 0; f->postlen = postlen; } }
    if (jb) { __atomic_add_fetch(&jb->refs, 1, __ATOMIC_ACQ_REL); f->jb = jb; }
    f->refs = 2; if (!f->url) { f->refs = 1; fetch_release(f); return 0; }
    plat_async(fetch_run, f); return f;
}
static void frames_update(page *p);
static uint64_t g_input_ms;
static uint64_t g_hold_until;
static void input_seen(void) { g_input_ms = plat_now_ms(); }
static page *find_frame(page *p, const char *name);
static void scroll_fragment(page *p);
static void svg_cache_drop(page *p);
static void hist_add(page *p, const char *u, const char *state);
static int rel_is_stylesheet(const char *r) {
    int sheet = 0; while (*r) { while (isspace((unsigned char)*r)) r++; size_t n = 0; while (r[n] && !isspace((unsigned char)r[n])) n++;
        if (n == 10 && !strncasecmp(r, "stylesheet", n)) sheet = 1; if (n == 9 && !strncasecmp(r, "alternate", n)) return 0; r += n; }
    return sheet;
}
static char *abs_url(const page *p, const char *ref) {
    while (isspace((unsigned char)*ref)) ref++;
    strbuf o; strbuf_init(&o, MEM_NET); const char *src = ref;
    if (strncasecmp(ref, "data:", 5) && strncasecmp(ref, "blob:", 5) && strncasecmp(ref, "javascript:", 11) && strncasecmp(ref, "mailto:", 7) && url_resolve(p->base, ref, &o)) src = strbuf_cstr(&o);
    char *r = malloc(strlen(src) + 1); if (r) strcpy(r, src); strbuf_free(&o); return r;
}
static page *top_of(page *p) { while (p->parent) p = p->parent; return p; }
static int page_load_impl(page *p, const char *in);
static int page_load_poll_impl(page *p);
static int page_set_html_impl(page *p, const char *url, const char *html, uint32_t len);
static int page_layout_impl(page *p, int w, int h);
static int page_render_impl(page *p, canvas *cv, int sx, int sy);
static int page_render_view_impl(page *p, canvas *cv, int scroll_x, int scroll_y);
static void page_click_impl(page *p, int x, int y);
static void page_pointer_impl(page *p, int type, int x, int y);
static int page_key_impl(page *p, int keycode, int ch, int mods, int down);
static void page_wheel_impl(page *p, int x, int y, int dx, int dy);
static int page_tick_impl(page *p, double elapsed_ms);
static int page_eval_impl(page *p, const char *src, char *out, int cap);
static int page_follow_impl(page *p);
static int page_history_impl(page *p, int delta);
static int page_click_node_impl(page *p, uint32_t node);
static void page_sync_impl(page *p);
static void drop_doc(page *p);
static const char *agent(const page *p) {
    const char *set = p->o.user_agent;
    while (p->parent) p = p->parent;
    if (p->television && !(set && (strstr(set, "TV") || strstr(set, "Web0S") || strstr(set, "Cobalt")))) return "Mozilla/5.0 (SMART-TV; LINUX; Tizen 6.0) AppleWebKit/537.36 (KHTML, like Gecko) 76.0.3809.146/6.0 TV Safari/537.36";
    return set;
}
static jarbox *jarbox_of(page *p) { page *t = top_of(p); if (!t->jb) { t->jb = calloc(1, sizeof *t->jb); if (!t->jb) return 0; t->jb->refs = 1; cookie_jar_init(&t->jb->jar); strbuf_init(&t->cookie_text, MEM_NET); } return t->jb; }
static cookie_jar *jar_of(page *p) { jarbox *j = jarbox_of(p); return j ? &j->jar : 0; }
static const char *origin_url(const page *p) { while (p->parent && (!p->url[0] || !strncasecmp(p->url, "about:", 6))) p = p->parent; return p->url; }
static int url_allowed(const page *p, const char *abs_) { return !p->o.allow_url || !is_net(abs_) || p->o.allow_url(p->o.ui, abs_); }
static int may_load_from(const page *p, const char *from, const char *abs_, int active) {
    if (is_net(from) && !strncasecmp(abs_, "file:", 5)) return 0;
    if (active && !p->o.allow_mixed && !strncasecmp(from, "https:", 6) && !strncasecmp(abs_, "http:", 5)) return 0;
    return url_allowed(p, abs_);
}
static int may_load(const page *p, const char *abs_, int active) { return may_load_from(p, origin_url(p), abs_, active); }
static uint8_t *page_res(page *p, const char *abs_, int active, uint32_t *n, char *ct, int ctc, char *fin, int finc) {
    *n = 0; ct[0] = 0; if (!may_load(p, abs_, active)) return 0;
    for (int i = 0; p->pre && i < p->pre->n; i++) { fetch *f = p->pre->v[i]; if (f->used || strcmp(f->url, abs_)) continue;
        plat_flag_wait(&f->done); f->used = 1; uint8_t *d = f->data; f->data = 0; if (!d) return 0; *n = f->len; snprintf(ct, (size_t)ctc, "%s", f->ct); if (fin) snprintf(fin, (size_t)finc, "%s", f->fin ? f->fin : abs_); return d; }
    if (is_net(abs_)) { if (fin) snprintf(fin, (size_t)finc, "%s", abs_); return load_http(abs_, 0, 0, 0, n, ct, ctc, fin, finc, agent(p), 0, jar_of(p), 0); }
    return res_load(abs_, n, ct, ctc, fin, finc, agent(p));
}
static int timing(void) { static int on = -1; if (on < 0) on = getenv("PARALLAX_TIMING") != 0; return on; }
static void timed(const char *what, uint64_t *t) { if (!timing()) return; uint64_t n = plat_now_ms(); fprintf(stderr, "[time] %s %u ms\n", what, (unsigned)(n - *t)); *t = n; }
static image frame_of(const page *p, const image *im);
static int img_pixels(page *p, icache *c, int full) {
    if (c->svg) return c->im.px != 0; c->used = ++p->img_clock;
    if (c->im.px && !(full && c->pw != c->im.w)) return 1; if (!c->raw) return 0;
    if (c->im.px) { free(c->scaled); c->scaled = 0; c->scaled_of = 0; free(c->im.px); c->im.px = 0; }
    uint64_t t0 = timing() ? plat_now_ms() : 0; image r; int ok = img_decode_max(&r, c->raw, c->rawn, full ? 0 : p->o.img_max_px);
    if (timing()) fprintf(stderr, "[time] image %ux%u -> %ux%u %u ms %s\n", c->im.w, c->im.h, ok ? r.w : 0, ok ? r.h : 0, (unsigned)(plat_now_ms() - t0), c->url);
    if (!ok) { c->ok = 0; return 0; }
    uint32_t nw = c->im.w, nh = c->im.h; c->im = r; c->pw = r.w; c->ph = r.h; c->im.w = nw; c->im.h = nh;
    size_t budget = p->o.img_budget;
    while (budget) {
        size_t total = 0; icache *old = 0;
        for (int i = 0; i < p->nimg; i++) { icache *q = &p->imgs[i]; if (q->svg || !q->im.px) continue; total += (size_t)q->pw * q->ph * 4 * (q->im.nframes ? q->im.nframes : 1); if (q != c && (!old || q->used < old->used)) old = q; }
        if (total <= budget || !old) break;
        free(old->scaled); old->scaled = 0; old->scaled_of = 0; free(old->im.px); old->im.px = 0; free(old->im.delay_cs); old->im.delay_cs = 0;
    }
    return 1;
}
static image img_frame(const page *p, const icache *c) { image im = c->im; im.w = c->pw; im.h = c->ph; return frame_of(p, &im); }
static icache *img_get(page *p, const char *ref) {
    char *abs_ = abs_url(p, ref); if (!abs_) return 0;
    for (int i = 0; i < p->nimg; i++) if (!strcmp(p->imgs[i].url, abs_)) { free(abs_); return p->imgs[i].ok ? &p->imgs[i] : 0; }
    if (p->o.async && is_net(abs_) && may_load(p, abs_, 0)) {
        fetch *f = 0; for (int i = 0; p->pre && i < p->pre->n && !f; i++) if (!p->pre->v[i]->used && !strcmp(p->pre->v[i]->url, abs_)) f = p->pre->v[i];
        if (!f) {
            if (!p->pre) p->pre = calloc(1, sizeof *p->pre);
            if (p->pre && p->pre->n < MAX_PREFETCH && (f = fetch_start(abs_, agent(p), jarbox_of(p), 0, 0, 0, 0))) p->pre->v[p->pre->n++] = f;
        }
        if (!f || !plat_flag_get(&f->done)) { p->img_wait = f; free(abs_); return 0; }
    }
    if (p->nimg == p->capimg) { int nc = p->capimg ? p->capimg * 2 : 16; icache *q = realloc(p->imgs, (size_t)nc * sizeof *q); if (!q) return 0; p->imgs = q; p->capimg = nc; }
    icache *c = &p->imgs[p->nimg++]; memset(c, 0, sizeof *c); c->url = abs_;
    uint32_t n; char ct[128]; uint8_t *b = page_res(p, abs_, 0, &n, ct, sizeof ct, 0, 0);
    if (b) { if (img_size(b, n, &c->im.w, &c->im.h)) { c->raw = b; c->rawn = n; c->ok = 1; c->svg = img_sniff(b, n) == IMG_SVG; } else free(b); }
    return c->ok ? c : 0;
}
static void svg_css(void *ctx, uint32_t node, uint32_t *fill, uint32_t *stroke, uint8_t *set, int *hidden, uint32_t *color) {
    page *p = ctx; uint32_t id = p->have_s ? cs_node_style(&p->s, node) : 0; if (!id) return; const cstyle *c = cs_style(&p->s, id);
    *fill = c->fill; *stroke = c->stroke; *set = c->svg_set; *color = c->color; *hidden = c->display == D_NONE ? 2 : c->visibility != VIS_VISIBLE ? 1 : 0;
}
static uint64_t fnv_mem(uint64_t h, const void *v, size_t n) { const uint8_t *b = v; for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 1099511628211u; return h; }
static uint64_t svg_sig(page *p, uint32_t n, uint64_t h, int depth, int *budget) {
    dom_document *d = &p->d; if (--*budget < 0) return h;
    if (dom_node_kind(d, n) == DOM_ELEMENT) {
        const char *an, *av; for (uint32_t i = 0; dom_attr_at(d, n, i, &an, &av); i++) { h = fnv_mem(h, an, strlen(an)); h = fnv_mem(h, av, strlen(av)); }
        uint32_t id = p->have_s ? cs_node_style(&p->s, n) : 0; if (id) { const cstyle *c = cs_style(&p->s, id); uint32_t v[5] = { c->fill, c->stroke, c->color, c->svg_set, (uint32_t)(c->display | c->visibility << 8) }; h = fnv_mem(h, v, sizeof v); }
    }
    if (depth < 24) for (uint32_t k = dom_first_child(d, n); k; k = dom_next_sibling(d, k)) h = svg_sig(p, k, h, depth + 1, budget);
    return h;
}
static void svg_cache_drop(page *p) { for (int i = 0; i < p->nsvg; i++) img_free(&p->svgs[i].im); p->nsvg = 0; p->svg_bytes = 0; }
static const image *inline_svg(page *p, uint32_t node, int w, int h) {
    int budget = 3000; uint64_t sig = svg_sig(p, node, 1469598103934665603u ^ p->d.version, 0, &budget);
    svgcache *e = 0; for (int i = 0; i < p->nsvg; i++) if (p->svgs[i].node == node) { e = &p->svgs[i]; break; }
    if (e && e->sig == sig && (int)e->im.w == w && (int)e->im.h == h && e->im.px) return &e->im;
    if (p->svg_bytes > (24u << 20) || p->nsvg >= 512) { svg_cache_drop(p); e = 0; }
    if (!e) { if (p->nsvg == p->capsvg) { int nc = p->capsvg ? p->capsvg * 2 : 32; svgcache *q = realloc(p->svgs, (size_t)nc * sizeof *q); if (!q) return 0; p->svgs = q; p->capsvg = nc; } e = &p->svgs[p->nsvg++]; memset(e, 0, sizeof *e); e->node = node; }
    else { p->svg_bytes -= (size_t)e->im.w * e->im.h * 4; img_free(&e->im); }
    svg_env env = { p, svg_css, 0xff000000u }; uint32_t id = p->have_s ? cs_node_style(&p->s, node) : 0; if (id) env.color = cs_style(&p->s, id)->color;
    if (!svg_render(&p->d, node, w, h, &env, &e->im)) { memset(&e->im, 0, sizeof e->im); return 0; }
    e->sig = sig; p->svg_bytes += (size_t)e->im.w * e->im.h * 4; return &e->im;
}
#define CANVAS_MAX 256
static void canvas_dims(page *p, uint32_t node, int *w, int *h) {
    const char *wa = dom_get_attribute(&p->d, node, "width"), *ha = dom_get_attribute(&p->d, node, "height");
    *w = wa && atoi(wa) >= 0 && *wa ? atoi(wa) : 300; *h = ha && atoi(ha) >= 0 && *ha ? atoi(ha) : 150;
    if (*w > 16384) *w = 16384; if (*h > 16384) *h = 16384;
}
static int canvas_slot(const page *p, uint32_t node) { for (int i = 0; i < p->ncanvas; i++) if (p->canvases[i].node == node) return i; return -1; }
struct c2d *page_canvas(page *p, uint32_t node, int create) {
    int i = canvas_slot(p, node), w, h;
    if (i < 0 && !create) return 0;
    canvas_dims(p, node, &w, &h);
    if (i < 0) {
        if (p->ncanvas >= CANVAS_MAX) return 0;
        if (p->ncanvas == p->capcanvas) { int nc = p->capcanvas ? p->capcanvas * 2 : 8; void *q = realloc(p->canvases, (size_t)nc * sizeof *p->canvases); if (!q) return 0; p->canvases = q; p->capcanvas = nc; }
        c2d *c = c2d_new(w, h); if (!c) return 0;
        i = p->ncanvas++; p->canvases[i].node = node; p->canvases[i].taint = 0; p->canvases[i].c = c;
    } else {
        c2d *c = p->canvases[i].c;
        if ((c2d_width(c) != w || c2d_height(c) != h) && (uint64_t)w * h <= (1u << 23)) c2d_resize(c, w, h);
    }
    return p->canvases[i].c;
}
void page_canvas_reset(page *p, uint32_t node) {
    int i = canvas_slot(p, node); if (i < 0) return;
    int w, h; canvas_dims(p, node, &w, &h); c2d_resize(p->canvases[i].c, w, h); p->canvases[i].taint = 0;
}
void page_canvas_taint(page *p, uint32_t node) { int i = canvas_slot(p, node); if (i >= 0) p->canvases[i].taint = 1; }
int page_canvas_tainted(page *p, uint32_t node) { int i = canvas_slot(p, node); return i >= 0 && p->canvases[i].taint; }
void page_mark_paint(page *p) { p->repaint = 1; }
static image frame_of(const page *p, const image *im);
static int same_origin(const char *a, const char *b);
void page_canvas_source(page *p, uint32_t node, image *im, int *taint) {
    memset(im, 0, sizeof *im); *taint = 0;
    if (dom_node_kind(&p->d, node) != DOM_ELEMENT) return;
    const char *nm = dom_node_name(&p->d, node);
    if (!strcmp(nm, "canvas")) {
        c2d *c = page_canvas(p, node, 1); if (!c || !c2d_width(c) || !c2d_height(c)) return;
        im->px = c2d_pixels(c); im->w = (uint32_t)c2d_width(c); im->h = (uint32_t)c2d_height(c); im->nframes = 1; *taint = page_canvas_tainted(p, node); return;
    }
    if (strcmp(nm, "img") && strcmp(nm, "image")) return;
    const char *src = dom_get_attribute(&p->d, node, "src"); if (!src) src = dom_get_attribute(&p->d, node, "href"); if (!src || !*src || !p->o.images) return;
    icache *ic = img_get(p, src); if (!ic) return;
    if (ic->svg) {
        if (!ic->im.px) { image r; if (!ic->im.w || !ic->im.h || !svg_file_render(ic->raw, ic->rawn, (int)ic->im.w, (int)ic->im.h, &r)) return; ic->im.px = r.px; ic->pw = r.w; ic->ph = r.h; }
        *im = ic->im; im->w = ic->pw; im->h = ic->ph;
    } else { if (!img_pixels(p, ic, 1)) return; *im = img_frame(p, ic); }
    im->nframes = 1;
    char *abs_ = abs_url(p, src); *taint = !abs_ || (!p->o.no_cors && strncasecmp(abs_, "data:", 5) && !same_origin(origin_url(p), abs_)); free(abs_);
}
static int cb_image_size(void *ctx, uint32_t node, const char *url, int *w, int *h) {
    page *p = ctx; if (!p->o.images) return 0;
    if (node && !strcmp(url, "x-svg:")) return svg_intrinsic(&p->d, node, w, h); p->img_wait = 0; icache *c = img_get(p, url);
    if (!c) {
        if (node && p->img_wait && p->have_s) { uint32_t id = cs_node_style(&p->s, node); const cstyle *s = id ? cs_style(&p->s, id) : 0; if (!s || s->width.t != LT_PX || s->height.t != LT_PX) p->img_wait->sizes = 1; }
        return 0;
    }
    *w = (int)c->im.w; *h = (int)c->im.h; return 1;
}
static int cb_image_dims(void *ctx, const char *url, int *w, int *h) { return cb_image_size(ctx, 0, url, w, h); }
static inline uint32_t blend(uint32_t dst, uint32_t r, uint32_t g, uint32_t b, uint32_t a) {
    if (a == 255) return 0xff000000u | r << 16 | g << 8 | b; if (!a) return dst;
    uint32_t dr = dst >> 16 & 255, dg = dst >> 8 & 255, db = dst & 255;
    return 0xff000000u | ((r * a + dr * (255 - a) + 127) / 255) << 16 | ((g * a + dg * (255 - a) + 127) / 255) << 8 | ((b * a + db * (255 - a) + 127) / 255);
}
static int draw_scaled(canvas *cv, const image *im, int dx, int dy, int dw, int dh, const int clip[4]) {
    if (dw <= 0 || dh <= 0) return 1; const uint8_t *src = im->px; int sw = (int)im->w, sh = (int)im->h;
    int x0 = dx < clip[0] ? clip[0] : dx, y0 = dy < clip[1] ? clip[1] : dy, x1 = dx + dw > clip[2] ? clip[2] : dx + dw, y1 = dy + dh > clip[3] ? clip[3] : dy + dh;
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > cv->w) x1 = cv->w; if (y1 > cv->h) y1 = cv->h;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            uint32_t r, g, b, a;
            if (dw == sw && dh == sh) {
                const uint8_t *s = src + ((size_t)(y - dy) * sw + (x0 - dx)) * 4; uint32_t *d = &cv->px[(size_t)y * cv->w + x0];
                for (; x < x1; x++, s += 4, d++) if (s[3] == 255) *d = 0xff000000u | (uint32_t)s[0] << 16 | (uint32_t)s[1] << 8 | s[2]; else if (s[3]) *d = blend(*d, s[0], s[1], s[2], s[3]);
                break; }
            if (0) { const uint8_t *s = src + ((size_t)(y - dy) * sw + (x - dx)) * 4; r = s[0]; g = s[1]; b = s[2]; a = s[3]; }
            else if (dw >= sw && dh >= sh) { int sx = (int)(((int64_t)(x - dx) * 2 + 1) * sw / (2 * dw)), sy = (int)(((int64_t)(y - dy) * 2 + 1) * sh / (2 * dh)); const uint8_t *s = src + ((size_t)sy * sw + sx) * 4; r = s[0]; g = s[1]; b = s[2]; a = s[3]; }
            else {
                int sx0 = (int)((int64_t)(x - dx) * sw / dw), sx1 = (int)(((int64_t)(x - dx + 1) * sw + dw - 1) / dw), sy0 = (int)((int64_t)(y - dy) * sh / dh), sy1 = (int)(((int64_t)(y - dy + 1) * sh + dh - 1) / dh);
                if (sx1 <= sx0) sx1 = sx0 + 1; if (sy1 <= sy0) sy1 = sy0 + 1; if (sx1 > sw) sx1 = sw; if (sy1 > sh) sy1 = sh;
                uint64_t ar = 0, ag = 0, ab = 0, aa = 0, n = 0;
                for (int yy = sy0; yy < sy1; yy++) for (int xx = sx0; xx < sx1; xx++) { const uint8_t *s = src + ((size_t)yy * sw + xx) * 4; ar += (uint64_t)s[0] * s[3]; ag += (uint64_t)s[1] * s[3]; ab += (uint64_t)s[2] * s[3]; aa += s[3]; n++; }
                if (!n || !aa) continue; r = (uint32_t)(ar / aa); g = (uint32_t)(ag / aa); b = (uint32_t)(ab / aa); a = (uint32_t)(aa / n);
            }
            uint32_t *d = &cv->px[(size_t)y * cv->w + x]; if (a >= 255) *d = 0xff000000u | r << 16 | g << 8 | b; else if (a) *d = blend(*d, r, g, b, a);
        }
    }
    return 1;
}
static const uint8_t *scaled_pixels(icache *c, const image *f, int dw, int dh) {
    if (c->scaled && c->scaled_of == f->px && c->sw == dw && c->sh == dh) return c->scaled;
    if (dw <= 0 || dh <= 0 || (int64_t)dw * dh > 2 * 1024 * 1024) return 0;
    uint8_t *o = malloc((size_t)dw * dh * 4); if (!o) return 0; int sw = (int)f->w, sh = (int)f->h;
    for (int y = 0; y < dh; y++) for (int x = 0; x < dw; x++) {
        int sx0 = (int)((int64_t)x * sw / dw), sx1 = (int)(((int64_t)(x + 1) * sw + dw - 1) / dw), sy0 = (int)((int64_t)y * sh / dh), sy1 = (int)(((int64_t)(y + 1) * sh + dh - 1) / dh);
        if (sx1 <= sx0) sx1 = sx0 + 1; if (sy1 <= sy0) sy1 = sy0 + 1; if (sx1 > sw) sx1 = sw; if (sy1 > sh) sy1 = sh;
        uint64_t ar = 0, ag = 0, ab = 0, aa = 0, n = 0;
        for (int yy = sy0; yy < sy1; yy++) for (int xx = sx0; xx < sx1; xx++) { const uint8_t *s = f->px + ((size_t)yy * sw + xx) * 4; ar += (uint64_t)s[0] * s[3]; ag += (uint64_t)s[1] * s[3]; ab += (uint64_t)s[2] * s[3]; aa += s[3]; n++; }
        uint8_t *q = o + ((size_t)y * dw + x) * 4; if (aa) { q[0] = (uint8_t)(ar / aa); q[1] = (uint8_t)(ag / aa); q[2] = (uint8_t)(ab / aa); q[3] = (uint8_t)(aa / n); } else { q[0] = q[1] = q[2] = q[3] = 0; }
    }
    free(c->scaled); c->scaled = o; c->scaled_of = f->px; c->sw = dw; c->sh = dh; return o;
}
static uint32_t anim_frame(const image *im, double t_ms, double *next_ms) {
    if (next_ms) *next_ms = -1; if (im->nframes < 2 || !im->delay_cs) return 0;
    double total = 0; for (uint32_t i = 0; i < im->nframes; i++) total += (im->delay_cs[i] < 2 ? 10 : im->delay_cs[i]) * 10.0;
    if (im->loop > 0 && t_ms >= total * im->loop) return im->nframes - 1;
    double r = t_ms - total * (double)(uint64_t)(t_ms / total);
    for (uint32_t i = 0; i < im->nframes; i++) { double d = (im->delay_cs[i] < 2 ? 10 : im->delay_cs[i]) * 10.0; if (r < d) { if (next_ms) *next_ms = d - r; return i; } r -= d; }
    return 0;
}
static image frame_of(const page *p, const image *im) { image f = *im; f.px = im->px + (size_t)anim_frame(im, p->clock_ms, 0) * im->w * im->h * 4; f.nframes = 1; return f; }
static int cb_draw_image(void *ctx, uint32_t node, const char *url, canvas *cv, int dx, int dy, int dw, int dh, int clip[4]) {
    page *p = ctx; if (!p->o.images) return 0; int off = dx >= clip[2] || dy >= clip[3] || dx + dw <= clip[0] || dy + dh <= clip[1] || dx >= cv->w || dy >= cv->h || dx + dw <= 0 || dy + dh <= 0;
    if (node && url && !strcmp(url, "x-canvas:")) {
        int i = canvas_slot(p, node); if (i < 0 || off || dw <= 0 || dh <= 0) return 1;
        c2d *c = page_canvas(p, node, 0); image im; memset(&im, 0, sizeof im); im.px = c2d_pixels(c); im.w = (uint32_t)c2d_width(c); im.h = (uint32_t)c2d_height(c);
        return im.w && im.h ? draw_scaled(cv, &im, dx, dy, dw, dh, clip) : 1;
    }
    if (node && url && !strcmp(url, "x-svg:")) { if (off || dw <= 0 || dh <= 0) return 1; const image *im = inline_svg(p, node, dw, dh); return im ? draw_scaled(cv, im, dx, dy, dw, dh, clip) : 1; }
    icache *c = img_get(p, url); if (!c) return 0;
    if (c->svg) {
        if (off || dw <= 0 || dh <= 0) return 1;
        if (!c->im.px || (int)c->pw != dw || (int)c->ph != dh) { image r; if (!svg_file_render(c->raw, c->rawn, dw, dh, &r)) return 0; free(c->im.px); c->im.px = r.px; c->pw = r.w; c->ph = r.h; c->im.nframes = 1; }
        image f = c->im; f.w = c->pw; f.h = c->ph; return draw_scaled(cv, &f, dx, dy, dw, dh, clip);
    }
    if (dx >= clip[2] || dy >= clip[3] || dx + dw <= clip[0] || dy + dh <= clip[1] || dx >= cv->w || dy >= cv->h || dx + dw <= 0 || dy + dh <= 0) return 1;
    if (!img_pixels(p, c, 0)) return 0;
    image f = img_frame(p, c);
    if (dw > 0 && dh > 0 && (dw < (int)f.w || dh < (int)f.h)) { const uint8_t *s = scaled_pixels(c, &f, dw, dh); if (s) { f.px = (uint8_t *)s; f.w = (uint32_t)dw; f.h = (uint32_t)dh; } }
    return draw_scaled(cv, &f, dx, dy, dw, dh, clip);
}
static int cb_draw_region(void *ctx, const char *url, canvas *cv, int dx, int dy, int clip[4]) {
    page *p = ctx; if (!p->o.images) return 0; icache *c = img_get(p, url); if (c && c->svg) return cb_draw_image(ctx, 0, url, cv, dx, dy, (int)c->im.w, (int)c->im.h, clip); if (!c || !img_pixels(p, c, 0)) return 0; image f = img_frame(p, c); return draw_scaled(cv, &f, dx, dy, (int)c->im.w, (int)c->im.h, clip);
}

static const tcache *text_get(page *p, const char *abs_) {
    for (int i = 0; i < p->ntext; i++) if (!strcmp(p->texts[i].url, abs_)) return &p->texts[i];
    if (p->ntext == p->captext) { int nc = p->captext ? p->captext * 2 : 8; tcache *q = realloc(p->texts, (size_t)nc * sizeof *q); if (!q) return 0; p->texts = q; p->captext = nc; }
    tcache *c = &p->texts[p->ntext]; memset(c, 0, sizeof *c); c->url = malloc(strlen(abs_) + 1); if (!c->url) return 0; strcpy(c->url, abs_); p->ntext++;
    c->data = page_res(p, abs_, 1, &c->len, c->ct, sizeof c->ct, 0, 0); return c;
}
static int cb_can_load(void *ctx, const char *url) {
    page *p = ctx; char *a = abs_url(p, url); if (!a) return 0;
    const tcache *t = text_get(p, a); free(a); return t && t->data;
}
typedef struct { page *p; int depth; int seen, skip; } SCtx;
static uint32_t media_of(const page *p, const char *m) {
    if (!m || !*m) return MEDIA_ALL; return cs_media_matches(m, p->vw > 0 ? (int)(p->vw / cs_zoom + 0.5f) : 800, p->vh > 0 ? (int)(p->vh / cs_zoom + 0.5f) : 600) ? MEDIA_ALL : MEDIA_PRINT;
}
static void css_rebase(const char *css, size_t n, const char *base, strbuf *out) {
    size_t i = 0, copied = 0; int after_import = 0;
    while (i < n) {
        if (!after_import) { while (i < n && !(css[i] == '/' || css[i] == 'u' || css[i] == 'U' || css[i] == '"' || css[i] == '\'' || css[i] == '@')) i++; if (i >= n) break; }
        char c = css[i];
        if (c == '/' && i + 1 < n && css[i + 1] == '*') { size_t j = i + 2; while (j + 1 < n && !(css[j] == '*' && css[j + 1] == '/')) j++; i = j + 2; continue; }
        size_t s0 = 0, s1 = 0, end = 0;
        if ((c == 'u' || c == 'U') && i + 4 <= n && !strncasecmp(css + i, "url(", 4) && (!i || !(isalnum((unsigned char)css[i - 1]) || css[i - 1] == '-'))) {
            size_t j = i + 4; while (j < n && isspace((unsigned char)css[j])) j++; char q = j < n && (css[j] == '"' || css[j] == '\'') ? css[j++] : 0;
            s0 = j; while (j < n && (q ? css[j] != q : css[j] != ')' && !isspace((unsigned char)css[j]))) { if (css[j] == '\\') j++; j++; }
            s1 = j < n ? j : n; if (q && j < n) j++; while (j < n && css[j] != ')') j++; end = j < n ? j + 1 : n;
        } else if (c == '"' || c == '\'') {
            size_t j = i + 1; while (j < n && css[j] != c && css[j] != '\n') { if (css[j] == '\\') j++; j++; } if (j > n) j = n;
            if (!after_import) { i = j < n ? j + 1 : n; continue; }
            s0 = i + 1; s1 = j; end = j < n ? j + 1 : n;
        } else { if (c == '@' && i + 7 <= n && !strncasecmp(css + i, "@import", 7)) { after_import = 1; i += 7; continue; } if (!isspace((unsigned char)c)) after_import = 0; i++; continue; }
        after_import = 0;
        size_t len = s1 - s0;
        if (len && strncasecmp(css + s0, "data:", 5) && !memchr(css + s0, '\\', len)) {
            char *ref = malloc(len + 1); if (ref) { memcpy(ref, css + s0, len); ref[len] = 0; strbuf u; strbuf_init(&u, MEM_NET);
                if (url_resolve(base, ref, &u) && !strchr(strbuf_cstr(&u), '"')) { strbuf_append(out, css + copied, (uint32_t)(i - copied)); strbuf_append_cstr(out, "url(\""); strbuf_append(out, strbuf_cstr(&u), u.len); strbuf_append_cstr(out, "\")"); copied = end; }
                strbuf_free(&u); free(ref); }
        }
        i = end > i ? end : i + 1;
    }
    if (copied < n) strbuf_append(out, css + copied, (uint32_t)(n - copied));
}
static int css_import(void *ctx, const char *ref, uint32_t media) {
    SCtx *c = ctx; page *p = c->p; if (c->depth > 6) return 0;
    char *abs_ = abs_url(p, ref); if (!abs_) return 0;
    uint32_t n; const tcache *tc = text_get(p, abs_); if (!tc || !tc->data) { free(abs_); return 0; } const uint8_t *b = tc->data; n = tc->len;
    strbuf u; strbuf_init(&u, MEM_STYLE); char cs[32]; charset_decode_page(b, n, 0, &u, cs);
    strbuf rb; strbuf_init(&rb, MEM_STYLE); css_rebase(strbuf_cstr(&u), u.len, abs_, &rb); free(abs_); strbuf_free(&u); u = rb;
    SCtx sub = { p, c->depth + 1 }; cs_parse(&p->s, strbuf_cstr(&u), u.len, ORIGIN_AUTHOR, media, css_import, &sub, c->depth + 1); strbuf_free(&u); return 1;
}
static void collect(page *p, uint32_t n, SCtx *sc) {
    dom_document *d = &p->d;
    for (uint32_t k = dom_first_child(d, n); k; k = dom_next_sibling(d, k)) {
        if (dom_node_kind(d, k) == DOM_ELEMENT) {
            uint32_t t = dom_node_atom(d, k);
            if (t == T_style) {
                const char *ty = dom_attr_a(d, k, dom_a_atom[A_type]); int skipped = sc->depth == 0 && sc->seen++ < sc->skip;
                if (!skipped && (!ty || !*ty || !strcasecmp(ty, "text/css"))) { strbuf css; strbuf_init(&css, MEM_STYLE); for (uint32_t tx = dom_first_child(d, k); tx; tx = dom_next_sibling(d, tx)) if (dom_node_kind(d, tx) == DOM_TEXT) strbuf_append_cstr(&css, dom_node_text(d, tx));
                    cs_parse(&p->s, strbuf_cstr(&css), css.len, ORIGIN_AUTHOR, media_of(p, dom_attr_a(d, k, dom_a_atom[A_media])), css_import, sc, 0); strbuf_free(&css); }
            } else if (t == T_link) {
                const char *rel = dom_attr_a(d, k, dom_a_atom[A_rel]), *href = dom_attr_a(d, k, dom_a_atom[A_href]), *ty = dom_attr_a(d, k, dom_a_atom[A_type]);
                int skipped = rel && href && rel_is_stylesheet(rel) && sc->depth == 0 && sc->seen++ < sc->skip;
                if (!skipped && rel && href && rel_is_stylesheet(rel) && (!ty || !*ty || !strcasecmp(ty, "text/css"))) { if (!page_res_ready(p, href)) p->css_wait = 1; else css_import(sc, href, media_of(p, dom_attr_a(d, k, dom_a_atom[A_media]))); }
            }
        }
        collect(p, k, sc);
    }
}
static void find_base_title(page *p, uint32_t n) {
    dom_document *d = &p->d;
    for (uint32_t k = dom_first_child(d, n); k; k = dom_next_sibling(d, k)) {
        if (dom_node_kind(d, k) == DOM_ELEMENT) {
            uint32_t t = dom_node_atom(d, k);
            if (t == T_base) { const char *h = dom_attr_a(d, k, dom_a_atom[A_href]); if (h) { strbuf o; strbuf_init(&o, MEM_NET); if (url_resolve(p->url, h, &o)) snprintf(p->base, sizeof p->base, "%s", strbuf_cstr(&o)); strbuf_free(&o); } }
            else if (t == T_title && !p->title[0]) { uint32_t tx = dom_first_child(d, k); if (tx && dom_node_kind(d, tx) == DOM_TEXT) snprintf(p->title, sizeof p->title, "%s", dom_node_text(d, tx)); }
        }
        find_base_title(p, k);
    }
}

page *page_open(const page_opts *o) {
    page *p = calloc(1, sizeof *p); if (!p) return 0; if (o) p->o = *o; else p->o.images = 1;
    const char *low = getenv("PARALLAX_LOWMEM"); if (low && *low && strcmp(low, "0") && !p->o.img_max_px) { p->o.img_max_px = 640 * 480; p->o.img_budget = 8u << 20; }
    if (!p->o.img_max_px) p->o.img_max_px = 8u << 20; if (!p->o.img_budget) p->o.img_budget = (size_t)256 << 20;
    p->vw = 800; p->vh = 600; strcpy(p->charset, "UTF-8"); strbuf_init(&p->nav_body, MEM_NET); vec_init(&p->borders, MEM_PAINT); return p;
}
static void drop_frames(page *p) {
    for (int i = 0; i < p->nframes; i++) { page_close(p->frames[i].pg); free(p->frames[i].src); } p->nframes = 0; p->borders.len = 0;
}
static void media_drop(page *p);
static const char *origin_url(const page *p);
static void origin_of(const char *u, char *out, size_t cap);
static void msgs_drop(page *p) { for (int i = 0; i < p->nmsg; i++) { free(p->msgs[i].json); free(p->msgs[i].origin); } free(p->msgs); p->msgs = 0; p->nmsg = 0; }
static void msg_add(page *to, const char *json, const char *origin, uint32_t node) {
    struct pmsg *m = to->nmsg < 256 ? realloc(to->msgs, sizeof *m * (size_t)(to->nmsg + 1)) : 0; if (!m) return; to->msgs = m; m += to->nmsg;
    m->json = json ? strdup(json) : 0; m->origin = strdup(origin); m->node = node; if (m->origin && (!json || m->json)) to->nmsg++; else { free(m->json); free(m->origin); }
}
void page_post(page *from, int where, uint32_t node, const char *json, const char *target_origin) {
    page *to = 0; if (where == 0) to = from->parent; else if (where == 1) { to = from; while (to->parent) to = to->parent; } else for (int i = 0; i < from->nframes; i++) if (from->frames[i].node == node) to = from->frames[i].pg;
    if (!to || to == from) return;
    char src[4096], dst[4096], want[4096]; page_origin(from, src, sizeof src); page_origin(to, dst, sizeof dst);
    if (strcmp(target_origin, "*")) { if (!strcmp(target_origin, "/")) snprintf(want, sizeof want, "%s", src); else origin_of(target_origin, want, sizeof want); if (strcasecmp(want, dst)) return; }
    uint32_t sender = 0; if (from->parent == to) sender = from->fnode; else if (to->parent != from) { page *c = from; while (c->parent && c->parent != to) c = c->parent; sender = c->fnode; }
    msg_add(to, json, src, sender);
}
static void msgs_deliver(page *p) {
    if (!p->nmsg || !p->js || p->nav) return;
    struct pmsg *m = p->msgs; int n = p->nmsg; p->msgs = 0; p->nmsg = 0;
    for (int i = 0; i < n; i++) { if (p->js) jsx_message(p->js, m[i].json, m[i].origin, m[i].node); free(m[i].json); free(m[i].origin); }
    free(m);
}
static int connected(const dom_document *d, uint32_t n) {
    for (int i = 0; n && i < 1024; i++) { if (n == dom_document_node(d)) return 1; uint32_t up = dom_parent(d, n); n = up ? up : dom_shadow_host(d, n); }
    return 0;
}
static void drop_doc(page *p) {
    msgs_drop(p);
    drop_frames(p);
    if (p->js) { jsx_free(p->js); p->js = 0; }
    if (!p->parent) font_web_reset();
    if (p->have_L) lb_free(&p->L); if (p->have_s) cs_free(&p->s); if (p->have_s2) cs_free(&p->s2); p->have_s2 = 0; p->ndframes = 0; if (p->have_dom) dom_free(&p->d); p->have_L = p->have_s = p->have_dom = 0;
    svg_cache_drop(p); free(p->svgs); p->svgs = 0; p->capsvg = 0;
    for (int i = 0; i < p->ncanvas; i++) c2d_free(p->canvases[i].c); free(p->canvases); p->canvases = 0; p->ncanvas = p->capcanvas = 0;
    for (int i = 0; i < p->nimg; i++) { free(p->imgs[i].url); free(p->imgs[i].scaled); free(p->imgs[i].raw); if (p->imgs[i].im.px) img_free(&p->imgs[i].im); } free(p->imgs); p->imgs = 0; p->nimg = p->capimg = 0; p->title[0] = 0;
    for (int i = 0; i < p->ntext; i++) { free(p->texts[i].url); free(p->texts[i].data); } free(p->texts); p->texts = 0; p->ntext = p->captext = 0;
    flist_free(p->pre); p->pre = 0; p->reflow = 0;
    free(p->mo); p->mo = 0; p->nmo = p->mocap = 0; p->mo_gen = 0; free(p->rects); p->rects = 0; p->nrects = 0; p->rects_ok = 0; p->dirty = 0; p->clock_ms = 0; p->nav_pending = 0; p->hover = p->active = p->down_on = 0; p->sel_on = 0; p->drag = 0; media_drop(p); free(p->scrolls); p->scrolls = 0; p->nscroll = 0; free(p->sel_map); p->sel_map = 0; p->sel_nmap = 0;
}
void page_origin(const page *p, char *out, size_t cap) { origin_of(origin_url(p), out, cap); }
static int same_origin(const char *a, const char *b) {
    url x, y; url_init(&x); url_init(&y); int ok = url_parse(&x, 0, a) && url_parse(&y, 0, b) && !strncasecmp(a, b, (size_t)(strchr(a, ':') ? strchr(a, ':') - a + 1 : 0)) && !strcasecmp(strbuf_cstr(&x.host), strbuf_cstr(&y.host)) && (x.has_port ? x.port : 0) == (y.has_port ? y.port : 0);
    url_free(&x); url_free(&y); return ok;
}
static void decode_text(const char *ct, const uint8_t *b, uint32_t n, strbuf *data) {
    const char *cs = strstr(ct, "charset="); char hc[64] = "utf-8"; if (cs) snprintf(hc, sizeof hc, "%.*s", (int)strcspn(cs + 8, "; "), cs + 8); charset_decode_page(b, n, hc, data, 0);
}
void page_xhr_raw(page *p, int on) { p->xhr_raw = on; }
static void xhr_text(page *p, const uint8_t *b, uint32_t n, const char *charset, strbuf *out) {
    if (!p->xhr_raw) { charset_decode_page(b, n, charset, out, 0); return; }
    for (uint32_t i = 0; i < n; i++) { char c[2]; if (b[i] < 0x80) { c[0] = (char)b[i]; strbuf_append(out, c, 1); } else { c[0] = (char)(0xc0 | b[i] >> 6); c[1] = (char)(0x80 | (b[i] & 63)); strbuf_append(out, c, 2); } }
}
int page_xhr(page *p, const char *method, const char *ref, const char *headers, const char *body, uint32_t blen, int cred, int *status, strbuf *resp_headers, strbuf *data) {
    char *a = abs_url(p, ref); if (!a) return 0; int ok = 0; const char *from = origin_url(p);
    if (is_net(a) && is_net(from) && !p->o.no_cors && !same_origin(from, a) && may_load(p, a, 1)) {
        char o[4096], ct[128], fin[4096]; origin_of(from, o, sizeof o); snprintf(fin, sizeof fin, "%s", a); uint32_t n = 0;
        uint8_t *b = cors_load(a, o, method, headers, body, blen, cred, jar_of(p), agent(p), &n, ct, sizeof ct, fin, sizeof fin, status, resp_headers);
        if (b) { if (p->xhr_raw) xhr_text(p, b, n, "", data); else decode_text(ct, b, n, data); ok = 1; }
        free(b); free(a); return ok;
    }
    if (is_net(a) && (p->o.no_cors || (is_net(from) && same_origin(from, a))) && may_load(p, a, 1)) {
        load_meta m = { method, headers, 0, resp_headers }; char ct[128], fin[4096]; snprintf(fin, sizeof fin, "%s", a); uint32_t n = 0;
        const char *type = 0; char tb[256]; for (const char *h = headers; h && *h; h = strstr(h, "\r\n"), h = h ? h + 2 : 0) if (!strncasecmp(h, "content-type:", 13)) { const char *v = h + 13; while (*v == ' ') v++; snprintf(tb, sizeof tb, "%.*s", (int)strcspn(v, "\r"), v); type = tb; }
        strbuf rest; strbuf_init(&rest, MEM_NET); for (const char *h = headers; h && *h;) { const char *e = strstr(h, "\r\n"); if (!e) break; if (strncasecmp(h, "content-type:", 13)) strbuf_append(&rest, h, (uint32_t)(e + 2 - h)); h = e + 2; } m.headers = strbuf_cstr(&rest);
        int has_body = !strcmp(method, "POST") || !strcmp(method, "PUT"); load_meta *saved = g_meta; g_meta = &m;
        uint8_t *b = load_http(a, has_body ? (type ? type : "text/plain;charset=UTF-8") : 0, has_body ? body : 0, has_body ? blen : 0, &n, ct, sizeof ct, fin, sizeof fin, agent(p), 0, cred || same_origin(from, a) ? jar_of(p) : 0, 0);
        g_meta = saved;
        if (b && (p->o.no_cors || same_origin(from, fin))) { const char *cs = strstr(ct, "charset="); char hc[64] = "utf-8"; if (cs) snprintf(hc, sizeof hc, "%.*s", (int)strcspn(cs + 8, "; "), cs + 8); xhr_text(p, b, n, hc, data); *status = m.status; ok = 1; }
        free(b); strbuf_free(&rest);
    }
    free(a); return ok;
}
int page_res_ready(page *p, const char *ref) {
    if (!p->o.async) return 1;
    char *a = abs_url(p, ref); if (!a) return 1; int r = 1, found = 0;
    for (int i = 0; i < p->ntext && !found; i++) found = !strcmp(p->texts[i].url, a);
    for (int i = 0; !found && p->pre && i < p->pre->n; i++) { fetch *f = p->pre->v[i]; if (!f->used && !strcmp(f->url, a)) { found = 1; r = plat_flag_get(&f->done); } }
    if (!found && is_net(a) && may_load(p, a, 1)) {
        if (!p->pre) p->pre = calloc(1, sizeof *p->pre);
        if (p->pre && p->pre->n < MAX_PREFETCH) { fetch *f = fetch_start(a, agent(p), jarbox_of(p), 0, 0, 0, 0); if (f) { f->blocking = 1; p->pre->v[p->pre->n++] = f; r = 0; } }
    }
    free(a); return r;
}
void *page_xhr_begin(page *p, const char *method, const char *ref, const char *headers, const char *body, uint32_t blen, int cred) {
    if (!p->o.async) return 0;
    char *a = abs_url(p, ref); if (!a) return 0; fetch *f = 0; const char *from = origin_url(p);
    if (is_net(a) && is_net(from) && !p->o.no_cors && !same_origin(from, a) && may_load(p, a, 1) && (f = calloc(1, sizeof *f))) {
        char o[4096]; origin_of(from, o, sizeof o);
        f->url = strdup(a); f->origin = strdup(o); f->cred = cred != 0; f->method = strdup(method); f->headers = strdup(headers); f->ua = agent(p) ? strdup(agent(p)) : 0;
        f->post = malloc((size_t)blen + 1); if (f->post) { memcpy(f->post, body, blen); f->post[blen] = 0; f->postlen = blen; }
        jarbox *jb = jarbox_of(p); if (jb) { __atomic_add_fetch(&jb->refs, 1, __ATOMIC_ACQ_REL); f->jb = jb; }
        f->refs = 2; if (!f->url || !f->origin || !f->method || !f->headers || !f->post) { f->refs = 1; fetch_release(f); f = 0; } else plat_async(fetch_run, f);
        free(a); return f;
    }
    if (is_net(a) && (p->o.no_cors || (is_net(from) && same_origin(from, a))) && may_load(p, a, 1)) {
        const char *type = 0; char tb[256]; for (const char *h = headers; h && *h; h = strstr(h, "\r\n"), h = h ? h + 2 : 0) if (!strncasecmp(h, "content-type:", 13)) { const char *v = h + 13; while (*v == ' ') v++; snprintf(tb, sizeof tb, "%.*s", (int)strcspn(v, "\r"), v); type = tb; }
        strbuf rest; strbuf_init(&rest, MEM_NET); for (const char *h = headers; h && *h;) { const char *e = strstr(h, "\r\n"); if (!e) break; if (strncasecmp(h, "content-type:", 13)) strbuf_append(&rest, h, (uint32_t)(e + 2 - h)); h = e + 2; }
        int has_body = !strcmp(method, "POST") || !strcmp(method, "PUT");
        f = calloc(1, sizeof *f);
        if (f) { f->url = strdup(a); f->ua = agent(p) ? strdup(agent(p)) : 0; f->method = strdup(method); f->headers = strdup(rest.len ? strbuf_cstr(&rest) : "");
            if (has_body) { f->post_type = strdup(type ? type : "text/plain;charset=UTF-8"); f->post = malloc((size_t)blen + 1); if (f->post) { memcpy(f->post, body, blen); f->post[blen] = 0; f->postlen = blen; } }
            jarbox *jb = cred || same_origin(from, a) ? jarbox_of(p) : 0; if (jb) { __atomic_add_fetch(&jb->refs, 1, __ATOMIC_ACQ_REL); f->jb = jb; }
            f->refs = 2; if (!f->url || !f->method || !f->headers) { f->refs = 1; fetch_release(f); f = 0; } else plat_async(fetch_run, f); }
        strbuf_free(&rest);
    }
    free(a); return f;
}
int page_xhr_ready(const void *job) { return plat_flag_get(&((const fetch *)job)->done); }
void page_xhr_drop(void *job) { fetch_release(job); }
int page_xhr_take(page *p, void *job, int *status, strbuf *resp_headers, strbuf *data) {
    fetch *f = job; int ok = 0;
    if (f->data && (f->origin || p->o.no_cors || same_origin(origin_url(p), f->fin ? f->fin : f->url))) { const char *cs = strstr(f->ct, "charset="); char hc[64] = "utf-8"; if (cs) snprintf(hc, sizeof hc, "%.*s", (int)strcspn(cs + 8, "; "), cs + 8);
        xhr_text(p, f->data, f->len, hc, data); if (f->rhdr) strbuf_append_cstr(resp_headers, f->rhdr); *status = f->status; ok = 1; }
    fetch_release(f); return ok;
}
static void parser_script(void *ctx, uint32_t script, strbuf *written);
typedef struct { page *p; flist *l; const char *from; char base[4096]; } pscan;
static void prefetch_add(pscan *sc, const char *ref, int active, int blocking) {
    flist *l = sc->l; if (l->n >= MAX_PREFETCH || !*ref) return;
    while (isspace((unsigned char)*ref)) ref++;
    strbuf o; strbuf_init(&o, MEM_NET); if (!url_resolve(sc->base, ref, &o)) { strbuf_free(&o); return; }
    const char *a = strbuf_cstr(&o); int ok = is_net(a) && may_load_from(sc->p, sc->from, a, active); for (int i = 0; ok && i < l->n; i++) if (!strcmp(l->v[i]->url, a)) ok = 0;
    if (ok) { fetch *f = fetch_start(a, agent(sc->p), jarbox_of(sc->p), 0, 0, 0, 0); if (f) { f->blocking = (uint8_t)blocking; l->v[l->n++] = f; } }
    strbuf_free(&o);
}
static const char *scan_attr(const char *s, const char *end, char *name, size_t nc, char *val, size_t vc) {
    while (s < end && (isspace((unsigned char)*s) || *s == '/')) s++;
    size_t n = 0; while (s < end && !isspace((unsigned char)*s) && *s != '=' && *s != '>' && *s != '/') { if (n + 1 < nc) name[n++] = (char)tolower((unsigned char)*s); s++; } name[n] = 0; val[0] = 0;
    while (s < end && isspace((unsigned char)*s)) s++; if (s >= end || *s != '=') return s; s++; while (s < end && isspace((unsigned char)*s)) s++;
    char q = s < end && (*s == '"' || *s == '\'') ? *s++ : 0; size_t v = 0;
    while (s < end && (q ? *s != q : !isspace((unsigned char)*s) && *s != '>')) { if (v + 1 < vc) val[v++] = *s; if (end - s >= 5 && !strncmp(s, "&amp;", 5)) s += 5; else s++; } val[v] = 0;
    if (q && s < end) s++; return s;
}
static flist *prefetch_scan(page *p, const char *url, const char *html, uint32_t len) {
    const char *s = html, *end = html + len; if (!is_net(url)) return 0;
    pscan sc; sc.p = p; sc.from = url; snprintf(sc.base, sizeof sc.base, "%s", url);
    sc.l = calloc(1, sizeof *sc.l); if (!sc.l) return 0;
    while (s < end && (s = memchr(s, '<', (size_t)(end - s)))) {
        s++; if (end - s >= 3 && !strncmp(s, "!--", 3)) { const char *c = s + 3; while (c + 2 < end && strncmp(c, "-->", 3)) c++; s = c; continue; }
        char tag[16]; size_t t = 0; while (s < end && isalnum((unsigned char)*s)) { if (t + 1 < sizeof tag) tag[t++] = (char)tolower((unsigned char)*s); s++; } tag[t] = 0; if (!t) continue;
        char src[4096] = "", href[4096] = "", rel[64] = "", bg[4096] = "", type[32] = "";
        while (s < end && *s != '>') { char an[24], av[4096]; const char *b = s; s = scan_attr(s, end, an, sizeof an, av, sizeof av); if (s == b) { s++; continue; }
            if (!strcmp(an, "src")) strcpy(src, av); else if (!strcmp(an, "href")) strcpy(href, av); else if (!strcmp(an, "rel")) snprintf(rel, sizeof rel, "%.63s", av);
            else if (!strcmp(an, "background")) strcpy(bg, av); else if (!strcmp(an, "type")) snprintf(type, sizeof type, "%.31s", av); }
        if (!strcmp(tag, "base") && *href) { strbuf o; strbuf_init(&o, MEM_NET); if (url_resolve(url, href, &o)) snprintf(sc.base, sizeof sc.base, "%s", strbuf_cstr(&o)); strbuf_free(&o); }
        else if (!strcmp(tag, "link")) { if (rel_is_stylesheet(rel)) prefetch_add(&sc, href, 1, 1); }
        else if (!strcmp(tag, "script")) { if (p->o.js) prefetch_add(&sc, src, 1, 1); while (s + 8 < end && strncasecmp(s, "</script", 8)) s++; }
        else if (!strcmp(tag, "img") || (!strcmp(tag, "input") && !strcasecmp(type, "image"))) { if (p->o.images) prefetch_add(&sc, src, 0, 0); }
        if (*bg && p->o.images) prefetch_add(&sc, bg, 0, 0);
    }
    return sc.l;
}
static int set_html(page *p, const char *url, const char *html, uint32_t len, flist *pre) {
    char u[4096]; snprintf(u, sizeof u, "%s", url);
    drop_doc(p); p->doc_serial++; strcpy(p->url, u); strcpy(p->base, u);
    if (!p->depth) { input_seen(); g_hold_until = 0; } p->held_ms = 0; p->idle_heap = 0;
    if (!dom_init(&p->d)) { flist_free(pre); return 0; } p->have_dom = 1;
    p->pre = pre ? pre : prefetch_scan(p, u, html, len);
    if (p->o.js) {
        p->js = jsx_new(p); if (!p->js) return 0;
        if (!p->depth && p->o.on_context) p->o.on_context(p->o.ui, p, p->js->J);
        if (!html_parse_scripted(&p->d, html, len, parser_script, p)) return 0;
    } else if (!html_parse_utf8(&p->d, html, len)) return 0;
    find_base_title(p, dom_document_node(&p->d)); page_mark_dirty(p); return 1;
}
static void parser_script(void *ctx, uint32_t script, strbuf *written) { page *p = ctx; p->in_script++; jsx_parser_script(p->js, script, written); p->in_script--; }
void page_parse_progress(page *p) { p->title[0] = 0; find_base_title(p, dom_document_node(&p->d)); page_mark_dirty(p); }
static int set_html_pre(page *p, const char *url, const char *html, uint32_t len, flist *pre) {
    if (!set_html(p, url, html, len, pre)) return 0;
    if (!p->js) { p->js = jsx_new(p); if (!p->js) return 0; }
    if (p->o.js) { jsx_parser_done(p->js); jsx_fire_load(p->js); p->title[0] = 0; find_base_title(p, dom_document_node(&p->d)); }
    frames_update(p);
    return 1;
}
static int page_set_html_impl(page *p, const char *url, const char *html, uint32_t len) { page_load_cancel(p); strcpy(p->charset, "UTF-8"); return set_html_pre(p, url, html, len, 0); }
static int decode_page(page *p, uint8_t *b, uint32_t n, const char *ct, strbuf *u) {
    const char *cs = strstr(ct, "charset="); char hc[64] = ""; if (cs) { cs += 8; snprintf(hc, sizeof hc, "%.63s", cs); }
    char used[32] = ""; int ok = charset_decode_page(b, n, hc[0] ? hc : 0, u, used); free(b);
    if (used[0]) snprintf(p->charset, sizeof p->charset, "%s", used); return ok;
}
static int load_bytes(page *p, uint8_t *b, uint32_t n, const char *ct, const char *fin) {
    strbuf u; strbuf_init(&u, MEM_PARSE); int ok = decode_page(p, b, n, ct, &u);
    if (ok) ok = set_html_pre(p, fin, strbuf_cstr(&u), u.len, 0); strbuf_free(&u); return ok;
}
static void scroll_fragment(page *p);
static const char *frag_of(const char *u) { const char *h = strchr(u, '#'); return h ? h : ""; }
int page_push_state(page *p, const char *url, const char *state, int replace) {
    char u[4096]; snprintf(u, sizeof u, "%s", p->url);
    if (url) {
        strbuf o; strbuf_init(&o, MEM_NET); int ok = url_resolve(p->base, url, &o); if (ok) snprintf(u, sizeof u, "%s", strbuf_cstr(&o)); strbuf_free(&o); if (!ok) return 0;
        char a[4096], b[4096]; origin_of(p->url, a, sizeof a); origin_of(u, b, sizeof b); if (strcasecmp(a, b)) return 0;
        if (!strcmp(a, "file:") && strcspn(u, "#?") != strcspn(p->url, "#?")) return 0;
    }
    if (!p->parent && !p->nhist) hist_add(p, p->url, 0);
    if (!strcmp(p->base, p->url)) snprintf(p->base, sizeof p->base, "%s", u);
    snprintf(p->url, sizeof p->url, "%s", u);
    if (p->parent) return 1;
    if (replace && p->nhist) { char *c = strdup(u); if (!c) return 1; free(p->hist[p->hpos]); p->hist[p->hpos] = c; free(p->hstate[p->hpos]); p->hstate[p->hpos] = state ? strdup(state) : 0; p->hdoc[p->hpos] = p->doc_serial; }
    else hist_add(p, u, state);
    return 1;
}
const char *page_history_state(page *p) { return !p->parent && p->nhist && p->hdoc[p->hpos] == p->doc_serial ? p->hstate[p->hpos] : 0; }
web_storage *page_storage(page *p, int session) {
    char o[4096]; origin_of(origin_url(p), o, sizeof o); while (p->parent) p = p->parent;
    for (int i = 0; i < p->nstores; i++) if (!strcmp(p->stores[i].origin, o)) return &p->stores[i].area[session != 0];
    if (p->nstores >= 32) return 0;
    struct origin_store *s = realloc(p->stores, sizeof *s * (size_t)(p->nstores + 1)); if (!s) return 0; p->stores = s; s += p->nstores;
    if (!(s->origin = strdup(o))) return 0; web_storage_init(&s->area[0], 0); web_storage_init(&s->area[1], 0); p->nstores++; return &s->area[session != 0];
}
static void hist_add(page *p, const char *u, const char *state) {
    while (p->nhist > p->hpos + 1) { free(p->hist[--p->nhist]); free(p->hstate[p->nhist]); }
    if (p->nhist == HIST_MAX) { free(p->hist[0]); free(p->hstate[0]); memmove(p->hist, p->hist + 1, sizeof p->hist[0] * (HIST_MAX - 1));
        memmove(p->hstate, p->hstate + 1, sizeof p->hstate[0] * (HIST_MAX - 1)); memmove(p->hdoc, p->hdoc + 1, sizeof p->hdoc[0] * (HIST_MAX - 1)); p->nhist--; }
    char *c = strdup(u); if (!c) return; p->hist[p->nhist] = c; p->hstate[p->nhist] = state ? strdup(state) : 0; p->hdoc[p->nhist] = p->doc_serial; p->hpos = p->nhist++;
}
static void hist_push(page *p, const char *u) {
    if (p->parent || p->traversing || !strncasecmp(u, "about:", 6)) return;
    if (p->nhist && !strcmp(p->hist[p->hpos], u)) return;
    hist_add(p, u, 0);
}
int page_history_length(const page *p) { while (p->parent) p = p->parent; return p->nhist > 0 ? p->nhist : 1; }
int page_can_history(const page *p, int delta) { while (p->parent) p = p->parent; int t = p->hpos + delta; return delta && p->nhist && t >= 0 && t < p->nhist; }
static int page_history_impl(page *p, int delta) {
    while (p->parent) p = p->parent; int t = p->hpos + delta; if (!delta || !p->nhist || t < 0 || t >= p->nhist) return 0;
    char u[4096]; snprintf(u, sizeof u, "%s", p->hist[t]);
    if (p->hdoc[t] == p->doc_serial && p->have_dom) {
        char old[4096]; snprintf(old, sizeof old, "%s", p->url); snprintf(p->url, sizeof p->url, "%s", u); p->hpos = t; scroll_fragment(p);
        if (p->js) { jsx_fire_popstate(p->js, p->hstate[t]); if (strcmp(frag_of(old), frag_of(u))) jsx_fire_hashchange(p->js, old, u); }
        page_mark_dirty(p); return 1;
    }
    p->traversing = 1; int ok = page_load(p, u); p->traversing = 0; if (ok) p->hpos = t; return ok;
}
void page_open_window(page *p, const char *url, const char *name) {
    page *top = p; while (top->parent) top = top->parent; char *abs_ = abs_url(p, url); if (!abs_) return;
    page *f = name && *name ? find_frame(top, name) : 0;
    if (f) page_load(f, abs_); else if (p->o.on_open) p->o.on_open(p->o.ui, abs_, name ? name : "");
    free(abs_);
}
static void nav_free(navload *v) { if (!v) return; fetch_release(v->doc); flist_free(v->pre); free(v->html); free(v); }
void page_load_cancel(page *p) { if (p->nav) { if (p->nav->traversing) p->hpos = p->nav->old_hpos; nav_free(p->nav); p->nav = 0; } }
static int nav_step(page *p, int block) {
    navload *v = p->nav; if (!v) return 0;
    if (v->phase == 0) {
        fetch *f = v->doc; if (block) plat_flag_wait(&f->done); else if (!plat_flag_get(&f->done)) return 0;
        if (!f->data) { snprintf(g_load_error, sizeof g_load_error, "%s", f->err); goto fail; }
        snprintf(v->fin, sizeof v->fin, "%s", f->fin ? f->fin : f->url);
        strbuf u; strbuf_init(&u, MEM_PARSE); uint8_t *b = f->data; f->data = 0;
        if (!decode_page(p, b, f->len, f->ct, &u)) { strbuf_free(&u); goto fail; }
        v->html = malloc(u.len + 1); if (!v->html) { strbuf_free(&u); goto fail; } memcpy(v->html, strbuf_cstr(&u), u.len); v->html[u.len] = 0; v->hlen = u.len; strbuf_free(&u);
        v->pre = prefetch_scan(p, v->fin, v->html, v->hlen); v->phase = 1;
    }
    for (int i = 0; v->pre && i < v->pre->n; i++) { fetch *f = v->pre->v[i]; if (!f->blocking) continue; if (block) plat_flag_wait(&f->done); else if (!plat_flag_get(&f->done)) return 0; }
    p->nav = 0;
    int frag = strchr(v->req, '#') != 0;
    if (!v->traversing) { int t = p->traversing; p->traversing = 0; hist_push(p, frag ? v->req : v->fin); p->traversing = t; if (!p->parent && p->nhist) p->hdoc[p->hpos] = p->doc_serial + 1; }
    flist *pre = v->pre; v->pre = 0;
    int saved = p->traversing; p->traversing = v->traversing;
    int ok = set_html_pre(p, v->fin, v->html, v->hlen, pre);
    p->traversing = saved;
    if (ok && frag) { snprintf(p->url, sizeof p->url, "%s", v->req); scroll_fragment(p); }
    nav_free(v); return ok ? 1 : -1;
fail:
    page_load_cancel(p); return -1;
}
static int is_television(const char *url) {
    static const char at[] = "https://www.youtube.com/tv";
    return !strncasecmp(url, at, sizeof at - 1) && (!url[sizeof at - 1] || strchr("/?#", url[sizeof at - 1]));
}
static int nav_begin(page *p, const char *req, const char *post_type, const char *post, uint32_t postlen) {
    page_load_cancel(p); g_load_error[0] = 0;
    if (!p->parent) p->television = (uint8_t)is_television(req);
    navload *v = calloc(1, sizeof *v); if (!v) return 0; snprintf(v->req, sizeof v->req, "%s", req);
    char target[4096]; snprintf(target, sizeof target, "%s", req); if (!post) target[strcspn(target, "#")] = 0;
    v->doc = fetch_start(target, agent(p), jarbox_of(p), post_type, post, postlen, 1); if (!v->doc) { free(v); return 0; }
    v->traversing = p->traversing; v->old_hpos = p->hpos; p->nav = v;
    if (p->o.async) return 1;
    return nav_step(p, 1) > 0;
}
static int page_load_poll_impl(page *p) {
    int r = nav_step(p, 0);
    for (int i = 0; i < p->nframes && !r; i++) { page *c = p->frames[i].pg; int k = page_load_poll(c); if (k < 0) page_set_html(c, "about:blank", "", 0); else if (k > 0) msg_add(p, 0, "", p->frames[i].node); }
    return r;
}
int page_loading(const page *p) {
    if (p->nav) return 2;
    int r = 0; for (int i = 0; p->pre && i < p->pre->n; i++) if (!plat_flag_get(&p->pre->v[i]->done)) r = 1;
    for (int i = 0; i < p->nframes; i++) if (page_loading(p->frames[i].pg)) r = 1;
    return r;
}
static int page_load_impl(page *p, const char *in) {
    p->js_stop = 0;
    char url_[4096]; res_to_url(in, url_, sizeof url_); uint32_t n; char ct[128], fin[4096]; const char *full = strncasecmp(in, "data:", 5) ? url_ : in;
    if (p->depth && !url_allowed(p, full)) return 0;
    if (is_net(full)) return nav_begin(p, full, 0, 0, 0);
    page_load_cancel(p); g_load_error[0] = 0;
    uint8_t *b = res_load(full, &n, ct, sizeof ct, fin, sizeof fin, agent(p)); if (!b) return 0;
    hist_push(p, strchr(url_, '#') ? url_ : fin);
    int ok = load_bytes(p, b, n, ct, fin); if (ok && strchr(url_, '#')) { snprintf(p->url, sizeof p->url, "%s", url_); scroll_fragment(p); } return ok;
}
static void scrolls_after_layout(page *p);
static void draw_el_bars(page *p, canvas *cv, int sx, int sy);
static int cb_media_size(void *ctx, uint32_t node, int *w, int *h);
static int is_media_el(page *p, uint32_t n);
static int media_tick(page *p, double ms);
static uint64_t fnv(uint64_t h, const char *s) { for (; s && *s; s++) h = (h ^ (uint8_t)*s) * 1099511628211ull; return (h ^ 0xff) * 1099511628211ull; }
static uint64_t root_css_hash(page *p, uint32_t n, uint64_t h) {
    dom_document *d = &p->d;
    for (uint32_t k = dom_first_child(d, n); k; k = dom_next_sibling(d, k)) {
        if (dom_node_kind(d, k) == DOM_ELEMENT) {
            uint32_t t = dom_node_atom(d, k);
            if (t == T_style) { h = fnv(fnv(h, "s"), dom_attr_a(d, k, dom_a_atom[A_media])); h = fnv(h, dom_attr_a(d, k, dom_a_atom[A_type])); for (uint32_t tx = dom_first_child(d, k); tx; tx = dom_next_sibling(d, tx)) if (dom_node_kind(d, tx) == DOM_TEXT) h = fnv(h, dom_node_text(d, tx)); }
            else if (t == T_link) { const char *rel = dom_attr_a(d, k, dom_a_atom[A_rel]), *href = dom_attr_a(d, k, dom_a_atom[A_href]); if (rel && href && rel_is_stylesheet(rel)) { h = fnv(fnv(h, href), dom_attr_a(d, k, dom_a_atom[A_media])); h = fnv(h, page_res_ready(p, href) ? "1" : "0"); } }
        }
        h = root_css_hash(p, k, h);
    }
    return h;
}
static uint64_t sheet_sig(page *p, uint32_t n, uint64_t h, vec *list) {
    dom_document *d = &p->d;
    for (uint32_t k = dom_first_child(d, n); k; k = dom_next_sibling(d, k)) {
        if (dom_node_kind(d, k) == DOM_ELEMENT) {
            uint32_t t = dom_node_atom(d, k);
            if (t == T_style) { h = fnv(fnv(h, "s"), dom_attr_a(d, k, dom_a_atom[A_media])); h = fnv(h, dom_attr_a(d, k, dom_a_atom[A_type])); for (uint32_t tx = dom_first_child(d, k); tx; tx = dom_next_sibling(d, tx)) if (dom_node_kind(d, tx) == DOM_TEXT) h = (h ^ (uintptr_t)dom_node_text(d, tx)) * 1099511628211ull; if (list) { uint64_t *e = vec_push(list, 8); if (e) *e = h; } }
            else if (t == T_link) { const char *rel = dom_attr_a(d, k, dom_a_atom[A_rel]), *href = dom_attr_a(d, k, dom_a_atom[A_href]); if (rel && href && rel_is_stylesheet(rel)) { h = fnv(fnv(h, href), dom_attr_a(d, k, dom_a_atom[A_media])); h = fnv(h, page_res_ready(p, href) ? "1" : "0"); if (list) { uint64_t *e = vec_push(list, 8); if (e) *e = h; } } }
        }
        h = sheet_sig(p, k, h, list);
    }
    return h;
}
static uint64_t current_sig(page *p, vec *list, uint64_t *env) {
    char env_[64]; snprintf(env_, sizeof env_, "%d,%d,%d,%u", p->vw, p->vh, p->d.quirks, p->doc_serial);
    uint64_t h = fnv(14695981039346656037ull, env_); *env = h;
    h = sheet_sig(p, dom_document_node(&p->d), h, list);
    for (uint32_t i = 0; i < p->d.shadows.len; i++) { uint32_t f = ((uint32_t *)p->d.shadows.data)[2 * i + 1]; char t[16]; snprintf(t, sizeof t, "s%u", f); h = sheet_sig(p, f, fnv(h, t), list); }
    return h;
}
static uint64_t sig_only(page *p) { uint64_t e; return current_sig(p, 0, &e); }
static void load_faces(page *p) {
    p->font_wait = 0;
    for (int i = 0; i < p->s.nfaces; i++) {
        const cs_face *f = &p->s.faces[i];
        char *a = abs_url(p, f->url); if (!a) continue;
        if (!font_web_have(f->family, a)) {
            if (!page_res_ready(p, a)) p->font_wait = 1;
            else { uint32_t n; char ct[128]; uint8_t *b = page_res(p, a, 0, &n, ct, sizeof ct, 0, 0); if (b) { font_web_add(f->family, f->weight, a, b, n); free(b); } }
        }
        free(a);
    }
}
static int faces_arrived(page *p) {
    for (int i = 0; p->have_s && i < p->s.nfaces; i++) {
        char *a = abs_url(p, p->s.faces[i].url); if (!a) continue;
        int ready = 0;
        for (int k = 0; p->pre && k < p->pre->n && !ready; k++) { fetch *f = p->pre->v[k]; ready = !f->used && !strcmp(f->url, a) && plat_flag_get(&f->done); }
        free(a); if (ready) return 1;
    }
    return 0;
}
static void restyle(page *p) {
    uint64_t t0 = timing() ? plat_now_ms() : 0;
    if (p->have_L) p->repaint = 1;
    if (p->have_L) { lb_free(&p->L); p->have_L = 0; }
    vec sl; vec_init(&sl, MEM_STYLE); uint64_t env_h = 0, sig = current_sig(p, &sl, &env_h);
    int reuse = p->have_s && sig == p->sheet_sig; p->css_wait = 0;
    uint32_t ns = (uint32_t)sl.len; const uint64_t *nl = (const uint64_t *)sl.data;
    int incr = p->have_s && !reuse && env_h == p->env_sig && p->sig_n && p->sig_n <= ns && !memcmp(p->sig_list, nl, (size_t)p->sig_n * 8);
    if (timing() && p->have_s && !reuse && !incr) { uint32_t m = 0; while (m < p->sig_n && m < ns && p->sig_list[m] == nl[m]) m++; fprintf(stderr, "[css] reparse reason: env %s, old sheets %u, new sheets %u, first difference at %u\n", env_h == p->env_sig ? "same" : "changed", p->sig_n, ns, m); }
    if (p->have_s && !reuse && !incr) { cs_free(&p->s); p->have_s = 0; }
    p->rects_ok = 0; p->dirty = 0; p->nrs = p->rs_done = p->reflow = 0;
    p->title[0] = 0; find_base_title(p, dom_document_node(&p->d));
    if (reuse) cs_reset_computed(&p->s);
    else {
        int skip = 0;
        if (incr) { cs_reset_computed(&p->s); skip = (int)p->sig_n; }
        else { cs_init(&p->s); p->s.vw = (int)(p->vw / cs_zoom + 0.5f); p->s.vh = (int)(p->vh / cs_zoom + 0.5f); cs_ua_sheet(&p->s, p->d.quirks == 2); p->have_s = 1; }
        SCtx sc = { p, 0, 0, skip }; collect(p, dom_document_node(&p->d), &sc);
        for (uint32_t i = 0; i < p->d.shadows.len; i++) { uint32_t f = ((uint32_t *)p->d.shadows.data)[2 * i + 1]; uint32_t hh = root_css_hash(p, f, 14695981039346656037ull); int sk = sc.skip; if (cs_scope_share(&p->s, f, hh)) sc.skip = 0x7fffffff; p->s.cur_scope = f; collect(p, f, &sc); sc.skip = sk; }
        p->s.cur_scope = 0; cs_mark_parsed(&p->s); p->sheet_sig = sig; p->env_sig = env_h;
        uint64_t *keep = realloc(p->sig_list, ((size_t)ns + 1) * 8); if (keep) { p->sig_list = keep; memcpy(keep, nl, (size_t)ns * 8); p->sig_n = ns; } else p->sig_n = 0;
    }
    vec_free(&sl, 8);
    load_faces(p);
    if (timing()) fprintf(stderr, "[css] %s after %u ms\n", reuse ? "reused" : incr ? "incremental" : "reparsed", (unsigned)(plat_now_ms() - t0));
    if (timing()) fprintf(stderr, "[css] rules %u decls %u comps %u extra %u styles %u nodes %u\n", p->s.rules.len, p->s.decls.len, p->s.comps.len, (unsigned)p->s.extra.len, p->s.nstyles, p->s.node_style.len);
    timed("Stylesheets", &t0); if (!cs_style_document(&p->s, &p->d, p->o.js)) return; timed("cascade", &t0);
    lenv env; memset(&env, 0, sizeof env); env.ctx = p; env.image_size = cb_image_size; env.can_load = cb_can_load; env.media_size = cb_media_size; env.canvas = p->o.js;
    if (!lb_init(&p->L, &p->d, &p->s, &env)) return; p->have_L = 1;
    int built = lb_build(&p->L); timed("box tree+images", &t0); if (!built || !lb_layout(&p->L, p->vw * 64, p->vh * 64)) { lb_free(&p->L); p->have_L = 0; } timed("Layout", &t0);
    scrolls_after_layout(p);
}
static void relayout(page *p) {
    p->reflow = 0; if (!p->have_s || !p->have_L) return;
    lb_free(&p->L); p->have_L = 0; p->rects_ok = 0; p->repaint = 1;
    lenv env; memset(&env, 0, sizeof env); env.ctx = p; env.image_size = cb_image_size; env.can_load = cb_can_load; env.media_size = cb_media_size; env.canvas = p->o.js;
    if (!lb_init(&p->L, &p->d, &p->s, &env)) return; p->have_L = 1;
    if (!lb_build(&p->L) || !lb_layout(&p->L, p->vw * 64, p->vh * 64)) { lb_free(&p->L); p->have_L = 0; }
    scrolls_after_layout(p);
}
static int page_layout_impl(page *p, int w, int h) { if (!p->have_dom) return 0; p->vw = w; p->vh = h; restyle(p); frames_update(p); return p->have_L; }
void page_set_viewport(page *p, int w, int h) { if (w != p->vw || h != p->vh) { if (p->vw > 0 && p->vh > 0) p->resized = 1; p->vw = w; p->vh = h; p->dirty = 1; } }
void page_viewport(page *p, int *w, int *h) { *w = (int)(p->vw / cs_zoom + 0.5f); *h = (int)(p->vh / cs_zoom + 0.5f); }
void page_set_zoom(float z) { cs_zoom = z >= 0.25f && z <= 8.0f ? z : 1.0f; }
float page_zoom(void) { return cs_zoom; }
int page_node_rect_css(page *p, uint32_t node, double r[4]) { if (!page_node_rect(p, node, r)) return 0; for (int i = 0; i < 4; i++) r[i] /= cs_zoom; return 1; }
int page_doc_width_css(const page *p) { return (int)(page_doc_width(p) / cs_zoom + 0.5f); }
int page_doc_height_css(const page *p) { return (int)(page_doc_height(p) / cs_zoom + 0.5f); }
void page_mark_dirty(page *p) {
    p->dirty = 1; p->rects_ok = 0;
}
void page_mark_text(page *p, uint32_t node) {
    uint32_t el = dom_parent(&p->d, node); const char *nm = el ? dom_node_name(&p->d, el) : 0;
    uint32_t st = p->have_s && el ? cs_node_style(&p->s, el) : 0;
    if (p->dirty || !p->have_L || !st || !nm || !strcmp(nm, "style") || !strcmp(nm, "script") || !strcmp(nm, "title") || !strcmp(nm, "textarea") || !strcmp(nm, "option") || p->d.shadows.len) { page_mark_dirty(p); return; }
    cs_set_node_style(&p->s, node, st); p->rects_ok = 0; p->reflow |= 1; p->repaint = 1;
}
void page_mark_style(page *p, uint32_t node) {
    const char *nm = dom_node_name(&p->d, node);
    if (p->dirty || !p->have_L || !p->have_s || !nm || !strcmp(nm, "html") || !strcmp(nm, "body") || p->rs_done >= 2000) { page_mark_dirty(p); return; }
    int i = 0; while (i < p->nrs && p->rs[i] != node) i++;
    if (i == p->nrs) { if (p->nrs == (int)(sizeof p->rs / sizeof *p->rs)) { page_mark_dirty(p); return; } p->rs[p->nrs++] = node; }
    p->rects_ok = 0; p->repaint = 1;
}
int page_tree_plain(page *p, uint32_t root) {
    static const char *const special[] = { "link", "style", "script", "template", "slot", "base", "meta", "title", "frame", "frameset", "iframe", "object", "embed", "svg", "video", "audio", "canvas", "textarea", "select", "option", "details", "dialog" };
    dom_document *d = &p->d; uint32_t n = root; int count = 0;
    for (;;) {
        if (dom_node_kind(d, n) == DOM_ELEMENT) {
            const char *nm = dom_node_name(d, n); if (!nm || strchr(nm, '-') || ++count > 400) return 0;
            for (size_t i = 0; i < sizeof special / sizeof *special; i++) if (!strcasecmp(nm, special[i])) return 0;
        }
        uint32_t c = dom_first_child(d, n); if (c) { n = c; continue; }
        while (n != root && !dom_next_sibling(d, n)) n = dom_parent(d, n);
        if (n == root) return 1; n = dom_next_sibling(d, n);
    }
}
void page_mark_tree(page *p, uint32_t parent, uint32_t child, uint32_t old_parent) {
    if (!p->have_s || !parent || (child && !page_tree_plain(p, child))) { page_mark_dirty(p); return; }
    page_mark_style(p, parent); if (old_parent && old_parent != parent) page_mark_style(p, old_parent);
}
void page_mark_attr(page *p, uint32_t node, const char *name) {
    static const char *const local[] = { "class", "id", "hidden", "disabled", "checked", "selected", "open", "role", "tabindex", "title", "lang", "dir" };
    int ok = 0; for (size_t i = 0; i < sizeof local / sizeof *local && !ok; i++) ok = !strcasecmp(name, local[i]);
    if (!ok) ok = !strncasecmp(name, "aria-", 5) || !strncasecmp(name, "data-", 5);
    const char *nm = dom_node_name(&p->d, node);
    if (!ok || !p->have_s || !nm || !strcasecmp(nm, "link") || !strcasecmp(nm, "style") || !strcasecmp(nm, "script") || !strcasecmp(nm, "template") || !strcasecmp(nm, "slot") || !strcasecmp(nm, "input") || !strcasecmp(nm, "option")) { page_mark_dirty(p); return; }
    if (cs_has_sibling_rules(&p->s)) { uint32_t par = dom_parent(&p->d, node); if (!par || dom_node_kind(&p->d, par) != DOM_ELEMENT) { page_mark_dirty(p); return; } node = par; }
    page_mark_style(p, node);
}
static void page_sync_impl(page *p) {
    if (p->have_dom && (p->dirty || !p->have_L)) {
        if (p->o.async && p->in_script && p->have_L && p->style_cost >= 15 && plat_now_ms() - p->styled_at < 3u * p->style_cost) return;
        uint64_t t0 = plat_now_ms(); restyle(p); p->styled_at = plat_now_ms(); p->style_cost = (unsigned)(p->styled_at - t0);
        if (timing()) { static unsigned full, ms; full++; ms += p->style_cost; if (full % 20 == 0) fprintf(stderr, "[time] full restyles %u, %u ms total\n", full, ms); }
        return;
    }
    if (p->have_dom && p->nrs) {
        int n = p->nrs; p->nrs = 0;
        for (int i = 0; i < n; i++) {
            uint32_t a = p->rs[i]; while (a && a != dom_document_node(&p->d)) a = dom_parent(&p->d, a); if (!a) continue;
            if (!cs_restyle_element(&p->s, &p->d, p->rs[i], p->o.js)) { restyle(p); return; }
            p->rs_done++;
        }
        p->reflow |= 1;
    }
    if (p->have_dom && p->reflow) relayout(p);
}
int page_doc_height(const page *p) { return p->have_L ? (int)((p->L.doc_h + 63) / 64) : 0; }
static int multi_lengths(const char *s, int total, int *out, int max) {
    double val[64]; char kind[64]; int n = 0; if (max > 64) max = 64;
    for (const char *q = s ? s : "*"; n < max;) {
        while (isspace((unsigned char)*q)) q++; char *e; double v = strtod(q, &e); int had = e != q; if (had) q = e;
        kind[n] = 'p'; while (isspace((unsigned char)*q)) q++; if (*q == '%') { kind[n] = '%'; q++; } else if (*q == '*') { kind[n] = '*'; q++; if (!had) v = 1; } else if (!had) { kind[n] = '*'; v = 1; }
        val[n++] = v > 0 ? v : 0; while (*q && *q != ',') q++; if (!*q) break; q++;
    }
    double fixed = 0, pct = 0, star = 0; for (int i = 0; i < n; i++) { if (kind[i] == 'p') fixed += val[i]; else if (kind[i] == '%') pct += val[i] * total / 100.0; else star += val[i]; }
    double rest = total - fixed - pct, scale_fp = 1; if (rest < 0 || star <= 0) { double used = fixed + pct; scale_fp = used > 0 ? (double)total / used : 0; rest = 0; }
    int sum = 0; for (int i = 0; i < n; i++) { double w = kind[i] == 'p' ? val[i] * scale_fp : kind[i] == '%' ? val[i] * total / 100.0 * scale_fp : (star > 0 ? rest * val[i] / star : 0); out[i] = (int)w; sum += out[i]; }
    if (n && sum < total) out[n - 1] += total - sum;
    return n;
}
typedef struct { uint32_t node; int x, y, w, h; } frect;
static void frameset_rects(page *p, uint32_t set, int x, int y, int w, int h, int border, frect *out, int *nout, int depth) {
    dom_document *d = &p->d; if (depth > 8) return;
    const char *bs = dom_get_attribute(d, set, "border"), *fb = dom_get_attribute(d, set, "frameborder"); if (bs) border = atoi(bs); if (fb && (!strcmp(fb, "0") || !strcasecmp(fb, "no"))) border = 0;
    if (border < 0) border = 0; if (border > 32) border = 32;
    int rh[64], cw[64]; int nr = multi_lengths(dom_get_attribute(d, set, "rows"), h, rh, 64), nc = multi_lengths(dom_get_attribute(d, set, "cols"), w, cw, 64);
    int r = 0, c = 0, cy = y, cx = x;
    for (uint32_t k = dom_first_child(d, set); k && r < nr; k = dom_next_sibling(d, k)) {
        uint32_t t = dom_node_atom(d, k); if (dom_node_kind(d, k) != DOM_ELEMENT || (t != T_frame && t != T_frameset)) continue;
        int fw = cw[c] - (c + 1 < nc ? border : 0), fh = rh[r] - (r + 1 < nr ? border : 0); if (fw < 0) fw = 0; if (fh < 0) fh = 0;
        if (t == T_frameset) frameset_rects(p, k, cx, cy, fw, fh, border, out, nout, depth + 1);
        else if (*nout < MAX_FRAMES) { out[*nout] = (frect){ k, cx, cy, fw, fh }; (*nout)++; }
        if (border && c + 1 < nc) { int *b = vec_push(&p->borders, sizeof(int[4])); if (b) { b[0] = cx + fw; b[1] = cy; b[2] = border; b[3] = fh; } }
        if (border && r + 1 < nr) { int *b = vec_push(&p->borders, sizeof(int[4])); if (b) { b[0] = cx; b[1] = cy + fh; b[2] = fw + (c + 1 < nc ? border : 0); b[3] = border; } }
        cx += cw[c]; if (++c >= nc) { c = 0; cx = x; cy += rh[r]; r++; }
    }
}
static int collect_frame_rects(page *p, frect *out) {
    int n = 0; dom_document *d = &p->d; p->borders.len = 0;
    if (d->frameset) {
        uint32_t html = 0; for (uint32_t c = dom_first_child(d, dom_document_node(d)); c; c = dom_next_sibling(d, c)) if (dom_node_kind(d, c) == DOM_ELEMENT) html = c;
        for (uint32_t c = html ? dom_first_child(d, html) : 0; c; c = dom_next_sibling(d, c)) if (dom_node_atom(d, c) == T_frameset) { frameset_rects(p, c, 0, 0, p->vw, p->vh, 4, out, &n, 0); break; }
        return n;
    }
    for (uint32_t i = 1; i <= d->nodes.high && n < MAX_FRAMES; i++) {
        const char *ou; if (dom_node_kind(d, i) != DOM_ELEMENT || (dom_node_atom(d, i) != T_iframe && !(dom_node_atom(d, i) == T_object && lb_html_object(d, i, &ou) && cb_can_load(p, ou)))) continue;
        double r[4]; const cstyle *cs = page_cstyle(p, i);
        if (!page_node_rect(p, i, r) || !cs || cs->visibility != VIS_VISIBLE) { if (dom_node_atom(d, i) == T_iframe && connected(d, i) && *(dom_get_attribute(d, i, "src") ? dom_get_attribute(d, i, "src") : "")) out[n++] = (frect){ i, 0, 0, 0, 0 }; continue; }
        int bl = cs->border_style[3] ? cs->border_w[3] / 64 : 0, bt = cs->border_style[0] ? cs->border_w[0] / 64 : 0, br = cs->border_style[1] ? cs->border_w[1] / 64 : 0, bb = cs->border_style[2] ? cs->border_w[2] / 64 : 0;
        out[n++] = (frect){ i, (int)r[0] + bl, (int)r[1] + bt, (int)r[2] - bl - br, (int)r[3] - bt - bb };
    }
    return n;
}
static void frames_update(page *p) {
    if (!p->have_dom || p->depth >= MAX_FRAME_DEPTH) return;
    if (!p->d.frameset) { int any = 0; for (uint32_t i = 1; i <= p->d.nodes.high && !any; i++) if (dom_node_kind(&p->d, i) == DOM_ELEMENT && (dom_node_atom(&p->d, i) == T_iframe || dom_node_atom(&p->d, i) == T_object)) any = 1; if (!any && !p->nframes) return; }
    frect fr[MAX_FRAMES]; int n = collect_frame_rects(p, fr); pframe old[MAX_FRAMES]; int nold = p->nframes; memcpy(old, p->frames, sizeof(pframe) * (size_t)nold); p->nframes = 0;
    for (int i = 0; i < n; i++) {
        const char *src = dom_get_attribute(&p->d, fr[i].node, dom_node_atom(&p->d, fr[i].node) == T_object ? "data" : "src"); if (!src) src = ""; char abs_[4096] = "";
        if (*src) { strbuf o; strbuf_init(&o, MEM_NET); if (url_resolve(p->base, src, &o)) snprintf(abs_, sizeof abs_, "%s", strbuf_cstr(&o)); strbuf_free(&o); }
        pframe f = { fr[i].node, 0, 0, fr[i].x, fr[i].y, fr[i].w, fr[i].h };
        const char *doc = dom_node_atom(&p->d, fr[i].node) == T_iframe ? dom_get_attribute(&p->d, fr[i].node, "srcdoc") : 0;
        if (doc) { uint32_t h = 2166136261u; for (const char *c = doc; *c; c++) h = (h ^ (unsigned char)*c) * 16777619u; snprintf(abs_, sizeof abs_, "about:srcdoc#%08x", (unsigned)h); }
        for (int k = 0; k < nold; k++) if (old[k].pg && old[k].node == f.node && !strcmp(old[k].src, abs_)) { f.pg = old[k].pg; f.src = old[k].src; old[k].pg = 0; old[k].src = 0; break; }
        if (!f.pg && p->o.async && !p->parent && !doc && f.h > 1 && is_net(abs_) && !same_origin(origin_url(p), abs_) && f.y > (p->js ? p->js->scroll_y : 0) + p->vh + p->vh / 2) continue;
        if (!f.pg) {
            f.pg = page_open(&p->o); if (!f.pg) continue; f.pg->parent = p; f.pg->depth = p->depth + 1; f.pg->fnode = f.node; f.pg->vw = f.w > 0 ? f.w : 1; f.pg->vh = f.h > 0 ? f.h : 1;
            f.src = malloc(strlen(abs_) + 1); if (!f.src) { page_close(f.pg); continue; } strcpy(f.src, abs_);
            int cycle = 0; for (page *a = p; a; a = a->parent) if (!strcmp(a->url, abs_)) cycle = 1;
            int local_from_remote = !may_load(p, abs_, 1);
            if (doc) page_set_html(f.pg, "about:srcdoc", doc, (uint32_t)strlen(doc));
            else if (!abs_[0] || cycle || local_from_remote || !page_load(f.pg, abs_)) page_set_html(f.pg, "about:blank", "", 0);
            else if (!page_loading(f.pg)) msg_add(p, 0, "", f.node);
        }
        page_set_viewport(f.pg, f.w > 0 ? f.w : 1, f.h > 0 ? f.h : 1);
        p->frames[p->nframes++] = f;
    }
    for (int k = 0; k < nold; k++) if (old[k].pg) { page_close(old[k].pg); free(old[k].src); }
}
int page_frame_count(const page *p) { return p->nframes; }
page *page_frame(page *p, int i, int r[4]) { if (i < 0 || i >= p->nframes) return 0; if (r) { r[0] = p->frames[i].x; r[1] = p->frames[i].y; r[2] = p->frames[i].w; r[3] = p->frames[i].h; } return p->frames[i].pg; }
static const char *frame_name(page *p, int i) { const char *n = dom_get_attribute(&p->d, p->frames[i].node, "name"); return n ? n : ""; }
static page *find_frame(page *p, const char *name) {
    for (int i = 0; i < p->nframes; i++) { if (!strcmp(frame_name(p, i), name)) return p->frames[i].pg; page *s = find_frame(p->frames[i].pg, name); if (s) return s; }
    return 0;
}

static void sel_prepare(page *p);
static void media_click(page *p, uint32_t n, int x, int y);
static int cb_media_state(void *ctx, uint32_t node, double *t, double *dur, int *playing);
static int cb_draw_media(void *ctx, uint32_t node, canvas *cv, int x, int y, int w, int h, const int clip[4]);
static int cb_text_selection(void *ctx, uint32_t frag, uint32_t *from, uint32_t *to);
static int cb_control_caret(void *ctx, uint32_t node, uint32_t *caret, uint32_t *anchor);
static int cb_list_top(void *ctx, uint32_t node);
static int list_rows(page *p, uint32_t n);
static void list_set_top(page *p, uint32_t n, int top);
static const char *cb_file_name(void *ctx, uint32_t node);
static void sticky_update(page *p, int sx, int sy) { if (p->have_L && lb_sticky(&p->L, sx * 64, sy * 64)) p->rects_ok = 0; }
static int page_render_impl(page *p, canvas *cv, int sx, int sy) {
    page_sync(p); if (!p->have_L) return 0; sticky_update(p, sx, sy); frames_update(p); p->repaint = 0; p->scrolled = 0;
    renv e; memset(&e, 0, sizeof e); e.ctx = p; e.draw_image = cb_draw_image; e.image_dims = cb_image_dims; e.draw_image_region = cb_draw_region; e.draw_media = cb_draw_media; e.media_state = cb_media_state; e.control_caret = cb_control_caret; e.list_top = cb_list_top; e.file_name = cb_file_name; e.text_selection = cb_text_selection;
    if (p->sel_on && p->L.frags.len != p->sel_frags) p->sel_on = 0;
    sel_prepare(p); rd_render(&p->L, cv, sx, sy, &e);
    draw_el_bars(p, cv, sx, sy);
    int *b = (void *)p->borders.data;
    for (uint32_t i = 0; i < p->borders.len; i++) for (int y = b[4 * i + 1] - sy; y < b[4 * i + 1] + b[4 * i + 3] - sy; y++) for (int x = b[4 * i] - sx; x < b[4 * i] + b[4 * i + 2] - sx; x++) if (x >= 0 && y >= 0 && x < cv->w && y < cv->h) cv->px[(size_t)y * cv->w + x] = 0xffc0c0c0u;
    for (int i = 0; i < p->nframes; i++) {
        pframe *f = &p->frames[i]; if (f->w <= 0 || f->h <= 0 || f->w > 16384 || f->h > 16384) continue;
        if (f->x + f->w <= sx || f->y + f->h <= sy || f->x >= sx + cv->w || f->y >= sy + cv->h) continue;
        canvas sub; if (!rd_canvas_init(&sub, f->w, f->h)) continue; int csx = f->pg->js ? f->pg->js->scroll_x : 0, csy = f->pg->js ? f->pg->js->scroll_y : 0; page_render(f->pg, &sub, csx, csy);
        for (int y = 0; y < f->h; y++) { int dy = f->y - sy + y; if (dy < 0 || dy >= cv->h) continue; int dx = f->x - sx, x0 = dx < 0 ? -dx : 0, x1 = dx + f->w > cv->w ? cv->w - dx : f->w; if (x1 > x0) memcpy(&cv->px[(size_t)dy * cv->w + dx + x0], &sub.px[(size_t)y * f->w + x0], (size_t)(x1 - x0) * 4); }
        rd_canvas_free(&sub);
    }
    return 1;
}
static int page_render_view_impl(page *p, canvas *cv, int sx, int sy) {
    page_sync(p);
    int dy = sy - p->view_sy, n = dy < 0 ? -dy : dy;
    if (p->view_px == cv->px && p->view_w == cv->w && p->view_h == cv->h && p->view_sx == sx && n && n < cv->h * 3 / 4 &&
        p->have_L && !p->dirty && !p->repaint && !p->nframes && !p->L.view_fixed) {
        size_t row = (size_t)cv->w * 4;
        memmove(cv->px + (dy > 0 ? 0 : (size_t)n * cv->w), cv->px + (dy > 0 ? (size_t)n * cv->w : 0), row * (size_t)(cv->h - n));
        int top = dy > 0 ? cv->h - n : 0;
        canvas strip = { cv->px + (size_t)top * cv->w, cv->w, n };
        memset(strip.px, 0xff, row * (size_t)n);
        if (!page_render(p, &strip, sx, sy + top)) return 0;
        if (!p->L.view_fixed) { p->view_sy = sy; return 1; }
    }
    memset(cv->px, 0xff, (size_t)cv->w * (size_t)cv->h * 4);
    int ok = page_render(p, cv, sx, sy);
    p->view_px = ok ? cv->px : 0; p->view_w = cv->w; p->view_h = cv->h; p->view_sx = sx; p->view_sy = sy;
    return ok;
}
static void doc_sheets(page *p, cs_set *s, uint32_t n) {
    dom_document *d = &p->d;
    for (uint32_t k = dom_first_child(d, n); k; k = dom_next_sibling(d, k)) {
        if (dom_node_kind(d, k) != DOM_ELEMENT) continue;
        const char *nm = dom_node_name(d, k);
        if (nm && !strcmp(nm, "style")) { strbuf css; strbuf_init(&css, MEM_STYLE); for (uint32_t tx = dom_first_child(d, k); tx; tx = dom_next_sibling(d, tx)) if (dom_node_kind(d, tx) == DOM_TEXT) strbuf_append_cstr(&css, dom_node_text(d, tx));
            cs_parse(s, strbuf_cstr(&css), css.len, ORIGIN_AUTHOR, MEDIA_ALL, 0, 0, 0); strbuf_free(&css); }
        doc_sheets(p, s, k);
    }
}
void page_set_frame_doc(page *p, uint32_t doc, uint32_t frame) { if (p->ndframes < 16) { p->dframes[p->ndframes][0] = doc; p->dframes[p->ndframes][1] = frame; p->ndframes++; } }
static const struct cstyle *other_doc_style(page *p, uint32_t root, uint32_t node) {
    if (p->have_s2) cs_free(&p->s2);
    int vw = 1, vh = 1;
    for (int i = 0; i < p->ndframes; i++) if (p->dframes[i][0] == root) { double r[4]; page_sync(p); if (page_node_rect(p, p->dframes[i][1], r)) { if (r[2] >= 1) vw = (int)r[2]; if (r[3] >= 1) vh = (int)r[3]; } break; }
    cs_init(&p->s2); p->have_s2 = 1; p->s2.vw = (int)(vw / cs_zoom + 0.5f); p->s2.vh = (int)(vh / cs_zoom + 0.5f); cs_ua_sheet(&p->s2, 0); doc_sheets(p, &p->s2, root);
    if (!cs_style_subtree(&p->s2, &p->d, root, p->o.js)) return 0;
    uint32_t id = cs_node_style(&p->s2, node); return id ? cs_style(&p->s2, id) : 0;
}
const struct cstyle *page_cstyle(page *p, uint32_t node) {
    uint32_t root = node; while (dom_parent(&p->d, root)) root = dom_parent(&p->d, root);
    if (root != dom_document_node(&p->d) && dom_node_kind(&p->d, root) == DOM_DOCUMENT) return other_doc_style(p, root, node);
    page_sync(p); if (!p->have_s) return 0; uint32_t id = cs_node_style(&p->s, node); return id ? cs_style(&p->s, id) : 0; }
static void rect_cb(void *ctx, uint32_t idx, uint32_t node, const char *tag, double x, double y, double w, double h) {
    page *p = ctx; (void)idx; (void)tag; if (node < p->nrects) { nrect *r = &p->rects[node]; r->x = x; r->y = y; r->w = w; r->h = h; r->set = 1; }
}
enum { PM_META = 1, PM_PLAY = 2, PM_PAUSE = 4, PM_ENDED = 8, PM_DURATION = 16, PM_RESIZE = 32, PM_WAITING = 64, PM_SEEK = 128 };
#define PM_MAX_BYTES (96u << 20)
#define MS_BLOCK (512u * 1024)
#define MS_SLOTS 16
#define MS_AHEAD 4
typedef struct mstream {
    page *p; char *url; long long size;
    struct msblk { long long idx; fetch *f; uint8_t *data; uint32_t len; uint32_t used; } b[MS_SLOTS];
    uint32_t clock; uint8_t *whole; uint32_t wlen;
} mstream;
static void ms_free(mstream *s) { if (!s) return; for (int i = 0; i < MS_SLOTS; i++) { fetch_release(s->b[i].f); free(s->b[i].data); } free(s->whole); free(s->url); free(s); }
static struct msblk *ms_block(mstream *s, long long idx) {
    struct msblk *v = 0;
    for (int i = 0; i < MS_SLOTS; i++) { struct msblk *b = &s->b[i]; if ((b->f || b->data) && b->idx == idx) { b->used = ++s->clock; return b; } if (!v || (!b->f && !b->data) || (v->f || v->data ? b->used < v->used : 0)) v = b; }
    fetch_release(v->f); free(v->data); memset(v, 0, sizeof *v);
    char range[96]; snprintf(range, sizeof range, "Range: bytes=%lld-%lld\r\n", idx * MS_BLOCK, (idx + 1) * MS_BLOCK - 1);
    v->idx = idx; v->used = ++s->clock; v->f = !url_allowed(s->p, s->url) ? 0 : fetch_start_h(s->url, agent(s->p), jarbox_of(s->p), 0, 0, 0, 0, range); return v->f ? v : 0;
}
static int ms_take(mstream *s, struct msblk *b) {
    if (b->data) return 1; fetch *f = b->f; if (!f) return 0; plat_flag_wait(&f->done);
    if (!f->data) return 0;
    if (f->status == 206) { b->data = f->data; b->len = f->len; if (f->total > 0) s->size = f->total; else if (f->len < MS_BLOCK) s->size = b->idx * MS_BLOCK + f->len; }
    else if (f->status == 200 && f->len <= PM_MAX_BYTES) { free(s->whole); s->whole = f->data; s->wlen = f->len; s->size = f->len; }
    else return 0;
    f->data = 0; fetch_release(f); b->f = 0; return 1;
}
static int ms_read(void *ctx, uint64_t off, uint8_t *buf, int cap) {
    mstream *s = ctx;
    if (!s->whole) {
        if (s->size && off >= (uint64_t)s->size) return 0;
        long long idx = (long long)(off / MS_BLOCK); struct msblk *b = ms_block(s, idx); if (!b) return -1;
        if (!ms_take(s, b)) return !s->size && idx > 0 ? 0 : -1;
        if (!s->whole) {
            uint64_t at = off % MS_BLOCK; if (at >= b->len) return 0; if ((uint64_t)cap > b->len - at) cap = (int)(b->len - at);
            memcpy(buf, b->data + at, (size_t)cap);
            for (int i = 1; i <= MS_AHEAD && (s->size ? (idx + i) * MS_BLOCK < s->size : b->len == MS_BLOCK); i++) ms_block(s, idx + i);
            return cap;
        }
    }
    if (off >= s->wlen) return 0; if ((uint64_t)cap > s->wlen - off) cap = (int)(s->wlen - off); memcpy(buf, s->whole + off, (size_t)cap); return cap;
}
static int is_media_el(page *p, uint32_t n) {
    if (dom_node_kind(&p->d, n) != DOM_ELEMENT) return 0; const char *nm = dom_node_name(&p->d, n); return !strcmp(nm, "video") || !strcmp(nm, "audio");
}
static const char *media_src(page *p, uint32_t n) {
    const char *s = dom_get_attribute(&p->d, n, "src"); if (s && *s) return s;
    for (uint32_t k = dom_first_child(&p->d, n); k; k = dom_next_sibling(&p->d, k)) {
        if (dom_node_kind(&p->d, k) != DOM_ELEMENT || strcmp(dom_node_name(&p->d, k), "source")) continue;
        const char *type = dom_get_attribute(&p->d, k, "type"); if (type && *type && !media_can_play(type)) continue;
        s = dom_get_attribute(&p->d, k, "src"); if (s && *s) return s;
    }
    return 0;
}
static void media_free(struct pmedia *e) { media_close(e->m); ms_free(e->st); e->st = 0; free(e->data); free(e->src); e->m = 0; e->data = 0; e->src = 0; }
static void media_drop(page *p) { for (int i = 0; i < p->nmedia; i++) media_free(&p->media[i]); free(p->media); p->media = 0; p->nmedia = 0; for (int i = 0; i < 8; i++) { mse_release(p->mses[i]); p->mses[i] = 0; } }
mse *page_mse(page *p, int id) { return id >= 1 && id <= 8 ? p->mses[id - 1] : 0; }
int page_mse_new(page *p) { for (int i = 0; i < 8; i++) if (!p->mses[i]) return (p->mses[i] = mse_new()) ? i + 1 : 0; return 0; }
static void media_load(page *p, struct pmedia *e) {
    if (e->tried || !e->src || !*e->src) return;
    if (!strncmp(e->src, "blob:mse/", 9)) {
        e->tried = 1; mse *s = page_mse(p, atoi(e->src + 9)); if (s && (e->m = mse_media(s)) != 0) { e->fresh = 1; e->has_audio = 1; e->w = e->h = 0; e->dur = 0; } return;
    }
    if (p->o.play_external) return;
    if (is_net(e->src)) {
        if (!may_load(p, e->src, 0)) { e->tried = 1; return; }
        if (!e->st) { e->st = calloc(1, sizeof *e->st); if (!e->st) return; e->st->p = p; e->st->url = strdup(e->src); if (!e->st->url || !ms_block(e->st, 0)) { e->tried = 1; return; } }
        struct msblk *b = ms_block(e->st, 0); if (p->o.async && b && b->f && !plat_flag_get(&b->f->done)) return;
        e->tried = 1; if (!b || !ms_take(e->st, b)) return;
        media_source src = { e->st, ms_read, e->st->size ? e->st->size : -1 };
        if ((e->m = media_open_source(&src)) != 0) { e->fresh = 1; int hv; media_info(e->m, &e->w, &e->h, &e->dur, &hv, &e->has_audio); e->events |= PM_META; }
        return;
    }
    e->tried = 1;
    uint32_t len = 0; char ct[128]; uint8_t *b = page_res(p, e->src, 0, &len, ct, sizeof ct, 0, 0);
    if (b && len <= PM_MAX_BYTES && (e->m = media_open(b, len)) != 0) { e->data = b; e->fresh = 1; int hv; media_info(e->m, &e->w, &e->h, &e->dur, &hv, &e->has_audio); e->events |= PM_META; }
    else free(b);
}
static struct pmedia *media_of_node(page *p, uint32_t n, int load) {
    if (!is_media_el(p, n)) return 0;
    struct pmedia *e = 0; for (int i = 0; i < p->nmedia; i++) if (p->media[i].node == n) e = &p->media[i];
    const char *ref = media_src(p, n); char *abs_ = ref ? abs_url(p, ref) : 0;
    const char *pre = dom_get_attribute(&p->d, n, "preload"); int autoplay = dom_get_attribute(&p->d, n, "autoplay") != 0, lazy = pre && !strcasecmp(pre, "none") && !autoplay;
    if (e && !strcmp(e->src ? e->src : "", abs_ ? abs_ : "")) free(abs_);
    else {
        if (!e) { struct pmedia *q = realloc(p->media, (size_t)(p->nmedia + 1) * sizeof *q); if (!q) { free(abs_); return 0; } p->media = q; e = &q[p->nmedia++]; memset(e, 0, sizeof *e); e->node = n; e->vol = 1;
            e->muted = dom_get_attribute(&p->d, n, "muted") != 0; e->loop = dom_get_attribute(&p->d, n, "loop") != 0; e->playing = autoplay; if (e->playing) e->events |= PM_PLAY; }
        else media_free(e);
        e->src = abs_; e->t = e->dur = e->fired_t = 0; e->w = e->h = e->ended = e->has_audio = e->tried = e->stalled = e->ready_fired = 0;
    }
    if (load || !lazy) { media_load(p, e); if (e->tried && !e->m) e->playing = 0; }
    return e;
}
static int cb_media_size(void *ctx, uint32_t node, int *w, int *h) {
    page *p = ctx; if (!p->o.images) return 0; struct pmedia *e = media_of_node(p, node, 0); if (!e) return 0;
    *w = e->w; *h = e->h;
    if (!*w) { const char *po = dom_get_attribute(&p->d, node, "poster"); icache *c = po ? img_get(p, po) : 0; if (c) { *w = (int)c->im.w; *h = (int)c->im.h; } }
    return *w > 0;
}
static int cb_media_state(void *ctx, uint32_t node, double *t, double *dur, int *playing) {
    page *p = ctx; for (int i = 0; i < p->nmedia; i++) if (p->media[i].node == node) { *t = p->media[i].t; *dur = p->media[i].dur; *playing = p->media[i].playing; return p->media[i].m != 0 || (!p->media[i].tried && p->media[i].src); }
    return 0;
}
static int cb_draw_media(void *ctx, uint32_t node, canvas *cv, int x, int y, int w, int h, const int clip[4]) {
    page *p = ctx; struct pmedia *e = 0; for (int i = 0; i < p->nmedia; i++) if (p->media[i].node == node) e = &p->media[i];
    if (!e) return 0;
    const char *po = dom_get_attribute(&p->d, node, "poster");
    if (po && (!e->m || (!e->playing && e->t == 0))) { icache *c = img_get(p, po); if (c && img_pixels(p, c, 0)) { image f = img_frame(p, c); return draw_scaled(cv, &f, x, y, w, h, clip); } }
    if (!e->m || !e->w || !e->h) return 0;
    int dw = w, dh = (int)((int64_t)w * e->h / e->w); if (dh > h) { dh = h; dw = (int)((int64_t)h * e->w / e->h); }
    const uint8_t *px = media_frame(e->m, e->t, dw, dh); if (!px) return 0;
    image f; memset(&f, 0, sizeof f); f.px = (uint8_t *)px; f.w = (uint32_t)dw; f.h = (uint32_t)dh; f.nframes = 1;
    return draw_scaled(cv, &f, x + (w - dw) / 2, y + (h - dh) / 2, dw, dh, clip);
}
static void media_set_playing(page *p, struct pmedia *e, int on) {
    if (p->o.play_external && !(e->src && !strncmp(e->src, "blob:mse/", 9))) {
        if (!e->external) {
            if (!on || !e->src || !*e->src || strcmp(dom_node_name(&p->d, e->node), "video")) return;
            char *u = abs_url(p, e->src); int taken = u && p->o.play_external(p->o.ui, u); free(u); if (!taken) return;
            for (int i = 0; i < p->nmedia; i++) p->media[i].external = 0;
            e->external = 1; e->seek_req = -1; e->ended = 0;
        }
        if (e->playing != on) { e->playing = on; e->events |= on ? PM_PLAY : PM_PAUSE; }
        return;
    }
    if (on) media_load(p, e);
    if (!e->m && e->st && !e->tried) { if (e->playing != on) { e->playing = on; e->events |= on ? PM_PLAY : PM_PAUSE; p->repaint = 1; } return; }
    if (!e->m || e->playing == on) return;
    if (on && e->ended) { e->t = 0; e->ended = 0; media_audio_seek(e->m, 0); }
    e->playing = on; e->events |= on ? PM_PLAY : PM_PAUSE; p->repaint = 1;
}
static void media_seek_to(page *p, struct pmedia *e, double t) {
    if (e->external) { if (t == t && t >= 0) { e->t = t; e->seek_req = t; } return; }
    if (!e->m || !(t == t)) return; if (t > e->dur && !(e->src && !strncmp(e->src, "blob:mse/", 9) && e->dur <= 0)) t = e->dur; if (t < 0) t = 0;
    e->events |= PM_SEEK;
    e->t = t; e->ended = 0; media_audio_seek(e->m, t); p->repaint = 1;
}
static void media_click(page *p, uint32_t n, int x, int y) {
    struct pmedia *e = media_of_node(p, n, 0); double r[4]; if (!e || !dom_get_attribute(&p->d, n, "controls") || !page_node_rect(p, n, r)) return;
    int rx = x - (int)r[0], by = y - (int)(r[1] + r[3] - MEDIA_BAR), w = (int)r[2];
    if (by >= 0 && rx >= 30) { char tm[48]; int z = (int)e->dur; snprintf(tm, sizeof tm, "%d:%02d / %d:%02d", z / 60, z % 60, z / 60, z % 60);
        int tx1 = w - (int)strlen(tm) * 6 - 16; if (tx1 > 38 && rx <= tx1) media_seek_to(p, e, e->dur * (rx - 30) / (tx1 - 30)); }
    else media_set_playing(p, e, !e->playing);
}
static int mse_tick(page *p, struct pmedia *e, double ms) {
    int w, h, hv, ha, r = 0; double dur; media_info(e->m, &w, &h, &dur, &hv, &ha);
    if (w != e->w || h != e->h) { e->w = w; e->h = h; page_mark_dirty(p); e->events |= PM_RESIZE; r = 1; }
    if (dur != e->dur) { e->dur = dur; e->events |= PM_DURATION; p->repaint = 1; }
    if (!e->ready_fired && (hv || ha) && media_buffered_end(e->m, e->t) > e->t) { e->ready_fired = 1; e->events |= PM_META; }
    if (!e->playing) { if (hv && media_buffered_end(e->m, e->t) > e->t) p->repaint = 1; return r; }
    double end = media_buffered_end(e->m, e->t), next = e->t + ms / 1000;
    int at_end = e->dur > 0 && e->t >= e->dur - 0.05 && mse_media_ended(e->m);
    if (at_end) { if (e->loop) e->t = 0; else { e->t = e->dur; e->playing = 0; e->ended = 1; e->events |= PM_ENDED | PM_PAUSE; } return 1; }
    if (end <= e->t + 0.01) { if (mse_media_ended(e->m)) e->t = e->dur; else if (!e->stalled) { e->stalled = 1; e->events |= PM_WAITING; } return 1; }
    if (e->stalled) { e->stalled = 0; e->events |= PM_PLAY; media_audio_seek(e->m, e->t); }
    e->t = next < end ? next : end; p->repaint = 1; return 1;
}
static int stream_ready(struct pmedia *e) {
    mstream *s = e->st; if (!s || s->whole || s->size <= 0 || e->dur <= 0) return 1;
    long long idx = (long long)((double)s->size * (e->t / e->dur) / MS_BLOCK), last = (s->size - 1) / MS_BLOCK; int ok = 1;
    if (idx > last) idx = last;
    for (int i = 0; i <= MS_AHEAD && idx + i <= last; i++) {
        struct msblk *b = ms_block(s, idx + i); if (!b) { if (i < 2) ok = 0; continue; }
        if (i < 2 && !b->data && b->f && !plat_flag_get(&b->f->done)) ok = 0;
    }
    return ok;
}
static int media_tick(page *p, double ms) {
    int r = 0;
    for (int i = 0; i < p->nmedia; i++) {
        struct pmedia *e = &p->media[i];
        if (e->st && !e->tried) { media_load(p, e); if (e->tried) { if (!e->m) e->playing = 0; page_mark_dirty(p); r = 1; } }
        if (e->fresh) e->fresh = 0;
        else if (e->m && !strncmp(e->src, "blob:mse/", 9)) r |= mse_tick(p, e, ms);
        else if (e->playing && e->m && ms > 0 && !stream_ready(e)) {
            if (!e->stalled) { e->stalled = 1; e->events |= PM_WAITING; } r = 1;
        }
        else if (e->playing && e->m && ms > 0) {
            if (e->stalled) { e->stalled = 0; e->events |= PM_PLAY; media_audio_seek(e->m, e->t); }
            e->t += ms / 1000; p->repaint = 1; r = 1;
            if (e->dur > 0 && e->t >= e->dur) { if (e->loop) { e->t = 0; media_audio_seek(e->m, 0); } else { e->t = e->dur; e->playing = 0; e->ended = 1; e->events |= PM_ENDED | PM_PAUSE; } }
        }
        if (p->js) {
            static const struct { int bit; const char *a, *b; } ev[] = { { PM_META, "loadedmetadata", "canplay" }, { PM_PLAY, "play", "playing" }, { PM_PAUSE, "pause", 0 }, { PM_ENDED, "ended", 0 }, { PM_DURATION, "durationchange", 0 }, { PM_RESIZE, "resize", 0 }, { PM_WAITING, "waiting", 0 }, { PM_SEEK, "seeking", "seeked" } };
            int want = e->events; e->events = 0; uint32_t n = e->node;
            for (int k = 0; k < 8; k++) if (want & ev[k].bit) { jsx_dispatch(p->js, n, ev[k].a, 0, 0, 0, 0, 0); if (ev[k].b) jsx_dispatch(p->js, n, ev[k].b, 0, 0, 0, 0, 0); e = &p->media[i]; r = 1; }
            if (e->playing && (e->t - e->fired_t >= 0.25 || e->t < e->fired_t)) { e->fired_t = e->t; jsx_dispatch(p->js, n, "timeupdate", 0, 0, 0, 0, 0); r = 1; }
        }
    }
    return r;
}
size_t page_js_heap(const page *p) { return p && p->js ? js_heap_bytes(p->js->J) : 0; }
size_t page_js_ast(const page *p) { return p && p->js ? js_ast_bytes(p->js->J) : 0; }
int page_media_audio(page *p, int16_t *out, int frames) {
    int any = 0; memset(out, 0, (size_t)frames * 4);
    for (int i = 0; i < p->nframes; i++) any |= page_media_audio(p->frames[i].pg, out, frames) > 0;
    for (int i = 0; i < p->nmedia; i++) {
        struct pmedia *e = &p->media[i]; if (!e->playing || !e->m || !e->has_audio || e->muted || e->stalled) continue;
        double drift = media_audio_pos(e->m) - e->t; if (drift < -0.5 || drift > 1.0) media_audio_seek(e->m, e->t);
        int16_t tmp[4096]; int done = 0;
        while (done < frames) { int want = frames - done > 1024 ? 1024 : frames - done, got = media_audio(e->m, tmp, want); if (got <= 0) break;
            for (int k = 0; k < got * 2; k++) { int v = out[done * 2 + k] + (int)(tmp[k] * e->vol); out[done * 2 + k] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }
            done += got; }
        any = 1;
    }
    return any ? frames : 0;
}
int page_media_info(page *p, uint32_t node, page_media *out) {
    struct pmedia *e = media_of_node(p, node, 0); if (!e) return 0;
    out->t = e->t; out->duration = e->dur; out->volume = e->vol; out->paused = !e->playing; out->ended = e->ended; out->muted = e->muted; out->loop = e->loop; out->ready = e->m != 0 || e->external; out->state = out->ready ? 4 : 0;
    if (e->m && e->src && !strncmp(e->src, "blob:mse/", 9)) { out->state = !e->ready_fired ? 0 : e->ended ? 4 : e->stalled || media_buffered_end(e->m, e->t) <= e->t + 0.01 ? 1 : 4; out->ready = e->ready_fired; } out->w = e->w; out->h = e->h; return 1;
}
void page_media_control(page *p, uint32_t node, int op, double arg) {
    struct pmedia *e = media_of_node(p, node, op == PAGE_MEDIA_SEEK); if (!e) return;
    switch (op) {
    case PAGE_MEDIA_PLAY: media_set_playing(p, e, 1); break; case PAGE_MEDIA_PAUSE: media_set_playing(p, e, 0); break;
    case PAGE_MEDIA_SEEK: media_seek_to(p, e, arg); break; case PAGE_MEDIA_VOLUME: if (arg >= 0 && arg <= 1) e->vol = arg; break;
    case PAGE_MEDIA_MUTED: e->muted = arg != 0; break; case PAGE_MEDIA_LOOP: e->loop = arg != 0; break;
    default: break;
    }
}
static struct pmedia *external_media(page *p, page **owner) {
    for (int i = 0; i < p->nmedia; i++) if (p->media[i].external) { *owner = p; return &p->media[i]; }
    for (int i = 0; i < p->nframes; i++) { struct pmedia *e = external_media(p->frames[i].pg, owner); if (e) return e; }
    return 0;
}
int page_external_sync(page *p, double t, double duration, double *seek) {
    page *o; struct pmedia *e = external_media(p, &o); *seek = -1; if (!e) return -1;
    if (duration > 0 && e->dur <= 0) { e->dur = duration; e->events |= PM_META; }
    if (e->seek_req >= 0) { *seek = e->seek_req; e->seek_req = -1; } else e->t = t;
    return e->playing;
}
void page_external_set(page *p, int playing) { page *o; struct pmedia *e = external_media(p, &o); if (e && e->playing != playing) { e->playing = playing; e->events |= playing ? PM_PLAY : PM_PAUSE; } }
void page_external_end(page *p, double t, int finished) {
    page *o; struct pmedia *e = external_media(p, &o); if (!e) return;
    e->t = t; if (e->playing) e->events |= PM_PAUSE; e->playing = 0; if (finished) { e->ended = 1; e->events |= PM_ENDED; } e->external = 0; o->repaint = 1;
}

static uint32_t scroll_box(page *p, uint32_t node) {
    if (!p->have_L || dom_node_kind(&p->d, node) != DOM_ELEMENT || dom_node_atom(&p->d, node) == T_body || dom_node_atom(&p->d, node) == T_html) return 0;
    for (uint32_t i = 1; i <= p->L.boxes.high; i++) { const lbox *b = lb_box(&p->L, i);
        if (b && b->node == node && (b->type == BT_BLOCK || b->type == BT_ATOMIC || b->type == BT_TCELL) && cs_style(&p->s, b->style)->overflow != OV_VISIBLE) return i; }
    return 0;
}
static void content_max(page *p, uint32_t id, lu *mx, lu *my, int depth) {
    const lbox *b = lb_box(&p->L, id);
    for (uint32_t k = b->first; k && depth < 100; k = lb_box(&p->L, k)->next) {
        const lbox *kb = lb_box(&p->L, k); if (kb->type == BT_ABSPOS_ANCHOR || kb->type == BT_TEXT || kb->type == BT_BR || kb->type == BT_MARKER) continue;
        if (kb->type == BT_INLINE) { content_max(p, k, mx, my, depth + 1); continue; }
        lu r = kb->x + kb->bl + kb->pl + kb->w + kb->pr + kb->br + (kb->mr > 0 ? kb->mr : 0), bt = kb->y + kb->bt + kb->pt + kb->h + kb->pb + kb->bb + (kb->mb > 0 ? kb->mb : 0);
        if (r > *mx) *mx = r; if (bt > *my) *my = bt;
    }
    if (b->type != BT_INLINE) for (uint32_t i = 0; i < b->frag_n; i++) { const lfrag *f = vec_at(&p->L.frags, sizeof(lfrag), b->frag_first + i); if (f->x + f->w > *mx) *mx = f->x + f->w; if (f->y + f->h > *my) *my = f->y + f->h; }
}
static void shift_children(page *p, uint32_t id, lu dx, lu dy, int depth) {
    lbox *b = lb_box(&p->L, id);
    for (uint32_t k = b->first; k && depth < 100; k = lb_box(&p->L, k)->next) {
        lbox *kb = lb_box(&p->L, k); if (kb->type == BT_ABSPOS_ANCHOR || kb->type == BT_TEXT || kb->type == BT_BR) continue;
        if (kb->type == BT_INLINE) { shift_children(p, k, dx, dy, depth + 1); continue; }
        kb->x += dx; kb->y += dy;
    }
}
static uint32_t scroll_extent(page *p, uint32_t node, int cur_x, int cur_y, int size[2], int view[2]) {
    uint32_t id = scroll_box(p, node); if (!id) return 0; const lbox *b = lb_box(&p->L, id);
    lu mx = 0, my = 0; content_max(p, id, &mx, &my, 0);
    view[0] = (int)((b->w + b->pl + b->pr) / 64); view[1] = (int)((b->h + b->pt + b->pb) / 64);
    size[0] = (int)((mx + b->pl + b->pr) / 64) + cur_x; size[1] = (int)((my + b->pt + b->pb) / 64) + cur_y;
    if (size[0] < view[0]) size[0] = view[0];
    if (size[1] < view[1]) size[1] = view[1];
    return id;
}
static void scroll_apply(page *p, uint32_t id, int dx, int dy) {
    lbox *b = lb_box(&p->L, id); lu ddx = -(lu)dx * 64, ddy = -(lu)dy * 64; shift_children(p, id, ddx, ddy, 0);
    for (uint32_t i = 0; i < b->frag_n; i++) { lfrag *f = vec_at(&p->L.frags, sizeof(lfrag), b->frag_first + i); f->x += ddx; f->y += ddy; f->base += ddy; }
    if (cs_style(&p->s, b->style)->position != POS_STATIC) for (uint32_t a = b->abs_first; a; a = lb_box(&p->L, a)->abs_next) { lbox *ab = lb_box(&p->L, a); ab->x += ddx; ab->y += ddy; }
}
static void scrolls_after_layout(page *p) {
    for (int i = 0; i < p->nscroll; i++) { struct elscroll *e = &p->scrolls[i]; int size[2], view[2]; uint32_t id = scroll_extent(p, e->node, 0, 0, size, view); if (!id) continue;
        if (e->x > size[0] - view[0]) e->x = size[0] - view[0];
        if (e->y > size[1] - view[1]) e->y = size[1] - view[1];
        scroll_apply(p, id, e->x, e->y); }
}
int page_el_scroll(page *p, uint32_t node, int *x, int *y, int *sw, int *sh) {
    page_sync(p); int cx = 0, cy = 0, size[2], view[2]; for (int i = 0; i < p->nscroll; i++) if (p->scrolls[i].node == node) { cx = p->scrolls[i].x; cy = p->scrolls[i].y; }
    if (!scroll_extent(p, node, cx, cy, size, view)) return 0;
    if (x) *x = cx;
    if (y) *y = cy;
    if (sw) *sw = size[0];
    if (sh) *sh = size[1];
    return 1;
}
int page_el_scroll_to(page *p, uint32_t node, int x, int y) {
    page_sync(p); int cx = 0, cy = 0, slot = -1, size[2], view[2]; for (int i = 0; i < p->nscroll; i++) if (p->scrolls[i].node == node) { cx = p->scrolls[i].x; cy = p->scrolls[i].y; slot = i; }
    uint32_t id = scroll_extent(p, node, cx, cy, size, view); if (!id) return 0;
    if (x > size[0] - view[0]) x = size[0] - view[0];
    if (y > size[1] - view[1]) y = size[1] - view[1];
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x == cx && y == cy) return 0;
    if (slot < 0) { struct elscroll *q = realloc(p->scrolls, (size_t)(p->nscroll + 1) * sizeof *q); if (!q) return 0; p->scrolls = q; slot = p->nscroll++; q[slot].node = node; }
    p->scrolls[slot].x = x; p->scrolls[slot].y = y; scroll_apply(p, id, x - cx, y - cy); p->rects_ok = 0; p->repaint = 1; return 1;
}
static int wheel_element(page *p, uint32_t n, int dx, int dy) {
    if (n && p->js && list_rows(p, n) && dy) { int old = cb_list_top(p, n); list_set_top(p, n, old + (dy > 0 ? 1 : -1) * ((dy > 0 ? dy : -dy) + 16) / 17); if (cb_list_top(p, n) != old) return 1; }
    for (; n && dom_node_kind(&p->d, n) == DOM_ELEMENT; n = dom_composed_parent(&p->d, n)) {
        const cstyle *c = page_cstyle(p, n); if (!c || (c->overflow != OV_AUTO && c->overflow != OV_SCROLL)) continue;
        int x, y; if (page_el_scroll(p, n, &x, &y, 0, 0) && page_el_scroll_to(p, n, x + dx, y + dy)) return 1;
    }
    return 0;
}
static void draw_el_bars(page *p, canvas *cv, int sx, int sy) {
    for (uint32_t i = 1; i <= p->L.boxes.high; i++) {
        const lbox *b = lb_box(&p->L, i); if (!b || !b->node || (b->type != BT_BLOCK && b->type != BT_ATOMIC && b->type != BT_TCELL)) continue;
        const cstyle *c = cs_style(&p->s, b->style); if ((c->overflow != OV_AUTO && c->overflow != OV_SCROLL) || c->visibility != VIS_VISIBLE) continue;
        int x, y, sw, sh; double r[4]; if (!page_el_scroll(p, b->node, &x, &y, &sw, &sh) || !page_node_rect(p, b->node, r)) continue; b = lb_box(&p->L, i);
        int left = (int)r[0] + (int)(b->bl / 64) - sx, top = (int)r[1] + (int)(b->bt / 64) - sy, vw = (int)((b->w + b->pl + b->pr) / 64), vh = (int)((b->h + b->pt + b->pb) / 64);
        for (int axis = 0; axis < 2; axis++) {
            int view = axis ? vh : vw, size = axis ? sh : sw, pos = axis ? y : x; if (size <= view || view < 12) continue;
            int len = view * view / size; if (len < 12) len = 12; int at = (view - len) * pos / (size - view);
            for (int u = 0; u < view; u++) for (int v = 0; v < 6; v++) {
                int px = axis ? left + vw - 6 + v : left + u, py = axis ? top + u : top + vh - 6 + v; if (px < 0 || py < 0 || px >= cv->w || py >= cv->h) continue;
                cv->px[py * cv->w + px] = u >= at && u < at + len ? 0xff8a8a8a : 0xffe4e4e4;
            }
        }
    }
}
static page *focus_page(page *p);
static int rects_ready(page *p) {
    page_sync(p); if (!p->have_L) return 0; if (p->js) sticky_update(p, p->js->scroll_x, p->js->scroll_y); if (p->rects_ok) return 1;
    uint32_t n = p->d.nodes.high + 1; nrect *q = realloc(p->rects, (size_t)n * sizeof *q); if (!q) return 0; p->rects = q; p->nrects = n; memset(q, 0, (size_t)n * sizeof *q);
    lb_element_rects(&p->L, rect_cb, p); p->rects_ok = 1; p->geo_gen++; return 1;
}
#define MO_VALUES 10
typedef struct motion { uint32_t node, anim; uint8_t astate, tstate, have; double a_start, a_end, a_len, t_start, t_end, t_len; int32_t v[MO_VALUES]; uint8_t prop; } motion;
static const char *const mo_prop[MO_VALUES] = { "opacity", "visibility", "transform", "transform", "width", "height", "left", "top", "color", "background-color" };
static int32_t mo_len(const clen *l) { return (int32_t)(l->v * 4 + l->t); }
static void motion_scan(page *p) {
    double now = p->js->now_ms; p->mo_gen = p->geo_gen;
    uint32_t root = dom_document_node(&p->d);
    for (uint32_t n = dom_first_child(&p->d, root); n;) {
        const cstyle *c = dom_node_kind(&p->d, n) == DOM_ELEMENT ? page_cstyle(p, n) : 0;
        motion *m = 0; for (uint32_t i = 0; c && i < p->nmo; i++) if (p->mo[i].node == n) { m = &p->mo[i]; break; }
        if (c && !m && (c->anim_name || c->trans_dur)) {
            if (p->nmo == p->mocap && p->mocap < 512) { uint32_t cap = p->mocap ? p->mocap * 2 : 16; motion *q = realloc(p->mo, cap * sizeof *q); if (q) { p->mo = q; p->mocap = cap; } }
            if (p->nmo < p->mocap) { m = &p->mo[p->nmo++]; memset(m, 0, sizeof *m); m->node = n; }
        }
        if (m) {
            int shown = c->display != D_NONE;
            uint32_t anim = shown ? c->anim_name : 0;
            if (anim != m->anim) {
                m->anim = anim; m->astate = 0;
                if (anim) { m->astate = 1; m->a_start = now + c->anim_delay * 10.0; m->a_len = c->anim_dur * 10.0 * (c->anim_iter ? c->anim_iter : 1); m->a_end = c->anim_iter == 0xffff ? -1 : m->a_start + m->a_len; }
            }
            int32_t v[MO_VALUES] = { c->transparent ? 0 : 255 - c->fade, c->visibility, mo_len(&c->tx), mo_len(&c->ty), mo_len(&c->width), mo_len(&c->height), mo_len(&c->off[3]), mo_len(&c->off[0]), (int32_t)c->color, (int32_t)c->bg_color };
            if (m->have && c->trans_dur && shown) for (int i = 0; i < MO_VALUES; i++) if (v[i] != m->v[i]) {
                m->tstate = 1; m->prop = (uint8_t)i; m->t_len = c->trans_dur * 10.0; m->t_start = now + c->trans_delay * 10.0; m->t_end = m->t_start + m->t_len; break;
            }
            memcpy(m->v, v, sizeof v); m->have = 1;
        }
        uint32_t next = dom_first_child(&p->d, n);
        while (!next && n != root) { next = dom_next_sibling(&p->d, n); if (!next) n = dom_parent(&p->d, n); }
        n = next;
    }
}
static double motion_next(const page *p) {
    double t = -1;
    for (uint32_t i = 0; i < p->nmo; i++) {
        const motion *m = &p->mo[i]; double a = m->astate == 1 ? m->a_start : m->astate == 2 ? m->a_end : -1, b = m->tstate == 1 || m->tstate == 2 ? (m->tstate == 1 ? 0 : m->t_start) : m->tstate == 3 ? m->t_end : -1;
        if (a >= 0 && (t < 0 || a < t)) t = a;
        if (b >= 0 && (t < 0 || b < t)) t = b;
    }
    return t;
}
static int motion_fire(page *p) {
    jsctx *X = p->js; int did = 0;
    for (uint32_t i = 0; i < p->nmo; i++) {
        motion m = p->mo[i]; double now = X->now_ms; char name[64] = "";
        if (m.astate && m.anim) { const char *s = cs_extra(&p->s, m.anim); size_t k = strcspn(s, " "); snprintf(name, sizeof name, "%.*s", (int)(k < 63 ? k : 63), s); }
        if (m.astate == 1 && now >= m.a_start) { p->mo[i].astate = 2; jsx_motion_event(X, m.node, "animationstart", name, 0); did = 1; if (i >= p->nmo) break; m = p->mo[i]; }
        if (m.astate == 2 && m.a_end >= 0 && now >= m.a_end) { p->mo[i].astate = 0; jsx_motion_event(X, m.node, "animationend", name, m.a_len / 1000); did = 1; if (i >= p->nmo) break; m = p->mo[i]; }
        if (m.tstate == 1) { p->mo[i].tstate = 2; jsx_motion_event(X, m.node, "transitionrun", mo_prop[m.prop], 0); did = 1; if (i >= p->nmo) break; m = p->mo[i]; }
        if (m.tstate == 2 && now >= m.t_start) { p->mo[i].tstate = 3; jsx_motion_event(X, m.node, "transitionstart", mo_prop[m.prop], 0); did = 1; if (i >= p->nmo) break; m = p->mo[i]; }
        if (m.tstate == 3 && now >= m.t_end) { p->mo[i].tstate = 0; jsx_motion_event(X, m.node, "transitionend", mo_prop[m.prop], m.t_len / 1000); did = 1; if (i >= p->nmo) break; }
    }
    return did;
}
void page_motion_arm(page *p) { if (rects_ready(p)) motion_scan(p); }
static int geometry_step(page *p) {
    jsctx *X = p->js; if (!X) return 0; int did = 0;
    if (X->scroll_dirty) { X->scroll_dirty = 0; jsx_dispatch(X, 0, "scroll", 0, 0, 0, 0, 0); p->repaint = 1; did = 1; }
    if (X->motion && rects_ready(p)) { if (p->mo_gen != p->geo_gen) motion_scan(p); did |= motion_fire(p); }
    if (!X->geo_obs || !rects_ready(p)) return did;
    if (X->geo_pending || p->geo_gen != p->geo_seen || X->scroll_x != p->geo_sx || X->scroll_y != p->geo_sy) {
        p->geo_seen = p->geo_gen; p->geo_sx = X->scroll_x; p->geo_sy = X->scroll_y; jsx_geometry(X); did = 1;
    }
    return did;
}
int page_node_rect(page *p, uint32_t node, double r[4]) {
    if (!rects_ready(p) || node >= p->nrects || !p->rects[node].set) return 0; const nrect *q = &p->rects[node]; r[0] = q->x; r[1] = q->y; r[2] = q->w; r[3] = q->h; return 1;
}
static int hit_layer(page *p, uint32_t n) {
    const cstyle *c = page_cstyle(p, n); uint32_t t = dom_node_atom(&p->d, n);
    int layer = c && (c->display == D_INLINE || c->display == D_INLINE_BLOCK || t == T_img || t == T_input || t == T_select || t == T_textarea || t == T_button) ? 2 : 0;
    int pos = 0, z = 0;
    for (uint32_t a = n; a && dom_node_kind(&p->d, a) == DOM_ELEMENT; a = dom_composed_parent(&p->d, a)) {
        const cstyle *ac = page_cstyle(p, a); if (!ac) continue;
        if (ac->position != POS_STATIC) { if (!pos) pos = 4; if (ac->position == POS_FIXED || ac->sticky) z = ac->z_auto ? 0 : ac->z_index; else if (!ac->z_auto) z = ac->z_index; }
        else if (ac->floatp != FL_NONE && !pos && layer < 1) layer = 1;
    }
    if (z > 1000000) z = 1000000;
    if (z < -1000000) z = -1000000;
    return z * 16 + pos + layer;
}
static int not_clipped(page *p, uint32_t n, int x, int y) {
    const cstyle *c = page_cstyle(p, n); if (c && (c->position == POS_ABSOLUTE || c->position == POS_FIXED)) return 1;
    for (uint32_t a = dom_composed_parent(&p->d, n); a && dom_node_kind(&p->d, a) == DOM_ELEMENT; a = dom_composed_parent(&p->d, a)) {
        const cstyle *ac = page_cstyle(p, a); if (!ac || ac->overflow == OV_VISIBLE || dom_node_atom(&p->d, a) == T_body || dom_node_atom(&p->d, a) == T_html || ac->display == D_INLINE) continue;
        if (a < p->nrects && p->rects[a].set) { const nrect *r = &p->rects[a]; if (x < r->x || y < r->y || x >= r->x + r->w || y >= r->y + r->h) return 0; }
    }
    return 1;
}
static int in_fixed(page *p, uint32_t n) {
    for (; n && dom_node_kind(&p->d, n) == DOM_ELEMENT; n = dom_composed_parent(&p->d, n)) { const cstyle *c = page_cstyle(p, n); if (c && c->position == POS_FIXED) return 1; }
    return 0;
}
uint32_t page_hit_test(page *p, int px, int py) {
    int scx, scy; page_scroll(p, &scx, &scy);
    if (!rects_ready(p)) return 0; uint32_t best = 0, n = dom_document_node(&p->d); int top = -0x7fffffff;
    for (;;) {
        uint32_t c = dom_first_child(&p->d, n);
        if (c) n = c; else { while (n && !dom_next_sibling(&p->d, n)) n = dom_parent(&p->d, n); if (!n) break; n = dom_next_sibling(&p->d, n); }
        if (n < p->nrects && p->rects[n].set) { const nrect *r = &p->rects[n]; const cstyle *cs = page_cstyle(p, n); int fx = (scx || scy) && in_fixed(p, n), x = px - (fx ? scx : 0), y = py - (fx ? scy : 0); if (x >= r->x && y >= r->y && x < r->x + r->w && y < r->y + r->h && (!cs || (cs->visibility == VIS_VISIBLE && !cs->pointer_none)) && not_clipped(p, n, x, y)) { int l = hit_layer(p, n); if (l >= top) { top = l; best = n; } } }
    }
    return best;
}
int page_image_size(page *p, const char *src, int *w, int *h) { return cb_image_size(p, 0, src, w, h); }
int page_is_framed(const page *p) { return p->parent != 0; }
int page_busy(page *p) {
    while (p->parent) p = p->parent;
    if (p->js_stop) return 1;
    if (!p->o.on_busy) return 0;
    uint64_t now = plat_now_ms(); if (now - p->busy_at < 50) return 0; p->busy_at = now;
    return p->js_stop = p->o.on_busy(p->o.ui) != 0;
}
uint32_t page_ops_limit(page *p) { return p->o.js_ops_limit ? p->o.js_ops_limit : 50u * 1000 * 1000; }
const char *page_user_agent(page *p) { if (ua_override()) return ua_override(); return agent(p) ? agent(p) : "Mozilla/5.0 (compatible; Parallax)"; }
static void cookie_scope(page *p, char *host, size_t hcap, char *path, size_t pcap, int *https) {
    const char *u = origin_url(p); *https = !strncasecmp(u, "https:", 6); host[0] = 0; snprintf(path, pcap, "/");
    url pu; url_init(&pu); if (is_net(u) && url_parse(&pu, 0, u)) { snprintf(host, hcap, "%s", strbuf_cstr(&pu.host)); if (pu.path.len) snprintf(path, pcap, "%s", strbuf_cstr(&pu.path)); } url_free(&pu);
}
const char *page_cookie_get(page *p) {
    char host[256], path[1024]; int https; cookie_scope(p, host, sizeof host, path, sizeof path, &https); cookie_jar *j = jar_of(p); strbuf *t = &top_of(p)->cookie_text;
    strbuf_truncate(t, 0); cookie_header(j, host, path, https, 1, now_s(), t); return t->len ? strbuf_cstr(t) : "";
}
void page_cookie_set(page *p, const char *s) {
    char host[256], path[1024]; int https; cookie_scope(p, host, sizeof host, path, sizeof path, &https); cookie_store(jar_of(p), s, host, path, https, 1, now_s());
}
void page_ui_alert(page *p, const char *m) { if (p->o.on_alert) p->o.on_alert(p->o.ui, m); else { plat_log("[alert]"); plat_log(m); } }
int page_ui_confirm(page *p, const char *m) { return p->o.on_confirm ? p->o.on_confirm(p->o.ui, m) : 0; }
int page_ui_prompt(page *p, const char *m, const char *d, char *out, int cap) { return p->o.on_prompt ? p->o.on_prompt(p->o.ui, m, d, out, cap) : 0; }
char *page_fetch_text(page *p, const char *ref, uint32_t *len) {
    char *abs_ = abs_url(p, ref); if (!abs_) return 0;
    const tcache *t = text_get(p, abs_); free(abs_); if (!t || !t->data) return 0;
    const char *cs = strstr(t->ct, "charset="); strbuf u; strbuf_init(&u, MEM_PARSE); if (!charset_decode_page(t->data, t->len, cs ? cs + 8 : 0, &u, 0)) { strbuf_free(&u); return 0; }
    char *r = malloc((size_t)u.len + 1); if (r) { memcpy(r, strbuf_cstr(&u), u.len); r[u.len] = 0; *len = u.len; } strbuf_free(&u); return r;
}
void page_submit_form(page *p, uint32_t form, uint32_t submitter) {
    if (!p->js) return; const char *action = dom_get_attribute(&p->d, form, "action"), *method = dom_get_attribute(&p->d, form, "method"); int post = method && !strcasecmp(method, "post");
    const char *enc = dom_get_attribute(&p->d, form, "enctype"); int multi = post && enc && !strcasecmp(enc, "multipart/form-data");
    char boundary[48]; snprintf(boundary, sizeof boundary, "----we%08x%08x", (unsigned)plat_now_ms(), (unsigned)(uintptr_t)p * 2654435761u);
    snprintf(p->nav_ctype, sizeof p->nav_ctype, "%s%s", multi ? "multipart/form-data; boundary=" : "application/x-www-form-urlencoded", multi ? boundary : "");
    strbuf data; strbuf_init(&data, MEM_NET); jsx_form_data(p->js, form, submitter, multi ? boundary : 0, &data);
    strbuf o; strbuf_init(&o, MEM_NET); if (!url_resolve(p->base, action && *action ? action : p->url, &o)) strbuf_append_cstr(&o, p->url);
    snprintf(p->nav_url, sizeof p->nav_url, "%s", strbuf_cstr(&o)); strbuf_free(&o); strbuf_truncate(&p->nav_body, 0);
    if (post) strbuf_append(&p->nav_body, strbuf_cstr(&data), data.len);
    else { p->nav_url[strcspn(p->nav_url, "?#")] = 0; size_t l = strlen(p->nav_url); snprintf(p->nav_url + l, sizeof p->nav_url - l, "?%s", strbuf_cstr(&data)); }
    p->nav_post = post; p->nav_pending = 1; strbuf_free(&data);
    const char *tg = dom_get_attribute(&p->d, form, "target"); snprintf(p->nav_target, sizeof p->nav_target, "%s", tg ? tg : "");
}
void page_doc_open(page *p) { (void)p; }
void page_doc_close(page *p, const char *html, uint32_t len) {
    uint32_t root = 0, body = 0; for (uint32_t c = dom_first_child(&p->d, dom_document_node(&p->d)); c; c = dom_next_sibling(&p->d, c)) if (dom_node_kind(&p->d, c) == DOM_ELEMENT) root = c;
    for (uint32_t c = root ? dom_first_child(&p->d, root) : 0; c; c = dom_next_sibling(&p->d, c)) if (dom_node_atom(&p->d, c) == T_body) body = c;
    if (!body) return; uint32_t fr = html_parse_fragment_utf8(&p->d, T_body, html, len); if (!fr) return; uint32_t c;
    while ((c = dom_first_child(&p->d, body))) dom_remove(&p->d, c);
    while ((c = dom_first_child(&p->d, fr))) { dom_remove(&p->d, c); dom_append(&p->d, body, c); }
    page_mark_dirty(p);
}
static void take_nav(page *p) {
    if (p->js && p->js->pending_nav && p->nav_pending) {
        size_t a = strcspn(p->js->nav_url, "#"), b = strcspn(p->url, "#"); if (p->js->nav_url[a] == '#' && a == b && !strncmp(p->js->nav_url, p->url, a)) p->js->pending_nav = 0; }
    if (p->js && p->js->pending_nav) { p->js->pending_nav = 0; snprintf(p->nav_url, sizeof p->nav_url, "%s", p->js->nav_url); p->nav_post = 0; p->nav_pending = 1; snprintf(p->nav_target, sizeof p->nav_target, "%s", p->js->nav_target); p->js->nav_target[0] = 0; }
}
static page *nav_dest(page *p) {
    const char *t = p->nav_target; if (!*t || !strcasecmp(t, "_self")) return p;
    page *top = p; while (top->parent) top = top->parent;
    if (!strcasecmp(t, "_top")) return top; if (!strcasecmp(t, "_parent")) return p->parent ? p->parent : p; if (!strcasecmp(t, "_blank")) return p;
    page *f = find_frame(top, t); return f ? f : p;
}
static page *nav_source(page *p) {
    take_nav(p); if (p->nav_pending) return p;
    for (int i = 0; i < p->nframes; i++) { page *s = nav_source(p->frames[i].pg); if (s) return s; }
    return 0;
}
const char *page_pending_url(page *p, const char **body) { if (p->js && p->js->nav_delta) { int t = p->hpos + p->js->nav_delta; if (t >= 0 && t < p->nhist) return p->hist[t]; }
    page *s = nav_source(p); if (!s) return 0; if (body) *body = s->nav_post ? strbuf_cstr(&s->nav_body) : 0; return s->nav_url; }
static int go(page *dst, const char *from, const char *u, const char *post, uint32_t plen, const char *ctype) {
    size_t a = strcspn(u, "#"), b = strcspn(dst->url, "#"); if (!post && u[a] == '#' && a == b && !strncmp(u, dst->url, a)) { char old[4096]; snprintf(old, sizeof old, "%s", dst->url); snprintf(dst->url, sizeof dst->url, "%s", u); hist_push(dst, u); scroll_fragment(dst); if (dst->js && strcmp(old, u)) jsx_fire_hashchange(dst->js, old, u); return 0; }
    if (is_net(from) && !strncasecmp(u, "file:", 5)) return 0;
    if (post && is_net(u)) return nav_begin(dst, u, ctype, post, plen);
    int ok = page_load(dst, u); if (ok && !dst->nav && strchr(u, '#')) { snprintf(dst->url, sizeof dst->url, "%s", u); scroll_fragment(dst); } return ok;
}
void page_drop_pending(page *p) {
    if (p->js) p->js->nav_delta = 0;
    page *s = nav_source(p); if (s) { s->nav_pending = 0; s->nav_target[0] = 0; }
}
static int page_follow_impl(page *p) {
    if (p->js && p->js->nav_delta) { int d = p->js->nav_delta; p->js->nav_delta = 0; return page_history(p, d); }
    page *s = nav_source(p); if (!s) return 0; s->nav_pending = 0; page *dst = nav_dest(s);
    char u[4096], from[4096]; snprintf(u, sizeof u, "%s", s->nav_url); snprintf(from, sizeof from, "%s", s->url); s->nav_target[0] = 0;
    strbuf body; strbuf_init(&body, MEM_NET); int post = s->nav_post; if (post) strbuf_append(&body, strbuf_cstr(&s->nav_body), s->nav_body.len);
    char ctype[96]; snprintf(ctype, sizeof ctype, "%s", s->nav_ctype);
    int r = go(dst, from, u, post ? strbuf_cstr(&body) : 0, body.len, ctype); strbuf_free(&body); return r;
}
static int page_click_node_impl(page *p, uint32_t node) { if (!p->js) return 0; return jsx_dispatch(p->js, node, "click", 0, 0, 0, 0, 0); }
static int area_coords(const char *s, double *v, int max, double w, double h) {
    int n = 0; while (s && *s && n < max) { while (*s && (isspace((unsigned char)*s) || *s == ',')) s++; if (!*s) break; char *e; double x = strtod(s, &e); if (e == s) break; s = e; if (*s == '%') { x = x * (n & 1 ? h : w) / 100.0; s++; } v[n++] = x; while (*s && *s != ',' && !isspace((unsigned char)*s)) s++; }
    return n;
}
static int area_hit(const char *shape, const double *v, int n, double x, double y) {
    if (!strcasecmp(shape, "default")) return 1;
    if (!strncasecmp(shape, "circ", 4)) return n >= 3 && (x - v[0]) * (x - v[0]) + (y - v[1]) * (y - v[1]) <= v[2] * v[2];
    if (!strncasecmp(shape, "poly", 4)) { int in = 0, m = n / 2; if (m < 3) return 0; for (int i = 0, j = m - 1; i < m; j = i++) { double xi = v[2 * i], yi = v[2 * i + 1], xj = v[2 * j], yj = v[2 * j + 1]; if ((yi > y) != (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi) in = !in; } return in; }
    if (n < 4) return 0; double x0 = v[0] < v[2] ? v[0] : v[2], x1 = v[0] < v[2] ? v[2] : v[0], y0 = v[1] < v[3] ? v[1] : v[3], y1 = v[1] < v[3] ? v[3] : v[1]; return x >= x0 && x < x1 && y >= y0 && y < y1;
}
static uint32_t map_area(page *p, uint32_t img, double x, double y, double w, double h) {
    const char *um = dom_get_attribute(&p->d, img, "usemap"); if (!um || !*um) return 0; const char *name = strchr(um, '#'); name = name ? name + 1 : um;
    uint32_t map = 0; for (uint32_t i = 1; i <= p->d.nodes.high && !map; i++) if (dom_node_kind(&p->d, i) == DOM_ELEMENT && dom_node_atom(&p->d, i) == T_map) { const char *n = dom_get_attribute(&p->d, i, "name"), *id = dom_get_attribute(&p->d, i, "id"); if ((n && !strcasecmp(n, name)) || (id && !strcmp(id, name))) map = i; }
    if (!map) return 0; uint32_t n = map;
    for (;;) {
        uint32_t c = dom_first_child(&p->d, n); if (c) n = c; else { while (n != map && !dom_next_sibling(&p->d, n)) n = dom_parent(&p->d, n); if (n == map) return 0; n = dom_next_sibling(&p->d, n); }
        if (dom_node_kind(&p->d, n) != DOM_ELEMENT || dom_node_atom(&p->d, n) != T_area) continue;
        double v[128]; int nv = area_coords(dom_get_attribute(&p->d, n, "coords"), v, 128, w, h); const char *sh = dom_get_attribute(&p->d, n, "shape");
        if (area_hit(sh ? sh : "rect", v, nv, x, y)) return n;
    }
}
static uint32_t element_at(page *p, int x, int y) {
    uint32_t n = page_hit_test(p, x, y); if (!n) return 0;
    if (dom_node_atom(&p->d, n) == T_img) { double r[4]; if (page_node_rect(p, n, r)) { uint32_t a = map_area(p, n, x - r[0], y - r[1], r[2], r[3]); if (a) n = a; } }
    return n;
}
static void chain_flag(page *p, uint32_t n, uint32_t flag, int on) { for (; n && dom_node_kind(&p->d, n) == DOM_ELEMENT; n = dom_composed_parent(&p->d, n)) dom_node_set_flag(&p->d, n, flag, on); }
static void state_changed(page *p, uint32_t n, uint16_t pc) {
    if (p->dirty) return; if (!p->have_s) { page_mark_dirty(p); return; }
    for (; n && dom_node_kind(&p->d, n) == DOM_ELEMENT; n = dom_composed_parent(&p->d, n)) if (cs_state_matters(&p->s, &p->d, n, pc)) { page_mark_dirty(p); return; }
}
page *page_select_at(page *p, int x, int y, uint32_t *node, int rect[4]) {
    frames_update(p);
    for (int i = p->nframes - 1; i >= 0; i--) { pframe *f = &p->frames[i]; if (x >= f->x && y >= f->y && x < f->x + f->w && y < f->y + f->h) { int sx = 0, sy = 0; page_scroll(f->pg, &sx, &sy);
            page *r = page_select_at(f->pg, x - f->x + sx, y - f->y + sy, node, rect); if (r) { rect[0] += f->x - sx; rect[1] += f->y - sy; } return r; } }
    uint32_t n = element_at(p, x, y); double r[4]; if (!n || dom_node_atom(&p->d, n) != T_select || !p->js) return 0;
    const char *sz = dom_get_attribute(&p->d, n, "size"); if (dom_get_attribute(&p->d, n, "disabled") || dom_get_attribute(&p->d, n, "multiple") || (sz && atoi(sz) > 1) || !page_node_rect(p, n, r)) return 0;
    *node = n; rect[0] = (int)r[0]; rect[1] = (int)r[1]; rect[2] = (int)r[2]; rect[3] = (int)r[3]; return p;
}
static int page_has(page *p, const page *q) { if (p == q) return 1; for (int i = 0; i < p->nframes; i++) if (p->frames[i].pg && page_has(p->frames[i].pg, q)) return 1; return 0; }
int page_select_info(page *root, page *p, uint32_t node, int *current) {
    if (!page_has(root, p) || !p->js || !p->have_dom || dom_node_kind(&p->d, node) != DOM_ELEMENT || dom_node_atom(&p->d, node) != T_select) return 0;
    return jsx_select_info(p->js, node, current);
}
int page_select_label(page *p, uint32_t node, int i, char *out, int cap) { return jsx_select_label(p->js, node, i, out, cap); }
void page_select_pick(page *p, uint32_t node, int i) { jsx_select_pick(p->js, node, i); }
static const cstyle *field_geom(page *p, uint32_t n, lu *width, int *height, int org[2], int *multi) {
    double r[4]; if (!page_node_rect(p, n, r)) return 0;
    for (uint32_t i = 1; i <= p->L.boxes.high; i++) { const lbox *b = lb_box(&p->L, i); if (!b || b->node != n || b->type != BT_REPLACED) continue;
        *width = b->w; *height = (int)(b->h / 64); org[0] = (int)r[0] + (int)((b->bl + b->pl) / 64); org[1] = (int)r[1] + (int)((b->bt + b->pt) / 64); *multi = dom_node_atom(&p->d, n) == T_textarea; return cs_style(&p->s, b->style); }
    return 0;
}
static uint32_t field_offset_at(page *p, uint32_t n, int x, int y) {
    lu w; int h, org[2], multi; const cstyle *c = field_geom(p, n, &w, &h, org, &multi); char *v = c ? jsx_control_get(p->js, n) : 0; if (!v) return 0;
    uint32_t caret = 0, anchor = 0; int focused = jsx_field_sel(p->js, n, &caret, &anchor); const char *ty = dom_get_attribute(&p->d, n, "type"); uint32_t r;
    if (ty && !strcasecmp(ty, "password")) {
        size_t chars = 0; for (char *q = v; *q; q++) if (((unsigned char)*q & 0xc0) != 0x80) chars++;
        char stars[512]; if (chars > 511) chars = 511; memset(stars, '*', chars); stars[chars] = 0; uint32_t k = rd_offset_at(c, stars, (uint32_t)chars, x - org[0]), i = 0;
        while (v[i] && k) { i++; while (((unsigned char)v[i] & 0xc0) == 0x80) i++; k--; } r = i;
    } else r = rd_field_offset(c, v, multi, w, h, focused, caret, x - org[0], y - org[1]);
    free(v); return r;
}
uint32_t page_field_line_move(page *p, uint32_t n, const char *value, uint32_t caret, int dir) {
    lu w; int h, org[2], multi; const cstyle *c = field_geom(p, n, &w, &h, org, &multi); return c ? rd_field_line_move(c, value, w, caret, dir) : caret;
}
typedef struct { uint32_t frag, box; double x, y, w, h; } trun;
static void run_cb(void *ctx, uint32_t frag, uint32_t box, double x, double y, double w, double h) {
    trun *t = vec_push((vec *)ctx, sizeof(trun)); if (t) { t->frag = frag; t->box = box; t->x = x; t->y = y; t->w = w; t->h = h; }
}
static void sel_clear(page *p) { if (p->sel_on) p->repaint = 1; p->sel_on = 0; }
static int sel_hit(page *p, int x, int y, uint32_t *run, uint32_t *off) {
    vec v; vec_init(&v, MEM_PAINT); lb_text_runs(&p->L, run_cb, &v); const trun *t = (const void *)v.data; double best = 1e18; int bi = -1;
    for (uint32_t i = 0; i < v.len; i++) { double dy = y < t[i].y ? t[i].y - y : y >= t[i].y + t[i].h ? y - (t[i].y + t[i].h) + 1 : 0, dx = x < t[i].x ? t[i].x - x : x > t[i].x + t[i].w ? x - (t[i].x + t[i].w) : 0, d = dy * 100000 + dx; if (d < best) { best = d; bi = (int)i; } }
    if (bi >= 0) { const lfrag *f = vec_at(&p->L.frags, sizeof(lfrag), t[bi].frag); const cstyle *c = cs_style(&p->s, f->style ? f->style : lb_box(&p->L, t[bi].box)->style);
        *run = (uint32_t)bi; *off = y < t[bi].y ? 0 : y >= t[bi].y + t[bi].h ? f->len : rd_offset_at(c, (const char *)p->L.text.data + f->off, f->len, (int)(x - t[bi].x)); }
    vec_free(&v, sizeof(trun)); return bi >= 0;
}
static int sel_bounds(const page *p, uint32_t *r0, uint32_t *o0, uint32_t *r1, uint32_t *o1) {
    if (!p->sel_on) return 0; int fwd = p->sel_a < p->sel_f || (p->sel_a == p->sel_f && p->sel_ao <= p->sel_fo);
    *r0 = fwd ? p->sel_a : p->sel_f; *o0 = fwd ? p->sel_ao : p->sel_fo; *r1 = fwd ? p->sel_f : p->sel_a; *o1 = fwd ? p->sel_fo : p->sel_ao; return *r0 != *r1 || *o0 != *o1;
}
static void sel_prepare(page *p) {
    free(p->sel_map); p->sel_map = 0; p->sel_nmap = 0; uint32_t r0, o0, r1, o1; if (!sel_bounds(p, &r0, &o0, &r1, &o1)) return;
    vec v; vec_init(&v, MEM_PAINT); lb_text_runs(&p->L, run_cb, &v); const trun *t = (const void *)v.data;
    uint32_t n = p->L.frags.len; p->sel_map = calloc((size_t)n * 2 + 2, sizeof(uint32_t)); if (p->sel_map) { p->sel_nmap = n;
        for (uint32_t i = r0; i <= r1 && i < v.len; i++) { const lfrag *f = vec_at(&p->L.frags, sizeof(lfrag), t[i].frag); uint32_t a = i == r0 ? o0 : 0, b = i == r1 ? o1 : f->len; if (b > f->len) b = f->len; p->sel_map[2 * t[i].frag] = a; p->sel_map[2 * t[i].frag + 1] = b; } }
    vec_free(&v, sizeof(trun));
}
static int cb_text_selection(void *ctx, uint32_t frag, uint32_t *from, uint32_t *to) { page *p = ctx; if (!p->sel_map || frag >= p->sel_nmap) return 0; *from = p->sel_map[2 * frag]; *to = p->sel_map[2 * frag + 1]; return *to > *from; }
static int cb_list_top(void *ctx, uint32_t node) { page *p = ctx; for (int i = 0; i < p->nscroll; i++) if (p->scrolls[i].node == node) return p->scrolls[i].y; return 0; }
static const char *cb_file_name(void *ctx, uint32_t node) { page *p = ctx; return p->js ? jsx_file_name(p->js, node) : 0; }
static int list_rows(page *p, uint32_t n) {
    if (dom_node_kind(&p->d, n) != DOM_ELEMENT || dom_node_atom(&p->d, n) != T_select) return 0; const char *sz = dom_get_attribute(&p->d, n, "size"); int s = sz ? atoi(sz) : 0;
    return s > 1 ? s : dom_get_attribute(&p->d, n, "multiple") ? 4 : 0;
}
static void list_set_top(page *p, uint32_t n, int top) {
    int cnt = jsx_select_info(p->js, n, 0), rows = list_rows(p, n); if (top > cnt - rows) top = cnt - rows; if (top < 0) top = 0;
    for (int i = 0; i < p->nscroll; i++) if (p->scrolls[i].node == n) { if (p->scrolls[i].y != top) { p->scrolls[i].y = top; p->repaint = 1; } return; }
    if (!top) return; struct elscroll *q = realloc(p->scrolls, (size_t)(p->nscroll + 1) * sizeof *q); if (!q) return; p->scrolls = q; q[p->nscroll].node = n; q[p->nscroll].x = 0; q[p->nscroll].y = top; p->nscroll++; p->repaint = 1;
}
static int cb_control_caret(void *ctx, uint32_t node, uint32_t *caret, uint32_t *anchor) { page *p = ctx; return p->js && jsx_field_sel(p->js, node, caret, anchor); }
static void sel_text(page *p, strbuf *out) {
    uint32_t r0, o0, r1, o1; if (!rects_ready(p) || !sel_bounds(p, &r0, &o0, &r1, &o1)) return;
    vec v; vec_init(&v, MEM_PAINT); lb_text_runs(&p->L, run_cb, &v); const trun *t = (const void *)v.data;
    for (uint32_t i = r0; i <= r1 && i < v.len; i++) { const lfrag *f = vec_at(&p->L.frags, sizeof(lfrag), t[i].frag); uint32_t a = i == r0 ? o0 : 0, b = i == r1 ? o1 : f->len; if (b > f->len) b = f->len;
        if (i > r0) { if (t[i].y >= t[i - 1].y + t[i - 1].h / 2 || t[i].y + t[i].h / 2 <= t[i - 1].y) strbuf_append(out, "\n", 1); else if (t[i].x - (t[i - 1].x + t[i - 1].w) > 2) strbuf_append(out, " ", 1); }
        if (b > a) strbuf_append(out, (const char *)p->L.text.data + f->off + a, b - a); }
    vec_free(&v, sizeof(trun));
}
char *page_selected_text(page *p, int cut) {
    page *f = focus_page(p); if (f->js && f->js->focus) { char *s = jsx_field_selected(f->js, cut); if (s) return s; }
    strbuf o; strbuf_init(&o, MEM_PAINT); sel_text(p, &o); for (int i = 0; !o.len && i < p->nframes; i++) sel_text(p->frames[i].pg, &o);
    char *r = o.len ? strdup(strbuf_cstr(&o)) : 0; strbuf_free(&o); return r;
}
void page_select_all(page *p) {
    if (!rects_ready(p)) return; vec v; vec_init(&v, MEM_PAINT); lb_text_runs(&p->L, run_cb, &v); const trun *t = (const void *)v.data;
    if (v.len) { const lfrag *f = vec_at(&p->L.frags, sizeof(lfrag), t[v.len - 1].frag); p->sel_on = 1; p->sel_a = 0; p->sel_ao = 0; p->sel_f = v.len - 1; p->sel_fo = f->len; p->sel_frags = p->L.frags.len; p->repaint = 1; }
    vec_free(&v, sizeof(trun));
}
static int is_input_type(page *p, uint32_t n, const char *type) {
    if (!n || dom_node_kind(&p->d, n) != DOM_ELEMENT || dom_node_atom(&p->d, n) != T_input) return 0;
    const char *t = dom_get_attribute(&p->d, n, "type"); return t && !strcasecmp(t, type) && !dom_get_attribute(&p->d, n, "disabled");
}
static double attr_double(page *p, uint32_t n, const char *name, double def) {
    const char *s = dom_get_attribute(&p->d, n, name); if (!s) return def; char *end; double v = strtod(s, &end); return end == s || v != v ? def : v;
}
static void range_set(page *p, uint32_t n, int x, int steps) {
    double lo = attr_double(p, n, "min", 0), hi = attr_double(p, n, "max", 100), step = attr_double(p, n, "step", 1); if (hi < lo) hi = lo; if (!(step > 0)) step = 1;
    double v = lo + (hi - lo) / 2; char *now = jsx_control_get(p->js, n);
    if (now && *now) { char *end; double w = strtod(now, &end); if (end != now && w == w) v = w; }
    double before = v, r[4];
    if (steps) v += steps * step;
    else if (page_node_rect(p, n, r) && r[2] > 14) v = lo + (x - r[0] - 7) / (r[2] - 14) * (hi - lo);
    v = lo + floor((v - lo) / step + 0.5) * step; if (v > hi) v = hi; if (v < lo) v = lo;
    int same = v == before && now && *now; free(now);
    if (same) return;
    char text[32]; snprintf(text, sizeof text, "%.10g", v); jsx_control_set(p->js, n, text); page_mark_dirty(p); jsx_dispatch(p->js, n, "input", 0, 0, 0, 0, 0);
}
static void colour_choose(page *p, uint32_t n) {
    char *now = jsx_control_get(p->js, n); char out[64] = "";
    if (page_ui_prompt(p, "Colour (#rrggbb)", now && *now ? now : "#000000", out, sizeof out) && out[0] == '#' && strlen(out) == 7 && strspn(out + 1, "0123456789abcdefABCDEF") == 6) {
        jsx_control_set(p->js, n, out); page_mark_dirty(p); jsx_dispatch(p->js, n, "input", 0, 0, 0, 0, 0); jsx_dispatch(p->js, n, "change", 0, 0, 0, 0, 0);
    }
    free(now);
}
static void page_pointer_impl(page *p, int type, int x, int y) { input_seen();
    frames_update(p);
    for (int i = p->nframes - 1; i >= 0; i--) { pframe *f = &p->frames[i]; if (x >= f->x && y >= f->y && x < f->x + f->w && y < f->y + f->h) { int sx = 0, sy = 0; page_scroll(f->pg, &sx, &sy); page_pointer(f->pg, type, x - f->x + sx, y - f->y + sy); frames_update(p); return; } }
    if (!p->js) return; uint32_t n = element_at(p, x, y); int sx, sy; page_scroll(p, &sx, &sy); int cx = x - sx, cy = y - sy;
    if (p->hover && dom_node_kind(&p->d, p->hover) != DOM_ELEMENT) p->hover = 0;
    if (n != p->hover) {
        uint32_t old = p->hover; p->hover = n; if (old) { chain_flag(p, old, DOM_F_HOVER, 0); jsx_dispatch(p->js, old, "mouseout", cx, cy, 0, 0, 0); }
        if (n && p->hover == n) { chain_flag(p, n, DOM_F_HOVER, 1); jsx_dispatch(p->js, n, "mouseover", cx, cy, 0, 0, 0); }
        state_changed(p, old, PC_HOVER); state_changed(p, n, PC_HOVER);
    }
    if (!n || !p->js) { if (type == 2 && p->active) { chain_flag(p, p->active, DOM_F_ACTIVE, 0); state_changed(p, p->active, PC_ACTIVE); p->active = 0; } return; }
    if (type == 0) { jsx_dispatch(p->js, n, "mousemove", cx, cy, 0, 0, 0);
        if (p->drag == 3 && p->down_on && is_input_type(p, p->down_on, "range")) { range_set(p, p->down_on, x, 0); return; }
        uint32_t c, a; if (p->drag == 1 && p->js->focus && jsx_field_sel(p->js, p->js->focus, &c, &a) && rects_ready(p)) { uint32_t o = field_offset_at(p, p->js->focus, x, y); if (o != c) jsx_field_set_sel(p->js, o, a); }
        else if (p->drag == 2 && p->sel_on && rects_ready(p) && p->L.frags.len == p->sel_frags) { uint32_t r, o; if (sel_hit(p, x, y, &r, &o) && (r != p->sel_f || o != p->sel_fo)) { p->sel_f = r; p->sel_fo = o; p->repaint = 1; } } }
    else if (type == 1) {
        p->down_on = p->active = n; chain_flag(p, n, DOM_F_ACTIVE, 1); state_changed(p, n, PC_ACTIVE);
        sel_clear(p); p->drag = 0;
        if (jsx_dispatch(p->js, n, "mousedown", cx, cy, 0, 0, 0)) {
            uint32_t f = jsx_focusable_ancestor(p->js, n), c, a; jsx_set_focus(p->js, f);
            if (is_input_type(p, n, "range")) { p->drag = 3; range_set(p, n, x, 0); return; }
            double lr[4]; if (list_rows(p, n) && !dom_get_attribute(&p->d, n, "disabled") && page_node_rect(p, n, lr)) { const cstyle *cs = page_cstyle(p, n); if (cs) { int rh = (int)(lb_font_lh(cs) / 64) + 2; if (y >= (int)lr[1] + 1) jsx_list_click(p->js, n, (y - (int)lr[1] - 1) / rh + cb_list_top(p, n), p->mods); } }
            if (f && jsx_field_sel(p->js, f, &c, &a) && rects_ready(p)) { uint32_t o = field_offset_at(p, f, x, y); jsx_field_set_sel(p->js, o, o); p->drag = 1; }
            else { uint32_t t = dom_node_atom(&p->d, n); if (t != T_select && t != T_input && t != T_button && rects_ready(p) && sel_hit(p, x, y, &p->sel_a, &p->sel_ao)) { p->sel_f = p->sel_a; p->sel_fo = p->sel_ao; p->sel_frags = p->L.frags.len; p->sel_on = 1; p->drag = 2; } }
        }
    } else {
        if (p->active && dom_node_kind(&p->d, p->active) == DOM_ELEMENT) { chain_flag(p, p->active, DOM_F_ACTIVE, 0); state_changed(p, p->active, PC_ACTIVE); } p->active = 0;
        uint32_t d = p->down_on; p->down_on = 0; int dragged = 0; uint32_t r0, o0, r1, o1; p->drag = 0;
        if (sel_bounds(p, &r0, &o0, &r1, &o1)) { for (uint32_t a = n; a && dom_node_kind(&p->d, a) == DOM_ELEMENT; a = dom_composed_parent(&p->d, a)) if (dom_node_atom(&p->d, a) == T_a && dom_get_attribute(&p->d, a, "href")) dragged = 1; } else p->sel_on = 0;
        jsx_dispatch(p->js, n, "mouseup", cx, cy, 0, 0, 0);
        if (d && is_input_type(p, d, "range")) jsx_dispatch(p->js, d, "change", 0, 0, 0, 0, 0);
        if (d == n && is_input_type(p, n, "color")) colour_choose(p, n);
        if (d == n && !dragged && jsx_dispatch(p->js, n, "click", cx, cy, 0, 0, 0) && is_media_el(p, n)) media_click(p, n, x, y);
    }
}
static void page_click_impl(page *p, int x, int y) { input_seen(); page_pointer(p, 1, x, y); page_pointer(p, 2, x, y); }
static int focus_editable(page *p) {
    uint32_t n = p->js ? p->js->focus : 0; if (!n || dom_node_kind(&p->d, n) != DOM_ELEMENT) return 0;
    uint32_t t = dom_node_atom(&p->d, n); if (dom_get_attribute(&p->d, n, "disabled") || dom_get_attribute(&p->d, n, "readonly")) return 0;
    if (t == T_textarea) return 1; if (t != T_input) { const char *ce = dom_get_attribute(&p->d, n, "contenteditable"); return ce && strcasecmp(ce, "false"); }
    static const char *const not_text[] = { "button", "submit", "reset", "checkbox", "radio", "image", "file", "range", "color", "hidden" };
    const char *ty = dom_get_attribute(&p->d, n, "type"); for (size_t i = 0; ty && i < sizeof not_text / sizeof *not_text; i++) if (!strcasecmp(ty, not_text[i])) return 0;
    return 1;
}
int page_editing(page *p) {
    for (int i = 0; i < p->nframes; i++) if (page_editing(p->frames[i].pg)) return 1;
    return focus_editable(p);
}
void page_set_options(page *p, const page_opts *o) {
    uint32_t max = p->o.img_max_px; size_t budget = p->o.img_budget; p->o = *o; if (!p->o.img_max_px) p->o.img_max_px = max; if (!p->o.img_budget) p->o.img_budget = budget;
    for (int i = 0; i < p->nframes; i++) page_set_options(p->frames[i].pg, o);
}
static page *focus_page(page *p) { for (int i = 0; i < p->nframes; i++) { page *f = focus_page(p->frames[i].pg); if (f->js && f->js->focus) return f; } return p; }
static int page_key_impl(page *p, int keycode, int ch, int mods, int down) {
    input_seen();
    page *f = focus_page(p); if (!f->js) return 0; int r = jsx_key(f->js, keycode, ch, mods, down); uint32_t n = f->js->focus;
    if (down && keycode >= 37 && keycode <= 40 && !mods && is_input_type(f, n, "range")) { range_set(f, n, 0, keycode == 37 || keycode == 40 ? -1 : 1); jsx_dispatch(f->js, n, "change", 0, 0, 0, 0, 0); return 1; }
    int rows = n && (keycode == 38 || keycode == 40) ? list_rows(f, n) : 0;
    if (rows) { int cur = 0; jsx_select_info(f->js, n, &cur); int top = cb_list_top(f, n); if (cur < top) list_set_top(f, n, cur); else if (cur >= top + rows) list_set_top(f, n, cur - rows + 1); }
    return r;
}
void page_set_modifiers(page *p, int mods) { p->mods = mods; for (int i = 0; i < p->nframes; i++) page_set_modifiers(p->frames[i].pg, mods); }
page *page_file_at(page *p, int x, int y, uint32_t *node) {
    for (int i = p->nframes - 1; i >= 0; i--) { pframe *f = &p->frames[i]; if (x >= f->x && y >= f->y && x < f->x + f->w && y < f->y + f->h) { int sx = 0, sy = 0; page_scroll(f->pg, &sx, &sy); return page_file_at(f->pg, x - f->x + sx, y - f->y + sy, node); } }
    uint32_t n = element_at(p, x, y); const char *t = n && dom_node_kind(&p->d, n) == DOM_ELEMENT && dom_node_atom(&p->d, n) == T_input ? dom_get_attribute(&p->d, n, "type") : 0;
    if (!t || strcasecmp(t, "file") || !p->js || dom_get_attribute(&p->d, n, "disabled")) return 0;
    *node = n; return p;
}
void page_file_set(page *p, uint32_t node, const char *path) { if (p->js && dom_node_kind(&p->d, node) == DOM_ELEMENT) jsx_file_choose(p->js, node, path); }
int page_doc_width(const page *p) { return p->have_L ? (int)((p->L.doc_w + 63) / 64) : 0; }
static pframe *frame_at(page *p, int x, int y) { for (int i = p->nframes - 1; i >= 0; i--) { pframe *f = &p->frames[i]; if (x >= f->x && y >= f->y && x < f->x + f->w && y < f->y + f->h) return f; } return 0; }
static int wheel_in(page *p, int x, int y, int dx, int dy) {
    pframe *f = frame_at(p, x, y); int sx, sy, nx, ny; if (f) { page_scroll(f->pg, &sx, &sy); if (wheel_in(f->pg, x - f->x + sx, y - f->y + sy, dx, dy)) return 1; }
    if (!f && wheel_element(p, element_at(p, x, y), dx, dy)) return 1;
    page_scroll(p, &sx, &sy); page_set_scroll(p, sx + dx, sy + dy); page_scroll(p, &nx, &ny); if (nx == sx && ny == sy) return 0; p->scrolled = 1; return 1;
}
static void page_wheel_impl(page *p, int x, int y, int dx, int dy) { input_seen(); frames_update(p); wheel_in(p, x, y, dx, dy); }
int page_editable_at(page *p, int x, int y) {
    pframe *f = frame_at(p, x, y); if (f) { int sx, sy; page_scroll(f->pg, &sx, &sy); return page_editable_at(f->pg, x - f->x + sx, y - f->y + sy); }
    if (!p->have_dom || !focus_editable(p)) return 0;
    for (uint32_t n = element_at(p, x, y); n && dom_node_kind(&p->d, n) == DOM_ELEMENT; n = dom_composed_parent(&p->d, n)) if (n == p->js->focus) return 1;
    return 0;
}
int page_link_at(page *p, int x, int y, char *out, int cap) {
    pframe *f = frame_at(p, x, y); if (f) { int sx, sy; page_scroll(f->pg, &sx, &sy); return page_link_at(f->pg, x - f->x + sx, y - f->y + sy, out, cap); }
    if (!p->have_dom) return 0;
    for (uint32_t n = element_at(p, x, y); n && dom_node_kind(&p->d, n) == DOM_ELEMENT; n = dom_composed_parent(&p->d, n)) {
        uint32_t t = dom_node_atom(&p->d, n); const char *h = t == T_a || t == T_area ? dom_get_attribute(&p->d, n, "href") : 0;
        if (h) { char *a = abs_url(p, h); if (!a) return 0; snprintf(out, (size_t)cap, "%s", a); free(a); return 1; }
    }
    return 0;
}
int page_focus_rect(page *p, double r[4]) {
    for (int i = 0; i < p->nframes; i++) { pframe *f = &p->frames[i]; if (page_focus_rect(f->pg, r)) { int sx, sy; page_scroll(f->pg, &sx, &sy); r[0] += f->x - sx; r[1] += f->y - sy; return 1; } }
    if (!p->js || !p->js->focus || dom_node_kind(&p->d, p->js->focus) != DOM_ELEMENT) return 0;
    if (!page_node_rect(p, p->js->focus, r)) return 0;
    if (in_fixed(p, p->js->focus)) { int sx, sy; page_scroll(p, &sx, &sy); r[0] += sx; r[1] += sy; }
    return 1;
}
void page_scroll(const page *p, int *x, int *y) { *x = p->js ? p->js->scroll_x : 0; *y = p->js ? p->js->scroll_y : 0; }
void page_set_scroll(page *p, int x, int y) {
    if (!p->js) return; page_sync(p); int maxy = page_doc_height(p) - p->vh; if (y > maxy) y = maxy; if (y < 0) y = 0; int maxx = page_doc_width(p) - p->vw; if (x > maxx) x = maxx; if (x < 0) x = 0;
    if (x == p->js->scroll_x && y == p->js->scroll_y) return; p->js->scroll_x = x; p->js->scroll_y = y; jsx_dispatch(p->js, 0, "scroll", 0, 0, 0, 0, 0);
}
static void scroll_fragment(page *p) {
    const char *h = strchr(p->url, '#'); if (!h || !p->have_dom) return; h++; if (!*h) { page_set_scroll(p, 0, 0); return; }
    for (uint32_t i = 1; i <= p->d.nodes.high; i++) {
        if (dom_node_kind(&p->d, i) != DOM_ELEMENT) continue; const char *id = dom_get_attribute(&p->d, i, "id"), *nm = dom_node_atom(&p->d, i) == T_a ? dom_get_attribute(&p->d, i, "name") : 0;
        if ((id && !strcmp(id, h)) || (nm && !strcmp(nm, h))) { double r[4]; if (page_node_rect(p, i, r)) page_set_scroll(p, 0, (int)r[1]); return; }
    }
}
int page_needs_paint(const page *p) { if (p->dirty || p->repaint || p->scrolled || p->nrs) return 1; for (int i = 0; i < p->nframes; i++) if (page_needs_paint(p->frames[i].pg)) return 1; return 0; }
static int images_arrived(page *p, double ms) {
    if (!p->o.async || !p->pre) return 0;
    int open = 0; for (int i = 0; i < p->pre->n; i++) { fetch *f = p->pre->v[i]; if (!plat_flag_get(&f->done)) open++; else if (!f->seen) { f->seen = 1; if (!f->blocking) p->reflow |= f->sizes ? 2 : 4; } }
    if (!(p->reflow & 6)) return 0;
    p->reflow_at += ms;
    double wait = p->reflow & 2 ? 8.0 * p->reflow_cost : 0; if (wait < 200) wait = 200; if (wait > 4000) wait = 4000;
    if (open && p->reflow_at < wait) return 0;
    p->reflow_at = 0;
    if (p->reflow & 2) { p->reflow = 1; uint64_t t0 = plat_now_ms(); page_sync(p); p->reflow_cost = (unsigned)(plat_now_ms() - t0); }
    else { p->reflow &= ~4; p->repaint = 1; }
    return 1;
}
#define HOLD_AFTER_INPUT_MS 5000
#define HOLD_FROM_MS 24
#define HOLD_MAX_MS 500
static int may_hold(page *p, uint64_t now) {
    static int off = -1; if (off < 0) { const char *v = getenv("PARALLAX_NOTHROTTLE"); off = v && *v && strcmp(v, "0"); }
    if (off || now - g_input_ms < HOLD_AFTER_INPUT_MS || jsx_animating(p->js)) return 0;
    for (int i = 0; i < p->nmedia; i++) if (p->media[i].playing) return 0;
    return 1;
}
int page_quiet(const page *p) {
    if (!p->o.async || plat_now_ms() - g_input_ms < HOLD_AFTER_INPUT_MS || (p->js && jsx_animating(p->js))) return 0;
    for (int i = 0; i < p->nmedia; i++) if (p->media[i].playing) return 0;
    for (int i = 0; i < p->nframes; i++) if (!page_quiet(p->frames[i].pg)) return 0;
    return 1;
}
static int script_tick(page *p, double ms) {
    if (!p->js) return 0;
    if (!p->o.async) return jsx_tick(p->js, ms);
    uint64_t now = plat_now_ms();
    int slow = may_hold(p, now);
    if (slow && js_heap_bytes(p->js->J) > p->idle_heap + p->idle_heap / 4 + (4u << 20)) {
        js_gc(p->js->J); p->idle_heap = js_heap_bytes(p->js->J);
#ifdef __GLIBC__
        malloc_trim(0);
#endif
    }
    if (slow && g_hold_until > now + HOLD_FROM_MS) { p->held_ms += ms; return 0; }
    ms += p->held_ms; p->held_ms = 0;
    p->js->no_catch_up = slow && g_hold_until > now;
    double due = ms - p->js_cost; if (due < 1) due = 1; if (due > 250) due = 250;
    uint64_t t0 = plat_now_ms(); p->in_script++; int r = jsx_tick(p->js, due); p->in_script--; uint64_t t1 = plat_now_ms(); p->js_cost = (unsigned)(t1 - t0);
    g_hold_until = (g_hold_until > t0 ? g_hold_until : t0) + p->js_cost * 4ull; if (g_hold_until > t1 + HOLD_MAX_MS) g_hold_until = t1 + HOLD_MAX_MS;
    return r;
}
static int geometry_step(page *p);
static int page_tick_impl(page *p, double ms) { if (p->resized) { p->resized = 0; if (p->js) { page_sync(p); jsx_fire_resize(p->js); } } if (p->nmsg) { msgs_deliver(p); page_mark_dirty(p); } if (p->css_wait && sig_only(p) != p->sheet_sig) { p->css_wait = 0; page_mark_dirty(p); } if (p->font_wait && faces_arrived(p)) { p->font_wait = 0; page_mark_dirty(p); } uint64_t tk0 = plat_now_ms(); int r = script_tick(p, ms); uint64_t tk1 = plat_now_ms(); r |= geometry_step(p); uint64_t tk2 = plat_now_ms(); r |= media_tick(p, ms); uint64_t tk3 = plat_now_ms(); r |= images_arrived(p, ms); uint64_t tk4 = plat_now_ms();
    if (timing() && tk4 - tk0 >= 40) fprintf(stderr, "[tick] script %u geometry %u media %u images %u ms\n", (unsigned)(tk1 - tk0), (unsigned)(tk2 - tk1), (unsigned)(tk3 - tk2), (unsigned)(tk4 - tk3));
    if (ms > 0) { double before = p->clock_ms; p->clock_ms += ms; for (int i = 0; i < p->nimg; i++) if (p->imgs[i].ok && p->imgs[i].im.nframes > 1 && anim_frame(&p->imgs[i].im, before, 0) != anim_frame(&p->imgs[i].im, p->clock_ms, 0)) { p->repaint = 1; r = 1; } } for (int i = 0; i < p->nframes; i++) r |= page_tick(p->frames[i].pg, ms); frames_update(p); return r; }
double page_next_timer_ms(page *p) { double t = p->js && jsx_has_pending_timers(p->js) ? jsx_next_timer_ms(p->js) : -1;
    if (p->nmsg && p->js && !p->nav) t = 0;
    if (p->js && p->js->motion) { double m = p->rects_ok && p->mo_gen == p->geo_gen ? motion_next(p) : 0; if (m >= 0) { m -= p->js->now_ms; m = m < 16 && p->mo_gen == p->geo_gen && p->rects_ok ? (m < 0 ? 0 : m) : m < 16 ? 16 : m; if (p->nmo && (t < 0 || m < t)) t = m; } }
    if (p->js && (p->js->scroll_dirty || (p->js->geo_obs && (p->js->geo_pending || !p->rects_ok || p->js->scroll_y != p->geo_sy || p->js->scroll_x != p->geo_sx))) && (t < 0 || t > 16)) t = 16;
    if (t >= 0 && p->js && p->o.async && g_hold_until) { uint64_t now = plat_now_ms(); if (g_hold_until > now + HOLD_FROM_MS && may_hold(p, now) && t < (double)(g_hold_until - now - HOLD_FROM_MS)) t = (double)(g_hold_until - now - HOLD_FROM_MS); }
    for (int i = 0; i < p->nmedia; i++) if ((p->media[i].playing || p->media[i].events) && (t < 0 || t > 33)) t = 33;
    for (int i = 0; i < p->nimg; i++) { double nx = -1; if (p->imgs[i].ok) anim_frame(&p->imgs[i].im, p->clock_ms, &nx); if (nx >= 0 && (t < 0 || nx < t)) t = nx; }
    for (int i = 0; i < p->nframes; i++) { double c = page_next_timer_ms(p->frames[i].pg); if (c >= 0 && (t < 0 || c < t)) t = c; } return t; }
static int page_eval_impl(page *p, const char *src, char *out, int cap) {
    if (!p->js) return 0; JS *J = p->js->J; jv r; J->ops = 0; int e = js_run(J, src, (uint32_t)strlen(src), &r);
    if (out && cap) { out[0] = 0; if (e) js_exc_text(J, out, (uint32_t)cap); else js_to_cstr(J, r, out, (uint32_t)cap); }
    J->exc = JV_UNDEF; return !e;
}
dom_document *page_dom(page *p) { return &p->d; }
layout *page_layout_ptr(page *p) { return &p->L; }
const char *page_url(const page *p) { return p->url; }
const char *page_charset(const page *p) { return p->charset; }
const char *page_title(page *p) { return p->title; }
void page_close(page *p) { if (!p) return; page_load_cancel(p); drop_doc(p); if (p->jb) { jar_release(p->jb); strbuf_free(&p->cookie_text); } for (int i = 0; i < p->nhist; i++) { free(p->hist[i]); free(p->hstate[i]); } for (int i = 0; i < p->nstores; i++) { free(p->stores[i].origin); web_storage_free(&p->stores[i].area[0]); web_storage_free(&p->stores[i].area[1]); } free(p->stores); vec_free(&p->borders, sizeof(int[4])); strbuf_free(&p->nav_body); free(p->sig_list); free(p); }
void domjs_stress(page *p) { if (p->js) { p->js->J->gc_stress = 1; p->js->J->gc_threshold = 0; } }
static void oom_recover(page *t) {
    t->oomed = 1; t->js_stop = 1;
    oom_frame f;
    if (!setjmp(f.jb)) { oom_push_(&f); drop_doc(t); oom_leave(&f); } else oom_leave(&f);
    snprintf(g_load_error, sizeof g_load_error, "out of memory: the page was stopped");
}
int page_load(page *p, const char *in) { page *t = top_of(p); t->oomed = 0; if (oom_active()) return page_load_impl(p, in); oom_frame f; if (setjmp(f.jb)) { oom_recover(t); return 0; } oom_push_(&f); int r = page_load_impl(p, in); oom_leave(&f); return r; }
int page_load_poll(page *p) { page *t = top_of(p); if (t->oomed) return 0; if (oom_active()) return page_load_poll_impl(p); oom_frame f; if (setjmp(f.jb)) { oom_recover(t); return 0; } oom_push_(&f); int r = page_load_poll_impl(p); oom_leave(&f); return r; }
int page_set_html(page *p, const char *url, const char *html, uint32_t len) { page *t = top_of(p); t->oomed = 0; if (oom_active()) return page_set_html_impl(p, url, html, len); oom_frame f; if (setjmp(f.jb)) { oom_recover(t); return 0; } oom_push_(&f); int r = page_set_html_impl(p, url, html, len); oom_leave(&f); return r; }
int page_layout(page *p, int w, int h) { page *t = top_of(p); if (t->oomed) return 0; if (oom_active()) return page_layout_impl(p, w, h); oom_frame f; if (setjmp(f.jb)) { oom_recover(t); return 0; } oom_push_(&f); int r = page_layout_impl(p, w, h); oom_leave(&f); return r; }
int page_render(page *p, canvas *cv, int scroll_x, int scroll_y) { page *t = top_of(p); if (t->oomed) return 0; if (oom_active()) return page_render_impl(p, cv, scroll_x, scroll_y); oom_frame f; if (setjmp(f.jb)) { oom_recover(t); return 0; } oom_push_(&f); int r = page_render_impl(p, cv, scroll_x, scroll_y); oom_leave(&f); return r; }
int page_render_view(page *p, canvas *cv, int scroll_x, int scroll_y) { page *t = top_of(p); if (t->oomed) return 0; if (oom_active()) return page_render_view_impl(p, cv, scroll_x, scroll_y); oom_frame f; if (setjmp(f.jb)) { oom_recover(t); return 0; } oom_push_(&f); int r = page_render_view_impl(p, cv, scroll_x, scroll_y); oom_leave(&f); return r; }
void page_click(page *p, int x, int y) { page *t = top_of(p); if (t->oomed) return; if (oom_active()) { page_click_impl(p, x, y); return; } oom_frame f; if (setjmp(f.jb)) { oom_recover(t); return; } oom_push_(&f); page_click_impl(p, x, y); oom_leave(&f); }
void page_pointer(page *p, int type, int x, int y) { page *t = top_of(p); if (t->oomed) return; if (oom_active()) { page_pointer_impl(p, type, x, y); return; } oom_frame f; if (setjmp(f.jb)) { oom_recover(t); return; } oom_push_(&f); page_pointer_impl(p, type, x, y); oom_leave(&f); }
int page_key(page *p, int keycode, int ch, int mods, int down) { page *t = top_of(p); if (t->oomed) return 0; if (oom_active()) return page_key_impl(p, keycode, ch, mods, down); oom_frame f; if (setjmp(f.jb)) { oom_recover(t); return 0; } oom_push_(&f); int r = page_key_impl(p, keycode, ch, mods, down); oom_leave(&f); return r; }
void page_wheel(page *p, int x, int y, int dx, int dy) { page *t = top_of(p); if (t->oomed) return; if (oom_active()) { page_wheel_impl(p, x, y, dx, dy); return; } oom_frame f; if (setjmp(f.jb)) { oom_recover(t); return; } oom_push_(&f); page_wheel_impl(p, x, y, dx, dy); oom_leave(&f); }
int page_tick(page *p, double elapsed_ms) { page *t = top_of(p); if (t->oomed) return 0; if (oom_active()) return page_tick_impl(p, elapsed_ms); oom_frame f; if (setjmp(f.jb)) { oom_recover(t); return 0; } oom_push_(&f); int r = page_tick_impl(p, elapsed_ms); oom_leave(&f); return r; }
int page_eval(page *p, const char *src, char *out, int cap) { page *t = top_of(p); if (t->oomed) return 0; if (oom_active()) return page_eval_impl(p, src, out, cap); oom_frame f; if (setjmp(f.jb)) { oom_recover(t); return 0; } oom_push_(&f); int r = page_eval_impl(p, src, out, cap); oom_leave(&f); return r; }
int page_follow(page *p) { page *t = top_of(p); t->oomed = 0; if (oom_active()) return page_follow_impl(p); oom_frame f; if (setjmp(f.jb)) { oom_recover(t); return 0; } oom_push_(&f); int r = page_follow_impl(p); oom_leave(&f); return r; }
int page_history(page *p, int delta) { page *t = top_of(p); t->oomed = 0; if (oom_active()) return page_history_impl(p, delta); oom_frame f; if (setjmp(f.jb)) { oom_recover(t); return 0; } oom_push_(&f); int r = page_history_impl(p, delta); oom_leave(&f); return r; }
int page_click_node(page *p, uint32_t node) { page *t = top_of(p); if (t->oomed) return 0; if (oom_active()) return page_click_node_impl(p, node); oom_frame f; if (setjmp(f.jb)) { oom_recover(t); return 0; } oom_push_(&f); int r = page_click_node_impl(p, node); oom_leave(&f); return r; }
void page_sync(page *p) { page *t = top_of(p); if (t->oomed) return; if (oom_active()) { page_sync_impl(p); return; } oom_frame f; if (setjmp(f.jb)) { oom_recover(t); return; } oom_push_(&f); page_sync_impl(p); oom_leave(&f); }
int page_oom(const page *p) { while (p->parent) p = p->parent; return p->oomed; }

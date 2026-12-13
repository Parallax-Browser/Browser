#include "wii_stream.h"
#include "../net/url.h"
#include "../platform/platform.h"
#include "../platform/tls.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define CAP   (4u << 20)
#define SKIP  (1u << 20)
#define HEAD  16384

struct wstream {
    char url[2048], ua[200], err[200];
    FILE *file;
    plat_socket *sock; plat_tls *tls;
    uint64_t size, base; uint32_t start, fill;
    uint8_t *ring;
    uint8_t head[HEAD]; uint32_t hlen, hpos;
};

const char *wstream_error(const wstream *s) { return s->err; }
uint64_t wstream_size(const wstream *s) { return s->size; }

static void disconnect(wstream *s) { if (s->tls) plat_tls_close(s->tls); if (s->sock) plat_socket_close(s->sock); s->tls = 0; s->sock = 0; s->hlen = s->hpos = 0; }
static long sock_read(wstream *s, void *buf, uint32_t len) {
    if (s->hpos < s->hlen) { uint32_t n = s->hlen - s->hpos; if (n > len) n = len; memcpy(buf, s->head + s->hpos, n); s->hpos += n; return (long)n; }
    return (long)(s->tls ? plat_tls_read(s->tls, buf, len) : plat_socket_read(s->sock, buf, len));
}
static const char *header(const char *head, const char *name) {
    size_t n = strlen(name);
    for (const char *p = strstr(head, "\r\n"); p; p = strstr(p + 2, "\r\n")) if (!strncasecmp(p + 2, name, n) && p[2 + n] == ':') { p += 3 + n; while (*p == ' ') p++; return p; }
    return 0;
}
static int request(wstream *s, uint64_t off, int hops) {
    disconnect(s); s->err[0] = 0;
    url u; url_init(&u); if (!url_parse(&u, 0, s->url)) { url_free(&u); snprintf(s->err, sizeof s->err, "bad address"); return 0; }
    int https = !strncasecmp(s->url, "https:", 6); char host[256]; snprintf(host, sizeof host, "%s", strbuf_cstr(&u.host)); unsigned port = u.has_port ? u.port : https ? 443u : 80u;
    char req[4096]; int n = snprintf(req, sizeof req, "GET %s%s%s HTTP/1.1\r\nHost: %s", u.path.len ? strbuf_cstr(&u.path) : "/", u.query.len ? "?" : "", u.query.len ? strbuf_cstr(&u.query) : "", host);
    if (u.has_port && n < (int)sizeof req) n += snprintf(req + n, sizeof req - (size_t)n, ":%u", port);
    if (n < (int)sizeof req) n += snprintf(req + n, sizeof req - (size_t)n, "\r\nUser-Agent: %s\r\nAccept: */*\r\nAccept-Encoding: identity\r\nRange: bytes=%llu-\r\nConnection: close\r\n\r\n", s->ua, (unsigned long long)off);
    url_free(&u); if (n >= (int)sizeof req) { snprintf(s->err, sizeof s->err, "address too long"); return 0; }
    s->sock = plat_socket_open(host, (uint16_t)port); if (!s->sock) { snprintf(s->err, sizeof s->err, "no connection to %.150s", host); return 0; }
    if (https && !(s->tls = plat_tls_open(s->sock, host))) { snprintf(s->err, sizeof s->err, "%.100s: %.90s", host, plat_tls_error()); disconnect(s); return 0; }
    if (s->tls) { if (!plat_tls_write(s->tls, req, (uint32_t)n)) goto closed; }
    else for (int done = 0; done < n;) { int64_t w = plat_socket_write(s->sock, req + done, (uint32_t)(n - done)); if (w <= 0) goto closed; done += (int)w; }
    char head[HEAD + 1]; uint32_t got = 0; char *end = 0;
    while (!end && got < HEAD) { long r = sock_read(s, head + got, HEAD - got); if (r <= 0) goto closed; got += (uint32_t)r; head[got] = 0; end = strstr(head, "\r\n\r\n"); }
    if (!end) { snprintf(s->err, sizeof s->err, "no valid response"); disconnect(s); return 0; }
    uint32_t body = (uint32_t)(end + 4 - head); s->hlen = got - body; s->hpos = 0; memcpy(s->head, head + body, s->hlen); end[2] = 0;
    int status = strncmp(head, "HTTP/", 5) ? 0 : atoi(head + 9);
    if (status >= 300 && status < 400) {
        const char *to = header(head, "location"); char loc[2048]; if (!to || hops >= 8) { snprintf(s->err, sizeof s->err, "redirect without target"); disconnect(s); return 0; }
        snprintf(loc, sizeof loc, "%.*s", (int)strcspn(to, "\r"), to); strbuf nu; strbuf_init(&nu, MEM_NET);
        int ok = url_resolve(s->url, loc, &nu) && nu.len < sizeof s->url; if (ok) snprintf(s->url, sizeof s->url, "%s", strbuf_cstr(&nu)); strbuf_free(&nu);
        if (!ok) { snprintf(s->err, sizeof s->err, "bad redirect"); disconnect(s); return 0; }
        return request(s, off, hops + 1);
    }
    const char *te = header(head, "transfer-encoding"); if (te && !strncasecmp(te, "chunked", 7)) { snprintf(s->err, sizeof s->err, "the server sends in pieces (chunked): not supported"); disconnect(s); return 0; }
    const char *cr = header(head, "content-range"), *cl = header(head, "content-length");
    if (status == 206) { const char *sl = cr ? strchr(cr, '/') : 0; if (sl && sl[1] != '*') s->size = strtoull(sl + 1, 0, 10); return 1; }
    if (status == 200 && !off) { if (cl) s->size = strtoull(cl, 0, 10); return 1; }
    if (status == 200) snprintf(s->err, sizeof s->err, "the server cannot continue in the middle of the file");
    else snprintf(s->err, sizeof s->err, "HTTP status %d", status);
    disconnect(s); return 0;
closed:
    snprintf(s->err, sizeof s->err, "connection closed"); disconnect(s); return 0;
}

wstream *wstream_open(const char *url_in, const char *ua, char *err, int errcap) {
    wstream *s = calloc(1, sizeof *s); if (!s) { snprintf(err, (size_t)errcap, "out of memory"); return 0; }
    snprintf(s->url, sizeof s->url, "%s", url_in); snprintf(s->ua, sizeof s->ua, "%s", ua ? ua : "Parallax");
    if (strncasecmp(s->url, "http:", 5) && strncasecmp(s->url, "https:", 6)) {
        const char *path = s->url; if (!strncmp(path, "file://", 7)) path += 7;
        s->file = fopen(path, "rb"); if (!s->file) { snprintf(err, (size_t)errcap, "file not found: %.150s", path); free(s); return 0; }
        fseek(s->file, 0, SEEK_END); long n = ftell(s->file); s->size = n > 0 ? (uint64_t)n : 0; return s;
    }
    s->ring = malloc(CAP);
    if (!s->ring || !request(s, 0, 0)) { snprintf(err, (size_t)errcap, "%s", s->ring ? s->err : "out of memory"); wstream_close(s); return 0; }
    return s;
}
void wstream_close(wstream *s) { if (!s) return; disconnect(s); if (s->file) fclose(s->file); free(s->ring); free(s); }

int wstream_read(wstream *s, uint64_t off, void *dst, uint32_t len) {
    if (s->file) { if (fseek(s->file, (long)off, SEEK_SET) || fread(dst, 1, len, s->file) != len) { snprintf(s->err, sizeof s->err, "file too short"); return 0; } return 1; }
    if (len > CAP / 2 || (s->size && (off > s->size || len > s->size - off))) { snprintf(s->err, sizeof s->err, "read beyond the end"); return 0; }
    int retried = 0;
    if (off < s->base || off > s->base + s->fill + SKIP) { if (!request(s, off, 0)) return 0; s->base = off; s->start = s->fill = 0; }
    while (off + len > s->base + s->fill) {
        if (s->fill == CAP) { uint64_t old = off - s->base; uint32_t drop = old < 65536 ? (uint32_t)old : 65536; if (!drop) return 0; s->base += drop; s->fill -= drop; s->start = (s->start + drop) % CAP; }
        uint32_t at = (s->start + s->fill) % CAP, room = CAP - s->fill; if (room > CAP - at) room = CAP - at; if (room > 65536) room = 65536;
        long r = s->sock ? sock_read(s, s->ring + at, room) : 0;
        if (r > 0) { s->fill += (uint32_t)r; retried = 0; continue; }
        if (retried++ || !request(s, s->base + s->fill, 0)) { if (!s->err[0]) snprintf(s->err, sizeof s->err, "connection lost"); return 0; }
    }
    uint32_t at = (s->start + (uint32_t)(off - s->base)) % CAP, first = CAP - at < len ? CAP - at : len;
    memcpy(dst, s->ring + at, first); memcpy((uint8_t *)dst + first, s->ring, len - first); return 1;
}

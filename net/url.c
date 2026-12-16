#include "url.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

static int is_scheme_char(char c) {
    return isalpha((unsigned char)c) || c == '+' || c == '-' || c == '.';
}
static int scheme_at(const char *s, uint32_t *n) {
    uint32_t i = 0;
    if (!s || !isalpha((unsigned char)s[0])) return 0;
    for (i = 1; s[i]; i++) {
        if (!is_scheme_char(s[i])) break;
    }
    if (s[i] != ':') return 0;
    if (n) *n = i;
    return 1;
}
static int special_scheme(const char *s) {
    return !strcmp(s, "ftp") || !strcmp(s, "file") ||
           !strcmp(s, "http") || !strcmp(s, "https") ||
           !strcmp(s, "ws") || !strcmp(s, "wss");
}
static uint16_t default_port(const char *scheme) {
    if (!strcmp(scheme, "http") || !strcmp(scheme, "ws")) return 80;
    if (!strcmp(scheme, "https") || !strcmp(scheme, "wss")) return 443;
    if (!strcmp(scheme, "ftp")) return 21;
    return 0;
}
static uint32_t hexval(char c) {
    if (c >= '0' && c <= '9') return (uint32_t)(c - '0');
    c = (char)tolower((unsigned char)c);
    return c >= 'a' && c <= 'f' ? (uint32_t)(c - 'a' + 10) : 0;
}
static void normalize_path(strbuf *path) {
    if (!path || !path->len) return;
    strbuf out; strbuf_init(&out, MEM_NET);
    const char *in = strbuf_cstr(path);
    uint32_t i = 0, n = path->len;
    while (i < n) {
        while (i < n && in[i] == '/') i++;
        uint32_t start = i;
        while (i < n && in[i] != '/') i++;
        uint32_t len = i - start;
        if (len == 1 && in[start] == '.') continue;
        if (len == 2 && in[start] == '.' && in[start + 1] == '.') {
            if (out.len > 1) {
                const char *s = strbuf_cstr(&out);
                uint32_t j = out.len;
                while (j > 1 && s[j - 1] != '/') j--;
                strbuf_truncate(&out, j > 1 ? j - 1 : 1);
            }
            continue;
        }
        if (len) {
            if (!out.len) strbuf_append_cstr(&out, "/");
            else if (strbuf_cstr(&out)[out.len - 1] != '/') strbuf_append_cstr(&out, "/");
            strbuf_append(&out, in + start, len);
        }
    }
    if (!out.len) strbuf_append_cstr(&out, "/");
    if (n > 0 && in[n - 1] == '/' &&
        strbuf_cstr(&out)[out.len - 1] != '/') {
        strbuf_append_cstr(&out, "/");
    }
    strbuf_free(path);
    strbuf_init(path, MEM_NET);
    strbuf_append(path, strbuf_cstr(&out), out.len);
    strbuf_free(&out);
}
static int parse_port(const char *s, uint16_t *port) {
    if (!*s) return 1;
    uint32_t n = 0;
    for (; *s; s++) {
        if (*s < '0' || *s > '9') return 0;
        n = n * 10u + (uint32_t)(*s - '0');
        if (n > 65535u) return 0;
    }
    *port = (uint16_t)n;
    return 1;
}

void url_init(url *u) {
    strbuf_init(&u->scheme, MEM_NET); strbuf_init(&u->host, MEM_NET);
    strbuf_init(&u->path, MEM_NET); strbuf_init(&u->query, MEM_NET);
    strbuf_init(&u->fragment, MEM_NET);
    u->port = 0; u->has_port = 0; u->hierarchical = 0;
}
static void split_fragment(const char *s, strbuf *fragment) {
    const char *p = strchr(s, '#');
    if (!p) return;
    strbuf_append(fragment, p + 1, (uint32_t)strlen(p + 1));
}
static int parse_authority(url *u, const char *authority) {
    const char *colon = 0;
    const char *host_end = authority + strlen(authority);
    if (authority[0] == '[') {
        const char *close = strchr(authority, ']');
        if (close) {
            host_end = close + 1;
            if (close[1] == ':') colon = close + 1;
        }
    } else {
        colon = strchr(authority, ':');
        if (colon) host_end = colon;
    }
    for (const char *p = authority; p < host_end; p++) {
        char c = (char)tolower((unsigned char)*p);
        strbuf_append(&u->host, &c, 1);
    }
    if (colon) {
        if (!parse_port(colon + 1, &u->port)) return 0;
        u->has_port = u->port != 0;
    }
    if (u->port == default_port(strbuf_cstr(&u->scheme))) u->has_port = 0;
    return 1;
}
int url_parse(url *u, const char *base, const char *input) {
    if (!u || !input) return 0;
    url_init(u);
    while (*input == ' ' || *input == '\t' || *input == '\r' || *input == '\n') input++;
    uint32_t slen = 0;
    if (!scheme_at(input, &slen)) {
        url baseu;
        if (!base || !url_parse(&baseu, 0, base)) return 0;
        strbuf_append_cstr(&u->scheme, strbuf_cstr(&baseu.scheme));
        strbuf_append_cstr(&u->host, strbuf_cstr(&baseu.host));
        u->port = baseu.port; u->has_port = baseu.has_port;
        u->hierarchical = baseu.hierarchical;
        if (input[0] == '/' && input[1] == '/') {
            strbuf_truncate(&u->host, 0);
            const char *authority = input + 2, *rest = strpbrk(authority, "/?#");
            uint32_t n = rest ? (uint32_t)(rest - authority) : (uint32_t)strlen(authority);
            char *a = (char *)mem_region(MEM_NET, n + 1);
            if (!a) { url_free(&baseu); return 0; }
            memcpy(a, authority, n); a[n] = 0;
            int ok = parse_authority(u, a);
            mem_region_free(MEM_NET, a, n + 1);
            if (!ok) { url_free(&baseu); return 0; }
            if (rest && *rest == '/') strbuf_append(&u->path, rest, (uint32_t)strlen(rest));
            if (rest && *rest == '?') strbuf_append(&u->query, rest + 1, (uint32_t)strlen(rest + 1));
            split_fragment(rest ? rest : "", &u->fragment);
        } else if (input[0] == '#' || !input[0]) {
            strbuf_append_cstr(&u->path, strbuf_cstr(&baseu.path)); strbuf_append_cstr(&u->query, strbuf_cstr(&baseu.query));
            if (input[0]) strbuf_append(&u->fragment, input + 1, (uint32_t)strlen(input + 1));
        } else if (input[0] == '/') {
            strbuf_append(&u->path, input, (uint32_t)strlen(input));
        } else if (input[0] == '?') {
            strbuf_append(&u->query, input + 1, (uint32_t)strlen(input + 1));
            strbuf_append_cstr(&u->path, strbuf_cstr(&baseu.path));
        } else {
            const char *slash = strrchr(strbuf_cstr(&baseu.path), '/');
            uint32_t prefix = slash ? (uint32_t)(slash - strbuf_cstr(&baseu.path) + 1) : 0;
            strbuf_append(&u->path, strbuf_cstr(&baseu.path), prefix);
            strbuf_append_cstr(&u->path, input);
        }
        url_free(&baseu);
    } else {
        for (uint32_t i = 0; i < slen; i++) {
            char c = (char)tolower((unsigned char)input[i]);
            strbuf_append(&u->scheme, &c, 1);
        }
        u->hierarchical = special_scheme(strbuf_cstr(&u->scheme));
        const char *rest = input + slen + 1;
        if (u->hierarchical) {
            if (rest[0] == '/' && rest[1] == '/') {
                rest += 2;
                const char *authority_end = strpbrk(rest, "/?#");
                uint32_t n = authority_end ? (uint32_t)(authority_end - rest) : (uint32_t)strlen(rest);
                char *a = (char *)mem_region(MEM_NET, n + 1);
                if (!a) return 0;
                memcpy(a, rest, n); a[n] = 0;
                int ok = parse_authority(u, a);
                mem_region_free(MEM_NET, a, n + 1);
                if (!ok) return 0;
                rest = authority_end ? authority_end : rest + n;
            } else if (!strcmp(strbuf_cstr(&u->scheme), "file")) {
                strbuf_append_cstr(&u->host, "");
            }
        }
        if (rest && *rest == '/' && u->hierarchical) strbuf_append(&u->path, rest, (uint32_t)strlen(rest));
        else if (rest && *rest) strbuf_append(&u->path, rest, (uint32_t)strlen(rest));
    }
    const char *h = strchr(strbuf_cstr(&u->path), '#');
    if (h) { uint32_t at = (uint32_t)(h - strbuf_cstr(&u->path)); strbuf_truncate(&u->fragment, 0); strbuf_append(&u->fragment, h + 1, (uint32_t)strlen(h + 1)); strbuf_truncate(&u->path, at); }
    h = strchr(strbuf_cstr(&u->query), '#');
    if (h) { uint32_t at = (uint32_t)(h - strbuf_cstr(&u->query)); strbuf_truncate(&u->fragment, 0); strbuf_append(&u->fragment, h + 1, (uint32_t)strlen(h + 1)); strbuf_truncate(&u->query, at); }
    const char *q = strchr(strbuf_cstr(&u->path), '?');
    if (q) { uint32_t at = (uint32_t)(q - strbuf_cstr(&u->path)); strbuf_truncate(&u->query, 0); strbuf_append(&u->query, q + 1, (uint32_t)strlen(q + 1)); strbuf_truncate(&u->path, at); }
    if (!u->path.len && u->hierarchical) strbuf_append_cstr(&u->path, "/");
    if (u->hierarchical || (u->path.len && strbuf_cstr(&u->path)[0] == '/')) normalize_path(&u->path);
    return u->scheme.len != 0;
}
int url_serialize(const url *u, strbuf *out) {
    if (!u || !out) return 0;
    strbuf_append_cstr(out, strbuf_cstr(&u->scheme));
    strbuf_append_cstr(out, ":");
    if (u->hierarchical) strbuf_append_cstr(out, "//");
    strbuf_append_cstr(out, strbuf_cstr(&u->host));
    if (u->has_port) {
        strbuf_append_cstr(out, ":");
        char port[6]; int n = snprintf(port, sizeof port, "%u", (unsigned)u->port);
        if (n > 0) strbuf_append(out, port, (uint32_t)n);
    }
    strbuf_append_cstr(out, strbuf_cstr(&u->path));
    if (u->query.len) { strbuf_append_cstr(out, "?"); strbuf_append_cstr(out, strbuf_cstr(&u->query)); }
    if (u->fragment.len) { strbuf_append_cstr(out, "#"); strbuf_append_cstr(out, strbuf_cstr(&u->fragment)); }
    return 1;
}
int url_origin(const url *u, strbuf *out) {
    if (!u || !out || !u->hierarchical) return 0;
    strbuf_append_cstr(out, strbuf_cstr(&u->scheme));
    strbuf_append_cstr(out, "://");
    strbuf_append_cstr(out, strbuf_cstr(&u->host));
    if (u->has_port) {
        strbuf_append_cstr(out, ":");
        char port[6]; int n = snprintf(port, sizeof port, "%u", (unsigned)u->port);
        if (n > 0) strbuf_append(out, port, (uint32_t)n);
    }
    return 1;
}
int url_resolve(const char *base, const char *input, strbuf *out) {
    url u; url_init(&u);
    int ok = url_parse(&u, base, input) && url_serialize(&u, out);
    url_free(&u);
    return ok;
}
void url_free(url *u) {
    if (!u) return;
    strbuf_free(&u->scheme); strbuf_free(&u->host); strbuf_free(&u->path);
    strbuf_free(&u->query); strbuf_free(&u->fragment);
}

int url_percent_encode(const char *s, uint32_t len, strbuf *out) {
    if (!s || !out) return 0;
    for (uint32_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (isalnum(c) || c == '-' || c == '.' || c == '_' || c == '~') {
            char x = (char)c; if (!strbuf_append(out, &x, 1)) return 0;
        } else {
            char x[3] = {'%', "0123456789ABCDEF"[c >> 4], "0123456789ABCDEF"[c & 15]};
            if (!strbuf_append(out, x, 3)) return 0;
        }
    }
    return 1;
}
int url_percent_decode(const char *s, uint32_t len, strbuf *out) {
    if (!s || !out) return 0;
    for (uint32_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '+') c = ' ';
        if (c == '%' && i + 2 < len && isxdigit((unsigned char)s[i + 1]) && isxdigit((unsigned char)s[i + 2])) {
            c = (unsigned char)((hexval(s[i + 1]) << 4) | hexval(s[i + 2]));
            i += 2;
        }
        char x = (char)c;
        if (!strbuf_append(out, &x, 1)) return 0;
    }
    return 1;
}

void url_params_init(url_params *p) {
    strbuf_init(&p->raw, MEM_NET); vec_init(&p->entries, MEM_NET);
}
int url_params_append(url_params *p, const char *key, const char *val) {
    if (!p || !key || !val) return 0;
    strbuf kd, vd;
    strbuf_init(&kd, MEM_NET); strbuf_init(&vd, MEM_NET);
    if (!url_percent_decode(key, (uint32_t)strlen(key), &kd) ||
        !url_percent_decode(val, (uint32_t)strlen(val), &vd)) {
        strbuf_free(&kd); strbuf_free(&vd); return 0;
    }
    uint32_t ko = p->raw.len;
    if (!strbuf_append(&p->raw, strbuf_cstr(&kd), kd.len)) { strbuf_free(&kd); strbuf_free(&vd); return 0; }
    char nul = 0;
    strbuf_append(&p->raw, &nul, 1);
    uint32_t vo = p->raw.len;
    if (!strbuf_append(&p->raw, strbuf_cstr(&vd), vd.len)) { strbuf_free(&kd); strbuf_free(&vd); return 0; }
    strbuf_append(&p->raw, &nul, 1);
    url_param *e = vec_push(&p->entries, sizeof(url_param));
    if (!e) { strbuf_free(&kd); strbuf_free(&vd); return 0; }
    e->key_off = ko; e->key_len = kd.len; e->val_off = vo; e->val_len = vd.len;
    strbuf_free(&kd); strbuf_free(&vd);
    return 1;
}
int url_params_parse(url_params *p, const char *query) {
    if (!p || !query) return 0;
    const char *q = query;
    while (*q) {
        const char *amp = strchr(q, '&');
        uint32_t n = amp ? (uint32_t)(amp - q) : (uint32_t)strlen(q);
        const char *eq = (const char *)memchr(q, '=', n);
        uint32_t kn = eq ? (uint32_t)(eq - q) : n;
        uint32_t vn = eq ? n - kn - 1u : 0;
        char *k = (char *)mem_region(MEM_NET, kn + 1);
        char *v = (char *)mem_region(MEM_NET, vn + 1);
        if (!k || (vn && !v)) { if (k) mem_region_free(MEM_NET, k, kn + 1); if (v) mem_region_free(MEM_NET, v, vn + 1); return 0; }
        memcpy(k, q, kn); k[kn] = 0;
        if (vn) memcpy(v, eq + 1, vn);
        v[vn] = 0;
        int ok = url_params_append(p, k, v);
        mem_region_free(MEM_NET, k, kn + 1); mem_region_free(MEM_NET, v, vn + 1);
        if (!ok) return 0;
        q = amp ? amp + 1 : q + n;
    }
    return 1;
}
uint32_t url_params_size(const url_params *p) { return p ? p->entries.len : 0; }
const char *url_params_get(const url_params *p, const char *key) {
    if (!p || !key) return 0;
    strbuf tmp; strbuf_init(&tmp, MEM_NET);
    if (!url_percent_decode(key, (uint32_t)strlen(key), &tmp)) { strbuf_free(&tmp); return 0; }
    for (uint32_t i = 0; i < p->entries.len; i++) {
        url_param *e = vec_at(&p->entries, sizeof(url_param), i);
        if (e->key_len == tmp.len && !memcmp(p->raw.data + e->key_off, tmp.data, tmp.len)) {
            strbuf_free(&tmp);
            return (const char *)p->raw.data + e->val_off;
        }
    }
    strbuf_free(&tmp);
    return 0;
}
int url_params_set(url_params *p, const char *key, const char *val) {
    if (!p || !key || !val) return 0;
    url_params next; url_params_init(&next);
    int replaced = 0;
    for (uint32_t i = 0; i < p->entries.len; i++) {
        url_param *e = vec_at(&p->entries, sizeof(url_param), i);
        const char *k = (const char *)p->raw.data + e->key_off;
        const char *v = (const char *)p->raw.data + e->val_off;
        if (!replaced && !strcmp(k, key)) {
            replaced = 1;
            if (!url_params_append(&next, key, val)) { url_params_free(&next); return 0; }
        } else if (!strcmp(k, key)) {
            continue;
        }
        else if (!url_params_append(&next, k, v)) { url_params_free(&next); return 0; }
    }
    url_params_free(p); *p = next;
    return 1;
}
int url_params_serialize(const url_params *p, strbuf *out) {
    if (!p || !out) return 0;
    for (uint32_t i = 0; i < p->entries.len; i++) {
        url_param *e = vec_at(&p->entries, sizeof(url_param), i);
        if (i) strbuf_append_cstr(out, "&");
        url_percent_encode((const char *)p->raw.data + e->key_off, e->key_len, out);
        strbuf_append_cstr(out, "=");
        url_percent_encode((const char *)p->raw.data + e->val_off, e->val_len, out);
    }
    return 1;
}
void url_params_free(url_params *p) {
    if (!p) return;
    strbuf_free(&p->raw); vec_free(&p->entries, sizeof(url_param));
}

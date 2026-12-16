#include "xml.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static void xml_text(strbuf *o, const char *s, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (s[i] != '&') { strbuf_append(o, s + i, 1); continue; }
        const char *semi = memchr(s + i, ';', n - i < 12 ? n - i : 12); if (!semi) { strbuf_append(o, "&", 1); continue; }
        size_t l = (size_t)(semi - (s + i + 1)); const char *e = s + i + 1; unsigned long cp = 0;
        if (l == 2 && !memcmp(e, "lt", 2)) cp = '<'; else if (l == 2 && !memcmp(e, "gt", 2)) cp = '>'; else if (l == 3 && !memcmp(e, "amp", 3)) cp = '&';
        else if (l == 4 && !memcmp(e, "quot", 4)) cp = '"'; else if (l == 4 && !memcmp(e, "apos", 4)) cp = '\''; else if (l > 1 && e[0] == '#') cp = e[1] == 'x' ? strtoul(e + 2, 0, 16) : strtoul(e + 1, 0, 10);
        if (!cp || cp > 0x10ffff) { strbuf_append(o, "&", 1); continue; }
        char u[4]; int k = 0;
        if (cp < 0x80) u[k++] = (char)cp; else if (cp < 0x800) { u[k++] = (char)(0xc0 | cp >> 6); u[k++] = (char)(0x80 | (cp & 63)); }
        else if (cp < 0x10000) { u[k++] = (char)(0xe0 | cp >> 12); u[k++] = (char)(0x80 | (cp >> 6 & 63)); u[k++] = (char)(0x80 | (cp & 63)); }
        else { u[k++] = (char)(0xf0 | cp >> 18); u[k++] = (char)(0x80 | (cp >> 12 & 63)); u[k++] = (char)(0x80 | (cp >> 6 & 63)); u[k++] = (char)(0x80 | (cp & 63)); }
        strbuf_append(o, u, (uint32_t)k); i += l + 1;
    }
}
static void xml_add_text(dom_document *d, uint32_t parent, const char *s, size_t n, int decode) {
    strbuf o; strbuf_init(&o, MEM_JS); if (decode) xml_text(&o, s, n); else strbuf_append(&o, s, (uint32_t)n);
    uint32_t t = dom_create_text(d, strbuf_cstr(&o)); if (t) dom_append(d, parent, t); strbuf_free(&o);
}
static const char *find(const char *s, const char *end, const char *what) { size_t l = strlen(what); for (; s + l <= end; s++) if (!memcmp(s, what, l)) return s; return 0; }
static int name_end(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '/' || c == '>' || c == '='; }
uint32_t xml_parse(dom_document *d, const char *s, size_t n) {
    const char *end = s + n; uint32_t root = dom_create_element(d, "#xml"), cur = root; int depth = 0, elements = 0; if (!root) return 0;
    while (s < end) {
        if (*s != '<') { const char *e = memchr(s, '<', (size_t)(end - s)); if (!e) e = end; if (cur != root) xml_add_text(d, cur, s, (size_t)(e - s), 1); s = e; continue; }
        if (s + 4 <= end && !memcmp(s, "<!--", 4)) { const char *e = find(s + 4, end, "-->"); if (!e) return 0; s = e + 3; continue; }
        if (s + 9 <= end && !memcmp(s, "<![CDATA[", 9)) { const char *e = find(s + 9, end, "]]>"); if (!e) return 0; if (cur != root) xml_add_text(d, cur, s + 9, (size_t)(e - (s + 9)), 0); s = e + 3; continue; }
        if (s + 1 < end && (s[1] == '?' || s[1] == '!')) { const char *e = memchr(s, '>', (size_t)(end - s)); if (!e) return 0; s = e + 1; continue; }
        int closing = s + 1 < end && s[1] == '/'; s += closing ? 2 : 1;
        char nm[128]; size_t k = 0; while (s < end && !name_end(*s)) { if (k + 1 < sizeof nm) nm[k++] = *s; s++; } nm[k] = 0; if (!k) return 0;
        if (closing) { if (cur == root || strcmp(nm, dom_node_name(d, cur))) return 0; cur = dom_parent(d, cur); depth--; const char *e = memchr(s, '>', (size_t)(end - s)); if (!e) return 0; s = e + 1; continue; }
        if (++elements > 20000 || depth > 200) return 0;
        uint32_t el = dom_create_element_ns(d, nm, DOM_NS_XML); if (!el) return 0; dom_append(d, cur, el);
        for (;;) {
            while (s < end && (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')) s++;
            if (s >= end) return 0;
            if (*s == '>') { s++; cur = el; depth++; break; }
            if (*s == '/') { if (s + 1 >= end || s[1] != '>') return 0; s += 2; break; }
            char an[128]; size_t a = 0; while (s < end && !name_end(*s)) { if (a + 1 < sizeof an) an[a++] = *s; s++; } an[a] = 0;
            while (s < end && (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')) s++;
            if (!a || s >= end || *s != '=') return 0;
            s++; while (s < end && (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')) s++;
            if (s >= end || (*s != '"' && *s != '\'')) return 0;
            const char *e = memchr(s + 1, *s, (size_t)(end - s - 1)); if (!e) return 0;
            strbuf v; strbuf_init(&v, MEM_JS); xml_text(&v, s + 1, (size_t)(e - s - 1)); dom_set_attribute(d, el, an, strbuf_cstr(&v)); strbuf_free(&v); s = e + 1;
        }
    }
    return cur == root && elements ? root : 0;
}

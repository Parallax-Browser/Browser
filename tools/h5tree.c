#include "../dom/dom.h"
#include "../parse/tree.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct { const char *n, *v; } kv;
static int cmp(const void *a, const void *b) { return strcmp(((const kv *)a)->n, ((const kv *)b)->n); }
static void dump(dom_document *d, uint32_t n, int depth) {
    for (uint32_t c = dom_first_child(d, n); c && depth < 600; c = dom_next_sibling(d, c)) {
        uint32_t k = dom_node_kind(d, c); printf("| %*s", depth * 2, "");
        if (k == DOM_TEXT) printf("\"%s\"\n", dom_node_text(d, c));
        else if (k == DOM_COMMENT) printf("<!-- %s -->\n", dom_node_text(d, c));
        else if (k == DOM_DOCUMENT_TYPE) {
            strbuf pu, sy; strbuf_init(&pu, MEM_DOM); strbuf_init(&sy, MEM_DOM); dom_doctype_identifiers(d, c, &pu, &sy);
            printf("<!DOCTYPE %s", dom_node_name(d, c)); if (pu.len || sy.len) printf(" \"%s\" \"%s\"", strbuf_cstr(&pu), strbuf_cstr(&sy)); printf(">\n"); strbuf_free(&pu); strbuf_free(&sy);
        } else {
            uint32_t ns = dom_element_ns(d, c);
            printf("<%s%s>\n", ns == DOM_NS_SVG ? "svg " : ns == DOM_NS_MATHML ? "math " : "", dom_node_name(d, c));
            static kv a[1024]; static char names[1024][128]; uint32_t na = 0; const char *an, *av;
            while (na < 1024 && dom_attr_at(d, c, na, &an, &av)) {
                snprintf(names[na], sizeof names[na], "%s", an);
                if (ns && (!strncmp(an, "xlink:", 6) || !strcmp(an, "xml:lang") || !strcmp(an, "xml:space") || !strcmp(an, "xmlns:xlink"))) { char *p = strchr(names[na], ':'); if (p) *p = ' '; }
                a[na].n = names[na]; a[na].v = av; na++;
            }
            qsort(a, na, sizeof *a, cmp);
            for (uint32_t i = 0; i < na; i++) printf("| %*s%s=\"%s\"\n", (depth + 1) * 2, "", a[i].n, a[i].v);
            if (!ns && dom_node_atom(d, c) == T_template) {
                uint32_t f = dom_template_content(d, c, 0);
                if (f) { printf("| %*scontent\n", (depth + 1) * 2, ""); dump(d, f, depth + 2); }
            }
            dump(d, c, depth + 1);
        }
    }
}
int main(void) {
    size_t cap = 1 << 20, n = 0; char *buf = malloc(cap);
    int ch; while ((ch = getchar()) != EOF) { if (n + 2 >= cap) buf = realloc(buf, cap *= 2); buf[n++] = (char)ch; }
    size_t start = 0;
    for (size_t i = 0; i < n; i++) {
        if (buf[i] != 0x1e) continue;
        buf[i] = 0; char *sep = memchr(buf + start, 0x1f, i - start);
        if (sep) {
            *sep = 0; const char *ctx = buf + start, *in = sep + 1; uint32_t len = (uint32_t)(buf + i - in);
            dom_document d; dom_init(&d);
            if (*ctx) {
                uint32_t ns = 0; if (!strncmp(ctx, "svg ", 4)) { ns = DOM_NS_SVG; ctx += 4; } else if (!strncmp(ctx, "math ", 5)) { ns = DOM_NS_MATHML; ctx += 5; }
                uint32_t el = dom_create_element_ns(&d, ctx, ns); uint32_t f = html_parse_fragment_ns(&d, dom_node_atom(&d, el), ns, in, len); if (f) dump(&d, f, 0); }
            else { html_parse_utf8(&d, in, len); dump(&d, dom_document_node(&d), 0); }
            dom_free(&d);
        }
        putchar(0x1e); fflush(stdout); start = i + 1;
    }
    free(buf); return 0;
}

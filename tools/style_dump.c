#include "../style/style.h"
#include "../parse/tree.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static const char *colname(uint32_t c, char *b) { snprintf(b, 16, "#%08x", c); return b; }
static void dump(dom_document *d, cs_set *s, uint32_t n, int depth) {
    if (dom_node_kind(d, n) == DOM_ELEMENT) {
        const cstyle *c = cs_style(s, cs_node_style(s, n)); char b1[16], b2[16];
        if (c) printf("%*s%s display=%d fs=%.1f fw=%d color=%s bg=%s mt=%.1f ml=%.1f w=%d/%.1f pos=%d float=%d\n", depth * 2, "", dom_node_name(d, n), c->display, c->font_size / 64.0, c->font_weight,
            colname(c->color, b1), colname(c->bg_color, b2), c->margin[0].v / 64.0, c->margin[3].v / 64.0, c->width.t, c->width.v / 64.0, c->position, c->floatp);
    }
    for (uint32_t k = dom_first_child(d, n); k; k = dom_next_sibling(d, k)) dump(d, s, k, depth + 1);
}
int main(int argc, char **argv) {
    if (argc < 2) return 2;
    FILE *f = fopen(argv[1], "rb"); if (!f) return 2; fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *buf = malloc((size_t)n + 1); fread(buf, 1, (size_t)n, f); fclose(f);
    dom_document d; dom_init(&d); html_parse_utf8(&d, buf, (uint32_t)n);
    cs_set s; cs_init(&s); cs_ua_sheet(&s, d.quirks == 2);
    for (uint32_t id = 1; id <= d.nodes.high; id++) if (dom_node_atom(&d, id) == T_style) { uint32_t t = dom_first_child(&d, id); if (t) { const char *x = dom_node_text(&d, t); cs_parse(&s, x, (uint32_t)strlen(x), ORIGIN_AUTHOR, MEDIA_SCREEN, 0, 0, 0); } }
    cs_style_document(&s, &d, 0);
    dump(&d, &s, dom_document_node(&d), 0);
    printf("rules=%u decls=%u unique-styles=%u\n", s.rules.len, s.decls.len, s.nstyles);
    cs_free(&s); dom_free(&d); free(buf); return 0;
}

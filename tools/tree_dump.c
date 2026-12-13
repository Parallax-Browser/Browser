#include "../dom/dom.h"
#include "../parse/tree.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(void) {
    size_t cap = 1 << 16, n = 0; char *buf = malloc(cap);
    int c; while ((c = getchar()) != EOF) { if (n + 1 >= cap) buf = realloc(buf, cap *= 2); buf[n++] = (char)c; }
    size_t start = 0;
    for (size_t i = 0; i <= n; i++) {
        if (i < n && buf[i] != 0x1e) continue;
        dom_document d; dom_init(&d);
        html_parse_utf8(&d, buf + start, (uint32_t)(i - start));
        strbuf out; strbuf_init(&out, MEM_DOM);
        uint32_t el = 0; for (uint32_t ch = dom_first_child(&d, dom_document_node(&d)); ch; ch = dom_next_sibling(&d, ch)) if (dom_node_kind(&d, ch) == DOM_ELEMENT) el = ch;
        if (el) dom_serialize(&d, el, &out);
        fwrite(out.data, 1, out.len, stdout); putchar(0x1e);
        strbuf_free(&out); dom_free(&d); start = i + 1;
    }
    free(buf); return 0;
}

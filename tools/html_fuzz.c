#include "../parse/html.h"
#include "../parse/tree.h"
#include "../core/mem.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint32_t st = 0x2545F491u;
static uint32_t rnd(void) { st ^= st << 13; st ^= st >> 17; st ^= st << 5; return st; }
static void dump(html_tokenizer *t) {
    for (uint32_t i = 0; i < html_token_count(t); i++) {
        html_token *x = html_token_at(t, i);
        if (x->type == HTML_TOKEN_TEXT) fwrite(x->text.data, 1, x->text.len, stdout);
    }
}
static const char *const soup[] = { "a","b","i","p","div","table","tbody","tr","td","th","caption","col","colgroup","select","option","optgroup","template",
    "svg","math","mi","foreignobject","desc","annotation-xml","font","nobr","li","ul","dd","dt","h1","h2","form","button","input","textarea","title","style",
    "script","plaintext","frameset","frame","body","head","html","br","hr","img","image","pre","listing","noscript","applet","marquee","object","ruby","rt","rp","x" };
static uint32_t make_soup(char *b, uint32_t cap) {
    uint32_t n = 0, parts = rnd() % 60;
    for (uint32_t i = 0; i < parts && n + 80 < cap; i++) {
        const char *tg = soup[rnd() % (sizeof soup / sizeof *soup)];
        switch (rnd() % 9) {
        case 0: case 1: case 2: n += (uint32_t)snprintf(b + n, cap - n, "<%s>", tg); break;
        case 3: case 4: n += (uint32_t)snprintf(b + n, cap - n, "</%s>", tg); break;
        case 5: n += (uint32_t)snprintf(b + n, cap - n, "<%s id=%u color=1 type=hidden/>", tg, rnd() % 5); break;
        case 6: n += (uint32_t)snprintf(b + n, cap - n, "%s", rnd() & 1 ? " x " : "\n"); break;
        case 7: n += (uint32_t)snprintf(b + n, cap - n, "%s", rnd() & 1 ? "<!--c-->" : "<![CDATA[z]]>"); break;
        default: b[n++] = (char)rnd(); break;
        }
    }
    return n;
}
static void written(void *ctx, uint32_t script, strbuf *out) {
    (void)script; unsigned *left = ctx; if (!*left) return; (*left)--;
    char b[600]; uint32_t n = make_soup(b, sizeof b); strbuf_append(out, b, n);
}
static void tree_round(void) {
    char b[2048]; uint32_t n = make_soup(b, sizeof b);
    dom_document d; if (!dom_init(&d)) return;
    unsigned left = 3;
    if (rnd() & 1) html_parse_utf8(&d, b, n); else html_parse_scripted(&d, b, n, written, &left);
    const char *c = soup[rnd() % (sizeof soup / sizeof *soup)];
    uint32_t ns = rnd() % 4 == 0 ? DOM_NS_SVG : 0;
    uint32_t el = dom_create_element_ns(&d, c, ns), f = html_parse_fragment_ns(&d, dom_node_atom(&d, el), ns, b, n);
    strbuf o; strbuf_init(&o, MEM_DOM); dom_serialize(&d, dom_document_node(&d), &o); if (f) dom_serialize(&d, f, &o); strbuf_free(&o);
    dom_free(&d);
}
int main(int argc, char **argv) {
    html_tokenizer t;
    if (argc > 1 && !strcmp(argv[1], "-")) {
        static char buf[1 << 16]; size_t n = fread(buf, 1, sizeof buf, stdin);
        html_tokenizer_init(&t); html_tokenizer_feed(&t, buf, (uint32_t)n); html_tokenizer_finish(&t);
        dump(&t); html_tokenizer_free(&t); return 0;
    }
    uint32_t iters = argc > 1 ? (uint32_t)strtoul(argv[1], 0, 10) : 1000000u;
    static const char alpha[] = "&&&;;#xX0123456789abcdefnotampcpyltgqu<>/=\"' \n-!aAbB";
    for (uint32_t it = 0; it < iters; it++) {
        char b[96]; uint32_t n = rnd() % sizeof b;
        for (uint32_t i = 0; i < n; i++) b[i] = (rnd() & 7) ? alpha[rnd() % (sizeof alpha - 1)] : (char)rnd();
        uint32_t cut = n ? rnd() % (n + 1) : 0;
        if (!html_tokenizer_init(&t)) return 2;
        html_tokenizer_feed(&t, b, cut); html_tokenizer_feed(&t, b + cut, n - cut); html_tokenizer_finish(&t);
        html_tokenizer_free(&t);
    }
    for (uint32_t it = 0; it < iters / 20; it++) tree_round();
    printf("html-fuzz iterations=%u ok\n", iters);
    return 0;
}

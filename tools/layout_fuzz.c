#include "../style/style.h"
#include "../parse/tree.h"
#include "../layout/lbox.h"
#include "../paint/render.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint64_t rs;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)(rs >> 11); }
static const char *frag[] = { "<table>", "</table>", "<td>", "<tr>", "<div style=\"float:left;width:50%\">", "<p>", "<span style=\"position:absolute;top:-5px\">", "<ul><li>", "<b>", "</b>",
    "<img width=9999999 height=-5>", "<input size=99999>", "<textarea cols=0 rows=100000>", "<select multiple size=0><option>", "<frameset cols=\"*,*\">", "<center>", "<font size=+99>", "<hr size=100000 width=200%>",
    "{margin:99999999px}", "{width:-5px;height:999999999px}", "{display:table-cell}", "{display:inline-block;float:right}", "{position:fixed;left:-99999px}", "{border:1000px solid}", "{padding:50%}",
    "{content:counter(a) counters(a,'.');counter-increment:a 99999}", "{line-height:0;font-size:0}", "{font-size:99999px}", "{letter-spacing:-9999px}", "{white-space:pre;text-indent:-9999px}", "{vertical-align:99999px}",
    "<style>", "</style>", "{border-collapse:collapse}", "<colgroup span=99999>", "<td colspan=65535 rowspan=65535>", "<br clear=all>", "{display:run-in}", "{clear:both;float:left}", "{overflow:hidden;height:1px}", ":before", ":after" };
int main(int argc, char **argv) {
    long n = argc > 1 ? atol(argv[1]) : 1000; rs = argc > 2 ? strtoull(argv[2], 0, 10) | 1 : 88172645463325252ull;
    char *corp[64]; size_t cl[64]; int nc = 0;
    for (int i = 3; i < argc && nc < 64; i++) { FILE *f = fopen(argv[i], "rb"); if (!f) continue; fseek(f, 0, SEEK_END); long z = ftell(f); fseek(f, 0, SEEK_SET); corp[nc] = malloc((size_t)z + 1); cl[nc] = fread(corp[nc], 1, (size_t)z, f); fclose(f); nc++; }
    if (!nc) return 2;
    for (long it = 0; it < n; it++) {
        int ci = (int)(rnd() % (uint32_t)nc); size_t cap = cl[ci] + 4096; char *b = malloc(cap); size_t len = cl[ci]; memcpy(b, corp[ci], len);
        int muts = 1 + (int)(rnd() % 6);
        for (int m = 0; m < muts; m++) {
            uint32_t k = rnd() % 4; size_t at = len ? rnd() % len : 0;
            if (k == 0 && len) b[at] = (char)rnd();
            else if (k == 1) { const char *f = frag[rnd() % (sizeof frag / sizeof *frag)]; size_t fl = strlen(f); if (len + fl < cap) { memmove(b + at + fl, b + at, len - at); memcpy(b + at, f, fl); len += fl; } }
            else if (k == 2 && len > 8) { size_t dl = 1 + rnd() % 8; if (at + dl > len) dl = len - at; memmove(b + at, b + at + dl, len - at - dl); len -= dl; }
            else if (len > 16) { size_t src = rnd() % (len - 8), l2 = 1 + rnd() % 8; if (len + l2 < cap) { memmove(b + at + l2, b + at, len - at); memmove(b + at, b + (src >= at ? src + l2 : src), l2); len += l2; } }
        }
        dom_document d; dom_init(&d); html_parse_utf8(&d, b, (uint32_t)len);
        cs_set s; cs_init(&s); cs_ua_sheet(&s, d.quirks == 2);
        for (uint32_t i = 1; i <= d.nodes.high; i++) if (dom_node_kind(&d, i) == DOM_ELEMENT && dom_node_atom(&d, i) == T_style) { uint32_t t = dom_first_child(&d, i); if (t && dom_node_kind(&d, t) == DOM_TEXT) { const char *x = dom_node_text(&d, t); cs_parse(&s, x, (uint32_t)strlen(x), ORIGIN_AUTHOR, MEDIA_SCREEN, 0, 0, 0); } }
        if (cs_style_document(&s, &d, 0)) {
            layout L; lb_init(&L, &d, &s, 0);
            if (lb_build(&L) && lb_layout(&L, (int32_t)((200 + rnd() % 1200) * 64), 600 * 64)) {
                canvas cv; if (rd_canvas_init(&cv, 320, 240)) { rd_render(&L, &cv, 0, 0, 0); rd_canvas_free(&cv); }
            }
            lb_free(&L);
        }
        cs_free(&s); dom_free(&d); free(b);
    }
    for (int i = 0; i < nc; i++) free(corp[i]);
    printf("layout-fuzz: %ld runs without crash\n", n); return 0;
}

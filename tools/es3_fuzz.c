#include "../js/es3.h"
#include "es3_cases_run.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint32_t st = 0x9E3779B9u;
static uint32_t rnd(void) { st ^= st << 13; st ^= st >> 17; st ^= st << 5; return st; }
int main(int argc, char **argv) {
    uint32_t iters = argc > 1 ? (uint32_t)strtoul(argv[1], 0, 10) : 100000;
    static const char *tok[] = { "(", ")", "{", "}", "[", "]", ";", ",", ".", "new ", "function(){", "}()", "try{", "}catch(e){", "}finally{", "with(this){", "for(;;){", "while(1)", "/", "/*", "*/", "//", "'", "\"", "\\", "0x", "1e", "++", "--", "?", ":", "=", "in ", "instanceof ", "delete ", "typeof ", "void ", "this", "arguments", "eval(", "RegExp(", "Array(", "String(", "[]", "{}", "null", "undefined", "\n" };
    size_t ncase = sizeof es3_cases / sizeof es3_cases[0]; JS *J = 0; char buf[512], src[600];
    for (uint32_t it = 0; it < iters; it++) {
        if (!J || it % 25 == 0) { if (J) js_free(J); J = js_new(); J->gc_stress = (rnd() & 3) == 0; }
        const char *base = es3_cases[rnd() % ncase].code; size_t n = strlen(base); if (n > 300) n = 300;
        memcpy(src, base, n);
        for (int m = (int)(rnd() % 4) + 1; m--;) {
            uint32_t k = rnd() % 4, pos = n ? rnd() % n : 0;
            if (k == 0 && n) src[pos] = (char)rnd();
            else if (k == 1 && n) { uint32_t l = rnd() % 8 + 1; if (pos + l > n) l = (uint32_t)n - pos; memmove(src + pos, src + pos + l, n - pos - l); n -= l; }
            else if (k == 2 && n + 8 < 500 && n) { uint32_t l = rnd() % 8 + 1; if (pos + l > n) l = (uint32_t)n - pos; memmove(src + pos + l, src + pos, n - pos); n += l; }
            else { const char *t = tok[rnd() % (sizeof tok / sizeof *tok)]; size_t tl = strlen(t); if (n + tl < 580) { memmove(src + pos + tl, src + pos, n - pos); memcpy(src + pos, t, tl); n += tl; } }
        }
        J->ops_limit = 200000; jv r;
        if (js_run(J, src, (uint32_t)n, &r)) js_exc_text(J, buf, sizeof buf); else js_to_cstr(J, r, buf, sizeof buf);
        if (J->heap_bytes > (64u << 20)) { js_free(J); J = 0; }
    }
    if (J) js_free(J);
    printf("es3-fuzz iterations=%u ok\n", iters); return 0;
}

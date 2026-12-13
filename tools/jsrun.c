#include "../js/es3.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int js_print(JS *J, jv self, int argc, jv *argv, jv *ret) {
    static char line[1 << 14]; (void)self; *ret = JV_UNDEF;
    if (argc && js_to_cstr(J, argv[0], line, sizeof line)) puts(line);
    return 0;
}
int main(int argc, char **argv) {
    if (argc != 2) { fprintf(stderr, "usage: jsrun <file.js>\n"); return 2; }
    FILE *f = fopen(argv[1], "rb"); if (!f) { perror(argv[1]); return 2; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *src = n >= 0 ? malloc((size_t)n + 1) : 0;
    if (!src || fread(src, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(src); return 2; }
    fclose(f); src[n] = 0;
    JS *J = js_new(); if (!J) { free(src); return 2; }
    js_define_native(J, J->global, "print", js_print, 1);
    jv out = JV_UNDEF; int e = js_run(J, src, (uint32_t)n, &out);
    static char b[1 << 20]; uint32_t len = 0;
    if (!e && jv_isstr(out)) len = js_str_to_utf8(jv_str(out), b, sizeof b - 1);
    else if (e) { js_exc_text(J, b, sizeof b); len = (uint32_t)strlen(b); }
    b[len < sizeof b ? len : sizeof b - 1] = 0; puts(b);
    js_free(J); free(src); return e;
}

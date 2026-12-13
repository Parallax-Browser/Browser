#include "../js/es3.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    char *src = 0; size_t n = 0;
    if (argc >= 3 && !strcmp(argv[1], "-e")) { src = argv[2]; n = strlen(src); }
    else if (argc >= 2) {
        FILE *f = fopen(argv[1], "rb"); if (!f) { perror(argv[1]); return 2; }
        fseek(f, 0, SEEK_END); long l = ftell(f); fseek(f, 0, SEEK_SET);
        src = malloc((size_t)l + 1); n = fread(src, 1, (size_t)l, f); fclose(f);
    } else { fprintf(stderr, "usage: es3 -e code | es3 file.js\n"); return 2; }
    JS *J = js_new(); jv r; char buf[8192];
    if (js_run(J, src, (uint32_t)n, &r)) { js_exc_text(J, buf, sizeof buf); printf("EXCEPTION %s\n", buf); js_free(J); if (argc < 3) free(src); return 1; }
    js_to_cstr(J, r, buf, sizeof buf); printf("%s\n", buf);
    js_free(J); if (argc < 3 || strcmp(argv[1], "-e")) free(src); return 0;
}

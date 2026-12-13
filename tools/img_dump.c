#include "../codec/image.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv) {
    if (argc < 2) return 2; FILE *f = fopen(argv[1], "rb"); if (!f) return 2; fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc((size_t)n); if (fread(b, 1, (size_t)n, f) != (size_t)n) return 2; fclose(f);
    image im; if (!img_decode(&im, b, (uint32_t)n)) { printf("FAIL\n"); return 1; }
    printf("%u %u %u\n", im.w, im.h, im.nframes); fwrite(im.px, 4, (size_t)im.w * im.h * im.nframes, stdout); img_free(&im); return 0;
}

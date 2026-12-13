#include "../codec/image.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
    static uint8_t seed[8][200000], m[200000]; size_t len[8]; int ns = 0;
    for (int i = 1; i < argc && ns < 8; i++) { FILE *f = fopen(argv[i], "rb"); if (!f) continue; len[ns] = fread(seed[ns], 1, sizeof seed[0], f); fclose(f); ns++; }
    srand(1);
    for (int it = 0; it < 40000; it++) {
        int s = it % ns; size_t n = len[s]; memcpy(m, seed[s], n);
        for (int k = 1 + rand() % 8; k; k--) { size_t at = (size_t)rand() % n; if (rand() % 3 == 0) at %= (n < 600 ? n : 600); m[at] = (uint8_t)rand(); }
        if (rand() % 10 == 0) n = (size_t)rand() % n + 1;
        uint32_t w, h; if (!img_size(m, (uint32_t)n, &w, &h) || (uint64_t)w * h > 200000) continue;
        image im; if (img_decode_max(&im, m, (uint32_t)n, it % 4 ? (w * h) >> (2 * (it % 4)) : 0)) img_free(&im);
    }
    puts("img-fuzz ok"); return 0;
}

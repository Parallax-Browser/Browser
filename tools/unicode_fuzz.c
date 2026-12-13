#include "../core/unicode.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
int main(int argc, char **argv) {
    uint32_t n = argc > 1 ? (uint32_t)strtoul(argv[1], 0, 10) : 1000000u, x = 0x9e3779b9u, bad = 0;
    uint64_t sink = 0;
    clock_t t0 = clock();
    for (uint32_t i = 0; i < n; i++) {
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
        uint32_t cp = (i & 1) ? x : x % 0x110000u;
        uint8_t c = uni_category(cp); uint32_t u = uni_to_upper(cp), l = uni_to_lower(cp);
        if (c > UNI_Co || (cp > 0x10FFFF && (c != UNI_Cn || u != cp || l != cp)) || (cp <= 0x10FFFF && (u > 0x10FFFF || l > 0x10FFFF))) bad++;
        sink += c + u + l;
    }
    double s = (double)(clock() - t0) / CLOCKS_PER_SEC;
    printf("unicode-fuzz iterations=%u bad=%u  %.1f ns/iter (3 Lookups) sink=%llu\n", n, bad, s * 1e9 / n, (unsigned long long)sink);
    return bad != 0;
}

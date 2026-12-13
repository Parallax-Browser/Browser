#include "unicode.h"
#include "unicode_data.inc"
#include "ucd.inc"
#include <stdlib.h>
#include <string.h>

static uint32_t rec_of(uint32_t cp) {
    return uni_s2[(uint32_t)uni_s1[cp / UNI_BLOCK] * UNI_BLOCK + cp % UNI_BLOCK];
}
uint8_t uni_category(uint32_t cp) { return cp > 0x10FFFF ? UNI_Cn : uni_gc[rec_of(cp)]; }
uint32_t uni_to_upper(uint32_t cp) { return cp > 0x10FFFF ? cp : (uint32_t)((int32_t)cp + uni_up[rec_of(cp)]); }
uint32_t uni_to_lower(uint32_t cp) { return cp > 0x10FFFF ? cp : (uint32_t)((int32_t)cp + uni_lo[rec_of(cp)]); }
uint32_t uni_expected_checksum(void) { return UNI_CHECKSUM; }
uint32_t uni_checksum(void) {
    uint32_t h = 2166136261u;
    for (uint32_t cp = 0; cp <= 0x10FFFF; cp++) {
        uint32_t r = rec_of(cp), x[3] = { uni_gc[r], (uint32_t)uni_up[r], (uint32_t)uni_lo[r] };
        for (int i = 0; i < 3; i++) h = (h ^ x[i]) * 16777619u;
    }
    return h;
}

int uni_prop_find(const char *name, int kind) {
    int lo = 0, hi = (int)(sizeof up_names / sizeof *up_names);
    while (lo < hi) {
        int m = (lo + hi) / 2, c = strcmp(up_names[m].name, name); if (!c) c = up_names[m].kind - kind;
        if (!c) return m;
        if (c < 0) lo = m + 1; else hi = m;
    }
    return -1;
}
void uni_prop_ranges(int prop, void (*fn)(void *ctx, uint32_t lo, uint32_t hi), void *ctx) {
    if (prop < 0 || prop >= (int)(sizeof up_names / sizeof *up_names)) return;
    const uint8_t *p = up_pool + up_names[prop].at; uint32_t at = 0;
    for (uint32_t i = 0; i < up_names[prop].n; i++) {
        uint32_t v[2];
        for (int k = 0; k < 2; k++) { uint32_t x = 0; int shift = 0; while (*p & 0x80) { x |= (uint32_t)(*p++ & 0x7F) << shift; shift += 7; } v[k] = x | (uint32_t)*p++ << shift; }
        uint32_t a = at + v[0], b = a + v[1]; at = b; fn(ctx, a, b);
    }
}
static int ccc_of(uint32_t cp) {
    int lo = 0, hi = (int)(sizeof un_ccc / sizeof *un_ccc);
    while (lo < hi) { int m = (lo + hi) / 2; if (cp < un_ccc[m].lo) hi = m; else if (cp > un_ccc[m].hi) lo = m + 1; else return un_ccc[m].ccc; }
    return 0;
}
typedef struct { uint32_t *p; uint32_t n, cap; int bad; } cps;
static void add(cps *o, uint32_t c) {
    if (o->n == o->cap) { uint32_t cap = o->cap ? o->cap * 2 : 32; uint32_t *q = cap < (1u << 24) ? realloc(o->p, cap * sizeof *q) : 0; if (!q) { o->bad = 1; return; } o->p = q; o->cap = cap; }
    o->p[o->n++] = c;
}
static void decompose(cps *o, uint32_t c, int compat, int depth) {
    if (c >= 0xAC00 && c <= 0xD7A3) {
        uint32_t s = c - 0xAC00; add(o, 0x1100 + s / 588); add(o, 0x1161 + s % 588 / 28); if (s % 28) add(o, 0x11A7 + s % 28); return;
    }
    int lo = 0, hi = (int)(sizeof un_dec / sizeof *un_dec);
    while (c >= 0xA0 && depth < 8 && lo < hi) {
        int m = (lo + hi) / 2;
        if (c < un_dec[m].cp) hi = m; else if (c > un_dec[m].cp) lo = m + 1;
        else { if (un_dec[m].compat && !compat) break; for (int k = 0; k < un_dec[m].n; k++) decompose(o, un_pool[un_dec[m].at + k], compat, depth + 1); return; }
    }
    add(o, c);
}
static uint32_t compose_pair(uint32_t a, uint32_t b) {
    if (a >= 0x1100 && a <= 0x1112 && b >= 0x1161 && b <= 0x1175) return 0xAC00 + ((a - 0x1100) * 21 + b - 0x1161) * 28;
    if (a >= 0xAC00 && a <= 0xD7A3 && (a - 0xAC00) % 28 == 0 && b > 0x11A7 && b <= 0x11C2) return a + b - 0x11A7;
    int lo = 0, hi = (int)(sizeof un_comp / sizeof *un_comp);
    while (lo < hi) {
        int m = (lo + hi) / 2;
        if (a < un_comp[m].a || (a == un_comp[m].a && b < un_comp[m].b)) hi = m; else if (a > un_comp[m].a || b > un_comp[m].b) lo = m + 1; else return un_comp[m].c;
    }
    return 0;
}
uint32_t *uni_normalize(const uint32_t *in, uint32_t n, int compose, int compat, uint32_t *outn) {
    cps o = { 0, 0, 0, 0 };
    for (uint32_t i = 0; i < n && !o.bad; i++) decompose(&o, in[i], compat, 0);
    for (uint32_t i = 1; i < o.n; i++) {
        uint32_t c = o.p[i]; int cc = ccc_of(c); uint32_t j = i; if (!cc) continue;
        while (j && ccc_of(o.p[j - 1]) > cc) { o.p[j] = o.p[j - 1]; j--; if (i - j > 1024) break; }
        o.p[j] = c;
    }
    if (compose && o.n) {
        uint32_t w = 1, starter = 0; int last = ccc_of(o.p[0]) ? 256 : 0;
        for (uint32_t i = 1; i < o.n; i++) {
            uint32_t c = o.p[i]; int cc = ccc_of(c); uint32_t m = 0;
            if (last == 0 ? starter == w - 1 || cc : last < cc) m = compose_pair(o.p[starter], c);
            if (m) { o.p[starter] = m; continue; }
            if (!cc) { starter = w; last = 0; } else last = cc;
            o.p[w++] = c;
        }
        o.n = w;
    }
    if (o.bad) { free(o.p); return 0; }
    if (!o.p) o.p = malloc(sizeof *o.p);
    *outn = o.n; return o.p;
}

#include "wiiu.h"
#include <coreinit/codegen.h>
#include <coreinit/cache.h>
#include <coreinit/mutex.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint32_t off, len; } span;
static uint8_t *g_base; static uint32_t g_size, g_ready; static span g_free[64]; static int g_nfree; static OSMutex g_mu;
static void init(void) {
    if (g_ready) return;
    g_ready = 1; OSInitMutex(&g_mu);
    void *a = 0; uint32_t n = 0; OSGetCodegenVirtAddrRange(&a, &n);
    if (!a || n < 4096) return;
    g_base = a; g_size = n & ~31u; g_free[0].off = 0; g_free[0].len = g_size; g_nfree = 1;
}
int wiiu_code_available(void) { init(); return g_base != 0; }
void *wiiu_code_alloc(uint32_t n) {
    init(); if (!g_base) return 0; n = (n + 31u) & ~31u; void *r = 0;
    OSLockMutex(&g_mu);
    for (int i = 0; i < g_nfree; i++) if (g_free[i].len >= n) { r = g_base + g_free[i].off; g_free[i].off += n; g_free[i].len -= n; if (!g_free[i].len) g_free[i] = g_free[--g_nfree]; break; }
    OSUnlockMutex(&g_mu); return r;
}
void wiiu_code_free(void *p, uint32_t n) {
    if (!p || !g_base) return; n = (n + 31u) & ~31u; uint32_t off = (uint32_t)((uint8_t *)p - g_base);
    OSLockMutex(&g_mu);
    for (int i = 0; i < g_nfree; i++) {
        if (g_free[i].off + g_free[i].len == off) { g_free[i].len += n; OSUnlockMutex(&g_mu); return; }
        if (off + n == g_free[i].off) { g_free[i].off = off; g_free[i].len += n; OSUnlockMutex(&g_mu); return; }
    }
    if (g_nfree < (int)(sizeof g_free / sizeof *g_free)) { g_free[g_nfree].off = off; g_free[g_nfree].len = n; g_nfree++; }
    OSUnlockMutex(&g_mu);
}
int wiiu_code_write(void *dst, const void *src, uint32_t n) {
    if (!g_base || !dst || !n) return 0;
    if (!OSCodegenCopy(dst, (void *)src, n)) return 0;
    ICInvalidateRange(dst, n); return 1;
}

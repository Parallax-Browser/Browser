#include "../js/es3.h"
#include <stdio.h>
#include <string.h>

typedef struct { int version; int (*run)(const char *script, char *out, size_t cap); int (*twice)(int x); unsigned long long (*divide)(unsigned long long a, unsigned long long b); } probe;

static int counter;
static char zeroed[5000];
static int twice(int x) { counter++; return x * 2 + zeroed[x & 4095]; }
static unsigned long long divide(unsigned long long a, unsigned long long b) { return a / b; }
static int run(const char *script, char *out, size_t cap) {
    JS *J = js_new(); if (!J) return 0;
    jv r = JV_UNDEF; int e = js_run(J, script, (uint32_t)strlen(script), &r);
    if (e) js_exc_text(J, out, (uint32_t)cap); else js_to_cstr(J, r, out, (uint32_t)cap);
    js_free(J); return !e;
}
const void *plx_get_api(void) {
    static const probe p = { 41, run, twice, divide };
    return &p;
}

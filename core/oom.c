#include "oom.h"
#include "../platform/platform.h"
#include <stdlib.h>
#include <string.h>

static oom_frame *g_top[PLAT_TL_SLOTS];
static unsigned g_hits;

void oom_push_(oom_frame *f) { int s = plat_tl_slot(); f->up = g_top[s]; g_top[s] = f; }
void oom_leave(oom_frame *f) { g_top[plat_tl_slot()] = f->up; }
int oom_active(void) { return g_top[plat_tl_slot()] != 0; }
unsigned oom_count(void) { return g_hits; }

void oom_fail(size_t n) {
    if (n >= OOM_LIMIT) return;
    oom_frame *f = g_top[plat_tl_slot()];
    if (!f) return;
    g_hits++;
    longjmp(f->jb, 1);
}

void *__real_malloc(size_t n);
void *__real_calloc(size_t a, size_t b);
void *__real_realloc(void *p, size_t n);
char *__real_strdup(const char *s);

void *__wrap_malloc(size_t n) { void *p = __real_malloc(n); if (!p && n) oom_fail(n); return p; }
void *__wrap_calloc(size_t a, size_t b) { void *p = __real_calloc(a, b); if (!p && a && b) oom_fail(a * b); return p; }
void *__wrap_realloc(void *q, size_t n) { void *p = __real_realloc(q, n); if (!p && n) oom_fail(n); return p; }
char *__wrap_strdup(const char *s) { char *p = __real_strdup(s); if (!p) oom_fail(strlen(s) + 1); return p; }

#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <ucontext.h>
extern void a64_swap(a64_regs *from, const a64_regs *to);
extern void a64_start(void);
int getcontext(ucontext_t *c) { memset(c, 0, sizeof *c); return 0; }
void makecontext(ucontext_t *c, void (*fn)(void), int argc, ...) {
    va_list ap; va_start(ap, argc); unsigned a = argc > 0 ? va_arg(ap, unsigned) : 0, b = argc > 1 ? va_arg(ap, unsigned) : 0; va_end(ap);
    uintptr_t top = ((uintptr_t)c->uc_stack.ss_sp + c->uc_stack.ss_size - 64) & ~(uintptr_t)15;
    memset(&c->r, 0, sizeof c->r);
    c->r.sp = top; c->r.lr = (uint64_t)(uintptr_t)a64_start;
    c->r.x[0] = (uint64_t)(uintptr_t)fn; c->r.x[1] = a; c->r.x[2] = b;
}
int swapcontext(ucontext_t *from, const ucontext_t *to) { a64_swap(&from->r, &to->r); return 0; }

#include <malloc.h>
#include <stdlib.h>
__attribute__((constructor(101))) static void plx_untag_heap(void) {
#ifndef M_BIONIC_SET_HEAP_TAGGING_LEVEL
#define M_BIONIC_SET_HEAP_TAGGING_LEVEL (-204)
#endif
    mallopt(M_BIONIC_SET_HEAP_TAGGING_LEVEL, 0);
}

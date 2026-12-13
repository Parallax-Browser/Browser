#ifndef PARALLAX_WII_UCONTEXT_H
#define PARALLAX_WII_UCONTEXT_H
#include <stddef.h>
#include <stdint.h>
typedef struct { uint32_t r1, lr, cr, r2, r13, gpr[18], pad; double fpr[18]; } ppc_regs;
typedef struct ucontext { ppc_regs r; struct { void *ss_sp; size_t ss_size; } uc_stack; struct ucontext *uc_link; } ucontext_t;
int  getcontext(ucontext_t *c);
void makecontext(ucontext_t *c, void (*fn)(void), int argc, ...);
int  swapcontext(ucontext_t *from, const ucontext_t *to);
#endif

#ifndef PARALLAX_ANDROID_UCONTEXT_H
#define PARALLAX_ANDROID_UCONTEXT_H
#include <stddef.h>
#include <stdint.h>
typedef struct { uint64_t x[10], fp, lr, sp; double d[8]; } a64_regs;
typedef struct ucontext { a64_regs r; struct { void *ss_sp; size_t ss_size; } uc_stack; struct ucontext *uc_link; } ucontext_t;
int  getcontext(ucontext_t *c);
void makecontext(ucontext_t *c, void (*fn)(void), int argc, ...);
int  swapcontext(ucontext_t *from, const ucontext_t *to);
#endif

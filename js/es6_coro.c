#define _DEFAULT_SOURCE 1
#include "es3_int.h"
#include "../core/mem.h"
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <ucontext.h>

#if defined(__SANITIZE_ADDRESS__)
#include <sanitizer/common_interface_defs.h>
#define CO_STACK (8u << 20)
#define ASAN_START(fake, bottom, size) __sanitizer_start_switch_fiber(fake, bottom, size)
#define ASAN_FINISH(fake, bottom, size) __sanitizer_finish_switch_fiber(fake, bottom, size)
#else
#ifndef CO_STACK
#define CO_STACK (4u << 20)
#endif
#define ASAN_START(fake, bottom, size) ((void)(fake), (void)(bottom), (void)(size))
#define ASAN_FINISH(fake, bottom, size) ((void)(fake), (void)(bottom), (void)(size))
#endif
#define CO_VALUES 8192u

struct js_ctx {
    struct js_ctx *up;
    jv *stack, *sp, *stack_end; jobj *scope, *fenv; int strict, depth, edepth, returning, shorting; jstr *label;
    jv retval, compl_v, this_v, exc; uintptr_t cs_limit; coro *co;
};
struct coro {
    JS *J; ucontext_t ctx, back; uint8_t *cstack; size_t cslen;
    struct js_ctx own;
    node *f; int started, done, running;
    int kind, mode; jv transfer;
    const void *asan_back; size_t asan_back_len;
};

static void save(JS *J, struct js_ctx *c) {
    c->stack = J->stack; c->sp = J->sp; c->stack_end = J->stack_end; c->scope = J->scope; c->fenv = J->fenv; c->strict = J->strict; c->depth = J->depth; c->edepth = J->edepth;
    c->returning = J->returning; c->shorting = J->shorting; c->label = J->label; c->retval = J->retval; c->compl_v = J->compl_v; c->this_v = J->this_v; c->exc = J->exc; c->cs_limit = J->cs_limit; c->co = J->co;
}
static void load(JS *J, const struct js_ctx *c) {
    J->stack = c->stack; J->sp = c->sp; J->stack_end = c->stack_end; J->scope = c->scope; J->fenv = c->fenv; J->strict = c->strict; J->depth = c->depth; J->edepth = c->edepth;
    J->returning = c->returning; J->shorting = c->shorting; J->label = c->label; J->retval = c->retval; J->compl_v = c->compl_v; J->this_v = c->this_v; J->cs_limit = c->cs_limit; J->co = c->co;
}

#ifdef __linux__
static jv *co_values_alloc(void) { void *m = mmap(0, CO_VALUES * sizeof(jv), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0); return m == MAP_FAILED ? 0 : m; }
static void co_values_free(jv *v) { munmap(v, CO_VALUES * sizeof(jv)); }
#else
static jv *co_values_alloc(void) { return mem_region(MEM_JS, CO_VALUES * sizeof(jv)); }
static void co_values_free(jv *v) { mem_region_free(MEM_JS, v, CO_VALUES * sizeof(jv)); }
#endif
coro *co_new(JS *J, jobj *scope, jobj *fenv, node *f) {
    coro *co = calloc(1, sizeof *co); if (!co) return 0;
    co->J = J; co->f = f;
    jv *vs = co_values_alloc(); if (!vs) { free(co); return 0; }
    co->own.stack = co->own.sp = vs; co->own.stack_end = vs + CO_VALUES - 64;
    co->own.scope = scope; co->own.fenv = fenv; co->own.strict = J->strict; co->own.this_v = J->this_v;
    co->own.retval = co->own.compl_v = co->own.exc = JV_UNDEF; co->own.co = co; co->transfer = JV_UNDEF;
    J->gc_pressure += 16 * 1024;
    return co;
}
static void co_release(coro *co) {
    if (co->cstack) { munmap(co->cstack, co->cslen); co->cstack = 0; }
    if (co->own.stack) { co_values_free(co->own.stack); co->own.stack = co->own.sp = co->own.stack_end = 0; }
}
void co_free(coro *co) { if (!co) return; co_release(co); free(co); }
int co_done(const coro *co) { return co->done; }
int co_running(const coro *co) { return co->running; }
void co_mark(JS *J, coro *co) {
    js_gc_mark(J, co->transfer);
    if (co->done || co->running) return;
    struct js_ctx *c = &co->own;
    for (jv *p = c->stack; p < c->sp; p++) js_gc_mark(J, *p);
    if (c->scope) js_gc_mark(J, jv_fromobj(c->scope));
    if (c->fenv) js_gc_mark(J, jv_fromobj(c->fenv));
    if (c->label) js_gc_mark(J, jv_fromstr(c->label));
    js_gc_mark(J, c->retval); js_gc_mark(J, c->compl_v); js_gc_mark(J, c->this_v);
}

static void entry(unsigned hi, unsigned lo) {
    coro *co = (coro *)(uintptr_t)(((uint64_t)hi << 32) | lo);
    ASAN_FINISH(0, &co->asan_back, &co->asan_back_len);
    JS *J = co->J;
    jv ret = JV_UNDEF;
    int e;
    if (co->mode == RS_THROW) { J->exc = co->transfer; e = 1; }
    else if (co->mode == RS_RETURN) { ret = co->transfer; e = 0; }
    else {
        if (J->sp + 4 < J->stack_end) { if (J->scope) *J->sp++ = jv_fromobj(J->scope); if (J->fenv) *J->sp++ = jv_fromobj(J->fenv); *J->sp++ = J->this_v; *J->sp++ = J->callee; }
        e = js_exec_body(J, co->f, &ret);
    }
    if (J->returning) { J->returning = 0; ret = J->retval; e = 0; }
    co->kind = e ? CO_THROW : CO_RETURN;
    co->transfer = e ? J->exc : ret;
    co->done = 1;
    ASAN_START(0, co->asan_back, co->asan_back_len);
    swapcontext(&co->ctx, &co->back);
}
int co_resume(JS *J, coro *co, int mode, jv val, jv *out) {
    if (co->done || co->running) { *out = JV_UNDEF; return CO_RETURN; }
    co->mode = mode; co->transfer = val;
    if (!co->started) {
        if (mode != RS_NEXT) {
            co->done = 1; co_release(co);
            if (mode == RS_THROW) { J->exc = val; *out = val; return CO_THROW; }
            *out = val; return CO_RETURN;
        }
        size_t len = CO_STACK + 4096;
        uint8_t *m = mmap(0, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (m == MAP_FAILED) { js_throw(J, -1, "out of memory"); *out = J->exc; return CO_THROW; }
        mprotect(m, 4096, PROT_NONE);
        co->cstack = m; co->cslen = len;
        co->own.cs_limit = (uintptr_t)m + 4096 + 48 * 1024;
        getcontext(&co->ctx); co->ctx.uc_stack.ss_sp = m + 4096; co->ctx.uc_stack.ss_size = CO_STACK; co->ctx.uc_link = 0;
        uint64_t p = (uint64_t)(uintptr_t)co;
        makecontext(&co->ctx, (void (*)(void))entry, 2, (unsigned)(p >> 32), (unsigned)p);
        co->started = 1;
    }
    struct js_ctx caller; save(J, &caller); caller.up = J->ctxs; J->ctxs = &caller;
    int outer_depth = J->depth;
    load(J, &co->own); J->depth = outer_depth + 1;
    co->running = 1;
    void *fake = 0;
    ASAN_START(&fake, co->cstack + 4096, CO_STACK);
    swapcontext(&co->back, &co->ctx);
    ASAN_FINISH(fake, 0, 0);
    co->running = 0;
    int kind = co->kind; jv v = co->transfer;
    if (!co->done) save(J, &co->own);
    J->ctxs = caller.up; load(J, &caller);
    J->exc = kind == CO_THROW ? v : caller.exc;
    if (co->done) co_release(co);
    *out = v; return kind;
}
int co_yield_(JS *J, int kind, jv val, jv *sent) {
    coro *co = J->co;
    co->kind = kind; co->transfer = val;
    void *fake = 0;
    ASAN_START(&fake, co->asan_back, co->asan_back_len);
    swapcontext(&co->ctx, &co->back);
    ASAN_FINISH(fake, &co->asan_back, &co->asan_back_len);
    *sent = co->transfer;
    return co->mode;
}

void js_mark_ctxs(JS *J) {
    for (struct js_ctx *c = J->ctxs; c; c = c->up) {
        for (jv *p = c->stack; p < c->sp; p++) js_gc_mark(J, *p);
        if (c->scope) js_gc_mark(J, jv_fromobj(c->scope));
        if (c->fenv) js_gc_mark(J, jv_fromobj(c->fenv));
        if (c->label) js_gc_mark(J, jv_fromstr(c->label));
        js_gc_mark(J, c->retval); js_gc_mark(J, c->compl_v); js_gc_mark(J, c->this_v); js_gc_mark(J, c->exc);
    }
}

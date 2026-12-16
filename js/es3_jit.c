#include "es3_int.h"
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#if !defined(DISABLE_JIT) && ((defined(__x86_64__) && defined(__linux__)) || (defined(__PPC__) && !defined(__powerpc64__)) || defined(__aarch64__))
#define _JIT 1
#if defined(__WIIU__)
#include "../platform/wiiu/wiiu.h"
#elif defined(HW_RVL)
#include <malloc.h>
#include <ogc/cache.h>
#else
#include <sys/mman.h>
#endif
#endif

#ifdef _JIT
#define MAX_VARS 32
#define MAX_ARR 8
#define MAX_MATH 8
#define MAX_DEPTH 9
#define MAX_FUNCS 512
#define MAX_POOL 64
#define MAX_PFIX 256
#define MAX_CODE 32768
#define MAX_LOCALS 16

enum { EL_I8, EL_U8, EL_U8C, EL_I16, EL_U16, EL_I32, EL_U32, EL_F32, EL_F64, EL_NUMS  };
enum { VK_VAR, VK_LENGTH, VK_LOCAL };
typedef struct { JS *J; struct { uint8_t *data; uint64_t len; } a[MAX_ARR]; } jitctx;
typedef uint64_t (*loop_fn)(double *vars, uint32_t budget, jitctx *ctx);
#define R_DONE (1ull << 63)
#define R_BAIL (1ull << 62)
#define R_HALT (1ull << 61)
struct jitfn {
    loop_fn fn; void *mem; size_t size;
    uint32_t nvars; jstr *names[MAX_VARS]; uint8_t kind[MAX_VARS]; uint32_t written;
    uint32_t narr; jstr *arr[MAX_ARR]; uint8_t el[MAX_ARR]; uint8_t arr_written[MAX_ARR];
    uint32_t nmath; jstr *math_name[MAX_MATH]; jv math_value[MAX_MATH];
};
struct jitstate { struct jitfn *f; uint32_t n; };

#define MAX_FIXUPS 64
typedef struct label { uint32_t at[MAX_FIXUPS]; int n; } label;
typedef struct jloop { struct jloop *up; label brk, cont; } jloop;
typedef struct {
    uint8_t *c; uint32_t n; int bad; struct jitfn *f; JS *J;
    jloop *loop; int inner;
    int stored, raw_read;
    label bail, halt;
    struct { jstr *name; uint8_t slot, ready; } local[MAX_LOCALS]; int nlocal;
    int counting; uint32_t use[MAX_VARS]; int8_t cache[MAX_VARS]; int8_t cslot[8]; int ncache;
    uint64_t pool[MAX_POOL]; int npool; struct { uint32_t at; uint16_t k; } pfix[MAX_PFIX]; int npfix; uint32_t pbase;
} as;
static void cache_flush(as *a);
static void cache_reload(as *a);
enum { REL_LT, REL_GT, REL_LE, REL_GE, REL_EQ };
static void add_fixup(as *a, label *l) { if (l->n >= MAX_FIXUPS) { a->bad = 1; return; } l->at[l->n++] = a->n; }
static void be_patch(as *a, uint32_t at, uint32_t target);
static void be_place(as *a, label *l) { if (!a->bad) for (int i = 0; i < l->n; i++) be_patch(a, l->at[i], a->n); l->n = 0; }

static int32_t i32(double d) {
    uint64_t u; memcpy(&u, &d, 8);
    int e = (int)(u >> 52 & 0x7ff) - 1023; if (e < 0 || e > 83) return 0;
    uint64_t m = (u & 0xfffffffffffffull) | 1ull << 52;
    uint32_t r = (uint32_t)(e > 52 ? m << (e - 52) : m >> (52 - e));
    return (int32_t)(u >> 63 ? 0u - r : r);
}
static double h_mod(double x, double y) {
    if (x > 0 && x <= 2147483647.0 && y > 0 && y <= 2147483647.0 && x == (double)(int32_t)x && y == (double)(int32_t)y) return (double)((int32_t)x % (int32_t)y);
    return isinf(y) && !isinf(x) ? x : fmod(x, y);
}
static double h_exp(double x, double y) { return (y != y || (isinf(y) && fabs(x) == 1)) ? NAN : y == 0 ? 1 : pow(x, y); }
static double h_and(double x, double y) { return (double)(i32(x) & i32(y)); }
static double h_or(double x, double y) { return (double)(i32(x) | i32(y)); }
static double h_xor(double x, double y) { return (double)(i32(x) ^ i32(y)); }
static double h_shl(double x, double y) { return (double)(int32_t)((uint32_t)i32(x) << ((uint32_t)i32(y) & 31)); }
static double h_shr(double x, double y) { return (double)(i32(x) >> ((uint32_t)i32(y) & 31)); }
static double h_ushr(double x, double y) { return (double)((uint32_t)i32(x) >> ((uint32_t)i32(y) & 31)); }
static double h_bnot(double x, double y) { (void)y; return (double)~i32(x); }
static double h_toint(double x, double y) { (void)y; return (double)i32(x); }
static uint64_t h_more(jitctx *c) {
    JS *J = c->J;
    if (J->breathe && J->breathe(J)) return 0;
    if (J->ops_limit) { if (J->ops + 100000 >= J->ops_limit) return 0; J->ops += 100000; }
    return 100000;
}
#ifdef __x86_64__
#include "es3_jit_x86.h"
#elif defined(__aarch64__)
#include "es3_jit_a64.h"
#else
#include "es3_jit_ppc.h"
#endif

static void be_load_var(as *a, int reg, int slot) {
    if (a->counting && slot < MAX_VARS) a->use[slot] += 1u + 8u * (uint32_t)a->inner;
    int c = slot < MAX_VARS ? a->cache[slot] : -1;
    if (c >= 0) be_mov(a, reg, CACHE0 + c); else be_load_mem(a, reg, slot);
}
static void be_store_var(as *a, int slot, int reg) {
    if (a->counting && slot < MAX_VARS) a->use[slot] += 1u + 8u * (uint32_t)a->inner;
    int c = slot < MAX_VARS ? a->cache[slot] : -1;
    if (c >= 0) be_mov(a, CACHE0 + c, reg); else be_store_mem(a, slot, reg);
}
static void cache_flush(as *a) { for (int k = 0; k < a->ncache; k++) be_store_mem(a, a->cslot[k], CACHE0 + k); }
static void cache_reload(as *a) { for (int k = 0; k < a->ncache; k++) be_load_mem(a, CACHE0 + k, a->cslot[k]); }
static void arith(as *a, int op, int d) {
    switch (op) {
    case OP_ADD: be_add(a, d, d + 1); return;
    case OP_SUB: be_sub(a, d, d + 1); return;
    case OP_MUL: be_mul(a, d, d + 1); return;
    case OP_DIV: be_div(a, d, d + 1); return;
    case OP_MOD: be_call(a, h_mod, d); return;
    case OP_EXP: be_call(a, h_exp, d); return;
    case OP_AND: case OP_OR: case OP_XOR: case OP_SHL: case OP_SHR: case OP_USHR: be_bitop(a, op, d); return;
    default: a->bad = 1; return;
    }
}

static int local_of(const as *a, const jstr *name) { for (int i = a->nlocal - 1; i >= 0; i--) if (a->local[i].name == name) return i; return -1; }
static int new_slot(as *a, jstr *name, int kind) {
    struct jitfn *f = a->f;
    if (f->nvars == MAX_VARS) { a->bad = 1; return 0; }
    f->names[f->nvars] = name; f->kind[f->nvars] = (uint8_t)kind; return (int)f->nvars++;
}
static int var_slot(as *a, jstr *name, int write) {
    struct jitfn *f = a->f;
    int l = local_of(a, name);
    if (l >= 0) { if (!a->local[l].ready) a->bad = 1; return a->local[l].slot; }
    for (uint32_t i = 0; i < f->narr; i++) if (f->arr[i] == name) a->bad = 1;
    uint32_t i = 0; while (i < f->nvars && !(f->names[i] == name && f->kind[i] == VK_VAR)) i++;
    if (i == f->nvars) i = (uint32_t)new_slot(a, name, VK_VAR);
    if (write && !a->bad) f->written |= 1u << i;
    return (int)i;
}
static jv peek(as *a, jstr *name) { jv *s = js_ident_slot(a->J, name, 0); return s ? *s : JV_UNDEF; }
static int array_kind(jv v) {
    if (!jv_isobj(v)) return -1;
    jobj *o = jv_obj(v);
    if (o->cls == C_TYPED && o->ecount >= 4) { int k = (int)jv_dbl(o->el[1]); return k >= EL_I8 && k <= EL_F64 ? k : -1; }
    return o->cls == C_ARRAY && !o->host ? EL_NUMS : -1;
}
static int array_slot(as *a, node *base) {
    struct jitfn *f = a->f;
    if (base->type != N_IDENT || local_of(a, base->s) >= 0) { a->bad = 1; return 0; }
    for (uint32_t i = 0; i < f->narr; i++) if (f->arr[i] == base->s) return (int)i;
    for (uint32_t i = 0; i < f->nvars; i++) if (f->names[i] == base->s && f->kind[i] == VK_VAR) a->bad = 1;
    int k = array_kind(peek(a, base->s));
    if (k < 0 || f->narr == MAX_ARR) { a->bad = 1; return 0; }
    f->arr[f->narr] = base->s; f->el[f->narr] = (uint8_t)k; return (int)f->narr++;
}
static int length_slot(as *a, jstr *name) {
    struct jitfn *f = a->f;
    if (local_of(a, name) >= 0) { a->bad = 1; return 0; }
    for (uint32_t i = 0; i < f->nvars; i++) if (f->names[i] == name && f->kind[i] == VK_LENGTH) return (int)i;
    for (uint32_t i = 0; i < f->nvars; i++) if (f->names[i] == name && f->kind[i] == VK_VAR) a->bad = 1;
    jv v = peek(a, name);
    if (!jv_isstr(v) && array_kind(v) < 0) { a->bad = 1; return 0; }
    return new_slot(a, name, VK_LENGTH);
}
static int is_length(const node *e) { return e->type == N_MEMBER && !(e->flags & (MF_COMPUTED | MF_OPT)) && e->a->type == N_IDENT && e->b->s->len == 6 && e->b->s->s[0] == 'l' && e->b->s->s[1] == 'e' && e->b->s->s[2] == 'n' && e->b->s->s[3] == 'g' && e->b->s->s[4] == 't' && e->b->s->s[5] == 'h'; }
static int is_element(const node *e) { return e->type == N_MEMBER && (e->flags & MF_COMPUTED) && !(e->flags & MF_OPT) && e->a->type == N_IDENT; }

static void expr(as *a, node *e, int d);
static void numeric(as *a, node *e, int d);
static void element_read(as *a, node *e, int d, int raw) {
    int ai = array_slot(a, e->a); if (a->bad) return;
    numeric(a, e->b, d); if (a->bad) return;
    label out = { 0 }, done = { 0 };
    be_index(a, ai, d, &out); be_load(a, a->f->el[ai], d); be_jump(a, &done);
    be_place(a, &out);
    if (raw) { if (a->stored) a->bad = 1; a->raw_read = 1; be_jump(a, &a->bail); }
    else be_const(a, d, NAN);
    be_place(a, &done);
}
static void element_store(as *a, int ai, int d, int v) {
    int kind = a->f->el[ai];
    if (kind == EL_NUMS) { a->bad = 1; return; }
    a->stored = 1; a->f->arr_written[ai] = 1;
    label out = { 0 };
    be_store_prepare(a, kind, v);
    be_index(a, ai, d, &out);
    be_store(a, kind);
    be_place(a, &out);
}

static void cond(as *a, node *e, int d, int sense, label *l);
static void assign(as *a, node *target, int op, node *value, int d);
static void update(as *a, node *e, int d) {
    node *t = e->a; double step = e->op == OP_INC ? 1 : -1; int post = e->flags != 0;
    if (d + 3 >= MAX_DEPTH || !t) { a->bad = 1; return; }
    if (t->type == N_IDENT) {
        int v = var_slot(a, t->s, 1); if (a->bad) return;
        be_load_var(a, d, v); be_const(a, d + 1, step);
        if (post) { be_mov(a, d + 2, d); be_add(a, d + 2, d + 1); be_store_var(a, v, d + 2); }
        else { be_add(a, d, d + 1); be_store_var(a, v, d); }
    } else if (is_element(t)) {
        int ai = array_slot(a, t->a); if (a->bad) return;
        numeric(a, t->b, d); if (a->bad) return;
        label out = { 0 }, done = { 0 };
        be_index(a, ai, d, &out); be_load(a, a->f->el[ai], d + 1); be_jump(a, &done);
        be_place(a, &out); be_const(a, d + 1, NAN); be_place(a, &done);
        be_const(a, d + 2, step); be_mov(a, d + 3, d + 1); be_add(a, d + 3, d + 2);
        element_store(a, ai, d, d + 3);
        be_mov(a, d, d + 1); if (!post) { be_const(a, d + 1, step); be_add(a, d, d + 1); }
    } else a->bad = 1;
}
static void math_call(as *a, node *e, int d) {
    node *c = e->a;
    if (c->type != N_MEMBER || (c->flags & (MF_COMPUTED | MF_OPT)) || (e->flags & MF_OPT) || c->a->type != N_IDENT || local_of(a, c->a->s) >= 0) { a->bad = 1; return; }
    jstr *m = c->a->s; if (!(m->len == 4 && m->s[0] == 'M' && m->s[1] == 'a' && m->s[2] == 't' && m->s[3] == 'h')) { a->bad = 1; return; }
    jv math = peek(a, m); prop *p = jv_isobj(math) ? js_find_own(jv_obj(math), c->b->s) : 0;
    if (!p || (p->flags & PF_ACCESSOR) || !jv_isobj(p->val) || jv_obj(p->val)->cls != C_FUNCTION) { a->bad = 1; return; }
    int want = 0; js_math_fn fn = js_math_direct(jv_obj(p->val), &want); if (!fn) { a->bad = 1; return; }
    struct jitfn *f = a->f; uint32_t k = 0; while (k < f->nmath && f->math_name[k] != c->b->s) k++;
    if (k == f->nmath) { if (k == MAX_MATH) { a->bad = 1; return; } f->math_name[k] = c->b->s; f->math_value[k] = p->val; f->nmath++; }
    int argc = 0; for (node *x = e->b; x; x = x->next) argc++;
    if (!argc || (want > 0 && argc != want) || d + 1 >= MAX_DEPTH) { a->bad = 1; return; }
    numeric(a, e->b, d); if (a->bad) return;
    if (want == 1) be_call(a, fn, d);
    else {
        node *x = e->b->next;
        for (; x; x = x->next) { numeric(a, x, d + 1); if (a->bad) return; be_call(a, fn, d); }
    }
}
static void numeric(as *a, node *e, int d) {
    if (a->bad || !e || d >= MAX_DEPTH) { a->bad = 1; return; }
    if (is_element(e)) element_read(a, e, d, 0); else expr(a, e, d);
}
static void expr(as *a, node *e, int d) {
    if (a->bad || !e || d >= MAX_DEPTH) { a->bad = 1; return; }
    switch (e->type) {
    case N_NUM: if (e->s) break; be_const(a, d, e->num); return;
    case N_IDENT: { int v = var_slot(a, e->s, 0); if (!a->bad) be_load_var(a, d, v); return; }
    case N_MEMBER:
        if (is_element(e)) { element_read(a, e, d, 1); return; }
        if (is_length(e)) { int v = length_slot(a, e->a->s); if (!a->bad) be_load_var(a, d, v); return; }
        break;
    case N_CALL: math_call(a, e, d); return;
    case N_UNARY:
        if (e->op == OP_POS) { numeric(a, e->a, d); return; }
        if (e->op == OP_NEG) { numeric(a, e->a, d); be_neg(a, d); return; }
        if (e->op == OP_BNOT) { numeric(a, e->a, d); if (!a->bad) be_bitop(a, OP_BNOT, d); return; }
        break;
    case N_BINARY:
        if (d + 1 >= MAX_DEPTH) break;
        numeric(a, e->a, d); numeric(a, e->b, d + 1); if (a->bad) return;
        arith(a, e->op, d); return;
    case N_LOGOR: {
        label done = { 0 };
        numeric(a, e->a, d); if (a->bad) return;
        be_truthy(a, d, 1, &done);
        expr(a, e->b, d); be_place(a, &done); return; }
    case N_COND: {
        label other = { 0 }, end = { 0 };
        cond(a, e->a, d, 0, &other); expr(a, e->b, d); be_jump(a, &end); be_place(a, &other); expr(a, e->c, d); be_place(a, &end); return; }
    case N_ASSIGN: assign(a, e->a, e->op, e->b, d); return;
    case N_UPDATE: update(a, e, d); return;
    case N_SEQ: { node *x = e->a; if (x->type == N_ASSIGN || x->type == N_UPDATE || x->type == N_SEQ) { expr(a, x, d); expr(a, e->b, d); return; } break; }
    default: break;
    }
    a->bad = 1;
}
static void cond(as *a, node *e, int d, int sense, label *l) {
    if (a->bad || !e || d >= MAX_DEPTH) { a->bad = 1; return; }
    if (e->type == N_UNARY && e->op == OP_NOT) { cond(a, e->a, d, !sense, l); return; }
    if (e->type == N_LOGAND || e->type == N_LOGOR) {
        int decides = e->type == N_LOGOR;
        if (sense == decides) { cond(a, e->a, d, sense, l); cond(a, e->b, d, sense, l); }
        else { label skip = { 0 }; cond(a, e->a, d, decides, &skip); cond(a, e->b, d, sense, l); be_place(a, &skip); }
        return;
    }
    if (e->type == N_BINARY && (e->op == OP_LT || e->op == OP_GT || e->op == OP_LE || e->op == OP_GE || e->op == OP_EQ || e->op == OP_NE || e->op == OP_SEQ || e->op == OP_SNE)) {
        if (d + 1 >= MAX_DEPTH) { a->bad = 1; return; }
        if (e->op >= OP_EQ && is_element(e->a) && is_element(e->b)) { expr(a, e->a, d); expr(a, e->b, d + 1); }
        else { numeric(a, e->a, d); numeric(a, e->b, d + 1); }
        if (a->bad) return;
        int x = d, y = d + 1;
        switch (e->op) {
        case OP_LT: be_compare(a, x, y, REL_LT, sense != 0, l); return;
        case OP_GT: be_compare(a, x, y, REL_GT, sense != 0, l); return;
        case OP_LE: be_compare(a, x, y, REL_LE, sense != 0, l); return;
        case OP_GE: be_compare(a, x, y, REL_GE, sense != 0, l); return;
        default: be_compare(a, x, y, REL_EQ, (e->op == OP_EQ || e->op == OP_SEQ) == (sense != 0), l); return;
        }
    }
    numeric(a, e, d); if (a->bad) return;
    be_truthy(a, d, sense != 0, l);
}
static void assign(as *a, node *target, int op, node *value, int d) {
    if (!target || d + 2 >= MAX_DEPTH) { a->bad = 1; return; }
    if (target->type == N_IDENT) {
        if (op == OP_NONE) { expr(a, value, d); if (a->bad) return; }
        else {
            int v = var_slot(a, target->s, 0); if (a->bad) return;
            be_load_var(a, d, v); numeric(a, value, d + 1); if (a->bad) return; arith(a, op, d);
        }
        int v = var_slot(a, target->s, 1); if (!a->bad) be_store_var(a, v, d);
        return;
    }
    if (!is_element(target)) { a->bad = 1; return; }
    int ai = array_slot(a, target->a); if (a->bad) return;
    numeric(a, target->b, d); if (a->bad) return;
    if (op == OP_NONE) {
        numeric(a, value, d + 1); if (a->bad) return;
        element_store(a, ai, d, d + 1); be_mov(a, d, d + 1); return;
    }
    label out = { 0 }, done = { 0 };
    be_index(a, ai, d, &out); be_load(a, a->f->el[ai], d + 1); be_jump(a, &done);
    be_place(a, &out); be_const(a, d + 1, NAN); be_place(a, &done);
    numeric(a, value, d + 2); if (a->bad) return;
    arith(a, op, d + 1); element_store(a, ai, d, d + 1); be_mov(a, d, d + 1);
}
static void effect(as *a, node *e) {
    if (a->bad || !e) { a->bad = 1; return; }
    if (e->type == N_ASSIGN && e->op == OP_NONE && is_element(e->a) && is_element(e->b)) {
        int ai = array_slot(a, e->a->a); if (a->bad) return;
        numeric(a, e->a->b, 0); numeric(a, e->b, 1); if (a->bad) return; element_store(a, ai, 0, 1);
    } else if (e->type == N_SEQ) { effect(a, e->a); effect(a, e->b); }
    else if (e->type == N_ASSIGN || e->type == N_UPDATE || e->type == N_CALL) expr(a, e, 0);
    else a->bad = 1;
}
static void stmt(as *a, node *s, int depth);
static void declare(as *a, node *s, int depth) {
    for (node *v = s->a; v; v = v->next) {
        if (v->b || !v->a || a->nlocal == MAX_LOCALS) { a->bad = 1; return; }
        int i = a->nlocal++; a->local[i].name = v->s; a->local[i].ready = 0;
        a->local[i].slot = (uint8_t)new_slot(a, v->s, VK_LOCAL); if (a->bad) return;
        expr(a, v->a, 0); if (a->bad) return;
        be_store_var(a, a->local[i].slot, 0); a->local[i].ready = 1;
    }
    (void)depth;
}
static void inner_loop(as *a, node *s, int depth) {
    node *test = s->type == N_FOR ? s->b : s->a, *body = s->type == N_FOR ? s->d : s->b, *update_ = s->type == N_FOR ? s->c : 0;
    int scope = a->nlocal, stored = a->stored, raw = a->raw_read;
    a->stored = 0; a->raw_read = 0;
    if (s->type == N_FOR && s->a) {
        if (s->a->type != N_VAR) effect(a, s->a);
        else if (s->a->op != DK_VAR) declare(a, s->a, depth);
        else stmt(a, s->a, depth + 1);
    }
    if (a->bad) return;
    jloop l = { a->loop, { { 0 }, 0 }, { { 0 }, 0 } }; a->loop = &l; a->inner++;
    uint32_t top = a->n; label end = { 0 };
    if (test && s->type != N_DOWHILE) cond(a, test, 0, 0, &end);
    stmt(a, body, depth + 1);
    be_place(a, &l.cont);
    if (update_) effect(a, update_);
    if (s->type == N_DOWHILE) cond(a, test, 0, 0, &end);
    be_budget(a); be_jump_back(a, top);
    be_place(a, &end); be_place(a, &l.brk);
    a->loop = l.up; a->inner--; a->nlocal = scope;
    if (a->stored && a->raw_read) a->bad = 1;
    if (stored && a->raw_read) a->bad = 1;
    a->stored |= stored; a->raw_read |= raw;
}
static void stmt(as *a, node *s, int depth) {
    if (a->bad || !s || depth > 40) { a->bad = 1; return; }
    switch (s->type) {
    case N_EMPTY: return;
    case N_EXPR: effect(a, s->a); return;
    case N_BLOCK: {
        if (s->d) break;
        int scope = a->nlocal;
        for (node *x = s->lex; x; x = x->next) {
            if (a->nlocal == MAX_LOCALS) { a->bad = 1; return; }
            a->local[a->nlocal].name = x->s; a->local[a->nlocal].ready = 0; a->local[a->nlocal].slot = 0; a->nlocal++;
        }
        for (node *k = s->a; k; k = k->next) stmt(a, k, depth + 1);
        a->nlocal = scope; return; }
    case N_VAR:
        for (node *v = s->a; v; v = v->next) {
            if (v->b) { a->bad = 1; return; }
            if (s->op == DK_VAR) {
                if (!v->a) continue;
                node id; memset(&id, 0, sizeof id); id.type = N_IDENT; id.s = v->s; assign(a, &id, OP_NONE, v->a, 0);
            } else {
                int i = local_of(a, v->s); if (i < 0 || a->local[i].ready || !v->a) { a->bad = 1; return; }
                a->local[i].slot = (uint8_t)new_slot(a, v->s, VK_LOCAL); if (a->bad) return;
                expr(a, v->a, 0); if (a->bad) return;
                be_store_var(a, a->local[i].slot, 0); a->local[i].ready = 1;
            }
        }
        return;
    case N_IF: {
        label other = { 0 }, end = { 0 };
        cond(a, s->a, 0, 0, &other); stmt(a, s->b, depth + 1);
        if (s->c) { be_jump(a, &end); be_place(a, &other); stmt(a, s->c, depth + 1); be_place(a, &end); } else be_place(a, &other);
        return; }
    case N_FOR: case N_WHILE: case N_DOWHILE: inner_loop(a, s, depth); return;
    case N_BREAK: if (s->s || !a->loop) break; be_jump(a, &a->loop->brk); return;
    case N_CONTINUE: if (s->s || !a->loop) break; be_jump(a, &a->loop->cont); return;
    default: break;
    }
    a->bad = 1;
}
static void copy_vars(as *a, uint32_t nv, uint32_t to, uint32_t from) {
    for (uint32_t i = 0; i < nv; i++) { be_load_mem(a, SCRATCH, (int)(from + i)); be_store_mem(a, (int)(to + i), SCRATCH); }
}
static int make_executable(struct jitfn *f, const uint8_t *buf, uint32_t n) {
    union { void *p; loop_fn fn; } u;
#if defined(__WIIU__)
    f->size = (n + 31u) & ~31u;
    f->mem = wiiu_code_alloc(f->size); if (!f->mem) return 0;
    if (!wiiu_code_write(f->mem, buf, n)) { wiiu_code_free(f->mem, f->size); f->mem = 0; return 0; }
#elif defined(HW_RVL)
    f->size = (n + 31u) & ~31u;
    f->mem = memalign(32, f->size); if (!f->mem) return 0;
    memcpy(f->mem, buf, n);
    DCFlushRange(f->mem, f->size); ICInvalidateRange(f->mem, f->size);
#else
    f->size = (n + 65535u) & ~65535u;
    f->mem = mmap(0, f->size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (f->mem == MAP_FAILED) return 0;
    memcpy(f->mem, buf, n);
#ifdef __aarch64__
    __builtin___clear_cache((char *)f->mem, (char *)f->mem + n);
#endif
#ifdef __PPC__
    for (uint32_t i = 0; i < n; i += 32) __asm__ volatile("dcbst 0,%0" : : "r"((char *)f->mem + i) : "memory");
    __asm__ volatile("sync");
    for (uint32_t i = 0; i < n; i += 32) __asm__ volatile("icbi 0,%0" : : "r"((char *)f->mem + i) : "memory");
    __asm__ volatile("sync; isync");
#endif
    if (mprotect(f->mem, f->size, PROT_READ | PROT_EXEC)) { munmap(f->mem, f->size); return 0; }
#endif
    u.p = f->mem; f->fn = u.fn; return 1;
}
static void release_code(struct jitfn *f) {
#if defined(__WIIU__)
    wiiu_code_free(f->mem, f->size);
#elif defined(HW_RVL)
    free(f->mem);
#else
    munmap(f->mem, f->size);
#endif
}
static int emit_loop(as *a, node *n, int snap, uint32_t nv) {
    node *test = n->type == N_FOR ? n->b : n->a, *body = n->type == N_FOR ? n->d : n->b, *update_ = n->type == N_FOR ? n->c : 0;
    be_prologue(a);
    cache_reload(a);
    label out_of_budget = { 0 }, finished = { 0 };
    be_if_no_budget(a, &out_of_budget);
    uint32_t top = a->n;
    if (snap) { cache_flush(a); copy_vars(a, nv, MAX_VARS, 0); }
    jloop l = { 0, { { 0 }, 0 }, { { 0 }, 0 } }; a->loop = &l;
    if (test) cond(a, test, 0, 0, &finished);
    stmt(a, body, 0);
    be_place(a, &l.cont);
    if (update_) effect(a, update_);
    be_loop_back(a, top);
    be_jump(a, &out_of_budget);
    be_place(a, &finished); be_place(a, &l.brk); cache_flush(a); be_exit(a, R_DONE, 1);
    be_place(a, &a->halt); cache_flush(a); be_exit(a, R_HALT, 0);
    if (a->bail.n) { be_place(a, &a->bail); copy_vars(a, a->f->nvars, 0, MAX_VARS); be_exit(a, R_BAIL, 1); }
    be_place(a, &out_of_budget); cache_flush(a); be_exit(a, 0, 1);
    be_finish(a);
    return !a->bad && (!a->raw_read || (snap && a->f->nvars <= nv));
}
static int compile(JS *J, struct jitfn *f, node *n) {
    uint8_t *buf = malloc(MAX_CODE); as *a = malloc(sizeof *a);
    if (!buf || !a) { free(buf); free(a); return 0; }
    uint32_t use[MAX_VARS], nv = 0; int ok = 0, snap = 1;
    for (int pass = 0; pass < 3 && !ok; pass++) {
        memset(a, 0, sizeof *a); memset(a->cache, -1, sizeof a->cache); a->c = buf; a->f = f; a->J = J;
        memset(f, 0, sizeof *f);
        if (pass == 0) a->counting = 1;
        else if (pass == 1) {
            for (int k = 0; k < NCACHE; k++) {
                int best = -1; for (int i = 0; i < MAX_VARS; i++) if (use[i] && a->cache[i] < 0 && (best < 0 || use[i] > use[best])) best = i;
                if (best < 0) break;
                a->cache[best] = (int8_t)k; a->cslot[k] = (int8_t)best; a->ncache = k + 1;
            }
            if (!a->ncache) continue;
        }
        ok = emit_loop(a, n, pass == 0 ? 1 : snap, pass == 0 ? MAX_VARS : nv);
        if (pass == 0) { if (!ok) break; memcpy(use, a->use, sizeof use); snap = a->raw_read; nv = f->nvars; ok = 0; }
    }
    if (ok) ok = make_executable(f, buf, a->n);
    free(buf); free(a); return ok;
}

int js_jit_loop(JS *J, node *n) {
    static int disabled = -1;
    if (disabled < 0) { const char *v = getenv("DISABLE_JIT"); disabled = v && *v && strcmp(v, "0"); }
    if (disabled || J->in_eval || n->n == UINT32_MAX) return 0;
    struct jitstate *S = J->jit;
    if (!S) { S = J->jit = calloc(1, sizeof *S); if (!S) return 0; }
    if (!n->n) {
        if (S->n == MAX_FUNCS) { n->n = UINT32_MAX; return 0; }
        struct jitfn *nf = realloc(S->f, (S->n + 1) * sizeof *nf); if (!nf) return 0; S->f = nf;
        memset(&S->f[S->n], 0, sizeof *S->f);
        if (!compile(J, &S->f[S->n], n)) { n->n = UINT32_MAX; return 0; }
        n->n = ++S->n;
    }
    struct jitfn *f = &S->f[n->n - 1];
    jitctx ctx; ctx.J = J;
    for (uint32_t i = 0; i < f->narr; i++) {
        jv *s = js_ident_slot(J, f->arr[i], 0); if (!s || array_kind(*s) != f->el[i]) return 0;
        jobj *o = jv_obj(*s);
        if (f->el[i] == EL_NUMS) {
            for (uint32_t k = 0; k < o->ecount; k++) if (!jv_isnum(o->el[k])) return 0;
            ctx.a[i].data = (uint8_t *)o->el; ctx.a[i].len = o->ecount;
        } else {
            static const uint8_t size[] = { 1, 1, 1, 2, 2, 4, 4, 4, 8 };
            uint32_t bytes_ = 0; uint8_t *p = js_typed_bytes(*s, &bytes_); if (!p) return 0;
            ctx.a[i].data = p; ctx.a[i].len = bytes_ / size[f->el[i]];
        }
    }
    for (uint32_t i = 0; i < f->nmath; i++) {
        jv *s = js_ident_slot(J, js_intern_cstr(J, "Math"), 0); if (!s || !jv_isobj(*s)) return 0;
        prop *p = js_find_own(jv_obj(*s), f->math_name[i]); if (!p || (p->flags & PF_ACCESSOR) || p->val != f->math_value[i]) return 0;
    }
    jv *slot[MAX_VARS]; double v[2 * MAX_VARS];
    for (uint32_t i = 0; i < f->nvars; i++) {
        slot[i] = 0; v[i] = 0;
        if (f->kind[i] == VK_LOCAL) continue;
        jv *s = js_ident_slot(J, f->names[i], (f->written >> i) & 1);
        if (!s) return 0;
        if (f->kind[i] == VK_LENGTH) {
            if (jv_isstr(*s)) v[i] = jv_strlen(*s);
            else if (jv_isobj(*s) && jv_obj(*s)->cls == C_ARRAY && !jv_obj(*s)->host) v[i] = jv_obj(*s)->alen;
            else { jv out; if (!jv_isobj(*s) || jv_obj(*s)->cls != C_TYPED || jv_obj(*s)->ecount < 4) return 0; out = jv_obj(*s)->el[3]; v[i] = jv_dbl(out); }
        } else { if (!jv_isnum(*s)) return 0; v[i] = jv_dbl(*s); slot[i] = s; }
    }
    int result = 1;
    for (;;) {
        uint64_t budget = 100000;
        if (J->ops_limit) { if (J->ops >= J->ops_limit) { result = -1; break; } if (J->ops_limit - J->ops < budget) budget = J->ops_limit - J->ops; }
        uint64_t r = f->fn(v, (uint32_t)budget, &ctx), left = r & ~(R_DONE | R_BAIL | R_HALT);
        if (J->ops_limit && left < budget) J->ops += budget - left;
        if (r & R_HALT) { result = -1; break; }
        if (r & R_BAIL) { result = 0; break; }
        if (r & R_DONE) break;
        if (J->breathe && J->breathe(J)) { result = -1; break; }
    }
    for (uint32_t i = 0; i < f->nvars; i++) if (f->kind[i] == VK_VAR && ((f->written >> i) & 1)) *slot[i] = jv_num(v[i]);
    return result;
}
void js_jit_free(JS *J) {
    struct jitstate *S = J->jit; if (!S) return;
    for (uint32_t i = 0; i < S->n; i++) release_code(&S->f[i]);
    free(S->f); free(S); J->jit = 0;
}
#else
int js_jit_loop(JS *J, node *n) { (void)J; (void)n; return 0; }
void js_jit_free(JS *J) { (void)J; }
#endif

#include "es3_int.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef DISABLE_BYTECODE

#define OPS(X) X(NUM) X(STR) X(UNDEF) X(NUL) X(TRUE) X(FALSE) X(THIS) X(POP) X(DUP) X(DUP2) X(SLOT) \
    X(LOAD) X(STORE) X(LEXINIT) X(UPDATE) X(GETPROP) X(GETELEM) X(SETPROP) X(SETELEM) X(TOKEY) \
    X(ADD) X(SUB) X(MUL) X(DIV) X(LT) X(GT) X(LE) X(GE) X(SEQ) X(SNE) X(BIN) X(NOT) X(NEG) X(POS) X(BNOT) X(TYPEOF) \
    X(JMP) X(JF) X(JT) X(JFKEEP) X(JTKEEP) X(JNNKEEP) \
    X(FNNAME) X(METHOD) X(METHODELEM) X(FNVAL) X(CALL) X(NEW) \
    X(COMPL) X(EVAL) X(NAMED) X(EXEC) X(AWAIT) X(RET) X(RETUNDEF) X(THROW) \
    X(ENTER) X(HOIST) X(LEAVE) X(UNSCOPE) X(COPYSCOPE) X(SETSP) X(LOOPINIT) X(HOT) X(BACK) X(TRY) X(ENDTRY) X(CATCH) X(END)
#define AS_ENUM(n) B_##n,
enum { OPS(AS_ENUM) B_COUNT };

#define NOIDX UINT32_MAX
typedef struct { jstr *name; uint32_t depth, idx; } namecache;
struct bcfn { uint32_t *code; void **refs; namecache *names; uint32_t maxstack; };

#define MAX_LOOPS 16
#define MAX_TRY 8
typedef struct { uint32_t *p; uint32_t n, cap; } words;
typedef struct brk { struct brk *up; int is_switch; int sd, scopes, tries; words breaks, continues; } brk;
typedef struct {
    JS *J; words code, refs_dummy;
    void **refs; uint32_t nrefs, crefs;
    namecache *names; uint32_t nnames, cnames;
    int sd, maxsd, scopes, tries, loops, depth, fail;
    int program;
    int careful;
    brk *target;
} comp;

static void push_word(comp *c, words *w, uint32_t v) {
    if (w->n == w->cap) {
        uint32_t nc = w->cap ? w->cap * 2 : 64; uint32_t *p = nc < (1u << 23) ? realloc(w->p, (size_t)nc * 4) : 0;
        if (!p) { c->fail = 1; return; }
        w->p = p; w->cap = nc;
    }
    w->p[w->n++] = v;
}
static uint32_t here(const comp *c) { return c->code.n; }
static uint32_t emit(comp *c, int op, uint32_t arg) { uint32_t at = c->code.n; push_word(c, &c->code, (uint32_t)op | arg << 8); return at; }
static void raw(comp *c, uint32_t v) { push_word(c, &c->code, v); }
static void patch(comp *c, uint32_t at, uint32_t target) { if (!c->fail) c->code.p[at] = (c->code.p[at] & 255) | target << 8; }
static void grow(comp *c, int by) { c->sd += by; if (c->sd > c->maxsd) c->maxsd = c->sd; }
static uint32_t ref(comp *c, void *p) {
    if (c->nrefs == c->crefs) {
        uint32_t nc = c->crefs ? c->crefs * 2 : 32; void **r = realloc(c->refs, (size_t)nc * sizeof *r);
        if (!r) { c->fail = 1; return 0; }
        c->refs = r; c->crefs = nc;
    }
    c->refs[c->nrefs] = p; return c->nrefs++;
}
static uint32_t name_site(comp *c, jstr *name) {
    if (c->nnames == c->cnames) {
        uint32_t nc = c->cnames ? c->cnames * 2 : 32; namecache *r = realloc(c->names, (size_t)nc * sizeof *r);
        if (!r) { c->fail = 1; return 0; }
        c->names = r; c->cnames = nc;
    }
    c->names[c->nnames].name = name; c->names[c->nnames].depth = 0; c->names[c->nnames].idx = NOIDX; return c->nnames++;
}

static void expr(comp *c, node *n);
static void stmt(comp *c, node *n);
static void list(comp *c, node *n) { for (; n && !c->fail; n = n->next) stmt(c, n); }
static void leave_to_tree(comp *c, node *n) { emit(c, B_EVAL, ref(c, n)); grow(c, 1); }
static int anon(const node *n) { return (n->type == N_FUNC && !n->s) || (n->type == N_CLASS && !n->s); }
static void named(comp *c, node *n, jstr *name) {
    if (anon(n)) { emit(c, B_NAMED, ref(c, n)); raw(c, ref(c, name)); grow(c, 1); } else expr(c, n);
}
static int spread_args(const node *a) { for (; a; a = a->next) if (a->type == N_SPREAD) return 1; return 0; }
static int is_eval_name(const jstr *s) { return s->len == 4 && s->s[0] == 'e' && s->s[1] == 'v' && s->s[2] == 'a' && s->s[3] == 'l'; }

static void call(comp *c, node *n) {
    node *f = n->a; int argc = 0;
    if ((n->flags & MF_OPT) || spread_args(n->b) || (f->type == N_IDENT && is_eval_name(f->s)) ||
        (f->type == N_MEMBER && ((f->flags & MF_OPT) || f->a->type == N_SUPER))) { leave_to_tree(c, n); return; }
    if (f->type == N_IDENT) { emit(c, B_FNNAME, name_site(c, f->s)); grow(c, 2); }
    else if (f->type == N_MEMBER) {
        expr(c, f->a);
        if (f->flags & MF_COMPUTED) { expr(c, f->b); emit(c, B_METHODELEM, 0); }
        else { emit(c, B_METHOD, ref(c, f->b->s)); grow(c, 1); }
    } else { expr(c, f); emit(c, B_FNVAL, 0); grow(c, 1); }
    for (node *a = n->b; a; a = a->next, argc++) expr(c, a);
    jstr *k = f->type == N_IDENT ? f->s : f->type == N_MEMBER && !(f->flags & MF_COMPUTED) ? f->b->s : 0;
    emit(c, B_CALL, (uint32_t)argc); raw(c, ref(c, k)); grow(c, -argc - 1);
}

static int plain_member(const node *t) { return t->type == N_MEMBER && !(t->flags & MF_OPT) && t->a->type != N_SUPER; }
static int binop_code(int op) {
    switch (op) {
    case OP_ADD: return B_ADD; case OP_SUB: return B_SUB; case OP_MUL: return B_MUL; case OP_DIV: return B_DIV;
    case OP_LT: return B_LT; case OP_GT: return B_GT; case OP_LE: return B_LE; case OP_GE: return B_GE;
    case OP_SEQ: return B_SEQ; case OP_SNE: return B_SNE; default: return B_BIN;
    }
}
static void binary(comp *c, int op) { emit(c, binop_code(op), (uint32_t)op); grow(c, -1); }

static void assign(comp *c, node *n) {
    node *t = n->a; int logical = n->op == OP_LAND || n->op == OP_LOR || n->op == OP_NULLISH;
    if (c->careful && t->type == N_IDENT) { leave_to_tree(c, n); return; }
    if (!logical && t->type == N_IDENT) {
        if (!n->op) named(c, n->b, t->s);
        else { emit(c, B_LOAD, name_site(c, t->s)); grow(c, 1); expr(c, n->b); binary(c, n->op); }
        emit(c, B_STORE, name_site(c, t->s)); return;
    }
    if (!logical && plain_member(t)) {
        expr(c, t->a);
        if (t->flags & MF_COMPUTED) {
            expr(c, t->b); emit(c, B_TOKEY, 0);
            if (n->op) { emit(c, B_DUP2, 0); grow(c, 2); emit(c, B_GETELEM, 0); grow(c, -1); expr(c, n->b); binary(c, n->op); } else expr(c, n->b);
            emit(c, B_SETELEM, 0); grow(c, -2);
        } else {
            uint32_t k = ref(c, t->b->s);
            if (n->op) { emit(c, B_DUP, 0); grow(c, 1); emit(c, B_GETPROP, k); expr(c, n->b); binary(c, n->op); } else expr(c, n->b);
            emit(c, B_SETPROP, k); grow(c, -1);
        }
        return;
    }
    leave_to_tree(c, n);
}

static void expr(comp *c, node *n) {
    if (c->fail) return;
    if (++c->depth > 1200) { c->fail = 1; return; }
    switch (n->type) {
    case N_NUM: if (n->s) { leave_to_tree(c, n); break; } emit(c, B_NUM, ref(c, n)); grow(c, 1); break;
    case N_STR: emit(c, B_STR, ref(c, n->s)); grow(c, 1); break;
    case N_NULL: emit(c, B_NUL, 0); grow(c, 1); break;
    case N_TRUE: emit(c, B_TRUE, 0); grow(c, 1); break;
    case N_FALSE: emit(c, B_FALSE, 0); grow(c, 1); break;
    case N_THIS: emit(c, B_THIS, 0); grow(c, 1); break;
    case N_IDENT: emit(c, B_LOAD, name_site(c, n->s)); grow(c, 1); break;
    case N_MEMBER:
        if (!plain_member(n)) { leave_to_tree(c, n); break; }
        expr(c, n->a);
        if (n->flags & MF_COMPUTED) { expr(c, n->b); emit(c, B_GETELEM, 0); grow(c, -1); } else emit(c, B_GETPROP, ref(c, n->b->s));
        break;
    case N_CALL: call(c, n); break;
    case N_NEW: {
        if (spread_args(n->b)) { leave_to_tree(c, n); break; }
        int argc = 0; expr(c, n->a); for (node *a = n->b; a; a = a->next, argc++) expr(c, a);
        emit(c, B_NEW, (uint32_t)argc); raw(c, ref(c, n)); grow(c, -argc); break; }
    case N_UNARY:
        if (n->op == OP_DELETE || (n->op == OP_TYPEOF && n->a->type == N_IDENT)) { leave_to_tree(c, n); break; }
        expr(c, n->a);
        if (n->op == OP_VOID) { emit(c, B_POP, 0); emit(c, B_UNDEF, 0); }
        else emit(c, n->op == OP_NOT ? B_NOT : n->op == OP_NEG ? B_NEG : n->op == OP_POS ? B_POS : n->op == OP_TYPEOF ? B_TYPEOF : B_BNOT, 0);
        break;
    case N_UPDATE:
        if (n->a->type != N_IDENT) { leave_to_tree(c, n); break; }
        emit(c, B_UPDATE, name_site(c, n->a->s)); raw(c, (uint32_t)((n->op == OP_INC) | (n->flags ? 2 : 0))); grow(c, 1); break;
    case N_BINARY: expr(c, n->a); expr(c, n->b); binary(c, n->op); break;
    case N_LOGAND: case N_LOGOR: case N_NULLISH: {
        expr(c, n->a); uint32_t j = emit(c, n->type == N_LOGAND ? B_JFKEEP : n->type == N_LOGOR ? B_JTKEEP : B_JNNKEEP, 0); grow(c, -1);
        expr(c, n->b); patch(c, j, here(c)); break; }
    case N_COND: {
        expr(c, n->a); uint32_t other = emit(c, B_JF, 0); grow(c, -1);
        expr(c, n->b); uint32_t end = emit(c, B_JMP, 0); grow(c, -1);
        patch(c, other, here(c)); expr(c, n->c); patch(c, end, here(c)); break; }
    case N_SEQ: expr(c, n->a); emit(c, B_POP, 0); grow(c, -1); expr(c, n->b); break;
    case N_ASSIGN: assign(c, n); break;
    case N_AWAIT: expr(c, n->a); emit(c, B_AWAIT, 0); break;
    default: leave_to_tree(c, n); break;
    }
    c->depth--;
}

static void jump_out(comp *c, brk *t, words *fixups) {
    for (int i = c->tries; i > t->tries; i--) emit(c, B_ENDTRY, 0);
    for (int i = c->scopes; i > t->scopes; i--) emit(c, B_UNSCOPE, 0);
    if (c->sd != t->sd) emit(c, B_SETSP, (uint32_t)t->sd);
    push_word(c, fixups, emit(c, B_JMP, 0));
}
static void finish_target(comp *c, brk *t, uint32_t brk_to, uint32_t cont_to) {
    for (uint32_t i = 0; i < t->breaks.n; i++) patch(c, t->breaks.p[i], brk_to);
    for (uint32_t i = 0; i < t->continues.n; i++) patch(c, t->continues.p[i], cont_to);
    free(t->breaks.p); free(t->continues.p); c->target = t->up;
}
static brk *loop_target(comp *c) { brk *t = c->target; while (t && t->is_switch) t = t->up; return t; }
static void to_tree(comp *c, node *n) {
    emit(c, B_EXEC, ref(c, n));
    uint32_t pb = here(c); raw(c, 0); uint32_t pc_ = here(c); raw(c, 0);
    uint32_t over = emit(c, B_JMP, 0);
    brk *b = c->target, *l = loop_target(c);
    if (b) { if (!c->fail) c->code.p[pb] = here(c); jump_out(c, b, &b->breaks); }
    if (l) { if (!c->fail) c->code.p[pc_] = here(c); jump_out(c, l, &l->continues); }
    patch(c, over, here(c));
}
static void enter(comp *c, node *n) { emit(c, B_ENTER, ref(c, n)); grow(c, 1); c->scopes++; }
static void leave(comp *c) { emit(c, B_LEAVE, 0); grow(c, -1); c->scopes--; }
static uint32_t test_false(comp *c, node *test) { expr(c, test); uint32_t j = emit(c, B_JF, 0); grow(c, -1); return j; }

static void loop(comp *c, node *n) {
    int id = c->loops < MAX_LOOPS ? c->loops++ : -1;
    brk t; memset(&t, 0, sizeof t); t.up = c->target;
    int lex_for = n->type == N_FOR && n->lex;
    if (lex_for) enter(c, n);
    uint32_t slot = (uint32_t)c->sd - 1;
    if (n->type == N_FOR && n->a) {
        if (n->a->type == N_VAR) stmt(c, n->a);
        else { expr(c, n->a); emit(c, B_POP, 0); grow(c, -1); }
    }
    t.sd = c->sd; t.scopes = c->scopes; t.tries = c->tries; c->target = &t;
    int copies = lex_for && (n->flags & BF_CLOSES), jit = id >= 0 && !copies && n->type != N_DOWHILE;
    if (jit) emit(c, B_LOOPINIT, (uint32_t)id);
    uint32_t head = here(c), hot = 0, out = NOIDX, cont;
    if (jit) { emit(c, B_HOT, (uint32_t)id); raw(c, ref(c, n)); hot = here(c); raw(c, 0); }
    if (n->type == N_WHILE) { out = test_false(c, n->a); stmt(c, n->b); cont = here(c); emit(c, B_BACK, head); }
    else if (n->type == N_DOWHILE) {
        stmt(c, n->b); cont = here(c); out = test_false(c, n->a); emit(c, B_BACK, head);
    } else {
        if (n->b) out = test_false(c, n->b);
        stmt(c, n->d);
        cont = here(c);
        if (copies) emit(c, B_COPYSCOPE, slot);
        if (n->c) { expr(c, n->c); emit(c, B_POP, 0); grow(c, -1); }
        emit(c, B_BACK, head);
    }
    uint32_t end = here(c);
    if (out != NOIDX) patch(c, out, end);
    if (hot && !c->fail) c->code.p[hot] = end;
    finish_target(c, &t, end, cont);
    if (lex_for) leave(c);
}
static void switch_stmt(comp *c, node *n) {
    expr(c, n->a);
    uint32_t disc = (uint32_t)c->sd - 1;
    brk t; memset(&t, 0, sizeof t); t.up = c->target; t.is_switch = 1;
    t.sd = c->sd; t.scopes = c->scopes; t.tries = c->tries;
    int scoped = n->lex || n->d;
    if (scoped) { enter(c, n); emit(c, B_HOIST, ref(c, n->d)); }
    c->target = &t;
    uint32_t ncase = 0; for (node *k = n->b; k; k = k->next) ncase++;
    uint32_t *to = ncase ? malloc((size_t)ncase * sizeof *to) : 0; if (ncase && !to) { c->fail = 1; return; }
    uint32_t i = 0;
    for (node *k = n->b; k; k = k->next, i++) {
        if (k->flags & 1) continue;
        emit(c, B_SLOT, disc); grow(c, 1); expr(c, k->a); binary(c, OP_SEQ); to[i] = emit(c, B_JT, 0); grow(c, -1);
    }
    uint32_t none = emit(c, B_JMP, 0), deflt = NOIDX;
    i = 0;
    for (node *k = n->b; k; k = k->next, i++) {
        if (k->flags & 1) deflt = here(c); else patch(c, to[i], here(c));
        list(c, k->b);
    }
    uint32_t over = here(c);
    if (scoped) leave(c);
    uint32_t end = here(c);
    emit(c, B_POP, 0); grow(c, -1);
    patch(c, none, deflt != NOIDX ? deflt : over);
    finish_target(c, &t, end, end);
    free(to);
}
static void try_catch(comp *c, node *n) {
    if (c->tries >= MAX_TRY) { to_tree(c, n); return; }
    uint32_t h = emit(c, B_TRY, 0); c->tries++;
    stmt(c, n->a);
    c->tries--; emit(c, B_ENDTRY, 0);
    uint32_t over = emit(c, B_JMP, 0);
    patch(c, h, here(c));
    emit(c, B_CATCH, ref(c, n)); grow(c, 1); c->scopes++;
    list(c, n->b->a);
    leave(c);
    patch(c, over, here(c));
}

static void stmt(comp *c, node *n) {
    if (c->fail) return;
    if (++c->depth > 1200) { c->fail = 1; return; }
    switch (n->type) {
    case N_EMPTY: case N_FUNCDECL: case N_IMPORT: break;
    case N_EXPR: expr(c, n->a); emit(c, c->program ? B_COMPL : B_POP, 0); grow(c, -1); break;
    case N_VAR: {
        int simple = 1; for (node *d = n->a; d; d = d->next) if (d->b) simple = 0;
        if (!simple) { to_tree(c, n); break; }
        for (node *d = n->a; d; d = d->next) {
            if (!d->a && n->op == DK_VAR) continue;
            if (d->a) named(c, d->a, d->s); else { emit(c, B_UNDEF, 0); grow(c, 1); }
            if (n->op == DK_VAR) emit(c, B_STORE, name_site(c, d->s)); else emit(c, B_LEXINIT, ref(c, d->s));
            emit(c, B_POP, 0); grow(c, -1);
        }
        break; }
    case N_BLOCK:
        if (!n->lex && !n->d) { list(c, n->a); break; }
        enter(c, n); emit(c, B_HOIST, ref(c, n->d)); list(c, n->a); leave(c); break;
    case N_IF: {
        uint32_t other = test_false(c, n->a); stmt(c, n->b);
        if (n->c) { uint32_t end = emit(c, B_JMP, 0); patch(c, other, here(c)); stmt(c, n->c); patch(c, end, here(c)); }
        else patch(c, other, here(c));
        break; }
    case N_WHILE: case N_DOWHILE: case N_FOR: loop(c, n); break;
    case N_SWITCH: switch_stmt(c, n); break;
    case N_BREAK: if (n->s || !c->target) { c->fail = 1; break; } jump_out(c, c->target, &c->target->breaks); break;
    case N_CONTINUE: { brk *l = loop_target(c); if (n->s || !l) { c->fail = 1; break; } jump_out(c, l, &l->continues); break; }
    case N_RETURN: if (n->a) { expr(c, n->a); emit(c, B_RET, 0); grow(c, -1); } else emit(c, B_RETUNDEF, 0); break;
    case N_THROW: expr(c, n->a); emit(c, B_THROW, 0); grow(c, -1); break;
    case N_TRY: if (n->flags == 1) try_catch(c, n); else to_tree(c, n); break;
    default: to_tree(c, n); break;
    }
    c->depth--;
}

static int mentions_eval(const node *f) {
    const jstr *s = f->src; if (!s) return 1;
    uint32_t end = f->type == N_PROGRAM || f->end > s->len ? s->len : f->end;
    for (uint32_t i = f->type == N_PROGRAM ? 0 : f->pos; i + 4 <= end; i++) if (s->s[i] == 'e' && s->s[i + 1] == 'v' && s->s[i + 2] == 'a' && s->s[i + 3] == 'l') return 1;
    return 0;
}
static struct bcfn *compile(JS *J, node *f) {
    comp c; memset(&c, 0, sizeof c); c.J = J;
    c.program = f->type == N_PROGRAM; c.careful = mentions_eval(f);
    if (f->flags & FN_EXPRBODY) { expr(&c, f->b); emit(&c, B_RET, 0); }
    else list(&c, f->b);
    emit(&c, B_END, 0);
    struct bcfn *out = 0;
    if (!c.fail) {
        out = arena_alloc(&J->ast, sizeof *out, 8);
        uint32_t *code = arena_alloc(&J->ast, (size_t)c.code.n * 4, 4);
        void **refs = c.nrefs ? arena_alloc(&J->ast, (size_t)c.nrefs * sizeof *refs, 8) : 0;
        namecache *names = c.nnames ? arena_alloc(&J->ast, (size_t)c.nnames * sizeof *names, 8) : 0;
        if (out && code && (!c.nrefs || refs) && (!c.nnames || names)) {
            memcpy(code, c.code.p, (size_t)c.code.n * 4);
            if (refs) memcpy(refs, c.refs, (size_t)c.nrefs * sizeof *refs);
            if (names) memcpy(names, c.names, (size_t)c.nnames * sizeof *names);
            out->code = code; out->refs = refs; out->names = names; out->maxstack = (uint32_t)c.maxsd;
        } else out = 0;
    }
    free(c.code.p); free(c.refs); free(c.names);
    return out;
}
static int has_loop(const node *n, int depth) {
    for (; n; n = n->next) {
        if (n->type == N_FOR || n->type == N_WHILE || n->type == N_DOWHILE) return 1;
        if (depth > 8) continue;
        if (n->type == N_BLOCK && has_loop(n->a, depth + 1)) return 1;
        if (n->type == N_IF && (has_loop(n->b, depth + 1) || (n->c && has_loop(n->c, depth + 1)))) return 1;
        if (n->type == N_TRY && has_loop(n->a, depth + 1)) return 1;
    }
    return 0;
}

#define PUSH(v) (*J->sp++ = (v))
#define TOP (J->sp[-1])
#define TICK(J) ((J)->ops_limit && (++(J)->ops > (J)->ops_limit || (!((J)->ops & 2047) && (J)->breathe && (J)->breathe(J))))
static int32_t i32(double d) {
    if (d >= -2147483648.0 && d <= 2147483647.0) return (int32_t)d;
    if (d != d || isinf(d)) return 0;
    d = fmod(trunc(d), 4294967296.0); if (d < 0) d += 4294967296.0;
    return (int32_t)(uint32_t)d;
}
static int nullish(jv v) { return JV_TAGOF(v) == JT_UNDEF || JV_TAGOF(v) == JT_NULL; }

static void remember(JS *J, namecache *nc) {
    uint32_t depth = 0;
    for (jobj *s = J->scope; s; s = s->scope, depth++) {
        if (s != J->global && (s->cls != C_ACT || s->ext == 2)) return;
        prop *p = js_find_own(s, nc->name);
        if (p) {
            if (s == J->global && s->host) {
                if (s->host->has && s->host->has(J, s, nc->name)) return;
                if (nc->name->len == 5 && nc->name->s[0] == 'e' && nc->name->s[1] == 'v') return;
            }
            nc->depth = depth; nc->idx = (uint32_t)(p - s->props); return;
        }
        if (s == J->global) return;
    }
}
static inline prop *cached(JS *J, const namecache *nc) {
    if (nc->idx == NOIDX) return 0;
    jobj *s = J->scope;
    if (nc->depth) {
        if (J->dynscope) return 0;
        for (uint32_t d = nc->depth; d && s; d--) s = s->scope;
    }
    if (!s || nc->idx >= s->np || s->props[nc->idx].key != nc->name) return 0;
    prop *p = &s->props[nc->idx];
    return (p->flags & PF_ACCESSOR) || p->val == JV_HOLE ? 0 : p;
}
static int load(JS *J, namecache *nc, jv *out, jobj **holder) {
    prop *p = cached(J, nc);
    if (p) { *out = p->val; return 0; }
    if (js_x_load(J, nc->name, out, holder)) return 1;
    remember(J, nc);
    return 0;
}
static int store(JS *J, namecache *nc, jv v) {
    prop *p = cached(J, nc);
    if (p && !(p->flags & (PF_RO | PF_CONST))) { p->val = v; return 0; }
    if (js_x_store(J, nc->name, v)) return 1;
    remember(J, nc);
    return 0;
}
static inline int getprop(JS *J, jv base, jstr *key, jv *out) {
    if (jv_isobj(base)) {
        jobj *o = jv_obj(base);
        if (!o->host && o->cls == C_OBJECT) { prop *p = js_find_own(o, key); if (p && !(p->flags & PF_ACCESSOR)) { *out = p->val; return 0; } }
        else if (o->cls == C_ARRAY && key == J->a_length && !o->host) { *out = jv_num(o->alen); return 0; }
    }
    return js_x_getprop(J, base, key, out);
}
static int getelem(JS *J) {
    jv base = J->sp[-2], idx = TOP; jstr *k;
    if (jv_isobj(base) && jv_isnum(idx)) {
        jobj *a = jv_obj(base); double d = jv_dbl(idx);
        if (a->cls == C_ARRAY && d >= 0 && d < a->ecount && d == (double)(uint32_t)d && a->el[(uint32_t)d] != JV_HOLE) { J->sp--; TOP = a->el[(uint32_t)d]; return 0; }
        jv t; if (js_typed_get(a, d, &t)) { J->sp--; TOP = t; return 0; }
    }
    if (js_to_key(J, idx, &k)) return 1;
    jv v; TOP = jv_fromkey(k);
    if (js_x_getprop(J, base, k, &v)) return 1;
    J->sp--; TOP = v; return 0;
}
static int unary(JS *J, int op) {
    jv a = TOP, r; double d;
    if (op != OP_POS) {
        if (jv_isobj(a)) { if (js_to_primitive(J, a, 1, &a)) return 1; TOP = a; }
        if (js_is_big(a)) { if (js_big_unary(J, op, a, &r)) return 1; TOP = r; return 0; }
    }
    if (js_to_number(J, a, &d)) return 1;
    TOP = jv_num(op == OP_NEG ? -d : op == OP_BNOT ? (double)~i32(d) : d);
    return 0;
}
static int update(JS *J, namecache *nc, int flags) {
    jv old, nv; double d; int inc = flags & 1;
    prop *p = cached(J, nc);
    if (p && jv_isnum(p->val) && !(p->flags & (PF_RO | PF_CONST))) {
        d = jv_dbl(p->val); old = p->val; p->val = nv = jv_num(inc ? d + 1 : d - 1);
        PUSH(flags & 2 ? old : nv); return 0;
    }
    jobj *h = 0;
    if (js_x_load(J, nc->name, &old, &h)) return 1;
    PUSH(old);
    if (js_is_big(old)) { if (js_big_unary(J, inc ? OP_INC : OP_DEC, old, &nv)) return 1; }
    else { if (js_to_number(J, old, &d)) return 1; old = jv_num(d); nv = jv_num(inc ? d + 1 : d - 1); TOP = old; }
    PUSH(nv);
    if (js_x_put_holder(J, h, nc->name, nv)) return 1;
    J->sp -= 2; PUSH(flags & 2 ? old : nv);
    remember(J, nc);
    return 0;
}

typedef struct { uint32_t pc; jv *sp; jobj *scope, *fenv; int depth, edepth; } handler;

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#endif
static int run(JS *J, const struct bcfn *B, jv *ret) {
    const uint32_t *code = B->code, *pc = code; uint32_t w, a;
    jv *base = J->sp; jobj *entry_scope = J->scope;
    handler hs[MAX_TRY]; int nh = 0; uint8_t turns[MAX_LOOPS];
    jv v; int rc = 0;
    if (J->sp + B->maxstack + 32 >= J->stack_end) return js_throw(J, 1, "Maximum call stack size exceeded");
#if defined(__GNUC__) && !defined(BC_SWITCH)
#define LABEL(n) &&L_##n,
    static const void *const tab[] = { OPS(LABEL) };
#define CASE(n) L_##n:
#define NEXT do { w = *pc++; a = w >> 8; goto *tab[w & 255]; } while (0)
    NEXT;
#else
#define CASE(n) case B_##n:
#define NEXT break
resume:
    for (;;) { w = *pc++; a = w >> 8; switch (w & 255) {
#endif
    CASE(NUM) PUSH(jv_num(((node *)B->refs[a])->num)); NEXT;
    CASE(STR) PUSH(jv_fromstr((jstr *)B->refs[a])); NEXT;
    CASE(UNDEF) PUSH(JV_UNDEF); NEXT;
    CASE(NUL) PUSH(JV_NULL); NEXT;
    CASE(TRUE) PUSH(JV_TRUE); NEXT;
    CASE(FALSE) PUSH(JV_FALSE); NEXT;
    CASE(THIS)
        if (!J->fenv) PUSH(J->this_v);
        else if (J->fenv->prim == JV_HOLE) { js_throw(J, 2, "Must call super constructor in derived class before accessing 'this'"); goto error; }
        else PUSH(J->fenv->prim);
        NEXT;
    CASE(POP) J->sp--; NEXT;
    CASE(DUP) v = TOP; PUSH(v); NEXT;
    CASE(DUP2) v = J->sp[-2]; PUSH(v); v = J->sp[-2]; PUSH(v); NEXT;
    CASE(SLOT) v = base[a]; PUSH(v); NEXT;
    CASE(LOAD) {
        jv x; if (load(J, &B->names[a], &x, 0)) goto error;
        PUSH(x); NEXT; }
    CASE(STORE) if (store(J, &B->names[a], TOP)) goto error; NEXT;
    CASE(LEXINIT) if (js_x_lexinit(J, B->refs[a], TOP)) goto error; NEXT;
    CASE(UPDATE) if (update(J, &B->names[a], (int)*pc++)) goto error; NEXT;
    CASE(GETPROP) if (getprop(J, TOP, B->refs[a], &v)) goto error; TOP = v; NEXT;
    CASE(GETELEM) if (getelem(J)) goto error; NEXT;
    CASE(SETPROP)
        v = TOP;
        if (js_x_putprop(J, J->sp[-2], B->refs[a], v)) goto error;
        J->sp--; TOP = v; NEXT;
    CASE(SETELEM) {
        jv o = J->sp[-3], key = J->sp[-2]; jstr *k;
        v = TOP;
        if (jv_isnum(key) && jv_isobj(o) && jv_obj(o)->cls == C_ARRAY && !jv_obj(o)->host) {
            jobj *arr = jv_obj(o); double d = jv_dbl(key);
            if (d >= 0 && d < arr->ecount && d == (double)(uint32_t)d && arr->el[(uint32_t)d] != JV_HOLE && !(arr->oflags & (OF_NOEXT | OF_SLOW | OF_LENRO))) {
                arr->el[(uint32_t)d] = v; J->sp -= 2; TOP = v; NEXT;
            }
        }
        if (jv_isnum(key) && jv_isnum(v) && jv_isobj(o) && js_typed_set(jv_obj(o), jv_dbl(key), jv_dbl(v))) { J->sp -= 2; TOP = v; NEXT; }
        if (js_to_key(J, key, &k)) goto error;
        J->sp[-2] = jv_fromkey(k);
        if (js_x_putprop(J, o, k, v)) goto error;
        J->sp -= 2; TOP = v; NEXT; }
    CASE(TOKEY) {
        if (jv_isnum(TOP) || jv_isstr(TOP)) NEXT;
        if (nullish(J->sp[-2])) NEXT;
        jstr *k; if (js_to_key(J, TOP, &k)) goto error;
        TOP = jv_fromkey(k); NEXT; }
#define NUMOP(name, make) CASE(name) { jv x = J->sp[-2], y = J->sp[-1]; \
        if (jv_isnum(x) && jv_isnum(y)) { double l = jv_dbl(x), r = jv_dbl(y); J->sp--; TOP = make; NEXT; } goto generic; }
    NUMOP(ADD, jv_num(l + r))
    NUMOP(SUB, jv_num(l - r))
    NUMOP(MUL, jv_num(l * r))
    NUMOP(DIV, jv_num(l / r))
    NUMOP(LT, jv_bool(l < r))
    NUMOP(GT, jv_bool(l > r))
    NUMOP(LE, jv_bool(l <= r))
    NUMOP(GE, jv_bool(l >= r))
    CASE(SEQ) v = jv_bool(js_strict_equals(J->sp[-2], J->sp[-1])); J->sp--; TOP = v; NEXT;
    CASE(SNE) v = jv_bool(!js_strict_equals(J->sp[-2], J->sp[-1])); J->sp--; TOP = v; NEXT;
    CASE(BIN)
    generic:
        if (js_x_binop(J, (int)a, J->sp[-2], J->sp[-1], &v)) goto error;
        J->sp--; TOP = v; NEXT;
    CASE(NOT) TOP = jv_bool(!js_to_boolean(TOP)); NEXT;
    CASE(NEG) if (jv_isnum(TOP)) TOP = jv_num(-jv_dbl(TOP)); else if (unary(J, OP_NEG)) goto error; NEXT;
    CASE(POS) if (!jv_isnum(TOP) && unary(J, OP_POS)) goto error; NEXT;
    CASE(BNOT) if (jv_isnum(TOP)) TOP = jv_num((double)~i32(jv_dbl(TOP))); else if (unary(J, OP_BNOT)) goto error; NEXT;
    CASE(TYPEOF) { jstr *t; js_typeof_name(J, TOP, &t); TOP = jv_fromstr(t); NEXT; }
    CASE(JMP) pc = code + a; NEXT;
    CASE(JF) v = *--J->sp; if (v == JV_FALSE || (v != JV_TRUE && !js_to_boolean(v))) pc = code + a; NEXT;
    CASE(JT) v = *--J->sp; if (v == JV_TRUE || (v != JV_FALSE && js_to_boolean(v))) pc = code + a; NEXT;
    CASE(JFKEEP) if (!js_to_boolean(TOP)) pc = code + a; else J->sp--; NEXT;
    CASE(JTKEEP) if (js_to_boolean(TOP)) pc = code + a; else J->sp--; NEXT;
    CASE(JNNKEEP) if (!nullish(TOP)) pc = code + a; else J->sp--; NEXT;
    CASE(FNNAME) {
        jv x; jobj *holder = 0; if (load(J, &B->names[a], &x, &holder)) goto error;
        PUSH(x); PUSH(holder && holder->cls == C_ACT && holder->ext == 2 ? holder->prim : JV_UNDEF); NEXT; }
    CASE(METHOD) {
        jv self = TOP, fn; if (getprop(J, self, B->refs[a], &fn)) goto error;
        TOP = fn; PUSH(self); NEXT; }
    CASE(METHODELEM) {
        v = J->sp[-2]; PUSH(v); v = J->sp[-2]; PUSH(v);
        if (getelem(J)) goto error;
        v = J->sp[-3]; J->sp[-3] = TOP; J->sp[-2] = v; J->sp--; NEXT; }
    CASE(FNVAL) PUSH(JV_UNDEF); NEXT;
    CASE(CALL) {
        jv *args = J->sp - a, fn = args[-2], self = args[-1];
        jstr *k = B->refs[*pc++];
        if (!js_typeof_is_callable(fn)) {
            char b[96] = "expression"; if (k) { uint32_t n = js_str_to_utf8(k, b, sizeof b - 1); b[n < sizeof b - 1 ? n : sizeof b - 1] = 0; }
            js_throw(J, 4, "%s is not a function", b); goto error;
        }
        if (js_call(J, fn, self, (int)a, args, &v)) goto error;
        J->sp = args - 2; PUSH(v); NEXT; }
    CASE(NEW) {
        jv *args = J->sp - a, fn = args[-1]; node *n = B->refs[*pc++];
        if (!jv_isobj(fn) || jv_obj(fn)->cls != C_FUNCTION) { js_x_not_constructor(J, n); goto error; }
        if (js_construct(J, fn, (int)a, args, &v)) goto error;
        J->sp = args - 1; PUSH(v); NEXT; }
    CASE(COMPL) J->compl_v = *--J->sp; NEXT;
    CASE(EVAL) if (js_x_eval(J, B->refs[a])) goto error; NEXT;
    CASE(NAMED) { jstr *name = B->refs[*pc++]; if (js_x_named(J, B->refs[a], name)) goto error; NEXT; }
    CASE(EXEC) {
        jv *sp = J->sp; jobj *scope = J->scope;
        int r = js_x_exec(J, B->refs[a]);
        if (r == 4) goto error;
        J->sp = sp; J->scope = scope;
        if (r == 3) { *ret = J->retval; J->retval = JV_UNDEF; goto done; }
        if ((r == 1 || r == 2) && pc[r - 1]) { J->label = 0; pc = code + pc[r - 1]; NEXT; }
        pc += 2; NEXT; }
    CASE(AWAIT) if (js_x_await(J, TOP, &v)) goto error; TOP = v; NEXT;
    CASE(RET) *ret = TOP; goto done;
    CASE(RETUNDEF) *ret = JV_UNDEF; goto done;
    CASE(THROW) J->exc = TOP; J->sp--; goto error;
    CASE(ENTER) if (!js_x_enter(J, B->refs[a])) goto error; NEXT;
    CASE(HOIST) if (js_x_hoist(J, B->refs[a])) goto error; NEXT;
    CASE(LEAVE) J->scope = J->scope->scope; J->sp--; NEXT;
    CASE(UNSCOPE) J->scope = J->scope->scope; NEXT;
    CASE(COPYSCOPE) if (js_x_copyscope(J, base + a)) goto error; NEXT;
    CASE(SETSP) J->sp = base + a; NEXT;
    CASE(LOOPINIT) turns[a] = 0; NEXT;
    CASE(HOT) {
        node *n = B->refs[pc[0]]; uint32_t end = pc[1]; pc += 2;
        if (turns[a] < 64 && ++turns[a] == 64) {
            int jr = js_jit_loop(J, n);
            if (jr == 1) pc = code + end;
            else if (jr < 0) { js_x_halt(J); goto error; }
        }
        NEXT; }
    CASE(BACK)
        js_gc_safepoint(J);
        if (TICK(J)) { js_x_halt(J); goto error; }
        pc = code + a; NEXT;
    CASE(TRY) hs[nh].pc = a; hs[nh].sp = J->sp; hs[nh].scope = J->scope; hs[nh].fenv = J->fenv; hs[nh].depth = J->depth; hs[nh].edepth = J->edepth; nh++; NEXT;
    CASE(ENDTRY) nh--; NEXT;
    CASE(CATCH) if (js_x_catch(J, B->refs[a])) goto error; NEXT;
    CASE(END) *ret = JV_UNDEF; goto done;
#if !(defined(__GNUC__) && !defined(BC_SWITCH))
    } }
#endif
error:
    if (nh && !J->halted && !J->returning) {
        nh--;
        J->sp = hs[nh].sp; J->scope = hs[nh].scope; J->fenv = hs[nh].fenv; J->depth = hs[nh].depth; J->edepth = hs[nh].edepth; J->shorting = 0;
        pc = code + hs[nh].pc;
#if defined(__GNUC__) && !defined(BC_SWITCH)
        NEXT;
#else
        goto resume;
#endif
    }
    rc = 1;
done:
    J->sp = base; J->scope = entry_scope;
    return rc;
}
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

enum { BC_OFF, BC_HOT, BC_ALWAYS, BC_PROGRAMS };
static int mode(void) {
    static int m = -1;
    if (m < 0) {
        const char *v = getenv("DISABLE_BYTECODE"), *t = getenv("BYTECODE");
        m = v && *v && strcmp(v, "0") ? BC_OFF : t && !strcmp(t, "always") ? BC_ALWAYS : t && !strcmp(t, "programs") ? BC_PROGRAMS : BC_HOT;
    }
    return m;
}
int js_bc_body(JS *J, node *f, jv *ret) {
    int m = mode(); if (m == BC_OFF) return -1;
    if (f->type != N_FUNC) {
        if (m != BC_PROGRAMS || f->type != N_PROGRAM) return -1;
        struct bcfn *b = compile(J, f); return b ? run(J, b, ret) : -1;
    }
    fnnode *fn = (fnnode *)f;
    if (!fn->bc) {
        if (fn->state == 2) return -1;
        if (m == BC_HOT && !fn->state && !(!(f->flags & FN_EXPRBODY) && has_loop(f->b, 0))) { fn->state = 1; return -1; }
        fn->bc = compile(J, f);
        if (!fn->bc) { fn->state = 2; return -1; }
    }
    return run(J, fn->bc, ret);
}
#else
int js_bc_body(JS *J, node *f, jv *ret) { (void)J; (void)f; (void)ret; return -1; }
#endif

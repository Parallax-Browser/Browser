#ifndef ES3_INT_H
#define ES3_INT_H
#include "es3.h"
enum {
    N_NUM = 1, N_STR, N_IDENT, N_THIS, N_NULL, N_TRUE, N_FALSE, N_REGEX, N_ARRAY, N_ELISION, N_OBJECT, N_PROP, N_FUNC,
    N_MEMBER, N_CALL, N_NEW, N_UNARY, N_UPDATE, N_BINARY, N_LOGAND, N_LOGOR, N_COND, N_ASSIGN, N_SEQ,
    N_VAR, N_VARDECL, N_EXPR, N_BLOCK, N_IF, N_WHILE, N_DOWHILE, N_FOR, N_FORIN, N_CONTINUE, N_BREAK, N_RETURN,
    N_WITH, N_SWITCH, N_CASE, N_LABEL, N_THROW, N_TRY, N_EMPTY, N_FUNCDECL, N_ITEM, N_PROGRAM,
    N_NULLISH, N_TEMPLATE, N_TAGGED, N_SPREAD, N_ARRPAT, N_OBJPAT, N_DEFAULT, N_REST, N_FOROF, N_CLASS, N_CLASSMEMBER,
    N_SUPER, N_SUPERCALL, N_NEWTARGET, N_YIELD, N_AWAIT, N_OPTCHAIN, N_ARROWHEAD, N_IMPORTCALL, N_IMPORTMETA,
    N_IMPORT, N_IMPORTSPEC, N_EXPORT, N_PRIVATE
};
enum {
    OP_NONE, OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_MOD, OP_SHL, OP_SHR, OP_USHR, OP_AND, OP_OR, OP_XOR,
    OP_LT, OP_GT, OP_LE, OP_GE, OP_EQ, OP_NE, OP_SEQ, OP_SNE, OP_IN, OP_INSTANCEOF,
    OP_NEG, OP_POS, OP_NOT, OP_BNOT, OP_TYPEOF, OP_VOID, OP_DELETE, OP_INC, OP_DEC,
    OP_EXP, OP_LAND, OP_LOR, OP_NULLISH
};
enum { FN_DECL = 1, FN_ARGS = 4, FN_STRICT = 8, FN_ARROW = 16, FN_GEN = 32, FN_ASYNC = 64, FN_METHOD = 128, FN_CTOR = 256,
       FN_DERIVED = 512, FN_EXPRBODY = 1024, FN_SIMPLE = 2048, FN_AWAITS = 4096, FN_DUPNAMES = 8192,
       FN_CLOSES = 16384 ,
       FN_LAZY = 32768    };
void js_free_index(JS *J, jobj *o);
int js_add_fresh(JS *J, jobj *o, jstr *key, jv v, uint8_t flags);
enum { PP_GET = 1, PP_SET = 2, PP_COMPUTED = 4, PP_SPREAD = 8, PP_METHOD = 16, PP_SHORT = 32, PP_PROTO = 64 };
enum { CM_STATIC = 1, CM_GET = 2, CM_SET = 4, CM_FIELD = 8, CM_COMPUTED = 16, CM_BLOCK = 32 };
enum { MF_COMPUTED = 1, MF_OPT = 2 };
enum { DK_VAR = 0, DK_LET, DK_CONST };
enum { BF_LEX = 1, BF_CLOSES = 2, BF_AWAIT = 4 };
enum { PROG_MODULE = 16 };
typedef struct node {
    uint8_t type, op; uint16_t flags;
    struct node *a, *b, *c, *d, *next;
    struct node *lex;
    jstr *s;
    union { jstr *s2; jstr *src; double num; } ;
    uint32_t pos, end, n;
} node;
struct bcfn;
typedef struct { node n; struct bcfn *bc; uint32_t state; uint32_t mod; } fnnode;
int js_parse_lazy(JS *J, node *f);
void js_promise_flush_unhandled(JS *J);
struct jre *js_re_compile(JS *J, const uint16_t *src, uint32_t len, int icase, int multiline, int dotall, int sticky, int uni, char *err, size_t errcap);
uint32_t js_re_nnames(const struct jre *re);
const uint16_t *js_re_name(const struct jre *re, uint32_t i, uint32_t *len, uint32_t *group);
jobj *js_regexp_groups(JS *J, jobj *rx, jobj *a);
int js_re_exec(JS *J, struct jre *re, const uint16_t *s, uint32_t len, uint32_t start, int anchored, int32_t *caps);
uint32_t js_re_ncap(const struct jre *re);
int js_is_regexp(jv v);
jobj *js_regexp_result(JS *J, jobj *rx, jstr *s, const int32_t *caps);
extern jnative js_eval_native;
int js_parse_module(JS *J, const char *src, uint32_t len, node **out);
const char *js_typeof_name(JS *J, jv v, jstr **out);
jobj *js_native_data(JS *J, const char *name, jnative fn, uint32_t nargs, jv data);
jobj *js_array_of(JS *J, int n, const jv *v);
int  js_get_iterator(JS *J, jv src, jv *it, jv *next);
int  js_iter_step(JS *J, jv it, jv next, int *done, jv *value);
void js_iter_close(JS *J, jv it);
int  js_iterate(JS *J, jv src, int (*cb)(JS *J, void *ud, jv v), void *ud);
jobj *js_iter_result(JS *J, jv value, int done);
jobj *js_promise_new(JS *J);
void js_promise_settle(JS *J, jobj *p, int rejected, jv v);
jobj *js_promise_of(JS *J, jv v);
void js_promise_then(JS *J, jobj *p, jv onf, jv onr);
void js_enqueue_job(JS *J, jv fn, jv arg);
enum { CO_AWAIT, CO_YIELD, CO_RETURN, CO_THROW };
enum { RS_NEXT, RS_THROW, RS_RETURN };
typedef struct coro coro;
coro *co_new(JS *J, jobj *scope, jobj *fenv, node *f);
int  co_resume(JS *J, coro *co, int mode, jv val, jv *out);
int  co_yield_(JS *J, int kind, jv val, jv *sent);
int  co_done(const coro *co);
int  co_running(const coro *co);
void co_mark(JS *J, coro *co);
void co_free(coro *co);
void js_mark_ctxs(JS *J);
int  js_exec_body(JS *J, node *f, jv *ret);
jobj *js_generator_new(JS *J, jobj *proto, coro *co, int async);
jv   js_async_start(JS *J, coro *co);
void js_init_es6(JS *J);
int js_jit_loop(JS *J, node *n);
typedef double (*js_math_fn)(double, double);
js_math_fn js_math_direct(const jobj *f, int *nargs);
void js_jit_free(JS *J);
jv *js_ident_slot(JS *J, jstr *name, int write);
jv js_new_u8clamped(JS *J, uint32_t n, uint8_t **data);
jv js_new_u8(JS *J, uint32_t n, uint8_t **data);
uint8_t *js_typed_bytes(jv v, uint32_t *n);
void js_init_bigint(JS *J);
jstr *js_big_intern(JS *J, const uint16_t *limbs, uint32_t n, int neg);
int js_is_big(jv v);
int js_big_binop(JS *J, int op, jv a, jv b, jv *out);
int js_big_unary(JS *J, int op, jv a, jv *out);
int js_big_compare(JS *J, jv a, jv b, int *res);
int js_big_loose_eq(JS *J, jv a, jv b, int *res);
int js_big_literal(JS *J, const jstr *src, jv *out);
jstr *js_big_to_string(JS *J, jv v, int radix);
double js_big_to_double(jv v);
jobj *js_bound_target(jobj *f);
int js_elem(JS *J, jobj *o, uint32_t i, jv *v);
int js_bc_body(JS *J, node *f, jv *ret);
int js_x_eval(JS *J, node *n);
int js_x_exec(JS *J, node *n);
int js_x_named(JS *J, node *n, jstr *name);
int js_x_load(JS *J, jstr *name, jv *out, jobj **holder);
int js_x_store(JS *J, jstr *name, jv v);
int js_x_put_holder(JS *J, jobj *s, jstr *name, jv v);
int js_x_lexinit(JS *J, jstr *name, jv v);
int js_x_getprop(JS *J, jv base, jstr *key, jv *out);
int js_x_putprop(JS *J, jv base, jstr *key, jv v);
int js_x_binop(JS *J, int op, jv a, jv b, jv *out);
jobj *js_x_enter(JS *J, node *n);
int js_x_hoist(JS *J, node *list);
int js_x_copyscope(JS *J, jv *slot);
int js_x_catch(JS *J, node *t);
int js_x_await(JS *J, jv v, jv *out);
void js_x_halt(JS *J);
void js_x_not_constructor(JS *J, node *n);
int js_typed_get(const jobj *o, double index, jv *out);
int js_typed_set(jobj *o, double index, double value);
#endif

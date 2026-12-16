#ifndef ES3_H
#define ES3_H
#include "../core/ds.h"
#include <stdint.h>
#include <stddef.h>

typedef uint64_t jv;
enum { JT_NUM = 0, JT_UNDEF = 1, JT_NULL, JT_BOOL, JT_STR, JT_OBJ, JT_HOLE, JT_SYM };
#define JV_TAGOF(v) (((v) >> 48) >= 0xFFF9u ? (int)(((v) >> 48) & 7u) : JT_NUM)
#define JV_PAY(v) ((v) & 0xFFFFFFFFFFFFull)
#define JV_BOX(t, p) (0xFFF8000000000000ull | ((uint64_t)(t) << 48) | (uint64_t)(p))
#define JV_UNDEF JV_BOX(JT_UNDEF, 0)
#define JV_NULL  JV_BOX(JT_NULL, 0)
#define JV_HOLE  JV_BOX(JT_HOLE, 0)
#define JV_TRUE  JV_BOX(JT_BOOL, 1)
#define JV_FALSE JV_BOX(JT_BOOL, 0)
static inline jv jv_num(double d) { union { double d; uint64_t u; } c; c.d = d; if (d != d) c.u = 0x7FF8000000000000ull; return c.u; }
static inline double jv_dbl(jv v) { union { double d; uint64_t u; } c; c.u = v; return c.d; }
static inline jv jv_bool(int b) { return b ? JV_TRUE : JV_FALSE; }

typedef struct gch { struct gch *next; uint8_t kind, mark, flags; } gch;
enum { K_STR = 1, K_OBJ, K_ROPE };
enum { SF_INTERN = 1, SF_PERM = 2, SF_SYMBOL = 4, SF_BIG = 8, SF_BIGNEG = 16, SF_PRIVATE = 32 };

typedef struct jstr { gch h; uint32_t len, hash; struct jstr *inext; uint16_t s[1]; } jstr;

enum { PF_RO = 1, PF_DONTENUM = 2, PF_DONTDEL = 4, PF_ACCESSOR = 8, PF_CONST = 16 };
enum { OF_NOEXT = 1, OF_SLOW = 2, OF_LENRO = 4, OF_BUILTIN = 8 };
typedef struct { jstr *key; jv val; uint8_t flags; } prop;

enum { C_OBJECT, C_ARRAY, C_FUNCTION, C_ERROR, C_BOOLEAN, C_NUMBER, C_STRING, C_DATE, C_REGEXP, C_ARGUMENTS, C_ACT, C_MATH, C_HOST, C_ACC, C_JSON,
       C_SYMBOL, C_MAP, C_SET, C_WEAKMAP, C_WEAKSET, C_PROMISE, C_GENERATOR, C_ITERATOR, C_PROXY, C_BUFFER, C_TYPED, C_DATAVIEW, C_MODULE };

struct JS; struct node; struct jre; struct jobj; struct coro;
typedef int (*jnative)(struct JS *J, jv self, int argc, jv *argv, jv *ret);
typedef struct jhost {
    int (*get)(struct JS *J, struct jobj *o, jstr *key, jv *out);
    int (*put)(struct JS *J, struct jobj *o, jstr *key, jv v);
    int (*has)(struct JS *J, struct jobj *o, jstr *key);
    int (*del)(struct JS *J, struct jobj *o, jstr *key);
    const char *cls;
} jhost;

typedef struct jobj {
    gch h;
    uint8_t cls, ext, oflags;
    struct jobj *proto;
    prop *props; uint32_t np, cap; uint32_t *hidx, hcap;
    jv prim;
    jv *el; uint32_t ecount, ecap, alen;
    struct node *code; struct jobj *scope;
    jnative native; uint32_t nargs;
    struct jre *re;
    const jhost *host; void *hdata;
} jobj;

#define JS_POOL 64
#define JS_GC_MIN (4u << 20)

typedef struct JS {
    jobj *pool[JS_POOL]; int npool;
    gch *all; size_t heap_bytes, gc_threshold, gc_pressure ; uint32_t gc_runs;
    jobj *global, *scope;
    jobj *objproto, *funcproto, *arrproto, *strproto, *numproto, *boolproto, *dateproto, *regproto, *errproto;
    jobj *errproto_t[6];
    jobj *ctor_array, *ctor_regexp;
    jv *stack, *sp, *stack_end, *main_stack; size_t main_stack_len;
    jv exc, retval, compl_v; jstr *label;
    jv this_v;
    jstr **itab; uint32_t icount, icap;
    arena ast;
    int (*breathe)(struct JS *J);
    int (*named)(struct JS *J, jstr *name, jv *out);
    int dynscope;
    int constructing; int depth; void *joining; int host_halt; int no_memory; size_t mem_next; int edepth; int gc_stress; uint64_t ops, ops_limit; int halted;
    char errmsg[160]; uint32_t errline;
    jobj *fenv;
    struct coro *co;
    struct js_ctx *ctxs;
    uintptr_t cs_limit;
    int shorting, returning;
    jv new_target, callee;
    jobj *jobs; uint32_t job_head;
    jobj *keep;
    jobj *symproto, *bigproto, *iterproto, *arriterproto, *striterproto, *genproto, *asyncgenproto, *promiseproto, *promise_ctor, *arr_values_fn;
    jstr *sym_iterator, *sym_asynciterator, *sym_hasinstance, *sym_toprimitive, *sym_tostringtag;
    int (*load_module)(struct JS *J, const char *spec, const char *base, char **src, uint32_t *len, char **url);
    struct js_module *modules;
    void (*error_hook)(struct JS *J, const char *what);
    void (*unhandled_hook)(struct JS *J, jv promise, jv reason);
    jstr *privates;
    jstr *a_length, *a_prototype, *a_constructor, *a_arguments, *a_callee, *a_name, *a_message, *a_toString,
         *a_valueOf, *a_index, *a_input, *a_lastIndex, *a_empty, *a_undefined, *a_null, *a_true, *a_false, *a_NaN,
         *a_Infinity, *a_object, *a_function, *a_number, *a_string, *a_boolean, *a_source, *a_global, *a_ignoreCase,
         *a_multiline, *a_next, *a_done, *a_value, *a_then, *a_return;
    jstr *digits[10];
    int strict, parse_strict;
    struct jitstate *jit;
    int in_eval;
    jobj *thrower;
    void *user;
    void (*mark_hook)(struct JS *J);
    void (*finalize_hook)(struct JS *J, jobj *o);
} JS;

JS  *js_new(void);
void js_free(JS *J);
int  js_run(JS *J, const char *src, uint32_t len, jv *out);
int  js_exc_text(JS *J, char *buf, uint32_t cap);
int  js_to_cstr(JS *J, jv v, char *buf, uint32_t cap);
void js_gc(JS *J);
jobj *js_define_native(JS *J, jobj *o, const char *name, jnative fn, uint32_t nargs);
jstr *js_str_utf8(JS *J, const char *s, uint32_t n);
int js_get_bytes(JS *J, jv v, const uint8_t **p, size_t *n);
jstr *js_intern_cstr(JS *J, const char *s);
size_t js_heap_bytes(const JS *J);
size_t js_ast_bytes(const JS *J);
int   js_run_module(JS *J, const char *src, uint32_t len, const char *url);
void  js_run_jobs(JS *J);

typedef struct jrope { gch h; uint32_t len; struct ropebuf *buf; jstr *flat; struct JS *J; } jrope;
jstr *js_rope_flat(jrope *r);
static inline jstr *jv_str(jv v) { gch *g = (gch *)(uintptr_t)JV_PAY(v); return g && g->kind == K_ROPE ? js_rope_flat((jrope *)g) : (jstr *)g; }
static inline uint32_t jv_strlen(jv v) { return ((const jstr *)(uintptr_t)JV_PAY(v))->len; }
static inline jobj *jv_obj(jv v) { return (jobj *)(uintptr_t)JV_PAY(v); }
static inline jv jv_fromstr(jstr *s) { return JV_BOX(JT_STR, (uintptr_t)s); }
static inline jv jv_fromobj(jobj *o) { return JV_BOX(JT_OBJ, (uintptr_t)o); }
#define JV_IS(v, t) (JV_TAGOF(v) == (t))
static inline int jv_isobj(jv v) { return JV_TAGOF(v) == JT_OBJ; }
static inline int jv_isstr(jv v) { return JV_TAGOF(v) == JT_STR; }
static inline int jv_isnum(jv v) { return JV_TAGOF(v) == JT_NUM; }

jstr *js_str_new(JS *J, const uint16_t *s, uint32_t len);
jstr *js_str_ascii(JS *J, const char *s);
jstr *js_intern(JS *J, jstr *s);
jstr *js_intern_find(JS *J, const uint16_t *s, uint32_t len);
jstr *js_str_concat(JS *J, jstr *a, jstr *b);
int   js_str_index(const jstr *s, uint32_t *out);
jstr *js_str_from_index(JS *J, uint32_t i);
jobj *js_obj_new(JS *J, jobj *proto, uint8_t cls);
jobj *js_array_new(JS *J, uint32_t len);
jobj *js_func_native(JS *J, const char *name, jnative fn, uint32_t nargs);
prop *js_find_own(jobj *o, jstr *key);
int   js_get(JS *J, jobj *o, jstr *key, jv *out);
int   js_put(JS *J, jobj *o, jstr *key, jv v);
int   js_put_ex(JS *J, jobj *o, jstr *key, jv v, int thr);
int   js_get_recv(JS *J, jobj *o, jstr *key, jv recv, jv *out);
int   js_get_own(JS *J, jobj *o, jstr *key, jv *out, uint8_t *fl);
jobj *js_accessor_pair(JS *J, jv get, jv set);
int   js_define_accessor(JS *J, jobj *o, jstr *key, jv fn, int is_set, uint8_t flags);
void  js_make_slow(JS *J, jobj *a);
int   js_array_set_length(JS *J, jobj *a, uint32_t n);
void  js_del_prop(JS *J, jobj *o, prop *p);
void  js_init_es5(JS *J);
int   js_has(JS *J, jobj *o, jstr *key);
int   js_get_own_flags(JS *J, jobj *o, jstr *key, uint8_t *fl);
int   js_delete(JS *J, jobj *o, jstr *key, int *ok);
int   js_get_index(JS *J, jobj *o, uint32_t i, jv *out);
int   js_put_index(JS *J, jobj *o, uint32_t i, jv v);
int   js_define(JS *J, jobj *o, jstr *key, jv v, uint8_t flags);
int   js_define_cstr(JS *J, jobj *o, const char *name, jv v, uint8_t flags);
int   js_throw(JS *J, int errtype, const char *fmt, ...);
int   js_to_primitive(JS *J, jv v, int hint, jv *out);
int   js_to_string(JS *J, jv v, jstr **out);
int   js_to_number(JS *J, jv v, double *out);
int   js_to_object(JS *J, jv v, jobj **out);
int   js_to_boolean(jv v);
int   js_call(JS *J, jv fn, jv self, int argc, jv *argv, jv *ret);
int   js_construct(JS *J, jv fn, int argc, jv *argv, jv *ret);
int   js_strict_equals(jv a, jv b);
int   js_loose_equals(JS *J, jv a, jv b, int *res);
jstr *js_num_to_str(JS *J, double d);
double js_str_to_num(const jstr *s);
void  js_push(JS *J, jv v);
void  js_pop(JS *J, int n);
void  js_init_builtins(JS *J);
void  js_init_regexp(JS *J);
void  js_init_date(JS *J);
int   js_typeof_is_callable(jv v);
int js_concat(struct JS *J, jv a, jv b, jv *out);
static inline int jv_issym(jv v) { return JV_TAGOF(v) == JT_SYM; }
static inline jv jv_fromsym(jstr *s) { return JV_BOX(JT_SYM, (uintptr_t)s); }
static inline jv jv_fromkey(jstr *k) { return (k->h.flags & SF_SYMBOL) ? jv_fromsym(k) : jv_fromstr(k); }
jstr *js_symbol_new(JS *J, jstr *desc);
jstr *js_private_key(JS *J, jstr *name);
int   js_to_key(JS *J, jv v, jstr **k);
int   js_construct_nt(JS *J, jv fn, jv newtarget, int argc, jv *argv, jv *ret);
void  js_gc_mark(JS *J, jv v);
int   js_parse_program(JS *J, const char *src, uint32_t len, struct node **out);
int   js_exec_program(JS *J, struct node *prog, jv *out);
int   js_eval_string(JS *J, jstr *src, jv *out, int direct);
int   js_function_from_strings(JS *J, jstr *params, jstr *body, jv *out);
void  js_gc_safepoint(JS *J);
int   js_memory_short(JS *J, size_t need);
jstr *js_utf16_from_utf8(JS *J, const char *s, uint32_t n);
uint32_t js_str_to_utf8(const jstr *s, char *buf, uint32_t cap);
#endif

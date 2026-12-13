#include "es3_int.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define BIG_MAX 8192

typedef struct { uint16_t *d; uint32_t n; int neg; } big;

static void norm(big *a) { while (a->n && !a->d[a->n - 1]) a->n--; if (!a->n) a->neg = 0; }
static int big_new(big *r, uint32_t cap) { r->d = calloc(cap ? cap : 1, 2); r->n = cap; r->neg = 0; return r->d != 0; }
static void load(jv v, big *a) { jstr *s = jv_str(v); a->d = s->s; a->n = s->len; a->neg = (s->h.flags & SF_BIGNEG) != 0; }
int js_is_big(jv v) { return jv_issym(v) && (jv_str(v)->h.flags & SF_BIG); }

static int too_big(JS *J) { return js_throw(J, 1, "BigInt is too large"); }
static int store(JS *J, big *r, jv *out) {
    norm(r);
    if (r->n > BIG_MAX) { free(r->d); return too_big(J); }
    jstr *s = js_big_intern(J, r->d, r->n, r->neg); free(r->d);
    if (!s) return js_throw(J, -1, "out of memory");
    *out = JV_BOX(JT_SYM, (uintptr_t)s); return 0;
}

static int cmp_mag(const big *a, const big *b) {
    if (a->n != b->n) return a->n < b->n ? -1 : 1;
    for (uint32_t i = a->n; i--;) if (a->d[i] != b->d[i]) return a->d[i] < b->d[i] ? -1 : 1;
    return 0;
}
static int cmp_big(const big *a, const big *b) {
    if (a->neg != b->neg) return a->neg ? -1 : 1;
    int c = cmp_mag(a, b); return a->neg ? -c : c;
}
static int add_mag(const big *a, const big *b, big *r) {
    uint32_t n = (a->n > b->n ? a->n : b->n) + 1; if (!big_new(r, n)) return 0;
    uint32_t carry = 0;
    for (uint32_t i = 0; i < n; i++) { uint32_t v = carry + (i < a->n ? a->d[i] : 0) + (i < b->n ? b->d[i] : 0); r->d[i] = (uint16_t)v; carry = v >> 16; }
    return 1;
}
static int sub_mag(const big *a, const big *b, big *r) {
    if (!big_new(r, a->n)) return 0;
    int32_t borrow = 0;
    for (uint32_t i = 0; i < a->n; i++) { int32_t v = (int32_t)a->d[i] - (i < b->n ? b->d[i] : 0) - borrow; borrow = v < 0; r->d[i] = (uint16_t)(v + (borrow << 16)); }
    return 1;
}
static int add_signed(const big *a, const big *b, int bneg, big *r) {
    if (a->neg == bneg) { if (!add_mag(a, b, r)) return 0; r->neg = a->neg; return 1; }
    if (cmp_mag(a, b) >= 0) { if (!sub_mag(a, b, r)) return 0; r->neg = a->neg; return 1; }
    if (!sub_mag(b, a, r)) return 0; r->neg = bneg; return 1;
}
static int mul(const big *a, const big *b, big *r) {
    if (!big_new(r, a->n + b->n)) return 0;
    for (uint32_t i = 0; i < a->n; i++) {
        uint32_t carry = 0, x = a->d[i];
        for (uint32_t k = 0; k < b->n; k++) { uint32_t v = x * b->d[k] + r->d[i + k] + carry; r->d[i + k] = (uint16_t)v; carry = v >> 16; }
        r->d[i + b->n] = (uint16_t)carry;
    }
    r->neg = a->neg ^ b->neg; return 1;
}
static uint32_t div_small(uint16_t *q, const uint16_t *a, uint32_t n, uint32_t m) {
    uint32_t rem = 0;
    for (uint32_t i = n; i--;) { uint32_t v = (rem << 16) | a[i]; q[i] = (uint16_t)(v / m); rem = v % m; }
    return rem;
}
static int divmod(const big *a, const big *b, big *q, big *r) {
    if (cmp_mag(a, b) < 0) { if (!big_new(q, 0)) return 0; if (!big_new(r, a->n)) { free(q->d); return 0; } memcpy(r->d, a->d, a->n * 2); return 1; }
    if (b->n == 1) {
        if (!big_new(q, a->n)) return 0; if (!big_new(r, 1)) { free(q->d); return 0; }
        r->d[0] = (uint16_t)div_small(q->d, a->d, a->n, b->d[0]); return 1;
    }
    int sh = 0; while (!((b->d[b->n - 1] << sh) & 0x8000)) sh++;
    uint32_t n = b->n, m = a->n - n;
    uint16_t *u = calloc((size_t)a->n + 1, 2), *v = calloc(n, 2);
    if (!u || !v || !big_new(q, m + 1)) { free(u); free(v); return 0; }
    for (uint32_t i = n; i--;) v[i] = (uint16_t)((b->d[i] << sh) | (i && sh ? b->d[i - 1] >> (16 - sh) : 0));
    u[a->n] = (uint16_t)(sh ? a->d[a->n - 1] >> (16 - sh) : 0);
    for (uint32_t i = a->n; i--;) u[i] = (uint16_t)((a->d[i] << sh) | (i && sh ? a->d[i - 1] >> (16 - sh) : 0));
    for (uint32_t j = m + 1; j--;) {
        uint32_t top = ((uint32_t)u[j + n] << 16) | u[j + n - 1], qh = top / v[n - 1], rh = top % v[n - 1];
        while (qh > 0xffff || (uint64_t)qh * v[n - 2] > (((uint64_t)rh << 16) | u[j + n - 2])) { qh--; rh += v[n - 1]; if (rh > 0xffff) break; }
        int64_t borrow = 0;
        for (uint32_t i = 0; i < n; i++) { uint64_t p = (uint64_t)qh * v[i]; int64_t t = (int64_t)u[i + j] - borrow - (int64_t)(p & 0xffff); u[i + j] = (uint16_t)t; borrow = (int64_t)(p >> 16) - (t >> 16); }
        int64_t t = (int64_t)u[j + n] - borrow; u[j + n] = (uint16_t)t;
        if (t < 0) {
            qh--; uint32_t carry = 0;
            for (uint32_t i = 0; i < n; i++) { uint32_t s = (uint32_t)u[i + j] + v[i] + carry; u[i + j] = (uint16_t)s; carry = s >> 16; }
            u[j + n] = (uint16_t)(u[j + n] + carry);
        }
        q->d[j] = (uint16_t)qh;
    }
    if (!big_new(r, n)) { free(u); free(v); free(q->d); return 0; }
    for (uint32_t i = 0; i < n; i++) r->d[i] = (uint16_t)((u[i] >> sh) | (sh ? (uint32_t)u[i + 1] << (16 - sh) : 0));
    free(u); free(v); return 1;
}
static void twos(const big *a, uint16_t *o, uint32_t len) {
    uint32_t carry = 1;
    for (uint32_t i = 0; i < len; i++) {
        uint16_t x = i < a->n ? a->d[i] : 0;
        if (a->neg) { uint32_t v = (uint16_t)~x + carry; o[i] = (uint16_t)v; carry = v >> 16; } else o[i] = x;
    }
}
static void from_twos(big *r) {
    r->neg = r->n && (r->d[r->n - 1] & 0x8000);
    if (r->neg) { uint32_t carry = 1; for (uint32_t i = 0; i < r->n; i++) { uint32_t v = (uint16_t)~r->d[i] + carry; r->d[i] = (uint16_t)v; carry = v >> 16; } }
}
static int bitop(int op, const big *a, const big *b, big *r) {
    uint32_t len = (a->n > b->n ? a->n : b->n) + 1;
    uint16_t *x = malloc((size_t)len * 2), *y = malloc((size_t)len * 2);
    if (!x || !y || !big_new(r, len)) { free(x); free(y); return 0; }
    twos(a, x, len); twos(b, y, len);
    for (uint32_t i = 0; i < len; i++) r->d[i] = op == OP_AND ? x[i] & y[i] : op == OP_OR ? x[i] | y[i] : x[i] ^ y[i];
    from_twos(r); free(x); free(y); return 1;
}
static int shift(JS *J, const big *a, int64_t bits, jv *out) {
    big r;
    if (bits >= 0) {
        if (a->n && bits / 16 + a->n + 1 > BIG_MAX) return too_big(J);
        uint32_t w = a->n ? (uint32_t)(bits / 16) : 0, s = (uint32_t)(bits % 16);
        if (!big_new(&r, a->n + w + 1)) return js_throw(J, -1, "out of memory");
        for (uint32_t i = 0; i < a->n; i++) { uint32_t v = (uint32_t)a->d[i] << s; r.d[i + w] |= (uint16_t)v; r.d[i + w + 1] |= (uint16_t)(v >> 16); }
    } else {
        uint64_t n = (uint64_t)-(bits + 1) + 1; uint32_t w = n / 16 > a->n ? a->n : (uint32_t)(n / 16), s = (uint32_t)(n % 16);
        if (!big_new(&r, a->n - w + 1)) return js_throw(J, -1, "out of memory");
        int lost = 0; for (uint32_t i = 0; i < w; i++) if (a->d[i]) lost = 1;
        if (s && w < a->n && (a->d[w] & ((1u << s) - 1))) lost = 1;
        for (uint32_t i = w; i < a->n; i++) r.d[i - w] = (uint16_t)((a->d[i] >> s) | (s && i + 1 < a->n ? (uint32_t)a->d[i + 1] << (16 - s) : 0));
        if (a->neg && lost) { for (uint32_t i = 0; i < r.n; i++) if (++r.d[i]) break; }
    }
    r.neg = a->neg; return store(J, &r, out);
}
static int to_shift(const big *b, int64_t *out) {
    if (b->n > 2) { *out = b->neg ? -(int64_t)0x7fffffff : 0x7fffffff; return 1; }
    int64_t v = (b->n > 0 ? b->d[0] : 0) | (b->n > 1 ? (int64_t)b->d[1] << 16 : 0); *out = b->neg ? -v : v; return 1;
}

int js_big_binop(JS *J, int op, jv x, jv y, jv *out) {
    if (!js_is_big(x) || !js_is_big(y)) return js_throw(J, 4, "Cannot mix BigInt and other types, use explicit conversions");
    big a, b, r, q; load(x, &a); load(y, &b); int ok = 1;
    switch (op) {
    case OP_ADD: ok = add_signed(&a, &b, b.neg, &r); break;
    case OP_SUB: ok = add_signed(&a, &b, b.n ? !b.neg : 0, &r); break;
    case OP_MUL: if (a.n + b.n > BIG_MAX + 1) return too_big(J); ok = mul(&a, &b, &r); break;
    case OP_DIV: case OP_MOD:
        if (!b.n) return js_throw(J, 1, "Division by zero");
        if (!divmod(&a, &b, &q, &r)) return js_throw(J, -1, "out of memory");
        if (op == OP_DIV) { free(r.d); q.neg = a.neg ^ b.neg; return store(J, &q, out); }
        free(q.d); r.neg = a.neg; return store(J, &r, out);
    case OP_EXP: {
        if (b.neg) return js_throw(J, 1, "Exponent must be non-negative");
        int64_t e; to_shift(&b, &e);
        if (!a.n || (a.n == 1 && a.d[0] == 1)) { if (!big_new(&r, 1)) return js_throw(J, -1, "out of memory"); r.d[0] = !e ? 1 : a.n ? 1 : 0; r.neg = a.neg && (e & 1); return store(J, &r, out); }
        if (e > BIG_MAX * 16) return too_big(J);
        big acc, base; if (!big_new(&acc, 1) || !big_new(&base, a.n)) return js_throw(J, -1, "out of memory");
        acc.d[0] = 1; memcpy(base.d, a.d, a.n * 2); base.neg = a.neg;
        while (e) {
            if (e & 1) { big t; if (acc.n + base.n > BIG_MAX + 1 || !mul(&acc, &base, &t)) { free(acc.d); free(base.d); return too_big(J); } norm(&t); free(acc.d); acc = t; }
            e >>= 1; if (!e) break;
            big t; if (base.n * 2 > BIG_MAX + 1 || !mul(&base, &base, &t)) { free(acc.d); free(base.d); return too_big(J); } norm(&t); free(base.d); base = t;
        }
        free(base.d); return store(J, &acc, out); }
    case OP_AND: case OP_OR: case OP_XOR: ok = bitop(op, &a, &b, &r); break;
    case OP_SHL: case OP_SHR: { int64_t n; to_shift(&b, &n); return shift(J, &a, op == OP_SHL ? n : -n, out); }
    default: return js_throw(J, 4, "BigInts have no unsigned right shift, use >> instead");
    }
    if (!ok) return js_throw(J, -1, "out of memory");
    return store(J, &r, out);
}
int js_big_unary(JS *J, int op, jv x, jv *out) {
    big a, r, one; uint16_t d1 = 1; one.d = &d1; one.n = 1; one.neg = 0; load(x, &a);
    if (op == OP_NEG) { if (!big_new(&r, a.n)) return js_throw(J, -1, "out of memory"); memcpy(r.d, a.d, a.n * 2); r.neg = !a.neg; return store(J, &r, out); }
    if (op == OP_BNOT) { if (!add_signed(&a, &one, 0, &r)) return js_throw(J, -1, "out of memory"); norm(&r); r.neg = r.n ? !r.neg : 0; return store(J, &r, out); }
    if (!add_signed(&a, &one, op == OP_DEC, &r)) return js_throw(J, -1, "out of memory");
    return store(J, &r, out);
}

double js_big_to_double(jv v) {
    big a; load(v, &a); double r = 0;
    if (a.n > 68) return a.neg ? -HUGE_VAL : HUGE_VAL;
    uint32_t top = a.n > 5 ? a.n - 5 : 0; int sticky = 0; for (uint32_t i = 0; i < top; i++) if (a.d[i]) sticky = 1;
    for (uint32_t i = a.n; i-- > top;) r = r * 65536.0 + (i == top && sticky ? a.d[i] | 1 : a.d[i]);
    r = ldexp(r, (int)top * 16); return a.neg ? -r : r;
}
static int from_double(JS *J, double v, jv *out) {
    if (!(v - v == 0) || v != floor(v)) return js_throw(J, 1, "The number cannot be converted to a BigInt because it is not an integer");
    big r; if (!big_new(&r, 66)) return js_throw(J, -1, "out of memory");
    r.neg = v < 0; v = fabs(v);
    int e; double m = frexp(v, &e);
    for (int bit = e - 1; bit >= 0 && m > 0; bit--) { m *= 2; if (m >= 1) { r.d[bit / 16] |= (uint16_t)(1u << (bit % 16)); m -= 1; } }
    return store(J, &r, out);
}
static int parse(JS *J, const uint16_t *s, uint32_t n, jv *out) {
    while (n && (*s == ' ' || (*s >= 9 && *s <= 13) || *s == 0xa0 || *s == 0xfeff)) s++, n--;
    while (n && (s[n - 1] == ' ' || (s[n - 1] >= 9 && s[n - 1] <= 13) || s[n - 1] == 0xa0 || s[n - 1] == 0xfeff)) n--;
    int neg = 0; uint32_t base = 10;
    if (n > 1 && s[0] == '0' && (s[1] | 32) == 'x') base = 16, s += 2, n -= 2;
    else if (n > 1 && s[0] == '0' && (s[1] | 32) == 'o') base = 8, s += 2, n -= 2;
    else if (n > 1 && s[0] == '0' && (s[1] | 32) == 'b') base = 2, s += 2, n -= 2;
    else if (n && (s[0] == '-' || s[0] == '+')) { neg = s[0] == '-'; s++, n--; if (!n) return 0; }
    else if (!n) { big z; if (!big_new(&z, 0)) return -1; return store(J, &z, out) ? -1 : 1; }
    if (!n) return 0;
    uint32_t cap = n / 4 + 2; if (cap > BIG_MAX + 2) { too_big(J); return -1; }
    big r; if (!big_new(&r, cap)) return -1; r.n = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t c = s[i], v = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'z' ? (c | 32) - 'a' + 10 : 99;
        if (c == '_') continue;
        if (v >= base) { free(r.d); return 0; }
        uint32_t carry = v;
        for (uint32_t k = 0; k < r.n; k++) { uint32_t t = r.d[k] * base + carry; r.d[k] = (uint16_t)t; carry = t >> 16; }
        if (carry) { if (r.n >= cap) { free(r.d); too_big(J); return -1; } r.d[r.n++] = (uint16_t)carry; }
    }
    r.neg = neg; return store(J, &r, out) ? -1 : 1;
}
int js_big_literal(JS *J, const jstr *src, jv *out) {
    int r = parse(J, src->s, src->len, out);
    if (!r) return js_throw(J, 2, "Invalid BigInt literal");
    return r < 0;
}
jstr *js_big_to_string(JS *J, jv v, int radix) {
    static const char dg[] = "0123456789abcdefghijklmnopqrstuvwxyz";
    big a; load(v, &a); if (!a.n) return js_intern_cstr(J, "0");
    size_t cap = (size_t)a.n * 17 + 2; char *buf = malloc(cap); uint16_t *t = malloc((size_t)a.n * 2);
    if (!buf || !t) { free(buf); free(t); return 0; }
    memcpy(t, a.d, (size_t)a.n * 2);
    uint32_t chunk = (uint32_t)radix; int per = 1; while (chunk * (uint32_t)radix <= 0xffff) chunk *= (uint32_t)radix, per++;
    size_t o = cap; buf[--o] = 0; uint32_t n = a.n;
    while (n) {
        uint32_t rem = div_small(t, t, n, chunk); while (n && !t[n - 1]) n--;
        for (int k = 0; k < per && (n || rem); k++) { buf[--o] = dg[rem % (uint32_t)radix]; rem /= (uint32_t)radix; }
    }
    if (a.neg) buf[--o] = '-';
    jstr *s = js_str_ascii(J, buf + o); free(buf); free(t); return s;
}
int js_big_compare(JS *J, jv x, jv y, int *res) {
    int swap = !js_is_big(x); if (swap) { jv t = x; x = y; y = t; }
    int c;
    if (js_is_big(y)) { big a, b; load(x, &a); load(y, &b); c = cmp_big(&a, &b); }
    else if (jv_isstr(y)) { jv big_y; int r = parse(J, jv_str(y)->s, jv_str(y)->len, &big_y); if (r < 0) return 1; if (!r) { *res = -1; return 0; } big a, b; load(x, &a); load(big_y, &b); c = cmp_big(&a, &b); }
    else {
        double d; if (js_to_number(J, y, &d)) return 1;
        if (d != d) { *res = -1; return 0; }
        if (!(d - d == 0)) c = d > 0 ? -1 : 1;
        else {
            double fl = floor(d); jv by; if (from_double(J, fl, &by)) return 1; big a, b; load(x, &a); load(by, &b); c = cmp_big(&a, &b);
            if (!c && d != fl) c = -1;
        }
    }
    *res = swap ? c > 0 : c < 0; return 0;
}
int js_big_loose_eq(JS *J, jv x, jv y, int *res) {
    if (!js_is_big(x)) { jv t = x; x = y; y = t; }
    if (js_is_big(y)) { *res = x == y; return 0; }
    if (jv_isstr(y)) { jv by; int r = parse(J, jv_str(y)->s, jv_str(y)->len, &by); if (r < 0) return 1; *res = r && by == x; return 0; }
    int lt, gt; if (js_big_compare(J, x, y, &lt) || js_big_compare(J, y, x, &gt)) return 1;
    *res = lt == 0 && gt == 0; return 0;
}

#define ARG(i) ((i) < argc ? argv[i] : JV_UNDEF)
#define NATIVE(name) static int name(JS *J, jv self, int argc, jv *argv, jv *ret)

static int to_big(JS *J, jv v, jv *out) {
    jv p = v; if (jv_isobj(v) && js_to_primitive(J, v, 1, &p)) return 1;
    if (js_is_big(p)) { *out = p; return 0; }
    if (jv_isnum(p)) return from_double(J, jv_dbl(p), out);
    if (JV_TAGOF(p) == JT_BOOL) return from_double(J, JV_PAY(p) ? 1 : 0, out);
    if (jv_isstr(p)) { int r = parse(J, jv_str(p)->s, jv_str(p)->len, out); if (!r) return js_throw(J, 2, "Cannot convert string to a BigInt"); return r < 0; }
    return js_throw(J, 4, "Cannot convert value to a BigInt");
}
NATIVE(big_ctor) { (void)self; if (J->constructing) return js_throw(J, 4, "BigInt is not a constructor"); return to_big(J, ARG(0), ret); }
static int this_big(JS *J, jv self, jv *out) {
    if (js_is_big(self)) { *out = self; return 0; }
    if (jv_isobj(self) && jv_obj(self)->cls == C_SYMBOL && js_is_big(jv_obj(self)->prim)) { *out = jv_obj(self)->prim; return 0; }
    return js_throw(J, 4, "BigInt.prototype method called on incompatible receiver");
}
NATIVE(big_toString) {
    jv v; if (this_big(J, self, &v)) return 1; double radix = 10;
    if (ARG(0) != JV_UNDEF && js_to_number(J, ARG(0), &radix)) return 1;
    if (!(radix >= 2 && radix < 37)) return js_throw(J, 1, "toString() radix must be between 2 and 36");
    jstr *s = js_big_to_string(J, v, (int)radix); if (!s) return js_throw(J, -1, "out of memory"); *ret = jv_fromstr(s); return 0;
}
NATIVE(big_toLocaleString) { (void)argc; (void)argv; jv v; if (this_big(J, self, &v)) return 1; jstr *s = js_big_to_string(J, v, 10); if (!s) return js_throw(J, -1, "out of memory"); *ret = jv_fromstr(s); return 0; }
NATIVE(big_valueOf) { (void)argc; (void)argv; return this_big(J, self, ret); }
static int as_n(JS *J, int argc, jv *argv, int sign, jv *ret) {
    double bits = 0; if (ARG(0) != JV_UNDEF && js_to_number(J, ARG(0), &bits)) return 1;
    bits = bits != bits ? 0 : trunc(bits); if (bits < 0 || bits > 9007199254740991.0) return js_throw(J, 1, "Invalid value: not (convertible to) a safe integer");
    jv v; if (to_big(J, ARG(1), &v)) return 1;
    big a; load(v, &a);
    if (bits == 0) { big z; if (!big_new(&z, 0)) return js_throw(J, -1, "out of memory"); return store(J, &z, ret); }
    if (bits > BIG_MAX * 16) { if (a.neg && !sign) return too_big(J); *ret = v; return 0; }
    uint32_t n = (uint32_t)bits, len = (n + 15) / 16;
    if (len > a.n + 1 && !(a.neg && !sign)) { *ret = v; return 0; }
    big r; if (!big_new(&r, len + 1)) return js_throw(J, -1, "out of memory");
    twos(&a, r.d, len); r.d[len] = 0;
    if (n % 16) r.d[len - 1] &= (uint16_t)((1u << (n % 16)) - 1);
    if (sign && (r.d[(n - 1) / 16] >> ((n - 1) % 16) & 1)) {
        if (n % 16) r.d[len - 1] |= (uint16_t)~((1u << (n % 16)) - 1);
        uint32_t carry = 1; for (uint32_t i = 0; i < len; i++) { uint32_t t = (uint16_t)~r.d[i] + carry; r.d[i] = (uint16_t)t; carry = t >> 16; }
        r.neg = 1;
    }
    return store(J, &r, ret);
}
NATIVE(big_asIntN) { (void)self; return as_n(J, argc, argv, 1, ret); }
NATIVE(big_asUintN) { (void)self; return as_n(J, argc, argv, 0, ret); }

void js_init_bigint(JS *J) {
    J->bigproto = js_obj_new(J, J->objproto, C_OBJECT); if (!J->bigproto) return;
    jobj *c = js_func_native(J, "BigInt", big_ctor, 1); if (!c) return;
    c->ext = 1;
    js_define(J, c, J->a_prototype, jv_fromobj(J->bigproto), PF_RO | PF_DONTENUM | PF_DONTDEL);
    js_define(J, J->bigproto, J->a_constructor, jv_fromobj(c), PF_DONTENUM);
    js_define_cstr(J, J->global, "BigInt", jv_fromobj(c), PF_DONTENUM);
    js_define_native(J, J->bigproto, "toString", big_toString, 0); js_define_native(J, J->bigproto, "toLocaleString", big_toLocaleString, 0);
    js_define_native(J, J->bigproto, "valueOf", big_valueOf, 0);
    js_define_native(J, c, "asIntN", big_asIntN, 2); js_define_native(J, c, "asUintN", big_asUintN, 2);
    js_define(J, J->bigproto, J->sym_tostringtag, jv_fromstr(js_intern_cstr(J, "BigInt")), PF_DONTENUM | PF_RO);
}

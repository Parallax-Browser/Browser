#include "es3_int.h"
#include "../core/unicode.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARG(i) ((i) < argc ? argv[i] : JV_UNDEF)
#define NATIVE(name) static int name(JS *J, jv self, int argc, jv *argv, jv *ret)
typedef struct { uint16_t *p; uint32_t len, cap; } sbuf;
int js_sb_add(sbuf *b, const uint16_t *s, uint32_t n);
int js_sb_adda(sbuf *b, const char *s);

static int this_str(JS *J, jv self, jstr **s) {
    if (JV_TAGOF(self) == JT_UNDEF || JV_TAGOF(self) == JT_NULL) return js_throw(J, 4, "String.prototype method called on null or undefined");
    return js_to_string(J, self, s);
}
static jstr *sub(JS *J, jstr *s, uint32_t a, uint32_t b) { return a == 0 && b == s->len ? s : js_str_new(J, s->s + a, b - a); }
static int ret_str(JS *J, jstr *s, jv *ret) { if (!s) return js_throw(J, -1, "out of memory"); *ret = jv_fromstr(s); return 0; }
static double toint(double d) { return d != d ? 0 : (isinf(d) ? d : trunc(d)); }
static uint32_t clampi(double d, uint32_t len) { d = toint(d); return d < 0 ? 0 : (d > len ? len : (uint32_t)d); }
static int result_buf(JS *J, sbuf *b, jv *ret) { jstr *s = js_str_new(J, b->p, b->len); free(b->p); return ret_str(J, s, ret); }

NATIVE(string_ctor) {
    jstr *s = J->a_empty;
    if (argc && js_to_string(J, argv[0], &s)) return 1;
    if (J->constructing) { jobj *o = jv_obj(self); o->cls = C_STRING; o->prim = jv_fromstr(s); *ret = self; return 0; }
    *ret = jv_fromstr(s); return 0;
}
NATIVE(string_fromCharCode) {
    (void)self; uint16_t *b = malloc((size_t)(argc + 1) * 2); if (!b) return js_throw(J, -1, "out of memory");
    for (int i = 0; i < argc; i++) { double d; if (js_to_number(J, argv[i], &d)) { free(b); return 1; } d = d != d || isinf(d) ? 0 : fmod(trunc(d), 65536.0); if (d < 0) d += 65536; b[i] = (uint16_t)d; }
    jstr *s = js_str_new(J, b, (uint32_t)argc); free(b); return ret_str(J, s, ret);
}
NATIVE(string_toString) {
    (void)argc; (void)argv;
    if (jv_isstr(self)) { *ret = self; return 0; }
    if (jv_isobj(self) && jv_obj(self)->cls == C_STRING) { *ret = jv_obj(self)->prim; return 0; }
    return js_throw(J, 4, "String.prototype.toString called on incompatible receiver");
}
NATIVE(string_charAt) {
    jstr *s; double d; if (this_str(J, self, &s) || js_to_number(J, ARG(0), &d)) return 1;
    d = toint(d); if (d < 0 || d >= s->len) { *ret = jv_fromstr(J->a_empty); return 0; }
    return ret_str(J, js_intern(J, sub(J, s, (uint32_t)d, (uint32_t)d + 1)), ret);
}
NATIVE(string_charCodeAt) {
    jstr *s; double d; if (this_str(J, self, &s) || js_to_number(J, ARG(0), &d)) return 1;
    d = toint(d); *ret = jv_num(d < 0 || d >= s->len ? NAN : s->s[(uint32_t)d]); return 0;
}
NATIVE(string_concat) {
    jstr *s; if (this_str(J, self, &s)) return 1;
    js_push(J, jv_fromstr(s));
    for (int i = 0; i < argc; i++) { jstr *t; if (js_to_string(J, argv[i], &t)) return 1; s = js_str_concat(J, s, t); if (!s) return js_throw(J, 1, "String too long"); J->sp[-1] = jv_fromstr(s); }
    js_pop(J, 1); *ret = jv_fromstr(s); return 0;
}
static int32_t find(const jstr *h, const jstr *n, uint32_t from) {
    if (n->len == 0) return from <= h->len ? (int32_t)from : (int32_t)h->len;
    for (uint32_t i = from; i + n->len <= h->len; i++) if (h->s[i] == n->s[0] && !memcmp(h->s + i, n->s, (size_t)n->len * 2)) return (int32_t)i;
    return -1;
}
NATIVE(string_indexOf) {
    jstr *s, *n; double p; if (this_str(J, self, &s)) return 1; js_push(J, jv_fromstr(s));
    if (js_to_string(J, ARG(0), &n)) return 1;
    js_push(J, jv_fromstr(n));
    if (js_to_number(J, ARG(1), &p)) return 1;
    js_pop(J, 2);
    *ret = jv_num(find(s, n, clampi(p, s->len))); return 0;
}
NATIVE(string_lastIndexOf) {
    jstr *s, *n; double p; if (this_str(J, self, &s)) return 1; js_push(J, jv_fromstr(s));
    if (js_to_string(J, ARG(0), &n)) return 1;
    js_push(J, jv_fromstr(n));
    if (js_to_number(J, ARG(1), &p)) return 1;
    js_pop(J, 2);
    uint32_t start = p != p ? s->len : clampi(p, s->len);
    if (n->len > s->len) { *ret = jv_num(-1); return 0; }
    uint32_t i = start < s->len - n->len ? start : s->len - n->len;
    for (;; i--) { if (!memcmp(s->s + i, n->s, (size_t)n->len * 2)) { *ret = jv_num(i); return 0; } if (!i) break; }
    *ret = jv_num(-1); return 0;
}
NATIVE(string_localeCompare) {
    jstr *s, *t; if (this_str(J, self, &s)) return 1; js_push(J, jv_fromstr(s)); if (js_to_string(J, ARG(0), &t)) return 1; js_pop(J, 1);
    uint32_t m = s->len < t->len ? s->len : t->len;
    for (uint32_t i = 0; i < m; i++) if (s->s[i] != t->s[i]) { *ret = jv_num(s->s[i] < t->s[i] ? -1 : 1); return 0; }
    *ret = jv_num(s->len < t->len ? -1 : s->len > t->len ? 1 : 0); return 0;
}
NATIVE(string_slice) {
    jstr *s; double a, b = 0; if (this_str(J, self, &s) || js_to_number(J, ARG(0), &a)) return 1;
    uint32_t e = s->len; a = toint(a); if (a < 0) { a += s->len; if (a < 0) a = 0; } if (a > s->len) a = s->len;
    if (JV_TAGOF(ARG(1)) != JT_UNDEF) { if (js_to_number(J, ARG(1), &b)) return 1; b = toint(b); if (b < 0) { b += s->len; if (b < 0) b = 0; } if (b > s->len) b = s->len; e = (uint32_t)b; }
    return ret_str(J, (uint32_t)a < e ? sub(J, s, (uint32_t)a, e) : J->a_empty, ret);
}
NATIVE(string_substring) {
    jstr *s; double a, b; if (this_str(J, self, &s) || js_to_number(J, ARG(0), &a)) return 1;
    uint32_t x = clampi(a, s->len), y = s->len;
    if (JV_TAGOF(ARG(1)) != JT_UNDEF) { if (js_to_number(J, ARG(1), &b)) return 1; y = clampi(b, s->len); }
    if (x > y) { uint32_t t = x; x = y; y = t; }
    return ret_str(J, sub(J, s, x, y), ret);
}
NATIVE(string_substr) {
    jstr *s; double a, l; if (this_str(J, self, &s) || js_to_number(J, ARG(0), &a)) return 1;
    a = toint(a); if (a < 0) { a += s->len; if (a < 0) a = 0; } if (a > s->len) a = s->len;
    l = s->len - a; if (JV_TAGOF(ARG(1)) != JT_UNDEF) { double d; if (js_to_number(J, ARG(1), &d)) return 1; d = toint(d); l = d < 0 ? 0 : d > l ? l : d; }
    return ret_str(J, l > 0 ? sub(J, s, (uint32_t)a, (uint32_t)(a + l)) : J->a_empty, ret);
}
static int case_map(JS *J, jv self, int upper, jv *ret) {
    jstr *s; if (this_str(J, self, &s)) return 1;
    sbuf b = {0};
    for (uint32_t i = 0; i < s->len; i++) {
        uint32_t c = s->s[i], n = 1;
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < s->len && s->s[i + 1] >= 0xDC00 && s->s[i + 1] < 0xE000) { c = 0x10000 + ((c - 0xD800) << 10) + (s->s[i + 1] - 0xDC00); n = 2; }
        if (upper && c == 0xDF) { js_sb_adda(&b, "SS"); i += n - 1; continue; }
        uint32_t m = upper ? uni_to_upper(c) : uni_to_lower(c);
        if (m >= 0x10000) { m -= 0x10000; uint16_t t[2] = { (uint16_t)(0xD800 + (m >> 10)), (uint16_t)(0xDC00 + (m & 1023)) }; js_sb_add(&b, t, 2); }
        else { uint16_t t = (uint16_t)m; js_sb_add(&b, &t, 1); }
        i += n - 1;
    }
    return result_buf(J, &b, ret);
}
static int trim_ws(uint16_t c) { return (c >= 9 && c <= 13) || c == 32 || c == 0xA0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000 || c == 0xFEFF; }
NATIVE(string_trim) {
    (void)argc; (void)argv; jstr *s; if (this_str(J, self, &s)) return 1;
    uint32_t a = 0, n = s->len;
    while (a < n && trim_ws(s->s[a])) a++;
    while (n > a && trim_ws(s->s[n - 1])) n--;
    return ret_str(J, sub(J, s, a, n), ret);
}
NATIVE(string_toLowerCase) { (void)argc; (void)argv; return case_map(J, self, 0, ret); }
NATIVE(string_toUpperCase) { (void)argc; (void)argv; return case_map(J, self, 1, ret); }

static int to_regexp(JS *J, jv v, jobj **out) {
    if (js_is_regexp(v)) { *out = jv_obj(v); return 0; }
    jv a[1], r;
    if (JV_TAGOF(v) == JT_UNDEF) a[0] = jv_fromstr(J->a_empty); else { jstr *s; if (js_to_string(J, v, &s)) return 1; a[0] = jv_fromstr(s); }
    if (js_construct(J, jv_fromobj(J->ctor_regexp), 1, a, &r)) return 1;
    *out = jv_obj(r); return 0;
}
static int is_global(JS *J, jobj *rx) { jv g; js_get(J, rx, J->a_global, &g); return js_to_boolean(g); }
static int caps_alloc(const jobj *rx, int32_t **caps, uint32_t *n) { *n = 2 * (js_re_ncap(rx->re) + 1); *caps = malloc(*n * sizeof(int32_t)); return *caps != 0; }
NATIVE(string_match) {
    jstr *s; jobj *rx; if (this_str(J, self, &s)) return 1; js_push(J, jv_fromstr(s));
    if (to_regexp(J, ARG(0), &rx)) return 1;
    js_push(J, jv_fromobj(rx));
    int32_t *caps; uint32_t nc; if (!caps_alloc(rx, &caps, &nc)) return js_throw(J, -1, "out of memory");
    int e = 0;
    if (!is_global(J, rx)) {
        jv li; double d; uint32_t start = 0; (void)li; (void)d;
        int r = js_re_exec(J, rx->re, s->s, s->len, start, 0, caps);
        if (r < 0) e = 1; else if (!r) *ret = JV_NULL; else { jobj *a = js_regexp_result(J, rx, s, caps); *ret = a ? jv_fromobj(a) : JV_NULL; }
    } else {
        jobj *arr = js_array_new(J, 0); js_push(J, jv_fromobj(arr)); uint32_t pos = 0, n = 0;
        e = js_put(J, rx, J->a_lastIndex, jv_num(0));
        while (!e && pos <= s->len) {
            int r = js_re_exec(J, rx->re, s->s, s->len, pos, 0, caps);
            if (r < 0) { e = 1; break; } if (!r) break;
            js_put_index(J, arr, n++, jv_fromstr(sub(J, s, (uint32_t)caps[0], (uint32_t)caps[1])));
            pos = (uint32_t)caps[1] == (uint32_t)caps[0] ? (uint32_t)caps[1] + 1 : (uint32_t)caps[1];
        }
        if (!e) *ret = n ? jv_fromobj(arr) : JV_NULL;
        js_pop(J, 1);
    }
    free(caps); js_pop(J, 2); return e;
}
NATIVE(string_search) {
    jstr *s; jobj *rx; if (this_str(J, self, &s)) return 1; js_push(J, jv_fromstr(s));
    if (to_regexp(J, ARG(0), &rx)) return 1;
    js_push(J, jv_fromobj(rx));
    int32_t *caps; uint32_t nc; if (!caps_alloc(rx, &caps, &nc)) return js_throw(J, -1, "out of memory");
    int r = js_re_exec(J, rx->re, s->s, s->len, 0, 0, caps);
    if (r >= 0) *ret = jv_num(r ? caps[0] : -1);
    free(caps); js_pop(J, 2); return r < 0;
}
static int expand_repl(JS *J, jstr *repl, jstr *s, const int32_t *caps, uint32_t ncap, sbuf *out, const struct jre *re) {
    (void)J;
    for (uint32_t i = 0; i < repl->len; i++) {
        uint16_t c = repl->s[i];
        if (c != '$' || i + 1 >= repl->len) { js_sb_add(out, &c, 1); continue; }
        uint16_t d = repl->s[i + 1];
        if (d == '<' && re && js_re_nnames(re)) {
            uint32_t j = i + 2; while (j < repl->len && repl->s[j] != '>') j++;
            if (j < repl->len) {
                for (uint32_t k = 0; k < js_re_nnames(re); k++) {
                    uint32_t len, g; const uint16_t *nm = js_re_name(re, k, &len, &g);
                    if (len == j - i - 2 && !memcmp(nm, repl->s + i + 2, (size_t)len * 2) && caps[2 * g] >= 0) js_sb_add(out, s->s + caps[2 * g], (uint32_t)(caps[2 * g + 1] - caps[2 * g]));
                }
                i = j; continue;
            }
        }
        if (d == '$') { js_sb_add(out, &d, 1); i++; }
        else if (d == '&') { js_sb_add(out, s->s + caps[0], (uint32_t)(caps[1] - caps[0])); i++; }
        else if (d == '`') { js_sb_add(out, s->s, (uint32_t)caps[0]); i++; }
        else if (d == '\'') { js_sb_add(out, s->s + caps[1], s->len - (uint32_t)caps[1]); i++; }
        else if (d >= '0' && d <= '9') {
            uint32_t n = d - '0', used = 1;
            if (i + 2 < repl->len && repl->s[i + 2] >= '0' && repl->s[i + 2] <= '9' && n * 10 + (repl->s[i + 2] - '0') <= ncap) { n = n * 10 + (repl->s[i + 2] - '0'); used = 2; }
            if (n >= 1 && n <= ncap) { if (caps[2 * n] >= 0) js_sb_add(out, s->s + caps[2 * n], (uint32_t)(caps[2 * n + 1] - caps[2 * n])); i += used; }
            else js_sb_add(out, &c, 1);
        } else js_sb_add(out, &c, 1);
    }
    return 1;
}
NATIVE(string_replace) {
    jstr *s; if (this_str(J, self, &s)) return 1; js_push(J, jv_fromstr(s));
    jv rv = ARG(1); jstr *repl = 0; int fn = js_typeof_is_callable(rv);
    if (!fn) { if (js_to_string(J, rv, &repl)) return 1; js_push(J, jv_fromstr(repl)); } else js_push(J, rv);
    sbuf out = {0}; int e = 0;
    if (js_is_regexp(ARG(0))) {
        jobj *rx = jv_obj(argv[0]); js_push(J, argv[0]);
        int32_t *caps; uint32_t nc; if (!caps_alloc(rx, &caps, &nc)) return js_throw(J, -1, "out of memory");
        uint32_t ncap = js_re_ncap(rx->re), pos = 0, last = 0; int g = is_global(J, rx);
        if (g) e = js_put(J, rx, J->a_lastIndex, jv_num(0));
        while (!e && pos <= s->len) {
            int r = js_re_exec(J, rx->re, s->s, s->len, pos, 0, caps);
            if (r < 0) { e = 1; break; } if (!r) break;
            js_sb_add(&out, s->s + last, (uint32_t)caps[0] - last);
            if (fn) {
                jv *base = J->sp; jv res; uint32_t n = ncap + 3;
                js_push(J, jv_fromstr(sub(J, s, (uint32_t)caps[0], (uint32_t)caps[1])));
                for (uint32_t k = 1; k <= ncap; k++) js_push(J, caps[2 * k] < 0 ? JV_UNDEF : jv_fromstr(sub(J, s, (uint32_t)caps[2 * k], (uint32_t)caps[2 * k + 1])));
                js_push(J, jv_num(caps[0])); js_push(J, jv_fromstr(s));
                if (js_re_nnames(rx->re)) {
                    jobj *m = js_regexp_result(J, rx, s, caps); jv gv = JV_UNDEF;
                    if (m && !js_get(J, m, js_intern_cstr(J, "groups"), &gv)) { js_push(J, gv); n++; }
                }
                if (js_call(J, rv, JV_UNDEF, (int)n, base, &res)) { e = 1; J->sp = base; break; }
                js_push(J, res); jstr *rs; if (js_to_string(J, res, &rs)) { e = 1; break; }
                js_sb_add(&out, rs->s, rs->len); J->sp = base;
            } else expand_repl(J, repl, s, caps, ncap, &out, rx->re);
            last = (uint32_t)caps[1];
            pos = (uint32_t)caps[1] == (uint32_t)caps[0] ? (uint32_t)caps[1] + 1 : (uint32_t)caps[1];
            if (!g) break;
        }
        free(caps); js_pop(J, 1);
        if (!e) js_sb_add(&out, s->s + last, s->len - last);
    } else {
        jstr *pat; if (js_to_string(J, ARG(0), &pat)) { e = 1; } else {
            js_push(J, jv_fromstr(pat));
            int32_t at = find(s, pat, 0);
            if (at < 0) js_sb_add(&out, s->s, s->len);
            else {
                js_sb_add(&out, s->s, (uint32_t)at);
                int32_t caps[2] = { at, at + (int32_t)pat->len };
                if (fn) {
                    jv a[3] = { jv_fromstr(pat), jv_num(at), jv_fromstr(s) }, res; jstr *rs;
                    if (js_call(J, rv, JV_UNDEF, 3, a, &res) || (js_push(J, res), js_to_string(J, res, &rs))) e = 1; else js_sb_add(&out, rs->s, rs->len);
                } else expand_repl(J, repl, s, caps, 0, &out, 0);
                js_sb_add(&out, s->s + caps[1], s->len - (uint32_t)caps[1]);
            }
            js_pop(J, 1);
        }
    }
    js_pop(J, 2);
    if (e) { free(out.p); return 1; }
    return result_buf(J, &out, ret);
}
NATIVE(string_split) {
    jstr *s; if (this_str(J, self, &s)) return 1; js_push(J, jv_fromstr(s));
    jobj *A = js_array_new(J, 0); js_push(J, jv_fromobj(A)); *ret = jv_fromobj(A);
    uint32_t lim = 0xFFFFFFFFu, n = 0;
    if (JV_TAGOF(ARG(1)) != JT_UNDEF) { double d; if (js_to_number(J, argv[1], &d)) return 1; d = d != d || isinf(d) ? 0 : fmod(trunc(d), 4294967296.0); if (d < 0) d += 4294967296.0; lim = (uint32_t)d; }
    jv sepv = ARG(0);
    if (JV_TAGOF(sepv) == JT_UNDEF) { if (lim) js_put_index(J, A, 0, jv_fromstr(s)); js_pop(J, 2); return 0; }
    if (!lim) { js_pop(J, 2); return 0; }
    int e = 0;
    if (js_is_regexp(sepv)) {
        jobj *rx = jv_obj(sepv); js_push(J, sepv);
        int32_t *caps; uint32_t nc; if (!caps_alloc(rx, &caps, &nc)) return js_throw(J, -1, "out of memory");
        uint32_t ncap = js_re_ncap(rx->re);
        if (!s->len) { int r = js_re_exec(J, rx->re, s->s, 0, 0, 1, caps); if (r < 0) e = 1; else if (!r) js_put_index(J, A, 0, jv_fromstr(s)); }
        else {
            uint32_t p = 0, q = 0;
            while (!e && q < s->len) {
                int r = js_re_exec(J, rx->re, s->s, s->len, q, 1, caps);
                if (r < 0) { e = 1; break; }
                if (!r || (uint32_t)caps[1] == p || (uint32_t)caps[1] > s->len) { q++; continue; }
                uint32_t end = (uint32_t)caps[1];
                js_put_index(J, A, n++, jv_fromstr(sub(J, s, p, q))); if (n == lim) goto done;
                for (uint32_t k = 1; k <= ncap; k++) { js_put_index(J, A, n++, caps[2 * k] < 0 ? JV_UNDEF : jv_fromstr(sub(J, s, (uint32_t)caps[2 * k], (uint32_t)caps[2 * k + 1]))); if (n == lim) goto done; }
                p = end; q = p;
            }
            if (!e) js_put_index(J, A, n++, jv_fromstr(sub(J, s, p, s->len)));
        }
    done:
        free(caps); js_pop(J, 1);
    } else {
        jstr *sep; if (js_to_string(J, sepv, &sep)) return 1; js_push(J, jv_fromstr(sep));
        if (!s->len) { if (sep->len) js_put_index(J, A, 0, jv_fromstr(s)); }
        else if (!sep->len) { for (uint32_t i = 0; i < s->len && n < lim; i++) js_put_index(J, A, n++, jv_fromstr(js_intern(J, sub(J, s, i, i + 1)))); }
        else {
            uint32_t p = 0; int32_t at;
            while ((at = find(s, sep, p)) >= 0) { js_put_index(J, A, n++, jv_fromstr(sub(J, s, p, (uint32_t)at))); if (n == lim) goto out; p = (uint32_t)at + sep->len; }
            js_put_index(J, A, n++, jv_fromstr(sub(J, s, p, s->len)));
        }
    out:
        js_pop(J, 1);
    }
    js_pop(J, 2); return e;
}

static int html_wrap(JS *J, jv self, jv attrv, const char *tag, const char *attr, jv *ret) {
    jstr *s; if (this_str(J, self, &s)) return 1; js_push(J, jv_fromstr(s));
    sbuf b = {0}; js_sb_adda(&b, "<"); js_sb_adda(&b, tag);
    if (attr) {
        jstr *a; if (js_to_string(J, attrv, &a)) { free(b.p); return 1; }
        js_sb_adda(&b, " "); js_sb_adda(&b, attr); js_sb_adda(&b, "=\"");
        for (uint32_t i = 0; i < a->len; i++) { if (a->s[i] == '"') js_sb_adda(&b, "&quot;"); else js_sb_add(&b, a->s + i, 1); }
        js_sb_adda(&b, "\"");
    }
    js_sb_adda(&b, ">"); js_sb_add(&b, s->s, s->len); js_sb_adda(&b, "</"); js_sb_adda(&b, tag); js_sb_adda(&b, ">");
    js_pop(J, 1); return result_buf(J, &b, ret);
}
#define HTMLM(name, tag, attr) NATIVE(string_##name) { return html_wrap(J, self, ARG(0), tag, attr, ret); }
HTMLM(anchor, "a", "name") HTMLM(big, "big", 0) HTMLM(blink, "blink", 0) HTMLM(bold, "b", 0) HTMLM(fixed, "tt", 0)
HTMLM(fontcolor, "font", "color") HTMLM(fontsize, "font", "size") HTMLM(italics, "i", 0) HTMLM(link, "a", "href")
HTMLM(small, "small", 0) HTMLM(strike, "strike", 0) HTMLM(sub, "sub", 0) HTMLM(sup, "sup", 0)

void js_init_string(JS *J) {
    J->strproto = js_obj_new(J, J->objproto, C_STRING); J->strproto->prim = jv_fromstr(J->a_empty);
    jobj *c = js_func_native(J, "String", string_ctor, 1); c->ext = 1;
    js_define(J, c, J->a_prototype, jv_fromobj(J->strproto), PF_RO | PF_DONTENUM | PF_DONTDEL);
    js_define(J, J->strproto, J->a_constructor, jv_fromobj(c), PF_DONTENUM);
    js_define_cstr(J, J->global, "String", jv_fromobj(c), PF_DONTENUM);
    js_define_native(J, c, "fromCharCode", string_fromCharCode, 1);
    jobj *P = J->strproto;
    #define SM(n, a) js_define_native(J, P, #n, string_##n, a)
    SM(toString, 0); js_define_native(J, P, "valueOf", string_toString, 0); SM(charAt, 1); SM(charCodeAt, 1); SM(concat, 1); SM(indexOf, 1);
    SM(lastIndexOf, 1); SM(localeCompare, 1); SM(match, 1); SM(replace, 2); SM(search, 1); SM(slice, 2); SM(split, 2); SM(substring, 2);
    SM(substr, 2); SM(trim, 0); SM(toLowerCase, 0); SM(toUpperCase, 0);
    js_define_native(J, P, "toLocaleLowerCase", string_toLowerCase, 0); js_define_native(J, P, "toLocaleUpperCase", string_toUpperCase, 0);
    SM(anchor, 1); SM(big, 0); SM(blink, 0); SM(bold, 0); SM(fixed, 0); SM(fontcolor, 1); SM(fontsize, 1); SM(italics, 0); SM(link, 1);
    SM(small, 0); SM(strike, 0); SM(sub, 0); SM(sup, 0);
}

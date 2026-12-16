#include "es3_int.h"
#include "../core/unicode.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARG(i) ((i) < argc ? argv[i] : JV_UNDEF)
#define NATIVE(name) static int name(JS *J, jv self, int argc, jv *argv, jv *ret)
enum { R_EMPTY, R_CHAR, R_ANY, R_CLASS, R_SEQ, R_ALT, R_GROUP, R_BACKREF, R_REP, R_BOL, R_EOL, R_WORDB, R_NWORDB, R_LOOK, R_BEHIND };
typedef struct rn {
    uint8_t t, greedy, neg; uint32_t ch; int32_t min, max; uint32_t idx, lo, hi;
    struct rn *a, *next, *gc;
} rn;
typedef struct { uint32_t n, cap; uint32_t *r; int neg; uint32_t gc, ngc; int has_ngc; } rclass;
typedef struct jre {
    rn *root, *all; uint32_t ncap; int icase, ml;
    rclass *cls; uint32_t ncls;
    int dotall, sticky, uni;
    struct gname { uint16_t *s; uint32_t len, idx; } *names; uint32_t nnames;
    uint16_t *text; uint32_t ntext; uint8_t flagbits;
} jre;

typedef struct { JS *J; const uint16_t *src; uint32_t n, i, ngroups, ncap; jre *re; char *err; size_t errcap; int bad; } RP;
static long name_find(const jre *re, const uint16_t *s, uint32_t n) {
    for (uint32_t i = 0; i < re->nnames; i++) if (re->names[i].len == n && !memcmp(re->names[i].s, s, (size_t)n * 2)) return (long)i;
    return -1;
}
static int perr(RP *p, const char *m) { if (!p->bad) { p->bad = 1; snprintf(p->err, p->errcap, "%s", m); } return 1; }
static rn *rnew(RP *p, int t) {
    rn *n = calloc(1, sizeof *n); if (!n) { perr(p, "out of memory"); return 0; }
    n->t = (uint8_t)t; n->gc = p->re->all; p->re->all = n; return n;
}
static int is_lt(uint32_t c) { return c == 10 || c == 13 || c == 0x2028 || c == 0x2029; }
static int is_word(uint32_t c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }
static int hx(uint32_t c) { return c >= '0' && c <= '9' ? (int)c - '0' : c >= 'a' && c <= 'f' ? (int)c - 'a' + 10 : c >= 'A' && c <= 'F' ? (int)c - 'A' + 10 : -1; }
static uint32_t canon(uint32_t c) { uint32_t u = uni_to_upper(c); if (u > 0xFFFF || (c >= 128 && u < 128)) return c; return u; }

static void cls_add(rclass *c, uint32_t lo, uint32_t hi) {
    if (c->n == c->cap) { uint32_t cap = c->cap ? c->cap * 2 : 8, *q = realloc(c->r, (size_t)cap * 2 * sizeof *q); if (!q) return; c->r = q; c->cap = cap; }
    c->r[c->n * 2] = lo; c->r[c->n * 2 + 1] = hi; c->n++;
}
static int cls_cmp(const void *a, const void *b) { uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b; return x < y ? -1 : x > y; }
static void cls_finish(rclass *c) {
    if (c->n < 2) return;
    qsort(c->r, c->n, 2 * sizeof *c->r, cls_cmp);
    uint32_t w = 0;
    for (uint32_t i = 1; i < c->n; i++) {
        if (c->r[2 * i] <= c->r[2 * w + 1] + 1) { if (c->r[2 * i + 1] > c->r[2 * w + 1]) c->r[2 * w + 1] = c->r[2 * i + 1]; }
        else { w++; c->r[2 * w] = c->r[2 * i]; c->r[2 * w + 1] = c->r[2 * i + 1]; }
    }
    c->n = w + 1;
}
static void cls_add_not(rclass *c, const uint32_t *r, size_t n) {
    uint32_t prev = 0;
    for (size_t i = 0; i < n; i++) { if (r[2 * i] > prev) cls_add(c, prev, r[2 * i] - 1); prev = r[2 * i + 1] + 1; }
    if (prev <= 0x10FFFF) cls_add(c, prev, 0x10FFFF);
}
static void cls_builtin(rclass *c, int kind, int negate) {
    static const uint32_t D[] = { '0', '9' }, W[] = { '0', '9', 'A', 'Z', '_', '_', 'a', 'z' },
        S[] = { 9, 13, 32, 32, 0xA0, 0xA0, 0x1680, 0x1680, 0x2000, 0x200A, 0x2028, 0x2029, 0x202F, 0x202F, 0x205F, 0x205F, 0x3000, 0x3000, 0xFEFF, 0xFEFF };
    const uint32_t *r = kind == 'd' ? D : kind == 's' ? S : W; size_t n = (kind == 'd' ? sizeof D : kind == 's' ? sizeof S : sizeof W) / 8;
    if (!negate) { for (size_t i = 0; i < n; i++) cls_add(c, r[2 * i], r[2 * i + 1]); return; }
    cls_add_not(c, r, n);
}
static int cls_has(const rclass *c, uint32_t ch) {
    uint32_t lo = 0, hi = c->n;
    while (lo < hi) { uint32_t m = (lo + hi) / 2; if (ch < c->r[2 * m]) hi = m; else if (ch > c->r[2 * m + 1]) lo = m + 1; else return 1; }
    if (c->gc || c->has_ngc) { uint32_t bit = 1u << uni_category(ch); if (c->gc & bit) return 1; if (c->has_ngc && !(c->ngc & bit)) return 1; }
    return 0;
}

static rn *disj(RP *p);
static uint32_t pattern_char(RP *p) {
    uint32_t c = p->src[p->i++];
    if (p->re->uni && c >= 0xD800 && c < 0xDC00 && p->i < p->n && p->src[p->i] >= 0xDC00 && p->src[p->i] < 0xE000) c = 0x10000 + ((c - 0xD800) << 10) + (p->src[p->i++] - 0xDC00);
    return c;
}
static int peek(RP *p) { return p->i < p->n ? p->src[p->i] : -1; }
static int parse_int(RP *p, int32_t *out) {
    uint32_t st = p->i; int64_t v = 0;
    while (p->i < p->n && p->src[p->i] >= '0' && p->src[p->i] <= '9') { v = v * 10 + (p->src[p->i++] - '0'); if (v > 0x7FFFFFFF) v = 0x7FFFFFFF; }
    *out = (int32_t)v; return p->i > st;
}
static int char_escape(RP *p, uint32_t *out, int inclass) {
    uint32_t c = p->src[p->i++];
    switch (c) {
    case 't': *out = 9; return 1; case 'n': *out = 10; return 1; case 'v': *out = 11; return 1; case 'f': *out = 12; return 1; case 'r': *out = 13; return 1;
    case 'b': if (inclass) { *out = 8; return 1; } break;
    case 'c': if (p->i < p->n && ((p->src[p->i] | 32) >= 'a' && (p->src[p->i] | 32) <= 'z')) { *out = p->src[p->i++] % 32; return 1; } p->i--; *out = '\\'; return 1;
    case 'x': case 'u': {
        if (c == 'u' && p->re->uni && p->i < p->n && p->src[p->i] == '{') {
            uint32_t j = p->i + 1, v = 0; while (j < p->n && hx(p->src[j]) >= 0 && v <= 0x10FFFF) v = v * 16 + (uint32_t)hx(p->src[j++]);
            if (j < p->n && p->src[j] == '}') { p->i = j + 1; *out = v > 0x10FFFF ? 0xFFFD : v; return 1; }
        }
        int cnt = c == 'x' ? 2 : 4, v = 0, k = 0;
        for (; k < cnt && p->i + (uint32_t)k < p->n && hx(p->src[p->i + k]) >= 0; k++) v = v * 16 + hx(p->src[p->i + k]);
        if (k == cnt) { p->i += (uint32_t)cnt; *out = (uint32_t)v; return 1; }
        *out = c; return 1; }
    case '0': if (!(p->i < p->n && p->src[p->i] >= '0' && p->src[p->i] <= '9')) { *out = 0; return 1; }
        __attribute__((fallthrough));
    case '1': case '2': case '3': case '4': case '5': case '6': case '7': {
        uint32_t v = c - '0', mx = c <= '3' ? 2 : 1;
        while (mx-- && p->i < p->n && p->src[p->i] >= '0' && p->src[p->i] <= '7') v = v * 8 + (p->src[p->i++] - '0');
        *out = v; return 1; }
    default: break;
    }
    *out = c; return 1;
}
static int cls_property(RP *p, rclass *c, int negate);
static rn *parse_class(RP *p) {
    rn *n = rnew(p, R_CLASS); if (!n) return 0;
    jre *re = p->re; re->cls = realloc(re->cls, (re->ncls + 1) * sizeof(rclass));
    rclass *c = &re->cls[re->ncls]; memset(c, 0, sizeof *c); n->idx = re->ncls++;
    if (peek(p) == '^') { c->neg = 1; p->i++; }
    for (;;) {
        if (p->i >= p->n) { perr(p, "Unterminated character class"); return 0; }
        if (p->src[p->i] == ']') { p->i++; break; }
        uint32_t lo; int isclass = 0;
        if (p->src[p->i] == '\\' && p->i + 1 < p->n) {
            p->i++; uint32_t e = p->src[p->i];
            if (e == 'd' || e == 's' || e == 'w' || e == 'D' || e == 'S' || e == 'W') { p->i++; cls_builtin(c, (int)(e | 32), e < 'a'); isclass = 1; lo = 0; }
            else if (p->re->uni && (e == 'p' || e == 'P') && (p->i++, cls_property(p, c, e == 'P'))) { isclass = 1; lo = 0; }
            else char_escape(p, &lo, 1);
        } else lo = pattern_char(p);
        if (isclass) { if (peek(p) == '-' && p->i + 1 < p->n && p->src[p->i + 1] != ']') { cls_add(c, '-', '-'); p->i++; } continue; }
        if (peek(p) == '-' && p->i + 1 < p->n && p->src[p->i + 1] != ']') {
            uint32_t save = p->i; p->i++; uint32_t hi;
            if (p->src[p->i] == '\\' && p->i + 1 < p->n) {
                p->i++; uint32_t e = p->src[p->i];
                if (e == 'd' || e == 's' || e == 'w' || e == 'D' || e == 'S' || e == 'W') { p->i = save; cls_add(c, lo, lo); continue; }
                char_escape(p, &hi, 1);
            } else hi = pattern_char(p);
            if (hi < lo) { perr(p, "Range out of order in character class"); return 0; }
            cls_add(c, lo, hi);
        } else cls_add(c, lo, lo);
    }
    cls_finish(c);
    return n;
}
static uint32_t gc_mask(const char *v) {
    static const struct { const char *s, *l; uint32_t mask; } G[] = {
        #define B(x) (1u << UNI_##x)
        {"C","Other",B(Cn)|B(Cc)|B(Cf)|B(Cs)|B(Co)}, {"Cc","Control",B(Cc)}, {"Cf","Format",B(Cf)}, {"Cn","Unassigned",B(Cn)}, {"Co","Private_Use",B(Co)}, {"Cs","Surrogate",B(Cs)},
        {"L","Letter",B(Lu)|B(Ll)|B(Lt)|B(Lm)|B(Lo)}, {"LC","Cased_Letter",B(Lu)|B(Ll)|B(Lt)}, {"Ll","Lowercase_Letter",B(Ll)}, {"Lm","Modifier_Letter",B(Lm)}, {"Lo","Other_Letter",B(Lo)}, {"Lt","Titlecase_Letter",B(Lt)}, {"Lu","Uppercase_Letter",B(Lu)},
        {"M","Mark",B(Mn)|B(Mc)|B(Me)}, {"Combining_Mark","Combining_Mark",B(Mn)|B(Mc)|B(Me)}, {"Mc","Spacing_Mark",B(Mc)}, {"Me","Enclosing_Mark",B(Me)}, {"Mn","Nonspacing_Mark",B(Mn)},
        {"N","Number",B(Nd)|B(Nl)|B(No)}, {"Nd","Decimal_Number",B(Nd)}, {"digit","digit",B(Nd)}, {"Nl","Letter_Number",B(Nl)}, {"No","Other_Number",B(No)},
        {"P","Punctuation",B(Pc)|B(Pd)|B(Ps)|B(Pe)|B(Pi)|B(Pf)|B(Po)}, {"punct","punct",B(Pc)|B(Pd)|B(Ps)|B(Pe)|B(Pi)|B(Pf)|B(Po)}, {"Pc","Connector_Punctuation",B(Pc)}, {"Pd","Dash_Punctuation",B(Pd)}, {"Pe","Close_Punctuation",B(Pe)}, {"Pf","Final_Punctuation",B(Pf)}, {"Pi","Initial_Punctuation",B(Pi)}, {"Po","Other_Punctuation",B(Po)}, {"Ps","Open_Punctuation",B(Ps)},
        {"S","Symbol",B(Sm)|B(Sc)|B(Sk)|B(So)}, {"Sc","Currency_Symbol",B(Sc)}, {"Sk","Modifier_Symbol",B(Sk)}, {"Sm","Math_Symbol",B(Sm)}, {"So","Other_Symbol",B(So)},
        {"Z","Separator",B(Zs)|B(Zl)|B(Zp)}, {"Zl","Line_Separator",B(Zl)}, {"Zp","Paragraph_Separator",B(Zp)}, {"Zs","Space_Separator",B(Zs)} };
        #undef B
    for (size_t i = 0; i < sizeof G / sizeof *G; i++) if (!strcmp(v, G[i].s) || !strcmp(v, G[i].l)) return G[i].mask;
    return 0;
}
static void cls_range_cb(void *ctx, uint32_t lo, uint32_t hi) { cls_add(ctx, lo, hi); }
static int cls_property(RP *p, rclass *c, int negate) {
    char nm[80]; uint32_t l = 0, j = p->i;
    if (j >= p->n || p->src[j] != '{') return 0;
    for (j++; j < p->n && p->src[j] != '}' && l < sizeof nm - 1 && p->src[j] < 128; j++) nm[l++] = (char)p->src[j];
    if (j >= p->n || p->src[j] != '}') return 0;
    nm[l] = 0; p->i = j + 1;
    char *v = strchr(nm, '='); int prop = -1; uint32_t mask = 0;
    if (v) {
        *v++ = 0;
        if (!strcmp(nm, "General_Category") || !strcmp(nm, "gc")) mask = gc_mask(v);
        else if (!strcmp(nm, "Script") || !strcmp(nm, "sc")) prop = uni_prop_find(v, UP_SCRIPT);
        else if (!strcmp(nm, "Script_Extensions") || !strcmp(nm, "scx")) prop = uni_prop_find(v, UP_SCRIPTX);
    } else if (!(mask = gc_mask(nm))) prop = uni_prop_find(nm, UP_BINARY);
    if (!mask && prop < 0 && !strcmp(nm, "Assigned")) { mask = 1u << UNI_Cn; negate = !negate; }
    if (mask) {
        if (!negate) c->gc |= mask; else { c->ngc = c->has_ngc ? c->ngc & mask : mask; c->has_ngc = 1; }
        return 1;
    }
    if (prop < 0) { perr(p, "Invalid property name"); return 0; }
    if (!negate) { uni_prop_ranges(prop, cls_range_cb, c); return 1; }
    rclass t; memset(&t, 0, sizeof t); uni_prop_ranges(prop, cls_range_cb, &t); cls_add_not(c, t.r, t.n); free(t.r); return 1;
}
static rn *atom(RP *p) {
    uint32_t c = p->src[p->i];
    rn *n;
    switch (c) {
    case '.': p->i++; return rnew(p, R_ANY);
    case '[': p->i++; return parse_class(p);
    case '(': {
        p->i++;
        int cap = 1, look = 0, neg = 0, behind = 0;
        if (peek(p) == '?') {
            if (p->i + 1 < p->n && p->src[p->i + 1] == ':') { cap = 0; p->i += 2; }
            else if (p->i + 1 < p->n && (p->src[p->i + 1] == '=' || p->src[p->i + 1] == '!')) { cap = 0; look = 1; neg = p->src[p->i + 1] == '!'; p->i += 2; }
            else if (p->i + 2 < p->n && p->src[p->i + 1] == '<' && (p->src[p->i + 2] == '=' || p->src[p->i + 2] == '!')) { cap = 0; behind = 1; neg = p->src[p->i + 2] == '!'; p->i += 3; }
            else if (p->i + 1 < p->n && p->src[p->i + 1] == '<') {
                uint32_t st = p->i + 2, j = st; while (j < p->n && p->src[j] != '>') j++;
                if (j >= p->n || j == st || name_find(p->re, p->src + st, j - st) >= 0) { perr(p, "Invalid capture group name"); return 0; }
                jre *re = p->re; void *nn = realloc(re->names, (re->nnames + 1) * sizeof *re->names); uint16_t *nm = malloc((size_t)(j - st) * 2);
                if (!nn || !nm) { free(nm); perr(p, "out of memory"); return 0; }
                re->names = nn; memcpy(nm, p->src + st, (size_t)(j - st) * 2);
                re->names[re->nnames].s = nm; re->names[re->nnames].len = j - st; re->names[re->nnames].idx = p->ncap + 1; re->nnames++;
                p->i = j + 1;
            }
            else { perr(p, "Invalid group"); return 0; }
        }
        uint32_t idx = 0, lo = p->ncap + 1;
        if (cap) idx = ++p->ncap;
        rn *d = disj(p); if (!d) return 0;
        if (peek(p) != ')') { perr(p, "Unterminated group"); return 0; }
        p->i++;
        n = rnew(p, behind ? R_BEHIND : look ? R_LOOK : cap ? R_GROUP : R_SEQ); if (!n) return 0;
        n->a = d; n->idx = idx; n->neg = (uint8_t)neg; n->lo = lo; n->hi = p->ncap;
        if (!cap && !look && !behind) { n->t = R_SEQ; n->a = d; }
        return n; }
    case ')': perr(p, "Unmatched ')'"); return 0;
    case '*': case '+': case '?': perr(p, "Nothing to repeat"); return 0;
    case '\\': {
        p->i++; if (p->i >= p->n) { perr(p, "\\ at end of pattern"); return 0; }
        uint32_t e = p->src[p->i];
        if (e == 'd' || e == 's' || e == 'w' || e == 'D' || e == 'S' || e == 'W') {
            p->i++; n = rnew(p, R_CLASS); if (!n) return 0;
            jre *re = p->re; re->cls = realloc(re->cls, (re->ncls + 1) * sizeof(rclass));
            rclass *k = &re->cls[re->ncls]; memset(k, 0, sizeof *k); n->idx = re->ncls++;
            cls_builtin(k, (int)(e | 32), e < 'a'); cls_finish(k); return n;
        }
        if (p->re->uni && (e == 'p' || e == 'P')) {
            p->i++; jre *re = p->re; re->cls = realloc(re->cls, (re->ncls + 1) * sizeof(rclass));
            rclass *k = &re->cls[re->ncls]; memset(k, 0, sizeof *k);
            if (cls_property(p, k, e == 'P')) { cls_finish(k); n = rnew(p, R_CLASS); if (n) n->idx = re->ncls++; return n; }
            perr(p, "Invalid property name"); return 0;
        }
        if (e == 'k' && p->i + 1 < p->n && p->src[p->i + 1] == '<' && (p->re->nnames || p->re->uni)) {
            uint32_t st = p->i + 2, j = st; while (j < p->n && p->src[j] != '>') j++;
            long at = j < p->n ? name_find(p->re, p->src + st, j - st) : -1;
            if (at < 0) { perr(p, "Invalid named reference"); return 0; }
            p->i = j + 1; n = rnew(p, R_BACKREF); if (n) n->idx = p->re->names[at].idx; return n;
        }
        if (e == 'b' || e == 'B') { p->i++; return rnew(p, e == 'b' ? R_WORDB : R_NWORDB); }
        if (e >= '1' && e <= '9') {
            uint32_t st = p->i; int32_t v; parse_int(p, &v);
            if ((uint32_t)v <= p->ngroups) { n = rnew(p, R_BACKREF); if (n) n->idx = (uint32_t)v; return n; }
            p->i = st;
        }
        uint32_t ch; char_escape(p, &ch, 0);
        n = rnew(p, R_CHAR); if (n) n->ch = ch; return n; }
    case '^': p->i++; return rnew(p, R_BOL);
    case '$': p->i++; return rnew(p, R_EOL);
    default: c = pattern_char(p); n = rnew(p, R_CHAR); if (n) n->ch = c; return n;
    }
}
static rn *term(RP *p) {
    uint32_t before_caps = p->ncap;
    rn *a = atom(p); if (!a) return 0;
    int quantifiable = a->t != R_BEHIND && a->t != R_BOL && a->t != R_EOL && a->t != R_WORDB && a->t != R_NWORDB;
    int32_t mn, mx; int q = 0;
    uint32_t c = p->i < p->n ? p->src[p->i] : 0;
    if (c == '*') { mn = 0; mx = -1; q = 1; p->i++; } else if (c == '+') { mn = 1; mx = -1; q = 1; p->i++; } else if (c == '?') { mn = 0; mx = 1; q = 1; p->i++; }
    else if (c == '{') {
        uint32_t save = p->i; p->i++;
        if (parse_int(p, &mn)) {
            if (peek(p) == '}') { mx = mn; p->i++; q = 1; }
            else if (peek(p) == ',') { p->i++; if (peek(p) == '}') { mx = -1; p->i++; q = 1; } else if (parse_int(p, &mx) && peek(p) == '}') { p->i++; q = 1; } }
        }
        if (!q) p->i = save;
        if (q && mx >= 0 && mx < mn) { perr(p, "numbers out of order in {} quantifier"); return 0; }
    }
    if (!q) return a;
    if (!quantifiable) { perr(p, "Nothing to repeat"); return 0; }
    rn *r = rnew(p, R_REP); if (!r) return 0;
    r->a = a; r->min = mn; r->max = mx; r->greedy = 1;
    if (peek(p) == '?') { r->greedy = 0; p->i++; }
    r->lo = before_caps + 1; r->hi = p->ncap;
    return r;
}
static rn *alt1(RP *p) {
    rn *seq = rnew(p, R_SEQ); if (!seq) return 0;
    rn **tail = &seq->a; uint32_t lo = p->ncap + 1;
    while (p->i < p->n && p->src[p->i] != '|' && p->src[p->i] != ')') {
        rn *t = term(p); if (!t) return 0;
        *tail = t; tail = &t->next;
    }
    seq->lo = lo; seq->hi = p->ncap;
    return seq;
}
static rn *disj(RP *p) {
    uint32_t lo = p->ncap + 1;
    rn *first = alt1(p); if (!first) return 0;
    if (peek(p) != '|') { return first; }
    rn *alt = rnew(p, R_ALT); if (!alt) return 0;
    alt->a = first; rn **tail = &first->next;
    while (peek(p) == '|') { p->i++; rn *a = alt1(p); if (!a) return 0; *tail = a; tail = &a->next; }
    alt->lo = lo; alt->hi = p->ncap;
    return alt;
}
static void free_re(jre *re) {
    for (rn *n = re->all, *nx; n; n = nx) { nx = n->gc; free(n); }
    for (uint32_t i = 0; i < re->ncls; i++) free(re->cls[i].r);
    for (uint32_t i = 0; i < re->nnames; i++) free(re->names[i].s);
    free(re->names); free(re->cls); free(re->text); free(re);
}
jre *js_re_compile(JS *J, const uint16_t *src, uint32_t len, int icase, int ml, int dotall, int sticky, int uni, char *err, size_t errcap) {
    jre *re = calloc(1, sizeof *re); if (!re) { snprintf(err, errcap, "out of memory"); return 0; }
    re->icase = icase; re->ml = ml; re->dotall = dotall; re->sticky = sticky; re->uni = uni;
    RP p = { J, src, len, 0, 0, 0, re, err, errcap, 0 };
    int depth = 0, incls = 0;
    for (uint32_t i = 0; i < len; i++) {
        if (src[i] == '\\') { i++; continue; }
        if (src[i] == '[') incls = 1; else if (src[i] == ']') incls = 0;
        else if (!incls && src[i] == '(') { if (!(i + 1 < len && src[i + 1] == '?') || (i + 3 < len && src[i + 2] == '<' && src[i + 3] != '=' && src[i + 3] != '!')) p.ngroups++; depth++; }
    }
    (void)depth;
    re->root = disj(&p);
    if (!re->root || p.bad) { free_re(re); return 0; }
    if (p.i < len) { perr(&p, "Unmatched ')'"); free_re(re); return 0; }
    re->ncap = p.ncap; return re;
}
uint32_t js_re_ncap(const jre *re) { return re->ncap; }
uint32_t js_re_nnames(const jre *re) { return re->nnames; }
const uint16_t *js_re_name(const jre *re, uint32_t i, uint32_t *len, uint32_t *group) { *len = re->names[i].len; *group = re->names[i].idx; return re->names[i].s; }
void js_regexp_release(JS *J, jobj *o) { (void)J; if (o->re) { free_re(o->re); o->re = 0; } }

typedef struct M { const uint16_t *s; uint32_t len; int32_t *caps; jre *re; uint32_t steps, depth; int err; } M;
typedef struct K { int (*f)(M *, const struct K *, uint32_t); const struct K *up; const rn *n; uint32_t a, b; } K;
#define RUN(k, pos) ((k)->f(m, (k), (pos)))
static int mat(M *m, const rn *n, uint32_t pos, const K *k);
static int eqc(M *m, uint32_t a, uint32_t b) { return a == b || (m->re->icase && canon(a) == canon(b)); }
static int cls_match(M *m, const rn *n, uint32_t c) {
    const rclass *k = &m->re->cls[n->idx];
    int in = cls_has(k, c);
    if (!in && m->re->icase) in = cls_has(k, canon(c)) || cls_has(k, uni_to_lower(c)) || cls_has(k, uni_to_upper(c));
    return in != k->neg;
}
static int single(M *m, const rn *n, uint32_t pos) {
    if (pos >= m->len) return 0;
    uint32_t c = m->s[pos]; int w = 1;
    if (m->re->uni && c >= 0xD800 && c < 0xDC00 && pos + 1 < m->len && m->s[pos + 1] >= 0xDC00 && m->s[pos + 1] < 0xE000) { c = 0x10000 + ((c - 0xD800) << 10) + (m->s[pos + 1] - 0xDC00); w = 2; }
    switch (n->t) { case R_CHAR: return eqc(m, c, n->ch) ? w : 0; case R_ANY: return m->re->dotall || !is_lt(c) ? w : 0; default: return cls_match(m, n, c) ? w : 0; }
}
static int k_accept(M *m, const K *k, uint32_t pos) { (void)k; m->caps[1] = (int32_t)pos; return 1; }
static int k_true(M *m, const K *k, uint32_t pos) { (void)m; (void)k; (void)pos; return 1; }
static int k_at(M *m, const K *k, uint32_t pos) { (void)m; return pos == k->a; }
static int k_seq(M *m, const K *k, uint32_t pos) {
    if (!k->n) return RUN(k->up, pos);
    K c = { k_seq, k->up, k->n->next, 0, 0 };
    return mat(m, k->n, pos, &c);
}
static int k_group(M *m, const K *k, uint32_t pos) {
    uint32_t i = k->n->idx; int32_t os = m->caps[2 * i], oe = m->caps[2 * i + 1];
    m->caps[2 * i] = (int32_t)k->a; m->caps[2 * i + 1] = (int32_t)pos;
    if (RUN(k->up, pos)) return 1;
    m->caps[2 * i] = os; m->caps[2 * i + 1] = oe; return 0;
}
static int rep_try(M *m, const rn *n, uint32_t count, uint32_t pos, const K *k);
static int k_rep(M *m, const K *k, uint32_t pos) {
    if (k->a > (uint32_t)k->n->min && pos == k->b) return 0;
    return rep_try(m, k->n, k->a, pos, k->up);
}
static int iter(M *m, const rn *n, uint32_t count, uint32_t pos, const K *k) {
    uint32_t lo = n->lo, hi = n->hi, cnt = hi >= lo && lo ? hi - lo + 1 : 0;
    int32_t stack_saved[32], *saved = stack_saved;
    if (cnt) {
        if (cnt > 16) { saved = malloc((size_t)cnt * 8); if (!saved) { m->err = 1; return 0; } }
        memcpy(saved, m->caps + 2 * lo, (size_t)cnt * 8);
        for (uint32_t i = 0; i < cnt * 2; i++) m->caps[2 * lo + i] = -1;
    }
    K c = { k_rep, k, n, count + 1, pos };
    int r = mat(m, n->a, pos, &c);
    if (!r && cnt) memcpy(m->caps + 2 * lo, saved, (size_t)cnt * 8);
    if (saved != stack_saved) free(saved);
    return r;
}
static int rep_try(M *m, const rn *n, uint32_t count, uint32_t pos, const K *k) {
    if (m->err) return 0;
    if (count < (uint32_t)n->min) return iter(m, n, count, pos, k);
    int more = n->max < 0 || count < (uint32_t)n->max;
    if (n->greedy) { if (more && iter(m, n, count, pos, k)) return 1; return m->err ? 0 : RUN(k, pos); }
    if (RUN(k, pos)) return 1;
    return more && !m->err ? iter(m, n, count, pos, k) : 0;
}
static int mat(M *m, const rn *n, uint32_t pos, const K *k) {
    if (m->err) return 0;
    if (++m->steps > 10000000u || m->depth > 6000) { m->err = 1; return 0; }
    m->depth++;
    int r = 0;
    switch (n->t) {
    case R_EMPTY: r = RUN(k, pos); break;
    case R_CHAR: case R_ANY: case R_CLASS: { int w = single(m, n, pos); r = w && RUN(k, pos + (uint32_t)w); break; }
    case R_SEQ: {
        if (!n->a) { r = RUN(k, pos); break; }
        K c = { k_seq, k, n->a->next, 0, 0 }; r = mat(m, n->a, pos, &c); break; }
    case R_ALT: for (const rn *a = n->a; a && !r; a = a->next) { r = mat(m, a, pos, k); if (m->err) break; } break;
    case R_GROUP: {
        K c = { k_group, k, n, pos, 0 };
        int32_t os = m->caps[2 * n->idx], oe = m->caps[2 * n->idx + 1];
        r = mat(m, n->a, pos, &c);
        if (!r) { m->caps[2 * n->idx] = os; m->caps[2 * n->idx + 1] = oe; }
        break; }
    case R_BACKREF: {
        int32_t s = m->caps[2 * n->idx], e = m->caps[2 * n->idx + 1];
        if (s < 0 || e < 0) { r = RUN(k, pos); break; }
        uint32_t l = (uint32_t)(e - s);
        if (pos + l > m->len) break;
        uint32_t i = 0; for (; i < l; i++) if (!eqc(m, m->s[s + i], m->s[pos + i])) break;
        r = i == l && RUN(k, pos + l); break; }
    case R_REP: {
        const rn *ch = n->a;
        if ((ch->t == R_CHAR || ch->t == R_ANY || ch->t == R_CLASS)) {
            uint32_t c = 0, at = pos, mx = n->max < 0 ? 0xFFFFFFFFu : (uint32_t)n->max; int w;
            if (n->greedy) {
                while (c < mx && (w = single(m, ch, at))) { at += (uint32_t)w; c++; }
                if (c < (uint32_t)n->min) break;
                for (;; c--) {
                    if (RUN(k, at)) { r = 1; break; } if (m->err || c == (uint32_t)n->min) break;
                    at -= m->re->uni && at >= pos + 2 && m->s[at - 1] >= 0xDC00 && m->s[at - 1] < 0xE000 && m->s[at - 2] >= 0xD800 && m->s[at - 2] < 0xDC00 ? 2 : 1;
                }
            } else {
                while (c < (uint32_t)n->min) { if (!(w = single(m, ch, at))) goto done; at += (uint32_t)w; c++; }
                for (;;) { if (RUN(k, at)) { r = 1; break; } if (m->err || c >= mx || !(w = single(m, ch, at))) break; at += (uint32_t)w; c++; }
            }
            break;
        }
        r = rep_try(m, n, 0, pos, k); break; }
    case R_BOL: r = (pos == 0 || (m->re->ml && is_lt(m->s[pos - 1]))) && RUN(k, pos); break;
    case R_EOL: r = (pos == m->len || (m->re->ml && is_lt(m->s[pos]))) && RUN(k, pos); break;
    case R_WORDB: case R_NWORDB: {
        int a = pos > 0 && is_word(m->s[pos - 1]), b = pos < m->len && is_word(m->s[pos]);
        r = ((a != b) == (n->t == R_WORDB)) && RUN(k, pos); break; }
    case R_LOOK: {
        uint32_t ncap = m->re->ncap; int32_t stack_saved[64], *saved = stack_saved;
        if (ncap + 1 > 32) saved = malloc((size_t)(ncap + 1) * 8);
        memcpy(saved, m->caps, (size_t)(ncap + 1) * 8);
        K acc = { k_true, 0, 0, 0, 0 };
        int mr = mat(m, n->a, pos, &acc);
        if (n->neg) { memcpy(m->caps, saved, (size_t)(ncap + 1) * 8); r = !mr && !m->err && RUN(k, pos); }
        else { r = mr && RUN(k, pos); if (!r) memcpy(m->caps, saved, (size_t)(ncap + 1) * 8); }
        if (saved != stack_saved) free(saved);
        break; }
    case R_BEHIND: {
        K acc = { k_at, 0, 0, pos, 0 };
        int found = 0;
        for (uint32_t j = pos; ; j--) {
            if (mat(m, n->a, j, &acc)) { found = 1; break; }
            if (m->err || j == 0 || pos - j > 2000) break;
        }
        r = found != n->neg && !m->err && RUN(k, pos);
        break; }
    }
done:
    m->depth--;
    return r;
}
int js_re_exec(JS *J, jre *re, const uint16_t *s, uint32_t len, uint32_t start, int anchored, int32_t *caps) {
    M m = { s, len, caps, re, 0, 0, 0 };
    if (re->sticky) anchored = 1;
    uint32_t last = anchored ? start : len;
    for (uint32_t i = start; i <= last && i <= len; i++) {
        if (re->uni && !anchored && i > start && i < len && s[i] >= 0xDC00 && s[i] < 0xE000 && s[i - 1] >= 0xD800 && s[i - 1] < 0xDC00) continue;
        for (uint32_t k = 0; k < 2 * (re->ncap + 1); k++) caps[k] = -1;
        caps[0] = (int32_t)i;
        K acc = { k_accept, 0, 0, 0, 0 };
        if (mat(&m, re->root, i, &acc)) return 1;
        if (m.err) { js_throw(J, 1, "RegExp too complex or backtracking limit exceeded"); return -1; }
    }
    return 0;
}

int js_is_regexp(jv v) { return jv_isobj(v) && jv_obj(v)->cls == C_REGEXP; }
static int rx_init(JS *J, jobj *o, jstr *src, jstr *flags) {
    static const char known[] = "dgimsuvy";
    int f[8] = { 0 };
    for (uint32_t k = 0; k < flags->len; k++) {
        const char *at = flags->s[k] && flags->s[k] < 128 ? strchr(known, (char)flags->s[k]) : 0;
        if (!at || f[at - known]) return js_throw(J, 3, "Invalid regular expression flags");
        f[at - known] = 1;
    }
    int g = f[1], i = f[2], mline = f[3], dotall = f[4], uni = f[5] || f[6], sticky = f[7];
    char err[120];
    jre *re = js_re_compile(J, src->s, src->len, i, mline, dotall, sticky, uni, err, sizeof err);
    if (!re) {
        char b[100]; uint32_t l = js_str_to_utf8(src, b, sizeof b - 1); b[l < sizeof b - 1 ? l : sizeof b - 1] = 0;
        return js_throw(J, 3, "Invalid regular expression: /%s/: %s", b, err);
    }
    if (o->re) js_regexp_release(J, o);
    o->re = re;
    re->text = malloc((size_t)(src->len + 1) * 2); if (!re->text) return js_throw(J, -1, "out of memory");
    memcpy(re->text, src->s, (size_t)src->len * 2); re->ntext = src->len;
    for (int k = 0; k < 8; k++) if (f[k]) re->flagbits |= (uint8_t)(1u << k);
    js_define(J, o, J->a_lastIndex, jv_num(0), PF_DONTENUM | PF_DONTDEL);
    return 0;
}
NATIVE(regexp_ctor) {
    jv pat = ARG(0), fl = ARG(1); jstr *src, *flags = J->a_empty;
    if (js_is_regexp(pat)) {
        if (!J->constructing && JV_TAGOF(fl) == JT_UNDEF) { *ret = pat; return 0; }
        jobj *o = jv_obj(pat); jv s, fv; js_get(J, o, J->a_source, &s); js_get(J, o, js_intern_cstr(J, "flags"), &fv);
        src = jv_str(s); flags = jv_isstr(fv) ? jv_str(fv) : J->a_empty;
        if (JV_TAGOF(fl) != JT_UNDEF && js_to_string(J, fl, &flags)) return 1;
    } else {
        if (JV_TAGOF(pat) == JT_UNDEF) src = J->a_empty; else if (js_to_string(J, pat, &src)) return 1;
        js_push(J, jv_fromstr(src));
        if (JV_TAGOF(fl) != JT_UNDEF && js_to_string(J, fl, &flags)) return 1;
        js_pop(J, 1);
    }
    jobj *o;
    if (J->constructing && jv_isobj(self)) { o = jv_obj(self); o->cls = C_REGEXP; }
    else { o = js_obj_new(J, J->regproto, C_REGEXP); if (!o) return js_throw(J, -1, "out of memory"); }
    js_push(J, jv_fromobj(o));
    int e = rx_init(J, o, src, flags);
    js_pop(J, 1);
    *ret = jv_fromobj(o); return e;
}
jobj *js_regexp_groups(JS *J, jobj *rx, jobj *a) {
    jobj *g = js_obj_new(J, 0, C_OBJECT); if (!g) return 0;
    js_push(J, jv_fromobj(g));
    for (uint32_t i = 0; i < js_re_nnames(rx->re); i++) {
        uint32_t len, idx; const uint16_t *nm = js_re_name(rx->re, i, &len, &idx);
        jv v; js_get_index(J, a, idx, &v);
        js_define(J, g, js_intern(J, js_str_new(J, nm, len)), v, 0);
    }
    js_pop(J, 1); return g;
}
jobj *js_regexp_result(JS *J, jobj *rx, jstr *s, const int32_t *caps) {
    uint32_t n = js_re_ncap(rx->re);
    jobj *a = js_array_new(J, 0); if (!a) return 0;
    js_push(J, jv_fromobj(a));
    for (uint32_t i = 0; i <= n; i++)
        js_put_index(J, a, i, caps[2 * i] < 0 ? JV_UNDEF : jv_fromstr(js_str_new(J, s->s + caps[2 * i], (uint32_t)(caps[2 * i + 1] - caps[2 * i]))));
    js_define(J, a, J->a_index, jv_num(caps[0]), 0); js_define(J, a, J->a_input, jv_fromstr(s), 0);
    jv groups = JV_UNDEF;
    if (js_re_nnames(rx->re)) { jobj *g = js_regexp_groups(J, rx, a); if (g) groups = jv_fromobj(g); }
    js_define_cstr(J, a, "groups", groups, 0);
    if (rx->re->flagbits & 1) {
        jobj *ia = js_array_new(J, 0);
        if (ia) {
            js_push(J, jv_fromobj(ia));
            for (uint32_t i = 0; i <= n; i++) {
                jv pair = JV_UNDEF;
                if (caps[2 * i] >= 0) { jv d[2] = { jv_num(caps[2 * i]), jv_num(caps[2 * i + 1]) }; jobj *p = js_array_of(J, 2, d); if (p) { js_push(J, jv_fromobj(p)); pair = jv_fromobj(p); } }
                js_put_index(J, ia, i, pair);
            }
            jv ig = JV_UNDEF;
            if (js_re_nnames(rx->re)) {
                jobj *g = js_obj_new(J, 0, C_OBJECT);
                if (g) {
                    js_push(J, jv_fromobj(g));
                    for (uint32_t k = 0; k < js_re_nnames(rx->re); k++) {
                        uint32_t len, idx; const uint16_t *nm = js_re_name(rx->re, k, &len, &idx);
                        jv v; js_get_index(J, ia, idx, &v);
                        js_define(J, g, js_intern(J, js_str_new(J, nm, len)), v, 0);
                    }
                    ig = jv_fromobj(g);
                }
            }
            js_define_cstr(J, ia, "groups", ig, 0);
            js_define_cstr(J, a, "indices", jv_fromobj(ia), 0);
        }
    }
    js_pop(J, 1); return a;
}
static int this_rx(JS *J, jv self, jobj **o) {
    if (!js_is_regexp(self)) return js_throw(J, 4, "RegExp.prototype method called on incompatible receiver");
    *o = jv_obj(self); return 0;
}
static int rx_exec(JS *J, jobj *rx, jstr *s, jv *ret) {
    jv li; double d;
    if (js_get(J, rx, J->a_lastIndex, &li) || js_to_number(J, li, &d)) return 1;
    int global = (rx->re->flagbits & (2 | 128)) != 0;
    d = d != d ? 0 : (d < 0 ? -1 : (d > 4294967295.0 ? 4294967295.0 : (double)(int64_t)d));
    if (!global) d = 0;
    if (d < 0 || d > s->len) { if (js_put(J, rx, J->a_lastIndex, jv_num(0))) return 1; *ret = JV_NULL; return 0; }
    uint32_t nc = 2 * (js_re_ncap(rx->re) + 1); int32_t *caps = malloc(nc * sizeof(int32_t));
    if (!caps) return js_throw(J, -1, "out of memory");
    int r = js_re_exec(J, rx->re, s->s, s->len, (uint32_t)d, 0, caps);
    int e = 0;
    if (r < 0) e = 1;
    else if (!r) { if (global) e = js_put(J, rx, J->a_lastIndex, jv_num(0)); *ret = JV_NULL; }
    else {
        if (global) e = js_put(J, rx, J->a_lastIndex, jv_num(caps[1]));
        if (!e) { jobj *a = js_regexp_result(J, rx, s, caps); *ret = a ? jv_fromobj(a) : JV_NULL; }
    }
    free(caps); return e;
}
NATIVE(regexp_exec) {
    jobj *rx; jstr *s; if (this_rx(J, self, &rx) || js_to_string(J, ARG(0), &s)) return 1;
    js_push(J, jv_fromstr(s)); int e = rx_exec(J, rx, s, ret); js_pop(J, 1); return e;
}
NATIVE(regexp_test) {
    jv r; if (regexp_exec(J, self, argc, argv, &r)) return 1;
    *ret = jv_bool(JV_TAGOF(r) != JT_NULL); return 0;
}
NATIVE(regexp_toString) {
    (void)argc; (void)argv;
    if (!jv_isobj(self)) return js_throw(J, 4, "RegExp.prototype.toString called on non-object");
    jv s, f; jstr *src, *fl;
    if (js_get(J, jv_obj(self), J->a_source, &s) || js_to_string(J, s, &src)) return 1;
    js_push(J, jv_fromstr(src));
    if (js_get(J, jv_obj(self), js_intern_cstr(J, "flags"), &f) || js_to_string(J, f, &fl)) return 1;
    js_push(J, jv_fromstr(fl));
    uint16_t *b = malloc(((size_t)src->len + fl->len + 2) * 2); if (!b) return js_throw(J, -1, "out of memory");
    uint32_t n = 0; b[n++] = '/'; memcpy(b + n, src->s, (size_t)src->len * 2); n += src->len; b[n++] = '/'; memcpy(b + n, fl->s, (size_t)fl->len * 2); n += fl->len;
    jstr *r = js_str_new(J, b, n); free(b); js_pop(J, 2); *ret = jv_fromstr(r); return 0;
}
NATIVE(regexp_compile) {
    jobj *rx; if (this_rx(J, self, &rx)) return 1;
    jstr *src = J->a_empty, *fl = J->a_empty;
    if (js_is_regexp(ARG(0))) { jv s; js_get(J, jv_obj(argv[0]), J->a_source, &s); src = jv_str(s); }
    else if (JV_TAGOF(ARG(0)) != JT_UNDEF && js_to_string(J, argv[0], &src)) return 1;
    js_push(J, jv_fromstr(src));
    if (JV_TAGOF(ARG(1)) != JT_UNDEF && js_to_string(J, argv[1], &fl)) return 1;
    js_pop(J, 1);
    *ret = self; return rx_init(J, rx, src, fl);
}
static int flag_get(JS *J, jv self, int bit, jv *ret) {
    if (js_is_regexp(self) && jv_obj(self)->re) { *ret = jv_bool((jv_obj(self)->re->flagbits >> bit) & 1); return 0; }
    if (jv_isobj(self) && jv_obj(self) == J->regproto) { *ret = JV_UNDEF; return 0; }
    return js_throw(J, 4, "RegExp flag getter called on something else");
}
#define FLAG(n, bit) NATIVE(rx_get_##n) { (void)argc; (void)argv; return flag_get(J, self, bit, ret); }
FLAG(hasIndices, 0) FLAG(global, 1) FLAG(ignoreCase, 2) FLAG(multiline, 3) FLAG(dotAll, 4) FLAG(unicode, 5) FLAG(unicodeSets, 6) FLAG(sticky, 7)
#undef FLAG
NATIVE(rx_get_source) {
    (void)argc; (void)argv;
    if (!js_is_regexp(self) || !jv_obj(self)->re) {
        if (jv_isobj(self) && jv_obj(self) == J->regproto) { *ret = jv_fromstr(js_str_ascii(J, "(?:)")); return 0; }
        return js_throw(J, 4, "RegExp source getter called on something else");
    }
    const jre *re = jv_obj(self)->re;
    jstr *r = re->ntext ? js_str_new(J, re->text, re->ntext) : js_str_ascii(J, "(?:)"); if (!r) return js_throw(J, -1, "out of memory");
    *ret = jv_fromstr(r); return 0;
}
NATIVE(rx_get_flags) {
    (void)argc; (void)argv;
    if (!jv_isobj(self)) return js_throw(J, 4, "RegExp flags getter called on non-object");
    static const char *const n[] = { "hasIndices", "global", "ignoreCase", "multiline", "dotAll", "unicode", "unicodeSets", "sticky" };
    char b[9]; int w = 0;
    for (int k = 0; k < 8; k++) { jv v; if (js_get(J, jv_obj(self), js_intern_cstr(J, n[k]), &v)) return 1; if (js_to_boolean(v)) b[w++] = "dgimsuvy"[k]; }
    b[w] = 0; *ret = jv_fromstr(js_str_ascii(J, b)); return 0;
}
static void rx_getter(JS *J, const char *name, jnative fn) {
    char title[24]; snprintf(title, sizeof title, "get %s", name);
    jobj *g = js_func_native(J, title, fn, 0); if (g) js_define_accessor(J, J->regproto, js_intern_cstr(J, name), jv_fromobj(g), 0, PF_DONTENUM);
}
void js_init_regexp(JS *J) {
    J->regproto = js_obj_new(J, J->objproto, C_OBJECT);
    jobj *c = js_func_native(J, "RegExp", regexp_ctor, 2); c->ext = 1;
    js_define(J, c, J->a_prototype, jv_fromobj(J->regproto), PF_RO | PF_DONTENUM | PF_DONTDEL);
    js_define(J, J->regproto, J->a_constructor, jv_fromobj(c), PF_DONTENUM);
    js_define_cstr(J, J->global, "RegExp", jv_fromobj(c), PF_DONTENUM);
    J->ctor_regexp = c;
    js_define_native(J, J->regproto, "exec", regexp_exec, 1); js_define_native(J, J->regproto, "test", regexp_test, 1);
    js_define_native(J, J->regproto, "toString", regexp_toString, 0); js_define_native(J, J->regproto, "compile", regexp_compile, 2);
    rx_getter(J, "source", rx_get_source); rx_getter(J, "flags", rx_get_flags);
    rx_getter(J, "hasIndices", rx_get_hasIndices); rx_getter(J, "global", rx_get_global); rx_getter(J, "ignoreCase", rx_get_ignoreCase); rx_getter(J, "multiline", rx_get_multiline);
    rx_getter(J, "dotAll", rx_get_dotAll); rx_getter(J, "unicode", rx_get_unicode); rx_getter(J, "unicodeSets", rx_get_unicodeSets); rx_getter(J, "sticky", rx_get_sticky);
}

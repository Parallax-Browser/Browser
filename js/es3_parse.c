#include "es3_int.h"
#include "../core/unicode.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { TK_EOF, TK_IDENT, TK_KEYWORD, TK_NUM, TK_STR, TK_PUNCT, TK_REGEX, TK_TEMPL };
typedef struct { int type; jstr *s, *s2; double num; uint32_t line, pos, end; int nl; int esc, oct; char p[5]; } tok;
typedef struct {
    JS *J; jstr *src; const uint16_t *c; uint32_t n, i, line;
    tok t, prev; int err; int infunc; int in_iter, in_switch; int depth;
    node *fn;
    node *blk;
    int strict, async, gen, module;
    uint32_t closures;
    struct lbl { jstr *name; struct lbl *up; int loop; } *labels;
    struct nent { const void *list; jstr *name; node *tail; } *names; uint32_t nnames, capnames;
    node **bf; uint32_t nbf, capbf;
    tok la; uint32_t la_from, la_i, la_line; int la_ok;
} P;
static void annexb(P *p, uint32_t from, const node *fn) {
    for (uint32_t i = from; i < p->nbf; i++) {
        const node *l = fn->lex; while (l && l->s != p->bf[i]->a->s) l = l->next;
        p->bf[i]->op = !l;
    }
    p->nbf = from;
}

#define MAX_DEPTH 2000

static const char *keywords[] = { "break","case","catch","class","const","continue","debugger","default","delete","do","else","export","extends","finally","for","function","if","import","in","instanceof","new","return","super","switch","this","throw","try","typeof","var","void","while","with","null","true","false",0 };
static int syntax(P *p, const char *msg) {
    if (!p->err) { p->err = 1; snprintf(p->J->errmsg, sizeof p->J->errmsg, "%s (line %u)", msg, p->t.line ? p->t.line : p->line); js_throw(p->J, 3, "%s", p->J->errmsg); }
    return 1;
}
static int id_start(uint32_t c) {
    if (c < 128) return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '$' || c == '_';
    if (c >= 0xD800 && c < 0xDC00) return 1;
    if (c == 0x1885 || c == 0x1886 || c == 0x2118 || c == 0x212E || c == 0x309B || c == 0x309C) return 1;
    uint8_t k = uni_category(c); return k == UNI_Lu || k == UNI_Ll || k == UNI_Lt || k == UNI_Lm || k == UNI_Lo || k == UNI_Nl;
}
static int id_part(uint32_t c) {
    if (c < 128) return id_start(c) || (c >= '0' && c <= '9');
    if (c >= 0xDC00 && c < 0xE000) return 1;
    uint8_t k = uni_category(c); return id_start(c) || k == UNI_Mn || k == UNI_Mc || k == UNI_Nd || k == UNI_Pc || c == 0x200C || c == 0x200D
        || c == 0x00B7 || c == 0x0387 || (c >= 0x1369 && c <= 0x1371) || c == 0x19DA || c == 0x30FB || c == 0xFF65;
}
static int is_ws(uint32_t c) { return c == 9 || c == 11 || c == 12 || c == 32 || c == 0xA0 || c == 0xFEFF || (c > 127 && uni_category(c) == UNI_Zs); }
static int is_lt(uint32_t c) { return c == 10 || c == 13 || c == 0x2028 || c == 0x2029; }
static int hexv(uint32_t c) { return c >= '0' && c <= '9' ? (int)c - '0' : c >= 'a' && c <= 'f' ? (int)c - 'a' + 10 : c >= 'A' && c <= 'F' ? (int)c - 'A' + 10 : -1; }
static jstr *perm(JS *J, jstr *s) { s = js_intern(J, s); s->h.flags |= SF_PERM; return s; }
static jstr *slice_str(P *p, const uint16_t *b, uint32_t n) {
    jstr *s = js_intern_find(p->J, b, n);
    if (s) { s->h.flags |= SF_PERM; return s; }
    return perm(p->J, js_str_new(p->J, b, n));
}
static const uint8_t ident_ascii[128] = {
    ['$'] = 1, ['_'] = 1, ['0'] = 2, ['1'] = 2, ['2'] = 2, ['3'] = 2, ['4'] = 2, ['5'] = 2, ['6'] = 2, ['7'] = 2, ['8'] = 2, ['9'] = 2,
    ['a'] = 1, ['b'] = 1, ['c'] = 1, ['d'] = 1, ['e'] = 1, ['f'] = 1, ['g'] = 1, ['h'] = 1, ['i'] = 1, ['j'] = 1, ['k'] = 1, ['l'] = 1, ['m'] = 1,
    ['n'] = 1, ['o'] = 1, ['p'] = 1, ['q'] = 1, ['r'] = 1, ['s'] = 1, ['t'] = 1, ['u'] = 1, ['v'] = 1, ['w'] = 1, ['x'] = 1, ['y'] = 1, ['z'] = 1,
    ['A'] = 1, ['B'] = 1, ['C'] = 1, ['D'] = 1, ['E'] = 1, ['F'] = 1, ['G'] = 1, ['H'] = 1, ['I'] = 1, ['J'] = 1, ['K'] = 1, ['L'] = 1, ['M'] = 1,
    ['N'] = 1, ['O'] = 1, ['P'] = 1, ['Q'] = 1, ['R'] = 1, ['S'] = 1, ['T'] = 1, ['U'] = 1, ['V'] = 1, ['W'] = 1, ['X'] = 1, ['Y'] = 1, ['Z'] = 1 };
static int is_keyword(const uint16_t *b, uint32_t o) {
    if (o < 2 || o > 10 || b[0] < 'b' || b[0] > 'w') return 0;
    for (int i = 0; keywords[i]; i++) {
        const char *k = keywords[i]; if ((uint16_t)k[0] != b[0]) continue;
        uint32_t j = 1; while (j < o && k[j] && (uint16_t)k[j] == b[j]) j++;
        if (j == o && !k[j]) return 1;
    }
    return 0;
}
static jstr *atom(JS *J, const char *s) { return perm(J, js_str_ascii(J, s)); }

static void skip(P *p) {
    p->t.nl = 0;
    for (;;) {
        uint32_t c = p->i < p->n ? p->c[p->i] : 0;
        if (p->i >= p->n) return;
        if (is_lt(c)) { if (c == 13 && p->i + 1 < p->n && p->c[p->i + 1] == 10) p->i++; p->i++; p->line++; p->t.nl = 1; }
        else if (is_ws(c)) p->i++;
        else if ((c == '/' && p->i + 1 < p->n && p->c[p->i + 1] == '/') || (c == '#' && p->i == 0 && p->n > 1 && p->c[1] == '!')) { while (p->i < p->n && !is_lt(p->c[p->i])) p->i++; }
        else if (c == '/' && p->i + 1 < p->n && p->c[p->i + 1] == '*') {
            p->i += 2;
            while (p->i + 1 < p->n && !(p->c[p->i] == '*' && p->c[p->i + 1] == '/')) { if (is_lt(p->c[p->i])) { p->line++; p->t.nl = 1; } p->i++; }
            if (p->i + 1 >= p->n) { syntax(p, "Unterminated comment"); p->i = p->n; return; }
            p->i += 2;
        }
        else if (!p->module && c == '<' && p->i + 3 < p->n && p->c[p->i + 1] == '!' && p->c[p->i + 2] == '-' && p->c[p->i + 3] == '-') { while (p->i < p->n && !is_lt(p->c[p->i])) p->i++; }
        else if (!p->module && c == '-' && p->i + 2 < p->n && p->c[p->i + 1] == '-' && p->c[p->i + 2] == '>' && (p->t.nl || p->prev.type == TK_EOF)) { while (p->i < p->n && !is_lt(p->c[p->i])) p->i++; }
        else return;
    }
}
static long read_uni(P *p) {
    long v = 0;
    if (p->i < p->n && p->c[p->i] == '{') {
        p->i++; int any = 0;
        while (p->i < p->n && hexv(p->c[p->i]) >= 0) { v = v * 16 + hexv(p->c[p->i++]); any = 1; if (v > 0x10FFFF) return -1; }
        if (!any || p->i >= p->n || p->c[p->i] != '}') return -1;
        p->i++; return v;
    }
    for (int k = 0; k < 4; k++) { int h = p->i < p->n ? hexv(p->c[p->i]) : -1; if (h < 0) return -1; v = v * 16 + h; p->i++; }
    return v;
}
static void put_cp(uint16_t *out, int *nout, long cp) {
    if (cp >= 0x10000) { cp -= 0x10000; out[0] = (uint16_t)(0xD800 + (cp >> 10)); out[1] = (uint16_t)(0xDC00 + (cp & 1023)); *nout = 2; }
    else { out[0] = (uint16_t)cp; *nout = 1; }
}
static int read_escape(P *p, uint16_t *out, int *nout, int templ) {
    uint32_t c = p->c[p->i++]; *nout = 1;
    switch (c) {
    case 'n': *out = 10; break; case 't': *out = 9; break; case 'b': *out = 8; break; case 'f': *out = 12; break;
    case 'r': *out = 13; break; case 'v': *out = 11; break;
    case 'x': { int v = 0; for (int k = 0; k < 2; k++) { int h = p->i < p->n ? hexv(p->c[p->i]) : -1; if (h < 0) return 1; v = v * 16 + h; p->i++; } *out = (uint16_t)v; break; }
    case 'u': { long v = read_uni(p); if (v < 0) return 1; put_cp(out, nout, v); break; }
    case 13: if (p->i < p->n && p->c[p->i] == 10) p->i++;
        __attribute__((fallthrough));
    case 10: case 0x2028: case 0x2029: p->line++; *nout = 0; break;
    default:
        if (c >= '0' && c <= '7') {
            if (c != '0' || (p->i < p->n && p->c[p->i] >= '0' && p->c[p->i] <= '9')) { if (templ) return 1; p->t.oct = 1; }
            int v = (int)c - '0', mx = c <= '3' ? 2 : 1;
            while (mx-- && p->i < p->n && p->c[p->i] >= '0' && p->c[p->i] <= '7') v = v * 8 + (p->c[p->i++] - '0');
            *out = (uint16_t)v;
        } else *out = (uint16_t)c;
    }
    return 0;
}

typedef struct { uint16_t sb[256], *b; uint32_t o, cap; } ubuf;
static void ub_init(ubuf *u) { u->b = u->sb; u->o = 0; u->cap = 256; }
static void ub_put(ubuf *u, uint16_t c) {
    if (u->o >= u->cap) { uint32_t nc = u->cap * 2; uint16_t *nb = malloc((size_t)nc * 2); if (!nb) return; memcpy(nb, u->b, (size_t)u->o * 2); if (u->b != u->sb) free(u->b); u->b = nb; u->cap = nc; }
    u->b[u->o++] = c;
}
static jstr *ub_done(P *p, ubuf *u) {
    jstr *s = js_intern_find(p->J, u->b, u->o);
    if (s) s->h.flags |= SF_PERM; else s = perm(p->J, js_str_new(p->J, u->b, u->o));
    if (u->b != u->sb) free(u->b);
    return s;
}

static void scan_templ(P *p) {
    tok *t = &p->t; ubuf cooked, raw; ub_init(&cooked); ub_init(&raw); int closed = 0;
    t->type = TK_TEMPL; t->p[0] = '`'; t->p[1] = 0; t->esc = 0;
    while (p->i < p->n) {
        uint32_t c = p->c[p->i];
        if (c == '`') { p->i++; closed = 1; break; }
        if (c == '$' && p->i + 1 < p->n && p->c[p->i + 1] == '{') { p->i += 2; t->p[0] = '$'; closed = 1; break; }
        if (c == '\\' && p->i + 1 < p->n) {
            uint32_t from = p->i; p->i++; uint16_t u[2]; int k;
            if (read_escape(p, u, &k, 1)) t->esc = 1; else for (int i = 0; i < k; i++) ub_put(&cooked, u[i]);
            for (uint32_t i = from; i < p->i; i++) if (p->c[i] != 13) ub_put(&raw, p->c[i]);
            continue;
        }
        if (c == 13) { p->i++; if (p->i < p->n && p->c[p->i] == 10) p->i++; c = 10; p->line++; }
        else { p->i++; if (c == 10) p->line++; }
        ub_put(&cooked, (uint16_t)c); ub_put(&raw, (uint16_t)c);
    }
    if (!closed) syntax(p, "Unterminated template literal");
    t->s = ub_done(p, &cooked); t->s2 = ub_done(p, &raw); t->end = p->i;
}
static void scan(P *p) {
    tok *t = &p->t;
    skip(p);
    t->s = t->s2 = 0; t->num = 0; t->p[0] = 0; t->esc = t->oct = 0; t->line = p->line; t->pos = p->i;
    if (p->err || p->i >= p->n) { t->type = TK_EOF; t->end = p->i; return; }
    uint32_t c = p->c[p->i];
    if (c < 128 && ident_ascii[c] == 1) {
        uint32_t q = p->i + 1;
        while (q < p->n && p->c[q] < 128 && ident_ascii[p->c[q]]) q++;
        if (q == p->n || (p->c[q] < 128 && p->c[q] != '\\')) {
            const uint16_t *b = p->c + p->i; uint32_t o = q - p->i;
            t->type = is_keyword(b, o) ? TK_KEYWORD : TK_IDENT;
            t->s = slice_str(p, b, o); p->i = q; t->end = q;
            return;
        }
    }
    if (id_start(c) || c == '\\') {
        ubuf u; ub_init(&u); int esc = 0;
        while (p->i < p->n) {
            uint32_t d = p->c[p->i];
            if (d == '\\' && p->i + 1 < p->n && p->c[p->i + 1] == 'u') {
                p->i += 2; long v = read_uni(p); if (v < 0 || !(u.o ? id_part((uint32_t)v) : id_start((uint32_t)v))) { syntax(p, "Invalid identifier escape"); t->type = TK_EOF; break; }
                uint16_t w[2]; int k; put_cp(w, &k, v); for (int i = 0; i < k; i++) ub_put(&u, w[i]); esc = 1;
            } else if (id_part(d)) { ub_put(&u, (uint16_t)d); p->i++; }
            else break;
        }
        uint32_t o = u.o; t->end = p->i;
        t->type = !esc && is_keyword(u.b, o) ? TK_KEYWORD : TK_IDENT;
        t->s = ub_done(p, &u); t->esc = esc;
        return;
    }
    if ((c >= '0' && c <= '9') || (c == '.' && p->i + 1 < p->n && p->c[p->i + 1] >= '0' && p->c[p->i + 1] <= '9')) {
        t->type = TK_NUM;
        uint32_t c1 = p->i + 1 < p->n ? p->c[p->i + 1] : 0;
        int base = c == '0' ? (c1 == 'x' || c1 == 'X' ? 16 : c1 == 'o' || c1 == 'O' ? 8 : c1 == 'b' || c1 == 'B' ? 2 : 0) : 0;
        if (base) {
            p->i += 2; double v = 0; int any = 0;
            while (p->i < p->n) { if (p->c[p->i] == '_') { p->i++; continue; } int h = hexv(p->c[p->i]); if (h < 0 || h >= base) break; v = v * base + h; p->i++; any = 1; }
            if (!any) syntax(p, "Invalid number literal");
            t->num = v;
        } else if (c == '0' && c1 >= '0' && c1 <= '9') {
            double v = 0; int oct = 1; uint32_t q = p->i;
            while (q < p->n && p->c[q] >= '0' && p->c[q] <= '9') { if (p->c[q] > '7') oct = 0; q++; }
            t->oct = 1;
            if (oct) { while (p->i < q) v = v * 8 + (p->c[p->i++] - '0'); t->num = v; }
            else goto decimal;
        } else {
        decimal: ;
            char b[400]; uint32_t o = 0;
            #define DIGITS() while (p->i < p->n && ((p->c[p->i] >= '0' && p->c[p->i] <= '9') || p->c[p->i] == '_') && o < 380) { if (p->c[p->i] != '_') b[o++] = (char)p->c[p->i]; p->i++; }
            DIGITS()
            if (p->i < p->n && p->c[p->i] == '.') { b[o++] = '.'; p->i++; DIGITS() }
            if (p->i < p->n && (p->c[p->i] == 'e' || p->c[p->i] == 'E')) {
                b[o++] = 'e'; p->i++;
                if (p->i < p->n && (p->c[p->i] == '+' || p->c[p->i] == '-')) b[o++] = (char)p->c[p->i++];
                if (p->i < p->n && p->c[p->i] >= '0' && p->c[p->i] <= '9') { DIGITS() }
                else syntax(p, "Invalid number literal");
            }
            #undef DIGITS
            b[o] = 0; t->num = strtod(b, 0);
        }
        if (p->i < p->n && p->c[p->i] == 'n') {
            ubuf u; ub_init(&u); for (uint32_t q = t->pos; q < p->i; q++) ub_put(&u, (uint16_t)p->c[q]); t->s = ub_done(p, &u); p->i++;
        }
        if (p->i < p->n && (id_start(p->c[p->i]) || (p->c[p->i] >= '0' && p->c[p->i] <= '9'))) syntax(p, "Identifier directly after number");
        t->end = p->i; return;
    }
    if (c == '"' || c == '\'') {
        uint32_t q = p->i + 1;
        while (q < p->n && p->c[q] != c && p->c[q] != '\\' && p->c[q] != 10 && p->c[q] != 13) q++;
        if (q < p->n && p->c[q] == c) { t->s = slice_str(p, p->c + p->i + 1, q - p->i - 1); t->type = TK_STR; p->i = q + 1; t->end = p->i; return; }
        ubuf u; ub_init(&u); p->i++; int closed = 0;
        while (p->i < p->n) {
            uint32_t d = p->c[p->i];
            if (d == c) { p->i++; closed = 1; break; }
            if (is_lt(d) && d != 0x2028 && d != 0x2029) break;
            if (d == '\\') { t->esc = 1; p->i++; if (p->i >= p->n) break; uint16_t w[2]; int k; if (read_escape(p, w, &k, 0)) { syntax(p, "Invalid escape"); break; } for (int i = 0; i < k; i++) ub_put(&u, w[i]); }
            else { ub_put(&u, (uint16_t)d); p->i++; }
        }
        if (!closed) syntax(p, "Unterminated string literal");
        t->s = ub_done(p, &u); t->type = TK_STR; t->end = p->i;
        return;
    }
    if (c == '`') { p->i++; scan_templ(p); return; }
    t->type = TK_PUNCT;
    uint32_t c1 = p->i + 1 < p->n ? p->c[p->i + 1] : 0, c2 = p->i + 2 < p->n ? p->c[p->i + 2] : 0, c3 = p->i + 3 < p->n ? p->c[p->i + 3] : 0;
    int l = 0;
    switch (c) {
    case '>': l = c1 == '>' ? (c2 == '>' ? (c3 == '=' ? 4 : 3) : c2 == '=' ? 3 : 2) : c1 == '=' ? 2 : 0; break;
    case '<': l = c1 == '<' ? (c2 == '=' ? 3 : 2) : c1 == '=' ? 2 : 0; break;
    case '=': l = c1 == '=' ? (c2 == '=' ? 3 : 2) : c1 == '>' ? 2 : 0; break;
    case '!': l = c1 == '=' ? (c2 == '=' ? 3 : 2) : 0; break;
    case '.': l = c1 == '.' && c2 == '.' ? 3 : 0; break;
    case '*': l = c1 == '*' ? (c2 == '=' ? 3 : 2) : c1 == '=' ? 2 : 0; break;
    case '&': case '|': l = c1 == c ? (c2 == '=' ? 3 : 2) : c1 == '=' ? 2 : 0; break;
    case '?': l = c1 == '?' ? (c2 == '=' ? 3 : 2) : c1 == '.' && !(c2 >= '0' && c2 <= '9') ? 2 : 0; break;
    case '+': case '-': l = c1 == c || c1 == '=' ? 2 : 0; break;
    case '/': case '%': case '^': l = c1 == '=' ? 2 : 0; break;
    default: break;
    }
    if (l) { for (int k = 0; k < l; k++) t->p[k] = (char)p->c[p->i + (uint32_t)k]; t->p[l] = 0; p->i += (uint32_t)l; t->end = p->i; return; }
    if (c < 128 && strchr("{}()[].;,<>+-*/%&|^!~?:=#", (int)c)) { t->p[0] = (char)c; t->p[1] = 0; p->i++; t->end = p->i; return; }
    syntax(p, "Unexpected character"); t->type = TK_EOF; t->end = p->i;
}
static void next(P *p) {
    p->prev = p->t;
    if (p->la_ok && p->la_from == p->i && !p->err) { p->t = p->la; p->i = p->la_i; p->line = p->la_line; p->la_ok = 0; }
    else scan(p);
    if (p->strict && p->t.oct) syntax(p, "Octal literal in strict mode");
}
static int name_is(const jstr *s, const char *w) {
    size_t l = strlen(w);
    if (s->len != l) return 0;
    for (size_t i = 0; i < l; i++) if (s->s[i] != (uint8_t)w[i]) return 0;
    return 1;
}
static int reserved_word(const jstr *s) { return name_is(s, "enum"); }
static int strict_reserved(const jstr *s) {
    static const char *w[] = { "implements", "interface", "let", "package", "private", "protected", "public", "static", "yield", 0 };
    for (int i = 0; w[i]; i++) if (name_is(s, w[i])) return 1;
    return 0;
}
static int check_binding(P *p, const jstr *s) {
    if (reserved_word(s)) return syntax(p, "Reserved word");
    if (p->strict && (strict_reserved(s) || name_is(s, "eval") || name_is(s, "arguments"))) return syntax(p, "Invalid name in strict mode");
    if ((p->async || p->module) && name_is(s, "await")) return syntax(p, "Invalid use of await");
    return 0;
}
static int rescan_regex(P *p) {
    JS *J = p->J; p->i = p->t.pos + 1; int cls = 0; uint32_t s = p->i;
    for (;;) {
        if (p->i >= p->n || is_lt(p->c[p->i])) return syntax(p, "Unterminated regular expression");
        uint32_t c = p->c[p->i];
        if (c == '\\') p->i++;
        else if (c == '[') cls = 1;
        else if (c == ']') cls = 0;
        else if (c == '/' && !cls) break;
        p->i++;
    }
    p->t.s = perm(J, js_str_new(J, p->c + s, p->i - s)); p->i++;
    uint32_t f = p->i;
    while (p->i < p->n && id_part(p->c[p->i])) p->i++;
    p->t.s2 = perm(J, js_str_new(J, p->c + f, p->i - f)); p->t.type = TK_REGEX; p->t.end = p->i;
    return 0;
}

static node *mk(P *p, int type) {
    node *n = arena_alloc(&p->J->ast, type == N_FUNC ? sizeof(fnnode) : sizeof(node), 8);
    if (!n) { syntax(p, "out of memory"); static node dummy; return &dummy; }
    n->type = (uint8_t)type; n->pos = p->t.pos; if (type == N_FUNC) n->src = p->src;
    return n;
}
static int is_p(P *p, const char *s) { return p->t.type == TK_PUNCT && p->t.p[0] == s[0] && !strcmp(p->t.p, s); }
static int is_k(P *p, const char *s) { return p->t.type == TK_KEYWORD && name_is(p->t.s, s); }
static int is_id(P *p, const char *s) { return p->t.type == TK_IDENT && !p->t.esc && name_is(p->t.s, s); }
static int accept_p(P *p, const char *s) { if (is_p(p, s)) { next(p); return 1; } return 0; }
static int accept_k(P *p, const char *s) { if (is_k(p, s)) { next(p); return 1; } return 0; }
static int expect_p(P *p, const char *s) { if (accept_p(p, s)) return 0; return syntax(p, "Syntax error: unexpected token"); }
static void semi(P *p) {
    if (accept_p(p, ";")) return;
    if (is_p(p, "}") || p->t.type == TK_EOF || p->t.nl) return;
    syntax(p, "Syntax error: missing ;");
}
static tok peek(P *p) {
    if (p->la_ok && p->la_from == p->i && !p->err) return p->la;
    P save = *p; char msg[sizeof p->J->errmsg]; memcpy(msg, p->J->errmsg, sizeof msg);
    next(p); tok t = p->t; int err = p->err; uint32_t i = p->i, line = p->line;
    *p = save; if (err && !save.err) memcpy(p->J->errmsg, msg, sizeof msg);
    if (!err) { p->la = t; p->la_from = save.i; p->la_i = i; p->la_line = line; p->la_ok = 1; }
    return t;
}
static int tok_is_p(const tok *t, const char *s) { return t->type == TK_PUNCT && t->p[0] == s[0] && !strcmp(t->p, s); }

static node *expr(P *p, int noin);
static node *assign(P *p, int noin);
static node *unary(P *p);
static node *stmt(P *p);
static node *func(P *p, int decl, int async);
static node *class_(P *p, int decl);
static node *block_stmts(P *p);
static node *str_node(P *p, jstr *s) { node *n = mk(p, N_STR); n->s = s; return n; }

static struct nent *name_slot(struct nent *t, uint32_t cap, const void *list, const jstr *name) {
    uint32_t i = (uint32_t)((((uintptr_t)list >> 3) * 2654435761u) ^ (((uintptr_t)name >> 3) * 40503u)) & (cap - 1);
    while (t[i].list && (t[i].list != list || t[i].name != name)) i = (i + 1) & (cap - 1);
    return &t[i];
}
static int add_name(P *p, node **list, jstr *name, int kind) {
    if (2 * (p->nnames + 2) > p->capnames) {
        uint32_t nc = p->capnames ? p->capnames * 2 : 64; struct nent *t = calloc(nc, sizeof *t); if (!t) { syntax(p, "out of memory"); return 1; }
        for (uint32_t i = 0; i < p->capnames; i++) if (p->names[i].list) *name_slot(t, nc, p->names[i].list, p->names[i].name) = p->names[i];
        free(p->names); p->names = t; p->capnames = nc;
    }
    struct nent *e = name_slot(p->names, p->capnames, list, name); if (e->list) return 0;
    e->list = list; e->name = name; p->nnames++;
    node *v = mk(p, N_IDENT); v->s = name; v->op = (uint8_t)kind;
    struct nent *end = name_slot(p->names, p->capnames, list, 0);
    if (end->list) end->tail->next = v; else { end->list = list; p->nnames++; node **t = list; while (*t) t = &(*t)->next; *t = v; }
    end->tail = v; return 1;
}
static void add_var(P *p, jstr *name) { add_name(p, &p->fn->c, name, 0); }
static void add_lex(P *p, jstr *name, int kind) { if (!add_name(p, &p->blk->lex, name, kind)) syntax(p, "Identifier has already been declared"); }
static void declare(P *p, jstr *name, int kind) { if (kind == DK_VAR) add_var(p, name); else add_lex(p, name, kind); }
static void declare_pattern(P *p, node *t, int kind) {
    if (!t || p->err) return;
    switch (t->type) {
    case N_IDENT: declare(p, t->s, kind); break;
    case N_DEFAULT: case N_REST: declare_pattern(p, t->a, kind); break;
    case N_ARRPAT: for (node *e = t->a; e; e = e->next) if (e->type != N_ELISION) declare_pattern(p, e, kind); break;
    case N_OBJPAT: for (node *e = t->a; e; e = e->next) declare_pattern(p, e->type == N_REST ? e : e->b, kind); break;
    }
}
static node *to_pattern(P *p, node *e, int binding) {
    if (!e || p->err) return e;
    switch (e->type) {
    case N_IDENT: if (check_binding(p, e->s)) return 0; return e;
    case N_MEMBER: if (binding) break; return e;
    case N_DEFAULT: case N_ARRPAT: case N_OBJPAT: case N_REST: return e;
    case N_ASSIGN: {
        if (e->op) break;
        node *d = mk(p, N_DEFAULT); d->a = to_pattern(p, e->a, binding); d->b = e->b; d->next = e->next; return d; }
    case N_SPREAD: {
        node *r = mk(p, N_REST); r->a = to_pattern(p, e->a, binding); r->next = e->next;
        if (r->a && r->a->type == N_DEFAULT) break;
        return r; }
    case N_ARRAY: case N_OBJECT: {
        node *r = mk(p, e->type == N_ARRAY ? N_ARRPAT : N_OBJPAT), **tail = &r->a; r->next = e->next;
        for (node *k = e->a; k; ) {
            node *nx = k->next;
            node *c;
            if (k->type == N_ELISION) c = k;
            else if (e->type == N_ARRAY) c = to_pattern(p, k, binding);
            else if (k->flags & PP_SPREAD) { c = mk(p, N_REST); c->a = to_pattern(p, k->a, binding); }
            else { if (k->flags & (PP_GET | PP_SET | PP_METHOD)) { syntax(p, "Invalid destructuring target"); return 0; } k->b = to_pattern(p, k->b, binding); if (!k->b) return 0; c = k; }
            if (!c) return 0;
            *tail = c; tail = &c->next; c->next = 0; k = nx;
            if (c->type == N_REST && k) { syntax(p, "Rest element must be last"); return 0; }
        }
        return r; }
    }
    syntax(p, "Invalid destructuring target");
    return 0;
}
static node *binding_target(P *p) {
    if (p->t.type == TK_IDENT) {
        if (check_binding(p, p->t.s)) return 0;
        node *id = mk(p, N_IDENT); id->s = p->t.s; next(p); return id;
    }
    if (is_p(p, "[") || is_p(p, "{")) {
        node *e = unary(p); if (!e) return 0;
        return to_pattern(p, e, 1);
    }
    syntax(p, "Syntax error: binding name expected"); return 0;
}

typedef struct { node *fn, *blk; int infunc, in_iter, in_switch, strict, async, gen; struct lbl *labels; uint32_t nbf; struct nent *names; uint32_t nnames, capnames; } fnsave;
#define LAZY_MIN 30
static fnsave enter_fn(P *p, node *f) {
    fnsave s = { p->fn, p->blk, p->infunc, p->in_iter, p->in_switch, p->strict, p->async, p->gen, p->labels, p->nbf, p->names, p->nnames, p->capnames };
    p->names = 0; p->nnames = p->capnames = 0;
    p->fn = f; p->blk = f; p->infunc = 1; p->in_iter = p->in_switch = 0; p->labels = 0;
    p->async = (f->flags & FN_ASYNC) != 0; p->gen = (f->flags & FN_GEN) != 0;
    p->closures++;
    return s;
}
static void leave_fn(P *p, fnsave s) { annexb(p, s.nbf, p->fn); free(p->names); p->names = s.names; p->nnames = s.nnames; p->capnames = s.capnames; p->fn = s.fn; p->blk = s.blk; p->infunc = s.infunc; p->in_iter = s.in_iter; p->in_switch = s.in_switch; p->labels = s.labels; p->strict = s.strict; p->async = s.async; p->gen = s.gen; }
static int use_strict(P *p) {
    if (p->t.type != TK_STR) return 0;
    P save = *p;
    int found = 0;
    while (p->t.type == TK_STR && !p->err) {
        int is = !p->t.esc && p->t.end - p->t.pos == 12 && name_is(p->t.s, "use strict");
        next(p);
        if (is_p(p, ";")) next(p);
        else if (!(is_p(p, "}") || p->t.type == TK_EOF || p->t.nl)) break;
        else if (p->t.type == TK_PUNCT && !is_p(p, "}") && !is_p(p, "{")) break;
        if (is) { found = 1; break; }
    }
    int err = p->err;
    *p = save;
    if (err) p->err = 1;
    return found;
}
static int finish_params(P *p, node *f) {
    int simple = 1, counting = 1; f->n = 0;
    for (node *a = f->a; a; a = a->next) {
        if (a->type != N_IDENT) simple = 0;
        if (a->type == N_DEFAULT || a->type == N_REST) counting = 0;
        if (counting) f->n++;
    }
    if (simple) f->flags |= FN_SIMPLE;
    for (node *a = f->a; a; a = a->next) if (a->type == N_IDENT) for (node *b = a->next; b; b = b->next) if (b->type == N_IDENT && b->s == a->s) {
        if (p->strict || !simple || (f->flags & (FN_ARROW | FN_METHOD))) return syntax(p, "Duplicate parameter name not allowed");
        f->flags |= FN_DUPNAMES;
    }
    return 0;
}
static node *func_body(P *p, node *f) {
    if (!p->strict && use_strict(p)) {
        p->strict = 1;
        if (!(f->flags & FN_SIMPLE)) { syntax(p, "Illegal 'use strict' directive"); return 0; }
        if (f->s && check_binding(p, f->s)) return 0;
        for (node *a = f->a; a; a = a->next) if (a->type == N_IDENT && check_binding(p, a->s)) return 0;
        if (f->flags & FN_DUPNAMES) { syntax(p, "Duplicate parameter name in strict mode"); return 0; }
        if (p->t.oct) { syntax(p, "Octal literal in strict mode"); return 0; }
    }
    if (p->strict) f->flags |= FN_STRICT;
    f->b = block_stmts(p);
    return p->err ? 0 : f;
}
static void make_lazy(P *p, node *f, arena_pos m, uint32_t pos) {
    if (p->err || f->end - pos <= LAZY_MIN) return;
    arena_release(&p->J->ast, m); ((fnnode *)f)->mod = (uint32_t)(p->module != 0);
    f->b = f->d = f->lex = 0; f->flags |= FN_LAZY; f->c = (node *)(uintptr_t)pos;
}
int js_parse_lazy(JS *J, node *f) {
    P p; memset(&p, 0, sizeof p);
    if (js_memory_short(J, 0)) return js_throw(J, -1, "out of memory");
    p.J = J; p.src = f->src; p.c = f->src->s; p.n = f->src->len; node *at = f->c; p.i = (uint32_t)(uintptr_t)at; p.line = 1; f->c = 0;
    p.fn = f; p.blk = f; p.infunc = 1; p.module = (int)((fnnode *)f)->mod;
    p.strict = (f->flags & FN_STRICT) != 0; p.async = (f->flags & FN_ASYNC) != 0; p.gen = (f->flags & FN_GEN) != 0;
    p.t.type = TK_PUNCT; strcpy(p.t.p, "{");
    next(&p);
    node *body = block_stmts(&p);
    annexb(&p, 0, f); free(p.bf); free(p.names);
    if (p.err) { f->c = at; f->d = f->lex = 0; return 1; }
    f->b = body; f->flags &= (uint16_t)~FN_LAZY; return 0;
}
static node *func_rest(P *p, node *f) {
    fnsave sv = enter_fn(p, f);
    uint32_t cl = p->closures;
    if (expect_p(p, "(")) goto fail;
    node **pt = &f->a;
    while (!is_p(p, ")") && !p->err) {
        node *t;
        if (accept_p(p, "...")) {
            node *r = mk(p, N_REST); r->a = binding_target(p); if (!r->a) goto fail;
            *pt = r; if (!is_p(p, ")")) { syntax(p, "Rest parameter must be last"); goto fail; }
            break;
        }
        t = binding_target(p); if (!t) goto fail;
        if (accept_p(p, "=")) { node *d = mk(p, N_DEFAULT); d->a = t; d->b = assign(p, 0); if (!d->b) goto fail; t = d; }
        *pt = t; pt = &t->next;
        if (!is_p(p, ")")) { if (expect_p(p, ",")) goto fail; }
    }
    if (expect_p(p, ")") || !is_p(p, "{")) { if (!p->err) syntax(p, "Syntax error: { expected"); goto fail; }
    if (finish_params(p, f)) goto fail;
    next(p);
    arena_pos m = arena_mark(&p->J->ast); uint32_t at = p->t.pos;
    if (!func_body(p, f)) goto fail;
    f->end = p->t.end;
    if (p->closures != cl) f->flags |= FN_CLOSES;
    leave_fn(p, sv);
    make_lazy(p, f, m, at);
    if (expect_p(p, "}")) return 0;
    return f;
fail:
    leave_fn(p, sv); return 0;
}
static node *func(P *p, int decl, int async) {
    node *f = mk(p, N_FUNC); f->pos = p->t.pos; f->flags = decl ? FN_DECL : 0; next(p);
    if (async) f->flags |= FN_ASYNC;
    if (accept_p(p, "*")) f->flags |= FN_GEN;
    if (p->t.type == TK_IDENT) { if (check_binding(p, p->t.s)) return 0; f->s = p->t.s; next(p); }
    else if (decl == 1) { syntax(p, "Syntax error: function name expected"); return 0; }
    return func_rest(p, f);
}
static node *arrow(P *p, node *params, uint32_t pos, int async, int noin) {
    node *f = mk(p, N_FUNC); f->pos = pos; f->flags = (uint16_t)(FN_ARROW | (async ? FN_ASYNC : 0)); f->a = params;
    if (finish_params(p, f)) return 0;
    node *outer = p->fn;
    fnsave sv = enter_fn(p, f);
    uint32_t cl = p->closures;
    p->gen = 0;
    next(p);
    if (is_p(p, "{")) {
        next(p);
        arena_pos m = arena_mark(&p->J->ast); uint32_t at = p->t.pos;
        if (!func_body(p, f)) { leave_fn(p, sv); return 0; }
        f->end = p->t.end; int strict_sv = sv.strict; leave_fn(p, sv); p->strict = strict_sv;
        make_lazy(p, f, m, at);
        if (expect_p(p, "}")) return 0;
    } else {
        f->flags |= FN_EXPRBODY; if (p->strict) f->flags |= FN_STRICT;
        f->b = assign(p, noin); f->end = p->prev.end; leave_fn(p, sv);
        if (!f->b) return 0;
    }
    if (p->closures != cl) f->flags |= FN_CLOSES;
    if (f->flags & FN_ARGS) outer->flags |= FN_ARGS;
    return f;
}

static node *template_(P *p, int tagged) {
    node *n = mk(p, N_TEMPLATE), **st = &n->a, **et = &n->b;
    for (;;) {
        node *s = mk(p, N_STR); s->s = p->t.esc ? 0 : p->t.s; s->s2 = p->t.s2; *st = s; st = &s->next;
        if (p->t.esc && !tagged) { syntax(p, "Invalid escape in template"); return 0; }
        if (p->t.p[0] == '`') { next(p); break; }
        next(p);
        node *e = expr(p, 0); if (!e) return 0;
        *et = e; et = &e->next;
        if (!is_p(p, "}")) { syntax(p, "Syntax error: } expected in template"); return 0; }
        p->i = p->t.pos + 1; p->line = p->t.line; scan_templ(p);
        if (p->err) return 0;
    }
    return n;
}
static node *prop_key(P *p, int *computed) {
    node *k;
    *computed = 0;
    if (p->t.type == TK_IDENT || p->t.type == TK_KEYWORD || p->t.type == TK_STR) k = str_node(p, p->t.s);
    else if (p->t.type == TK_NUM) { k = mk(p, N_NUM); k->num = p->t.num; k->s = p->t.s; }
    else if (is_p(p, "[")) { next(p); k = assign(p, 0); if (!k || !is_p(p, "]")) { syntax(p, "Syntax error: ] expected"); return 0; } *computed = 1; }
    else if (is_p(p, "#")) {
        next(p); if (p->t.type != TK_IDENT && p->t.type != TK_KEYWORD) { syntax(p, "Syntax error: name expected"); return 0; }
        ubuf u; ub_init(&u); ub_put(&u, '#'); for (uint32_t i = 0; i < p->t.s->len; i++) ub_put(&u, p->t.s->s[i]);
        k = str_node(p, js_private_key(p->J, ub_done(p, &u))); k->op = 1;
    }
    else { syntax(p, "Syntax error: property name expected"); return 0; }
    next(p); return k;
}
static int ends_key(const tok *t) { return t->type == TK_EOF || tok_is_p(t, ":") || tok_is_p(t, ",") || tok_is_p(t, "(") || tok_is_p(t, "}") || tok_is_p(t, "=") || tok_is_p(t, ";"); }
static node *object_lit(P *p) {
    node *n = mk(p, N_OBJECT), **tail = &n->a;
    while (!is_p(p, "}") && !p->err) {
        node *pr = mk(p, N_PROP);
        if (accept_p(p, "...")) { pr->flags = PP_SPREAD; pr->a = assign(p, 0); if (!pr->a) return 0; }
        else {
            int acc = 0, async = 0, gen = 0, computed = 0;
            if (is_id(p, "get") || is_id(p, "set")) { tok t = peek(p); if (!ends_key(&t)) { acc = name_is(p->t.s, "get") ? PP_GET : PP_SET; next(p); } }
            else if (is_id(p, "async")) { tok t = peek(p); if (!ends_key(&t) && !t.nl) { async = 1; next(p); } }
            if (accept_p(p, "*")) gen = 1;
            int was_ident = p->t.type == TK_IDENT; uint32_t kpos = p->t.pos; jstr *kname = p->t.s;
            node *k = prop_key(p, &computed); if (!k) return 0;
            pr->a = k; if (computed) pr->flags |= PP_COMPUTED;
            if (acc || async || gen || is_p(p, "(")) {
                node *f = mk(p, N_FUNC); f->pos = kpos; f->flags = (uint16_t)(FN_METHOD | (async ? FN_ASYNC : 0) | (gen ? FN_GEN : 0));
                pr->flags |= (uint16_t)(acc ? acc : PP_METHOD);
                pr->b = func_rest(p, f); if (!pr->b) return 0;
                if (acc == PP_GET && pr->b->a) { syntax(p, "Getter must not have parameters"); return 0; }
                if (acc == PP_SET && (!pr->b->a || pr->b->a->next)) { syntax(p, "Setter must have exactly one parameter"); return 0; }
            } else if (accept_p(p, ":")) {
                if (!computed && k->type == N_STR && name_is(k->s, "__proto__")) pr->flags |= PP_PROTO;
                pr->b = assign(p, 0); if (!pr->b) return 0;
            } else {
                if (computed || !was_ident) { syntax(p, "Syntax error: : expected"); return 0; }
                node *id = mk(p, N_IDENT); id->s = kname; pr->flags |= PP_SHORT; pr->b = id;
                if (name_is(kname, "arguments")) p->fn->flags |= FN_ARGS;
                if (is_p(p, "=")) { next(p); node *a = mk(p, N_ASSIGN); a->a = id; a->b = assign(p, 0); if (!a->b) return 0; pr->b = a; }
            }
        }
        *tail = pr; tail = &pr->next;
        if (!is_p(p, "}")) { if (expect_p(p, ",")) return 0; }
    }
    if (expect_p(p, "}")) return 0;
    return n;
}
static node *primary_(P *p) {
    node *n;
    if (p->t.type == TK_IDENT) {
        if (is_id(p, "async")) { tok t = peek(p); if (t.type == TK_KEYWORD && !t.nl && name_is(t.s, "function")) { uint32_t pos = p->t.pos; next(p); n = func(p, 0, 1); if (n) n->pos = pos; return n; } }
        n = mk(p, N_IDENT); n->s = p->t.s;
        if (reserved_word(p->t.s) || (p->strict && strict_reserved(p->t.s) && !name_is(p->t.s, "yield"))) { syntax(p, "Reserved word"); return 0; }
        if ((p->t.s->len == 9 && name_is(p->t.s, "arguments")) || (p->t.s->len == 4 && name_is(p->t.s, "eval"))) p->fn->flags |= FN_ARGS;
        next(p); return n;
    }
    if (p->t.type == TK_NUM) { n = mk(p, N_NUM); n->num = p->t.num; n->s = p->t.s; next(p); return n; }
    if (p->t.type == TK_STR) { n = mk(p, N_STR); n->s = p->t.s; next(p); return n; }
    if (p->t.type == TK_TEMPL) return template_(p, 0);
    if (p->t.type == TK_KEYWORD) {
        if (accept_k(p, "this")) return mk(p, N_THIS);
        if (accept_k(p, "null")) return mk(p, N_NULL);
        if (accept_k(p, "true")) return mk(p, N_TRUE);
        if (accept_k(p, "false")) return mk(p, N_FALSE);
        if (is_k(p, "function")) return func(p, 0, 0);
        if (is_k(p, "class")) return class_(p, 0);
        if (accept_k(p, "super")) {
            if (is_p(p, "(")) return mk(p, N_SUPERCALL);
            if (!is_p(p, ".") && !is_p(p, "[")) { syntax(p, "'super' keyword unexpected here"); return 0; }
            return mk(p, N_SUPER);
        }
        if (is_k(p, "import")) {
            next(p);
            if (accept_p(p, ".")) { if (!is_id(p, "meta")) { syntax(p, "import.meta expected"); return 0; } next(p); return mk(p, N_IMPORTMETA); }
            if (expect_p(p, "(")) return 0;
            n = mk(p, N_IMPORTCALL); n->a = assign(p, 0); if (!n->a) return 0;
            if (accept_p(p, ",") && !is_p(p, ")")) { if (!assign(p, 0)) return 0; accept_p(p, ","); }
            if (expect_p(p, ")")) return 0;
            return n;
        }
    }
    if (is_p(p, "/") || is_p(p, "/=")) {
        if (rescan_regex(p)) return 0;
        n = mk(p, N_REGEX); n->s = p->t.s; n->s2 = p->t.s2; next(p); return n;
    }
    if (accept_p(p, "(")) {
        node *head = 0, **tail = &head; int only_arrow = 0;
        while (!is_p(p, ")") && !p->err) {
            node *e;
            if (accept_p(p, "...")) { e = mk(p, N_SPREAD); e->a = unary(p); if (!e->a) return 0; if (accept_p(p, "=")) { syntax(p, "Rest parameter may not have a default"); return 0; } only_arrow = 1; }
            else { e = assign(p, 0); if (!e) return 0; }
            *tail = e; tail = &e->next;
            if (!is_p(p, ")")) { if (expect_p(p, ",")) return 0; if (is_p(p, ")")) only_arrow = 1; }
        }
        if (expect_p(p, ")")) return 0;
        if (is_p(p, "=>")) { n = mk(p, N_ARROWHEAD); n->a = head; return n; }
        if (!head || only_arrow) { syntax(p, "Syntax error: => expected"); return 0; }
        n = head; node *rest = n->next; n->next = 0;
        while (rest) { node *nx = rest->next; rest->next = 0; node *s = mk(p, N_SEQ); s->a = n; s->b = rest; n = s; rest = nx; }
        return n;
    }
    if (accept_p(p, "[")) {
        n = mk(p, N_ARRAY); node **tail = &n->a;
        while (!is_p(p, "]") && !p->err) {
            if (is_p(p, ",")) { node *e = mk(p, N_ELISION); *tail = e; tail = &e->next; next(p); continue; }
            node *e;
            if (accept_p(p, "...")) { e = mk(p, N_SPREAD); e->a = assign(p, 0); if (!e->a) return 0; }
            else { e = assign(p, 0); if (!e) return 0; }
            *tail = e; tail = &e->next;
            if (!is_p(p, "]")) { if (expect_p(p, ",")) return 0; }
        }
        if (expect_p(p, "]")) return 0;
        return n;
    }
    if (accept_p(p, "{")) return object_lit(p);
    if (is_p(p, "#")) { int c; return prop_key(p, &c); }
    syntax(p, "Syntax error: unexpected token");
    return 0;
}
static node *primary(P *p) {
    if (++p->depth > MAX_DEPTH) { syntax(p, "Expression nested too deeply"); p->depth--; return 0; }
    node *r = primary_(p); p->depth--; return r;
}
static node *args(P *p) {
    node *head = 0, **tail = &head;
    if (expect_p(p, "(")) return 0;
    while (!is_p(p, ")") && !p->err) {
        node *a;
        if (accept_p(p, "...")) { a = mk(p, N_SPREAD); a->a = assign(p, 0); if (!a->a) return 0; }
        else { a = assign(p, 0); if (!a) return 0; }
        *tail = a; tail = &a->next;
        if (!is_p(p, ")")) { if (expect_p(p, ",")) return 0; }
    }
    if (expect_p(p, ")")) return 0;
    return head;
}
static node *suffixes(P *p, node *e, int calls) {
    int opt = 0;
    while (e && !p->err) {
        if (accept_p(p, ".")) {
            node *m = mk(p, N_MEMBER); m->a = e; int c;
            if (p->t.type != TK_IDENT && p->t.type != TK_KEYWORD && !is_p(p, "#")) { syntax(p, "Syntax error: property name expected"); return 0; }
            m->b = prop_key(p, &c); if (!m->b) return 0; e = m;
        } else if (is_p(p, "[")) { next(p); node *m = mk(p, N_MEMBER); m->a = e; m->b = expr(p, 0); m->flags = MF_COMPUTED; if (!m->b || expect_p(p, "]")) return 0; e = m; }
        else if (calls && is_p(p, "(")) { node *c = mk(p, N_CALL); c->a = e; c->b = args(p); if (p->err) return 0; e = c; }
        else if (is_p(p, "?.")) {
            if (!calls) break;
            next(p); opt = 1;
            if (is_p(p, "(")) { node *c = mk(p, N_CALL); c->a = e; c->flags = MF_OPT; c->b = args(p); if (p->err) return 0; e = c; }
            else if (accept_p(p, "[")) { node *m = mk(p, N_MEMBER); m->a = e; m->b = expr(p, 0); m->flags = MF_COMPUTED | MF_OPT; if (!m->b || expect_p(p, "]")) return 0; e = m; }
            else { node *m = mk(p, N_MEMBER); m->a = e; int c; m->b = prop_key(p, &c); if (!m->b) return 0; m->flags = MF_OPT; e = m; }
        } else if (p->t.type == TK_TEMPL) {
            node *t = mk(p, N_TAGGED); t->a = e; t->b = template_(p, 1); if (!t->b) return 0; e = t;
        } else break;
    }
    if (e && opt) { node *o = mk(p, N_OPTCHAIN); o->a = e; e = o; }
    return e;
}
static node *member_expr(P *p) {
    if (is_k(p, "new")) {
        node *n = mk(p, N_NEW); next(p);
        if (accept_p(p, ".")) {
            if (!is_id(p, "target") || !p->infunc) { syntax(p, "new.target expected"); return 0; }
            next(p); n->type = N_NEWTARGET; return n;
        }
        if (++p->depth > MAX_DEPTH) { syntax(p, "Expression nested too deeply"); p->depth--; return 0; }
        n->a = member_expr(p); p->depth--;
        if (!n->a) return 0;
        if (is_p(p, "?.")) { syntax(p, "Invalid optional chain after new"); return 0; }
        if (is_p(p, "(")) { n->b = args(p); if (p->err) return 0; }
        return n;
    }
    node *e = primary(p);
    if (e && e->type == N_SUPERCALL) { e->a = args(p); if (p->err) return 0; return e; }
    return suffixes(p, e, 0);
}
static node *call_expr(P *p) {
    node *e = member_expr(p);
    if (e && e->type == N_ARROWHEAD) return e;
    return suffixes(p, e, 1);
}
static int is_target(node *n) { return n && (n->type == N_IDENT || n->type == N_MEMBER || n->type == N_CALL); }
static int strict_bad_target(P *p, const node *n) {
    return p->strict && (n->type == N_CALL || (n->type == N_IDENT && (name_is(n->s, "eval") || name_is(n->s, "arguments"))));
}
static node *postfix(P *p) {
    node *e = call_expr(p);
    if (e && !p->t.nl && (is_p(p, "++") || is_p(p, "--"))) {
        if (!is_target(e) || e->type == N_CALL || strict_bad_target(p, e)) { syntax(p, "Invalid left-hand side expression in postfix operation"); return 0; }
        node *u = mk(p, N_UPDATE); u->a = e; u->op = is_p(p, "++") ? OP_INC : OP_DEC; u->flags = 1; next(p); return u;
    }
    return e;
}
static node *unary_(P *p) {
    int op = 0;
    if (p->t.type == TK_PUNCT) {
        const char *s = p->t.p;
        if (!strcmp(s, "!")) op = OP_NOT; else if (!strcmp(s, "~")) op = OP_BNOT; else if (!strcmp(s, "-")) op = OP_NEG; else if (!strcmp(s, "+")) op = OP_POS;
        else if (!strcmp(s, "++") || !strcmp(s, "--")) {
            node *u = mk(p, N_UPDATE); u->op = s[0] == '+' ? OP_INC : OP_DEC; next(p);
            u->a = unary(p); if (!u->a) return 0;
            if (!is_target(u->a) || strict_bad_target(p, u->a)) { syntax(p, "Invalid left-hand side expression in prefix operation"); return 0; }
            return u;
        }
    } else if (p->t.type == TK_KEYWORD) {
        if (is_k(p, "typeof")) op = OP_TYPEOF; else if (is_k(p, "void")) op = OP_VOID; else if (is_k(p, "delete")) op = OP_DELETE;
    } else if (p->t.type == TK_IDENT && (p->async || (p->module && !p->infunc)) && is_id(p, "await")) {
        node *a = mk(p, N_AWAIT); next(p); p->fn->flags |= p->infunc ? FN_AWAITS : 0; if (!p->infunc) p->fn->flags |= PROG_MODULE;
        a->a = unary(p); return a->a ? a : 0;
    }
    if (op) {
        node *u = mk(p, N_UNARY); u->op = (uint8_t)op; next(p); u->a = unary(p);
        if (u->a && op == OP_DELETE && p->strict && u->a->type == N_IDENT) { syntax(p, "Delete of an unqualified identifier in strict mode"); return 0; }
        return u->a ? u : 0;
    }
    return postfix(p);
}
static node *unary(P *p) {
    if (++p->depth > MAX_DEPTH) { syntax(p, "Expression nested too deeply"); p->depth--; return 0; }
    node *r = unary_(p); p->depth--; return r;
}
static int binop(P *p, int noin, int *prec) {
    if (p->t.type == TK_PUNCT) {
        static const struct { const char *s; int op, prec; } T[] = {
            {"??", -3, 1}, {"||", -1, 2}, {"&&", -2, 3}, {"|", OP_OR, 4}, {"^", OP_XOR, 5}, {"&", OP_AND, 6},
            {"==", OP_EQ, 7}, {"!=", OP_NE, 7}, {"===", OP_SEQ, 7}, {"!==", OP_SNE, 7},
            {"<", OP_LT, 8}, {">", OP_GT, 8}, {"<=", OP_LE, 8}, {">=", OP_GE, 8},
            {"<<", OP_SHL, 9}, {">>", OP_SHR, 9}, {">>>", OP_USHR, 9}, {"+", OP_ADD, 10}, {"-", OP_SUB, 10},
            {"*", OP_MUL, 11}, {"/", OP_DIV, 11}, {"%", OP_MOD, 11}, {"**", OP_EXP, 12} };
        char c0 = p->t.p[0];
        if (c0 == '(' || c0 == ')' || c0 == ',' || c0 == ';' || c0 == '.' || c0 == '[' || c0 == ']' || c0 == '{' || c0 == '}' || c0 == ':' || c0 == '=') { if (c0 != '=' || p->t.p[1] != '=') return 0; }
        for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) if (T[i].s[0] == c0 && !strcmp(p->t.p, T[i].s)) { *prec = T[i].prec; return T[i].op; }
    } else if (p->t.type == TK_KEYWORD) {
        if (is_k(p, "instanceof")) { *prec = 8; return OP_INSTANCEOF; }
        if (!noin && is_k(p, "in")) { *prec = 8; return OP_IN; }
    }
    return 0;
}
static node *binary(P *p, int minprec, int noin) {
    int unary_start = p->t.type == TK_PUNCT ? (is_p(p, "-") || is_p(p, "+") || is_p(p, "!") || is_p(p, "~")) : (is_k(p, "typeof") || is_k(p, "void") || is_k(p, "delete"));
    node *l = unary(p);
    for (;;) {
        int prec, op;
        if (!l || l->type == N_ARROWHEAD || !(op = binop(p, noin, &prec)) || prec < minprec) return l;
        if (op == OP_EXP && unary_start) { syntax(p, "Unary operator before ** needs parentheses"); return 0; }
        unary_start = 0;
        next(p);
        node *r = binary(p, op == OP_EXP ? prec : prec + 1, noin); if (!r) return 0;
        node *n = mk(p, op == -1 ? N_LOGOR : op == -2 ? N_LOGAND : op == -3 ? N_NULLISH : N_BINARY);
        n->op = op > 0 ? (uint8_t)op : 0; n->a = l; n->b = r; l = n;
    }
}
static node *cond(P *p, int noin) {
    node *c = binary(p, 1, noin);
    if (c && c->type != N_ARROWHEAD && accept_p(p, "?")) {
        node *n = mk(p, N_COND); n->a = c; n->b = assign(p, 0);
        if (!n->b || expect_p(p, ":")) return 0;
        n->c = assign(p, noin); return n->c ? n : 0;
    }
    return c;
}
static node *assign_(P *p, int noin) {
    if (p->t.type == TK_IDENT) {
        if (p->gen && is_id(p, "yield")) {
            node *y = mk(p, N_YIELD); next(p);
            if (!p->t.nl && accept_p(p, "*")) { y->flags = 1; y->a = assign(p, noin); return y->a ? y : 0; }
            if (p->t.nl || p->t.type == TK_EOF || is_p(p, ")") || is_p(p, "]") || is_p(p, "}") || is_p(p, ",") || is_p(p, ";") || is_p(p, ":") || is_p(p, "?") || is_k(p, "in") || (p->t.type == TK_TEMPL)) return y;
            y->a = assign(p, noin); return y->a ? y : 0;
        }
        tok t = peek(p);
        if (tok_is_p(&t, "=>") && !t.nl) {
            if (check_binding(p, p->t.s)) return 0;
            node *id = mk(p, N_IDENT); id->s = p->t.s; uint32_t pos = p->t.pos; next(p);
            return arrow(p, id, pos, 0, noin);
        }
        if (t.type == TK_IDENT && !t.nl && is_id(p, "async")) {
            P save = *p; uint32_t pos = p->t.pos; next(p); jstr *name = p->t.s; tok t2 = peek(p);
            if (tok_is_p(&t2, "=>") && !t2.nl) { node *id = mk(p, N_IDENT); id->s = name; next(p); return arrow(p, id, pos, 1, noin); }
            *p = save;
        }
    }
    uint32_t pos = p->t.pos; int was_async = is_id(p, "async");
    node *l = cond(p, noin);
    if (!l) return 0;
    if (p->t.type != TK_PUNCT) { if (l->type == N_ARROWHEAD) { syntax(p, "Syntax error: => expected"); return 0; } return l; }
    if (is_p(p, "=>")) {
        if (p->t.nl) { syntax(p, "Line break before =>"); return 0; }
        node *list = 0; int async = 0;
        if (l->type == N_ARROWHEAD) list = l->a;
        else if (was_async && l->type == N_CALL && !l->flags && l->a->type == N_IDENT && name_is(l->a->s, "async")) { list = l->b; async = 1; }
        else { syntax(p, "Malformed arrow function parameter list"); return 0; }
        node *head = 0, **tail = &head;
        while (list) { node *nx = list->next; node *pt = to_pattern(p, list, 1); if (!pt) return 0; *tail = pt; tail = &pt->next; pt->next = 0; list = nx; }
        return arrow(p, head, pos, async, noin);
    }
    if (l->type == N_ARROWHEAD) { syntax(p, "Syntax error: => expected"); return 0; }
    static const struct { const char *s; int op; } T[] = { {"=", 0}, {"+=", OP_ADD}, {"-=", OP_SUB}, {"*=", OP_MUL}, {"/=", OP_DIV}, {"%=", OP_MOD},
        {"<<=", OP_SHL}, {">>=", OP_SHR}, {">>>=", OP_USHR}, {"&=", OP_AND}, {"|=", OP_OR}, {"^=", OP_XOR}, {"**=", OP_EXP}, {"&&=", OP_LAND}, {"||=", OP_LOR}, {"?\?=", OP_NULLISH} };
    size_t tl = strlen(p->t.p); if (!tl || p->t.p[tl - 1] != '=') return l;
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) if (T[i].s[0] == p->t.p[0] && !strcmp(p->t.p, T[i].s)) {
        if (!T[i].op && (l->type == N_ARRAY || l->type == N_OBJECT)) { l = to_pattern(p, l, 0); if (!l) return 0; }
        else if (!is_target(l) || strict_bad_target(p, l)) { syntax(p, "Invalid left-hand side in assignment"); return 0; }
        node *n = mk(p, N_ASSIGN); n->op = (uint8_t)T[i].op; n->a = l; next(p);
        n->b = assign(p, noin); return n->b ? n : 0;
    }
    return l;
}
static node *assign(P *p, int noin) {
    if (++p->depth > MAX_DEPTH) { syntax(p, "Expression nested too deeply"); p->depth--; return 0; }
    node *r = assign_(p, noin); p->depth--; return r;
}
static node *expr(P *p, int noin) {
    node *e = assign(p, noin);
    while (e && is_p(p, ",")) { next(p); node *n = mk(p, N_SEQ); n->a = e; n->b = assign(p, noin); if (!n->b) return 0; e = n; }
    return e;
}

static node *class_(P *p, int decl) {
    node *c = mk(p, N_CLASS); c->pos = p->t.pos; next(p);
    int saved_strict = p->strict; p->strict = 1;
    if (p->t.type == TK_IDENT && !name_is(p->t.s, "extends")) { if (check_binding(p, p->t.s)) goto fail; c->s = p->t.s; next(p); }
    else if (decl == 1) { syntax(p, "Syntax error: class name expected"); goto fail; }
    if (accept_k(p, "extends")) { c->a = call_expr(p); if (!c->a) goto fail; }
    if (expect_p(p, "{")) goto fail;
    node **tail = &c->c;
    while (!is_p(p, "}") && !p->err) {
        if (accept_p(p, ";")) continue;
        node *m = mk(p, N_CLASSMEMBER); int acc = 0, async = 0, gen = 0, computed = 0;
        if (is_id(p, "static")) { tok t = peek(p); if (!tok_is_p(&t, "(") && !tok_is_p(&t, "=") && !tok_is_p(&t, ";") && !tok_is_p(&t, "}")) { m->flags |= CM_STATIC; next(p); } }
        if ((m->flags & CM_STATIC) && is_p(p, "{")) {
            node *f = mk(p, N_FUNC); f->pos = p->t.pos; f->flags = FN_METHOD | FN_STRICT | FN_SIMPLE;
            fnsave sv = enter_fn(p, f); next(p); f->b = block_stmts(p); f->end = p->t.end; leave_fn(p, sv);
            if (expect_p(p, "}")) goto fail;
            m->flags |= CM_BLOCK; m->b = f; *tail = m; tail = &m->next; continue;
        }
        if (is_id(p, "get") || is_id(p, "set")) { tok t = peek(p); if (!ends_key(&t)) { acc = name_is(p->t.s, "get") ? CM_GET : CM_SET; next(p); } }
        else if (is_id(p, "async")) { tok t = peek(p); if (!ends_key(&t) && !t.nl) { async = 1; next(p); } }
        if (accept_p(p, "*")) gen = 1;
        uint32_t kpos = p->t.pos;
        node *k = prop_key(p, &computed); if (!k) goto fail;
        m->a = k; if (computed) m->flags |= CM_COMPUTED;
        if (acc || async || gen || is_p(p, "(")) {
            node *f = mk(p, N_FUNC); f->pos = kpos; f->flags = (uint16_t)(FN_METHOD | (async ? FN_ASYNC : 0) | (gen ? FN_GEN : 0));
            int isctor = !computed && !(m->flags & CM_STATIC) && k->type == N_STR && name_is(k->s, "constructor");
            if (isctor) {
                if (acc || async || gen || c->b) { syntax(p, "Invalid class constructor"); goto fail; }
                f->flags |= FN_CTOR | (c->a ? FN_DERIVED : 0);
            }
            if (!func_rest(p, f)) goto fail;
            if (isctor) { c->b = f; continue; }
            m->flags |= (uint16_t)acc; m->b = f;
        } else {
            m->flags |= CM_FIELD;
            node *f = mk(p, N_FUNC); f->pos = kpos; f->flags = FN_METHOD | FN_STRICT | FN_SIMPLE | FN_EXPRBODY;
            if (accept_p(p, "=")) { fnsave sv = enter_fn(p, f); f->b = assign(p, 0); f->end = p->prev.end; leave_fn(p, sv); if (!f->b) goto fail; m->b = f; }
            semi(p);
        }
        *tail = m; tail = &m->next;
    }
    c->end = p->t.end;
    p->strict = saved_strict;
    if (!c->b) {
        node *f = mk(p, N_FUNC); f->flags = (uint16_t)(FN_METHOD | FN_CTOR | FN_STRICT | FN_SIMPLE | (c->a ? FN_DERIVED : 0)); f->op = 1; c->b = f;
    }
    c->b->pos = c->pos; c->b->end = c->end;
    if (expect_p(p, "}")) return 0;
    p->closures++;
    return p->err ? 0 : c;
fail:
    p->strict = saved_strict; return 0;
}

static node *block_stmts(P *p) {
    node *head = 0, **tail = &head;
    while (!is_p(p, "}") && p->t.type != TK_EOF && !p->err) { node *s = stmt(p); if (!s) return 0; *tail = s; while (s->next) s = s->next; tail = &s->next; }
    return head;
}
static node *block(P *p) {
    node *n = mk(p, N_BLOCK);
    if (expect_p(p, "{")) return 0;
    node *sb = p->blk; p->blk = n;
    n->a = block_stmts(p);
    p->blk = sb;
    if (expect_p(p, "}")) return 0;
    return n;
}
static node *var_decls(P *p, int kind, int noin, int forhead) {
    node *v = mk(p, N_VAR), **tail = &v->a; v->op = (uint8_t)kind;
    do {
        node *d = mk(p, N_VARDECL);
        node *t = binding_target(p); if (!t) return 0;
        if (t->type == N_IDENT) d->s = t->s; else d->b = t;
        declare_pattern(p, t, kind);
        if (accept_p(p, "=")) { d->a = assign(p, noin); if (!d->a) return 0; }
        else if (!forhead && (kind == DK_CONST || d->b) ) { syntax(p, "Missing initializer in declaration"); return 0; }
        *tail = d; tail = &d->next;
    } while (accept_p(p, ","));
    return p->err ? 0 : v;
}
static node *loop_body(P *p) { p->in_iter++; node *b = stmt(p); p->in_iter--; return b; }
static int let_decl(P *p) {
    if (!is_id(p, "let")) return 0;
    tok t = peek(p);
    return t.type == TK_IDENT || tok_is_p(&t, "[") || tok_is_p(&t, "{");
}
static node *for_stmt(P *p) {
    next(p);
    int await = 0; if (is_id(p, "await")) { next(p); await = 1; p->fn->flags |= p->infunc ? FN_AWAITS : PROG_MODULE; }
    if (expect_p(p, "(")) return 0;
    node *n = mk(p, N_FOR), *init = 0; int kind = -1;
    node *sb = p->blk; p->blk = n; uint32_t cl = p->closures;
    if (!is_p(p, ";")) {
        if (is_k(p, "var")) { next(p); kind = DK_VAR; }
        else if (is_k(p, "const")) { next(p); kind = DK_CONST; }
        else if (let_decl(p)) { next(p); kind = DK_LET; }
        if (kind >= 0) init = var_decls(p, kind, 1, 1);
        else init = expr(p, 1);
        if (!init) goto fail;
    }
    int of = is_id(p, "of");
    if (of || is_k(p, "in")) {
        if (!init || (kind >= 0 && (init->a->next || (init->a->a && (of || kind != DK_VAR || p->strict))))) { syntax(p, "Invalid for-in/of left-hand side"); goto fail; }
        if (kind < 0) {
            if (init->type == N_ARRAY || init->type == N_OBJECT) { init = to_pattern(p, init, 0); if (!init) goto fail; }
            else if (!is_target(init)) { syntax(p, "Invalid for-in/of left-hand side"); goto fail; }
        }
        next(p); n->type = of ? N_FOROF : N_FORIN; n->a = init; n->b = of ? assign(p, 0) : expr(p, 0);
        if (!n->b || expect_p(p, ")")) goto fail;
        if (await) n->flags |= BF_AWAIT;
        n->d = loop_body(p); if (!n->d) goto fail;
    } else {
        if (await) { syntax(p, "for await needs 'of'"); goto fail; }
        if (kind == DK_CONST || (kind >= 0)) for (node *d = init->a; d; d = d->next) if (!d->a && (kind == DK_CONST || d->b)) { syntax(p, "Missing initializer in declaration"); goto fail; }
        n->a = init;
        if (expect_p(p, ";")) goto fail;
        if (!is_p(p, ";")) { n->b = expr(p, 0); if (!n->b) goto fail; }
        if (expect_p(p, ";")) goto fail;
        if (!is_p(p, ")")) { n->c = expr(p, 0); if (!n->c) goto fail; }
        if (expect_p(p, ")")) goto fail;
        n->d = loop_body(p); if (!n->d) goto fail;
    }
    p->blk = sb;
    if (p->closures != cl) n->flags |= BF_CLOSES;
    return n;
fail:
    p->blk = sb; return 0;
}
static node *class_decl(P *p, int decl) {
    node *c = class_(p, decl); if (!c) return 0;
    node *v = mk(p, N_VAR), *d = mk(p, N_VARDECL); v->op = DK_LET; v->a = d; d->s = c->s ? c->s : atom(p->J, "*default*"); d->a = c;
    add_lex(p, d->s, DK_LET);
    return v;
}
static node *func_decl(P *p, int async, int decl) {
    node *f = func(p, decl, async); if (!f) return 0;
    if (!f->s) f->s = atom(p->J, "*default*");
    node *n = mk(p, N_FUNCDECL); n->a = f;
    node *it = mk(p, N_ITEM), *scope = p->fn; it->a = f;
    if (p->blk != p->fn) {
        scope = p->blk; add_var(p, f->s);
        if (p->nbf == p->capbf) { uint32_t nc = p->capbf ? p->capbf * 2 : 16; node **nb = realloc(p->bf, nc * sizeof *nb); if (nb) { p->bf = nb; p->capbf = nc; } }
        if (p->nbf < p->capbf) p->bf[p->nbf++] = it;
    }
    node **t = &scope->d; while (*t) t = &(*t)->next; *t = it;
    return n;
}
static jstr *module_name(P *p) {
    if (p->t.type != TK_IDENT && p->t.type != TK_KEYWORD && p->t.type != TK_STR) { syntax(p, "Syntax error: name expected"); return 0; }
    jstr *s = p->t.s; next(p); return s;
}
static jstr *from_clause(P *p) {
    if (!is_id(p, "from")) { syntax(p, "'from' expected"); return 0; }
    next(p); if (p->t.type != TK_STR) { syntax(p, "Module specifier expected"); return 0; }
    jstr *s = p->t.s; next(p); return s;
}
static node *import_stmt(P *p) {
    node *n = mk(p, N_IMPORT), **tail = &n->a; next(p);
    if (p->t.type == TK_STR) { n->s = p->t.s; next(p); semi(p); return n; }
    #define SPEC(imp, loc) do { node *sp = mk(p, N_IMPORTSPEC); sp->s = (imp); sp->s2 = (loc); *tail = sp; tail = &sp->next; } while (0)
    int more = 1;
    if (p->t.type == TK_IDENT) { SPEC(atom(p->J, "default"), p->t.s); next(p); more = accept_p(p, ","); }
    if (more) {
        if (accept_p(p, "*")) { if (!is_id(p, "as")) { syntax(p, "'as' expected"); return 0; } next(p); jstr *loc = module_name(p); if (!loc) return 0; SPEC(atom(p->J, "*"), loc); }
        else {
            if (expect_p(p, "{")) return 0;
            while (!is_p(p, "}") && !p->err) {
                jstr *imp = module_name(p); if (!imp) return 0; jstr *loc = imp;
                if (is_id(p, "as")) { next(p); loc = module_name(p); if (!loc) return 0; }
                SPEC(imp, loc);
                if (!is_p(p, "}")) { if (expect_p(p, ",")) return 0; }
            }
            if (expect_p(p, "}")) return 0;
        }
    }
    #undef SPEC
    n->s = from_clause(p); if (!n->s) return 0;
    if (is_id(p, "assert") || is_k(p, "with")) { next(p); if (expect_p(p, "{")) return 0; while (!is_p(p, "}") && p->t.type != TK_EOF) next(p); if (expect_p(p, "}")) return 0; }
    semi(p); return n;
}
static node *export_stmt(P *p) {
    node *n = mk(p, N_EXPORT); next(p);
    if (accept_k(p, "default")) {
        n->op = 1;
        if (is_k(p, "function")) n->a = func_decl(p, 0, 2);
        else if (is_id(p, "async") && peek(p).type == TK_KEYWORD) { next(p); n->a = func_decl(p, 1, 2); }
        else if (is_k(p, "class")) n->a = class_decl(p, 2);
        else {
            node *e = assign(p, 0); if (!e) return 0;
            node *v = mk(p, N_VAR), *d = mk(p, N_VARDECL); v->op = DK_LET; v->a = d; d->s = atom(p->J, "*default*"); d->a = e; add_lex(p, d->s, DK_LET);
            n->a = v; semi(p);
        }
        return n->a ? n : 0;
    }
    if (accept_p(p, "*")) {
        node *sp = mk(p, N_IMPORTSPEC); sp->s = atom(p->J, "*"); n->b = sp;
        if (is_id(p, "as")) { next(p); sp->s2 = module_name(p); if (!sp->s2) return 0; }
        n->s = from_clause(p); if (!n->s) return 0;
        semi(p); return n;
    }
    if (accept_p(p, "{")) {
        node **tail = &n->b;
        while (!is_p(p, "}") && !p->err) {
            node *sp = mk(p, N_IMPORTSPEC); sp->s = module_name(p); if (!sp->s) return 0; sp->s2 = sp->s;
            if (is_id(p, "as")) { next(p); sp->s2 = module_name(p); if (!sp->s2) return 0; }
            *tail = sp; tail = &sp->next;
            if (!is_p(p, "}")) { if (expect_p(p, ",")) return 0; }
        }
        if (expect_p(p, "}")) return 0;
        if (is_id(p, "from")) { n->s = from_clause(p); if (!n->s) return 0; }
        semi(p); return n;
    }
    if (is_k(p, "var") || is_k(p, "const") || let_decl(p)) {
        int kind = is_k(p, "var") ? DK_VAR : is_k(p, "const") ? DK_CONST : DK_LET; next(p);
        n->a = var_decls(p, kind, 0, 0); if (!n->a) return 0; semi(p);
    } else if (is_k(p, "function")) n->a = func_decl(p, 0, 1);
    else if (is_id(p, "async")) { next(p); if (!is_k(p, "function")) { syntax(p, "Unexpected token after export"); return 0; } n->a = func_decl(p, 1, 1); }
    else if (is_k(p, "class")) n->a = class_decl(p, 1);
    else { syntax(p, "Unexpected token after export"); return 0; }
    return n->a ? n : 0;
}
static node *stmt_(P *p) {
    node *n;
    if (p->t.type == TK_PUNCT) {
        if (is_p(p, "{")) return block(p);
        if (is_p(p, ";")) { n = mk(p, N_EMPTY); next(p); return n; }
    }
    if (p->t.type == TK_KEYWORD) {
        if (is_k(p, "var") || is_k(p, "const")) { int kind = is_k(p, "var") ? DK_VAR : DK_CONST; next(p); n = var_decls(p, kind, 0, 0); if (!n) return 0; semi(p); return p->err ? 0 : n; }
        if (is_k(p, "function")) return func_decl(p, 0, 1);
        if (is_k(p, "class")) return class_decl(p, 1);
        if (is_k(p, "debugger")) { n = mk(p, N_EMPTY); next(p); semi(p); return n; }
        if (is_k(p, "import")) { tok t = peek(p); if (!tok_is_p(&t, "(") && !tok_is_p(&t, ".")) { if (!p->module || p->infunc) { syntax(p, "Cannot use import statement outside a module"); return 0; } return import_stmt(p); } }
        if (is_k(p, "export")) { if (!p->module || p->infunc) { syntax(p, "Unexpected token 'export'"); return 0; } return export_stmt(p); }
        if (is_k(p, "if")) {
            n = mk(p, N_IF); next(p);
            if (expect_p(p, "(")) return 0;
            n->a = expr(p, 0);
            if (!n->a || expect_p(p, ")")) return 0;
            n->b = stmt(p); if (!n->b) return 0;
            if (accept_k(p, "else")) { n->c = stmt(p); if (!n->c) return 0; }
            return n;
        }
        if (is_k(p, "while")) {
            n = mk(p, N_WHILE); next(p);
            if (expect_p(p, "(")) return 0;
            n->a = expr(p, 0);
            if (!n->a || expect_p(p, ")")) return 0;
            n->b = loop_body(p); return n->b ? n : 0;
        }
        if (is_k(p, "do")) {
            n = mk(p, N_DOWHILE); next(p); n->b = loop_body(p); if (!n->b) return 0;
            if (!accept_k(p, "while")) { syntax(p, "Syntax error: while expected"); return 0; }
            if (expect_p(p, "(")) return 0;
            n->a = expr(p, 0);
            if (!n->a || expect_p(p, ")")) return 0;
            accept_p(p, ";"); return n;
        }
        if (is_k(p, "for")) return for_stmt(p);
        if (is_k(p, "continue") || is_k(p, "break")) {
            int brk = is_k(p, "break"); n = mk(p, brk ? N_BREAK : N_CONTINUE); next(p);
            if (p->t.type == TK_IDENT && !p->t.nl) {
                n->s = p->t.s; int ok = 0;
                for (struct lbl *l = p->labels; l; l = l->up) if (l->name == n->s && (brk || l->loop)) ok = 1;
                if (!ok) { syntax(p, "Undefined label"); return 0; }
                next(p);
            } else if (brk ? !(p->in_iter || p->in_switch) : !p->in_iter) { syntax(p, brk ? "Illegal break statement" : "Illegal continue statement"); return 0; }
            semi(p); return p->err ? 0 : n;
        }
        if (is_k(p, "return")) {
            if (!p->infunc) { syntax(p, "Illegal return statement"); return 0; }
            n = mk(p, N_RETURN); next(p);
            if (!p->t.nl && !is_p(p, ";") && !is_p(p, "}") && p->t.type != TK_EOF) { n->a = expr(p, 0); if (!n->a) return 0; }
            semi(p); return p->err ? 0 : n;
        }
        if (is_k(p, "with")) {
            if (p->strict) { syntax(p, "with is not allowed in strict mode"); return 0; }
            n = mk(p, N_WITH); next(p);
            if (expect_p(p, "(")) return 0;
            n->a = expr(p, 0);
            if (!n->a || expect_p(p, ")")) return 0;
            n->b = stmt(p); return n->b ? n : 0;
        }
        if (is_k(p, "switch")) {
            n = mk(p, N_SWITCH); next(p);
            if (expect_p(p, "(")) return 0;
            n->a = expr(p, 0);
            if (!n->a || expect_p(p, ")") || expect_p(p, "{")) return 0;
            node **ct = &n->b; int hasdef = 0; p->in_switch++;
            node *sb = p->blk; p->blk = n;
            while (!is_p(p, "}") && !p->err) {
                node *c = mk(p, N_CASE);
                if (accept_k(p, "case")) { c->a = expr(p, 0); if (!c->a) return 0; }
                else if (accept_k(p, "default")) { if (hasdef) { syntax(p, "More than one default clause in switch"); return 0; } hasdef = 1; c->flags = 1; }
                else { syntax(p, "Syntax error: case expected"); return 0; }
                if (expect_p(p, ":")) return 0;
                node **st = &c->b;
                while (!is_p(p, "}") && !is_k(p, "case") && !is_k(p, "default") && !p->err && p->t.type != TK_EOF) { node *s = stmt(p); if (!s) return 0; *st = s; while (s->next) s = s->next; st = &s->next; }
                *ct = c; ct = &c->next;
            }
            p->blk = sb; p->in_switch--;
            if (expect_p(p, "}")) return 0;
            return n;
        }
        if (is_k(p, "throw")) {
            n = mk(p, N_THROW); next(p);
            if (p->t.nl) { syntax(p, "Illegal newline after throw"); return 0; }
            n->a = expr(p, 0); if (!n->a) return 0; semi(p); return p->err ? 0 : n;
        }
        if (is_k(p, "try")) {
            n = mk(p, N_TRY); next(p);
            if (!is_p(p, "{")) { syntax(p, "Syntax error: { expected"); return 0; }
            n->a = block(p); if (!n->a) return 0;
            if (accept_k(p, "catch")) {
                node *cb = mk(p, N_BLOCK), *sb = p->blk; p->blk = cb;
                if (accept_p(p, "(")) {
                    n->d = binding_target(p); if (!n->d) return 0;
                    declare_pattern(p, n->d, DK_LET);
                    if (expect_p(p, ")")) return 0;
                }
                if (!is_p(p, "{")) { syntax(p, "Syntax error: { expected"); return 0; }
                next(p); cb->a = block_stmts(p); p->blk = sb;
                if (p->err || expect_p(p, "}")) return 0;
                n->b = cb; n->flags |= 1;
            }
            if (accept_k(p, "finally")) {
                if (!is_p(p, "{")) { syntax(p, "Syntax error: { expected"); return 0; }
                n->c = block(p); if (!n->c) return 0; n->flags |= 2;
            }
            if (!n->flags) { syntax(p, "Missing catch or finally after try"); return 0; }
            return n;
        }
    }
    if (p->t.type == TK_IDENT) {
        if (let_decl(p)) { next(p); n = var_decls(p, DK_LET, 0, 0); if (!n) return 0; semi(p); return p->err ? 0 : n; }
        if (is_id(p, "async")) { tok t = peek(p); if (t.type == TK_KEYWORD && !t.nl && name_is(t.s, "function")) { next(p); return func_decl(p, 1, 1); } }
        node *e = expr(p, 0); if (!e) return 0;
        if (e->type == N_IDENT && is_p(p, ":")) {
            next(p);
            struct lbl l; l.name = e->s; l.up = p->labels; p->labels = &l;
            for (struct lbl *q = l.up; q; q = q->up) if (q->name == l.name) { syntax(p, "Duplicate label"); p->labels = l.up; return 0; }
            l.loop = is_k(p, "for") || is_k(p, "while") || is_k(p, "do");
            node *body = stmt(p); p->labels = l.up;
            if (!body) return 0;
            n = mk(p, N_LABEL); n->s = e->s; n->a = body; return n;
        }
        n = mk(p, N_EXPR); n->a = e; semi(p); return p->err ? 0 : n;
    }
    n = mk(p, N_EXPR); n->a = expr(p, 0); if (!n->a) return 0;
    semi(p); return p->err ? 0 : n;
}
static node *stmt(P *p) {
    if (++p->depth > MAX_DEPTH) { syntax(p, "Statement nested too deeply"); p->depth--; return 0; }
    node *r = stmt_(p); p->depth--; return r;
}

static int parse(JS *J, const char *src, uint32_t len, node **out, int module) {
    if (js_memory_short(J, (size_t)len * 10)) return js_throw(J, -1, "out of memory: script not loaded");
    jstr *s = js_utf16_from_utf8(J, src, len);
    if (!s) return js_throw(J, -1, "out of memory");
    s->h.flags |= SF_PERM;
    P p; memset(&p, 0, sizeof p);
    p.J = J; p.src = s; p.c = s->s; p.n = s->len; p.line = 1;
    node *prog = arena_alloc(&J->ast, sizeof(node), 8);
    if (!prog) return js_throw(J, -1, "out of memory");
    prog->type = N_PROGRAM; prog->src = s; p.fn = prog; p.blk = prog;
    p.module = module; p.strict = J->parse_strict || module; J->parse_strict = 0;
    next(&p);
    if (!p.strict) p.strict = use_strict(&p);
    if (p.strict) { prog->flags |= FN_STRICT; if (p.t.oct) syntax(&p, "Octal literal in strict mode"); }
    if (module) prog->flags |= PROG_MODULE;
    node **tail = &prog->b;
    while (p.t.type != TK_EOF && !p.err) {
        node *st = stmt(&p); if (!st) break;
        *tail = st; while (st->next) st = st->next; tail = &st->next;
    }
    annexb(&p, 0, prog); free(p.bf); free(p.names);
    if (p.err) return 1;
    *out = prog; return 0;
}
int js_parse_program(JS *J, const char *src, uint32_t len, node **out) { return parse(J, src, len, out, 0); }
int js_parse_module(JS *J, const char *src, uint32_t len, node **out) { return parse(J, src, len, out, 1); }

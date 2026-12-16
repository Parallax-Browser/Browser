#include "nest.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct { char *p; size_t n, cap; int fail; } sb;
static void add(sb *b, const char *s, size_t n) {
    if (b->fail) return;
    if (b->n + n + 1 > b->cap) { size_t c = b->cap ? b->cap : 1024; while (c < b->n + n + 1) c *= 2; if (c > (8u << 20)) { b->fail = 1; return; } char *p = realloc(b->p, c); if (!p) { b->fail = 1; return; } b->p = p; b->cap = c; }
    memcpy(b->p + b->n, s, n); b->n += n; b->p[b->n] = 0;
}
static void adds(sb *b, const char *s) { add(b, s, strlen(s)); }
static size_t skip_lit(const char *s, size_t i, size_t n) {
    if (s[i] == '/' && i + 1 < n && s[i + 1] == '*') { for (i += 2; i + 1 < n && !(s[i] == '*' && s[i + 1] == '/'); i++); return i + 2 < n ? i + 2 : n; }
    if (s[i] == '"' || s[i] == '\'') { char q = s[i]; for (i++; i < n && s[i] != q && s[i] != '\n'; i++) if (s[i] == '\\') i++; return i < n ? i + 1 : n; }
    if (s[i] == '\\') return i + 2 < n ? i + 2 : n;
    return i;
}
static const unsigned char special[256] = { ['/'] = 1, ['"'] = 1, ['\''] = 1, ['\\'] = 1, ['('] = 1, [')'] = 1, ['['] = 1, [']'] = 1, ['{'] = 1, ['}'] = 1, [';'] = 1 };
static size_t plain(const char *s, size_t i, size_t n) {
    while (i + 4 <= n && !(special[(unsigned char)s[i]] | special[(unsigned char)s[i + 1]] | special[(unsigned char)s[i + 2]] | special[(unsigned char)s[i + 3]])) i += 4;
    while (i < n && !special[(unsigned char)s[i]]) i++;
    return i;
}
static size_t scan(const char *s, size_t i, size_t n) {
    int d = 0;
    while ((i = plain(s, i, n)) < n) { size_t j = skip_lit(s, i, n); if (j != i) { i = j; continue; }
        char c = s[i]; if (c == '(' || c == '[') d++; else if ((c == ')' || c == ']') && d) d--; else if (!d && (c == '{' || c == ';' || c == '}')) return i; i++; }
    return n;
}
static size_t block_end(const char *s, size_t i, size_t n) {
    int d = 0;
    while ((i = plain(s, i, n)) < n) { size_t j = skip_lit(s, i, n); if (j != i) { i = j; continue; } if (s[i] == '{') d++; else if (s[i] == '}' && !--d) return i; i++; }
    return n;
}
static size_t skip_ws(const char *s, size_t i, size_t n) {
    for (;;) { while (i < n && (s[i] == ' ' || s[i] == '\n' || s[i] == '\t' || s[i] == '\r' || s[i] == '\f')) i++; if (i + 1 < n && s[i] == '/' && s[i + 1] == '*') { i = skip_lit(s, i, n); continue; } return i; }
}
static int at_is(const char *s, size_t n, const char *kw) { size_t k = strlen(kw); return n > k && !strncasecmp(s, kw, k) && !((s[k] >= 'a' && s[k] <= 'z') || s[k] == '-'); }
static int group_at(const char *s, size_t n) { return at_is(s, n, "@media") || at_is(s, n, "@supports") || at_is(s, n, "@layer") || at_is(s, n, "@container") || at_is(s, n, "@document") || at_is(s, n, "@scope") || at_is(s, n, "@starting-style"); }

int cs_has_nesting(const char *s, size_t n) {
    unsigned char st[32]; int d = 0; size_t i = 0;
    while (i < n) {
        i = skip_ws(s, i, n); if (i >= n) break;
        size_t e = scan(s, i, n); if (e >= n) break;
        if (s[e] == ';') { i = e + 1; continue; }
        if (s[e] == '}') { if (d) d--; i = e + 1; continue; }
        if (s[i] == '-' && i + 1 < n && s[i + 1] == '-') { i = block_end(s, e, n) + 1; continue; }
        if (d && !st[d - 1]) return 1;
        if (s[i] == '@' && !group_at(s + i, e - i)) { i = block_end(s, e, n) + 1; continue; }
        if (d >= 32) return 0;
        st[d++] = s[i] == '@'; i = e + 1;
    }
    return 0;
}
static int top_comma(const char *s, size_t n) {
    int d = 0; for (size_t i = 0; i < n;) { size_t j = skip_lit(s, i, n); if (j != i) { i = j; continue; } if (s[i] == '(' || s[i] == '[') d++; else if (s[i] == ')' || s[i] == ']') d--; else if (s[i] == ',' && !d) return 1; i++; } return 0;
}
static void combine(sb *out, const char *par, const char *s, size_t n) {
    size_t pl = strlen(par); int list = top_comma(par, pl), cplx = 0;
    for (size_t i = 0; i < pl; i++) if (par[i] == ' ' || par[i] == '>' || par[i] == '+' || par[i] == '~') cplx = 1;
    size_t a = 0; int d = 0, first = 1;
    for (size_t i = 0; i <= n; i++) {
        if (i < n) { size_t j = skip_lit(s, i, n); if (j != i) { i = j - 1; continue; } if (s[i] == '(' || s[i] == '[') d++; else if (s[i] == ')' || s[i] == ']') d--; if (s[i] != ',' || d) continue; }
        size_t x = skip_ws(s, a, i), y = i; while (y > x && (s[y - 1] == ' ' || s[y - 1] == '\n' || s[y - 1] == '\t' || s[y - 1] == '\r')) y--; a = i + 1;
        if (x >= y) continue;
        if (!first) adds(out, ","); first = 0;
        int amp = 0; for (size_t k = x; k < y; k++) { size_t j = skip_lit(s, k, y); if (j != k) { k = j - 1; continue; } if (s[k] == '&') amp = 1; }
        if (!amp) { if (list) { adds(out, ":is("); adds(out, par); adds(out, ")"); } else adds(out, par); adds(out, " "); add(out, s + x, y - x); continue; }
        for (size_t k = x; k < y; k++) {
            size_t j = skip_lit(s, k, y); if (j != k) { add(out, s + k, j - k); k = j - 1; continue; }
            if (s[k] != '&') { add(out, s + k, 1); continue; }
            if (list || (cplx && k != x)) { adds(out, ":is("); adds(out, par); adds(out, ")"); } else adds(out, par);
        }
    }
}
static void flat(sb *out, const char *s, size_t n, const char *par, int depth) {
    sb decl = { 0, 0, 0, 0 }; size_t i = 0;
#define FLUSH() do { if (decl.n && par) { adds(out, par); adds(out, "{"); add(out, decl.p, decl.n); adds(out, "}\n"); } decl.n = 0; } while (0)
    while (i < n && !out->fail) {
        i = skip_ws(s, i, n); if (i >= n) break;
        size_t e = scan(s, i, n);
        if (e < n && s[e] == '{' && i + 1 < n && s[i] == '-' && s[i + 1] == '-') { e = scan(s, block_end(s, e, n) + 1, n); }
        if (e >= n || s[e] != '{') { size_t x = e < n ? e : n; if (par && s[i] != '@') { add(&decl, s + i, x - i); add(&decl, ";", 1); } else if (!par) add(out, s + i, x < n ? x - i + 1 : x - i); i = x + 1; continue; }
        size_t be = block_end(s, e, n), bl = be - e - 1; if (be >= n) bl = n - e - 1;
        FLUSH();
        if (s[i] == '@') {
            add(out, s + i, e - i + 1);
            if (group_at(s + i, e - i) && depth < 16) flat(out, s + e + 1, bl, par, depth + 1); else add(out, s + e + 1, bl);
            adds(out, "}\n");
        } else if (depth < 16) {
            sb sel = { 0, 0, 0, 0 }; size_t y = e; while (y > i && (s[y - 1] == ' ' || s[y - 1] == '\n' || s[y - 1] == '\t' || s[y - 1] == '\r')) y--;
            if (par) combine(&sel, par, s + i, y - i); else add(&sel, s + i, y - i);
            if (sel.p && !sel.fail && sel.n < 4096) flat(out, s + e + 1, bl, sel.p, depth + 1);
            free(sel.p);
        }
        i = be + 1;
    }
    FLUSH(); free(decl.p);
#undef FLUSH
}
char *cs_flatten_nesting(const char *src, size_t n, size_t *len) {
    sb out = { 0, 0, 0, 0 }; flat(&out, src, n, 0, 0);
    if (out.fail || !out.p) { free(out.p); return 0; }
    *len = out.n; return out.p;
}

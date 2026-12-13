#include "html.h"
#include <ctype.h>
#include <string.h>

static void attrs_clear(html_token *x) {
    for (uint32_t i = 0; i < x->attrs.len; i++) {
        html_attr *a = vec_at(&x->attrs, sizeof(html_attr), i);
        strbuf_free(&a->name); strbuf_free(&a->value);
    }
    x->attrs.len = 0;
}
static void token_reset(html_token *x, html_token_type type) {
    strbuf_truncate(&x->text, 0); strbuf_truncate(&x->name, 0); strbuf_truncate(&x->pub, 0); strbuf_truncate(&x->sys, 0);
    attrs_clear(x);
    x->type = type; x->self_closing = x->has_pub = x->has_sys = x->force_quirks = 0;
}
static void token_init(html_token *x) {
    strbuf_init(&x->text, MEM_PARSE); strbuf_init(&x->name, MEM_PARSE); strbuf_init(&x->pub, MEM_PARSE); strbuf_init(&x->sys, MEM_PARSE);
    vec_init(&x->attrs, MEM_PARSE); x->type = HTML_TOKEN_TEXT; x->self_closing = x->has_pub = x->has_sys = x->force_quirks = 0;
}
static void token_free(html_token *x) {
    attrs_clear(x);
    strbuf_free(&x->text); strbuf_free(&x->name); strbuf_free(&x->pub); strbuf_free(&x->sys);
    vec_free(&x->attrs, sizeof(html_attr));
}

static int append_cp(strbuf *out, uint32_t cp) {
    uint8_t b[4]; uint32_t n;
    if (cp <= 0x7f) { b[0] = (uint8_t)cp; n = 1; }
    else if (cp <= 0x7ff) { b[0] = 0xc0 | (uint8_t)(cp >> 6); b[1] = 0x80 | (uint8_t)(cp & 63); n = 2; }
    else if (cp <= 0xffff) { b[0] = 0xe0 | (uint8_t)(cp >> 12); b[1] = 0x80 | (uint8_t)((cp >> 6) & 63); b[2] = 0x80 | (uint8_t)(cp & 63); n = 3; }
    else { b[0] = 0xf0 | (uint8_t)(cp >> 18); b[1] = 0x80 | (uint8_t)((cp >> 12) & 63); b[2] = 0x80 | (uint8_t)((cp >> 6) & 63); b[3] = 0x80 | (uint8_t)(cp & 63); n = 4; }
    return strbuf_append(out, b, n);
}
static const uint16_t cp1252_c1[32] = {
    0x20AC,0x81,0x201A,0x0192,0x201E,0x2026,0x2020,0x2021,0x02C6,0x2030,0x0160,0x2039,0x0152,0x8D,0x017D,0x8F,
    0x90,0x2018,0x2019,0x201C,0x201D,0x2022,0x2013,0x2014,0x02DC,0x2122,0x0161,0x203A,0x0153,0x9D,0x017E,0x0178 };
static int numeric_ref(const char *s, uint32_t n, uint32_t *consumed, uint32_t *cp) {
    if (n < 2 || s[0] != '&' || s[1] != '#') return 0;
    uint32_t i = 2, base = 10, value = 0;
    if (i < n && (s[i] == 'x' || s[i] == 'X')) { base = 16; i++; }
    uint32_t start = i;
    for (; i < n; i++) {
        char c = s[i]; uint32_t v;
        if (c >= '0' && c <= '9') v = c - '0';
        else if (base == 16 && c >= 'a' && c <= 'f') v = c - 'a' + 10;
        else if (base == 16 && c >= 'A' && c <= 'F') v = c - 'A' + 10;
        else break;
        if (value > (0x110000u - v) / base) value = 0x110000u;
        else value = value * base + v;
    }
    if (i == start) return 0;
    if (i < n && s[i] == ';') i++;
    if (value == 0 || (value >= 0xd800 && value <= 0xdfff) || value > 0x10ffff) value = 0xfffd;
    else if (value >= 0x80 && value <= 0x9f) value = cp1252_c1[value - 0x80];
    *consumed = i; *cp = value;
    return 1;
}
#include "html_entities_full.inc"
#define ENT_MAXNAME 32
static int ent_cmp(const char *a, uint32_t al, const char *b, uint32_t bl) {
    int c = memcmp(a, b, al < bl ? al : bl);
    return c ? c : (al == bl ? 0 : (al < bl ? -1 : 1));
}
static int ent_find(const char *name, uint32_t len, uint32_t *c1, uint32_t *c2) {
    char cur[ENT_MAXNAME + 1];
    uint32_t lo = 0, hi = (ENT_COUNT + ENT_BLOCK - 1) / ENT_BLOCK;
    while (hi - lo > 1) {
        uint32_t mid = lo + (hi - lo) / 2;
        const uint8_t *e = ent_blob + ent_blk[mid];
        if (ent_cmp((const char *)e + 2, e[1] & 0x3f, name, len) <= 0) lo = mid; else hi = mid;
    }
    const uint8_t *e = ent_blob + ent_blk[lo];
    uint32_t cur_len = 0;
    for (uint32_t i = lo * ENT_BLOCK; i < (lo + 1) * ENT_BLOCK && i < ENT_COUNT; i++) {
        uint32_t sh = e[0], sl = e[1] & 0x3f, two = e[1] & 0x80;
        memcpy(cur + sh, e + 2, sl); cur_len = sh + sl;
        e += 2 + sl;
        uint32_t v1 = (uint32_t)e[0] | (uint32_t)e[1] << 8 | (uint32_t)e[2] << 16, v2 = 0;
        e += 3;
        if (two) { v2 = (uint32_t)e[0] | (uint32_t)e[1] << 8; e += 2; }
        int c = ent_cmp(cur, cur_len, name, len);
        if (c == 0) { *c1 = v1; *c2 = v2; return 1; }
        if (c > 0) return 0;
    }
    return 0;
}
static int named_ref(const char *s, uint32_t n, int in_attr, uint32_t *consumed, uint32_t *cp, uint32_t *cp2) {
    uint32_t run = 0;
    while (run + 1 < n && run < ENT_MAXNAME && isalnum((unsigned char)s[run + 1])) run++;
    if (run < 2) return 0;
    if (run + 1 < n && s[run + 1] == ';' && ent_find(s + 1, run + 1, cp, cp2)) { *consumed = run + 2; return 1; }
    for (uint32_t l = run < 6 ? run : 6; l >= 2; l--) {
        if (!ent_find(s + 1, l, cp, cp2)) continue;
        unsigned char nx = l + 1 < n ? (unsigned char)s[l + 1] : 0;
        if (in_attr && (nx == '=' || isalnum(nx))) return 0;
        *consumed = l + 1; return 1;
    }
    return 0;
}

#define S(t) ((const char *)(t)->in.data)
static int ws(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\f' || c == '\r'; }
static int alpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int at(const html_tokenizer *t, uint32_t i) { return i < t->in.len ? (unsigned char)t->in.data[i] : -1; }
static int starts(const html_tokenizer *t, uint32_t i, const char *w, int ci) {
    for (; *w; w++, i++) { int c = at(t, i); if (c < 0 || (ci ? lower(c) != lower((unsigned char)*w) : c != (unsigned char)*w)) return 0; }
    return 1;
}
static void add_byte(strbuf *b, int c) {
    if (!c) { strbuf_append(b, "\xef\xbf\xbd", 3); return; }
    char x = (char)c; strbuf_append(b, &x, 1);
}
static void add_span(strbuf *b, const html_tokenizer *t, uint32_t from, uint32_t to) {
    for (uint32_t i = from, run = from; i <= to; i++) {
        if (i < to && t->in.data[i]) continue;
        if (i > run) strbuf_append(b, S(t) + run, i - run);
        if (i < to) add_byte(b, 0);
        run = i + 1;
    }
}
static uint32_t char_ref(const html_tokenizer *t, uint32_t i, strbuf *out, int in_attr) {
    uint32_t consumed = 0, cp = 0, cp2 = 0;
    if (numeric_ref(S(t) + i, t->in.len - i, &consumed, &cp) || named_ref(S(t) + i, t->in.len - i, in_attr, &consumed, &cp, &cp2)) {
        append_cp(out, cp); if (cp2) append_cp(out, cp2);
        return i + consumed;
    }
    strbuf_append(out, "&", 1);
    return i + 1;
}

static void finish_attr(html_token *x) {
    if (x->attrs.len < 2) return;
    html_attr *last = vec_at(&x->attrs, sizeof(html_attr), x->attrs.len - 1);
    for (uint32_t i = 0; i + 1 < x->attrs.len; i++) {
        html_attr *a = vec_at(&x->attrs, sizeof(html_attr), i);
        if (a->name.len == last->name.len && !memcmp(a->name.data, last->name.data, a->name.len)) {
            strbuf_free(&last->name); strbuf_free(&last->value); x->attrs.len--; return;
        }
    }
}
static int tag(html_tokenizer *t, uint32_t i, html_token_type type) {
    html_token *x = &t->current; token_reset(x, type);
    int c;
    while ((c = at(t, i)) >= 0 && !ws(c) && c != '/' && c != '>') { add_byte(&x->name, lower(c)); i++; }
    for (;;) {
        while (ws(c = at(t, i))) i++;
        if (c < 0) break;
        if (c == '>') { t->position = i + 1; return 1; }
        if (c == '/') {
            if (at(t, i + 1) == '>') { x->self_closing = 1; t->position = i + 2; return 1; }
            i++; continue;
        }
        html_attr *a = vec_push(&x->attrs, sizeof(html_attr));
        if (!a) break;
        strbuf_init(&a->name, MEM_PARSE); strbuf_init(&a->value, MEM_PARSE);
        add_byte(&a->name, lower(c)); i++;
        while ((c = at(t, i)) >= 0 && !ws(c) && c != '/' && c != '>' && c != '=') { add_byte(&a->name, lower(c)); i++; }
        while (ws(c = at(t, i))) i++;
        if (c != '=') { finish_attr(x); continue; }
        i++;
        while (ws(c = at(t, i))) i++;
        if (c == '"' || c == '\'') {
            int q = c; i++;
            while ((c = at(t, i)) >= 0 && c != q) { if (c == '&') i = char_ref(t, i, &a->value, 1); else { add_byte(&a->value, c); i++; } }
            if (c < 0) break;
            i++;
        } else {
            while ((c = at(t, i)) >= 0 && !ws(c) && c != '>') { if (c == '&') i = char_ref(t, i, &a->value, 1); else { add_byte(&a->value, c); i++; } }
        }
        finish_attr(x);
    }
    t->position = t->in.len;
    return 0;
}

static void comment(html_tokenizer *t, uint32_t i) {
    token_reset(&t->current, HTML_TOKEN_COMMENT);
    if (at(t, i) == '>') { t->position = i + 1; return; }
    if (at(t, i) == '-' && at(t, i + 1) == '>') { t->position = i + 2; return; }
    uint32_t j = i, end = t->in.len, next = t->in.len;
    for (; j < t->in.len; j++) {
        if (at(t, j) != '-' || at(t, j + 1) != '-') continue;
        if (at(t, j + 2) == '>') { end = j; next = j + 3; break; }
        if (at(t, j + 2) == '!' && at(t, j + 3) == '>') { end = j; next = j + 4; break; }
    }
    if (next == t->in.len && end == t->in.len) {
        if (end >= i + 3 && starts(t, end - 3, "--!", 0)) end -= 3;
        else if (end >= i + 2 && starts(t, end - 2, "--", 0)) end -= 2;
        else if (end >= i + 1 && at(t, end - 1) == '-') end -= 1;
    }
    add_span(&t->current.text, t, i, end);
    t->position = next;
}
static void bogus_comment(html_tokenizer *t, uint32_t i) {
    token_reset(&t->current, HTML_TOKEN_COMMENT);
    uint32_t j = i; while (j < t->in.len && t->in.data[j] != '>') j++;
    add_span(&t->current.text, t, i, j);
    t->position = j < t->in.len ? j + 1 : j;
}
static void doctype(html_tokenizer *t, uint32_t i) {
    html_token *x = &t->current; token_reset(x, HTML_TOKEN_DOCTYPE);
    uint32_t begin = i; i += 7; int c;
    while (ws(at(t, i))) i++;
    if (at(t, i) == '>' || at(t, i) < 0) { x->force_quirks = 1; goto end; }
    while ((c = at(t, i)) >= 0 && !ws(c) && c != '>') { add_byte(&x->name, lower(c)); i++; }
    while (ws(at(t, i))) i++;
    if (at(t, i) == '>') goto end;
    if (at(t, i) < 0) { x->force_quirks = 1; goto end; }
    int is_pub = starts(t, i, "public", 1), is_sys = starts(t, i, "system", 1);
    if (!is_pub && !is_sys) { x->force_quirks = 1; goto end; }
    i += 6;
    for (int part = is_pub ? 0 : 1; part < 2; part++) {
        while (ws(at(t, i))) i++;
        c = at(t, i);
        if (c != '"' && c != '\'') { if (part == 0 || is_sys || c < 0) x->force_quirks = 1; else if (c != '>') x->force_quirks = 1; goto end; }
        int q = c; i++;
        strbuf *o = part ? &x->sys : &x->pub;
        if (part) x->has_sys = 1; else x->has_pub = 1;
        while ((c = at(t, i)) >= 0 && c != q && c != '>') { add_byte(o, c); i++; }
        if (c != q) { x->force_quirks = 1; goto end; }
        i++;
    }
    while (ws(at(t, i))) i++;
    if (at(t, i) < 0) x->force_quirks = 1;
end:
    while (i < t->in.len && t->in.data[i] != '>') i++;
    if (i >= t->in.len && !x->force_quirks) x->force_quirks = 1;
    add_span(&x->text, t, begin, i);
    t->position = i < t->in.len ? i + 1 : i;
}
static int markup(html_tokenizer *t, uint32_t i) {
    int c = at(t, i + 1);
    if (c == '!') {
        if (starts(t, i + 2, "--", 0)) comment(t, i + 4);
        else if (starts(t, i + 2, "doctype", 1)) doctype(t, i + 2);
        else if (t->allow_cdata && starts(t, i + 2, "[CDATA[", 0)) {
            uint32_t b = i + 9, j = b;
            while (j < t->in.len && !starts(t, j, "]]>", 0)) j++;
            token_reset(&t->current, HTML_TOKEN_TEXT);
            strbuf_append(&t->current.text, S(t) + b, j - b);
            t->position = j < t->in.len ? j + 3 : j;
            return t->current.text.len ? 1 : 2;
        } else bogus_comment(t, i + 2);
        return 1;
    }
    if (c == '?') { bogus_comment(t, i + 1); return 1; }
    if (c == '/') {
        int d = at(t, i + 2);
        if (alpha(d)) return tag(t, i + 2, HTML_TOKEN_END_TAG) ? 1 : 2;
        if (d == '>') { t->position = i + 3; return 2; }
        if (d < 0) return 0;
        bogus_comment(t, i + 2); return 1;
    }
    if (alpha(c)) return tag(t, i + 1, HTML_TOKEN_START_TAG) ? 1 : 2;
    return 0;
}
static int raw_end(const html_tokenizer *t, uint32_t i) {
    if (!t->raw_tag.len || at(t, i) != '<' || at(t, i + 1) != '/') return 0;
    for (uint32_t k = 0; k < t->raw_tag.len; k++) { int c = at(t, i + 2 + k); if (c < 0 || lower(c) != t->raw_tag.data[k]) return 0; }
    int d = at(t, i + 2 + t->raw_tag.len);
    return d == '>' || d == '/' || ws(d);
}
static int script_word(const html_tokenizer *t, uint32_t i) {
    if (!starts(t, i, "script", 1)) return 0;
    int d = at(t, i + 6);
    return d == '>' || d == '/' || ws(d);
}
static uint32_t script_end(const html_tokenizer *t, uint32_t i) {
    int st = 0;
    while (i < t->in.len) {
        if (st != 2 && raw_end(t, i)) return i;
        if (st == 0 && starts(t, i, "<!--", 0)) { st = 1; i += 2; continue; }
        if (st && starts(t, i, "-->", 0)) { st = 0; i += 3; continue; }
        if (st == 1 && at(t, i) == '<' && script_word(t, i + 1)) { st = 2; i += 7; continue; }
        if (st == 2 && at(t, i) == '<' && at(t, i + 1) == '/' && script_word(t, i + 2)) { st = 1; i += 8; continue; }
        i++;
    }
    return i;
}

html_token *html_tokenizer_next(html_tokenizer *t) {
    for (;;) {
        uint32_t i = t->position;
        if (i >= t->in.len) { token_reset(&t->current, HTML_TOKEN_EOF); return &t->current; }
        if (t->state == HTML_STATE_PLAINTEXT) {
            token_reset(&t->current, HTML_TOKEN_TEXT); add_span(&t->current.text, t, i, t->in.len); t->position = t->in.len; return &t->current;
        }
        if (t->state != HTML_STATE_DATA) {
            if (raw_end(t, i)) {
                t->state = HTML_STATE_DATA; strbuf_truncate(&t->raw_tag, 0);
                if (tag(t, i + 2, HTML_TOKEN_END_TAG)) return &t->current;
                continue;
            }
            token_reset(&t->current, HTML_TOKEN_TEXT);
            if (t->state == HTML_STATE_SCRIPT) { uint32_t e = script_end(t, i); add_span(&t->current.text, t, i, e); t->position = e; }
            else {
                uint32_t j = i, run = i;
                while (j < t->in.len && !raw_end(t, j)) {
                    if (t->state == HTML_STATE_RCDATA && t->in.data[j] == '&') { add_span(&t->current.text, t, run, j); run = j = char_ref(t, j, &t->current.text, 0); }
                    else j++;
                }
                add_span(&t->current.text, t, run, j); t->position = j;
            }
            return &t->current;
        }
        if (at(t, i) == '<') {
            int r = markup(t, i);
            if (r == 1) return &t->current;
            if (r == 2) continue;
        }
        token_reset(&t->current, HTML_TOKEN_TEXT);
        uint32_t j = i, run = i;
        while (j < t->in.len) {
            char c = t->in.data[j];
            if (c == '<' && j > i) {
                int d = at(t, j + 1);
                if (d == '!' || d == '?' || alpha(d) || (d == '/' && at(t, j + 2) >= 0)) break;
                j++;
            } else if (c == '&') {
                strbuf_append(&t->current.text, S(t) + run, j - run); run = j = char_ref(t, j, &t->current.text, 0);
            } else j++;
        }
        strbuf_append(&t->current.text, S(t) + run, j - run);
        t->position = j;
        return &t->current;
    }
}

int html_tokenizer_init(html_tokenizer *t) {
    if (!t) return 0;
    memset(t, 0, sizeof *t);
    strbuf_init(&t->in, MEM_PARSE); strbuf_init(&t->raw_tag, MEM_PARSE);
    vec_init(&t->tokens, MEM_PARSE);
    token_init(&t->current);
    return 1;
}
void html_tokenizer_set_raw(html_tokenizer *t, html_state s, const char *name) {
    t->state = s; strbuf_truncate(&t->raw_tag, 0); if (name) strbuf_append_cstr(&t->raw_tag, name);
}
static int normalize(strbuf *out, const char *s, uint32_t n, uint8_t *last_cr) {
    uint32_t run = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (s[i] == '\n' && *last_cr) { if (i > run && !strbuf_append(out, s + run, i - run)) return 0; run = i + 1; }
        else if (s[i] == '\r') { if (i > run && !strbuf_append(out, s + run, i - run)) return 0; if (!strbuf_append(out, "\n", 1)) return 0; run = i + 1; }
        *last_cr = s[i] == '\r';
    }
    return n > run ? strbuf_append(out, s + run, n - run) : 1;
}
int html_tokenizer_feed(html_tokenizer *t, const char *data, uint32_t len) {
    if (!t || (!data && len)) return 0;
    if (!strbuf_reserve(&t->in, len)) return 0;
    return normalize(&t->in, data, len, &t->last_cr);
}
int html_tokenizer_insert(html_tokenizer *t, const char *s, uint32_t n) {
    strbuf r; strbuf_init(&r, MEM_PARSE); uint8_t cr = 0;
    uint32_t pos = t->position < t->in.len ? t->position : t->in.len;
    if (!strbuf_append(&r, t->in.data ? S(t) : "", pos) || !normalize(&r, s, n, &cr) ||
        (t->in.len > pos && !strbuf_append(&r, S(t) + pos, t->in.len - pos))) { strbuf_free(&r); return 0; }
    strbuf_free(&t->in); t->in = r;
    return 1;
}
int html_tokenizer_finish(html_tokenizer *t) {
    if (!t) return 0;
    for (;;) {
        html_token *x = html_tokenizer_next(t);
        html_token *out = vec_push(&t->tokens, sizeof(html_token));
        if (!out) return 0;
        memcpy(out, x, sizeof *out); token_init(&t->current);
        if (out->type == HTML_TOKEN_EOF) return 1;
        if (out->type == HTML_TOKEN_START_TAG) {
            const char *n = strbuf_cstr(&out->name);
            if (!strcmp(n, "title") || !strcmp(n, "textarea")) html_tokenizer_set_raw(t, HTML_STATE_RCDATA, n);
            else if (!strcmp(n, "style") || !strcmp(n, "xmp") || !strcmp(n, "iframe") || !strcmp(n, "noembed") || !strcmp(n, "noframes")) html_tokenizer_set_raw(t, HTML_STATE_RAWTEXT, n);
            else if (!strcmp(n, "script")) html_tokenizer_set_raw(t, HTML_STATE_SCRIPT, n);
            else if (!strcmp(n, "plaintext")) t->state = HTML_STATE_PLAINTEXT;
        }
    }
}
uint32_t html_token_count(const html_tokenizer *t) { return t ? t->tokens.len : 0; }
html_token *html_token_at(html_tokenizer *t, uint32_t index) {
    return t ? vec_at(&t->tokens, sizeof(html_token), index) : 0;
}
void html_tokenizer_free(html_tokenizer *t) {
    if (!t) return;
    for (uint32_t i = 0; i < t->tokens.len; i++) { html_token *x = vec_at(&t->tokens, sizeof(html_token), i); if (x) token_free(x); }
    vec_free(&t->tokens, sizeof(html_token));
    strbuf_free(&t->in); strbuf_free(&t->raw_tag);
    token_free(&t->current);
}

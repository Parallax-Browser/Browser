#include "lint.h"
#include "../paint/font.h"
#include <ctype.h>
#include <strings.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

uint32_t cs_anon_style(cs_set *s, uint32_t parent_style, int display) {
    uint32_t t = cs_compute_text_style(s, parent_style);
    cstyle c = *cs_style(s, t); c.display = (uint8_t)display;
    extern uint32_t cs_intern_public(cs_set *s, const cstyle *c);
    return cs_intern_public(s, &c);
}

typedef struct { char name[32]; int value; } counter_t;
typedef struct { layout *L; int quote_depth, depth; uint32_t mark; vec cb; } G;

uint32_t lb_new_box(layout *L, int type, uint32_t node, uint32_t style) {
    uint32_t id = pool_alloc(&L->boxes); lbox *b = lb_box(L, id); if (!b) { L->err = 1; return 0; }
    b->type = (uint8_t)type; b->node = node; b->style = style; return id;
}
void lb_append(layout *L, uint32_t parent, uint32_t child) {
    lbox *p = lb_box(L, parent), *c = lb_box(L, child); if (!p || !c) return;
    c->parent = parent; c->prev = p->last; c->next = 0;
    if (p->last) lb_box(L, p->last)->next = child; else p->first = child;
    p->last = child;
}
static void detach(layout *L, uint32_t id) {
    lbox *b = lb_box(L, id), *p = lb_box(L, b->parent);
    if (b->prev) lb_box(L, b->prev)->next = b->next; else if (p) p->first = b->next;
    if (b->next) lb_box(L, b->next)->prev = b->prev; else if (p) p->last = b->prev;
    b->parent = b->prev = b->next = 0;
}
const char *lb_text(const layout *L, const lbox *b) { return (const char *)L->text.data + b->text_off; }
static uint32_t add_text(layout *L, const char *s, uint32_t n) { uint32_t off = L->text.len; strbuf_append(&L->text, s, n); return off; }
uint32_t lb_font_for(const cstyle *c) {
    if (c->web_face) { int w = font_web_pick(c->web_face, c->font_weight); if (w >= 0) return (uint32_t)w; }
    int fam = c->font_family == FF_MONO ? 2 : (c->font_family == FF_SANS || c->font_family == FF_FANTASY) ? 0 : 1;
    if (c->font_family == FF_CURSIVE) fam = 1;
    return (uint32_t)(fam * 2 + (c->font_weight >= 600 ? 1 : 0));
}

static counter_t *ctr_find(layout *L, const char *name) {
    for (uint32_t i = L->counters.len; i-- > 0;) { counter_t *c = vec_at(&L->counters, sizeof(counter_t), i); if (!strcmp(c->name, name)) return c; }
    return 0;
}
static void ctr_reset(G *g, const char *name, int v) {
    layout *L = g->L; counter_t *c = ctr_find(L, name);
    uint32_t idx = c ? (uint32_t)(c - (counter_t *)L->counters.data) : 0;
    if (c && idx >= g->mark) { c->value = v; return; }
    counter_t *n = vec_push(&L->counters, sizeof(counter_t)); if (!n) return; snprintf(n->name, sizeof n->name, "%s", name); n->value = v;
}
static void ctr_inc(G *g, const char *name, int by) {
    counter_t *c = ctr_find(g->L, name);
    if (!c) { ctr_reset(g, name, 0); c = ctr_find(g->L, name); }
    if (c) c->value += by;
}
static void ctr_list(const cs_set *s, uint32_t off, void (*fn)(G *, const char *, int), G *g) {
    const char *p = cs_extra(s, off);
    while (*p) { const char *nm = p; p += strlen(p) + 1; int v = atoi(p); p += strlen(p) + 1; fn(g, nm, v); }
}
static void fmt_roman(int n, int upper, char *out) {
    static const int v[] = { 1000, 900, 500, 400, 100, 90, 50, 40, 10, 9, 5, 4, 1 };
    static const char *const lo[] = { "m", "cm", "d", "cd", "c", "xc", "l", "xl", "x", "ix", "v", "iv", "i" }, *const up[] = { "M", "CM", "D", "CD", "C", "XC", "L", "XL", "X", "IX", "V", "IV", "I" };
    out[0] = 0; if (n <= 0 || n >= 4000) { snprintf(out, 16, "%d", n); return; }
    for (int i = 0; i < 13; i++) while (n >= v[i]) { strcat(out, upper ? up[i] : lo[i]); n -= v[i]; }
}
static void fmt_alpha(int n, int upper, char *out) {
    char t[16]; int k = 0; if (n <= 0) { snprintf(out, 16, "%d", n); return; }
    while (n > 0 && k < 14) { n--; t[k++] = (char)((upper ? 'A' : 'a') + n % 26); n /= 26; }
    for (int i = 0; i < k; i++) out[i] = t[k - 1 - i]; out[k] = 0;
}
static void fmt_counter(int n, int style, char *out) {
    static const char *const greek[] = { "α", "β", "γ", "δ", "ε", "ζ", "η", "θ", "ι", "κ", "λ", "μ", "ν", "ξ", "ο", "π", "ρ", "σ", "τ", "υ", "φ", "χ", "ψ", "ω" };
    switch (style) {
    case LS_DECIMAL_LEADING_ZERO: snprintf(out, 16, "%s%d", n >= 0 && n < 10 ? "0" : "", n); break;
    case LS_LOWER_ROMAN: fmt_roman(n, 0, out); break; case LS_UPPER_ROMAN: fmt_roman(n, 1, out); break;
    case LS_LOWER_LATIN: fmt_alpha(n, 0, out); break; case LS_UPPER_LATIN: fmt_alpha(n, 1, out); break;
    case LS_LOWER_GREEK: if (n >= 1 && n <= 24) snprintf(out, 16, "%s", greek[n - 1]); else snprintf(out, 16, "%d", n); break;
    case LS_DISC: snprintf(out, 16, "\xe2\x80\xa2"); break; case LS_CIRCLE: snprintf(out, 16, "\xe2\x97\x8b"); break; case LS_SQUARE: snprintf(out, 16, "\xe2\x96\xa0"); break;
    case LS_NONE: out[0] = 0; break;
    default: snprintf(out, 16, "%d", n); break;
    }
}
static int style_from_name(const char *n) {
    static const char *const names[] = { "disc", "circle", "square", "decimal", "decimal-leading-zero", "lower-roman", "upper-roman", "lower-greek", "lower-latin", "upper-latin", "armenian", "georgian", "none" };
    for (int i = 0; i < 13; i++) if (!strcmp(n, names[i])) return i;
    if (!strcmp(n, "lower-alpha")) return LS_LOWER_LATIN; if (!strcmp(n, "upper-alpha")) return LS_UPPER_LATIN;
    return LS_DECIMAL;
}

static const cstyle *sty(layout *L, uint32_t id) { return cs_style(L->s, id); }
static int is_block_display(int d) { return d == D_FLEX || d == D_GRID || d == D_FLOW_ROOT || d == D_BLOCK || d == D_LIST_ITEM || d == D_RUN_IN || d == D_TABLE; }
static int is_table_part(int t) { return t >= BT_TCAPTION && t <= BT_TCOL; }
static int inline_level(const lbox *b, const cstyle *c) {
    if (b->flags & (BF_FLOAT | BF_ABS)) return 0;
    switch (b->type) {
    case BT_INLINE: case BT_TEXT: case BT_ATOMIC: case BT_BR: return 1;
    case BT_MARKER: return (b->flags & BF_MARKER_INSIDE) != 0;
    case BT_REPLACED: case BT_TABLE: return c && (c->display == D_INLINE || c->display == D_INLINE_BLOCK || c->display == D_INLINE_TABLE);
    default: return 0;
    }
}
static int media_el(layout *L, uint32_t n) { if (!L->env.media_size) return 0; const char *nm = dom_node_name(L->d, n); return !strcmp(nm, "video") || !strcmp(nm, "audio"); }
static int has_block_desc(layout *L, uint32_t node, int depth) {
    if (depth > 12) return 0;
    dom_flat it; int found = 0;
    for (uint32_t k = dom_flat_first(L->d, node, &it); k && !found; k = dom_flat_next(L->d, &it)) {
        if (dom_node_kind(L->d, k) != DOM_ELEMENT) continue;
        const cstyle *c = sty(L, cs_node_style(L->s, k)); if (!c || c->display == D_NONE) continue;
        if (c->floatp != FL_NONE || c->position == POS_ABSOLUTE || c->position == POS_FIXED) continue;
        if (is_block_display(c->display)) found = 1;
        if (c->display == D_CONTENTS && has_block_desc(L, k, depth + 1)) found = 1;
        if (c->display == D_INLINE && !media_el(L, k) && has_block_desc(L, k, depth + 1)) found = 1;
    }
    dom_flat_end(&it); return found;
}
static int ends_ci(const char *s, size_t n, const char *suf) {
    size_t m = strlen(suf); if (n < m) return 0;
    for (size_t i = 0; i < m; i++) if (tolower((unsigned char)s[n - m + i]) != suf[i]) return 0;
    return 1;
}
static int image_like_object(dom_document *d, uint32_t el, const char **url) {
    const char *type = dom_attr_a(d, el, dom_a_atom[A_type]), *data = dom_attr_a(d, el, dom_a_atom[A_data]);
    if (!data) return 0;
    size_t n = strlen(data);
    int img = (type && !strncmp(type, "image/", 6)) || (!type && !strncmp(data, "data:image/", 11)) || ends_ci(data, n, ".gif") || ends_ci(data, n, ".png") || ends_ci(data, n, ".jpg") || ends_ci(data, n, ".jpeg");
    if (img) *url = data; return img;
}

static void gen_node(G *g, uint32_t parent, uint32_t node);
int lb_html_object(dom_document *d, uint32_t el, const char **url) {
    const char *type = dom_attr_a(d, el, dom_a_atom[A_type]), *data = dom_attr_a(d, el, dom_a_atom[A_data]);
    if (!data || !*data) return 0;
    size_t n = strlen(data);
    int html = type ? !strcasecmp(type, "text/html") || !strcasecmp(type, "application/xhtml+xml") : ends_ci(data, n, ".htm") || ends_ci(data, n, ".html") || !strncasecmp(data, "data:text/html", 14);
    if (html) *url = data; return html;
}
static void gen_children(G *g, uint32_t parent_box, uint32_t node);

static int ws_only_collapsible(layout *L, uint32_t first, uint32_t last_excl_next) {
    (void)last_excl_next;
    for (uint32_t c = first; c; c = lb_box(L, c)->next) {
        lbox *b = lb_box(L, c); if (b->type != BT_TEXT) return 0;
        const cstyle *st = sty(L, b->style); if (st->white_space == WS_PRE || st->white_space == WS_PRE_WRAP) return 0;
        const char *t = lb_text(L, b); for (uint32_t i = 0; i < b->text_len; i++) if (!isspace((unsigned char)t[i])) return 0;
    }
    return 1;
}
static int is_neutral(layout *L, lbox *b) { (void)L; return (b->flags & (BF_FLOAT | BF_ABS)) || b->type == BT_ABSPOS_ANCHOR || (b->type == BT_MARKER && !(b->flags & BF_MARKER_INSIDE)); }
static int is_ws_text(layout *L, lbox *b) {
    if (b->type != BT_TEXT) return 0;
    const cstyle *st = sty(L, b->style); if (st->white_space == WS_PRE || st->white_space == WS_PRE_WRAP) return 0;
    const char *t = lb_text(L, b); for (uint32_t i = 0; i < b->text_len; i++) if (!isspace((unsigned char)t[i])) return 0;
    return 1;
}
static uint32_t wrap_in(G *g, uint32_t pid, uint32_t first, uint32_t last, int type, int display);
static void wrap_anon_blocks(G *g, uint32_t pid) {
    layout *L = g->L; lbox *p = lb_box(L, pid);
    int has_block = 0;
    for (uint32_t c = p->first; c; c = lb_box(L, c)->next) { lbox *b = lb_box(L, c); if (!is_neutral(L, b) && !inline_level(b, sty(L, b->style))) has_block = 1; }
    if (!has_block) return;
    uint32_t c = p->first;
    while (c) {
        lbox *b = lb_box(L, c);
        if (!inline_level(b, sty(L, b->style)) && !is_neutral(L, b)) { c = b->next; continue; }
        if (is_neutral(L, b)) { c = b->next; continue; }
        uint32_t first = c, last = c, k = b->next;
        while (k) { lbox *kb = lb_box(L, k); if (inline_level(kb, sty(L, kb->style)) || is_neutral(L, kb)) { last = k; k = kb->next; } else break; }
        uint32_t after = lb_box(L, last)->next;
        while (first != last) { lbox *fb = lb_box(L, first); if (is_neutral(L, fb)) first = fb->next; else if (is_ws_text(L, fb)) { uint32_t nx = fb->next; detach(L, first); first = nx; } else break; }
        while (first != last) { lbox *lb2 = lb_box(L, last); if (is_neutral(L, lb2)) last = lb2->prev; else if (is_ws_text(L, lb2)) { uint32_t pv = lb2->prev; detach(L, last); last = pv; } else break; }
        { lbox *fb = lb_box(L, first); if (first == last && (is_neutral(L, fb) || is_ws_text(L, fb))) { if (is_ws_text(L, fb)) detach(L, first); c = after; continue; } }
        uint32_t anon = lb_new_box(L, BT_BLOCK, 0, cs_anon_style(L->s, lb_box(L, pid)->style, D_BLOCK)); if (!anon) return;
        lb_box(L, anon)->flags |= BF_ANON;
        p = lb_box(L, pid); lbox *fb = lb_box(L, first); uint32_t before = fb->prev; lbox *lbb = lb_box(L, last); uint32_t after2 = lbb->next;
        lbox *ab = lb_box(L, anon); ab->parent = pid; ab->prev = before; ab->next = after2;
        if (before) lb_box(L, before)->next = anon; else p->first = anon;
        if (after2) lb_box(L, after2)->prev = anon; else p->last = anon;
        fb->prev = 0; lbb->next = 0;
        for (uint32_t q = first; q; q = lb_box(L, q)->next) lb_box(L, q)->parent = anon;
        ab->first = first; ab->last = last;
        c = after2; (void)after;
    }
}
static void wrap_flex_items(G *g, uint32_t pid) {
    layout *L = g->L; uint32_t c = lb_box(L, pid)->first;
    while (c) {
        lbox *b = lb_box(L, c); if (b->type != BT_TEXT && b->type != BT_BR) { if (b->type != BT_ABSPOS_ANCHOR) b->flags &= (uint16_t)~BF_INLINE_LEVEL; c = b->next; continue; }
        uint32_t first = c, last = c, k = b->next; int ws = is_ws_text(L, b);
        while (k) { lbox *kb = lb_box(L, k); if (kb->type != BT_TEXT && kb->type != BT_BR) break; if (!is_ws_text(L, kb)) ws = 0; last = k; k = kb->next; }
        if (ws) { for (uint32_t q = first;;) { uint32_t nx = lb_box(L, q)->next; int stop = q == last; detach(L, q); if (stop) break; q = nx; } c = k; continue; }
        uint32_t anon = wrap_in(g, pid, first, last, BT_BLOCK, D_BLOCK); if (!anon) return;
        lb_box(L, anon)->flags |= BF_BFC;
        c = k;
    }
}
static uint32_t wrap_in(G *g, uint32_t pid, uint32_t first, uint32_t last, int type, int display) {
    layout *L = g->L; lbox *p = lb_box(L, pid);
    uint32_t anon = lb_new_box(L, type, 0, cs_anon_style(L->s, p->style, display)); if (!anon) return 0;
    lb_box(L, anon)->flags |= BF_ANON; p = lb_box(L, pid);
    lbox *fb = lb_box(L, first); uint32_t before = fb->prev, after = lb_box(L, last)->next;
    lbox *ab = lb_box(L, anon); ab->parent = pid; ab->prev = before; ab->next = after;
    if (before) lb_box(L, before)->next = anon; else p->first = anon;
    if (after) lb_box(L, after)->prev = anon; else p->last = anon;
    fb->prev = 0; lb_box(L, last)->next = 0;
    for (uint32_t q = first; q; q = lb_box(L, q)->next) lb_box(L, q)->parent = anon;
    ab->first = first; ab->last = last; return anon;
}
static void fix_table_children(G *g, uint32_t pid) {
    layout *L = g->L; lbox *p = lb_box(L, pid); int pt = p->type;
    if (pt != BT_TABLE && pt != BT_TROWGROUP && pt != BT_TROW) {
        uint32_t c = p->first;
        while (c) {
            lbox *b = lb_box(L, c);
            if (is_table_part(b->type) && b->type != BT_TCOL && b->type != BT_TCOLGROUP && !(b->flags & (BF_FLOAT | BF_ABS))) {
                uint32_t last = c, k = b->next;
                while (k) { lbox *kb = lb_box(L, k); if (is_table_part(kb->type) && !(kb->flags & (BF_FLOAT | BF_ABS))) { last = k; k = kb->next; } else break; }
                uint32_t after = lb_box(L, last)->next;
                uint32_t t = wrap_in(g, pid, c, last, BT_TABLE, D_TABLE); if (t) { lb_box(L, t)->flags &= (uint16_t)~BF_INLINE_LEVEL; fix_table_children(g, t); }
                c = after; continue;
            }
            c = b->next;
        }
        return;
    }
    int want_child = pt == BT_TABLE ? 0 : pt == BT_TROWGROUP ? 1 : 2;
    uint32_t c = p->first;
    while (c) {
        lbox *b = lb_box(L, c); int ok;
        if (b->flags & (BF_FLOAT | BF_ABS) || b->type == BT_ABSPOS_ANCHOR) { c = b->next; continue; }
        if (want_child == 0) ok = b->type == BT_TCAPTION || b->type == BT_TCOL || b->type == BT_TCOLGROUP || b->type == BT_TROWGROUP || b->type == BT_TROW;
        else if (want_child == 1) ok = b->type == BT_TROW;
        else ok = b->type == BT_TCELL;
        if (ok) { c = b->next; continue; }
        uint32_t last = c, k = b->next;
        while (k) {
            lbox *kb = lb_box(L, k); int kok;
            if (kb->flags & (BF_FLOAT | BF_ABS) || kb->type == BT_ABSPOS_ANCHOR) { last = k; k = kb->next; continue; }
            if (want_child == 0) kok = kb->type == BT_TCAPTION || kb->type == BT_TCOL || kb->type == BT_TCOLGROUP || kb->type == BT_TROWGROUP || kb->type == BT_TROW;
            else if (want_child == 1) kok = kb->type == BT_TROW; else kok = kb->type == BT_TCELL;
            if (kok) break; last = k; k = kb->next;
        }
        uint32_t after = lb_box(L, last)->next;
        if (ws_only_collapsible(L, c, 0) && lb_box(L, c)->type == BT_TEXT && c == last) { detach(L, c); c = after; continue; }
        int all_ws = 1; for (uint32_t q = c;; q = lb_box(L, q)->next) { lbox *qb = lb_box(L, q); if (qb->type != BT_TEXT) all_ws = 0; else { const char *t = lb_text(L, qb); for (uint32_t i = 0; i < qb->text_len; i++) if (!isspace((unsigned char)t[i])) all_ws = 0; } if (q == last) break; }
        if (all_ws) { for (uint32_t q = c;;) { uint32_t nx = lb_box(L, q)->next; int stop = q == last; detach(L, q); if (stop) break; q = nx; } c = after; continue; }
        uint32_t w;
        if (want_child == 0) w = wrap_in(g, pid, c, last, BT_TROW, D_TABLE_ROW), w = w ? (fix_table_children(g, w), w) : 0;
        else if (want_child == 1) { w = wrap_in(g, pid, c, last, BT_TROW, D_TABLE_ROW); if (w) fix_table_children(g, w); }
        else { w = wrap_in(g, pid, c, last, BT_TCELL, D_TABLE_CELL); if (w) wrap_anon_blocks(g, w); }
        c = after; (void)w;
    }
}

static void gen_content(G *g, uint32_t parent_box, uint32_t el, uint32_t pstyle_id) {
    layout *L = g->L; const cstyle *ps = sty(L, pstyle_id); const char *p = cs_extra(L->s, ps->content);
    uint32_t st = pstyle_id;
    while (*p) {
        int ty = (unsigned char)*p++; const char *arg = p; p += strlen(p) + 1; char buf[256]; buf[0] = 0;
        if (ty == 1) { snprintf(buf, sizeof buf, "%s", arg); }
        else if (ty == 3 || ty == 4) {
            char nm[64]; size_t k = 0; while (arg[k] && arg[k] != 1) { nm[k] = arg[k]; k++; } nm[k] = 0; const char *rest = arg[k] ? arg + k + 1 : "";
            if (ty == 3) { counter_t *c = ctr_find(L, nm); char f[16]; fmt_counter(c ? c->value : 0, style_from_name(rest), f); snprintf(buf, sizeof buf, "%s", f); }
            else {
                char sep[64]; size_t j = 0; while (rest[j] && rest[j] != 1) { sep[j] = rest[j]; j++; } sep[j] = 0; const char *stn = rest[j] ? rest + j + 1 : "decimal"; buf[0] = 0; int first = 1;
                for (uint32_t i = 0; i < L->counters.len; i++) { counter_t *c = vec_at(&L->counters, sizeof(counter_t), i); if (strcmp(c->name, nm)) continue; char f[16]; fmt_counter(c->value, style_from_name(stn), f); if (!first) strncat(buf, sep, sizeof buf - strlen(buf) - 1); strncat(buf, f, sizeof buf - strlen(buf) - 1); first = 0; }
                if (first) snprintf(buf, sizeof buf, "0");
            }
        } else if (ty == 5) { const char *v = dom_get_attribute(L->d, el, arg); if (v) snprintf(buf, sizeof buf, "%s", v); }
        else if (ty == 6 || ty == 7) {
            const char *q = cs_extra(L->s, ps->quotes); const char *pairs[16]; int np = 0;
            if (ps->quotes == 0xffffffffu) { if (ty == 6) g->quote_depth++; else if (g->quote_depth > 0) g->quote_depth--; continue; }
            if (!ps->quotes) { static const char *dq = "\xe2\x80\x9c\0\xe2\x80\x9d\0\xe2\x80\x98\0\xe2\x80\x99\0"; q = dq; }
            while (*q && np < 16) { pairs[np++] = q; q += strlen(q) + 1; }
            int depth = ty == 6 ? g->quote_depth : g->quote_depth - 1; if (depth < 0) depth = 0; int pi = depth; if (pi * 2 + 1 >= np) pi = np / 2 - 1; if (pi < 0) pi = 0;
            snprintf(buf, sizeof buf, "%s", np >= 2 ? pairs[pi * 2 + (ty == 6 ? 0 : 1)] : "\"");
            if (ty == 6) g->quote_depth++; else if (g->quote_depth > 0) g->quote_depth--;
        } else if (ty == 8) { g->quote_depth++; continue; } else if (ty == 9) { if (g->quote_depth > 0) g->quote_depth--; continue; }
        else continue;
        if (!buf[0]) continue;
        uint32_t tb = lb_new_box(L, BT_TEXT, 0, cs_compute_text_style(L->s, st)); if (!tb) return;
        lbox *b = lb_box(L, tb); b->text_off = add_text(L, buf, (uint32_t)strlen(buf)); b->text_len = (uint32_t)strlen(buf); b->flags |= BF_INLINE_LEVEL | BF_ANON;
        lb_append(L, parent_box, tb);
    }
}
static uint32_t cb_top(G *g);
static void gen_pseudo(G *g, uint32_t parent_box, uint32_t el, uint32_t el_style, int pe) {
    layout *L = g->L; uint32_t ps = cs_compute(L->s, L->d, el, el_style, pe, 0); if (!ps) return;
    const cstyle *c = sty(L, ps); if (c->display == D_NONE) return;
    int abs = c->position == POS_ABSOLUTE || c->position == POS_FIXED, fl = !abs && c->floatp != FL_NONE;
    int disp = c->display, inl_level = !abs && !fl && (disp == D_INLINE || disp == D_INLINE_BLOCK || disp == D_INLINE_TABLE || disp == D_INLINE_FLEX || disp == D_INLINE_GRID);
    int type = abs || fl ? BT_BLOCK : disp == D_INLINE ? BT_INLINE : disp == D_INLINE_BLOCK || disp == D_INLINE_FLEX || disp == D_INLINE_GRID ? BT_ATOMIC : BT_BLOCK;
    uint32_t b = lb_new_box(L, type, 0, ps); if (!b) return;
    lbox *bx = lb_box(L, b); bx->flags |= BF_ANON | (inl_level ? BF_INLINE_LEVEL : 0) | (fl ? BF_FLOAT : 0);
    c = sty(L, ps);
    if (type == BT_ATOMIC || fl || abs || c->overflow != OV_VISIBLE || disp == D_FLEX || disp == D_GRID || disp == D_FLOW_ROOT) lb_box(L, b)->flags |= BF_BFC;
    if (abs) {
        uint32_t cbid = c->position == POS_FIXED ? L->root : cb_top(g); if (!cbid) cbid = L->root;
        lb_box(L, b)->flags |= BF_ABS | (c->position == POS_FIXED ? BF_FIXED_VP : 0);
        lbox *cbb = lb_box(L, cbid); lb_box(L, b)->abs_next = cbb->abs_first; cbb->abs_first = b;
        uint32_t anc = lb_new_box(L, BT_ABSPOS_ANCHOR, 0, ps); if (anc) { lb_box(L, anc)->aux1 = b; lb_box(L, anc)->flags |= BF_INLINE_LEVEL; lb_append(L, parent_box, anc); }
        lb_box(L, b)->owner = anc;
    } else lb_append(L, parent_box, b);
    ctr_list(L->s, sty(L, ps)->counter_reset, ctr_reset, g); ctr_list(L->s, sty(L, ps)->counter_inc, ctr_inc, g);
    gen_content(g, b, el, ps);
    if (type != BT_INLINE) { if (lb_is_flex_or_grid(sty(L, ps))) wrap_flex_items(g, b); else wrap_anon_blocks(g, b); }
}

static int input_kind(dom_document *d, uint32_t el) {
    const char *t = dom_attr_a(d, el, dom_a_atom[A_type]); char b[16] = "text"; if (t) { size_t i = 0; for (; t[i] && i < 15; i++) b[i] = (char)tolower((unsigned char)t[i]); b[i] = 0; }
    if (!strcmp(b, "hidden")) return -1; if (!strcmp(b, "checkbox")) return RK_INPUT_CHECK; if (!strcmp(b, "radio")) return RK_INPUT_RADIO;
    if (!strcmp(b, "submit") || !strcmp(b, "reset") || !strcmp(b, "button")) return RK_INPUT_BUTTON; if (!strcmp(b, "image")) return RK_INPUT_IMAGE;
    if (!strcmp(b, "range")) return RK_INPUT_RANGE; if (!strcmp(b, "color")) return RK_INPUT_COLOR;
    return RK_INPUT_TEXT;
}
static uint32_t cb_top(G *g) { return g->cb.len ? ((uint32_t *)g->cb.data)[g->cb.len - 1] : 0; }

static void insert_before(layout *L, uint32_t ref, uint32_t n) {
    lbox *r = lb_box(L, ref), *b = lb_box(L, n); b->parent = r->parent; b->next = ref; b->prev = r->prev;
    if (r->prev) lb_box(L, r->prev)->next = n; else lb_box(L, r->parent)->first = n; r->prev = n;
}
static uint32_t first_text(layout *L, uint32_t box, int *stop, int depth) {
    for (uint32_t k = lb_box(L, box)->first; k && !*stop && depth < 100; k = lb_box(L, k)->next) {
        lbox *b = lb_box(L, k); if ((b->flags & (BF_FLOAT | BF_ABS)) || b->type == BT_ABSPOS_ANCHOR || b->type == BT_MARKER) continue;
        if (b->type == BT_TEXT) { const uint8_t *t = L->text.data + b->text_off; for (uint32_t i = 0; i < b->text_len; i++) if (!isspace(t[i])) return k; continue; }
        if (b->type == BT_INLINE || (b->type == BT_BLOCK && !(b->flags & BF_INLINE_LEVEL))) { uint32_t r = first_text(L, k, stop, depth + 1); if (r) return r; if (b->type == BT_BLOCK) *stop = 1; continue; }
        *stop = 1;
    }
    return 0;
}
static uint32_t u8len(const uint8_t *t, uint32_t n, uint32_t i) { uint32_t j = i + 1; while (j < n && (t[j] & 0xc0) == 0x80) j++; return j; }
static void line_styles(layout *L, uint32_t box, uint32_t bstyle, uint32_t fl, int depth) {
    for (uint32_t k = lb_box(L, box)->first; k && depth < 100; k = lb_box(L, k)->next) {
        lbox *b = lb_box(L, k); if (b->type != BT_TEXT && b->type != BT_INLINE) continue;
        if (b->type == BT_TEXT) b->first_line = cs_first_line_merge(L->s, b->style, bstyle, fl); else line_styles(L, k, bstyle, fl, depth + 1);
    }
}
static void first_letter(G *g, uint32_t box, uint32_t el);
static void apply_first(G *g, uint32_t box, uint32_t el) {
    layout *L = g->L; uint32_t t = box;
    for (int d = 0; d < 100; d++) {
        uint32_t k = lb_box(L, t)->first; while (k && ((lb_box(L, k)->flags & (BF_FLOAT | BF_ABS)) || lb_box(L, k)->type == BT_ABSPOS_ANCHOR || lb_box(L, k)->type == BT_MARKER)) k = lb_box(L, k)->next;
        if (!k || lb_box(L, k)->type != BT_BLOCK || (lb_box(L, k)->flags & BF_INLINE_LEVEL)) break; t = k;
    }
    uint32_t st = cs_compute(L->s, L->d, el, lb_box(L, t)->style, PE_FIRST_LINE, 0);
    first_letter(g, box, el);
    if (st) { uint32_t bs = lb_box(L, t)->style; lb_box(L, t)->first_line = cs_first_line_merge(L->s, bs, bs, st); line_styles(L, t, bs, st, 0); }
}
static void first_letter(G *g, uint32_t box, uint32_t el) {
    layout *L = g->L; int stop = 0; uint32_t tx = first_text(L, box, &stop, 0); if (!tx) return;
    uint32_t ls = cs_compute(L->s, L->d, el, lb_box(L, tx)->style, PE_FIRST_LETTER, 0); if (!ls) return;
    lbox *b = lb_box(L, tx); const uint8_t *s = L->text.data + b->text_off; uint32_t n = b->text_len, i = 0; while (i < n && isspace(s[i])) i++; uint32_t from = i;
    while (i < n && s[i] < 0x80 && ispunct(s[i])) i++; if (i < n && !isspace(s[i])) i = u8len(s, n, i); while (i < n && s[i] < 0x80 && ispunct(s[i])) i++;
    if (i == from) return; uint32_t off = b->text_off + from, len = i - from, psid = b->style;
    const cstyle *lc = cs_style(L->s, ls); int fl = lc->floatp != FL_NONE; uint32_t inner = cs_compute_text_style(L->s, ls);
    uint32_t wrap = lb_new_box(L, fl ? BT_BLOCK : BT_INLINE, 0, ls); uint32_t lt = lb_new_box(L, BT_TEXT, 0, inner); if (!wrap || !lt) return;
    lbox *w = lb_box(L, wrap); w->flags |= BF_ANON | (fl ? BF_FLOAT | BF_BFC : BF_INLINE_LEVEL);
    lbox *lb = lb_box(L, lt); lb->text_off = off; lb->text_len = len; lb->flags |= BF_INLINE_LEVEL | BF_ANON; lb_append(L, wrap, lt);
    b = lb_box(L, tx); b->text_off += i; b->text_len -= i; (void)psid; insert_before(L, tx, wrap);
}

static void gen_element(G *g, uint32_t parent, uint32_t el) {
    layout *L = g->L; dom_document *d = L->d;
    uint32_t sid = cs_node_style(L->s, el); const cstyle *c = sty(L, sid); if (!c || c->display == D_NONE) return;
    uint32_t tag = dom_node_atom(d, el);
    if (c->display == D_CONTENTS) { if (tag == T_img || tag == T_input || tag == T_select || tag == T_textarea || tag == T_br || tag == T_iframe || tag == T_embed) return; gen_pseudo(g, parent, el, sid, PE_BEFORE); gen_children(g, parent, el); gen_pseudo(g, parent, el, sid, PE_AFTER); return; }
    int type, rk = RK_NONE; const char *imgurl = 0; char srcbuf[1024];
    switch (tag) {
    case T_br: { uint32_t b = lb_new_box(L, BT_BR, el, sid); if (!b) return; lb_box(L, b)->flags |= BF_INLINE_LEVEL; lb_append(L, parent, b); return; }
    case T_img: rk = RK_IMG; imgurl = lb_img_src((dom_document *)d, el, (int)(L->vw / 64), (int)(L->vh / 64), srcbuf, sizeof srcbuf); break;
    case T_input: { int k = input_kind(d, el); if (k < 0) return; rk = k; if (k == RK_INPUT_IMAGE) imgurl = dom_attr_a(d, el, dom_a_atom[A_src]); break; }
    case T_select: rk = RK_SELECT; break; case T_textarea: rk = RK_TEXTAREA; break; case T_iframe: rk = RK_IFRAME; break; case T_frame: rk = RK_FRAME; break;
    case T_embed: rk = RK_EMBED; break; case T_isindex: rk = RK_ISINDEX; break;
    case T_object: if (image_like_object(d, el, &imgurl)) {
            int w = 0, h = 0; if (!L->env.image_size || L->env.image_size(L->env.ctx, el, imgurl, &w, &h)) rk = RK_IMG; }
        else if (lb_html_object(d, el, &imgurl) && (!L->env.can_load || L->env.can_load(L->env.ctx, imgurl))) rk = RK_IFRAME; break;
    default: { const char *nm = dom_node_name(d, el);
            if (!strcmp(nm, "svg")) { if (!L->env.image_size) return; rk = RK_IMG; imgurl = "x-svg:"; break; }
            if (L->env.canvas && !strcmp(nm, "canvas")) rk = RK_CANVAS;
            else if (!strcmp(nm, "progress")) rk = RK_PROGRESS;
            else if (!strcmp(nm, "meter")) rk = RK_METER;
            else if (L->env.media_size && !strcmp(nm, "video")) rk = RK_VIDEO;
            else if (L->env.media_size && !strcmp(nm, "audio")) { int w, h; L->env.media_size(L->env.ctx, el, &w, &h);
                if (!dom_get_attribute((dom_document *)d, el, "controls")) return; rk = RK_AUDIO; }
        } break;
    }
    int abs = c->position == POS_ABSOLUTE || c->position == POS_FIXED;
    int alt_inline = 0; const char *alt_txt = 0;
    if (rk == RK_IMG && (tag == T_img) && c->width.t == LT_AUTO && c->height.t == LT_AUTO && c->display == D_INLINE) {
        int w = 0, h = 0; int known = imgurl && L->env.image_size && L->env.image_size(L->env.ctx, el, imgurl, &w, &h) && w > 0 && h > 0;
        alt_txt = dom_attr_a(d, el, dom_a_atom[A_alt]);
        if (!known && alt_txt && *alt_txt) alt_inline = 1;
    }
    if (alt_inline) { rk = RK_NONE; type = BT_INLINE; }
    else if (rk) type = BT_REPLACED;
    else switch (c->display) {
        case D_INLINE: type = BT_INLINE; break; case D_INLINE_BLOCK: case D_INLINE_FLEX: case D_INLINE_GRID: type = BT_ATOMIC; break;
        case D_TABLE: case D_INLINE_TABLE: type = BT_TABLE; break;
        case D_TABLE_CAPTION: type = BT_TCAPTION; break; case D_TABLE_ROW_GROUP: case D_TABLE_HEADER_GROUP: case D_TABLE_FOOTER_GROUP: type = BT_TROWGROUP; break;
        case D_TABLE_ROW: type = BT_TROW; break; case D_TABLE_CELL: type = BT_TCELL; break; case D_TABLE_COLUMN_GROUP: type = BT_TCOLGROUP; break; case D_TABLE_COLUMN: type = BT_TCOL; break;
        default: type = BT_BLOCK; break;
    }
    uint32_t saved_mark = g->mark;
    if (tag == T_ol || tag == T_ul || tag == T_dir || tag == T_menu) {
        const char *st = tag == T_ol ? dom_attr_a(d, el, dom_a_atom[A_start]) : 0; ctr_reset(g, "list-item", st ? atoi(st) - 1 : 0);
        if (tag == T_ol && dom_get_attribute((dom_document *)d, el, "reversed")) {
            int n = 0; for (uint32_t k = dom_first_child((dom_document *)d, el); k; k = dom_next_sibling((dom_document *)d, k)) if (dom_node_kind((dom_document *)d, k) == DOM_ELEMENT && dom_node_atom((dom_document *)d, k) == T_li) n++;
            ctr_reset(g, "list-item", st ? atoi(st) + 1 : n + 1);
        }
    }
    ctr_list(L->s, c->counter_reset, ctr_reset, g);
    if (c->display == D_LIST_ITEM) {
        const char *vv = tag == T_li ? dom_attr_a(d, el, dom_a_atom[A_value]) : 0;
        if (vv) { const char *pn = dom_node_name((dom_document *)d, dom_parent((dom_document *)d, el)); ctr_reset(g, "list-item", atoi(vv) - (pn && !strcasecmp(pn, "ol") && dom_get_attribute((dom_document *)d, dom_parent((dom_document *)d, el), "reversed") ? 0 : 1)); }
        const char *par = tag == T_li ? dom_node_name((dom_document *)d, dom_parent((dom_document *)d, el)) : 0;
        ctr_inc(g, "list-item", par && !strcasecmp(par, "ol") && dom_get_attribute((dom_document *)d, dom_parent((dom_document *)d, el), "reversed") ? (vv ? 0 : -1) : 1);
    }
    ctr_list(L->s, c->counter_inc, ctr_inc, g);
    uint32_t box = lb_new_box(L, type, el, sid); if (!box) return;
    lbox *b = lb_box(L, box); b->rk = (uint8_t)rk;
    if (c->floatp != FL_NONE && !abs) b->flags |= BF_FLOAT;
    if (type == BT_ATOMIC || type == BT_REPLACED || type == BT_TCELL || type == BT_TCAPTION || (b->flags & BF_FLOAT) || abs || c->overflow != OV_VISIBLE || type == BT_TABLE || c->display == D_FLEX || c->display == D_GRID || c->display == D_FLOW_ROOT) b->flags |= BF_BFC;
    if ((c->display == D_INLINE || c->display == D_INLINE_BLOCK || c->display == D_INLINE_TABLE || c->display == D_INLINE_FLEX || c->display == D_INLINE_GRID) && !(b->flags & BF_FLOAT) && !abs) b->flags |= BF_INLINE_LEVEL;
    if (abs) b->flags |= BF_ABS | (c->position == POS_FIXED ? BF_FIXED_VP : 0);
    if (type == BT_REPLACED && rk == RK_CANVAS) {
        const char *wa = dom_get_attribute((dom_document *)d, el, "width"), *ha = dom_get_attribute((dom_document *)d, el, "height"); int w = wa ? atoi(wa) : -1, h = ha ? atoi(ha) : -1;
        b->iw = w < 0 ? 300 : w > 16384 ? 16384 : w; b->ih = h < 0 ? 150 : h > 16384 ? 16384 : h; }
    if (type == BT_REPLACED && rk == RK_VIDEO) { int w = 0, h = 0; if (L->env.media_size(L->env.ctx, el, &w, &h)) { b->iw = w; b->ih = h; } }
    if (type == BT_REPLACED && (rk == RK_IMG || rk == RK_INPUT_IMAGE)) {
        int w = 0, h = 0; if (imgurl && L->env.image_size && L->env.image_size(L->env.ctx, el, imgurl, &w, &h)) { b->iw = w; b->ih = h; }
        const char *alt = dom_attr_a(d, el, dom_a_atom[A_alt]); if (alt && *alt) { b->text_off = add_text(L, alt, (uint32_t)strlen(alt)); b->text_len = (uint32_t)strlen(alt); }
    }
    if (abs) {
        uint32_t cbid = c->position == POS_FIXED ? L->root : cb_top(g); if (!cbid) cbid = L->root;
        lbox *cbb = lb_box(L, cbid); b->abs_next = cbb->abs_first; cbb->abs_first = box;
        uint32_t anc = lb_new_box(L, BT_ABSPOS_ANCHOR, el, sid); if (anc) { lb_box(L, anc)->aux1 = box; lb_box(L, anc)->flags |= BF_INLINE_LEVEL; lb_append(L, parent, anc); }
        lb_box(L, box)->owner = anc;
    } else lb_append(L, parent, box);
    int positioned = c->position != POS_STATIC;
    if (positioned) { uint32_t *e = vec_push(&g->cb, 4); if (e) *e = box; }
    if (alt_inline) { uint32_t tb = lb_new_box(L, BT_TEXT, 0, cs_compute_text_style(L->s, sid)); if (tb) { lbox *tbb = lb_box(L, tb); tbb->text_off = add_text(L, alt_txt, (uint32_t)strlen(alt_txt)); tbb->text_len = (uint32_t)strlen(alt_txt); tbb->flags |= BF_INLINE_LEVEL | BF_ANON; lb_append(L, box, tb); } }
    else if (rk == RK_NONE && !(type == BT_TCOL)) {
        uint32_t mark2 = g->mark; g->mark = L->counters.len;
        if (c->display == D_LIST_ITEM) {
            counter_t *lc = ctr_find(L, "list-item"); int n = lc ? lc->value : 1; char f[32]; fmt_counter(n, c->list_type, f);
            if (c->list_type != LS_NONE) {
                uint32_t m = lb_new_box(L, BT_MARKER, el, sid); if (m) {
                    lbox *mb = lb_box(L, m); mb->aux = c->list_type; char t[40];
                    if (c->list_type <= LS_SQUARE) t[0] = 0; else snprintf(t, sizeof t, "%s. ", f);
                    mb->text_off = add_text(L, t, (uint32_t)strlen(t)); mb->text_len = (uint32_t)strlen(t);
                    if (c->list_pos == 1) mb->flags |= BF_MARKER_INSIDE | BF_INLINE_LEVEL;
                    lb_append(L, box, m);
                }
            }
        }
        gen_pseudo(g, box, el, sid, PE_BEFORE);
        if (tag == T_object && rk == RK_NONE) {}
        gen_children(g, box, el);
        gen_pseudo(g, box, el, sid, PE_AFTER);
        L->counters.len = L->counters.len > g->mark ? g->mark : L->counters.len; g->mark = mark2;
        if (lb_is_flex_or_grid(c) && type != BT_TABLE) wrap_flex_items(g, box); else if (type == BT_BLOCK || type == BT_ATOMIC || type == BT_TCELL || type == BT_TCAPTION) wrap_anon_blocks(g, box);
        if (L->s->has_first_pe && (type == BT_BLOCK || type == BT_ATOMIC || type == BT_TCELL || type == BT_TCAPTION)) apply_first(g, box, el);
        if (L->d->quirks == 2 && (tag == T_body || tag == T_td || tag == T_th)) {
            uint32_t first = 0, last = 0;
            for (uint32_t q = lb_box(L, box)->first; q; q = lb_box(L, q)->next) { lbox *qb = lb_box(L, q); if ((qb->flags & (BF_FLOAT | BF_ABS)) || qb->type == BT_ABSPOS_ANCHOR || qb->type == BT_MARKER) continue; if (!first) first = q; last = q; }
            if (first) { lbox *fb = lb_box(L, first); if (fb->type == BT_BLOCK && !(fb->flags & BF_ANON) && (sty(L, fb->style)->_pad[0] & 1)) fb->flags |= BF_QTOP; }
            if (last) { lbox *lb2 = lb_box(L, last); if (lb2->type == BT_BLOCK && !(lb2->flags & BF_ANON) && (sty(L, lb2->style)->_pad[0] & 2)) lb2->flags |= BF_QBOT; }
        }
        if (type == BT_TABLE || type == BT_TROWGROUP || type == BT_TROW) fix_table_children(g, box);
    } else if (rk == RK_TEXTAREA || rk == RK_SELECT) {}
    if (positioned && g->cb.len) g->cb.len--;
    g->mark = saved_mark;
}
static void gen_text(G *g, uint32_t parent, uint32_t node) {
    layout *L = g->L; const char *t = dom_node_text(L->d, node); if (!t || !*t) return;
    uint32_t sid = cs_node_style(L->s, node); if (!sid) return;
    uint32_t b = lb_new_box(L, BT_TEXT, node, sid); if (!b) return;
    lbox *bb = lb_box(L, b); bb->text_off = add_text(L, t, (uint32_t)strlen(t)); bb->text_len = (uint32_t)strlen(t); bb->flags |= BF_INLINE_LEVEL;
    lb_append(L, parent, b);
}
static void gen_node(G *g, uint32_t parent, uint32_t node) {
    uint32_t k = dom_node_kind(g->L->d, node);
    if (k == DOM_TEXT) gen_text(g, parent, node); else if (k == DOM_ELEMENT) gen_element(g, parent, node);
}
static void gen_children(G *g, uint32_t parent_box, uint32_t node) {
    layout *L = g->L;
    if (++g->depth > 200) { g->depth--; return; }
    dom_flat it; int closed = dom_node_kind(L->d, node) == DOM_ELEMENT && dom_node_atom(L->d, node) == T_details && !dom_get_attribute(L->d, node, "open");
    for (uint32_t k = dom_flat_first(L->d, node, &it); k; k = dom_flat_next(L->d, &it)) {
        if (closed && dom_node_kind(L->d, k) != DOM_ELEMENT) continue;
        if (dom_node_kind(L->d, k) == DOM_ELEMENT) {
            uint32_t sid = cs_node_style(L->s, k); const cstyle *c = sty(L, sid);
            if (c && c->display == D_INLINE && c->floatp == FL_NONE && c->position != POS_ABSOLUTE && c->position != POS_FIXED && dom_node_atom(L->d, k) != T_br && !media_el(L, k) && has_block_desc(L, k, 0)) {
                gen_children(g, parent_box, k); continue;
            }
        }
        gen_node(g, parent_box, k);
    }
    dom_flat_end(&it); g->depth--;
}

int lb_init(layout *L, dom_document *d, cs_set *s, const lenv *env) {
    memset(L, 0, sizeof *L); L->d = d; L->s = s; if (env) L->env = *env;
    pool_init(&L->boxes, MEM_LAYOUT, sizeof(lbox)); vec_init(&L->frags, MEM_LAYOUT); strbuf_init(&L->text, MEM_LAYOUT);
    vec_init(&L->counters, MEM_LAYOUT); vec_init(&L->anon_cache, MEM_LAYOUT); strbuf_append(&L->text, "", 1);
    return 1;
}
void lb_free(layout *L) { free(L->ext); L->ext = 0; L->next = 0;
    pool_free(&L->boxes); vec_free(&L->frags, sizeof(lfrag)); strbuf_free(&L->text); vec_free(&L->counters, sizeof(counter_t)); vec_free(&L->anon_cache, 4);
    memset(L, 0, sizeof *L);
}
int lb_build(layout *L) {
    G g; memset(&g, 0, sizeof g); g.L = L; vec_init(&g.cb, MEM_LAYOUT);
    uint32_t doc = dom_document_node(L->d), root_el = 0;
    for (uint32_t c = dom_first_child(L->d, doc); c; c = dom_next_sibling(L->d, c)) if (dom_node_kind(L->d, c) == DOM_ELEMENT) root_el = c;
    if (!root_el) { vec_free(&g.cb, 4); return 0; }
    uint32_t sid = cs_node_style(L->s, root_el);
    L->root = lb_new_box(L, BT_BLOCK, root_el, sid); if (!L->root) { vec_free(&g.cb, 4); return 0; }
    lb_box(L, L->root)->flags |= BF_ROOT | BF_BFC;
    uint32_t *e = vec_push(&g.cb, 4); if (e) *e = L->root;
    g.mark = 0; gen_pseudo(&g, L->root, root_el, sid, PE_BEFORE); gen_children(&g, L->root, root_el); gen_pseudo(&g, L->root, root_el, sid, PE_AFTER);
    wrap_anon_blocks(&g, L->root);
    if (sty(L, sid)->overflow == OV_VISIBLE) for (uint32_t k = lb_box(L, L->root)->first; k; k = lb_box(L, k)->next) { lbox *b = lb_box(L, k); if (b->node && dom_node_atom(L->d, b->node) == T_body) b->flags |= BF_VPOV; }
    vec_free(&g.cb, 4); L->text_base = L->text.len;
    return !L->err;
}

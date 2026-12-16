#include "cssvalues.h"
#include "style.h"
#include "props.h"
#include "../paint/font.h"
#include <ctype.h>
#include <stdlib.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

typedef struct { uint32_t key, rule; } bent;

static const char *cx(const cs_set *s, uint32_t off) { return cs_extra(s, off); }
static int ci_eq(const char *a, const char *b) { for (;; a++, b++) { int x = tolower((unsigned char)*a), y = tolower((unsigned char)*b); if (x != y) return 0; if (!x) return 1; } }
static uint32_t hash_ci(const char *s, uint32_t n, int ci) {
    uint32_t h = 2166136261u; for (uint32_t i = 0; i < n; i++) { unsigned char c = (unsigned char)s[i]; if (ci) c = (unsigned char)tolower(c); h = (h ^ c) * 16777619u; } return h;
}
static int cmp_bent(const void *a, const void *b) { const bent *x = a, *y = b; return x->key < y->key ? -1 : x->key > y->key ? 1 : (x->rule < y->rule ? -1 : x->rule > y->rule); }

#define PRESENT_WORDS 512
static uint32_t name_hash(const char *p, size_t n, uint32_t seed) { uint32_t h = 2166136261u ^ seed; for (size_t i = 0; i < n; i++) h = (h ^ (uint32_t)tolower((unsigned char)p[i])) * 16777619u; return h % (PRESENT_WORDS * 32); }
static void present_set(uint32_t *bits, const char *p, size_t n, uint32_t seed) { uint32_t h = name_hash(p, n, seed); bits[h / 32] |= 1u << (h % 32); }
static int present_has(const uint32_t *bits, const char *p, uint32_t seed) { uint32_t h = name_hash(p, strlen(p), seed); return (bits[h / 32] >> (h % 32)) & 1; }
static void collect_names(const dom_document *d, uint32_t *bits) {
    for (uint32_t n = 1; n <= d->nodes.high; n++) {
        if (dom_node_kind(d, n) != DOM_ELEMENT) continue;
        const char *id = dom_attr_a(d, n, dom_a_atom[A_id]); if (id) present_set(bits, id, strlen(id), 1);
        for (const char *p = dom_attr_a(d, n, dom_a_atom[A_class]); p && *p;) {
            while (*p && strchr(" \t\r\n\f", *p)) p++; size_t l = strcspn(p, " \t\r\n\f"); if (l) present_set(bits, p, l, 2); p += l;
        }
    }
}
static int can_match(const cs_set *s, const crule *r, const uint32_t *bits) {
    for (uint32_t i = 0; i < r->ncomp; i++) {
        const scomp *c = vec_at(&s->comps, sizeof(scomp), r->sel + i);
        if (c->id && !present_has(bits, cx(s, c->id), 1)) return 0;
        const char *w = c->ncls ? cx(s, c->cls) : 0; for (uint32_t k = 0; k < c->ncls; k++) { if (!present_has(bits, w, 2)) return 0; w += strlen(w) + 1; }
    }
    return 1;
}
static uint8_t anc_bit(const char *p, size_t n, uint32_t seed) { uint32_t h = 2166136261u ^ seed; for (size_t i = 0; i < n; i++) h = (h ^ (uint32_t)tolower((unsigned char)p[i])) * 16777619u; return (uint8_t)(h % 255 + 1); }
static void anc_add(uint64_t *f, uint8_t b) { f[b >> 6] |= 1ull << (b & 63); }
static void anc_add_element(const dom_document *d, uint32_t el, uint64_t *f) {
    const char *t = dom_node_name(d, el); if (t) anc_add(f, anc_bit(t, strlen(t), 3));
    const char *id = dom_attr_a(d, el, dom_a_atom[A_id]); if (id) anc_add(f, anc_bit(id, strlen(id), 1));
    for (const char *p = dom_attr_a(d, el, dom_a_atom[A_class]); p && *p;) {
        while (*p && strchr(" \t\r\n\f", *p)) p++; size_t l = strcspn(p, " \t\r\n\f"); if (l) anc_add(f, anc_bit(p, l, 2)); p += l;
    }
}
static void anc_need(const cs_set *s, crule *r) {
    int n = 0; memset(r->need, 0, sizeof r->need);
    for (uint32_t i = r->ncomp; i-- > 1;) {
        const scomp *right = vec_at(&s->comps, sizeof(scomp), r->sel + i), *c = vec_at(&s->comps, sizeof(scomp), r->sel + i - 1);
        if (right->comb == '+' || right->comb == '~') continue;
        if (c->id && n < 4) r->need[n++] = anc_bit(cx(s, c->id), strlen(cx(s, c->id)), 1);
        const char *w = c->ncls ? cx(s, c->cls) : 0; for (uint32_t k = 0; k < c->ncls && n < 4; k++) { r->need[n++] = anc_bit(w, strlen(w), 2); w += strlen(w) + 1; }
        if (c->tag && n < 4) r->need[n++] = anc_bit(cx(s, c->tag), strlen(cx(s, c->tag)), 3);
    }
}
static int anc_ok(const cs_set *s, const crule *r) {
    for (int i = 0; i < 4 && r->need[i]; i++) if (!(s->anc[r->need[i] >> 6] >> (r->need[i] & 63) & 1)) return 0;
    return 1;
}
void cs_bind(cs_set *s, dom_document *d) {
    s->quirks = d->quirks == 2;
    vec_free(&s->b_tag, 8); vec_free(&s->b_id, 8); vec_free(&s->b_cls, 8); vec_free(&s->b_all, 4);
    vec_init(&s->b_tag, MEM_STYLE); vec_init(&s->b_id, MEM_STYLE); vec_init(&s->b_cls, MEM_STYLE); vec_init(&s->b_all, MEM_STYLE);
    for (uint32_t i = 0; i < s->comps.len; i++) {
        scomp *c = vec_at(&s->comps, sizeof(scomp), i);
        if (c->tag) { const char *t = cx(s, c->tag); char lo[64]; size_t n = strlen(t); if (n >= sizeof lo) n = sizeof lo - 1; for (size_t k = 0; k < n; k++) lo[k] = (char)tolower((unsigned char)t[k]); lo[n] = 0; c->tag_atom = atom_intern(&d->names, lo, (uint32_t)n); }
        else c->tag_atom = 0;
    }
    for (uint32_t i = 0; i < s->attrs.len; i++) {
        sattr *a = vec_at(&s->attrs, sizeof(sattr), i); const char *t = cx(s, a->name); char lo[64]; size_t n = strlen(t); if (n >= sizeof lo) n = sizeof lo - 1;
        for (size_t k = 0; k < n; k++) lo[k] = (char)tolower((unsigned char)t[k]); lo[n] = 0; a->atom = atom_intern(&d->names, lo, (uint32_t)n);
    }
    vec_free(&s->pe_rules, 4); vec_init(&s->pe_rules, MEM_STYLE);
    int prefilter = s->rules.len > 32;
    uint32_t present[PRESENT_WORDS]; if (prefilter) { memset(present, 0, sizeof present); collect_names(d, present); }
    for (uint32_t i = 0; i < s->rules.len; i++) {
        crule *r = vec_at(&s->rules, sizeof(crule), i); if (!r->media_ok || !r->ncomp) continue;
        if (r->pseudo == PE_BEFORE || r->pseudo == PE_AFTER) { uint32_t *e = vec_push(&s->pe_rules, 4); if (e) *e = i; }
        anc_need(s, r);
        if (prefilter && !can_match(s, r, present)) continue;
        scomp *last = vec_at(&s->comps, sizeof(scomp), r->sel + r->ncomp - 1);
        if (last->id) { const char *v = cx(s, last->id); bent *e = vec_push(&s->b_id, 8); if (e) { e->key = hash_ci(v, (uint32_t)strlen(v), s->quirks); e->rule = i; } }
        else if (last->ncls) { const char *v = cx(s, last->cls); bent *e = vec_push(&s->b_cls, 8); if (e) { e->key = hash_ci(v, (uint32_t)strlen(v), s->quirks); e->rule = i; } }
        else if (last->tag_atom) { bent *e = vec_push(&s->b_tag, 8); if (e) { e->key = last->tag_atom; e->rule = i; } }
        else { uint32_t *e = vec_push(&s->b_all, 4); if (e) *e = i; }
    }
    if (s->b_tag.len) qsort(s->b_tag.data, s->b_tag.len, 8, cmp_bent);
    if (s->b_id.len) qsort(s->b_id.data, s->b_id.len, 8, cmp_bent);
    if (s->b_cls.len) qsort(s->b_cls.data, s->b_cls.len, 8, cmp_bent);
    s->body_el = 0;
    for (uint32_t c = dom_first_child(d, dom_document_node(d)); c; c = dom_next_sibling(d, c)) if (dom_node_kind(d, c) == DOM_ELEMENT)
        for (uint32_t k = dom_first_child(d, c); k; k = dom_next_sibling(d, k)) if (dom_node_atom(d, k) == T_body) s->body_el = k;
    s->bound = 1;
}
static void bucket_collect(const vec *b, uint32_t key, vec *out) {
    uint32_t lo = 0, hi = b->len;
    while (lo < hi) { uint32_t m = (lo + hi) / 2; if (((const bent *)b->data)[m].key < key) lo = m + 1; else hi = m; }
    for (; lo < b->len && ((const bent *)b->data)[lo].key == key; lo++) { uint32_t *p = vec_push(out, 4); if (p) *p = ((const bent *)b->data)[lo].rule; }
}

static int is_el(const dom_document *d, uint32_t n) { return n && dom_node_kind(d, n) == DOM_ELEMENT; }
static uint32_t par_el(const dom_document *d, uint32_t n) { uint32_t p = dom_parent(d, n); return is_el(d, p) ? p : 0; }
static uint32_t prev_el(const dom_document *d, uint32_t n) { for (uint32_t p = dom_prev_sibling(d, n); p; p = dom_prev_sibling(d, p)) if (is_el(d, p)) return p; return 0; }
static int word_in(const char *list, const char *w, size_t wl, int ci) {
    const char *p = list;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == '\f') p++;
        const char *e = p; while (*e && !(*e == ' ' || *e == '\t' || *e == '\n' || *e == '\r' || *e == '\f')) e++;
        if ((size_t)(e - p) == wl) { size_t i = 0; for (; i < wl; i++) { char a = p[i], b = w[i]; if (ci) { a = (char)tolower((unsigned char)a); b = (char)tolower((unsigned char)b); } if (a != b) break; } if (i == wl) return 1; }
        p = e;
    }
    return 0;
}
static const char *lang_of(const dom_document *d, uint32_t el) {
    for (uint32_t e = el; e; e = par_el(d, e)) { const char *l = dom_attr_a(d, e, dom_a_atom[A_lang]); if (l && *l) return l; }
    return 0;
}
static int attr_ci(uint32_t atom_name) {
    return atom_name == dom_a_atom[A_type] || atom_name == dom_a_atom[A_align] || atom_name == dom_a_atom[A_valign] || atom_name == dom_a_atom[A_method] ||
           atom_name == dom_a_atom[A_rel] || atom_name == dom_a_atom[A_rev] || atom_name == dom_a_atom[A_shape] || atom_name == dom_a_atom[A_target] || atom_name == dom_a_atom[A_lang] ||
           atom_name == dom_a_atom[A_dir] || atom_name == dom_a_atom[A_clear] || atom_name == dom_a_atom[A_checked] || atom_name == dom_a_atom[A_disabled] || atom_name == dom_a_atom[A_scope];
}
static int attr_match(const char *v, const char *want, int op, int ci) {
    size_t wl = strlen(want), vl = strlen(v);
    if (op == 1) return ci ? ci_eq(v, want) : !strcmp(v, want);
    if (op == 2) return wl && word_in(v, want, wl, ci);
    if (vl < wl || (op >= 4 && !wl)) return 0;
    for (size_t at = op == 5 ? vl - wl : 0; at + wl <= vl; at++) {
        size_t k = 0; for (; k < wl; k++) { char x = v[at + k], y = want[k]; if (ci) { x = (char)tolower((unsigned char)x); y = (char)tolower((unsigned char)y); } if (x != y) break; }
        if (k == wl) return op == 3 ? vl == wl || v[wl] == '-' : 1;
        if (op != 6) break;
    }
    return 0;
}
static int32_t sib_pos(const dom_document *d, uint32_t el, int flags) {
    int32_t n = 1; uint32_t atom = dom_node_atom(d, el);
    for (uint32_t p = flags & 1 ? dom_next_sibling(d, el) : dom_prev_sibling(d, el); p; p = flags & 1 ? dom_next_sibling(d, p) : dom_prev_sibling(d, p)) if (is_el(d, p) && (!(flags & 2) || dom_node_atom(d, p) == atom)) n++;
    return n;
}
static int match_from(cs_set *s, dom_document *d, const crule *r, int idx, uint32_t el);
static int has_match(cs_set *s, dom_document *d, const crule *r, uint32_t el) {
    const scomp *lead = vec_at(&s->comps, sizeof(scomp), r->sel + 1);
    int sibling = lead->comb == '+' || lead->comb == '~';
    uint32_t root = sibling ? par_el(d, el) : el; if (!root) return 0;
    uint32_t n = sibling ? dom_next_sibling(d, el) : dom_first_child(d, el), stop = root; int budget = 4000, found = 0;
    uint32_t saved = s->scope_el; s->scope_el = el;
    while (n && !found && budget--) {
        if (dom_node_kind(d, n) == DOM_ELEMENT && match_from(s, d, r, r->ncomp - 1, n)) found = 1;
        uint32_t next = (r->ncomp == 2 && lead->comb != ' ') ? 0 : dom_first_child(d, n);
        while (!next && n && n != stop) { next = dom_next_sibling(d, n); if (!next) n = dom_parent(d, n); }
        n = next;
    }
    s->scope_el = saved; return found;
}
static int in_range(dom_document *d, uint32_t el) {
    const char *ty = dom_node_atom(d, el) == T_input ? dom_get_attribute(d, el, "type") : 0, *lo = dom_get_attribute(d, el, "min"), *hi = dom_get_attribute(d, el, "max"), *v = dom_get_attribute(d, el, "value");
    if (!ty || (!ci_eq(ty, "number") && !ci_eq(ty, "range")) || (!lo && !hi)) return -1;
    char *e; double n = v ? strtod(v, &e) : 0; if (!v || e == v) return 1;
    return !(lo && n < strtod(lo, 0)) && !(hi && n > strtod(hi, 0));
}
static int validity(dom_document *d, uint32_t el) {
    uint32_t tag = dom_node_atom(d, el);
    if (tag == T_form || tag == T_fieldset) {
        uint32_t n = el;
        for (;;) {
            uint32_t c = dom_first_child(d, n); if (c) n = c; else { while (n != el && !dom_next_sibling(d, n)) n = dom_parent(d, n); if (n == el) return 1; n = dom_next_sibling(d, n); }
            if (dom_node_kind(d, n) == DOM_ELEMENT && dom_node_atom(d, n) != T_form && dom_node_atom(d, n) != T_fieldset && validity(d, n) == 0) return 0;
        }
    }
    if ((tag != T_input && tag != T_select && tag != T_textarea) || dom_get_attribute(d, el, "disabled") || dom_get_attribute(d, el, "readonly")) return -1;
    const char *ty = tag == T_input ? dom_get_attribute(d, el, "type") : 0, *v = dom_get_attribute(d, el, "value"); if (!ty) ty = "text";
    if (ci_eq(ty, "hidden") || ci_eq(ty, "button") || ci_eq(ty, "reset") || ci_eq(ty, "submit") || ci_eq(ty, "image")) return -1;
    if (dom_get_attribute(d, el, "required")) {
        if (ci_eq(ty, "checkbox") || ci_eq(ty, "radio")) { if (!dom_get_attribute(d, el, "checked")) return 0; }
        else if (tag == T_textarea) { if (!(v && *v) && !dom_first_child(d, el)) return 0; }
        else if (tag == T_input && (!v || !*v)) return 0;
    }
    if (v && *v && tag == T_input) {
        if (ci_eq(ty, "email")) { const char *at = strchr(v, '@'); if (!at || at == v || !at[1] || strchr(v, ' ')) return 0; }
        if (ci_eq(ty, "url")) { const char *c = strchr(v, ':'); if (!c || c == v || !c[1]) return 0; }
    }
    return in_range(d, el) != 0;
}

static int match_cond(cs_set *s, dom_document *d, const spseudo *p, uint32_t el) {
    uint32_t f = dom_node_flags(d, el), tag = dom_node_atom(d, el);
    switch (p->kind) {
    case SP_TAG: { const char *n = dom_node_name(d, el); return n && ci_eq(n, cx(s, p->name)); }
    case SP_ID: { const char *v = dom_attr_a(d, el, dom_a_atom[A_id]); return v && !strcmp(v, cx(s, p->name)); }
    case SP_CLASS: { const char *v = dom_attr_a(d, el, dom_a_atom[A_class]), *w = cx(s, p->name); return v && word_in(v, w, strlen(w), s->quirks); }
    case SP_ATTR: { const char *v = dom_get_attribute(d, el, cx(s, p->name)); return v && (!p->op || attr_match(v, cx(s, p->val), p->op, 0)); }
    case SP_PSEUDO: { int link = (tag == T_a || tag == T_area || tag == T_link) && dom_attr_a(d, el, dom_a_atom[A_href]);
        return p->a == PC_FIRST_CHILD ? !prev_el(d, el) && dom_node_kind(d, dom_parent(d, el)) != DOM_DOCUMENT : p->a == PC_LINK ? link && !(f & DOM_F_VISITED) : p->a == PC_VISITED ? link && (f & DOM_F_VISITED) :
               p->a == PC_HOVER ? !!(f & DOM_F_HOVER) : p->a == PC_ACTIVE ? !!(f & DOM_F_ACTIVE) : !!(f & DOM_F_FOCUS); }
    case SP_NTH: { if (dom_node_kind(d, dom_parent(d, el)) == DOM_DOCUMENT) return 0; int32_t pos = sib_pos(d, el, p->flags), k = pos - p->b; return p->a ? k % p->a == 0 && k / p->a >= 0 : k == 0; }
    case SP_ONLY: return dom_node_kind(d, dom_parent(d, el)) != DOM_DOCUMENT && sib_pos(d, el, p->flags) == 1 && sib_pos(d, el, p->flags | 1) == 1;
    case SP_ROOT: return !par_el(d, el);
    case SP_EMPTY: for (uint32_t k = dom_first_child(d, el); k; k = dom_next_sibling(d, k)) if (dom_node_kind(d, k) != DOM_COMMENT && !(dom_node_kind(d, k) == DOM_TEXT && !*dom_node_text(d, k))) return 0; return 1;
    case SP_CHECKED: { if (tag == T_option) return dom_get_attribute(d, el, "selected") != 0; const char *ty = tag == T_input ? dom_get_attribute(d, el, "type") : 0; return ty && (ci_eq(ty, "checkbox") || ci_eq(ty, "radio")) && dom_get_attribute(d, el, "checked") != 0; }
    case SP_DISABLED: case SP_ENABLED: { int form = tag == T_input || tag == T_button || tag == T_select || tag == T_textarea || tag == T_option || tag == T_optgroup || tag == T_fieldset;
        return form && (dom_get_attribute(d, el, "disabled") != 0) == (p->kind == SP_DISABLED); }
    case SP_IS: for (int32_t i = 0; i < p->b; i++) { const crule *r = vec_at(&s->subs, sizeof(crule), (uint32_t)(p->a + i)); if (r->ncomp && match_from(s, d, r, r->ncomp - 1, el)) return 1; } return 0;
    case SP_HAS: for (int32_t i = 0; i < p->b; i++) { const crule *r = vec_at(&s->subs, sizeof(crule), (uint32_t)(p->a + i)); if (r->ncomp > 1 && has_match(s, d, r, el)) return 1; } return 0;
    case SP_SCOPE: return el == s->scope_el;
    case SP_HOST: case SP_SLOTTED: {
        if (!s->match_scope) return 0;
        if (p->kind == SP_HOST ? dom_shadow_root(d, el, 0) != s->match_scope : dom_shadow_root(d, dom_parent(d, el), 0) != s->match_scope) return 0;
        if (!p->b) return 1; uint32_t sv = s->match_scope; int hit = 0; s->match_scope = 0;
        for (int32_t i = 0; i < p->b && !hit; i++) { const crule *r = vec_at(&s->subs, sizeof(crule), (uint32_t)(p->a + i)); if (r->ncomp && match_from(s, d, r, r->ncomp - 1, el)) hit = 1; }
        s->match_scope = sv; return hit; }
    case SP_FOCUS_WITHIN: { if (f & DOM_F_FOCUS) return 1; for (uint32_t n = dom_first_child(d, el); n;) { if (dom_node_flags(d, n) & DOM_F_FOCUS) return 1; uint32_t next = dom_first_child(d, n); while (!next && n && n != el) { next = dom_next_sibling(d, n); if (!next) n = dom_parent(d, n); } n = next; } return 0; }
    case SP_PLACEHOLDER_SHOWN: { const char *v = dom_get_attribute(d, el, "value"); return (tag == T_input || tag == T_textarea) && dom_get_attribute(d, el, "placeholder") && (!v || !*v); }
    case SP_VALID: case SP_INVALID: { int v = validity(d, el); return v >= 0 && v == (p->kind == SP_VALID); }
    case SP_INRANGE: case SP_OUTRANGE: { int r = in_range(d, el); return r >= 0 && r == (p->kind == SP_INRANGE); }
    case SP_REQUIRED: case SP_OPTIONAL: return (tag == T_input || tag == T_select || tag == T_textarea) && (dom_get_attribute(d, el, "required") != 0) == (p->kind == SP_REQUIRED);
    case SP_READONLY: case SP_READWRITE: { int rw = ((tag == T_input || tag == T_textarea) && !dom_get_attribute(d, el, "readonly") && !dom_get_attribute(d, el, "disabled")) || dom_get_attribute(d, el, "contenteditable"); return rw == (p->kind == SP_READWRITE); }
    case SP_DEFINED: return 1;
    case SP_POPOVER: return dom_get_attribute(d, el, "popover-open") != 0;
    case SP_OPEN: return dom_get_attribute(d, el, "open") != 0;
    case SP_HEADING: { const char *nm = dom_node_name(d, el); return !(dom_element_ns(d, el)) && nm && (nm[0] == 'h' || nm[0] == 'H') && nm[1] >= '1' && nm[1] <= '6' && !nm[2] && (p->a >> (nm[1] - '0') & 1); }
    case SP_ANYLINK: return (tag == T_a || tag == T_area) && dom_attr_a(d, el, dom_a_atom[A_href]) != 0;
    default: return 0;
    }
}
static int match_comp(cs_set *s, dom_document *d, const scomp *c, uint32_t el) {
    if (c->tag_atom && dom_node_atom(d, el) != c->tag_atom && !(dom_element_ns(d, el) == DOM_NS_XML && c->tag && !strcasecmp(dom_node_name(d, el), cx(s, c->tag)))) return 0;
    if (c->id) { const char *v = dom_attr_a(d, el, dom_a_atom[A_id]); if (!v) return 0; if (s->quirks ? !ci_eq(v, cx(s, c->id)) : strcmp(v, cx(s, c->id))) return 0; }
    if (c->ncls) {
        const char *cl = dom_attr_a(d, el, dom_a_atom[A_class]); if (!cl) return 0;
        const char *w = cx(s, c->cls);
        for (uint32_t i = 0; i < c->ncls; i++) { size_t wl = strlen(w); if (!s->quirks && !strstr(cl, w)) return 0; if (!word_in(cl, w, wl, s->quirks)) return 0; w += wl + 1; }
    }
    for (uint32_t i = 0; i < c->nattr; i++) {
        const sattr *a = vec_at(&s->attrs, sizeof(sattr), c->attr + i); const char *v = dom_attr_a(d, el, a->atom); if (!v) return 0;
        if (a->op == 0) continue;
        const char *want = cx(s, a->val); int ci = a->flag == 1 ? 1 : a->flag == 2 ? 0 : attr_ci(a->atom);
        if (!attr_match(v, want, a->op, ci)) return 0;
    }
    for (uint32_t i = 0; i < c->nps; i++) { const spseudo *p = vec_at(&s->pseudos, sizeof(spseudo), c->ps + i); if (match_cond(s, d, p, el) == p->neg) return 0; }
    if (c->pseudo_cls) {
        uint32_t f = dom_node_flags(d, el); uint32_t pc = c->pseudo_cls;
        if (pc & PC_FIRST_CHILD) { if (prev_el(d, el) || dom_node_kind(d, dom_parent(d, el)) == DOM_DOCUMENT) return 0; }
        if (pc & PC_LINK) { uint32_t t = dom_node_atom(d, el); if (!((t == T_a || t == T_area || t == T_link) && dom_attr_a(d, el, dom_a_atom[A_href])) || (f & DOM_F_VISITED)) return 0; }
        if (pc & PC_VISITED) { uint32_t t = dom_node_atom(d, el); if (!((t == T_a || t == T_area || t == T_link) && dom_attr_a(d, el, dom_a_atom[A_href])) || !(f & DOM_F_VISITED)) return 0; }
        if ((pc & PC_HOVER) && !(f & DOM_F_HOVER)) return 0;
        if ((pc & PC_ACTIVE) && !(f & DOM_F_ACTIVE)) return 0;
        if ((pc & PC_FOCUS) && !(f & DOM_F_FOCUS)) return 0;
        if (pc & PC_LANG) {
            const char *l = lang_of(d, el), *w = cx(s, c->lang); if (!l) return 0; size_t wl = strlen(w);
            if (strlen(l) < wl) return 0; for (size_t k = 0; k < wl; k++) if (tolower((unsigned char)l[k]) != tolower((unsigned char)w[k])) return 0;
            if (l[wl] && l[wl] != '-') return 0;
        }
    }
    return 1;
}
static uint32_t scoped_parent(cs_set *s, dom_document *d, uint32_t el) {
    uint32_t p = par_el(d, el); if (p || !s->match_scope) return p;
    return dom_parent(d, el) == s->match_scope ? dom_shadow_host(d, s->match_scope) : 0;
}
static int match_from(cs_set *s, dom_document *d, const crule *r, int idx, uint32_t el) {
    const scomp *c = vec_at(&s->comps, sizeof(scomp), r->sel + (uint32_t)idx);
    if (!match_comp(s, d, c, el)) return 0;
    if (idx == 0) return 1;
    switch (c->comb) {
    case '>': { uint32_t p = scoped_parent(s, d, el); return p && match_from(s, d, r, idx - 1, p); }
    case '+': { uint32_t p = prev_el(d, el); return p && match_from(s, d, r, idx - 1, p); }
    case '~': for (uint32_t p = prev_el(d, el); p; p = prev_el(d, p)) if (match_from(s, d, r, idx - 1, p)) return 1; return 0;
    default: for (uint32_t p = scoped_parent(s, d, el); p; p = scoped_parent(s, d, p)) if (match_from(s, d, r, idx - 1, p)) return 1; return 0;
    }
}

int cs_query(dom_document *d, const char *sel, uint32_t len, uint32_t root, int first, vec *out) {
    if (memchr(sel, '{', len) || memchr(sel, '}', len)) return 0;
    char *src = malloc((size_t)len + 16); if (!src) return 0; memcpy(src, sel, len); memcpy(src + len, "{color:red}", 11);
    cs_set t; cs_init(&t); int ok = cs_parse(&t, src, len + 11, ORIGIN_AUTHOR, MEDIA_SCREEN, 0, 0, 0) && t.rules.len; free(src);
    if (ok) {
        cs_bind(&t, d);
        for (uint32_t n = dom_first_child(d, root); n;) {
            if (dom_node_kind(d, n) == DOM_ELEMENT) for (uint32_t i = 0; i < t.rules.len; i++) {
                const crule *r = vec_at(&t.rules, sizeof(crule), i); if (r->pseudo || !r->ncomp || !match_from(&t, d, r, r->ncomp - 1, n)) continue;
                uint32_t *q = vec_push(out, 4); if (q) *q = n; break; }
            if (first && out->len) break;
            uint32_t next = dom_first_child(d, n);
            while (!next && n && n != root) { next = dom_next_sibling(d, n); if (!next) n = dom_parent(d, n); }
            n = next;
        }
    }
    cs_free(&t); return ok;
}
int cs_closest(dom_document *d, const char *sel, uint32_t len, uint32_t el, int walk, uint32_t *found) {
    *found = 0; if (memchr(sel, '{', len) || memchr(sel, '}', len)) return 0;
    char *src = malloc((size_t)len + 16); if (!src) return 0; memcpy(src, sel, len); memcpy(src + len, "{color:red}", 11);
    cs_set t; cs_init(&t); int ok = cs_parse(&t, src, len + 11, ORIGIN_AUTHOR, MEDIA_SCREEN, 0, 0, 0) && t.rules.len; free(src);
    if (ok) {
        cs_bind(&t, d);
        for (uint32_t n = el; n && !*found && dom_node_kind(d, n) == DOM_ELEMENT; n = walk ? dom_parent(d, n) : 0)
            for (uint32_t i = 0; i < t.rules.len; i++) {
                const crule *r = vec_at(&t.rules, sizeof(crule), i); if (r->pseudo || !r->ncomp || !match_from(&t, d, r, r->ncomp - 1, n)) continue;
                *found = n; break; }
    }
    cs_free(&t); return ok;
}
int cs_state_matters(cs_set *s, dom_document *d, uint32_t el, uint16_t pc_flags) {
    if (!s->bound) cs_bind(s, d);
    if ((pc_flags & PC_ACTIVE) && s->body_el && dom_attr_a(d, s->body_el, dom_a_atom[A_alink]) && dom_node_atom(d, el) == T_a) return 1;
    for (uint32_t i = 0; i < s->comps.len; i++) {
        const scomp *c = vec_at(&s->comps, sizeof(scomp), i); if (!(c->pseudo_cls & pc_flags)) continue;
        scomp rest = *c; rest.pseudo_cls &= (uint16_t)~(PC_HOVER | PC_ACTIVE | PC_FOCUS); if (match_comp(s, d, &rest, el)) return 1;
    }
    return 0;
}

#define ST_CHUNK 64
static cstyle *style_at(const cs_set *s, uint32_t i) { return ((cstyle **)s->styles.data)[i / ST_CHUNK] + i % ST_CHUNK; }
void cs_styles_free(cs_set *s) { for (uint32_t i = 0; i < s->styles.len; i++) mem_region_free(MEM_STYLE, ((cstyle **)s->styles.data)[i], ST_CHUNK * sizeof(cstyle)); vec_free(&s->styles, sizeof(cstyle *)); s->nstyles = 0; }
static uint32_t intern_style(cs_set *s, const cstyle *c) {
    uint32_t h = 2166136261u; const uint8_t *b = (const uint8_t *)c;
    for (size_t i = 0; i < sizeof *c; i++) h = (h ^ b[i]) * 16777619u;
    if (s->stab_cap == 0 || (s->nstyles + 1) * 2 > s->stab_cap) {
        uint32_t nc = s->stab_cap ? s->stab_cap * 2 : 256; uint32_t *nt = mem_region(MEM_STYLE, (size_t)nc * 4); if (!nt) return 0;
        for (uint32_t i = 0; i < s->nstyles; i++) {
            const uint8_t *sb = (const uint8_t *)style_at(s, i); uint32_t hh = 2166136261u;
            for (size_t k = 0; k < sizeof(cstyle); k++) hh = (hh ^ sb[k]) * 16777619u;
            uint32_t j = hh & (nc - 1); while (nt[j]) j = (j + 1) & (nc - 1); nt[j] = i + 1;
        }
        if (s->stab) mem_region_free(MEM_STYLE, s->stab, (size_t)s->stab_cap * 4);
        s->stab = nt; s->stab_cap = nc;
    }
    uint32_t j = h & (s->stab_cap - 1);
    while (s->stab[j]) { if (!memcmp(style_at(s, s->stab[j] - 1), c, sizeof *c)) return s->stab[j]; j = (j + 1) & (s->stab_cap - 1); }
    if (s->nstyles / ST_CHUNK >= s->styles.len) { cstyle *chunk = mem_region(MEM_STYLE, ST_CHUNK * sizeof(cstyle)); if (!chunk) return 0; cstyle **slot = vec_push(&s->styles, sizeof(cstyle *)); if (!slot) { mem_region_free(MEM_STYLE, chunk, ST_CHUNK * sizeof(cstyle)); return 0; } *slot = chunk; }
    memcpy(style_at(s, s->nstyles), c, sizeof *c); s->stab[j] = ++s->nstyles; return s->nstyles;
}
uint32_t cs_intern_public(cs_set *s, const cstyle *c) { return intern_style(s, c); }
const cstyle *cs_style(const cs_set *s, uint32_t id) { return id && id <= s->nstyles ? style_at(s, id - 1) : 0; }

static void initial_style(cstyle *c) {
    memset(c, 0, sizeof *c);
    c->flex_shrink = 100; c->flex_basis.t = LT_AUTO; c->min_w.t = c->min_h.t = LT_AUTO; c->display = D_INLINE; c->font_weight = 400; c->font_size = PX(16); c->color = 0xff000000u; c->font_family = FF_SERIF;
    for (int i = 0; i < 4; i++) { c->border_w[i] = PX(3); c->border_c[i] = 0xff000000u; }
    c->outline_w = PX(3); c->outline_c = 0xff000000u; c->z_auto = 1; c->clip_auto = 15;
    c->width.t = LT_AUTO; c->height.t = LT_AUTO; c->bg_w.t = c->bg_h.t = LT_AUTO; c->min_w.t = LT_PX; c->min_h.t = LT_PX; c->max_w.t = LT_NONE; c->max_h.t = LT_NONE;
    for (int i = 0; i < 4; i++) { c->margin[i].t = LT_PX; c->padding[i].t = LT_PX; c->off[i].t = LT_AUTO; }
    c->text_indent.t = LT_PX; c->line_height.t = LT_AUTO; c->valign_len.t = LT_PX; c->bg_x.t = LT_PCT; c->bg_y.t = LT_PCT; c->obj_x.t = c->obj_y.t = LT_PCT; c->obj_x.v = c->obj_y.v = 50 * 64; c->empty_cells = 0; c->spacing_h = 0; c->spacing_v = 0;
}
static void inherit_into(cstyle *c, const cstyle *p) {
    c->visibility = p->visibility; c->white_space = p->white_space; c->word_break = p->word_break; c->overflow_wrap = p->overflow_wrap; c->pointer_none = p->pointer_none; c->text_align = p->text_align; c->text_transform = p->text_transform; c->font_style = p->font_style;
    c->font_small_caps = p->font_small_caps; c->font_family = p->font_family; c->web_face = p->web_face; c->list_type = p->list_type; c->list_pos = p->list_pos; c->border_collapse = p->border_collapse;
    c->transparent = p->transparent; c->fill = p->fill; c->stroke = p->stroke; c->svg_set = p->svg_set; c->vars = p->vars; c->caption_side = p->caption_side; c->empty_cells = p->empty_cells; c->direction = p->direction; c->cursor = p->cursor; c->font_weight = p->font_weight; c->font_size = p->font_size;
    c->line_height = p->line_height; c->line_height_num = p->line_height_num; c->color = p->color; c->letter_spacing = p->letter_spacing; c->word_spacing = p->word_spacing;
    c->text_indent = p->text_indent; c->spacing_h = p->spacing_h; c->spacing_v = p->spacing_v; c->list_image = p->list_image; c->quotes = p->quotes; c->text_shadow = p->text_shadow; c->ul_offset = p->ul_offset;
}
uint32_t cs_root_style(cs_set *s) { cstyle c; initial_style(&c); return intern_style(s, &c); }
uint32_t cs_compute_text_style(cs_set *s, uint32_t parent_style) {
    cstyle c; initial_style(&c); const cstyle *p = cs_style(s, parent_style); if (p) inherit_into(&c, p); return intern_style(s, &c);
}
uint32_t cs_node_style(const cs_set *s, uint32_t node) { return node < s->node_style.len ? ((const uint32_t *)s->node_style.data)[node] : 0; }
void cs_set_node_style(cs_set *s, uint32_t node, uint32_t style) {
    while (s->node_style.len <= node) { uint32_t *z = vec_push(&s->node_style, 4); if (!z) return; *z = 0; }
    ((uint32_t *)s->node_style.data)[node] = style;
}

typedef struct { const cdecl_t *d; uint64_t key; } entry;
static int cmp_entry(const void *a, const void *b) { const entry *x = a, *y = b; return x->key < y->key ? -1 : x->key > y->key ? 1 : (x->d < y->d ? -1 : x->d > y->d); }

#ifdef PLAT_NO_TLS
#define PLAT_STYLE_TL
#else
#define PLAT_STYLE_TL _Thread_local
#endif
float cs_zoom = 1.0f;
static PLAT_STYLE_TL lu g_rem = 1024;
static PLAT_STYLE_TL const cs_set *g_set;
static void calc_parts(int32_t off, lu font_size, double *px, double *pct) {
    cs_calc_ctx c = { font_size / 64.0, g_rem / 64.0, g_set && g_set->vw > 0 ? g_set->vw : 800, g_set && g_set->vh > 0 ? g_set->vh : 600 };
    *px = 0; *pct = 0; if (g_set) cs_calc_eval(cs_extra(g_set, (uint32_t)off), &c, px, pct);
}
static lu len_to_lu(int32_t a, int32_t unit, lu font_size, lu pct_base, int *is_pct) {
    *is_pct = 0;
    switch (unit) {
    case UN_PX: return a;
    case UN_CALC: { double px, pct; calc_parts(a, font_size, &px, &pct); return len_clamp64(llround(px * 64)); }
    case UN_REM: return len_clamp64(((int64_t)a * g_rem) / 4096);
    case UN_EM: return len_clamp64(((int64_t)a * font_size) / 4096);
    case UN_EX: return len_clamp64(((int64_t)a * font_size) / 8192);
    default: *is_pct = 1; (void)pct_base; return a;
    }
}
static clen mk_clen(const cdecl_t *d, lu font_size, int pct_ok) {
    clen r; r.v = 0; r.t = LT_PX; r.add = 0;
    if (d->kind == K_LEN && d->b == UN_CALC) { double px, pct; calc_parts(d->a, font_size, &px, &pct); if (pct != 0 && pct_ok) { r.t = LT_PCT; r.v = len_clamp64(llround(pct * 64)); r.add = len_clamp64(llround(px * 64)); } else r.v = len_clamp64(llround(px * 64)); return r; }
    if (d->kind == K_AUTO) { r.t = LT_AUTO; return r; }
    if (d->kind == K_NONE) { r.t = LT_NONE; return r; }
    int pct; r.v = len_to_lu(d->a, d->b, font_size, 0, &pct); if (pct && pct_ok) r.t = LT_PCT;
    return r;
}
static const int font_px[] = { 9, 10, 13, 16, 18, 24, 32 };
static int family_generic(const char *name) { (void)name; return FF_SERIF; }

static void first_color(const char *g, uint32_t *col) {
    const char *p = strchr(g, '('); if (!p || !strstr(g, "gradient(")) return;
    for (p++; *p;) {
        char arg[64]; size_t n = 0; int depth = 0;
        while (*p == ' ') p++;
        for (; *p && (depth || (*p != ',' && *p != ')' && *p != ' ')); p++) { if (*p == '(') depth++; else if (*p == ')') depth--; if (n < sizeof arg - 1) arg[n++] = *p; }
        arg[n] = 0; uint32_t c;
        if (n && cs_parse_color(arg, &c) && (c >> 24)) { *col = c; return; }
        while (*p && *p != ',') { if (*p == '(') depth++; p++; }
        if (*p) p++;
    }
}
static void apply_all(cs_set *s, cstyle *c, const cstyle *parent, const cdecl_t *sp[P__LONGHANDS]) {
    const cdecl_t *d;
    lu psize = parent ? parent->font_size : PX(16);
    g_rem = s->root_font ? s->root_font : PX(16);
    if ((d = sp[P_FONT_SIZE])) {
        if (d->kind == K_INHERIT) c->font_size = psize;
        else if (d->kind == K_KW) { int k = d->a; if (k <= 6) c->font_size = PX(font_px[k]); else if (k == 7) c->font_size = (lu)((int64_t)psize * 12 / 10); else c->font_size = (lu)((int64_t)psize * 10 / 12); }
        else if (d->b == UN_PX) c->font_size = d->a;
        else if (d->b == UN_EM) c->font_size = (lu)(((int64_t)d->a * psize) / 4096);
        else if (d->b == UN_EX) c->font_size = (lu)(((int64_t)d->a * psize) / 8192);
        else if (d->b == UN_CALC) { double px, pct; calc_parts(d->a, psize, &px, &pct); c->font_size = len_clamp64(llround(px * 64 + pct * psize / 100)); }
        else if (d->b == UN_REM) c->font_size = len_clamp64(((int64_t)d->a * g_rem) / 4096);
        else c->font_size = (lu)(((int64_t)d->a * psize) / (100 * 64));
        if (c->font_size > (1 << 20)) c->font_size = 1 << 20;
        if (c->font_size < 0) c->font_size = 0;
    }
    lu fs = c->font_size;
    if (!s->root_font) s->root_font = fs; g_rem = s->root_font;
#define KW(p, field, type) if ((d = sp[p])) { if (d->kind == K_INHERIT) { if (parent) c->field = parent->field; } else if (d->kind == K_KW) c->field = (type)d->a; }
    KW(P_DISPLAY, display, uint8_t) KW(P_POSITION, position, uint8_t) KW(P_FLOAT, floatp, uint8_t) KW(P_CLEAR, clear, uint8_t) KW(P_VISIBILITY, visibility, uint8_t)
    KW(P_OVERFLOW, overflow, uint8_t) KW(P_WHITE_SPACE, white_space, uint8_t) KW(P_WORD_BREAK, word_break, uint8_t) KW(P_OVERFLOW_WRAP, overflow_wrap, uint8_t) KW(P_OBJECT_FIT, object_fit, uint8_t) KW(P_POINTER_EVENTS, pointer_none, uint8_t) KW(P_APPEARANCE, appearance_none, uint8_t) KW(P_TEXT_ALIGN, text_align, uint8_t) KW(P_TEXT_TRANSFORM, text_transform, uint8_t)
    KW(P_FONT_STYLE, font_style, uint8_t) KW(P_FONT_VARIANT, font_small_caps, uint8_t) KW(P_LIST_TYPE, list_type, uint8_t) KW(P_LIST_POS, list_pos, uint8_t)
    KW(P_BORDER_COLLAPSE, border_collapse, uint8_t) KW(P_CAPTION_SIDE, caption_side, uint8_t) KW(P_EMPTY_CELLS, empty_cells, uint8_t) KW(P_TABLE_LAYOUT, table_layout, uint8_t)
    KW(P_DIRECTION, direction, uint8_t) KW(P_BG_REPEAT, bg_repeat, uint8_t) KW(P_BG_ATTACH, bg_attach, uint8_t) KW(P_BG_CLIP, bg_clip, uint8_t) KW(P_CURSOR, cursor, uint8_t) KW(P_OUTLINE_STYLE, outline_style, uint8_t) KW(P_BOX_SIZING, box_sizing, uint8_t)
    KW(P_FLEX_DIRECTION, flex_dir, uint8_t) KW(P_FLEX_WRAP, flex_wrap, uint8_t) KW(P_JUSTIFY_CONTENT, justify_content, uint8_t) KW(P_ALIGN_ITEMS, align_items, uint8_t)
    KW(P_ALIGN_SELF, align_self, uint8_t) KW(P_ALIGN_CONTENT, align_content, uint8_t) KW(P_JUSTIFY_ITEMS, justify_items, uint8_t) KW(P_JUSTIFY_SELF, justify_self, uint8_t)
    KW(P_ANIM_DUR, anim_dur, uint16_t) KW(P_ANIM_DELAY, anim_delay, uint16_t) KW(P_ANIM_ITER, anim_iter, uint16_t) KW(P_TRANS_DUR, trans_dur, uint16_t) KW(P_TRANS_DELAY, trans_delay, uint16_t)
    KW(P_GRID_FLOW, grid_flow, uint8_t) KW(P_FLEX_GROW, flex_grow, uint16_t) KW(P_FLEX_SHRINK, flex_shrink, uint16_t) KW(P_ORDER, order, int16_t)
#undef KW
    for (int i = 0; i < 4; i++) {
        if ((d = sp[P_BORDER_TOP_STYLE + i])) { if (d->kind == K_INHERIT) { if (parent) c->border_style[i] = parent->border_style[i]; } else c->border_style[i] = (uint8_t)d->a; }
    }
    if ((d = sp[P_FONT_FAMILY])) { if (d->kind == K_INHERIT) { if (parent) { c->font_family = parent->font_family; c->web_face = parent->web_face; } } else { c->font_family = (uint8_t)d->a; c->web_face = (uint8_t)(d->a >> 8); } }
    if ((d = sp[P_FONT_WEIGHT])) {
        int pw = parent ? parent->font_weight : 400;
        if (d->kind == K_INHERIT) c->font_weight = (uint16_t)pw;
        else if (d->kind == K_KW) c->font_weight = (uint16_t)(d->a == 1 ? (pw < 400 ? 400 : pw < 600 ? 700 : 900) : (pw < 600 ? 100 : pw < 800 ? 400 : 700));
        else c->font_weight = (uint16_t)d->a;
    }
    if ((d = sp[P_TEXT_DECORATION])) { if (d->kind == K_INHERIT) { if (parent) c->text_decoration = parent->text_decoration; } else c->text_decoration = (uint8_t)d->a; }
    if ((d = sp[P_OPACITY]) && d->kind == K_KW) { if (d->a >= 255) c->transparent = 1; else c->fade = (uint8_t)d->a; }
#define STR(P_, f) if ((d = sp[P_])) { if (d->kind == K_URL) c->f = (uint32_t)d->a; else if (d->kind == K_NONE) c->f = 0; else if (d->kind == K_INHERIT && parent) c->f = parent->f; }
    STR(P_BOX_SHADOW, box_shadow) STR(P_TEXT_SHADOW, text_shadow) STR(P_MASK_IMAGE, mask_image) STR(P_MASK_SIZE, mask_size) STR(P_CLIP_PATH, clip_path) STR(P_ANIM_NAME, anim_name)
#undef STR
    if ((d = sp[P_TEXT_OVERFLOW])) c->ellipsis = d->kind == K_URL && !strncasecmp(cs_extra(s, (uint32_t)d->a), "ellipsis", 8);
    if (c->transparent) c->visibility = VIS_HIDDEN;
    if ((d = sp[P_ASPECT])) c->aspect = d->kind == K_NUM ? (uint32_t)d->a : 0;
    if ((d = sp[P_FILL]) && d->kind != K_INHERIT) { c->svg_set = (uint8_t)((c->svg_set & ~7u) | (d->kind == K_COLOR ? 1 : d->kind == K_CURRENT ? 4 : d->kind == K_KW ? 2 : 0)); c->fill = d->kind == K_COLOR ? (uint32_t)d->a : 0; }
    if ((d = sp[P_STROKE]) && d->kind != K_INHERIT) { c->svg_set = (uint8_t)((c->svg_set & ~56u) | (d->kind == K_COLOR ? 8 : d->kind == K_CURRENT ? 32 : d->kind == K_KW ? 16 : 0)); c->stroke = d->kind == K_COLOR ? (uint32_t)d->a : 0; }
#define TXT(p, field) if ((d = sp[p])) { if (d->kind == K_INHERIT) { if (parent) c->field = parent->field; } else c->field = d->kind == K_LIST ? (uint32_t)d->a : 0; }
    TXT(P_GRID_COLS, grid_cols) TXT(P_GRID_ROWS, grid_rows) TXT(P_GRID_AREAS, grid_areas) TXT(P_GRID_ACOLS, grid_acols) TXT(P_GRID_AROWS, grid_arows)
    TXT(P_GRID_CS, grid_cs) TXT(P_GRID_CE, grid_ce) TXT(P_GRID_RS, grid_rs) TXT(P_GRID_RE, grid_re)
#undef TXT
#define LEN(p, field, pct) if ((d = sp[p])) { if (d->kind == K_INHERIT) { if (parent) c->field = parent->field; } else c->field = mk_clen(d, fs, pct); }
    LEN(P_WIDTH, width, 1) LEN(P_HEIGHT, height, 1) LEN(P_MIN_WIDTH, min_w, 1) LEN(P_MAX_WIDTH, max_w, 1) LEN(P_MIN_HEIGHT, min_h, 1) LEN(P_MAX_HEIGHT, max_h, 1)
    LEN(P_TOP, off[0], 1) LEN(P_RIGHT, off[1], 1) LEN(P_BOTTOM, off[2], 1) LEN(P_LEFT, off[3], 1) LEN(P_TEXT_INDENT, text_indent, 1)
    LEN(P_MARGIN_TOP, margin[0], 1) LEN(P_MARGIN_RIGHT, margin[1], 1) LEN(P_MARGIN_BOTTOM, margin[2], 1) LEN(P_MARGIN_LEFT, margin[3], 1)
    LEN(P_PADDING_TOP, padding[0], 1) LEN(P_PADDING_RIGHT, padding[1], 1) LEN(P_PADDING_BOTTOM, padding[2], 1) LEN(P_PADDING_LEFT, padding[3], 1)
    LEN(P_BG_POS_X, bg_x, 1) LEN(P_BG_POS_Y, bg_y, 1) LEN(P_OBJPOS_X, obj_x, 1) LEN(P_OBJPOS_Y, obj_y, 1)
#define PXLEN(p, field, rel) if ((d = sp[p])) { if (d->kind == K_INHERIT) { if (parent) c->field = parent->field; } else { int pc; c->field = len_to_lu(d->a, d->b, fs, rel, &pc); } }
    PXLEN(P_OUTLINE_OFFSET, outline_offset, 0) PXLEN(P_TD_THICK, deco_thick, fs) PXLEN(P_UL_OFFSET, ul_offset, fs)
#undef PXLEN
    if ((d = sp[P_TD_STYLE]) && d->kind == K_KW) c->deco_style = (uint8_t)d->a;
    if ((d = sp[P_BG_SIZE]) && d->kind == K_KW) { c->bg_size = (uint32_t)d->a; c->bg_w.t = LT_AUTO; } else { c->bg_size = 0; LEN(P_BG_SIZE, bg_w, 1) }
    if ((d = sp[P_BG_SIZE_H]) && d->kind == K_KW) c->bg_h.t = LT_AUTO; else { LEN(P_BG_SIZE_H, bg_h, 1) }
    LEN(P_FLEX_BASIS, flex_basis, 1) LEN(P_ROW_GAP, row_gap, 1) LEN(P_COL_GAP, col_gap, 1) LEN(P_TX, tx, 1) LEN(P_TY, ty, 1)
    LEN(P_RADIUS_TL, radius[0], 1) LEN(P_RADIUS_TR, radius[1], 1) LEN(P_RADIUS_BR, radius[2], 1) LEN(P_RADIUS_BL, radius[3], 1)
#undef LEN
    if ((d = sp[P_LINE_CLAMP]) && d->kind == K_KW && d->a > 0 && c->overflow != OV_VISIBLE) {
        lu lh = c->line_height_num ? (lu)(((int64_t)c->font_size * c->line_height.v + 2048) / 4096) : c->line_height.t == LT_PX ? c->line_height.v : fs * 115 / 100;
        c->max_h.t = LT_PX; c->max_h.v = lh * d->a + (c->box_sizing ? c->padding[0].v + c->padding[2].v + c->border_w[0] + c->border_w[2] : 0);
    }
    if ((d = sp[P_VALIGN])) {
        if (d->kind == K_INHERIT) { if (parent) { c->valign = parent->valign; c->valign_len = parent->valign_len; } }
        else if (d->kind == K_KW) c->valign = (uint8_t)d->a;
        else { c->valign = VA_LENGTH; c->valign_len = mk_clen(d, fs, 1); }
    }
    if ((d = sp[P_LINE_HEIGHT])) {
        if (d->kind == K_INHERIT) { if (parent) { c->line_height = parent->line_height; c->line_height_num = parent->line_height_num; } }
        else if (d->kind == K_AUTO) { c->line_height.t = LT_AUTO; c->line_height.v = 0; c->line_height_num = 0; }
        else if (d->kind == K_NUM) { c->line_height.t = LT_PX; c->line_height.v = d->a; c->line_height_num = 1; }
        else { int pct; lu v = len_to_lu(d->a, d->b, fs, 0, &pct); if (pct) v = (lu)(((int64_t)d->a * fs) / (100 * 64)); c->line_height.t = LT_PX; c->line_height.v = v; c->line_height_num = 0; }
    }
    if ((d = sp[P_LETTER_SPACING])) { if (d->kind == K_INHERIT) { if (parent) c->letter_spacing = parent->letter_spacing; } else { int p; c->letter_spacing = len_to_lu(d->a, d->b, fs, 0, &p); } }
    if ((d = sp[P_WORD_SPACING])) { if (d->kind == K_INHERIT) { if (parent) c->word_spacing = parent->word_spacing; } else { int p; c->word_spacing = len_to_lu(d->a, d->b, fs, 0, &p); } }
    if ((d = sp[P_SPACING_H])) { if (d->kind == K_INHERIT) { if (parent) c->spacing_h = parent->spacing_h; } else { int p; c->spacing_h = len_to_lu(d->a, d->b, fs, 0, &p); } }
    if ((d = sp[P_SPACING_V])) { if (d->kind == K_INHERIT) { if (parent) c->spacing_v = parent->spacing_v; } else { int p; c->spacing_v = len_to_lu(d->a, d->b, fs, 0, &p); } }
    for (int i = 0; i < 4; i++)
        if ((d = sp[P_BORDER_TOP_WIDTH + i])) { if (d->kind == K_INHERIT) { if (parent) c->border_w[i] = parent->border_w[i]; } else { int p; c->border_w[i] = len_to_lu(d->a, d->b, fs, 0, &p); } }
    if ((d = sp[P_OUTLINE_WIDTH])) { if (d->kind != K_INHERIT) { int p; c->outline_w = len_to_lu(d->a, d->b, fs, 0, &p); } else if (parent) c->outline_w = parent->outline_w; }
    if ((d = sp[P_Z_INDEX])) { if (d->kind == K_INHERIT) { if (parent) { c->z_auto = parent->z_auto; c->z_index = parent->z_index; } } else if (d->kind == K_AUTO) c->z_auto = 1; else { c->z_auto = 0; c->z_index = d->a; } }
    if ((d = sp[P_COLOR])) { if (d->kind == K_INHERIT) { if (parent) c->color = parent->color; } else if (d->kind == K_COLOR) c->color = (uint32_t)d->a; }
    if ((d = sp[P_BG_COLOR])) { if (d->kind == K_INHERIT) { if (parent) c->bg_color = parent->bg_color; } else c->bg_color = d->kind == K_CURRENT ? c->color : (uint32_t)d->a; }
    for (int i = 0; i < 4; i++) {
        c->border_c[i] = c->color;
        if ((d = sp[P_BORDER_TOP_COLOR + i])) { if (d->kind == K_INHERIT) { if (parent) c->border_c[i] = parent->border_c[i]; } else if (d->kind == K_COLOR) c->border_c[i] = (uint32_t)d->a; }
    }
    if ((d = sp[P_TD_COLOR])) { if (d->kind == K_INHERIT) { if (parent) c->deco_color = parent->deco_color; } else c->deco_color = d->kind == K_COLOR ? (uint32_t)d->a : 0; }
    c->outline_c = c->color; if ((d = sp[P_OUTLINE_COLOR]) && d->kind == K_COLOR) c->outline_c = (uint32_t)d->a;
    if ((d = sp[P_BG_IMAGE])) { if (d->kind == K_INHERIT) { if (parent) c->bg_image = parent->bg_image; } else c->bg_image = d->kind == K_URL ? (uint32_t)d->a : 0; }
    if (c->bg_clip == 3) {
        uint32_t col = c->bg_color;
        if (c->bg_image) first_color(cs_extra(s, c->bg_image), &col);
        if (col >> 24) c->color = col;
        c->bg_color = 0; c->bg_image = 0;
    }
    if ((d = sp[P_LIST_IMAGE])) { if (d->kind == K_INHERIT) { if (parent) c->list_image = parent->list_image; } else c->list_image = d->kind == K_URL ? (uint32_t)d->a : 0; }
    if ((d = sp[P_CONTENT])) c->content = d->kind == K_LIST ? (uint32_t)d->a : (d->kind == K_NONE ? 0xffffffffu : 0);
    if ((d = sp[P_QUOTES])) { if (d->kind == K_INHERIT) { if (parent) c->quotes = parent->quotes; } else c->quotes = d->kind == K_LIST ? (uint32_t)d->a : 0xffffffffu; }
    if ((d = sp[P_COUNTER_RESET])) c->counter_reset = d->kind == K_LIST ? (uint32_t)d->a : 0;
    if ((d = sp[P_COUNTER_INC])) c->counter_inc = d->kind == K_LIST ? (uint32_t)d->a : 0;
    if ((d = sp[P_CLIP])) {
        if (d->kind == K_LIST) { const char *e = cs_extra(s, (uint32_t)d->a); int32_t v[4]; memcpy(v, e, 16); c->clip_auto = 0; for (int i = 0; i < 4; i++) { if (v[i] == (int32_t)0x80000000) c->clip_auto |= (uint8_t)(1 << i); c->clip[i] = v[i]; } }
        else c->clip_auto = 15;
    }
    (void)family_generic;
}
static void fixup(cstyle *c, int is_root) {
    c->sticky = c->position == POS_STICKY; if (c->sticky) c->position = POS_RELATIVE;
    if (c->display == D_NONE) return;
    if (is_root && c->display == D_CONTENTS) c->display = D_BLOCK;
    if (c->position == POS_ABSOLUTE || c->position == POS_FIXED) c->floatp = FL_NONE;
    if (c->floatp != FL_NONE || c->position == POS_ABSOLUTE || c->position == POS_FIXED || is_root) {
        switch (c->display) {
        case D_INLINE_TABLE: c->display = D_TABLE; break;
        case D_INLINE_FLEX: c->display = D_FLEX; break;
        case D_INLINE_GRID: c->display = D_GRID; break;
        case D_INLINE: case D_RUN_IN: case D_TABLE_ROW_GROUP: case D_TABLE_COLUMN: case D_TABLE_COLUMN_GROUP: case D_TABLE_HEADER_GROUP: case D_TABLE_FOOTER_GROUP:
        case D_TABLE_ROW: case D_TABLE_CELL: case D_TABLE_CAPTION: case D_INLINE_BLOCK: c->display = D_BLOCK; break;
        default: break;
        }
    }
    for (int i = 0; i < 4; i++) if (c->border_style[i] == B_NONE || c->border_style[i] == B_HIDDEN) c->border_w[i] = 0;
    if (c->outline_style == B_NONE) c->outline_w = 0;
}

static int parse_dim(const char *s, int32_t *a, int32_t *u) {
    while (isspace((unsigned char)*s)) s++;
    if (!isdigit((unsigned char)*s)) return 0;
    double v = 0; while (isdigit((unsigned char)*s)) v = v * 10 + (*s++ - '0');
    if (*s == '.') { s++; double f = 0.1; while (isdigit((unsigned char)*s)) { v += (*s++ - '0') * f; f /= 10; } }
    if (*s == '%') { *a = (int32_t)(v * 64); *u = UN_PCT; } else { *a = (int32_t)(v * 64 * cs_zoom); *u = UN_PX; }
    return 1;
}
static void hput(vec *o, int prop, int kind, int32_t a, int32_t b) { cdecl_t *d = vec_push(o, sizeof(cdecl_t)); if (d) { d->prop = (uint16_t)prop; d->important = 0; d->kind = (uint8_t)kind; d->a = a; d->b = b; } }
static void h_color(vec *o, int prop, const char *v) { uint32_t c; if (cs_legacy_color(v, &c)) hput(o, prop, K_COLOR, (int32_t)c, 0); }
static void h_dim(vec *o, int prop, const char *v) { int32_t a, u; if (parse_dim(v, &a, &u)) hput(o, prop, K_LEN, a, u); }
static void h_url(cs_set *s, vec *o, int prop, const char *v) { if (*v) hput(o, prop, K_URL, (int32_t)cs_extra_add(s, v, (uint32_t)strlen(v)), 0); }
static void h_align_block(vec *o, const char *v) {
    if (ci_eq(v, "left")) hput(o, P_TEXT_ALIGN, K_KW, TA_LEFT, 0); else if (ci_eq(v, "right")) hput(o, P_TEXT_ALIGN, K_KW, TA_RIGHT, 0);
    else if (ci_eq(v, "center") || ci_eq(v, "middle")) hput(o, P_TEXT_ALIGN, K_KW, TA_WCENTER, 0); else if (ci_eq(v, "justify")) hput(o, P_TEXT_ALIGN, K_KW, TA_JUSTIFY, 0);
}
static void h_valign(vec *o, const char *v) {
    if (ci_eq(v, "top")) hput(o, P_VALIGN, K_KW, VA_TOP, 0); else if (ci_eq(v, "middle")) hput(o, P_VALIGN, K_KW, VA_MIDDLE, 0);
    else if (ci_eq(v, "bottom")) hput(o, P_VALIGN, K_KW, VA_BOTTOM, 0); else if (ci_eq(v, "baseline")) hput(o, P_VALIGN, K_KW, VA_BASELINE, 0);
}
static uint32_t ancestor_tag(const dom_document *d, uint32_t el, uint32_t tag) { for (uint32_t p = par_el(d, el); p; p = par_el(d, p)) if (dom_node_atom(d, p) == tag) return p; return 0; }
static void hints(cs_set *s, dom_document *d, uint32_t el, uint32_t tag, vec *o) {
#define AT(a) dom_attr_a(d, el, dom_a_atom[A_##a])
    const char *v;
    switch (tag) {
    case T_body:
        if ((v = AT(bgcolor))) h_color(o, P_BG_COLOR, v);
        if ((v = AT(text))) h_color(o, P_COLOR, v);
        if ((v = AT(background))) h_url(s, o, P_BG_IMAGE, v);
        if ((v = AT(leftmargin)) || (v = AT(marginwidth))) { int32_t a, u; if (parse_dim(v, &a, &u) && u == UN_PX) { hput(o, P_MARGIN_LEFT, K_LEN, a, u); hput(o, P_MARGIN_RIGHT, K_LEN, a, u); } }
        if ((v = AT(topmargin)) || (v = AT(marginheight))) { int32_t a, u; if (parse_dim(v, &a, &u) && u == UN_PX) { hput(o, P_MARGIN_TOP, K_LEN, a, u); hput(o, P_MARGIN_BOTTOM, K_LEN, a, u); } }
        break;
    case T_a:
        if (dom_attr_a(d, el, dom_a_atom[A_href]) && s->body_el) {
            const char *l = dom_attr_a(d, s->body_el, dom_a_atom[A_link]);
            uint32_t f = dom_node_flags(d, el);
            if (f & DOM_F_ACTIVE) { const char *al = dom_attr_a(d, s->body_el, dom_a_atom[A_alink]); if (al) h_color(o, P_COLOR, al); }
            else if (f & DOM_F_VISITED) { const char *vl = dom_attr_a(d, s->body_el, dom_a_atom[A_vlink]); if (vl) h_color(o, P_COLOR, vl); }
            else if (l) h_color(o, P_COLOR, l);
        }
        break;
    case T_font:
        if ((v = AT(color))) h_color(o, P_COLOR, v);
        if ((v = AT(face))) { char b[128]; snprintf(b, sizeof b, "%s", v); int fam = FF_SERIF; for (char *p = b; *p; p++) *p = (char)tolower((unsigned char)*p);
            if (strstr(b, "mono") || strstr(b, "courier") || strstr(b, "console")) fam = FF_MONO; else if (strstr(b, "arial") || strstr(b, "helvetica") || strstr(b, "verdana") || strstr(b, "sans") || strstr(b, "tahoma") || strstr(b, "geneva")) fam = FF_SANS;
            hput(o, P_FONT_FAMILY, K_KW, fam, 0); }
        if ((v = AT(size))) {
            int rel = (*v == '+' || *v == '-'); int n = atoi(v + (*v == '+' ? 1 : 0)); int sz = rel ? 3 + n : n; if (sz < 1) sz = 1; if (sz > 7) sz = 7;
            static const int px[] = { 0, 10, 13, 16, 18, 24, 32, 48 }; hput(o, P_FONT_SIZE, K_LEN, (int32_t)PX(px[sz]), UN_PX);
        }
        break;
    case T_table: {
        if ((v = AT(width))) h_dim(o, P_WIDTH, v);
        if ((v = AT(height))) h_dim(o, P_HEIGHT, v);
        if ((v = AT(bgcolor))) h_color(o, P_BG_COLOR, v);
        if ((v = AT(background))) h_url(s, o, P_BG_IMAGE, v);
        if ((v = AT(border))) {
            int32_t a = *v ? atoi(v) : 1; if (a < 0) a = 0; if (!*v) a = 1;
            for (int i = 0; i < 4; i++) { hput(o, P_BORDER_TOP_WIDTH + i, K_LEN, (int32_t)PX(a), UN_PX); hput(o, P_BORDER_TOP_STYLE + i, K_KW, a ? (AT(bordercolor) ? B_SOLID : B_OUTSET) : B_NONE, 0); }
            const char *bc = AT(bordercolor); uint32_t cc = 0xff808080u; if (bc) cs_legacy_color(bc, &cc);
            if (bc) for (int i = 0; i < 4; i++) hput(o, P_BORDER_TOP_COLOR + i, K_COLOR, (int32_t)cc, 0);
        }
        if ((v = AT(cellspacing))) { int32_t a = atoi(v); if (a < 0) a = 0; hput(o, P_SPACING_H, K_LEN, (int32_t)PX(a), UN_PX); hput(o, P_SPACING_V, K_LEN, (int32_t)PX(a), UN_PX); }
        if ((v = AT(align))) {
            if (ci_eq(v, "left")) hput(o, P_FLOAT, K_KW, FL_LEFT, 0); else if (ci_eq(v, "right")) hput(o, P_FLOAT, K_KW, FL_RIGHT, 0);
            else if (ci_eq(v, "center")) { hput(o, P_MARGIN_LEFT, K_AUTO, 0, 0); hput(o, P_MARGIN_RIGHT, K_AUTO, 0, 0); }
        }
        if ((v = AT(rules)) && ci_eq(v, "none")) {}
        break; }
    case T_td: case T_th: {
        if ((v = AT(width))) h_dim(o, P_WIDTH, v);
        if ((v = AT(height))) h_dim(o, P_HEIGHT, v);
        if ((v = AT(bgcolor))) h_color(o, P_BG_COLOR, v);
        if ((v = AT(background))) h_url(s, o, P_BG_IMAGE, v);
        if ((v = AT(align))) h_align_block(o, v); else {  }
        if ((v = AT(valign))) h_valign(o, v);
        if (AT(nowrap)) hput(o, P_WHITE_SPACE, K_KW, WS_NOWRAP, 0);
        uint32_t tb = ancestor_tag(d, el, T_table);
        if (tb) {
            const char *cp = dom_attr_a(d, tb, dom_a_atom[A_cellpadding]);
            if (cp) { int32_t a, u; if (parse_dim(cp, &a, &u)) for (int i = 0; i < 4; i++) hput(o, P_PADDING_TOP + i, K_LEN, a, u); }
            else for (int i = 0; i < 4; i++) hput(o, P_PADDING_TOP + i, K_LEN, (int32_t)PX(1), UN_PX);
            const char *b = dom_attr_a(d, tb, dom_a_atom[A_border]);
            if (b && atoi(b) > 0) { for (int i = 0; i < 4; i++) { hput(o, P_BORDER_TOP_WIDTH + i, K_LEN, (int32_t)PX(1), UN_PX); hput(o, P_BORDER_TOP_STYLE + i, K_KW, dom_attr_a(d, tb, dom_a_atom[A_bordercolor]) ? B_SOLID : B_INSET, 0); }
                const char *bc = dom_attr_a(d, tb, dom_a_atom[A_bordercolor]); uint32_t cc; if (bc && cs_legacy_color(bc, &cc)) for (int i = 0; i < 4; i++) hput(o, P_BORDER_TOP_COLOR + i, K_COLOR, (int32_t)cc, 0); }
        }
        break; }
    case T_tr: case T_thead: case T_tbody: case T_tfoot: case T_col: case T_colgroup:
        if ((v = AT(bgcolor))) h_color(o, P_BG_COLOR, v);
        if ((v = AT(align))) h_align_block(o, v);
        if ((v = AT(valign))) h_valign(o, v);
        if ((tag == T_col || tag == T_colgroup) && (v = AT(width))) h_dim(o, P_WIDTH, v);
        break;
    case T_img: case T_object: case T_applet: case T_embed: case T_iframe: case T_input: case T_video: tag_dims: {
        if (tag == T_iframe && (v = AT(frameborder)) && (!strcmp(v, "0") || ci_eq(v, "no"))) for (int i = 0; i < 4; i++) { hput(o, P_BORDER_TOP_WIDTH + i, K_LEN, 0, UN_PX); hput(o, P_BORDER_TOP_STYLE + i, K_KW, B_NONE, 0); }
        if ((v = AT(width))) h_dim(o, P_WIDTH, v);
        if ((v = AT(height))) h_dim(o, P_HEIGHT, v);
        if (tag == T_img || tag == T_object || tag == T_applet || tag == T_embed) {
            if ((v = AT(border))) { int32_t a = atoi(v); if (a < 0) a = 0; for (int i = 0; i < 4; i++) { hput(o, P_BORDER_TOP_WIDTH + i, K_LEN, (int32_t)PX(a), UN_PX); hput(o, P_BORDER_TOP_STYLE + i, K_KW, a ? B_SOLID : B_NONE, 0); } }
            if ((v = AT(hspace))) { int32_t a = atoi(v); hput(o, P_MARGIN_LEFT, K_LEN, (int32_t)PX(a), UN_PX); hput(o, P_MARGIN_RIGHT, K_LEN, (int32_t)PX(a), UN_PX); }
            if ((v = AT(vspace))) { int32_t a = atoi(v); hput(o, P_MARGIN_TOP, K_LEN, (int32_t)PX(a), UN_PX); hput(o, P_MARGIN_BOTTOM, K_LEN, (int32_t)PX(a), UN_PX); }
        }
        if ((v = AT(align))) {
            if (ci_eq(v, "left")) hput(o, P_FLOAT, K_KW, FL_LEFT, 0); else if (ci_eq(v, "right")) hput(o, P_FLOAT, K_KW, FL_RIGHT, 0);
            else if (ci_eq(v, "top")) hput(o, P_VALIGN, K_KW, VA_TOP, 0); else if (ci_eq(v, "middle") || ci_eq(v, "center")) hput(o, P_VALIGN, K_KW, VA_BMIDDLE, 0); else if (ci_eq(v, "absmiddle")) hput(o, P_VALIGN, K_KW, VA_MIDDLE, 0);
            else if (ci_eq(v, "absbottom")) hput(o, P_VALIGN, K_KW, VA_BOTTOM, 0); else if (ci_eq(v, "bottom")) hput(o, P_VALIGN, K_KW, VA_BASELINE, 0); else if (ci_eq(v, "texttop")) hput(o, P_VALIGN, K_KW, VA_TEXT_TOP, 0);
        }
        break; }
    case T_hr:
        if ((v = AT(width))) h_dim(o, P_WIDTH, v);
        if ((v = AT(size))) { int32_t a = atoi(v); if (a <= 1) hput(o, P_BORDER_BOTTOM_WIDTH, K_LEN, 0, UN_PX); else hput(o, P_HEIGHT, K_LEN, (int32_t)PX(a - 2), UN_PX); }
        if ((v = AT(align))) { if (ci_eq(v, "left")) { hput(o, P_MARGIN_LEFT, K_LEN, 0, UN_PX); hput(o, P_MARGIN_RIGHT, K_AUTO, 0, 0); } else if (ci_eq(v, "right")) { hput(o, P_MARGIN_LEFT, K_AUTO, 0, 0); hput(o, P_MARGIN_RIGHT, K_LEN, 0, UN_PX); } }
        if (AT(noshade)) { for (int i = 0; i < 4; i++) hput(o, P_BORDER_TOP_STYLE + i, K_KW, B_SOLID, 0); hput(o, P_BG_COLOR, K_COLOR, (int32_t)0xff808080u, 0); }
        if ((v = AT(color))) { uint32_t c; if (cs_legacy_color(v, &c)) { hput(o, P_BG_COLOR, K_COLOR, (int32_t)c, 0); for (int i = 0; i < 4; i++) { hput(o, P_BORDER_TOP_COLOR + i, K_COLOR, (int32_t)c, 0); hput(o, P_BORDER_TOP_STYLE + i, K_KW, B_SOLID, 0); } } }
        break;
    case T_div: case T_p: case T_h1: case T_h2: case T_h3: case T_h4: case T_h5: case T_h6: case T_caption: case T_legend:
        if ((v = AT(align))) h_align_block(o, v);
        break;
    case T_br: if ((v = AT(clear))) { if (ci_eq(v, "left")) hput(o, P_CLEAR, K_KW, CL_LEFT, 0); else if (ci_eq(v, "right")) hput(o, P_CLEAR, K_KW, CL_RIGHT, 0); else if (ci_eq(v, "all") || ci_eq(v, "both")) hput(o, P_CLEAR, K_KW, CL_BOTH, 0); } break;
    case T_ul: case T_ol: case T_li: case T_dir: case T_menu:
        if ((v = AT(type))) {
            int t = -1;
            if (!strcmp(v, "1")) t = LS_DECIMAL; else if (!strcmp(v, "a")) t = LS_LOWER_LATIN; else if (!strcmp(v, "A")) t = LS_UPPER_LATIN; else if (!strcmp(v, "i")) t = LS_LOWER_ROMAN; else if (!strcmp(v, "I")) t = LS_UPPER_ROMAN;
            else if (ci_eq(v, "disc")) t = LS_DISC; else if (ci_eq(v, "circle")) t = LS_CIRCLE; else if (ci_eq(v, "square")) t = LS_SQUARE;
            if (t >= 0) hput(o, P_LIST_TYPE, K_KW, t, 0);
        }
        break;
    case T_marquee: case T_div + 1000: break;
    default: { const char *nm = dom_node_name(d, el); if (nm && (!strcmp(nm, "video"))) goto tag_dims; break; }
    }
    if (tag == T_div || tag == T_p || tag == T_center || tag == T_blockquote) {}
#undef AT
}

static uint32_t gather(cs_set *s, dom_document *d, uint32_t el, int pseudo, vec *cand) {
    uint32_t tag = dom_node_atom(d, el);
    bucket_collect(&s->b_tag, tag, cand);
    for (uint32_t i = 0; i < s->b_all.len; i++) { uint32_t *p = vec_push(cand, 4); if (p) *p = ((uint32_t *)s->b_all.data)[i]; }
    const char *id = dom_attr_a(d, el, dom_a_atom[A_id]); if (id && *id) bucket_collect(&s->b_id, hash_ci(id, (uint32_t)strlen(id), s->quirks), cand);
    const char *cl = dom_attr_a(d, el, dom_a_atom[A_class]);
    if (cl) { const char *p = cl; while (*p) { while (isspace((unsigned char)*p)) p++; const char *e = p; while (*e && !isspace((unsigned char)*e)) e++; if (e > p) bucket_collect(&s->b_cls, hash_ci(p, (uint32_t)(e - p), s->quirks), cand); p = e; } }
    (void)pseudo; return cand->len;
}
uint32_t cs_compute(cs_set *s, dom_document *d, uint32_t el, uint32_t parent_style, int pseudo, int js_enabled) {
    if (!s->bound) cs_bind(s, d);
    uint32_t tag = dom_node_atom(d, el);
    if (pseudo == PE_BEFORE || pseudo == PE_AFTER) {
        if (!s->pe_rules.len) return 0;
        s->pecand.len = 0; gather(s, d, el, pseudo, &s->pecand);
        int any = 0; for (uint32_t i = 0; i < s->pecand.len && !any; i++) { const crule *r = vec_at(&s->rules, sizeof(crule), ((uint32_t *)s->pecand.data)[i]); any = r->pseudo == pseudo && r->media_ok && match_from(s, d, r, (int)r->ncomp - 1, el); }
        if (!any) return 0;
    }
    vec cand; vec_init(&cand, MEM_STYLE); vec ents; vec_init(&ents, MEM_STYLE); vec hv; vec_init(&hv, MEM_STYLE); vec iv; vec_init(&iv, MEM_STYLE);
    gather(s, d, el, pseudo, &cand);
    int matched = 0;
    uint32_t tscope = d->shadows.len ? dom_tree_scope(d, el) : 0, host_root = d->shadows.len ? dom_shadow_root(d, el, 0) : 0, slot_root = d->shadows.len ? dom_shadow_root(d, dom_parent(d, el), 0) : 0;
    uint32_t tscope_c = cs_canon_scope(s, tscope), host_c = cs_canon_scope(s, host_root), slot_c = cs_canon_scope(s, slot_root);
    for (uint32_t i = 0; i < cand.len; i++) {
        uint32_t ri = ((uint32_t *)cand.data)[i]; const crule *r = vec_at(&s->rules, sizeof(crule), ri);
        if (r->pseudo != pseudo || !r->media_ok || (s->anc_on && !anc_ok(s, r))) continue;
        if (r->origin != ORIGIN_UA && (r->hostkind == 1 ? !r->scope || r->scope != host_c : r->hostkind == 2 ? !r->scope || r->scope != slot_c : r->scope != tscope_c)) continue;
        s->match_scope = r->origin == ORIGIN_UA ? 0 : r->hostkind == 1 ? host_root : r->hostkind == 2 ? slot_root : tscope;
        if (!match_from(s, d, r, (int)r->ncomp - 1, el)) continue;
        matched++;
        for (uint32_t k = 0; k < r->ndecl; k++) {
            const cdecl_t *dc = vec_at(&s->decls, sizeof(cdecl_t), r->decl + k); entry *e = vec_push(&ents, sizeof(entry)); if (!e) continue;
            int tier = dc->important ? (r->origin == ORIGIN_AUTHOR ? 5 : 4) : (r->origin == ORIGIN_UA ? 0 : 2);
            uint32_t lay = r->layer ? r->layer : 255; if (dc->important) lay = 256 - lay;
            if (r->hostkind) lay = dc->important ? 255 : 0;
            e->d = dc; e->key = ((uint64_t)tier << 56) | ((uint64_t)lay << 48) | ((uint64_t)(r->spec & 0xffffff) << 24) | (r->order & 0xffffff);
        }
    }
    if (pseudo == PE_NONE) {
        hints(s, d, el, tag, &hv);
        for (uint32_t k = 0; k < hv.len; k++) { entry *e = vec_push(&ents, sizeof(entry)); if (e) { e->d = (cdecl_t *)hv.data + k; e->key = ((uint64_t)1 << 56) | k; } }
        const char *st = dom_attr_a(d, el, dom_a_atom[A_style]);
        if (st && *st) {
            cs_parse_declarations(s, st, (uint32_t)strlen(st), &iv);
            for (uint32_t k = 0; k < iv.len; k++) { cdecl_t *dc = (cdecl_t *)iv.data + k; entry *e = vec_push(&ents, sizeof(entry)); if (e) { e->d = dc; e->key = ((uint64_t)(dc->important ? 6 : 3) << 56) | k; } }
        }
    } else if (!matched) { vec_free(&cand, 4); vec_free(&ents, sizeof(entry)); vec_free(&hv, sizeof(cdecl_t)); vec_free(&iv, sizeof(cdecl_t)); return 0; }
    if (ents.len > 1) qsort(ents.data, ents.len, sizeof(entry), cmp_entry);
    const cdecl_t *sp[P__LONGHANDS]; memset(sp, 0, sizeof sp);
    int ua_mt = 0, ua_mb = 0;
    cstyle c; initial_style(&c);
    const cstyle *parent = cs_style(s, parent_style);
    if (parent) inherit_into(&c, parent);
    g_set = s;
    vec pairs; vec_init(&pairs, MEM_STYLE); vec late; vec_init(&late, MEM_STYLE); int pending = 0;
    for (uint32_t k = 0; k < ents.len; k++) { const cdecl_t *dc = ((entry *)ents.data)[k].d; if (dc->prop == P_X_PENDING) pending = 1; else if (dc->prop == P_X_CUSTOM) { uint32_t *p = vec_push(&pairs, 8); if (p) { p[0] = (uint32_t)dc->a; p[1] = (uint32_t)dc->b; } } }
    if (pairs.len) c.vars = cs_var_layer(s, c.vars, (const uint32_t *)pairs.data, pairs.len);
    vec_free(&pairs, 8);
    if (pending) {
        vec span; vec_init(&span, MEM_STYLE);
        for (uint32_t k = 0; k < ents.len; k++) {
            const cdecl_t *dc = ((entry *)ents.data)[k].d; uint32_t *sn = vec_push(&span, 8); if (!sn) break; sn[0] = late.len; sn[1] = 0;
            if (dc->prop != P_X_PENDING) continue;
            strbuf text; strbuf_init(&text, MEM_STYLE); strbuf_append_cstr(&text, cs_extra(s, (uint32_t)dc->a)); strbuf_append(&text, ":", 1);
            if (cs_var_subst(s, c.vars, cs_extra(s, (uint32_t)dc->b), &text)) {
                uint32_t x = cs_map_get(&s->expmap, text.data, text.len);
                if (!x) {
                    vec out; vec_init(&out, MEM_STYLE); cs_parse_declarations(s, strbuf_cstr(&text), text.len, &out);
                    uint32_t *r = vec_push(&s->exps, 8); if (r) { r[0] = s->xdecls.len; r[1] = 0; for (uint32_t i = 0; i < out.len; i++) { const cdecl_t *od = vec_at(&out, sizeof(cdecl_t), i); if (od->prop >= P__LONGHANDS) continue; cdecl_t *nd = vec_push(&s->xdecls, sizeof(cdecl_t)); if (nd) { *nd = *od; r[1]++; } } x = s->exps.len; cs_map_put(&s->expmap, text.data, text.len, x); }
                    vec_free(&out, sizeof(cdecl_t));
                }
                if (x) { const uint32_t *r = vec_at(&s->exps, 8, x - 1); for (uint32_t i = 0; i < r[1]; i++) { cdecl_t *nd = vec_push(&late, sizeof(cdecl_t)); if (nd) { *nd = *(const cdecl_t *)vec_at(&s->xdecls, sizeof(cdecl_t), r[0] + i); sn = vec_at(&span, 8, k); sn[1]++; } } }
            }
            strbuf_free(&text);
        }
        for (uint32_t k = 0; k < span.len; k++) {
            const entry *en = &((entry *)ents.data)[k]; const uint32_t *sn = vec_at(&span, 8, k);
            if (sn[1]) for (uint32_t i = 0; i < sn[1]; i++) { const cdecl_t *dc = (const cdecl_t *)late.data + sn[0] + i; sp[dc->prop] = dc; if (dc->prop == P_MARGIN_TOP) ua_mt = (en->key >> 56) == 0; if (dc->prop == P_MARGIN_BOTTOM) ua_mb = (en->key >> 56) == 0; }
            else if (en->d) { const cdecl_t *dc = en->d; if (dc->prop < P__LONGHANDS) sp[dc->prop] = dc; if (dc->prop == P_MARGIN_TOP) ua_mt = (en->key >> 56) == 0; if (dc->prop == P_MARGIN_BOTTOM) ua_mb = (en->key >> 56) == 0; }
        }
        vec_free(&span, 8);
    } else for (uint32_t k = 0; k < ents.len; k++) { const entry *en = &((entry *)ents.data)[k]; const cdecl_t *dc = en->d; if (dc->prop < P__LONGHANDS) sp[dc->prop] = dc; if (dc->prop == P_MARGIN_TOP) ua_mt = (en->key >> 56) == 0; if (dc->prop == P_MARGIN_BOTTOM) ua_mb = (en->key >> 56) == 0; }
    if (s->frames.len && sp[P_ANIM_NAME] && sp[P_ANIM_NAME]->kind == K_URL && sp[P_ANIM_FILL] && sp[P_ANIM_FILL]->a) {
        const char *names = cs_extra(s, (uint32_t)sp[P_ANIM_NAME]->a);
        while (*names) {
            size_t n = strcspn(names, " ");
            for (uint32_t i = s->frames.len; n && i-- > 0;) {
                const uint32_t *f = vec_at(&s->frames, 12, i); const char *nm = cs_extra(s, f[0]);
                if (strlen(nm) != n || memcmp(nm, names, n)) continue;
                for (uint32_t k = 0; k < f[2]; k++) { const cdecl_t *dc = vec_at(&s->decls, sizeof(cdecl_t), f[1] + k); if (dc->prop < P__LONGHANDS && (!sp[dc->prop] || !sp[dc->prop]->important)) sp[dc->prop] = dc; }
                break;
            }
            names += n; while (*names == ' ') names++;
        }
    }
    apply_all(s, &c, parent, sp);
    vec_free(&late, sizeof(cdecl_t));
    if (el) {
        uint32_t t = dom_node_atom(d, el); const char *nm = dom_node_name(d, el);
        if (t == T_hr || t == T_form || (nm && !strcmp(nm, "figure"))) ua_mt = ua_mb = 0;
        if (t != T_p && t != T_pre && t != T_listing && t != T_xmp) ua_mb = 0;
    }
    c._pad[0] = (uint8_t)((ua_mt ? 1 : 0) | (ua_mb ? 2 : 0));
    if (pseudo == PE_BEFORE || pseudo == PE_AFTER) {
        if (!c.content || c.content == 0xffffffffu) { vec_free(&cand, 4); vec_free(&ents, sizeof(entry)); vec_free(&hv, sizeof(cdecl_t)); vec_free(&iv, sizeof(cdecl_t)); return 0; }
        if (!sp[P_DISPLAY]) c.display = D_INLINE;
    }
    if (pseudo == PE_FIRST_LINE || pseudo == PE_FIRST_LETTER) { if (!sp[P_DISPLAY]) c.display = D_INLINE; }
    if (pseudo == PE_NONE) c.content = 0;
    if (js_enabled && tag == T_noscript) c.display = D_NONE;
    int is_item = 0; if (parent && el && pseudo == PE_NONE) { int pd = parent->display; if (pd == D_CONTENTS) { uint32_t a = par_el(d, el); const cstyle *ac = 0; while (a && (ac = cs_style(s, cs_node_style(s, a))) && ac->display == D_CONTENTS) a = par_el(d, a); if (ac) pd = ac->display; } is_item = pd == D_FLEX || pd == D_INLINE_FLEX || pd == D_GRID || pd == D_INLINE_GRID; }
    else if (parent && (pseudo == PE_BEFORE || pseudo == PE_AFTER)) is_item = parent->display == D_FLEX || parent->display == D_INLINE_FLEX || parent->display == D_GRID || parent->display == D_INLINE_GRID;
    if (is_item && c.position != POS_ABSOLUTE && c.position != POS_FIXED) { c.floatp = FL_NONE; fixup(&c, 1); } else fixup(&c, parent_style == 0 || (dom_node_atom(d, el) == T_html));
    vec_free(&cand, 4); vec_free(&ents, sizeof(entry)); vec_free(&hv, sizeof(cdecl_t)); vec_free(&iv, sizeof(cdecl_t));
    return intern_style(s, &c);
}

uint32_t cs_first_line_merge(cs_set *s, uint32_t child, uint32_t block, uint32_t fl) {
    const cstyle *cp = cs_style(s, child), *bp = cs_style(s, block), *fp = cs_style(s, fl); if (!cp || !bp || !fp) return child;
    cstyle c = *cp;
#define M(f) if (!memcmp(&c.f, &bp->f, sizeof c.f)) memcpy(&c.f, &fp->f, sizeof c.f)
    M(color); M(font_size); M(font_family); M(web_face); M(font_weight); M(font_style); M(font_small_caps); M(text_transform); M(letter_spacing); M(word_spacing); M(line_height); M(line_height_num); M(text_decoration);
#undef M
    if (!(c.bg_color >> 24)) { c.bg_color = fp->bg_color; }
    return intern_style(s, &c);
}
typedef struct { uint32_t node, style; uint64_t anc[4]; } walk_item;
static int style_walk(cs_set *s, dom_document *d, uint32_t doc, uint32_t only, uint32_t root, int js_enabled) {
    vec stack; vec_init(&stack, MEM_STYLE);
    walk_item w = { 0, root, { 0 } };
    for (uint32_t e = par_el(d, doc) || only ? doc : 0; e; e = par_el(d, e)) anc_add_element(d, e, w.anc);
    dom_flat it;
    for (uint32_t c = only ? only : dom_flat_first(d, doc, &it); c; c = only ? 0 : dom_flat_next(d, &it)) {
        walk_item *e = vec_push(&stack, sizeof w); if (!e) break; w.node = c; *e = w;
    }
    if (!only) dom_flat_end(&it);
    int filter = !d->shadows.len;
    while (stack.len) {
        w = *(walk_item *)vec_at(&stack, sizeof w, stack.len - 1); stack.len--;
        uint32_t node = w.node, kind = dom_node_kind(d, node);
        if (kind == DOM_ELEMENT) {
            memcpy(s->anc, w.anc, sizeof s->anc); s->anc_on = filter;
            uint32_t st = cs_compute(s, d, node, w.style, PE_NONE, js_enabled); s->anc_on = 0; if (!st) continue;
            cs_set_node_style(s, node, st);
            w.style = st; anc_add_element(d, node, w.anc);
            for (uint32_t k = dom_flat_first(d, node, &it); k; k = dom_flat_next(d, &it)) { walk_item *e = vec_push(&stack, sizeof w); if (!e) break; w.node = k; *e = w; }
            dom_flat_end(&it);
        } else if (kind == DOM_TEXT) cs_set_node_style(s, node, w.style);
    }
    vec_free(&stack, sizeof w);
    return 1;
}
int cs_style_subtree(cs_set *s, dom_document *d, uint32_t doc, int js_enabled) {
    cs_bind(s, d);
    uint32_t root = cs_root_style(s); if (!root) return 0;
    cs_set_node_style(s, doc, root);
    return style_walk(s, d, doc, 0, root, js_enabled);
}
int cs_has_sibling_rules(cs_set *s) {
    if (s->sib_n != s->comps.len + 1) {
        s->sib_has = 0;
        for (uint32_t i = 0; i < s->comps.len; i++) { uint8_t c = ((const scomp *)vec_at(&s->comps, sizeof(scomp), i))->comb; if (c == '+' || c == '~') { s->sib_has = 1; break; } }
        s->sib_n = s->comps.len + 1;
    }
    return s->sib_has;
}
int cs_restyle_element(cs_set *s, dom_document *d, uint32_t node, int js_enabled) {
    if (d->shadows.len || dom_node_kind(d, node) != DOM_ELEMENT) return 0;
    for (uint32_t i = 0; i < s->attrs.len; i++) if (!strcasecmp(cx(s, ((const sattr *)vec_at(&s->attrs, sizeof(sattr), i))->name), "style")) return 0;
    for (uint32_t i = 0; i < s->pseudos.len; i++) if (((const spseudo *)vec_at(&s->pseudos, sizeof(spseudo), i))->kind == SP_HAS) return 0;
    uint32_t parent = par_el(d, node), ps = parent ? cs_node_style(s, parent) : 0; if (!ps) return 0;
    cs_bind(s, d);
    return style_walk(s, d, parent, node, ps, js_enabled);
}
int cs_style_document(cs_set *s, dom_document *d, int js_enabled) { return cs_style_subtree(s, d, dom_document_node(d), js_enabled); }

static const char ua_css[] =
"html,address,blockquote,body,dd,div,dl,dt,fieldset,form,frame,frameset,h1,h2,h3,h4,h5,h6,noframes,ol,p,ul,center,dir,hr,menu,pre,listing,xmp,plaintext,legend{display:block}\n"
"li{display:list-item}\n"
"slot{display:contents}\n"
"head,script,style,title,link,meta,base,basefont,area,param,bgsound,noframes,template,dialog,[hidden],[popover]:not([popover-open]),details:not([open])>:not(summary){display:none}\n"
"dialog[open],dialog[popover-open]{display:block;position:absolute;left:20%;width:60%;margin:1em 0;padding:1em;border:2px solid;background:white;color:black;z-index:1000}dialog[data-modal]{position:fixed;top:15%;margin:0;box-shadow:0 0 0 2000px rgba(0,0,0,.4)}\n"
"mark{background:#ff0;color:#000}rt{font-size:60%;vertical-align:super}rp{display:none}summary::before{content:\"+ \"}details[open]>summary::before{content:\"- \"}\n"
"article,aside,details,dialog[open],dialog[popover-open],figcaption,figure,footer,header,hgroup,main,nav,search,section,summary{display:block}figure{margin:1em 40px}\n"
"table{display:table}tr{display:table-row}thead{display:table-header-group}tbody{display:table-row-group}tfoot{display:table-footer-group}\n"
"col{display:table-column}colgroup{display:table-column-group}td,th{display:table-cell}caption{display:table-caption}\n"
"input,select,textarea,button,marquee{display:inline-block}\n"
"html{color:black}svg{overflow:hidden}svg:not([width]):not([height]):not([viewBox]):empty{width:0;height:0}\n"
"body{margin:8px}\n"
"h1{font-size:2em;font-weight:bold;margin:.67em 0}h2{font-size:1.5em;font-weight:bold;margin:.83em 0}h3{font-size:1.17em;font-weight:bold;margin:1em 0}\n"
"h4{font-size:1em;font-weight:bold;margin:1.33em 0}h5{font-size:.83em;font-weight:bold;margin:1.67em 0}h6{font-size:.67em;font-weight:bold;margin:2.33em 0}\n"
"p,dl{margin:1em 0}ul,ol,dir,menu{margin:1em 0;padding-left:40px}blockquote{margin:1em 40px}\n"
"dd{margin-left:40px}\n"
"ul{list-style-type:disc}ol{list-style-type:decimal}ul ul,ol ul,dir ul,menu ul{list-style-type:circle}ul ul ul,ol ul ul,ul ol ul,ol ol ul{list-style-type:square}\n"
"ul ul,ul ol,ol ul,ol ol,dir ul,dir ol,menu ul,menu ol{margin-top:0;margin-bottom:0}\n"
"pre,listing,xmp,plaintext,tt,code,kbd,samp,textarea{font-family:monospace}\n"
"pre,listing,xmp,plaintext{white-space:pre;margin:1em 0}\n"
"b,strong,th{font-weight:bold}i,em,cite,var,dfn,address{font-style:italic}\n"
"u,ins{text-decoration:underline}s,strike,del{text-decoration:line-through}blink{text-decoration:blink}\n"
"big{font-size:larger}small,sub,sup{font-size:smaller}sub{vertical-align:sub}sup{vertical-align:super}\n"
"center{text-align:-webkit-center}nobr{white-space:nowrap}\n"
"a:link{color:#0000ee;text-decoration:underline}a:visited{color:#551a8b;text-decoration:underline}a:active{color:#ff0000}\n"
"hr{border:1px inset;margin:.5em auto;color:gray}\n"
"fieldset{margin:0 2px;padding:.35em .75em .625em;border:2px groove}legend{padding:0 2px}\n"
"table{border-spacing:2px;border-collapse:separate;text-indent:0}\n"
"th{text-align:center}td,th{padding:1px;vertical-align:inherit}tr,thead,tbody,tfoot{vertical-align:middle}caption{text-align:center}\n"
"td,th{text-align:inherit}th{text-align:center}\n"
"img{border:0}\n"
"q:before{content:open-quote}q:after{content:close-quote}q{quotes:'\"' '\"' \"'\" \"'\"}\n"
"input,select,textarea,button{font-size:13.3333px;font-family:Arial,sans-serif;font-weight:normal;font-style:normal;text-indent:0;letter-spacing:normal;word-spacing:normal;text-transform:none;text-align:left;margin:0;color:black}\n"
"textarea{font-family:\"Courier New\",monospace;white-space:pre-wrap;border:1px solid #767676;padding:2px;background:white}\n"
"input{padding:1px 2px;border:2px inset #767676;background:white}\n"
"input[type=button],input[type=submit],input[type=reset],button{padding:1px 6px;border:2px outset #767676;background:#efefef;text-align:center}\n"
"input[type=checkbox],input[type=radio]{margin:3px 3px 3px 4px;padding:0;border:0;background:transparent}\n"
"input[type=radio]{margin:3px 3px 0 5px}\n"
"input[type=image]{padding:0;border:0;background:transparent}\n"
"input[type=range]{margin:2px;padding:0;border:0;background:transparent}\n"
"input[type=color]{padding:0;border:0;background:transparent}\n"
"select{border:1px solid #767676;padding:1px 0;background:white}\n"
"input,select,button,textarea{vertical-align:baseline}\n"
"marquee{overflow:hidden;width:-1px}\n"
"iframe{border:2px inset}\n"
"abbr[title],acronym[title]{border-bottom:1px dotted}\n";
static const char ua_quirks_css[] =
"table{font-size:medium;font-weight:normal;font-style:normal;white-space:normal;text-align:left;color:black}\n"
"html,body{height:auto}\n"
"form{margin-bottom:1em}\n";
int cs_ua_sheet(cs_set *s, int quirks) {
    int ok = cs_parse(s, ua_css, (uint32_t)sizeof ua_css - 1, ORIGIN_UA, MEDIA_SCREEN, 0, 0, 0);
    if (quirks) ok = ok && cs_parse(s, ua_quirks_css, (uint32_t)sizeof ua_quirks_css - 1, ORIGIN_UA, MEDIA_SCREEN, 0, 0, 0);
    s->quirks_ua = quirks; return ok;
}

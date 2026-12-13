#include "tree.h"
#include <ctype.h>
#include <string.h>
#include <strings.h>

typedef struct { uint32_t node, tag, ns; } oe;
enum { M_INITIAL, M_BEFORE_HTML, M_BEFORE_HEAD, M_IN_HEAD, M_IN_HEAD_NOSCRIPT, M_AFTER_HEAD, M_BODY, M_TEXT, M_TABLE, M_CAPTION, M_COLGROUP,
       M_TBODY, M_ROW, M_CELL, M_TEMPLATE, M_AFTER_BODY, M_FRAMESET, M_AFTER_FRAMESET, M_AFTER_AFTER_BODY, M_AFTER_AFTER_FRAMESET };
typedef struct {
    dom_document *d; html_tokenizer *t;
    vec st, afl, tmodes;
    uint32_t head, form, root;
    int mode, orig_mode, frameset_ok, skip_nl, err, fragment, scripting, foster, stopped;
    oe ctx;
    uint32_t closed_script;
} B;

static oe *st_at(B *b, uint32_t i) { return vec_at(&b->st, sizeof(oe), i); }
static oe *af_at(B *b, uint32_t i) { return vec_at(&b->afl, sizeof(oe), i); }
static oe cur(B *b) { oe z = { 0, 0, 0 }; return b->st.len ? *st_at(b, b->st.len - 1) : z; }
static oe adjusted(B *b) { return b->fragment && b->st.len == 1 ? b->ctx : cur(b); }
static int is(oe e, uint32_t tag) { return e.tag == tag && !e.ns; }
static int cur_is(B *b, uint32_t tag) { return is(cur(b), tag); }
static void push(B *b, uint32_t node, uint32_t tag, uint32_t ns) { oe *e = vec_push(&b->st, sizeof(oe)); if (!e) { b->err = 1; return; } e->node = node; e->tag = tag; e->ns = ns; }
static void pop(B *b) { if (b->st.len) b->st.len--; }
static void mvz(void *d, const void *s, size_t n) { if (n) memmove(d, s, n); }
static void st_remove(B *b, uint32_t i) { mvz(st_at(b, i), st_at(b, i + 1), (b->st.len - i - 1) * sizeof(oe)); b->st.len--; }
static void st_insert(B *b, uint32_t i, oe e) {
    if (!vec_push(&b->st, sizeof(oe))) { b->err = 1; return; }
    mvz(st_at(b, i + 1), st_at(b, i), (b->st.len - 1 - i) * sizeof(oe)); *st_at(b, i) = e;
}
static int st_index(B *b, uint32_t node) { for (uint32_t i = b->st.len; i-- > 0;) if (st_at(b, i)->node == node) return (int)i; return -1; }
static int has_template(B *b) { for (uint32_t i = 0; i < b->st.len; i++) if (is(*st_at(b, i), T_template)) return 1; return 0; }
static void pop_until(B *b, uint32_t tag) { while (b->st.len) { oe e = cur(b); pop(b); if (is(e, tag)) break; } }

static int in_list(uint32_t tag, const uint16_t *l) { for (; *l; l++) if (*l == tag) return 1; return 0; }
#define L(name, ...) static const uint16_t name[] = { __VA_ARGS__, 0 }
L(l_special, T_address, T_applet, T_area, T_article, T_aside, T_base, T_basefont, T_bgsound, T_blockquote, T_body, T_br, T_button, T_caption, T_center, T_col,
  T_colgroup, T_dd, T_details, T_dir, T_div, T_dl, T_dt, T_embed, T_fieldset, T_figcaption, T_figure, T_footer, T_form, T_frame, T_frameset, T_h1, T_h2,
  T_h3, T_h4, T_h5, T_h6, T_head, T_header, T_hgroup, T_hr, T_html, T_iframe, T_img, T_input, T_keygen, T_li, T_link, T_listing, T_main, T_marquee,
  T_menu, T_meta, T_nav, T_noembed, T_noframes, T_noscript, T_object, T_ol, T_p, T_param, T_plaintext, T_pre, T_script, T_search, T_section, T_select,
  T_source, T_style, T_summary_el, T_table, T_tbody, T_td, T_template, T_textarea, T_tfoot, T_th, T_thead, T_title, T_tr, T_track, T_ul, T_wbr, T_xmp);
L(l_mtext, T_mi, T_mo, T_mn, T_ms, T_mtext);
L(l_svg_ip, T_foreignObject, T_desc, T_title);
L(l_scope, T_applet, T_caption, T_html, T_table, T_td, T_th, T_marquee, T_object, T_template, T_select);
L(l_implied, T_dd, T_dt, T_li, T_optgroup, T_option, T_p, T_rb, T_rp, T_rt, T_rtc);
L(l_thorough, T_dd, T_dt, T_li, T_optgroup, T_option, T_p, T_rb, T_rp, T_rt, T_rtc, T_caption, T_colgroup, T_tbody, T_td, T_tfoot, T_th, T_thead, T_tr);
L(l_headings, T_h1, T_h2, T_h3, T_h4, T_h5, T_h6);
L(l_format, T_a, T_b, T_big, T_code, T_em, T_font, T_i, T_nobr, T_s, T_small, T_strike, T_strong, T_tt, T_u);
static int special(oe e) {
    if (e.ns == DOM_NS_MATHML) return in_list(e.tag, l_mtext) || e.tag == T_annotation_xml;
    if (e.ns == DOM_NS_SVG) return in_list(e.tag, l_svg_ip);
    return in_list(e.tag, l_special);
}
enum { SC_DEFAULT, SC_LISTITEM, SC_BUTTON, SC_TABLE };
static int scope_stop(oe e, int kind) {
    if (kind == SC_TABLE) return is(e, T_html) || is(e, T_table) || is(e, T_template);
    if (e.ns == DOM_NS_MATHML) return in_list(e.tag, l_mtext) || e.tag == T_annotation_xml;
    if (e.ns == DOM_NS_SVG) return in_list(e.tag, l_svg_ip);
    if (in_list(e.tag, l_scope)) return 1;
    if (kind == SC_BUTTON && e.tag == T_button) return 1;
    return kind == SC_LISTITEM && (e.tag == T_ol || e.tag == T_ul);
}
static int in_scope(B *b, uint32_t tag, int kind) {
    for (uint32_t i = b->st.len; i-- > 0;) { oe e = *st_at(b, i); if (is(e, tag)) return 1; if (scope_stop(e, kind)) return 0; }
    return 0;
}
static int node_in_scope(B *b, uint32_t node) {
    for (uint32_t i = b->st.len; i-- > 0;) { oe e = *st_at(b, i); if (e.node == node) return 1; if (scope_stop(e, SC_DEFAULT)) return 0; }
    return 0;
}
static int heading_in_scope(B *b) {
    for (uint32_t i = b->st.len; i-- > 0;) { oe e = *st_at(b, i); if (!e.ns && in_list(e.tag, l_headings)) return 1; if (scope_stop(e, SC_DEFAULT)) return 0; }
    return 0;
}
static void implied(B *b, uint32_t except) { while (b->st.len) { oe e = cur(b); if (e.ns || e.tag == except || !in_list(e.tag, l_implied)) break; pop(b); } }
static void implied_thorough(B *b) { while (b->st.len) { oe e = cur(b); if (e.ns || !in_list(e.tag, l_thorough)) break; pop(b); } }
static void close_p(B *b) { implied(b, T_p); pop_until(b, T_p); }
static void close_p_if(B *b) { if (in_scope(b, T_p, SC_BUTTON)) close_p(b); }

static uint32_t atom_of(B *b, const strbuf *name) { return atom_intern(&b->d->names, name->data ? (const char *)name->data : "", name->len); }
static const char *tok_attr(html_token *tok, const char *name) {
    for (uint32_t i = 0; i < tok->attrs.len; i++) { html_attr *a = vec_at(&tok->attrs, sizeof(html_attr), i); if (!strcmp(strbuf_cstr(&a->name), name)) return strbuf_cstr(&a->value); }
    return 0;
}
static void merge_attrs(B *b, uint32_t el, html_token *tok) {
    for (uint32_t i = 0; i < tok->attrs.len; i++) {
        html_attr *a = vec_at(&tok->attrs, sizeof(html_attr), i);
        if (!dom_get_attribute(b->d, el, strbuf_cstr(&a->name))) dom_set_attribute(b->d, el, strbuf_cstr(&a->name), strbuf_cstr(&a->value));
    }
}
static const char *const svg_tags[] = { "altGlyph", "altGlyphDef", "altGlyphItem", "animateColor", "animateMotion", "animateTransform", "clipPath", "feBlend",
    "feColorMatrix", "feComponentTransfer", "feComposite", "feConvolveMatrix", "feDiffuseLighting", "feDisplacementMap", "feDistantLight", "feDropShadow",
    "feFlood", "feFuncA", "feFuncB", "feFuncG", "feFuncR", "feGaussianBlur", "feImage", "feMerge", "feMergeNode", "feMorphology", "feOffset",
    "fePointLight", "feSpecularLighting", "feSpotLight", "feTile", "feTurbulence", "foreignObject", "glyphRef", "linearGradient", "radialGradient",
    "textPath", 0 };
static const char *const svg_attrs[] = { "attributeName", "attributeType", "baseFrequency", "baseProfile", "calcMode", "clipPathUnits", "diffuseConstant",
    "edgeMode", "filterUnits", "glyphRef", "gradientTransform", "gradientUnits", "kernelMatrix", "kernelUnitLength", "keyPoints", "keySplines", "keyTimes",
    "lengthAdjust", "limitingConeAngle", "markerHeight", "markerUnits", "markerWidth", "maskContentUnits", "maskUnits", "numOctaves", "pathLength",
    "patternContentUnits", "patternTransform", "patternUnits", "pointsAtX", "pointsAtY", "pointsAtZ", "preserveAlpha", "preserveAspectRatio",
    "primitiveUnits", "refX", "refY", "repeatCount", "repeatDur", "requiredExtensions", "requiredFeatures", "specularConstant", "specularExponent",
    "spreadMethod", "startOffset", "stdDeviation", "stitchTiles", "surfaceScale", "systemLanguage", "tableValues", "targetX", "targetY", "textLength",
    "viewBox", "viewTarget", "xChannelSelector", "yChannelSelector", "zoomAndPan", 0 };
static const char *fix_case(const char *const *l, const char *n) { for (; *l; l++) if (!strcasecmp(*l, n)) return *l; return n; }
static uint32_t create_for(B *b, html_token *tok, uint32_t ns) {
    const char *nm = strbuf_cstr(&tok->name);
    uint32_t el = dom_create_element_ns(b->d, ns == DOM_NS_SVG ? fix_case(svg_tags, nm) : nm, ns);
    if (!el) { b->err = 1; return 0; }
    for (uint32_t i = 0; i < tok->attrs.len; i++) {
        html_attr *a = vec_at(&tok->attrs, sizeof(html_attr), i);
        const char *an = strbuf_cstr(&a->name);
        if (ns == DOM_NS_SVG) an = fix_case(svg_attrs, an);
        else if (ns == DOM_NS_MATHML && !strcmp(an, "definitionurl")) an = "definitionURL";
        dom_set_attribute(b->d, el, an, strbuf_cstr(&a->value));
    }
    return el;
}
static uint32_t clone_el(B *b, oe src) {
    uint32_t n = dom_create_element_ns(b->d, dom_node_name(b->d, src.node), src.ns);
    const char *an, *av;
    for (uint32_t i = 0; n && dom_attr_at(b->d, src.node, i, &an, &av); i++) dom_set_attribute(b->d, n, an, av);
    if (!n) b->err = 1;
    return n;
}

typedef struct { uint32_t parent, before; } place;
static place where(B *b, const oe *override) {
    oe target = override ? *override : cur(b);
    place p = { target.node ? target.node : b->root, 0 };
    if (b->foster && !target.ns && (target.tag == T_table || target.tag == T_tbody || target.tag == T_tfoot || target.tag == T_thead || target.tag == T_tr)) {
        int tmpl = -1, table = -1;
        for (uint32_t i = b->st.len; i-- > 0;) {
            oe e = *st_at(b, i);
            if (tmpl < 0 && is(e, T_template)) tmpl = (int)i;
            if (table < 0 && is(e, T_table)) table = (int)i;
        }
        if (tmpl >= 0 && tmpl > table) { p.parent = st_at(b, (uint32_t)tmpl)->node; }
        else if (table < 0) p.parent = st_at(b, 0)->node;
        else {
            uint32_t tn = st_at(b, (uint32_t)table)->node, par = dom_parent(b->d, tn);
            if (par) { p.parent = par; p.before = tn; } else p.parent = st_at(b, (uint32_t)(table ? table - 1 : 0))->node;
        }
    }
    if (p.parent != b->root) {
        for (uint32_t i = b->st.len; i-- > 0;) {
            oe e = *st_at(b, i);
            if (e.node == p.parent) { if (is(e, T_template) && !p.before) p.parent = dom_template_content(b->d, e.node, 1); break; }
        }
    }
    return p;
}
static void put_at(B *b, place p, uint32_t node) {
    if (p.before && dom_parent(b->d, p.before) == p.parent) dom_insert_before(b->d, p.parent, node, p.before);
    else dom_append(b->d, p.parent, node);
}
static uint32_t insert_token(B *b, html_token *tok, uint32_t ns) {
    uint32_t el = create_for(b, tok, ns); if (!el) return 0;
    if (b->st.len >= 512) pop(b);
    put_at(b, where(b, 0), el);
    push(b, el, atom_of(b, &tok->name), ns);
    if (ns == DOM_NS_SVG) st_at(b, b->st.len - 1)->tag = atom_intern(&b->d->names, dom_node_name(b->d, el), (uint32_t)strlen(dom_node_name(b->d, el)));
    return el;
}
static uint32_t insert_html(B *b, html_token *tok) { return insert_token(b, tok, 0); }
static uint32_t insert_named(B *b, const char *name, uint32_t tag) {
    uint32_t el = dom_create_element(b->d, name); if (!el) { b->err = 1; return 0; }
    put_at(b, where(b, 0), el); push(b, el, tag, 0);
    return el;
}
static void append_comment(B *b, html_token *tok, uint32_t parent) {
    uint32_t c = dom_create_comment(b->d, strbuf_cstr(&tok->text)); if (!c) { b->err = 1; return; }
    if (parent) dom_append(b->d, parent, c); else put_at(b, where(b, 0), c);
}
static void insert_text(B *b, const char *s, uint32_t n) {
    strbuf z; strbuf_init(&z, MEM_PARSE);
    for (uint32_t i = 0, run = 0; i <= n; i++) {
        if (i < n && s[i]) continue;
        if (i > run) strbuf_append(&z, s + run, i - run);
        run = i + 1;
    }
    if (!z.len) { strbuf_free(&z); return; }
    place p = where(b, 0);
    if (p.parent == b->root && !b->fragment) { strbuf_free(&z); return; }
    uint32_t prev = p.before ? dom_prev_sibling(b->d, p.before) : dom_last_child(b->d, p.parent);
    if (prev && dom_node_kind(b->d, prev) == DOM_TEXT) {
        strbuf all; strbuf_init(&all, MEM_PARSE); strbuf_append_cstr(&all, dom_node_text(b->d, prev)); strbuf_append(&all, z.data, z.len);
        dom_set_text(b->d, prev, strbuf_cstr(&all)); strbuf_free(&all);
    } else {
        uint32_t t = dom_create_text(b->d, strbuf_cstr(&z));
        if (t) put_at(b, p, t); else b->err = 1;
    }
    strbuf_free(&z);
}

static void af_remove_at(B *b, uint32_t i) { mvz(af_at(b, i), af_at(b, i + 1), (b->afl.len - i - 1) * sizeof(oe)); b->afl.len--; }
static int af_index(B *b, uint32_t node) { for (uint32_t i = b->afl.len; i-- > 0;) if (af_at(b, i)->node == node) return (int)i; return -1; }
static void af_marker(B *b) { oe *e = vec_push(&b->afl, sizeof(oe)); if (!e) { b->err = 1; return; } memset(e, 0, sizeof *e); }
static void af_clear_to_marker(B *b) { while (b->afl.len) { uint32_t n = af_at(b, b->afl.len - 1)->node; b->afl.len--; if (!n) break; } }
static int same_element(B *b, uint32_t a, uint32_t c) {
    const char *an, *av; uint32_t i = 0, k = 0;
    for (; dom_attr_at(b->d, a, i, &an, &av); i++) { const char *o = dom_get_attribute(b->d, c, an); if (!o || strcmp(o, av)) return 0; }
    while (dom_attr_at(b->d, c, k, &an, &av)) k++;
    return i == k;
}
static void af_push(B *b) {
    oe e = cur(b); int same = 0;
    for (uint32_t i = b->afl.len; i-- > 0;) {
        oe o = *af_at(b, i); if (!o.node) break;
        if (o.tag == e.tag && o.ns == e.ns && same_element(b, o.node, e.node) && ++same == 3) { af_remove_at(b, i); break; }
    }
    oe *p = vec_push(&b->afl, sizeof(oe)); if (!p) { b->err = 1; return; } *p = e;
}
static void reconstruct(B *b) {
    if (!b->afl.len) return;
    oe last = *af_at(b, b->afl.len - 1);
    if (!last.node || st_index(b, last.node) >= 0) return;
    uint32_t i = b->afl.len - 1;
    while (i > 0) { oe p = *af_at(b, i - 1); if (!p.node || st_index(b, p.node) >= 0) break; i--; }
    for (; i < b->afl.len && !b->err; i++) {
        oe e = *af_at(b, i);
        uint32_t n = clone_el(b, e); if (!n) return;
        if (b->st.len >= 512) pop(b);
        put_at(b, where(b, 0), n); push(b, n, e.tag, e.ns); af_at(b, i)->node = n;
    }
}
static void any_end_tag(B *b, uint32_t tag) {
    for (uint32_t i = b->st.len; i-- > 0;) {
        oe e = *st_at(b, i);
        if (is(e, tag)) { implied(b, tag); while (b->st.len > i) pop(b); return; }
        if (special(e)) return;
    }
}
static void adoption(B *b, uint32_t tag) {
    oe c = cur(b);
    if (is(c, tag) && af_index(b, c.node) < 0) { pop(b); return; }
    for (int outer = 0; outer < 8 && !b->err; outer++) {
        int fi = -1;
        for (uint32_t i = b->afl.len; i-- > 0;) { oe e = *af_at(b, i); if (!e.node) break; if (is(e, tag)) { fi = (int)i; break; } }
        if (fi < 0) { any_end_tag(b, tag); return; }
        oe fe = *af_at(b, (uint32_t)fi);
        int si = st_index(b, fe.node);
        if (si < 0) { af_remove_at(b, (uint32_t)fi); return; }
        if (!node_in_scope(b, fe.node)) return;
        int fb = -1;
        for (uint32_t i = (uint32_t)si + 1; i < b->st.len; i++) if (special(*st_at(b, i))) { fb = (int)i; break; }
        if (fb < 0) { while (b->st.len > (uint32_t)si) pop(b); af_remove_at(b, (uint32_t)fi); return; }
        oe furthest = *st_at(b, (uint32_t)fb), ancestor = *st_at(b, (uint32_t)(si ? si - 1 : 0));
        uint32_t bookmark = (uint32_t)fi;
        oe last = furthest;
        int ni = fb;
        for (int inner = 1; ; inner++) {
            ni--;
            oe node = *st_at(b, (uint32_t)ni);
            if (node.node == fe.node) break;
            int ai = af_index(b, node.node);
            if (inner > 3 && ai >= 0) { af_remove_at(b, (uint32_t)ai); if ((uint32_t)ai < bookmark) bookmark--; ai = -1; }
            if (ai < 0) { st_remove(b, (uint32_t)ni); continue; }
            uint32_t n = clone_el(b, node); if (!n) return;
            node.node = n; af_at(b, (uint32_t)ai)->node = n; st_at(b, (uint32_t)ni)->node = n;
            if (last.node == furthest.node) bookmark = (uint32_t)ai + 1;
            dom_remove(b->d, last.node); dom_append(b->d, n, last.node);
            last = node;
        }
        dom_remove(b->d, last.node);
        put_at(b, where(b, &ancestor), last.node);
        uint32_t clone = clone_el(b, fe); if (!clone) return;
        for (uint32_t k; (k = dom_first_child(b->d, furthest.node));) { dom_remove(b->d, k); dom_append(b->d, clone, k); }
        dom_append(b->d, furthest.node, clone);
        int old = af_index(b, fe.node);
        if (old >= 0) { af_remove_at(b, (uint32_t)old); if ((uint32_t)old < bookmark) bookmark--; }
        if (vec_push(&b->afl, sizeof(oe))) {
            if (bookmark >= b->afl.len) bookmark = b->afl.len - 1;
            mvz(af_at(b, bookmark + 1), af_at(b, bookmark), (b->afl.len - 1 - bookmark) * sizeof(oe));
            oe ne = fe; ne.node = clone; *af_at(b, bookmark) = ne;
        }
        si = st_index(b, fe.node); if (si >= 0) st_remove(b, (uint32_t)si);
        fb = st_index(b, furthest.node);
        oe ce = fe; ce.node = clone; st_insert(b, (uint32_t)fb + 1, ce);
    }
}

static void reset_mode(B *b) {
    for (uint32_t i = b->st.len; i-- > 0;) {
        oe e = *st_at(b, i); int last = i == 0;
        if (last && b->fragment) e = b->ctx;
        uint32_t t = e.ns ? 0 : e.tag;
        if ((t == T_td || t == T_th) && !last) { b->mode = M_CELL; return; }
        if (t == T_tr) { b->mode = M_ROW; return; }
        if (t == T_tbody || t == T_thead || t == T_tfoot) { b->mode = M_TBODY; return; }
        if (t == T_caption) { b->mode = M_CAPTION; return; }
        if (t == T_colgroup) { b->mode = M_COLGROUP; return; }
        if (t == T_table) { b->mode = M_TABLE; return; }
        if (t == T_template) { b->mode = b->tmodes.len ? *(int *)vec_at(&b->tmodes, sizeof(int), b->tmodes.len - 1) : M_BODY; return; }
        if (t == T_head && !last) { b->mode = M_IN_HEAD; return; }
        if (t == T_body) { b->mode = M_BODY; return; }
        if (t == T_frameset) { b->mode = M_FRAMESET; return; }
        if (t == T_html) { b->mode = b->head ? M_AFTER_HEAD : M_BEFORE_HEAD; return; }
        if (last) { b->mode = M_BODY; return; }
    }
}
static void tmode_push(B *b, int m) { int *p = vec_push(&b->tmodes, sizeof(int)); if (p) *p = m; else b->err = 1; }
static void tmode_pop(B *b) { if (b->tmodes.len) b->tmodes.len--; }
static void raw_element(B *b, html_token *tok, html_state s) {
    insert_html(b, tok);
    html_tokenizer_set_raw(b->t, s, strbuf_cstr(&tok->name));
    b->orig_mode = b->mode; b->mode = M_TEXT;
}

static int is_wsc(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\f' || c == '\r'; }
static uint32_t ws_prefix(const html_token *t) { uint32_t i = 0; while (i < t->text.len && is_wsc(t->text.data[i])) i++; return i; }
static void text_drop(html_token *t, uint32_t n) { if (n) { memmove(t->text.data, t->text.data + n, t->text.len - n); strbuf_truncate(&t->text, t->text.len - n); } }
#define TXT ((const char *)tok->text.data)

static const char *const quirk_prefix[] = {
    "+//silmaril//dtd html pro v0r11 19970101//", "-//as//dtd html 3.0 aswedit + extensions//", "-//advasoft ltd//dtd html 3.0 aswedit + extensions//",
    "-//ietf//dtd html 2.0 level 1//", "-//ietf//dtd html 2.0 level 2//", "-//ietf//dtd html 2.0 strict level 1//", "-//ietf//dtd html 2.0 strict level 2//",
    "-//ietf//dtd html 2.0 strict//", "-//ietf//dtd html 2.0//", "-//ietf//dtd html 2.1e//", "-//ietf//dtd html 3.0//", "-//ietf//dtd html 3.2 final//",
    "-//ietf//dtd html 3.2//", "-//ietf//dtd html 3//", "-//ietf//dtd html level 0//", "-//ietf//dtd html level 1//", "-//ietf//dtd html level 2//",
    "-//ietf//dtd html level 3//", "-//ietf//dtd html strict level 0//", "-//ietf//dtd html strict level 1//", "-//ietf//dtd html strict level 2//",
    "-//ietf//dtd html strict level 3//", "-//ietf//dtd html strict//", "-//ietf//dtd html//", "-//metrius//dtd metrius presentational//",
    "-//microsoft//dtd internet explorer 2.0 html strict//", "-//microsoft//dtd internet explorer 2.0 html//", "-//microsoft//dtd internet explorer 2.0 tables//",
    "-//microsoft//dtd internet explorer 3.0 html strict//", "-//microsoft//dtd internet explorer 3.0 html//", "-//microsoft//dtd internet explorer 3.0 tables//",
    "-//netscape comm. corp.//dtd html//", "-//netscape comm. corp.//dtd strict html//", "-//o'reilly and associates//dtd html 2.0//",
    "-//o'reilly and associates//dtd html extended 1.0//", "-//o'reilly and associates//dtd html extended relaxed 1.0//",
    "-//sq//dtd html 2.0 hotmetal + extensions//", "-//softquad software//dtd hotmetal pro 6.0::19990601::extensions to html 4.0//",
    "-//softquad//dtd hotmetal pro 4.0::19971010::extensions to html 4.0//", "-//spyglass//dtd html 2.0 extended//",
    "-//sun microsystems corp.//dtd hotjava html//", "-//sun microsystems corp.//dtd hotjava strict html//", "-//w3c//dtd html 3 1995-03-24//",
    "-//w3c//dtd html 3.2 draft//", "-//w3c//dtd html 3.2 final//", "-//w3c//dtd html 3.2//", "-//w3c//dtd html 3.2s draft//",
    "-//w3c//dtd html 4.0 frameset//", "-//w3c//dtd html 4.0 transitional//", "-//w3c//dtd html experimental 19960712//",
    "-//w3c//dtd html experimental 970421//", "-//w3c//dtd w3 html//", "-//w3o//dtd w3 html 3.0//", "-//webtechs//dtd mozilla html 2.0//",
    "-//webtechs//dtd mozilla html//" };
static int ci_prefix(const char *s, const char *p) { return !strncasecmp(s, p, strlen(p)); }
static void doctype_token(B *b, html_token *tok) {
    const char *name = strbuf_cstr(&tok->name), *p = strbuf_cstr(&tok->pub), *sy = strbuf_cstr(&tok->sys);
    uint32_t dt = dom_create_doctype(b->d, name, strbuf_cstr(&tok->text));
    if (dt) dom_append(b->d, b->root, dt);
    int q = 0;
    if (tok->force_quirks || strcmp(name, "html")) q = 2;
    if (tok->has_pub) {
        for (size_t i = 0; i < sizeof quirk_prefix / sizeof *quirk_prefix; i++) if (ci_prefix(p, quirk_prefix[i])) q = 2;
        if (!strcasecmp(p, "-//w3o//dtd w3 html strict 3.0//en//") || !strcasecmp(p, "-/w3c/dtd html 4.0 transitional/en") || !strcasecmp(p, "html")) q = 2;
    }
    if (tok->has_sys && !strcasecmp(sy, "http://www.ibm.com/data/dtd/v11/ibmxhtml1-transitional.dtd")) q = 2;
    int f401 = tok->has_pub && (ci_prefix(p, "-//w3c//dtd html 4.01 frameset//") || ci_prefix(p, "-//w3c//dtd html 4.01 transitional//"));
    if (f401 && !tok->has_sys) q = 2;
    if (!q && tok->has_pub && (ci_prefix(p, "-//w3c//dtd xhtml 1.0 frameset//") || ci_prefix(p, "-//w3c//dtd xhtml 1.0 transitional//") || (f401 && tok->has_sys))) q = 1;
    b->d->quirks = (uint8_t)q;
}

static int mode_body(B *b, html_token *tok);
static int mode_head(B *b, html_token *tok);
static int in_mode(B *b, int mode, html_token *tok);

#define TAG(t) (tag == T_##t)
static int start_template(B *b, html_token *tok) {
    const char *mode = tok_attr(tok, "shadowrootmode"); uint32_t parent = mode && (!strcmp(mode, "open") || !strcmp(mode, "closed")) ? cur(b).node : 0;
    insert_html(b, tok);
    if (parent && !dom_shadow_root(b->d, parent, 0) && dom_node_atom(b->d, parent) != T_html && dom_node_atom(b->d, parent) != T_body) {
        uint32_t f = dom_shadow_root(b->d, parent, 1); if (f) { dom_template_bind(b->d, cur(b).node, f); dom_set_attribute(b->d, cur(b).node, "data-shadow-template", ""); } }
    dom_template_content(b->d, cur(b).node, 1);
    af_marker(b); b->frameset_ok = 0; b->mode = M_TEMPLATE; tmode_push(b, M_TEMPLATE);
    return 0;
}
static int end_template(B *b) {
    if (!has_template(b)) return 0;
    implied_thorough(b); pop_until(b, T_template); af_clear_to_marker(b); tmode_pop(b); reset_mode(b);
    return 0;
}

static int mode_initial(B *b, html_token *tok) {
    if (tok->type == HTML_TOKEN_TEXT) { text_drop(tok, ws_prefix(tok)); if (!tok->text.len) return 0; }
    if (tok->type == HTML_TOKEN_COMMENT) { append_comment(b, tok, b->root); return 0; }
    if (tok->type == HTML_TOKEN_DOCTYPE) { doctype_token(b, tok); b->mode = M_BEFORE_HTML; return 0; }
    b->d->quirks = 2; b->mode = M_BEFORE_HTML; return 1;
}
static void make_root(B *b, html_token *tok) {
    uint32_t el = tok ? create_for(b, tok, 0) : dom_create_element(b->d, "html");
    if (!el) { b->err = 1; return; }
    dom_append(b->d, b->root, el); push(b, el, T_html, 0);
}
static int mode_before_html(B *b, html_token *tok, uint32_t tag) {
    switch (tok->type) {
    case HTML_TOKEN_DOCTYPE: return 0;
    case HTML_TOKEN_COMMENT: append_comment(b, tok, b->root); return 0;
    case HTML_TOKEN_TEXT: text_drop(tok, ws_prefix(tok)); if (!tok->text.len) return 0; break;
    case HTML_TOKEN_START_TAG: if (TAG(html)) { make_root(b, tok); b->mode = M_BEFORE_HEAD; return 0; } break;
    case HTML_TOKEN_END_TAG: if (!(TAG(head) || TAG(body) || TAG(html) || TAG(br))) return 0; break;
    default: break;
    }
    make_root(b, 0); b->mode = M_BEFORE_HEAD; return 1;
}
static int mode_before_head(B *b, html_token *tok, uint32_t tag) {
    switch (tok->type) {
    case HTML_TOKEN_DOCTYPE: return 0;
    case HTML_TOKEN_COMMENT: append_comment(b, tok, 0); return 0;
    case HTML_TOKEN_TEXT: text_drop(tok, ws_prefix(tok)); if (!tok->text.len) return 0; break;
    case HTML_TOKEN_START_TAG:
        if (TAG(html)) return mode_body(b, tok);
        if (TAG(head)) { b->head = insert_html(b, tok); b->mode = M_IN_HEAD; return 0; }
        break;
    case HTML_TOKEN_END_TAG: if (!(TAG(head) || TAG(body) || TAG(html) || TAG(br))) return 0; break;
    default: break;
    }
    b->head = insert_named(b, "head", T_head); b->mode = M_IN_HEAD; return 1;
}
static int mode_head(B *b, html_token *tok) {
    uint32_t tag = tok->type == HTML_TOKEN_START_TAG || tok->type == HTML_TOKEN_END_TAG ? atom_of(b, &tok->name) : 0;
    switch (tok->type) {
    case HTML_TOKEN_TEXT: { uint32_t w = ws_prefix(tok); if (w) { insert_text(b, TXT, w); text_drop(tok, w); } if (!tok->text.len) return 0; break; }
    case HTML_TOKEN_COMMENT: append_comment(b, tok, 0); return 0;
    case HTML_TOKEN_DOCTYPE: return 0;
    case HTML_TOKEN_START_TAG:
        if (TAG(html)) return mode_body(b, tok);
        if (TAG(base) || TAG(basefont) || TAG(bgsound) || TAG(link) || TAG(meta)) { insert_html(b, tok); pop(b); return 0; }
        if (TAG(title)) { raw_element(b, tok, HTML_STATE_RCDATA); return 0; }
        if (TAG(noframes) || TAG(style) || (TAG(noscript) && b->scripting)) { raw_element(b, tok, HTML_STATE_RAWTEXT); return 0; }
        if (TAG(noscript)) { insert_html(b, tok); b->mode = M_IN_HEAD_NOSCRIPT; return 0; }
        if (TAG(script)) { raw_element(b, tok, HTML_STATE_SCRIPT); return 0; }
        if (TAG(template)) return start_template(b, tok);
        if (TAG(head)) return 0;
        break;
    case HTML_TOKEN_END_TAG:
        if (TAG(head)) { pop(b); b->mode = M_AFTER_HEAD; return 0; }
        if (TAG(template)) return end_template(b);
        if (!(TAG(body) || TAG(html) || TAG(br))) return 0;
        break;
    default: break;
    }
    pop(b); b->mode = M_AFTER_HEAD; return 1;
}
static int mode_head_noscript(B *b, html_token *tok, uint32_t tag) {
    switch (tok->type) {
    case HTML_TOKEN_DOCTYPE: return 0;
    case HTML_TOKEN_COMMENT: return mode_head(b, tok);
    case HTML_TOKEN_TEXT: { uint32_t w = ws_prefix(tok); if (w) { insert_text(b, TXT, w); text_drop(tok, w); } if (!tok->text.len) return 0; break; }
    case HTML_TOKEN_START_TAG:
        if (TAG(html)) return mode_body(b, tok);
        if (TAG(basefont) || TAG(bgsound) || TAG(link) || TAG(meta) || TAG(noframes) || TAG(style)) return mode_head(b, tok);
        if (TAG(head) || TAG(noscript)) return 0;
        break;
    case HTML_TOKEN_END_TAG:
        if (TAG(noscript)) { pop(b); b->mode = M_IN_HEAD; return 0; }
        if (!TAG(br)) return 0;
        break;
    default: break;
    }
    pop(b); b->mode = M_IN_HEAD; return 1;
}
static int mode_after_head(B *b, html_token *tok, uint32_t tag) {
    switch (tok->type) {
    case HTML_TOKEN_TEXT: { uint32_t w = ws_prefix(tok); if (w) { insert_text(b, TXT, w); text_drop(tok, w); } if (!tok->text.len) return 0; break; }
    case HTML_TOKEN_COMMENT: append_comment(b, tok, 0); return 0;
    case HTML_TOKEN_DOCTYPE: return 0;
    case HTML_TOKEN_START_TAG:
        if (TAG(html)) return mode_body(b, tok);
        if (TAG(body)) { insert_html(b, tok); b->frameset_ok = 0; b->mode = M_BODY; return 0; }
        if (TAG(frameset)) { insert_html(b, tok); b->d->frameset = 1; b->mode = M_FRAMESET; return 0; }
        if (TAG(base) || TAG(basefont) || TAG(bgsound) || TAG(link) || TAG(meta) || TAG(noframes) || TAG(script) || TAG(style) || TAG(template) || TAG(title)) {
            if (!b->head) return 0;
            uint32_t at = b->st.len;
            push(b, b->head, T_head, 0);
            int r = mode_head(b, tok);
            int k = st_index(b, b->head); if (k >= 0 && (uint32_t)k <= at) st_remove(b, (uint32_t)k);
            return r;
        }
        if (TAG(head)) return 0;
        break;
    case HTML_TOKEN_END_TAG:
        if (TAG(template)) return mode_head(b, tok);
        if (!(TAG(body) || TAG(html) || TAG(br))) return 0;
        break;
    default: break;
    }
    insert_named(b, "body", T_body); b->mode = M_BODY; return 1;
}
static void close_cell(B *b) {
    implied(b, 0);
    while (b->st.len) { oe e = cur(b); pop(b); if (is(e, T_td) || is(e, T_th)) break; }
    af_clear_to_marker(b); b->mode = M_ROW;
}
static void list_item(B *b, uint32_t a, uint32_t c) {
    for (uint32_t i = b->st.len; i-- > 0;) {
        oe e = *st_at(b, i);
        if (is(e, a) || is(e, c)) { implied(b, e.tag); pop_until(b, e.tag); break; }
        if (special(e) && !is(e, T_address) && !is(e, T_div) && !is(e, T_p)) break;
    }
}
static int eof_common(B *b) {
    if (b->tmodes.len) {
        if (!has_template(b)) return 0;
        pop_until(b, T_template); af_clear_to_marker(b); tmode_pop(b); reset_mode(b); return 1;
    }
    b->stopped = 1; return 0;
}
static int body_start(B *b, html_token *tok, uint32_t tag) {
    if (TAG(html)) { if (!has_template(b) && b->st.len) merge_attrs(b, st_at(b, 0)->node, tok); return 0; }
    if (TAG(base) || TAG(basefont) || TAG(bgsound) || TAG(link) || TAG(meta) || TAG(noframes) || TAG(script) || TAG(style) || TAG(template) || TAG(title))
        return mode_head(b, tok);
    if (TAG(body)) {
        if (b->st.len < 2 || !is(*st_at(b, 1), T_body) || has_template(b)) return 0;
        b->frameset_ok = 0; merge_attrs(b, st_at(b, 1)->node, tok); return 0;
    }
    if (TAG(frameset)) {
        if (b->st.len < 2 || !is(*st_at(b, 1), T_body) || !b->frameset_ok) return 0;
        dom_remove(b->d, st_at(b, 1)->node);
        while (b->st.len > 1) pop(b);
        insert_html(b, tok); b->d->frameset = 1; b->mode = M_FRAMESET; return 0;
    }
    if (TAG(address) || TAG(article) || TAG(aside) || TAG(blockquote) || TAG(center) || TAG(details) || TAG(dialog) || TAG(dir) || TAG(div) || TAG(dl) ||
        TAG(fieldset) || TAG(figcaption) || TAG(figure) || TAG(footer) || TAG(header) || TAG(hgroup) || TAG(main) || TAG(menu) || TAG(nav) || TAG(ol) ||
        TAG(p) || TAG(search) || TAG(section) || TAG(summary_el) || TAG(ul)) { close_p_if(b); insert_html(b, tok); return 0; }
    if (in_list(tag, l_headings)) { close_p_if(b); if (!cur(b).ns && in_list(cur(b).tag, l_headings)) pop(b); insert_html(b, tok); return 0; }
    if (TAG(pre) || TAG(listing)) { close_p_if(b); insert_html(b, tok); b->skip_nl = 1; b->frameset_ok = 0; return 0; }
    if (TAG(form)) {
        int tmpl = has_template(b);
        if (b->form && !tmpl) return 0;
        close_p_if(b); uint32_t f = insert_html(b, tok); if (!tmpl) b->form = f; return 0;
    }
    if (TAG(li)) { b->frameset_ok = 0; list_item(b, T_li, T_li); close_p_if(b); insert_html(b, tok); return 0; }
    if (TAG(dd) || TAG(dt)) { b->frameset_ok = 0; list_item(b, T_dd, T_dt); close_p_if(b); insert_html(b, tok); return 0; }
    if (TAG(plaintext)) { close_p_if(b); insert_html(b, tok); b->t->state = HTML_STATE_PLAINTEXT; return 0; }
    if (TAG(button)) {
        if (in_scope(b, T_button, SC_DEFAULT)) { implied(b, 0); pop_until(b, T_button); }
        reconstruct(b); insert_html(b, tok); b->frameset_ok = 0; return 0;
    }
    if (TAG(a)) {
        for (uint32_t i = b->afl.len; i-- > 0;) {
            oe e = *af_at(b, i); if (!e.node) break;
            if (!is(e, T_a)) continue;
            adoption(b, T_a);
            int k = af_index(b, e.node); if (k >= 0) af_remove_at(b, (uint32_t)k);
            k = st_index(b, e.node); if (k >= 0) st_remove(b, (uint32_t)k);
            break;
        }
        reconstruct(b); insert_html(b, tok); af_push(b); return 0;
    }
    if (TAG(nobr)) {
        reconstruct(b);
        if (in_scope(b, T_nobr, SC_DEFAULT)) { adoption(b, T_nobr); reconstruct(b); }
        insert_html(b, tok); af_push(b); return 0;
    }
    if (in_list(tag, l_format)) { reconstruct(b); insert_html(b, tok); af_push(b); return 0; }
    if (TAG(applet) || TAG(marquee) || TAG(object)) { reconstruct(b); insert_html(b, tok); af_marker(b); b->frameset_ok = 0; return 0; }
    if (TAG(table)) { if (b->d->quirks != 2) close_p_if(b); insert_html(b, tok); b->frameset_ok = 0; b->mode = M_TABLE; return 0; }
    if (TAG(area) || TAG(br) || TAG(embed) || TAG(img) || TAG(keygen) || TAG(wbr)) { reconstruct(b); insert_html(b, tok); pop(b); b->frameset_ok = 0; return 0; }
    if (TAG(input)) {
        if (b->fragment && is(b->ctx, T_select)) return 0;
        if (in_scope(b, T_select, SC_DEFAULT)) pop_until(b, T_select);
        reconstruct(b); insert_html(b, tok); pop(b);
        const char *ty = tok_attr(tok, "type"); if (!ty || strcasecmp(ty, "hidden")) b->frameset_ok = 0;
        return 0;
    }
    if (TAG(param) || TAG(source) || TAG(track)) { insert_html(b, tok); pop(b); return 0; }
    if (TAG(hr)) {
        close_p_if(b);
        if (in_scope(b, T_select, SC_DEFAULT)) implied(b, 0);
        insert_html(b, tok); pop(b); b->frameset_ok = 0; return 0;
    }
    if (TAG(image)) { strbuf_truncate(&tok->name, 0); strbuf_append_cstr(&tok->name, "img"); return 1; }
    if (TAG(textarea)) { b->skip_nl = 1; b->frameset_ok = 0; raw_element(b, tok, HTML_STATE_RCDATA); return 0; }
    if (TAG(xmp)) { close_p_if(b); reconstruct(b); b->frameset_ok = 0; raw_element(b, tok, HTML_STATE_RAWTEXT); return 0; }
    if (TAG(iframe)) { b->frameset_ok = 0; raw_element(b, tok, HTML_STATE_RAWTEXT); return 0; }
    if (TAG(noembed) || (TAG(noscript) && b->scripting)) { raw_element(b, tok, HTML_STATE_RAWTEXT); return 0; }
    if (TAG(select)) {
        if (b->fragment && is(b->ctx, T_select)) return 0;
        if (in_scope(b, T_select, SC_DEFAULT)) { pop_until(b, T_select); return 0; }
        reconstruct(b); insert_html(b, tok); b->frameset_ok = 0; return 0;
    }
    if (TAG(option) || TAG(optgroup)) {
        if (in_scope(b, T_select, SC_DEFAULT)) implied(b, TAG(option) ? T_optgroup : 0);
        else if (cur_is(b, T_option)) pop(b);
        reconstruct(b); insert_html(b, tok); return 0;
    }
    if (TAG(rb) || TAG(rtc)) { if (in_scope(b, T_ruby, SC_DEFAULT)) implied(b, 0); insert_html(b, tok); return 0; }
    if (TAG(rp) || TAG(rt)) { if (in_scope(b, T_ruby, SC_DEFAULT)) implied(b, T_rtc); insert_html(b, tok); return 0; }
    if (TAG(math) || TAG(svg)) {
        reconstruct(b); insert_token(b, tok, TAG(svg) ? DOM_NS_SVG : DOM_NS_MATHML);
        if (tok->self_closing) pop(b);
        return 0;
    }
    if (TAG(caption) || TAG(col) || TAG(colgroup) || TAG(frame) || TAG(head) || TAG(tbody) || TAG(td) || TAG(tfoot) || TAG(th) || TAG(thead) || TAG(tr)) return 0;
    reconstruct(b); insert_html(b, tok); return 0;
}
static int body_end(B *b, html_token *tok, uint32_t tag) {
    if (TAG(template)) return end_template(b);
    if (TAG(body) || TAG(html)) {
        if (!in_scope(b, T_body, SC_DEFAULT)) return 0;
        b->mode = M_AFTER_BODY; return TAG(html);
    }
    if (TAG(address) || TAG(article) || TAG(aside) || TAG(blockquote) || TAG(button) || TAG(center) || TAG(details) || TAG(dialog) || TAG(dir) || TAG(div) ||
        TAG(dl) || TAG(fieldset) || TAG(figcaption) || TAG(figure) || TAG(footer) || TAG(header) || TAG(hgroup) || TAG(listing) || TAG(main) || TAG(menu) ||
        TAG(nav) || TAG(ol) || TAG(pre) || TAG(search) || TAG(section) || TAG(select) || TAG(summary_el) || TAG(ul)) {
        if (in_scope(b, tag, SC_DEFAULT)) { implied(b, 0); pop_until(b, tag); }
        return 0;
    }
    if (TAG(form)) {
        if (!has_template(b)) {
            uint32_t f = b->form; b->form = 0;
            if (!f || !node_in_scope(b, f)) return 0;
            implied(b, 0);
            int k = st_index(b, f); if (k >= 0) st_remove(b, (uint32_t)k);
        } else if (in_scope(b, T_form, SC_DEFAULT)) { implied(b, 0); pop_until(b, T_form); }
        return 0;
    }
    if (TAG(p)) { if (!in_scope(b, T_p, SC_BUTTON)) insert_named(b, "p", T_p); close_p(b); return 0; }
    if (TAG(li)) { if (in_scope(b, T_li, SC_LISTITEM)) { implied(b, T_li); pop_until(b, T_li); } return 0; }
    if (TAG(dd) || TAG(dt)) { if (in_scope(b, tag, SC_DEFAULT)) { implied(b, tag); pop_until(b, tag); } return 0; }
    if (in_list(tag, l_headings)) {
        if (!heading_in_scope(b)) return 0;
        implied(b, 0);
        while (b->st.len) { oe e = cur(b); pop(b); if (!e.ns && in_list(e.tag, l_headings)) break; }
        return 0;
    }
    if (in_list(tag, l_format)) { adoption(b, tag); return 0; }
    if (TAG(applet) || TAG(marquee) || TAG(object)) {
        if (in_scope(b, tag, SC_DEFAULT)) { implied(b, 0); pop_until(b, tag); af_clear_to_marker(b); }
        return 0;
    }
    if (TAG(br)) { reconstruct(b); insert_named(b, "br", T_br); pop(b); b->frameset_ok = 0; return 0; }
    any_end_tag(b, tag); return 0;
}
static int mode_body(B *b, html_token *tok) {
    uint32_t tag = tok->type == HTML_TOKEN_START_TAG || tok->type == HTML_TOKEN_END_TAG ? atom_of(b, &tok->name) : 0;
    switch (tok->type) {
    case HTML_TOKEN_TEXT: {
        uint32_t i = 0; while (i < tok->text.len && !tok->text.data[i]) i++;
        if (i == tok->text.len) return 0;
        reconstruct(b); insert_text(b, TXT, tok->text.len);
        for (i = 0; i < tok->text.len; i++) if (tok->text.data[i] && !is_wsc(tok->text.data[i])) { b->frameset_ok = 0; break; }
        return 0; }
    case HTML_TOKEN_COMMENT: append_comment(b, tok, 0); return 0;
    case HTML_TOKEN_DOCTYPE: return 0;
    case HTML_TOKEN_START_TAG: return body_start(b, tok, tag);
    case HTML_TOKEN_END_TAG: return body_end(b, tok, tag);
    case HTML_TOKEN_EOF: return eof_common(b);
    }
    return 0;
}
static int foster_body(B *b, html_token *tok) { b->foster = 1; int r = mode_body(b, tok); b->foster = 0; return r; }
static void clear_to(B *b, uint32_t a, uint32_t c, uint32_t d) {
    while (b->st.len > 1) { oe e = cur(b); if (is(e, a) || is(e, c) || is(e, d) || is(e, T_template) || is(e, T_html)) break; pop(b); }
}
static int mode_table(B *b, html_token *tok, uint32_t tag) {
    switch (tok->type) {
    case HTML_TOKEN_TEXT: {
        oe c = cur(b);
        if (!(is(c, T_table) || is(c, T_tbody) || is(c, T_template) || is(c, T_tfoot) || is(c, T_thead) || is(c, T_tr))) return foster_body(b, tok);
        uint32_t i = 0; while (i < tok->text.len && (!tok->text.data[i] || is_wsc(tok->text.data[i]))) i++;
        if (i == tok->text.len) { insert_text(b, TXT, tok->text.len); return 0; }
        return foster_body(b, tok); }
    case HTML_TOKEN_COMMENT: append_comment(b, tok, 0); return 0;
    case HTML_TOKEN_DOCTYPE: return 0;
    case HTML_TOKEN_START_TAG:
        if (TAG(caption)) { clear_to(b, T_table, T_table, T_table); af_marker(b); insert_html(b, tok); b->mode = M_CAPTION; return 0; }
        if (TAG(colgroup)) { clear_to(b, T_table, T_table, T_table); insert_html(b, tok); b->mode = M_COLGROUP; return 0; }
        if (TAG(col)) { clear_to(b, T_table, T_table, T_table); insert_named(b, "colgroup", T_colgroup); b->mode = M_COLGROUP; return 1; }
        if (TAG(tbody) || TAG(tfoot) || TAG(thead)) { clear_to(b, T_table, T_table, T_table); insert_html(b, tok); b->mode = M_TBODY; return 0; }
        if (TAG(td) || TAG(th) || TAG(tr)) { clear_to(b, T_table, T_table, T_table); insert_named(b, "tbody", T_tbody); b->mode = M_TBODY; return 1; }
        if (TAG(table)) { if (!in_scope(b, T_table, SC_TABLE)) return 0; pop_until(b, T_table); reset_mode(b); return 1; }
        if (TAG(style) || TAG(script) || TAG(template)) return mode_head(b, tok);
        if (TAG(input)) {
            const char *ty = tok_attr(tok, "type");
            if (ty && !strcasecmp(ty, "hidden")) { insert_html(b, tok); pop(b); return 0; }
        }
        if (TAG(form)) { if (!has_template(b) && !b->form) { b->form = insert_html(b, tok); pop(b); } return 0; }
        break;
    case HTML_TOKEN_END_TAG:
        if (TAG(table)) { if (in_scope(b, T_table, SC_TABLE)) { pop_until(b, T_table); reset_mode(b); } return 0; }
        if (TAG(body) || TAG(caption) || TAG(col) || TAG(colgroup) || TAG(html) || TAG(tbody) || TAG(td) || TAG(tfoot) || TAG(th) || TAG(thead) || TAG(tr)) return 0;
        if (TAG(template)) return mode_head(b, tok);
        break;
    case HTML_TOKEN_EOF: return mode_body(b, tok);
    }
    return foster_body(b, tok);
}
static int is_table_tag(uint32_t tag) { return TAG(caption) || TAG(col) || TAG(colgroup) || TAG(tbody) || TAG(td) || TAG(tfoot) || TAG(th) || TAG(thead) || TAG(tr); }
static int mode_caption(B *b, html_token *tok, uint32_t tag) {
    int start = tok->type == HTML_TOKEN_START_TAG, end = tok->type == HTML_TOKEN_END_TAG;
    if ((end && (TAG(caption) || TAG(table))) || (start && is_table_tag(tag))) {
        if (!in_scope(b, T_caption, SC_TABLE)) return 0;
        implied(b, 0); pop_until(b, T_caption); af_clear_to_marker(b); b->mode = M_TABLE;
        return !(end && TAG(caption));
    }
    if (end && (TAG(body) || TAG(col) || TAG(colgroup) || TAG(html) || TAG(tbody) || TAG(td) || TAG(tfoot) || TAG(th) || TAG(thead) || TAG(tr))) return 0;
    return mode_body(b, tok);
}
static int mode_colgroup(B *b, html_token *tok, uint32_t tag) {
    switch (tok->type) {
    case HTML_TOKEN_TEXT: { uint32_t w = ws_prefix(tok); if (w) { insert_text(b, TXT, w); text_drop(tok, w); } if (!tok->text.len) return 0; break; }
    case HTML_TOKEN_COMMENT: append_comment(b, tok, 0); return 0;
    case HTML_TOKEN_DOCTYPE: return 0;
    case HTML_TOKEN_START_TAG:
        if (TAG(html)) return mode_body(b, tok);
        if (TAG(col)) { insert_html(b, tok); pop(b); return 0; }
        if (TAG(template)) return mode_head(b, tok);
        break;
    case HTML_TOKEN_END_TAG:
        if (TAG(colgroup)) { if (cur_is(b, T_colgroup)) { pop(b); b->mode = M_TABLE; } return 0; }
        if (TAG(col)) return 0;
        if (TAG(template)) return mode_head(b, tok);
        break;
    case HTML_TOKEN_EOF: return mode_body(b, tok);
    }
    if (!cur_is(b, T_colgroup)) {
        if (tok->type == HTML_TOKEN_TEXT) { uint32_t i = 0; while (i < tok->text.len && !is_wsc(tok->text.data[i])) i++; text_drop(tok, i); return tok->text.len > 0; }
        return 0;
    }
    pop(b); b->mode = M_TABLE; return 1;
}
static int mode_tbody(B *b, html_token *tok, uint32_t tag) {
    int start = tok->type == HTML_TOKEN_START_TAG, end = tok->type == HTML_TOKEN_END_TAG;
    if (start && TAG(tr)) { clear_to(b, T_tbody, T_tfoot, T_thead); insert_html(b, tok); b->mode = M_ROW; return 0; }
    if (start && (TAG(th) || TAG(td))) { clear_to(b, T_tbody, T_tfoot, T_thead); insert_named(b, "tr", T_tr); b->mode = M_ROW; return 1; }
    if (end && (TAG(tbody) || TAG(tfoot) || TAG(thead))) {
        if (!in_scope(b, tag, SC_TABLE)) return 0;
        clear_to(b, T_tbody, T_tfoot, T_thead); pop(b); b->mode = M_TABLE; return 0;
    }
    if ((start && (TAG(caption) || TAG(col) || TAG(colgroup) || TAG(tbody) || TAG(tfoot) || TAG(thead))) || (end && TAG(table))) {
        if (!in_scope(b, T_tbody, SC_TABLE) && !in_scope(b, T_thead, SC_TABLE) && !in_scope(b, T_tfoot, SC_TABLE)) return 0;
        clear_to(b, T_tbody, T_tfoot, T_thead); pop(b); b->mode = M_TABLE; return 1;
    }
    if (end && (TAG(body) || TAG(caption) || TAG(col) || TAG(colgroup) || TAG(html) || TAG(td) || TAG(th) || TAG(tr))) return 0;
    return mode_table(b, tok, tag);
}
static int mode_row(B *b, html_token *tok, uint32_t tag) {
    int start = tok->type == HTML_TOKEN_START_TAG, end = tok->type == HTML_TOKEN_END_TAG;
    if (start && (TAG(th) || TAG(td))) { clear_to(b, T_tr, T_tr, T_tr); insert_html(b, tok); b->mode = M_CELL; af_marker(b); return 0; }
    if (end && TAG(tr)) { if (!in_scope(b, T_tr, SC_TABLE)) return 0; clear_to(b, T_tr, T_tr, T_tr); pop(b); b->mode = M_TBODY; return 0; }
    if ((start && (TAG(caption) || TAG(col) || TAG(colgroup) || TAG(tbody) || TAG(tfoot) || TAG(thead) || TAG(tr))) || (end && TAG(table)) ||
        (end && (TAG(tbody) || TAG(tfoot) || TAG(thead)))) {
        if (end && !TAG(table) && !in_scope(b, tag, SC_TABLE)) return 0;
        if (!in_scope(b, T_tr, SC_TABLE)) return 0;
        clear_to(b, T_tr, T_tr, T_tr); pop(b); b->mode = M_TBODY; return 1;
    }
    if (end && (TAG(body) || TAG(caption) || TAG(col) || TAG(colgroup) || TAG(html) || TAG(td) || TAG(th))) return 0;
    return mode_table(b, tok, tag);
}
static int mode_cell(B *b, html_token *tok, uint32_t tag) {
    int start = tok->type == HTML_TOKEN_START_TAG, end = tok->type == HTML_TOKEN_END_TAG;
    if (end && (TAG(td) || TAG(th))) {
        if (!in_scope(b, tag, SC_TABLE)) return 0;
        implied(b, 0); pop_until(b, tag); af_clear_to_marker(b); b->mode = M_ROW; return 0;
    }
    if (start && is_table_tag(tag)) {
        if (!in_scope(b, T_td, SC_TABLE) && !in_scope(b, T_th, SC_TABLE)) return 0;
        close_cell(b); return 1;
    }
    if (end && (TAG(body) || TAG(caption) || TAG(col) || TAG(colgroup) || TAG(html))) return 0;
    if (end && (TAG(table) || TAG(tbody) || TAG(tfoot) || TAG(thead) || TAG(tr))) {
        if (!in_scope(b, tag, SC_TABLE)) return 0;
        close_cell(b); return 1;
    }
    return mode_body(b, tok);
}
static int switch_template(B *b, int m) { tmode_pop(b); tmode_push(b, m); b->mode = m; return 1; }
static int mode_template(B *b, html_token *tok, uint32_t tag) {
    switch (tok->type) {
    case HTML_TOKEN_TEXT: case HTML_TOKEN_COMMENT: case HTML_TOKEN_DOCTYPE: return mode_body(b, tok);
    case HTML_TOKEN_START_TAG:
        if (TAG(base) || TAG(basefont) || TAG(bgsound) || TAG(link) || TAG(meta) || TAG(noframes) || TAG(script) || TAG(style) || TAG(template) || TAG(title))
            return mode_head(b, tok);
        if (TAG(caption) || TAG(colgroup) || TAG(tbody) || TAG(tfoot) || TAG(thead)) return switch_template(b, M_TABLE);
        if (TAG(col)) return switch_template(b, M_COLGROUP);
        if (TAG(tr)) return switch_template(b, M_TBODY);
        if (TAG(td) || TAG(th)) return switch_template(b, M_ROW);
        return switch_template(b, M_BODY);
    case HTML_TOKEN_END_TAG: if (TAG(template)) return mode_head(b, tok); return 0;
    case HTML_TOKEN_EOF:
        if (!has_template(b)) { b->stopped = 1; return 0; }
        pop_until(b, T_template); af_clear_to_marker(b); tmode_pop(b); reset_mode(b); return 1;
    }
    return 0;
}
static int mode_text(B *b, html_token *tok, uint32_t tag) {
    if (tok->type == HTML_TOKEN_TEXT) { insert_text(b, TXT, tok->text.len); return 0; }
    if (tok->type == HTML_TOKEN_EOF) { pop(b); b->mode = b->orig_mode; b->t->state = HTML_STATE_DATA; return 1; }
    if (TAG(script) && cur(b).tag == T_script) b->closed_script = cur(b).node;
    pop(b); b->mode = b->orig_mode; return 0;
}
static int mode_after_body(B *b, html_token *tok, uint32_t tag) {
    switch (tok->type) {
    case HTML_TOKEN_TEXT: if (ws_prefix(tok) == tok->text.len) return mode_body(b, tok); break;
    case HTML_TOKEN_COMMENT: append_comment(b, tok, b->st.len ? st_at(b, 0)->node : b->root); return 0;
    case HTML_TOKEN_DOCTYPE: return 0;
    case HTML_TOKEN_START_TAG: if (TAG(html)) return mode_body(b, tok); break;
    case HTML_TOKEN_END_TAG: if (TAG(html)) { if (!b->fragment) b->mode = M_AFTER_AFTER_BODY; return 0; } break;
    case HTML_TOKEN_EOF: b->stopped = 1; return 0;
    }
    b->mode = M_BODY; return 1;
}
static void keep_ws(B *b, html_token *tok) {
    strbuf z; strbuf_init(&z, MEM_PARSE);
    for (uint32_t i = 0; i < tok->text.len; i++) if (is_wsc(tok->text.data[i])) strbuf_append(&z, tok->text.data + i, 1);
    if (z.len) insert_text(b, (const char *)z.data, z.len);
    strbuf_free(&z);
}
static int mode_frameset(B *b, html_token *tok, uint32_t tag) {
    switch (tok->type) {
    case HTML_TOKEN_TEXT: keep_ws(b, tok); return 0;
    case HTML_TOKEN_COMMENT: append_comment(b, tok, 0); return 0;
    case HTML_TOKEN_START_TAG:
        if (TAG(html)) return mode_body(b, tok);
        if (TAG(frameset)) { insert_html(b, tok); return 0; }
        if (TAG(frame)) { insert_html(b, tok); pop(b); return 0; }
        if (TAG(noframes)) return mode_head(b, tok);
        return 0;
    case HTML_TOKEN_END_TAG:
        if (TAG(frameset) && b->st.len > 1) { pop(b); if (!b->fragment && !cur_is(b, T_frameset)) b->mode = M_AFTER_FRAMESET; }
        return 0;
    case HTML_TOKEN_EOF: b->stopped = 1; return 0;
    default: return 0;
    }
}
static int mode_after_frameset(B *b, html_token *tok, uint32_t tag) {
    switch (tok->type) {
    case HTML_TOKEN_TEXT: keep_ws(b, tok); return 0;
    case HTML_TOKEN_COMMENT: append_comment(b, tok, 0); return 0;
    case HTML_TOKEN_START_TAG: if (TAG(html)) return mode_body(b, tok); if (TAG(noframes)) return mode_head(b, tok); return 0;
    case HTML_TOKEN_END_TAG: if (TAG(html)) b->mode = M_AFTER_AFTER_FRAMESET; return 0;
    case HTML_TOKEN_EOF: b->stopped = 1; return 0;
    default: return 0;
    }
}
static int mode_after_after(B *b, html_token *tok, uint32_t tag, int frameset) {
    switch (tok->type) {
    case HTML_TOKEN_COMMENT: append_comment(b, tok, b->root); return 0;
    case HTML_TOKEN_DOCTYPE: return mode_body(b, tok);
    case HTML_TOKEN_TEXT:
        if (frameset) { keep_ws(b, tok); return 0; }
        if (ws_prefix(tok) == tok->text.len) return mode_body(b, tok);
        break;
    case HTML_TOKEN_START_TAG: if (TAG(html)) return mode_body(b, tok); if (frameset && TAG(noframes)) return mode_head(b, tok); break;
    case HTML_TOKEN_EOF: b->stopped = 1; return 0;
    default: break;
    }
    if (frameset) return 0;
    b->mode = M_BODY; return 1;
}
static int in_mode(B *b, int mode, html_token *tok) {
    uint32_t tag = tok->type == HTML_TOKEN_START_TAG || tok->type == HTML_TOKEN_END_TAG ? atom_of(b, &tok->name) : 0;
    switch (mode) {
    case M_INITIAL: return mode_initial(b, tok);
    case M_BEFORE_HTML: return mode_before_html(b, tok, tag);
    case M_BEFORE_HEAD: return mode_before_head(b, tok, tag);
    case M_IN_HEAD: return mode_head(b, tok);
    case M_IN_HEAD_NOSCRIPT: return mode_head_noscript(b, tok, tag);
    case M_AFTER_HEAD: return mode_after_head(b, tok, tag);
    case M_BODY: return mode_body(b, tok);
    case M_TEXT: return mode_text(b, tok, tag);
    case M_TABLE: return mode_table(b, tok, tag);
    case M_CAPTION: return mode_caption(b, tok, tag);
    case M_COLGROUP: return mode_colgroup(b, tok, tag);
    case M_TBODY: return mode_tbody(b, tok, tag);
    case M_ROW: return mode_row(b, tok, tag);
    case M_CELL: return mode_cell(b, tok, tag);
    case M_TEMPLATE: return mode_template(b, tok, tag);
    case M_AFTER_BODY: return mode_after_body(b, tok, tag);
    case M_FRAMESET: return mode_frameset(b, tok, tag);
    case M_AFTER_FRAMESET: return mode_after_frameset(b, tok, tag);
    case M_AFTER_AFTER_BODY: return mode_after_after(b, tok, tag, 0);
    default: return mode_after_after(b, tok, tag, 1);
    }
}

static int html_integration(B *b, oe e) {
    if (e.ns == DOM_NS_SVG) return in_list(e.tag, l_svg_ip);
    if (e.ns == DOM_NS_MATHML && e.tag == T_annotation_xml) {
        const char *enc = e.node ? dom_get_attribute(b->d, e.node, "encoding") : 0;
        return enc && (!strcasecmp(enc, "text/html") || !strcasecmp(enc, "application/xhtml+xml"));
    }
    return 0;
}
static int text_integration(oe e) { return e.ns == DOM_NS_MATHML && in_list(e.tag, l_mtext); }
static int use_foreign(B *b, html_token *tok) {
    if (!b->st.len) return 0;
    oe a = adjusted(b);
    if (!a.ns || tok->type == HTML_TOKEN_EOF) return 0;
    int start = tok->type == HTML_TOKEN_START_TAG;
    uint32_t tag = start ? atom_of(b, &tok->name) : 0;
    if (text_integration(a) && ((start && !TAG(mglyph) && !TAG(malignmark)) || tok->type == HTML_TOKEN_TEXT)) return 0;
    if (a.ns == DOM_NS_MATHML && a.tag == T_annotation_xml && start && TAG(svg)) return 0;
    if (html_integration(b, a) && (start || tok->type == HTML_TOKEN_TEXT)) return 0;
    return 1;
}
L(l_breakout, T_b, T_big, T_blockquote, T_body, T_br, T_center, T_code, T_dd, T_div, T_dl, T_dt, T_em, T_embed, T_h1, T_h2, T_h3, T_h4, T_h5, T_h6,
  T_head, T_hr, T_i, T_img, T_li, T_listing, T_menu, T_meta, T_nobr, T_ol, T_p, T_pre, T_ruby, T_s, T_small, T_span, T_strong, T_strike, T_sub, T_sup,
  T_table, T_tt, T_u, T_ul, T_var);
static int foreign(B *b, html_token *tok) {
    switch (tok->type) {
    case HTML_TOKEN_TEXT: {
        strbuf z; strbuf_init(&z, MEM_PARSE);
        for (uint32_t i = 0; i < tok->text.len; i++) {
            char c = tok->text.data[i];
            if (!c) strbuf_append(&z, "\xef\xbf\xbd", 3); else { strbuf_append(&z, &c, 1); if (!is_wsc(c)) b->frameset_ok = 0; }
        }
        if (z.len) insert_text(b, (const char *)z.data, z.len);
        strbuf_free(&z); return 0; }
    case HTML_TOKEN_COMMENT: append_comment(b, tok, 0); return 0;
    case HTML_TOKEN_DOCTYPE: return 0;
    default: break;
    }
    uint32_t tag = atom_of(b, &tok->name);
    int start = tok->type == HTML_TOKEN_START_TAG;
    int out = start ? in_list(tag, l_breakout) || (TAG(font) && (tok_attr(tok, "color") || tok_attr(tok, "face") || tok_attr(tok, "size"))) : TAG(br) || TAG(p);
    if (out) {
        while (b->st.len > 1) { oe e = cur(b); if (!e.ns || text_integration(e) || html_integration(b, e)) break; pop(b); }
        return in_mode(b, b->mode, tok) ? 1 : 0;
    }
    if (start) {
        uint32_t ns = adjusted(b).ns;
        insert_token(b, tok, ns);
        if (tok->self_closing) pop(b);
        return 0;
    }
    if (TAG(script) && cur(b).ns == DOM_NS_SVG && cur(b).tag == T_script) { b->closed_script = cur(b).node; pop(b); return 0; }
    for (uint32_t i = b->st.len; i-- > 0;) {
        oe e = *st_at(b, i);
        if (i + 1 < b->st.len && !e.ns) return in_mode(b, b->mode, tok) ? 1 : 0;
        if (!strcasecmp(dom_node_name(b->d, e.node), strbuf_cstr(&tok->name))) { while (b->st.len > i) pop(b); return 0; }
        if (i == 0) return 0;
    }
    return 0;
}

static void token(B *b, html_token *tok) {
    if (b->skip_nl) {
        b->skip_nl = 0;
        if (tok->type == HTML_TOKEN_TEXT && tok->text.len && tok->text.data[0] == '\n') { text_drop(tok, 1); if (!tok->text.len) return; }
    }
    for (int i = 0; i < 64 && !b->err && !b->stopped; i++)
        if (!(use_foreign(b, tok) ? foreign(b, tok) : in_mode(b, b->mode, tok))) break;
}
static void run(B *b, html_script_fn fn, void *ctx) {
    uint32_t written = 0;
    strbuf out; strbuf_init(&out, MEM_PARSE);
    while (!b->err && !b->stopped) {
        oe a = adjusted(b);
        b->t->allow_cdata = b->st.len && a.ns;
        html_token *tok = html_tokenizer_next(b->t);
        int eof = tok->type == HTML_TOKEN_EOF;
        b->closed_script = 0;
        token(b, tok);
        if (fn && b->closed_script && !b->err) {
            strbuf_truncate(&out, 0); fn(ctx, b->closed_script, &out);
            if (out.len && written + out.len <= (4u << 20)) {
                written += out.len;
                if (!html_tokenizer_insert(b->t, (const char *)out.data, out.len)) b->err = 1;
                eof = 0;
            }
        }
        if (eof) break;
    }
    strbuf_free(&out);
}
static void setup(B *b, dom_document *d, html_tokenizer *t, uint32_t root) {
    memset(b, 0, sizeof *b); b->d = d; b->t = t; b->root = root; b->frameset_ok = 1; b->mode = M_INITIAL;
    vec_init(&b->st, MEM_PARSE); vec_init(&b->afl, MEM_PARSE); vec_init(&b->tmodes, MEM_PARSE);
}
static void teardown(B *b) { vec_free(&b->st, sizeof(oe)); vec_free(&b->afl, sizeof(oe)); vec_free(&b->tmodes, sizeof(int)); }
static void skip_bom(html_tokenizer *t) { if (t->position == 0 && t->in.len >= 3 && !memcmp(t->in.data, "\xef\xbb\xbf", 3)) t->position = 3; }

static int parse_document(dom_document *d, html_tokenizer *t, int scripting, html_script_fn fn, void *ctx) {
    t->position = 0; t->state = HTML_STATE_DATA; skip_bom(t);
    d->quirks = 0;
    B b; setup(&b, d, t, dom_document_node(d)); b.scripting = scripting;
    run(&b, fn, ctx);
    int ok = !b.err;
    teardown(&b);
    return ok;
}
int html_tree_build(dom_document *d, html_tokenizer *t) {
    if (!d || !t) return 0;
    return parse_document(d, t, 0, 0, 0);
}
int html_parse_utf8(dom_document *d, const char *utf8, uint32_t len) {
    html_tokenizer t; if (!d || !html_tokenizer_init(&t)) return 0;
    int ok = html_tokenizer_feed(&t, utf8, len) && parse_document(d, &t, 0, 0, 0);
    html_tokenizer_free(&t); return ok;
}
int html_parse_scripted(dom_document *d, const char *utf8, uint32_t len, html_script_fn fn, void *ctx) {
    html_tokenizer t; if (!d || !html_tokenizer_init(&t)) return 0;
    int ok = html_tokenizer_feed(&t, utf8, len) && parse_document(d, &t, 1, fn, ctx);
    html_tokenizer_free(&t); return ok;
}
uint32_t html_parse_fragment_ns(dom_document *d, uint32_t ctx_atom, uint32_t ns, const char *utf8, uint32_t len) {
    html_tokenizer t; if (!d || !html_tokenizer_init(&t)) return 0;
    uint32_t frag = dom_create_fragment(d), root = frag ? dom_create_element(d, "html") : 0;
    if (!root || !html_tokenizer_feed(&t, utf8, len)) { html_tokenizer_free(&t); return 0; }
    uint8_t quirks = d->quirks;
    B b; setup(&b, d, &t, frag); b.fragment = 1; b.ctx.tag = ctx_atom; b.ctx.ns = ns; b.scripting = 1;
    if (!ns) switch (ctx_atom) {
        case T_title: case T_textarea: t.state = HTML_STATE_RCDATA; break;
        case T_style: case T_xmp: case T_iframe: case T_noembed: case T_noframes: case T_noscript: t.state = HTML_STATE_RAWTEXT; break;
        case T_script: t.state = HTML_STATE_SCRIPT; break;
        case T_plaintext: t.state = HTML_STATE_PLAINTEXT; break;
        default: break;
    }
    dom_append(d, frag, root); push(&b, root, T_html, 0);
    if (!ns && ctx_atom == T_template) tmode_push(&b, M_TEMPLATE);
    reset_mode(&b);
    if (!ns && ctx_atom == T_form) b.form = root;
    run(&b, 0, 0);
    int err = b.err;
    teardown(&b);
    html_tokenizer_free(&t);
    d->quirks = quirks;
    if (err) return 0;
    for (uint32_t c; (c = dom_first_child(d, root));) { dom_remove(d, c); dom_append(d, frag, c); }
    dom_remove(d, root);
    return frag;
}
uint32_t html_parse_fragment_utf8(dom_document *d, uint32_t ctx, const char *utf8, uint32_t len) { return html_parse_fragment_ns(d, ctx, 0, utf8, len); }

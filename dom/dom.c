#include "dom.h"
#include "../parse/html.h"
#include <ctype.h>
#include <string.h>
#include <stdio.h>
#include <strings.h>
#include "events.h"
#include "../parse/tree.h"
#include "names.h"

uint32_t dom_a_atom[A__LAST];

static dom_node *node(dom_document *d, uint32_t id) {
    return id ? (dom_node *)pool_get(&d->nodes, id) : 0;
}
static const dom_node *node_const(const dom_document *d, uint32_t id) {
    return id ? (const dom_node *)pool_get(&d->nodes, id) : 0;
}
static void set_type(dom_node *n, dom_node_type type) {
    n->meta = (n->meta & ~0xffu) | (uint32_t)type;
}
static dom_node_type get_type(const dom_node *n) {
    return (dom_node_type)(n ? n->meta & 0xffu : 0);
}
static uint32_t text_store(dom_document *d, const char *text) {
    if (!d || !text) return 0;
    return atom_intern(&d->names, text, (uint32_t)strlen(text));
}
static const char *text_get(const dom_document *d, uint32_t node_id) {
    const dom_node *n = node_const(d, node_id);
    if (!n || ((n->meta & 0xffu) != DOM_TEXT && (n->meta & 0xffu) != DOM_COMMENT)) return 0;
    uint32_t len;
    const char *text = atom_str(&d->names, n->data, &len);
    return text ? text : "";
}
typedef struct { uint32_t el, frag; } tpl;
static uint32_t create_node(dom_document *d, dom_node_type type, const char *name) {
    uint32_t id = pool_alloc(&d->nodes);
    dom_node *n = node(d, id);
    if (!n) return 0;
    n->name = name ? atom_intern(&d->names, name, (uint32_t)strlen(name)) : 0;
    set_type(n, type);
    return id;
}

int dom_init(dom_document *d) {
    if (!d) return 0;
    memset(d, 0, sizeof *d);
    pool_init(&d->nodes, MEM_DOM, sizeof(dom_node));
    pool_init(&d->attrs, MEM_DOM, sizeof(dom_attr));
    if (!atoms_init(&d->names, MEM_DOM)) return 0;
    {
        uint32_t id = 0; (void)id;
#define X(i, s) id = atom_intern(&d->names, s, (uint32_t)sizeof(s) - 1); if (id != T_##i) return 0;
        DOM_TAGS(X)
#undef X
#define X(i, s) dom_a_atom[A_##i] = atom_intern(&d->names, s, (uint32_t)sizeof(s) - 1);
        DOM_ATTRS(X)
#undef X
    }
    vec_init(&d->templates, MEM_DOM); vec_init(&d->shadows, MEM_DOM);
    dom_events_init(d);
    d->document = create_node(d, DOM_DOCUMENT, "#document");
    return d->document != 0;
}
void dom_free(dom_document *d) {
    if (!d) return;
    dom_events_free(d);
    vec_free(&d->templates, sizeof(tpl)); vec_free(&d->shadows, sizeof(tpl));
    pool_free(&d->nodes); pool_free(&d->attrs);
    atoms_free(&d->names);
    d->document = 0;
}
uint32_t dom_create_element(dom_document *d, const char *name) {
    if (!d || !name) return 0;
    char lower[128]; uint32_t i;
    for (i = 0; i + 1 < sizeof lower && name[i]; i++) lower[i]=(char)tolower((unsigned char)name[i]);
    lower[i]=0;
    return create_node(d, DOM_ELEMENT, lower);
}
uint32_t dom_create_element_ns(dom_document *d, const char *name, uint32_t ns) {
    if (!d || !name) return 0;
    if (!ns) return dom_create_element(d, name);
    uint32_t id = create_node(d, DOM_ELEMENT, name);
    if (id) node(d, id)->meta |= ns & DOM_NS_MASK;
    return id;
}
uint32_t dom_element_ns(const dom_document *d, uint32_t id) { const dom_node *n = node_const(d, id); return n ? n->meta & DOM_NS_MASK : 0; }
uint32_t dom_template_content(dom_document *d, uint32_t el, int create) {
    if (!d || !el) return 0;
    for (uint32_t i = d->templates.len; i-- > 0;) { tpl *t = vec_at(&d->templates, sizeof(tpl), i); if (t->el == el) return t->frag; }
    if (!create) return 0;
    uint32_t f = dom_create_fragment(d); if (!f) return 0;
    tpl *t = vec_push(&d->templates, sizeof(tpl)); if (!t) return 0;
    t->el = el; t->frag = f; return f;
}
void dom_template_bind(dom_document *d, uint32_t el, uint32_t frag) { tpl *t = vec_push(&d->templates, sizeof(tpl)); if (t) t->el = el, t->frag = frag; }
uint32_t dom_shadow_root(dom_document *d, uint32_t host, int create) {
    dom_node *h = node(d, host); if (!h) return 0;
    if (h->meta & DOM_F_SHADOW_HOST) for (uint32_t i = 0; i < d->shadows.len; i++) { tpl *t = vec_at(&d->shadows, sizeof(tpl), i); if (t->el == host) return t->frag; }
    if (!create || dom_node_kind(d, host) != DOM_ELEMENT) return 0;
    uint32_t f = dom_create_fragment(d); if (!f) return 0;
    tpl *t = vec_push(&d->shadows, sizeof(tpl)); if (!t) return 0;
    t->el = host; t->frag = f; node(d, host)->meta |= DOM_F_SHADOW_HOST; node(d, f)->meta |= DOM_F_SHADOW_ROOT; d->version++; return f;
}
uint32_t dom_shadow_host(const dom_document *d, uint32_t root) {
    const dom_node *r = node_const(d, root); if (!r || !(r->meta & DOM_F_SHADOW_ROOT)) return 0;
    for (uint32_t i = 0; i < d->shadows.len; i++) { const tpl *t = (const tpl *)d->shadows.data + i; if (t->frag == root) return t->el; }
    return 0;
}
uint32_t dom_tree_scope(const dom_document *d, uint32_t n) {
    if (!d->shadows.len) return 0;
    for (const dom_node *x; (x = node_const(d, n)); n = x->parent) { if (x->meta & DOM_F_SHADOW_ROOT) return n; if (!x->parent) break; }
    return 0;
}
uint32_t dom_composed_parent(const dom_document *d, uint32_t n) {
    const dom_node *x = node_const(d, n); if (!x) return 0;
    return x->parent ? x->parent : x->meta & DOM_F_SHADOW_ROOT ? dom_shadow_host(d, n) : 0;
}
static const char *slot_name_of(dom_document *d, uint32_t n) { const char *v = dom_node_kind(d, n) == DOM_ELEMENT ? dom_get_attribute(d, n, "slot") : 0; return v ? v : ""; }
static uint32_t first_slot(dom_document *d, uint32_t root, const char *name) {
    for (uint32_t n = dom_first_child(d, root); n;) {
        if (dom_node_kind(d, n) == DOM_ELEMENT) { const char *nm = dom_node_name(d, n); if (nm && !strcmp(nm, "slot")) { const char *a = dom_get_attribute(d, n, "name"); if (!strcmp(a ? a : "", name)) return n; } }
        uint32_t next = dom_first_child(d, n); while (!next && n && n != root) { next = dom_next_sibling(d, n); if (!next) n = dom_parent(d, n); } n = next;
    }
    return 0;
}
uint32_t dom_flat_first(dom_document *d, uint32_t n, dom_flat *it) {
    memset(it, 0, sizeof *it); const dom_node *x = node_const(d, n); if (!x) return 0;
    if (d->shadows.len) {
        if (x->meta & DOM_F_SHADOW_HOST) n = dom_shadow_root(d, n, 0);
        else if (dom_node_kind(d, n) == DOM_ELEMENT) {
            const char *nm = dom_node_name(d, n);
            if (nm && !strcmp(nm, "slot")) {
                uint32_t root = dom_tree_scope(d, n), host = root ? dom_shadow_host(d, root) : 0;
                if (host) {
                    const char *a = dom_get_attribute(d, n, "name"); char name[96]; snprintf(name, sizeof name, "%s", a ? a : "");
                    if (first_slot(d, root, name) == n) {
                        vec_init(&it->v, MEM_DOM);
                        for (uint32_t c = dom_first_child(d, host); c; c = dom_next_sibling(d, c)) if (dom_node_kind(d, c) != DOM_COMMENT && !strcmp(slot_name_of(d, c), name)) { uint32_t *p = vec_push(&it->v, 4); if (p) *p = c; }
                        if (it->v.len) { it->list = 1; return it->cur = *(uint32_t *)it->v.data; }
                        vec_free(&it->v, 4);
                    }
                }
            }
        }
    }
    return it->cur = dom_first_child(d, n);
}
uint32_t dom_flat_next(dom_document *d, dom_flat *it) {
    if (it->list) return it->cur = ++it->i < it->v.len ? ((uint32_t *)it->v.data)[it->i] : 0;
    return it->cur = it->cur ? dom_next_sibling(d, it->cur) : 0;
}
void dom_flat_end(dom_flat *it) { if (it->list) vec_free(&it->v, 4); it->list = 0; }
uint32_t dom_create_text(dom_document *d, const char *text) {
    uint32_t id = create_node(d, DOM_TEXT, 0);
    dom_node *n = node(d, id);
    if (!n) return 0;
    n->data = text_store(d, text);
    return id;
}
uint32_t dom_create_comment(dom_document *d, const char *text) {
    uint32_t id = create_node(d, DOM_COMMENT, 0);
    dom_node *n = node(d, id);
    if (!n) return 0;
    n->data = text_store(d, text);
    return id;
}
uint32_t dom_create_fragment(dom_document *d) {
    return d ? create_node(d, DOM_DOCUMENT_FRAGMENT, "#document-fragment") : 0;
}
uint32_t dom_create_document_node(dom_document *d) { return d ? create_node(d, DOM_DOCUMENT, "#document") : 0; }
uint32_t dom_create_doctype(dom_document *d, const char *name, const char *source) {
    if (!d || !name || !source) return 0;
    uint32_t id = create_node(d, DOM_DOCUMENT_TYPE, name);
    dom_node *n = node(d, id);
    if (!n) return 0;
    n->data = text_store(d, source);
    return n->data ? id : 0;
}
uint32_t dom_document_node(const dom_document *d) { return d ? d->document : 0; }
dom_node *dom_node_get(dom_document *d, uint32_t id) { return node(d,id); }
const dom_node *dom_node_get_const(const dom_document *d, uint32_t id) { return node_const(d,id); }
uint32_t dom_append(dom_document *d, uint32_t parent, uint32_t child) {
    dom_node *p = node(d,parent), *c = node(d,child);
    if (!d || !p || !c || c == p) return 0;
    dom_node *old_parent = c->parent ? node(d,c->parent) : 0;
    uint32_t old_id = c->parent;
    if (old_parent) {
        if (c->prev) node(d,c->prev)->next=c->next;
        else old_parent->first=c->next;
        if (c->next) node(d,c->next)->prev=c->prev;
        else old_parent->last=c->prev;
    }
    c->parent=parent; c->prev=p->last; c->next=0;
    if (p->last) node(d,p->last)->next=child;
    else p->first=child;
    p->last=child;
    d->lver++;
    if (get_type(c) == DOM_ELEMENT) d->version++;
    if (d->mutated) { if (old_parent) d->mutated(d->mutated_ctx, 2, old_id, child, 0); d->mutated(d->mutated_ctx, 1, parent, child, 0); }
    return child;
}
uint32_t dom_prepend(dom_document *d, uint32_t parent, uint32_t child) {
    dom_node *p=node(d,parent);
    if (!p || !p->first) return dom_append(d,parent,child);
    return dom_insert_before(d,parent,child,p->first);
}
uint32_t dom_insert_before(dom_document *d, uint32_t parent, uint32_t child, uint32_t before) {
    dom_node *p=node(d,parent), *c=node(d,child), *b=node(d,before);
    if (!p || !c || !b || b->parent!=parent || c==p || c==b) return 0;
    if (c->parent) dom_remove(d,child);
    c=node(d,child); c->parent=parent; c->prev=b->prev; c->next=before;
    if (b->prev) node(d,b->prev)->next=child;
    else p->first=child;
    b->prev=child;
    d->lver++;
    if (get_type(c) == DOM_ELEMENT) d->version++;
    if (d->mutated) d->mutated(d->mutated_ctx, 1, parent, child, 0);
    return child;
}
void dom_remove(dom_document *d, uint32_t id) {
    dom_node *n=node(d,id); if (!n) return;
    dom_node *p=n->parent?node(d,n->parent):0;
    if (p) {
        if (n->prev) node(d,n->prev)->next=n->next; else p->first=n->next;
        if (n->next) node(d,n->next)->prev=n->prev; else p->last=n->prev;
    }
    uint32_t old = n->parent;
    n->parent=n->prev=n->next=0;
    d->lver++;
    if (get_type(n) == DOM_ELEMENT) d->version++;
    if (old && d->mutated) d->mutated(d->mutated_ctx, 2, old, id, 0);
}
uint32_t dom_parent(const dom_document *d,uint32_t id) { const dom_node*n=node_const(d,id); return n?n->parent:0; }
uint32_t dom_first_child(const dom_document *d,uint32_t id) { const dom_node*n=node_const(d,id); return n?n->first:0; }
uint32_t dom_next_sibling(const dom_document *d,uint32_t id) { const dom_node*n=node_const(d,id); return n?n->next:0; }
uint32_t dom_child_count(const dom_document *d,uint32_t id) {
    const dom_node*n=node_const(d,id); if(!n)return 0;
    uint32_t count=0,id2=n->first;
    while(id2){count++; const dom_node*c=node_const(d,id2); id2=c?c->next:0;}
    return count;
}
int dom_set_attribute(dom_document *d,uint32_t element,const char *name,const char *value) {
    if(!d||!name||!value)return 0;
    dom_node*n=node(d,element); if(!n||get_type(n)!=DOM_ELEMENT)return 0;
    char lower[128];uint32_t i;
    int keep=(n->meta&DOM_NS_MASK)!=0;
    for (i=0;i+1<sizeof lower&&name[i];i++) lower[i]=keep?name[i]:(char)tolower((unsigned char)name[i]);
    lower[i]=0;
    uint32_t name_id=atom_intern(&d->names,lower,(uint32_t)strlen(lower));
    uint32_t value_id=text_store(d,value);
    uint32_t prev=0;
    d->lver++;
    if (!strcmp(lower, "name")) d->version++;
    if (d->mutated) d->mutated(d->mutated_ctx, 3, element, 0, lower);
    for(uint32_t id=n->data;id;){dom_attr*a=(dom_attr*)pool_get(&d->attrs,id);if(a->name==name_id){a->value=value_id;return 1;}prev=id;id=a->next;}
    uint32_t id=pool_alloc(&d->attrs);dom_attr*a=(dom_attr*)pool_get(&d->attrs,id);if(!a)return 0;
    a->name=name_id;a->value=value_id;a->next=0;
    if(prev)((dom_attr*)pool_get(&d->attrs,prev))->next=id;else node(d,element)->data=id;
    return 1;
}
const char *dom_get_attribute(dom_document *d,uint32_t element,const char *name) {
    dom_node*n=node(d,element);if(!n||get_type(n)!=DOM_ELEMENT||!name)return 0;
    uint32_t len=(uint32_t)strlen(name);char lower[128];if(len>=sizeof lower)return 0;
    int keep=(n->meta&DOM_NS_MASK)!=0;
    for(uint32_t i=0;i<len;i++) lower[i]=keep?name[i]:(char)tolower((unsigned char)name[i]);
    lower[len]=0;
    uint32_t name_id=atom_intern(&d->names,lower,len);
    for(uint32_t id=n->data;id;){dom_attr*a=(dom_attr*)pool_get(&d->attrs,id);if(!a)return 0;if(a->name==name_id){uint32_t len;return atom_str(&d->names,a->value,&len);}id=a->next;}
    return 0;
}
void dom_remove_attribute(dom_document *d,uint32_t element,const char *name) {
    if (d) d->lver++;
    if (d && name && !strcasecmp(name, "name")) d->version++;
    if (d && d->mutated && name && dom_get_attribute(d, element, name)) d->mutated(d->mutated_ctx, 3, element, 0, name);
    dom_node*n=node(d,element);if(!n||!name)return;
    uint32_t len=(uint32_t)strlen(name);char lower[128];if(len>=sizeof lower)return;
    for(uint32_t i=0;i<len;i++)lower[i]=(n->meta&DOM_NS_MASK)?name[i]:(char)tolower((unsigned char)name[i]);
    uint32_t name_id=atom_intern(&d->names,lower,len);
    uint32_t prev=0;
    for(uint32_t id=n->data;id;){dom_attr*a=(dom_attr*)pool_get(&d->attrs,id);if(a->name==name_id){if(prev){dom_attr*p=(dom_attr*)pool_get(&d->attrs,prev);p->next=a->next;}else n->data=a->next;pool_release(&d->attrs,id);return;}prev=id;id=a->next;}
}
const char *dom_node_name(const dom_document *d,uint32_t id) {
    const dom_node*n=node_const(d,id);if(!n)return 0;
    uint32_t len;return atom_str(&d->names,n->name,&len);
}
const char *dom_node_text(const dom_document *d,uint32_t id) {
    const dom_node*n=node_const(d,id);if(!n)return 0;
    if(get_type(n)==DOM_TEXT||get_type(n)==DOM_COMMENT||get_type(n)==DOM_DOCUMENT_TYPE){uint32_t len;const char*t=atom_str(&d->names,n->data,&len);return t?t:"";}
    return "";
}
uint32_t dom_node_kind(const dom_document *d,uint32_t id) {
    const dom_node*n=node_const(d,id);return n?get_type(n):0;
}
static const char *skip_html_space(const char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    return s;
}
static int consume_doctype_word(const char **source, const char *word) {
    const char *s = *source;
    for (uint32_t i = 0; word[i]; i++) {
        if (!s[i] || tolower((unsigned char)s[i]) != word[i]) return 0;
    }
    if (isalnum((unsigned char)s[strlen(word)])) return 0;
    *source = s + strlen(word);
    return 1;
}
static int read_doctype_quoted(const char **source, strbuf *out) {
    const char *s = skip_html_space(*source);
    if (*s != '"' && *s != '\'') return 0;
    char quote = *s++;
    const char *start = s;
    while (*s && *s != quote) s++;
    if (*s != quote || !strbuf_append(out, start, (uint32_t)(s - start))) return 0;
    *source = s + 1;
    return 1;
}
int dom_doctype_identifiers(const dom_document *d, uint32_t id,
                            strbuf *public_id, strbuf *system_id) {
    const dom_node *n = node_const(d, id);
    if (!n || get_type(n) != DOM_DOCUMENT_TYPE || !public_id || !system_id) return 0;
    strbuf_truncate(public_id, 0);
    strbuf_truncate(system_id, 0);
    const char *source = dom_node_text(d, id);
    if (!consume_doctype_word(&source, "doctype")) return 0;
    source = skip_html_space(source);
    while (*source && !isspace((unsigned char)*source)) source++;
    source = skip_html_space(source);
    if (consume_doctype_word(&source, "public")) {
        if (!read_doctype_quoted(&source, public_id)) return 0;
        source = skip_html_space(source);
        if (*source == '"' || *source == '\'') {
            if (!read_doctype_quoted(&source, system_id)) return 0;
        }
    } else if (consume_doctype_word(&source, "system")) {
        if (!read_doctype_quoted(&source, system_id)) return 0;
    }
    return 1;
}
uint32_t dom_normalize(dom_document *d,uint32_t root) {
    dom_node*r=node(d,root);if(!r)return 0;
    uint32_t count=0,child=r->first;
    while(child){uint32_t next=node(d,child)->next;dom_normalize(d,child);
        if(get_type(node(d,child))==DOM_TEXT&&child){dom_node*c=node(d,child);if(c->prev&&get_type(node(d,c->prev))==DOM_TEXT){
            dom_node*p=node(d,c->prev);const char*a=text_get(d,c->prev),*b=text_get(d,child);
            strbuf merged;strbuf_init(&merged,MEM_DOM);strbuf_append_cstr(&merged,a);strbuf_append_cstr(&merged,b);
            p->data=atom_intern(&d->names,strbuf_cstr(&merged),merged.len);strbuf_free(&merged);
            dom_remove(d,child);pool_release(&d->nodes,child);count++;
        }}
        child=next;
    }return count;
}
static void esc_text(strbuf *out, const char *s, int attr) {
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '&') strbuf_append_cstr(out, "&amp;");
        else if (c == 0xc2 && (unsigned char)s[1] == 0xa0) { strbuf_append_cstr(out, "&nbsp;"); s++; }
        else if (attr && c == '"') strbuf_append_cstr(out, "&quot;");
        else if (!attr && c == '<') strbuf_append_cstr(out, "&lt;");
        else if (!attr && c == '>') strbuf_append_cstr(out, "&gt;");
        else strbuf_append(out, s, 1);
    }
}
static int is_void_tag(uint32_t a) {
    switch (a) { case T_area: case T_base: case T_basefont: case T_bgsound: case T_br: case T_col: case T_embed: case T_frame: case T_hr: case T_img:
    case T_input: case T_isindex: case T_link: case T_meta: case T_param: case T_wbr: return 1; default: return 0; }
}
static int is_rawtext_tag(uint32_t a) {
    switch (a) { case T_style: case T_script: case T_xmp: case T_iframe: case T_noembed: case T_noframes: case T_plaintext: return 1; default: return 0; }
}
static void ser_open(const dom_document *d, uint32_t id, const dom_node *n, strbuf *out) {
    strbuf_append_cstr(out, "<"); strbuf_append_cstr(out, dom_node_name(d, id));
    for (uint32_t a = n->data; a;) {
        const dom_attr *at = (const dom_attr *)pool_get(&d->attrs, a); uint32_t l1, l2;
        const char *an = atom_str(&d->names, at->name, &l1), *av = atom_str(&d->names, at->value, &l2);
        strbuf_append_cstr(out, " "); strbuf_append_cstr(out, an); strbuf_append_cstr(out, "=\""); esc_text(out, av, 1); strbuf_append_cstr(out, "\"");
        a = at->next;
    }
    strbuf_append_cstr(out, ">");
}
int dom_serialize(dom_document *d, uint32_t root, strbuf *out) {
    const dom_node *rn = node_const(d, root);
    if (!rn || !out) return 0;
    dom_node_type rt = get_type(rn);
    if (rt != DOM_ELEMENT && rt != DOM_TEXT && rt != DOM_COMMENT && rt != DOM_DOCUMENT && rt != DOM_DOCUMENT_FRAGMENT && rt != DOM_DOCUMENT_TYPE) return 0;
    uint32_t cur = root; int entering = 1;
    for (;;) {
        const dom_node *n = node_const(d, cur); dom_node_type t = get_type(n);
        if (entering) {
            int descend = 0;
            switch (t) {
            case DOM_TEXT: {
                const dom_node *p = node_const(d, n->parent);
                int raw = p && get_type(p) == DOM_ELEMENT && !(p->meta & DOM_NS_MASK) && is_rawtext_tag(p->name);
                if (raw) strbuf_append_cstr(out, text_get(d, cur)); else esc_text(out, text_get(d, cur), 0);
                break; }
            case DOM_COMMENT: strbuf_append_cstr(out, "<!--"); strbuf_append_cstr(out, text_get(d, cur)); strbuf_append_cstr(out, "-->"); break;
            case DOM_DOCUMENT_TYPE: strbuf_append_cstr(out, "<!"); strbuf_append_cstr(out, dom_node_text(d, cur)); strbuf_append_cstr(out, ">"); break;
            case DOM_ELEMENT:
                ser_open(d, cur, n, out); descend = (n->meta & DOM_NS_MASK) || !is_void_tag(n->name);
                if (descend && n->name == T_template && !(n->meta & DOM_NS_MASK)) {
                    uint32_t f = dom_template_content(d, cur, 0);
                    if (f) dom_serialize(d, f, out);
                }
                break;
            default: descend = 1; break;
            }
            if (descend && n->first) { cur = n->first; continue; }
            if (descend && t == DOM_ELEMENT) { strbuf_append_cstr(out, "</"); strbuf_append_cstr(out, dom_node_name(d, cur)); strbuf_append_cstr(out, ">"); }
        } else if (t == DOM_ELEMENT) { strbuf_append_cstr(out, "</"); strbuf_append_cstr(out, dom_node_name(d, cur)); strbuf_append_cstr(out, ">"); }
        if (cur == root) break;
        if (n->next) { cur = n->next; entering = 1; }
        else { cur = n->parent; entering = 0; if (!cur) break; }
        if (cur == root && !entering) { if (get_type(node_const(d, cur)) == DOM_ELEMENT) { strbuf_append_cstr(out, "</"); strbuf_append_cstr(out, dom_node_name(d, cur)); strbuf_append_cstr(out, ">"); } break; }
    }
    return 1;
}

int dom_build_html(dom_document *d, html_tokenizer *t) { return html_tree_build(d, t); }

const char *dom_attr_a(const dom_document *d, uint32_t element, uint32_t attr_atom) {
    const dom_node *n = node_const(d, element);
    if (!n || get_type(n) != DOM_ELEMENT) return 0;
    for (uint32_t id = n->data; id;) {
        const dom_attr *a = (const dom_attr *)pool_get(&d->attrs, id);
        if (a->name == attr_atom) { uint32_t len; return atom_str(&d->names, a->value, &len); }
        id = a->next;
    }
    return 0;
}
uint32_t dom_node_atom(const dom_document *d, uint32_t n) { const dom_node *x = node_const(d, n); return x ? x->name : 0; }
uint32_t dom_node_flags(const dom_document *d, uint32_t n) { const dom_node *x = node_const(d, n); return x ? x->meta & ~0xffu : 0; }
void dom_node_set_flag(dom_document *d, uint32_t n, uint32_t flag, int on) { dom_node *x = node(d, n); if (!x) return; if (on) x->meta |= flag; else x->meta &= ~flag; }
uint32_t dom_last_child(const dom_document *d, uint32_t n) { const dom_node *x = node_const(d, n); return x ? x->last : 0; }
uint32_t dom_prev_sibling(const dom_document *d, uint32_t n) { const dom_node *x = node_const(d, n); return x ? x->prev : 0; }
int dom_set_text(dom_document *d, uint32_t n, const char *text) { dom_node *x = node(d, n); if (!x || !text || (get_type(x) != DOM_TEXT && get_type(x) != DOM_COMMENT)) return 0; x->data = text_store(d, text); if (d->mutated) d->mutated(d->mutated_ctx, 4, n, 0, 0); return x->data != 0; }

int dom_attr_at(const dom_document *d, uint32_t element, uint32_t i, const char **name, const char **value) {
    const dom_node *n = node_const(d, element); if (!n || get_type(n) != DOM_ELEMENT) return 0;
    uint32_t id = n->data; for (; id && i; i--) id = ((const dom_attr *)pool_get((pool *)&d->attrs, id))->next;
    if (!id) return 0; const dom_attr *a = (const dom_attr *)pool_get((pool *)&d->attrs, id); uint32_t l;
    *name = atom_str(&d->names, a->name, &l); *value = atom_str(&d->names, a->value, &l); if (!*value) *value = ""; return 1;
}

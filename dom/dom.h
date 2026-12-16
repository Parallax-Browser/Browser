#ifndef DOM_H
#define DOM_H
#include "../core/ds.h"
#include "../parse/html.h"
#include "names.h"

typedef enum {
    DOM_ELEMENT = 1,
    DOM_TEXT,
    DOM_COMMENT,
    DOM_DOCUMENT,
    DOM_DOCUMENT_FRAGMENT,
    DOM_DOCUMENT_TYPE
} dom_node_type;

typedef struct {
    uint32_t parent, prev, next, first, last;
    uint32_t name;
    uint32_t data;
    uint32_t meta;
} dom_node;

typedef struct {
    uint32_t next, name, value;
} dom_attr;

enum { DOM_F_HOVER = 1u << 8, DOM_F_ACTIVE = 1u << 9, DOM_F_FOCUS = 1u << 10, DOM_F_CHECKED = 1u << 11, DOM_F_DIRTY_VALUE = 1u << 12, DOM_F_VISITED = 1u << 13, DOM_F_SHADOW_HOST = 1u << 16, DOM_F_SHADOW_ROOT = 1u << 17 };
enum { DOM_NS_SVG = 1u << 14, DOM_NS_MATHML = 1u << 15, DOM_NS_XML = 1u << 18, DOM_NS_MASK = DOM_NS_SVG | DOM_NS_MATHML | DOM_NS_XML };

typedef struct {
    pool nodes;
    pool attrs;
    atoms names;
    uint32_t document;
    vec events;
    uint8_t quirks;
    uint8_t frameset;
    vec templates;
    vec shadows;
    void (*mutated)(void *ctx, int type, uint32_t target, uint32_t node, const char *attr);
    void *mutated_ctx;
    uint32_t version;
    uint32_t lver;
} dom_document;

int dom_init(dom_document *d);
void dom_free(dom_document *d);
uint32_t dom_create_element(dom_document *d, const char *name);
uint32_t dom_create_element_ns(dom_document *d, const char *name, uint32_t ns);
uint32_t dom_element_ns(const dom_document *d, uint32_t node);
uint32_t dom_template_content(dom_document *d, uint32_t element, int create);
uint32_t dom_shadow_root(dom_document *d, uint32_t host, int create);
uint32_t dom_shadow_host(const dom_document *d, uint32_t root);
uint32_t dom_tree_scope(const dom_document *d, uint32_t node);
uint32_t dom_composed_parent(const dom_document *d, uint32_t node);
typedef struct { uint32_t cur, i; int list; vec v; } dom_flat;
uint32_t dom_flat_first(dom_document *d, uint32_t node, dom_flat *it);
uint32_t dom_flat_next(dom_document *d, dom_flat *it);
void dom_flat_end(dom_flat *it);
void dom_template_bind(dom_document *d, uint32_t element, uint32_t fragment);
uint32_t dom_create_text(dom_document *d, const char *text);
uint32_t dom_create_comment(dom_document *d, const char *text);
uint32_t dom_create_fragment(dom_document *d);
uint32_t dom_create_document_node(dom_document *d);
uint32_t dom_create_doctype(dom_document *d, const char *name, const char *source);
uint32_t dom_document_node(const dom_document *d);
dom_node *dom_node_get(dom_document *d, uint32_t id);
const dom_node *dom_node_get_const(const dom_document *d, uint32_t id);
uint32_t dom_append(dom_document *d, uint32_t parent, uint32_t child);
uint32_t dom_prepend(dom_document *d, uint32_t parent, uint32_t child);
uint32_t dom_insert_before(dom_document *d, uint32_t parent, uint32_t child, uint32_t before);
void dom_remove(dom_document *d, uint32_t node);
uint32_t dom_parent(const dom_document *d, uint32_t node);
uint32_t dom_first_child(const dom_document *d, uint32_t node);
uint32_t dom_next_sibling(const dom_document *d, uint32_t node);
uint32_t dom_child_count(const dom_document *d, uint32_t node);
int dom_set_attribute(dom_document *d, uint32_t element, const char *name, const char *value);
const char *dom_get_attribute(dom_document *d, uint32_t element, const char *name);
void dom_remove_attribute(dom_document *d, uint32_t element, const char *name);
const char *dom_node_name(const dom_document *d, uint32_t node);
const char *dom_node_text(const dom_document *d, uint32_t node);
uint32_t dom_node_kind(const dom_document *d, uint32_t node);
int dom_doctype_identifiers(const dom_document *d, uint32_t node,
                            strbuf *public_id, strbuf *system_id);
uint32_t dom_normalize(dom_document *d, uint32_t root);
int dom_serialize(dom_document *d, uint32_t root, strbuf *out);
int dom_build_html(dom_document *d, html_tokenizer *t);
const char *dom_attr_a(const dom_document *d, uint32_t element, uint32_t attr_atom);
uint32_t dom_node_atom(const dom_document *d, uint32_t node);
uint32_t dom_node_flags(const dom_document *d, uint32_t node);
void dom_node_set_flag(dom_document *d, uint32_t node, uint32_t flag, int on);
uint32_t dom_last_child(const dom_document *d, uint32_t node);
int dom_set_text(dom_document *d, uint32_t node, const char *text);
uint32_t dom_prev_sibling(const dom_document *d, uint32_t node);
int dom_attr_at(const dom_document *d, uint32_t element, uint32_t i, const char **name, const char **value);
#endif

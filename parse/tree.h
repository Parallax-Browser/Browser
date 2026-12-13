#ifndef TREE_H
#define TREE_H
#include "html.h"
#include "../dom/dom.h"
int html_tree_build(dom_document *d, html_tokenizer *t);
uint32_t html_parse_fragment_ns(dom_document *d, uint32_t context_atom, uint32_t context_ns, const char *utf8, uint32_t len);
uint32_t html_parse_fragment_utf8(dom_document *d, uint32_t context_atom, const char *utf8, uint32_t len);
int html_parse_utf8(dom_document *d, const char *utf8, uint32_t len);
typedef void (*html_script_fn)(void *ctx, uint32_t script, strbuf *written);
int html_parse_scripted(dom_document *d, const char *utf8, uint32_t len, html_script_fn fn, void *ctx);
#endif

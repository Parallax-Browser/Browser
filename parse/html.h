#ifndef HTML_H
#define HTML_H
#include "../core/ds.h"
#include <stdint.h>

typedef enum {
    HTML_TOKEN_DOCTYPE = 1,
    HTML_TOKEN_START_TAG,
    HTML_TOKEN_END_TAG,
    HTML_TOKEN_COMMENT,
    HTML_TOKEN_TEXT,
    HTML_TOKEN_EOF
} html_token_type;

typedef struct {
    strbuf name;
    strbuf value;
} html_attr;

typedef struct {
    html_token_type type;
    strbuf text;
    strbuf name;
    strbuf pub, sys;
    vec attrs;
    uint8_t self_closing;
    uint8_t has_pub, has_sys, force_quirks;
} html_token;

typedef enum {
    HTML_STATE_DATA,
    HTML_STATE_RCDATA,
    HTML_STATE_RAWTEXT,
    HTML_STATE_SCRIPT,
    HTML_STATE_PLAINTEXT
} html_state;

typedef struct {
    html_state state;
    html_token current;
    vec tokens;
    strbuf in;
    uint32_t position;
    strbuf raw_tag;
    uint8_t allow_cdata;
    uint8_t last_cr;
} html_tokenizer;

int  html_tokenizer_init(html_tokenizer *t);
int  html_tokenizer_feed(html_tokenizer *t, const char *data, uint32_t len);
int  html_tokenizer_finish(html_tokenizer *t);
uint32_t html_token_count(const html_tokenizer *t);
html_token *html_token_at(html_tokenizer *t, uint32_t index);
void html_tokenizer_free(html_tokenizer *t);

html_token *html_tokenizer_next(html_tokenizer *t);
void html_tokenizer_set_raw(html_tokenizer *t, html_state s, const char *tag);
int  html_tokenizer_insert(html_tokenizer *t, const char *s, uint32_t n);
#endif

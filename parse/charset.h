#ifndef CHARSET_H
#define CHARSET_H
#include "../core/ds.h"
#include <stdint.h>
int charset_decode_page(const uint8_t *b, uint32_t n, const char *http_charset, strbuf *utf8, char *used);
int charset_prescan(const uint8_t *b, uint32_t n, char *label, uint32_t cap);
int charset_known(const char *label);
const char *charset_name(const char *label);
uint32_t charset_decode_as(const uint8_t *b, uint32_t n, const char *name, int stream, strbuf *o, int *errors);
#endif

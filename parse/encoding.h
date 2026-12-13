#ifndef ENCODING_H
#define ENCODING_H
#include "../core/ds.h"
#include <stdint.h>

typedef enum {
    ENC_UTF8,
    ENC_UTF16LE,
    ENC_UTF16BE,
    ENC_WINDOWS1252,
    ENC_ISO88591
} enc_label;

enc_label enc_sniff(const uint8_t *bytes, uint32_t len);
enc_label enc_from_name(const char *name);

int enc_decode(const uint8_t *bytes, uint32_t len, enc_label label, strbuf *utf8);
int enc_encode(strbuf *utf8, enc_label label, strbuf *bytes);
int enc_utf8_decode(const uint8_t *bytes, uint32_t len, strbuf *utf8);
int enc_utf8_encode(const char *utf8, uint32_t len, strbuf *bytes);
#endif

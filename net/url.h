#ifndef URL_H
#define URL_H
#include "../core/ds.h"
#include <stdint.h>

typedef struct {
    strbuf scheme, host, path, query, fragment;
    uint16_t port;
    uint8_t has_port, hierarchical;
} url;

void url_init(url *u);
int  url_parse(url *u, const char *base, const char *input);
int  url_serialize(const url *u, strbuf *out);
int  url_origin(const url *u, strbuf *out);
int  url_resolve(const char *base, const char *input, strbuf *out);
void url_free(url *u);

int  url_percent_encode(const char *s, uint32_t len, strbuf *out);
int  url_percent_decode(const char *s, uint32_t len, strbuf *out);

typedef struct {
    uint32_t key_off, key_len, val_off, val_len;
} url_param;
typedef struct { strbuf raw; vec entries; } url_params;
void url_params_init(url_params *p);
int  url_params_parse(url_params *p, const char *query);
uint32_t url_params_size(const url_params *p);
const char *url_params_get(const url_params *p, const char *key);
int  url_params_append(url_params *p, const char *key, const char *val);
int  url_params_set(url_params *p, const char *key, const char *val);
int  url_params_serialize(const url_params *p, strbuf *out);
void url_params_free(url_params *p);
#endif

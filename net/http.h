#ifndef HTTP_H
#define HTTP_H
#include "../core/ds.h"
#include "../platform/platform.h"
#include <stdint.h>

typedef struct {
    strbuf name, value;
} http_header;

typedef struct {
    uint16_t status;
    strbuf reason;
    strbuf body;
    strbuf location;
    strbuf content_type;
    vec headers;
    uint32_t content_length;
    uint8_t chunked;
    uint8_t keep_alive;
} http_response;

void http_response_init(http_response *r);
void http_response_free(http_response *r);
int http_response_parse(http_response *r, const uint8_t *bytes, uint32_t len);
const char *http_response_header(const http_response *r, const char *name);
int http_request_build(const char *method, const char *path, const char *host,
                       const char *headers, strbuf *out);
int http_chunked_decode(const uint8_t *bytes, uint32_t len, strbuf *out);
#endif

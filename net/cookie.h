#ifndef COOKIE_H
#define COOKIE_H
#include "../core/ds.h"
#include "url.h"
#include <stdint.h>

typedef struct {
    strbuf name,value,domain,path;
    uint64_t expires;
    uint8_t secure,http_only,same_site;
} cookie;

typedef struct { vec cookies; uint64_t now; } cookie_jar;

void cookie_jar_init(cookie_jar*j);
void cookie_jar_free(cookie_jar*j);
int cookie_parse_set_cookie(cookie* c,const char*header,const char*default_domain,const char*default_path);
int cookie_jar_set(cookie_jar*j,const cookie*c);
int cookie_jar_build_header(const cookie_jar*j,const url*u,uint8_t is_https,strbuf*out);
void cookie_free(cookie*c);
int cookie_store(cookie_jar*j,const char*header,const char*host,const char*path,int https,int script,uint64_t now_s);
void cookie_header(const cookie_jar*j,const char*host,const char*path,int https,int script,uint64_t now_s,strbuf*out);
#endif

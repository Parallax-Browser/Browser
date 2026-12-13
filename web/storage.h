#ifndef WEB_STORAGE_H
#define WEB_STORAGE_H
#include "../core/ds.h"
#include <stdint.h>

typedef struct {
    strbuf key,value;
} web_storage_entry;

typedef struct web_storage {
    vec entries;
    uint32_t quota_bytes;
    uint32_t used_bytes;
} web_storage;

typedef struct {
    uint32_t key_id,value_id;
    uint32_t old_value_id,new_value_id;
} web_storage_change;

void web_storage_init(web_storage*s,uint32_t quota_bytes);
void web_storage_free(web_storage*s);
uint32_t web_storage_length(const web_storage*s);
const char*web_storage_key(const web_storage*s,uint32_t index);
const char*web_storage_get(const web_storage*s,const char*key);
int web_storage_set(web_storage*s,const char*key,const char*value,web_storage_change*out);
int web_storage_remove(web_storage*s,const char*key,web_storage_change*out);
void web_storage_clear(web_storage*s);
#endif

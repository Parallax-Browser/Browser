#include "storage.h"
#include <string.h>

void web_storage_init(web_storage*s,uint32_t quota){
    if(!s)return;
    memset(s,0,sizeof* s);
    vec_init(&s->entries,MEM_JS);
    s->quota_bytes=quota?quota:5u*1024u*1024u;
}
void web_storage_free(web_storage*s){
    if(!s)return;
    for(uint32_t i=0;i<s->entries.len;i++){
        web_storage_entry*e=vec_at(&s->entries,sizeof(web_storage_entry),i);
        strbuf_free(&e->key);strbuf_free(&e->value);
    }
    vec_free(&s->entries,sizeof(web_storage_entry));s->used_bytes=0;
}
uint32_t web_storage_length(const web_storage*s){return s?s->entries.len:0;}
const char*web_storage_key(const web_storage*s,uint32_t i){
    if(!s||i>=s->entries.len)return 0;
    web_storage_entry*e=vec_at(&s->entries,sizeof(web_storage_entry),i);
    return strbuf_cstr(&e->key);
}
const char*web_storage_get(const web_storage*s,const char*k){
    if(!s||!k)return 0;
    for(uint32_t i=0;i<s->entries.len;i++){
        web_storage_entry*e=vec_at(&s->entries,sizeof(web_storage_entry),i);
        if(!strcmp(strbuf_cstr(&e->key),k))return strbuf_cstr(&e->value);
    }
    return 0;
}
static web_storage_entry*storage_find(web_storage*s,const char*k){
    if(!s||!k)return 0;
    for(uint32_t i=0;i<s->entries.len;i++){
        web_storage_entry*e=vec_at(&s->entries,sizeof(web_storage_entry),i);
        if(!strcmp(strbuf_cstr(&e->key),k))return e;
    }
    return 0;
}
int web_storage_set(web_storage*s,const char*k,const char*v,web_storage_change*out){
    if(!s||!k||!v)return 0;
    uint32_t kn=(uint32_t)strlen(k),vn=(uint32_t)strlen(v);
    web_storage_entry*e=storage_find(s,k);
    if(e){
        uint32_t old=e->value.len,new_bytes=s->used_bytes-old+vn;
        if(s->quota_bytes&&new_bytes>s->quota_bytes)return 0;
        if(out){out->key_id=0;out->old_value_id=old;out->new_value_id=vn;}
        s->used_bytes=new_bytes;
        strbuf_truncate(&e->value,0);strbuf_append(&e->value,v,vn);return 1;
    }
    if(s->quota_bytes&&s->used_bytes+kn+vn>s->quota_bytes)return 0;
    e=vec_push(&s->entries,sizeof(web_storage_entry));if(!e)return 0;
    strbuf_init(&e->key,MEM_JS);strbuf_init(&e->value,MEM_JS);
    strbuf_append(&e->key,k,kn);strbuf_append(&e->value,v,vn);
    s->used_bytes+=kn+vn;
    if(out){out->key_id=kn;out->old_value_id=0;out->new_value_id=vn;}
    return 1;
}
int web_storage_remove(web_storage*s,const char*k,web_storage_change*out){
    if(!s||!k)return 0;
    for(uint32_t i=0;i<s->entries.len;i++){
        web_storage_entry*e=vec_at(&s->entries,sizeof(web_storage_entry),i);
        if(!strcmp(strbuf_cstr(&e->key),k)){
            uint32_t freed=e->key.len+e->value.len;
            if(out){out->key_id=e->key.len;out->old_value_id=e->value.len;out->new_value_id=0;}
            strbuf_free(&e->key);strbuf_free(&e->value);
            if(i+1<s->entries.len){
                memmove((uint8_t*)s->entries.data+i*sizeof(web_storage_entry),
                        (uint8_t*)s->entries.data+(i+1)*sizeof(web_storage_entry),
                        (size_t)(s->entries.len-i-1)*sizeof(web_storage_entry));
            }
            s->entries.len--;if(s->used_bytes>=freed)s->used_bytes-=freed;
            return 1;
        }
    }
    return 0;
}
void web_storage_clear(web_storage*s){
    if(!s)return;
    for(uint32_t i=0;i<s->entries.len;i++){
        web_storage_entry*e=vec_at(&s->entries,sizeof(web_storage_entry),i);
        strbuf_free(&e->key);strbuf_free(&e->value);
    }
    s->entries.len=0;s->used_bytes=0;
}

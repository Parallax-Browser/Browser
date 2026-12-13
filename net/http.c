#include "http.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

void http_response_init(http_response*r){
    if(!r)return;
    memset(r,0,sizeof*r);
    strbuf_init(&r->reason,MEM_NET);
    strbuf_init(&r->body,MEM_NET);strbuf_init(&r->location,MEM_NET);
    strbuf_init(&r->content_type,MEM_NET);vec_init(&r->headers,MEM_NET);
}
static void header_free(http_header*h){strbuf_free(&h->name);strbuf_free(&h->value);}
void http_response_free(http_response*r){
    if(!r)return;
    for(uint32_t i=0;i<r->headers.len;i++)header_free(vec_at(&r->headers,sizeof(http_header),i));
    vec_free(&r->headers,sizeof(http_header));strbuf_free(&r->reason);strbuf_free(&r->body);
    strbuf_free(&r->location);strbuf_free(&r->content_type);
}
static int line_end(const uint8_t*b,uint32_t i,uint32_t len,uint32_t*e){
    for(;i+1<len;i++)if(b[i]=='\r'&&b[i+1]=='\n'){*e=i;return 1;}
    *e=len;return i+1>=len?1:0;
}
const char*http_response_header(const http_response*r,const char*name){
    if(!r||!name)return 0;
    for(uint32_t i=0;i<r->headers.len;i++){
        http_header*h=vec_at(&r->headers,sizeof(http_header),i);
        if(!strcasecmp(strbuf_cstr(&h->name),name))return strbuf_cstr(&h->value);
    }
    return 0;
}
int http_chunked_decode(const uint8_t*bytes,uint32_t len,strbuf*out){
    if(!bytes||!out)return 0;
    uint32_t pos=0;
    while(pos<len){
        uint32_t line=pos;
        while(line+1<len&&!(bytes[line]=='\r'&&bytes[line+1]=='\n'))line++;
        if(line+1>=len)return 0;
        char hex[16];uint32_t hn=line-pos;if(hn>=sizeof hex)hn=sizeof hex-1;
        memcpy(hex,bytes+pos,hn);hex[hn]=0;
        char*end=0;unsigned long size=strtoul(hex,&end,16);if(end==hex)return 0;
        pos=line+2;if(size==0)return pos<=len;
        if((uint64_t)pos+size>len)return 0;
        strbuf_append(out,bytes+pos,(uint32_t)size);pos+=(uint32_t)size;
        if(pos+2<=len&&bytes[pos]=='\r'&&bytes[pos+1]=='\n')pos+=2;
    }
    return 1;
}
int http_response_parse(http_response*r,const uint8_t*bytes,uint32_t len){
    if(!r||!bytes)return 0;
    uint32_t i=0,e=0;
    if(!line_end(bytes,0,len,&e))return 0;
    if(e<12||memcmp(bytes,"HTTP/",5)!=0)return 0;
    char status[6]={0};uint32_t si=9;
    while(si<e&&(bytes[si]==' '||bytes[si]=='\t'))si++;
    uint32_t sn=0;while(si+sn<e&&bytes[si+sn]>='0'&&bytes[si+sn]<='9'&&sn<5)status[sn]=(char)bytes[si+sn],sn++;
    r->status=(uint16_t)strtoul(status,0,10);
    while(si+sn<e&&(bytes[si+sn]==' '||bytes[si+sn]=='\t'))sn++;
    const uint8_t*sp=bytes+si+sn;if(sp<bytes+e)strbuf_append(&r->reason,sp,(uint32_t)((bytes+e)-sp));
    i=e+2;
    while(i<len){
        if(!line_end(bytes,i,len,&e))return 0;
        if(e==i)break;
        const uint8_t*colon=bytes+i;while(colon<bytes+e&&*colon!=':')colon++;
        if(colon==bytes+e)return 0;
        http_header*h=vec_push(&r->headers,sizeof(http_header));if(!h)return 0;
        strbuf_init(&h->name,MEM_NET);strbuf_init(&h->value,MEM_NET);
        strbuf_append(&h->name,bytes+i,(uint32_t)(colon-(bytes+i)));
        uint32_t vs=(uint32_t)((colon+1)-(bytes+i));while(i+vs<e&&(bytes[i+vs]==' '||bytes[i+vs]=='\t'))vs++;
        strbuf_append(&h->value,bytes+i+vs,(uint32_t)(e-(i+vs)));
        const char*n=strbuf_cstr(&h->name);const char*v=strbuf_cstr(&h->value);
        if(!strcasecmp(n,"content-length"))r->content_length=(uint32_t)strtoul(v,0,10);
        if(!strcasecmp(n,"transfer-encoding")&&strstr(v,"chunked"))r->chunked=1;
        if(!strcasecmp(n,"location"))strbuf_append(&r->location,v,(uint32_t)strlen(v));
        if(!strcasecmp(n,"content-type"))strbuf_append(&r->content_type,v,(uint32_t)strlen(v));
        if(!strcasecmp(n,"connection")&&!strcasecmp(v,"keep-alive"))r->keep_alive=1;
        i=e+2;
    }
    i=e+2;
    if(r->chunked)return http_chunked_decode(bytes+i,len-i,&r->body);
    if(r->content_length){
        if(r->content_length>len-i)return 0;
        strbuf_append(&r->body,bytes+i,r->content_length);
    }else if(i<len)strbuf_append(&r->body,bytes+i,len-i);
    return 1;
}
int http_request_build(const char*method,const char*path,const char*host,const char*headers,strbuf*out){
    if(!method||!path||!host||!out)return 0;
    strbuf_append(out,method,(uint32_t)strlen(method));strbuf_append_cstr(out," ");
    strbuf_append_cstr(out,path);strbuf_append_cstr(out," HTTP/1.1\r\nHost: ");
    strbuf_append_cstr(out,host);strbuf_append_cstr(out,"\r\nConnection: keep-alive\r\n");
    if(headers)strbuf_append_cstr(out,headers);
    strbuf_append_cstr(out,"\r\n");
    return 1;
}

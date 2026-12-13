#define _POSIX_C_SOURCE 200809L
#include "cookie.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>

static void trim_chr(char*s){
    char*p=s;while(*p&&(*p==' '||*p=='\t'))p++;
    if(p!=s)memmove(s,p,strlen(p)+1);
    size_t n=strlen(s);while(n&&((s[n-1]==' '||s[n-1]=='\t'||s[n-1]=='\r'||s[n-1]=='\n')))s[--n]=0;
}
void cookie_jar_init(cookie_jar*j){if(j){vec_init(&j->cookies,MEM_NET);j->now=0;}}
void cookie_free(cookie*c){if(!c)return;strbuf_free(&c->name);strbuf_free(&c->value);strbuf_free(&c->domain);strbuf_free(&c->path);}
void cookie_jar_free(cookie_jar*j){
    if(!j)return;
    for(uint32_t i=0;i<j->cookies.len;i++)cookie_free(vec_at(&j->cookies,sizeof(cookie),i));
    vec_free(&j->cookies,sizeof(cookie));
}
int cookie_parse_set_cookie(cookie*c,const char*h,const char*domain,const char*path){
    if(!c||!h)return 0;
    memset(c,0,sizeof* c);strbuf_init(&c->name,MEM_NET);strbuf_init(&c->value,MEM_NET);
    strbuf_init(&c->domain,MEM_NET);strbuf_init(&c->path,MEM_NET);
    if(domain)strbuf_append_cstr(&c->domain,domain);
    if(path)strbuf_append_cstr(&c->path,path);else strbuf_append_cstr(&c->path,"/");
    char*copy=(char*)mem_region(MEM_NET,(uint32_t)strlen(h)+1);
    if(!copy)return 0;
    strcpy(copy,h);
    char*save=0,*part=strtok_r(copy,";", &save);
    if(part){
        char*eq=strchr(part,'=');if(!eq){mem_region_free(MEM_NET,copy,(uint32_t)strlen(h)+1);cookie_free(c);return 0;}
        *eq=0;trim_chr(part);trim_chr(eq+1);
        strbuf_append_cstr(&c->name,part);strbuf_append_cstr(&c->value,eq+1);
    }
    while((part=strtok_r(0,";",&save))){
        trim_chr(part);char*eq=strchr(part,'=');
        if(eq)*eq++=0;
        for(char*p=part;*p;p++)*p=(char)tolower((unsigned char)*p);
        if(!strcmp(part,"secure"))c->secure=1;
        else if(!strcmp(part,"httponly"))c->http_only=1;
        else if(!strcmp(part,"domain")&&eq){trim_chr(eq);strbuf_truncate(&c->domain,0);strbuf_append_cstr(&c->domain,eq);}
        else if(!strcmp(part,"path")&&eq){trim_chr(eq);strbuf_truncate(&c->path,0);strbuf_append_cstr(&c->path,eq);}
        else if(!strcmp(part,"samesite")&&eq){trim_chr(eq);for(char*p=eq;*p;p++)*p=(char)tolower((unsigned char)*p);c->same_site=!strcmp(eq,"strict")?2:1;}
        else if(!strcmp(part,"max-age")&&eq)c->expires=strtoull(eq,0,10);
    }
    mem_region_free(MEM_NET,copy,(uint32_t)strlen(h)+1);
    return c->name.len!=0;
}
int cookie_jar_set(cookie_jar*j,const cookie*c){
    if(!j||!c)return 0;
    for(uint32_t i=0;i<j->cookies.len;i++){
        cookie*x=vec_at(&j->cookies,sizeof(cookie),i);
        if(!strcmp(strbuf_cstr(&x->name),strbuf_cstr(&c->name))&&!strcmp(strbuf_cstr(&x->domain),strbuf_cstr(&c->domain))){
            strbuf_truncate(&x->value,0);strbuf_append(&x->value,strbuf_cstr(&c->value),c->value.len);
            x->secure=c->secure;x->http_only=c->http_only;x->same_site=c->same_site;x->expires=c->expires;
            return 1;
        }
    }
    cookie*n=vec_push(&j->cookies,sizeof(cookie));if(!n)return 0;
    memset(n,0,sizeof* n);strbuf_init(&n->name,MEM_NET);strbuf_init(&n->value,MEM_NET);
    strbuf_init(&n->domain,MEM_NET);strbuf_init(&n->path,MEM_NET);
    strbuf_append(&n->name,strbuf_cstr(&c->name),c->name.len);strbuf_append(&n->value,strbuf_cstr(&c->value),c->value.len);
    strbuf_append(&n->domain,strbuf_cstr(&c->domain),c->domain.len);strbuf_append(&n->path,strbuf_cstr(&c->path),c->path.len);
    n->secure=c->secure;n->http_only=c->http_only;n->same_site=c->same_site;n->expires=c->expires;
    return 1;
}
int cookie_jar_build_header(const cookie_jar*j,const url*u,uint8_t is_https,strbuf*out){
    if(!j||!u||!out)return 0;
    int first=1;
    const char*host=strbuf_cstr(&u->host);
    const char*path=strbuf_cstr(&u->path);
    for(uint32_t i=0;i<j->cookies.len;i++){
        cookie*c=vec_at(&j->cookies,sizeof(cookie),i);
        if(c->secure&&!is_https)continue;
        const char*d=strbuf_cstr(&c->domain);
        if(d[0]&&strcmp(d,host)&&!(d[0]=='.'&&strstr(host,d+1)))continue;
        const char*p=strbuf_cstr(&c->path);if(strncmp(path,p,strlen(p)))continue;
        if(!first)strbuf_append_cstr(out,"; ");
        strbuf_append(out,strbuf_cstr(&c->name),c->name.len);strbuf_append_cstr(out,"=");
        strbuf_append(out,strbuf_cstr(&c->value),c->value.len);first=0;
    }
    return 1;
}

static int domain_matches(const char*host,const char*dom){
    size_t h=strlen(host),d=strlen(dom);if(!strcasecmp(host,dom))return 1;
    return h>d&&host[h-d-1]=='.'&&!strcasecmp(host+h-d,dom);
}
static int is_ip(const char*h){ if(strchr(h,':'))return 1; for(;*h;h++)if(!isdigit((unsigned char)*h)&&*h!='.')return 0; return 1; }
static uint64_t parse_date(const char*s){
    static const char*mon="janfebmaraprmayjunjulaugsepoctnovdec";
    int day=0,month=0,year=0,hh=0,mm=0,ss=0,have_t=0;
    while(*s){
        while(*s&&!isalnum((unsigned char)*s))s++;
        char tok[16];int n=0;while(*s&&(isalnum((unsigned char)*s)||*s==':')){if(n<15)tok[n++]=(char)tolower((unsigned char)*s);s++;}tok[n]=0;
        if(!n)break;
        if(!have_t&&strchr(tok,':')){if(sscanf(tok,"%d:%d:%d",&hh,&mm,&ss)==3)have_t=1;}
        else if(isdigit((unsigned char)tok[0])){int v=atoi(tok);if(!day&&n<=2)day=v;else if(!year)year=v;}
        else if(!month&&n>=3){tok[3]=0;const char*m=strstr(mon,tok);if(m&&(m-mon)%3==0)month=(int)(m-mon)/3+1;}
    }
    if(year<70)year+=2000;else if(year<100)year+=1900;
    if(!have_t||day<1||day>31||!month||year<1970||year>9999||hh>23||mm>59||ss>60)return 0;
    int y=year-(month<=2),era=y/400,yoe=y-era*400,doy=(153*(month+(month>2?-3:9))+2)/5+day-1,doe=yoe*365+yoe/4-yoe/100+doy;
    long long days=(long long)era*146097+doe-719468;
    return days<0?1:(uint64_t)days*86400+(uint64_t)(hh*3600+mm*60+ss)+1;
}
static void drop_at(cookie_jar*j,uint32_t i){
    cookie*c=vec_at(&j->cookies,sizeof(cookie),i);cookie_free(c);
    if(i+1<j->cookies.len)memmove(c,vec_at(&j->cookies,sizeof(cookie),i+1),sizeof(cookie)*(j->cookies.len-i-1));
    j->cookies.len--;
}
int cookie_store(cookie_jar*j,const char*header,const char*host,const char*path,int https,int script,uint64_t now_s){
    if(!j||!header||!host||strlen(header)>4096)return 0;
    char buf[4097];snprintf(buf,sizeof buf,"%s",header);
    char*semi=strchr(buf,';');char*attrs=semi?semi+1:0;if(semi)*semi=0;
    char*eq=strchr(buf,'=');if(!eq)return 0;*eq=0;trim_chr(buf);trim_chr(eq+1);if(!buf[0])return 0;
    char dom[256],pth[1024];snprintf(dom,sizeof dom,"%s",host);
    { const char*slash=path&&path[0]=='/'?strrchr(path,'/'):0; int n=slash&&slash!=path?(int)(slash-path):1; snprintf(pth,sizeof pth,"%.*s",n,slash?path:"/"); }
    int secure=0,http_only=0,host_only=1,dead=0,have_max_age=0;uint64_t expires=0;
    for(char*a=attrs;a&&*a;){
        char*n=strchr(a,';');if(n)*n++=0;
        char*v=strchr(a,'=');if(v){*v++=0;trim_chr(v);}trim_chr(a);
        if(!strcasecmp(a,"secure"))secure=1;
        else if(!strcasecmp(a,"httponly"))http_only=1;
        else if(!strcasecmp(a,"path")&&v&&v[0]=='/')snprintf(pth,sizeof pth,"%s",v);
        else if(!strcasecmp(a,"domain")&&v&&*v){
            const char*d=v[0]=='.'?v+1:v;
            if(!domain_matches(host,d)||(strcasecmp(host,d)&&(!strchr(d,'.')||is_ip(host))))return 0;
            if(strchr(d,'.')&&!is_ip(host)){snprintf(dom,sizeof dom,"%s",d);host_only=0;}
        }
        else if(!strcasecmp(a,"max-age")&&v){long long s=strtoll(v,0,10);have_max_age=1;if(s<=0)dead=1;else expires=now_s+(uint64_t)(s>1000000000LL?1000000000LL:s);}
        else if(!strcasecmp(a,"expires")&&v&&!have_max_age){uint64_t t=parse_date(v);if(t){if(t<=now_s)dead=1;else expires=t;}}
        a=n;
    }
    if(script&&http_only)return 0;
    if(secure&&!https)return 0;
    char full[258];snprintf(full,sizeof full,"%s%s",host_only?"":".",dom);
    for(uint32_t i=0;i<j->cookies.len;i++){
        cookie*c=vec_at(&j->cookies,sizeof(cookie),i);
        if(!strcmp(strbuf_cstr(&c->name),buf)&&!strcasecmp(strbuf_cstr(&c->domain),full)&&!strcmp(strbuf_cstr(&c->path),pth)){
            if(script&&c->http_only)return 0;
            drop_at(j,i);break;
        }
    }
    if(dead)return 1;
    if(j->cookies.len>=300)drop_at(j,0);
    cookie*n=vec_push(&j->cookies,sizeof(cookie));if(!n)return 0;
    memset(n,0,sizeof*n);strbuf_init(&n->name,MEM_NET);strbuf_init(&n->value,MEM_NET);strbuf_init(&n->domain,MEM_NET);strbuf_init(&n->path,MEM_NET);
    strbuf_append_cstr(&n->name,buf);strbuf_append_cstr(&n->value,eq+1);strbuf_append_cstr(&n->domain,full);strbuf_append_cstr(&n->path,pth);
    n->secure=(uint8_t)secure;n->http_only=(uint8_t)http_only;n->expires=expires;
    return 1;
}
void cookie_header(const cookie_jar*j,const char*host,const char*path,int https,int script,uint64_t now_s,strbuf*out){
    if(!j||!host||!out)return;
    if(!path||!*path)path="/";
    int first=1;
    size_t longest=0;for(uint32_t i=0;i<j->cookies.len;i++){cookie*c=vec_at(&j->cookies,sizeof(cookie),i);if(c->path.len>longest)longest=c->path.len;}
    for(size_t want=longest+1;want-->0;)
    for(uint32_t i=0;i<j->cookies.len;i++){
        cookie*c=vec_at(&j->cookies,sizeof(cookie),i);
        if(c->path.len!=want)continue;
        if((c->secure&&!https)||(script&&c->http_only)||(c->expires&&c->expires<=now_s))continue;
        const char*d=strbuf_cstr(&c->domain);
        if(d[0]=='.'?!domain_matches(host,d+1):strcasecmp(host,d)!=0)continue;
        const char*p=strbuf_cstr(&c->path);size_t l=strlen(p);
        if(strncmp(path,p,l)||(path[l]&&path[l]!='/'&&(!l||p[l-1]!='/')))continue;
        if(!first)strbuf_append_cstr(out,"; ");
        strbuf_append_cstr(out,strbuf_cstr(&c->name));strbuf_append_cstr(out,"=");strbuf_append_cstr(out,strbuf_cstr(&c->value));first=0;
    }
}

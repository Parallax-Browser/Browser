#include "events.h"
#include <string.h>

int dom_events_init(dom_document*d){
    if(!d)return 0;
    vec_init(&d->events,MEM_DOM);
    return 1;
}
void dom_events_free(dom_document*d){
    if(d)vec_free(&d->events,sizeof(dom_listener));
}
int dom_add_event_listener(dom_document*d,uint32_t target,const char*type,
                           dom_event_callback callback,void*user,
                           uint8_t capture,uint8_t once,uint8_t passive){
    if(!d||!type||!callback)return 0;
    dom_listener*l=vec_push(&d->events,sizeof(dom_listener));if(!l)return 0;
    memset(l,0,sizeof* l);
    l->target=target;l->type=atom_intern(&d->names,type,(uint32_t)strlen(type));
    l->callback=callback;l->user=user;l->capture=capture;l->once=once;l->passive=passive;
    return l->type!=0;
}
void dom_remove_event_listener(dom_document*d,uint32_t target,const char*type,
                               dom_event_callback callback){
    if(!d||!type)return;
    uint32_t id=atom_intern(&d->names,type,(uint32_t)strlen(type));
    for(uint32_t i=0;i<d->events.len;i++){
        dom_listener*l=vec_at(&d->events,sizeof(dom_listener),i);
        if(l->target==target&&l->type==id&&l->callback==callback)l->removed=1;
    }
}
uint32_t dom_dispatch_event(dom_document*d,uint32_t target,const char*type,
                            uint8_t bubbles,uint8_t cancelable){
    if(!d||!target||!type)return 0;
    (void)cancelable;
    uint32_t id=atom_intern(&d->names,type,(uint32_t)strlen(type));
    uint32_t path[64],count=0;
    for(uint32_t n=target;n&&count<64;n=dom_parent(d,n))path[count++]=n;
    uint32_t called=0;
    if(count){
        for(uint32_t i=count;i>0;i--){
            uint32_t node=path[i-1];
            for(uint32_t k=0;k<d->events.len;k++){
                dom_listener*l=vec_at(&d->events,sizeof(dom_listener),k);
                if(!l||l->removed||l->target!=node||l->type!=id||!l->capture)continue;
                l->callback(d,target,type,l->user);called++;
                if(l->once)l->removed=1;
            }
        }
    }
    for(uint32_t k=0;k<d->events.len;k++){
        dom_listener*l=vec_at(&d->events,sizeof(dom_listener),k);
        if(!l||l->removed||l->target!=target||l->type!=id||l->capture)continue;
        l->callback(d,target,type,l->user);called++;
        if(l->once)l->removed=1;
    }
    if(bubbles){
        for(uint32_t i=1;i<count;i++){
            uint32_t node=path[i];
            for(uint32_t k=0;k<d->events.len;k++){
                dom_listener*l=vec_at(&d->events,sizeof(dom_listener),k);
                if(!l||l->removed||l->target!=node||l->type!=id||l->capture)continue;
                l->callback(d,target,type,l->user);called++;
                if(l->once)l->removed=1;
            }
        }
    }
    return called;
}

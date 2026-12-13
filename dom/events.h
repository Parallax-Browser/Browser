#ifndef DOM_EVENTS_H
#define DOM_EVENTS_H
#include "dom.h"

typedef void (*dom_event_callback)(dom_document *d, uint32_t target, const char *type, void *user);
typedef struct {
    uint32_t target;
    uint32_t type;
    dom_event_callback callback;
    void *user;
    uint8_t capture, once, passive, removed;
} dom_listener;

int dom_events_init(dom_document *d);
void dom_events_free(dom_document *d);
int dom_add_event_listener(dom_document *d, uint32_t target, const char *type,
                           dom_event_callback callback, void *user,
                           uint8_t capture, uint8_t once, uint8_t passive);
void dom_remove_event_listener(dom_document *d, uint32_t target, const char *type,
                               dom_event_callback callback);
uint32_t dom_dispatch_event(dom_document *d, uint32_t target, const char *type,
                            uint8_t bubbles, uint8_t cancelable);
#endif

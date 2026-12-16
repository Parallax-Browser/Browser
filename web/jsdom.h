#ifndef JSDOM_H
#define JSDOM_H
#include "../js/es3.h"
#include "../dom/dom.h"
#include "../embed/page.h"

typedef struct { uint32_t node; jstr *type; jv fn; int capture; int ie; int once, passive; jv signal; } jlisten;
typedef struct { int id; double due; double interval; jv fn; jstr *code; int dead; int raf; uint32_t img; int xhr; uint32_t script; void *job; } jtimer;

#define JSX_NIFACE 96
typedef struct jsctx {
    page *pg; JS *J; dom_document *d;
    jobj **wrap; uint32_t nwrap;
    int builtins_marked; int node_fd, node_pid; char *node_buf; size_t node_len, node_cap;
    jobj *proto_node, *proto_list, *proto_style, *proto_event, *proto_xhr, *proto_tokens, *proto_storage, *proto_canvas2d;
    uint32_t ce_seen; int ce_sync;
    int geo_obs, geo_pending, scroll_dirty;
    int motion;
    struct lcache { int kind; uint32_t root; uint32_t ver; char name[64]; vec v; int used; } lc[4]; unsigned lc_next; vec muts; vec named; uint32_t named_ver; int named_ok; int script_seq; int in_passive;
    int key_ch;
    vec unrefl;
    vec files;
    vec newscripts;
    jobj *iface[JSX_NIFACE];
    jobj *window, *document, *location, *navigator, *history, *screen;
    vec listeners, timers; int next_timer; double now_ms;
    strbuf wbuf; int in_script; uint32_t cur_script;
    jv cur_event; int have_event;
    int halted; int nscripts; int no_catch_up;    char *focus_val; int pending_nav; char nav_url[1024]; int nav_replace; char nav_target[64];
    char err[256];
    uint32_t focus;
    uint32_t caret, anchor;
    int ready;
    int nav_delta; int scroll_x, scroll_y;
    vec origs;
    jstr **atoms; uint32_t natoms;
    jstr *wk[16];
    struct { jstr *key; int code; uint32_t unrefl; } *hash; uint32_t hcap;
} jsctx;

typedef struct { jstr *key; uint32_t atom, next; char tag[12]; } jsx_unrefl;
jsctx *jsx_new(page *p);
int jsx_animating(const jsctx *X);
void   jsx_free(jsctx *X);
void   jsx_parser_script(jsctx *X, uint32_t script, strbuf *written);
void   jsx_parser_done(jsctx *X);
void   jsx_fire_load(jsctx *X);
int    jsx_tick(jsctx *X, double now_ms);
int    jsx_dispatch(jsctx *X, uint32_t node, const char *type, double x, double y, int button, int key, int mods);
int    jsx_has_pending_timers(const jsctx *X);
int    jsx_named(jsctx *X, const char *name, jv *out);
void   jsx_set_attr(jsctx *X, uint32_t node, const char *name, const char *value);
void   jsx_remove_attr(jsctx *X, uint32_t node, const char *name);
double jsx_next_timer_ms(const jsctx *X);
jobj *jsx_wrap(jsctx *X, uint32_t node);
void  jsx_init_xhr(jsctx *X, jobj *global);
void  jsx_queue_xhr(jsctx *X, jobj *o, int seq);
void  jsx_xhr_perform(jsctx *X, jobj *o, int seq, void *job);
void *jsx_xhr_begin(jsctx *X, jobj *o, int seq);
void  jsx_run_scripts(jsctx *X);
void  jsx_queue_img(jsctx *X, uint32_t node);
void  jsx_init_interfaces(jsctx *X, jobj *global);
uint32_t jsx_node_of(jsctx *X, jv v);
void jsx_init_window(jsctx *X);
void jsx_init_html5(jsctx *X);
jv   jsx_classlist(jsctx *X, uint32_t node);
int  jsx_err_dom(JS *J, const char *name);
jv   jsx_dataset(jsctx *X, uint32_t node);
void jsx_ce_flush(jsctx *X);
void jsx_geometry(jsctx *X);
void jsx_motion_event(jsctx *X, uint32_t node, const char *type, const char *name, double seconds);
void page_motion_arm(struct page *p);
void jsx_unreflect(jsctx *X, jstr *key, const char *tag);
int  jsx_insert_node(jsctx *X, uint32_t parent, uint32_t child, uint32_t before);
void jsx_fire_popstate(jsctx *X, const char *state_json);
void jsx_fire_resize(jsctx *X);
void jsx_define_value(jsctx *X, jobj *nat);
void jsx_message(jsctx *X, const char *json, const char *origin, uint32_t node);
void jsx_fire_hashchange(jsctx *X, const char *old_url, const char *new_url);
void jsx_init_dom(jsctx *X);
void jsx_init_canvas(jsctx *X);
void jsx_canvas_methods(jsctx *X, jobj *o);
void jsx_canvas_finalize(jobj *o);
void jsx_mark(JS *J);
int  jsx_node_event_put(jsctx *X, uint32_t node, const char *evname, jv fn);
jv   jsx_node_event_get(jsctx *X, uint32_t node, const char *evname);
int  jsx_add_listener(jsctx *X, uint32_t node, jstr *type, jv fn, int capture, int ie);
int  jsx_listen(jsctx *X, uint32_t node, jv type, jv fn, jv options);
int  jsx_unlisten(jsctx *X, uint32_t node, jv type, jv fn, jv options);
int  jsx_remove_listener(jsctx *X, uint32_t node, jstr *type, jv fn, int capture, int ie);
int  jsx_dispatch_event_obj(jsctx *X, uint32_t node, jobj *ev);
jobj *jsx_make_event(jsctx *X, const char *type, int bubbles, int cancelable);
void js_gc_mark(JS *J, jv v);
char *jsx_tostr(jsctx *X, jv v, uint32_t *len);
jstr *jsx_s(jsctx *X, const char *s);
int  jsx_form_data(jsctx *X, uint32_t form, uint32_t submitter, const char *boundary, strbuf *out);
void jsx_form_reset(jsctx *X, uint32_t form);
void jsx_drop_attr_handler(jsctx *X, uint32_t node, const char *attrname);
void jsx_eval(jsctx *X, const char *src, uint32_t len, const char *what);
char *jsx_control_get(jsctx *X, uint32_t node);
void  jsx_control_set(jsctx *X, uint32_t node, const char *value);
int   jsx_select_step(jsctx *X, uint32_t node, int delta);
int   jsx_field_sel(jsctx *X, uint32_t node, uint32_t *caret, uint32_t *anchor);
void  jsx_field_set_sel(jsctx *X, uint32_t caret, uint32_t anchor);
char *jsx_field_selected(jsctx *X, int cut);
void  jsx_file_choose(jsctx *X, uint32_t node, const char *path);
const char *jsx_file_name(jsctx *X, uint32_t node);
void  jsx_files_free(jsctx *X);
void  jsx_list_click(jsctx *X, uint32_t node, int row, int mods);
int   jsx_select_info(jsctx *X, uint32_t node, int *current);
int   jsx_select_label(jsctx *X, uint32_t node, int i, char *out, int cap);
void  jsx_select_pick(jsctx *X, uint32_t node, int i);
uint32_t jsx_focusable_ancestor(jsctx *X, uint32_t node);
void  jsx_set_focus(jsctx *X, uint32_t node);
int   jsx_key(jsctx *X, int keycode, int ch, int mods, int down);
#endif

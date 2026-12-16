#ifndef PARALLAX_H
#define PARALLAX_H
#include <stddef.h>
#include <stdint.h>

#define PLX_API_VERSION 2

typedef struct plx_view plx_view;

typedef struct {
    int width, height;
    int no_javascript, no_images;
    int bridge_for_any_page;
    int disable_cors, allow_mixed_content;
    int keyboard;
    const char *user_agent;
    void *user;
    void (*on_message)(void *user, plx_view *view, const char *json);
    void (*on_alert)(void *user, plx_view *view, const char *text);
    int (*allow_navigation)(void *user, plx_view *view, const char *url);
    int (*allow_request)(void *user, plx_view *view, const char *url);
} plx_config;

typedef const char *(*plx_function)(void *user, plx_view *view, const char *args_json);

enum { PLX_KEYBOARD_AUTO = 0, PLX_KEYBOARD_ON = 1, PLX_KEYBOARD_OFF = -1 };
enum { PLX_DOCUMENT_END, PLX_DOCUMENT_START };
enum { PLX_POINTER_MOVE, PLX_POINTER_DOWN, PLX_POINTER_UP };
enum { PLX_MOD_SHIFT = 1, PLX_MOD_CTRL = 2, PLX_MOD_ALT = 4, PLX_MOD_META = 8 };

void plx_set_zoom(float zoom);
plx_view *plx_create(const plx_config *config);
void plx_destroy(plx_view *view);

int plx_load_html(plx_view *view, const char *html, size_t length, const char *base_url);
int plx_load_url(plx_view *view, const char *url);
int plx_reload(plx_view *view);
int plx_go(plx_view *view, int delta);
int plx_loading(const plx_view *view);
const char *plx_url(const plx_view *view);
const char *plx_title(plx_view *view);

int plx_update(plx_view *view, double elapsed_ms);
const uint32_t *plx_pixels(const plx_view *view);
int plx_width(const plx_view *view);
int plx_height(const plx_view *view);
int plx_resize(plx_view *view, int width, int height);

void plx_pointer(plx_view *view, int type, int x, int y);
void plx_scroll(plx_view *view, int x, int y, int dx, int dy);
void plx_key(plx_view *view, int keycode, int character, int mods, int down);
void plx_text(plx_view *view, const char *utf8);
int plx_editing(plx_view *view);
int plx_over_link(const plx_view *view);

int plx_eval(plx_view *view, const char *script, char *out, size_t cap);
int plx_bind(plx_view *view, const char *name, plx_function function, void *user);
int plx_post_message(plx_view *view, const char *json);

int plx_keyboard_visible(const plx_view *view);

int plx_block(plx_view *view, const char *url_pattern);
int plx_add_user_script(plx_view *view, const char *source, const char *url_pattern, int run_at);
int plx_audio(plx_view *view, int16_t *stereo_48000, int frames);

void plx_add_entropy(const void *data, size_t length);
void plx_to_yuyv(const uint32_t *pixels, int width, int height, uint32_t *out);

typedef struct {
    int version;
    plx_view *(*create)(const plx_config *);
    void (*destroy)(plx_view *);
    int (*load_html)(plx_view *, const char *, size_t, const char *);
    int (*load_url)(plx_view *, const char *);
    int (*reload)(plx_view *);
    int (*go)(plx_view *, int);
    int (*loading)(const plx_view *);
    const char *(*url)(const plx_view *);
    const char *(*title)(plx_view *);
    int (*update)(plx_view *, double);
    const uint32_t *(*pixels)(const plx_view *);
    int (*width)(const plx_view *);
    int (*height)(const plx_view *);
    int (*resize)(plx_view *, int, int);
    void (*pointer)(plx_view *, int, int, int);
    void (*scroll)(plx_view *, int, int, int, int);
    void (*key)(plx_view *, int, int, int, int);
    void (*text)(plx_view *, const char *);
    int (*editing)(plx_view *);
    int (*over_link)(const plx_view *);
    int (*eval)(plx_view *, const char *, char *, size_t);
    int (*bind)(plx_view *, const char *, plx_function, void *);
    int (*post_message)(plx_view *, const char *);
    void (*add_entropy)(const void *, size_t);
    void (*to_yuyv)(const uint32_t *, int, int, uint32_t *);
    int (*keyboard_visible)(const plx_view *);
    int (*block)(plx_view *, const char *);
    int (*add_user_script)(plx_view *, const char *, const char *, int);
    int (*audio)(plx_view *, int16_t *, int);
} plx_api;

const plx_api *plx_get_api(void);

#endif

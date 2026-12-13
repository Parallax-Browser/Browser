#ifndef ENGINE_H
#define ENGINE_H
#include <stddef.h>
#include <stdint.h>
#define ENGINE_ABI_VERSION 1
typedef enum { PIX_RGB565, PIX_XRGB8888, PIX_RGBA8888, PIX_GRAY8 } engine_pixfmt;
typedef struct {
    uint32_t abi_version;
    size_t   mem_limit;
    engine_pixfmt pixfmt;
    uint8_t  js_enabled, images_enabled, video_enabled;
    const char *locale, *user_agent;
    uint16_t width, height;
} engine_config;
typedef struct engine engine;
typedef struct {
    void *user;
    uint64_t (*now_ms)(void *user);
    void (*present)(void *user, int x, int y, int w, int h, const void *pixels, int stride, engine_pixfmt fmt);
    void (*request_wakeup)(void *user, double ms);
    void (*title_changed)(void *user, const char *title);
    void (*alert)(void *user, const char *msg);
    void (*open_window)(void *user, const char *url, const char *name);
    int  (*confirm)(void *user, const char *msg);
    int  (*prompt)(void *user, const char *msg, const char *def, char *out, int cap);
} engine_host;
enum { ENGINE_POINTER_MOVE, ENGINE_POINTER_DOWN, ENGINE_POINTER_UP };
engine *engine_create(const engine_config *cfg);
int     engine_load_url(engine *e, const char *url);
int     engine_tick(engine *e);
void    engine_resize(engine *e, uint16_t w, uint16_t h);
size_t  engine_mem_used(const engine *e);
void    engine_destroy(engine *e);
void    engine_set_host(engine *e, const engine_host *host);
void    engine_input_pointer(engine *e, int type, int x, int y);
void    engine_input_scroll(engine *e, int dx, int dy);
int     engine_history(engine *e, int delta);
void    engine_input_key(engine *e, int keycode, int ch, int mods, int down);
const char *engine_url(const engine *e);
const char *engine_title(const engine *e);
#endif

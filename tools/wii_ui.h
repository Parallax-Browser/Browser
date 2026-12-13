#ifndef PARALLAX_WII_UI_H
#define PARALLAX_WII_UI_H
#include "../embed/page.h"
#include "../paint/render.h"

typedef struct { int opera_ua, js, images, stats, welcomed; } wui_settings;
typedef struct wui wui;
enum { WUI_CLICK = 1, WUI_BACK, WUI_PAGE_UP, WUI_PAGE_DOWN, WUI_MENU, WUI_ADDRESS, WUI_KEYBOARD, WUI_STATS };

#define WUI_UA_OPERA    "Opera/9.30 (Nintendo Wii; U; ; 3642; en)"
#define WUI_UA_PARALLAX "Mozilla/5.0 (compatible; Parallax)"

wui  *wui_new(int w, int h, const wui_settings *s, void (*save)(const wui_settings *s), void (*yield)(void *ctx), void *ctx);
void  wui_free(wui *u);
void  wui_open(wui *u, const char *url);
void  wui_pointer(wui *u, int x, int y);
void  wui_button(wui *u, int button);
void  wui_scroll(wui *u, int dy);
int   wui_render(wui *u, double ms, int *y0, int *y1);
const canvas *wui_canvas(const wui *u);
int   wui_quit(const wui *u);
int   wui_over_link(const wui *u);
void  wui_tick(wui *u, double ms);
page *wui_page(wui *u);
const char *wui_take_video(wui *u);
void  wui_message(wui *u, const char *m);
#endif

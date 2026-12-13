#include "engine.h"
#include "page.h"
#include "../core/mem.h"
#include "../paint/font.h"
#include "../platform/platform.h"
#include <string.h>
#include <stdio.h>

struct engine {
    engine_config cfg; engine_host host;
    page *pg;
    char url[2048], title[256];
    uint64_t last;
    int pending, repaint, sx, sy;
    uint8_t *fb; size_t fb_len;
};

engine *engine_create(const engine_config *cfg) {
    if (!cfg || cfg->abi_version != ENGINE_ABI_VERSION) return 0;
    engine *e = mem_region(MEM_CORE, sizeof *e); if (!e) return 0;
    memset(e, 0, sizeof *e); e->cfg = *cfg; if (!e->cfg.width) e->cfg.width = 800; if (!e->cfg.height) e->cfg.height = 600;
    return e;
}
void engine_set_host(engine *e, const engine_host *h) { if (e && h) e->host = *h; }
int engine_load_url(engine *e, const char *url) {
    if (!e || !url) return 0;
    size_t n = strlen(url) + 1;
    if (n > sizeof e->url || (e->cfg.mem_limit && mem_total() + n > e->cfg.mem_limit)) return 0;
    memcpy(e->url, url, n); e->pending = 1; return 1;
}
static uint64_t now(engine *e) { return e->host.now_ms ? e->host.now_ms(e->host.user) : plat_now_ms(); }
static int ensure_page(engine *e) {
    if (e->pg) return 1;
    page_opts o; memset(&o, 0, sizeof o); o.images = e->cfg.images_enabled; o.js = e->cfg.js_enabled; o.user_agent = e->cfg.user_agent;
    o.ui = e->host.user; o.on_alert = e->host.alert; o.on_confirm = e->host.confirm; o.on_prompt = e->host.prompt; o.on_open = e->host.open_window;
    e->pg = page_open(&o); if (e->pg) page_set_viewport(e->pg, e->cfg.width, e->cfg.height); return e->pg != 0;
}
static void load(engine *e) {
    if (!ensure_page(e)) return;
    int ok = !strcmp(e->url, "about:blank") ? page_set_html(e->pg, "about:blank", "", 0) : page_load(e->pg, e->url);
    if (!ok) { static const char err[] = "<title>Error</title><h1>Page not loaded</h1><p>The address could not be loaded."; page_set_html(e->pg, "about:blank", err, sizeof err - 1); }
    e->sx = e->sy = 0; e->repaint = 1;
}
static void convert(const uint32_t *src, uint8_t *dst, size_t n, engine_pixfmt f) {
    for (size_t i = 0; i < n; i++) {
        uint32_t c = src[i]; uint8_t r = (uint8_t)(c >> 16), g = (uint8_t)(c >> 8), b = (uint8_t)c;
        switch (f) {
        case PIX_RGB565: { uint16_t v = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)); memcpy(dst + i * 2, &v, 2); break; }
        case PIX_GRAY8: dst[i] = (uint8_t)((r * 77 + g * 150 + b * 29) >> 8); break;
        case PIX_RGBA8888: dst[i * 4] = r; dst[i * 4 + 1] = g; dst[i * 4 + 2] = b; dst[i * 4 + 3] = 255; break;
        default: memcpy(dst + i * 4, &c, 4); break;
        }
    }
}
static void paint(engine *e) {
    if (!e->host.present || !e->pg) return;
    int w = e->cfg.width, h = e->cfg.height, bpp = e->cfg.pixfmt == PIX_RGB565 ? 2 : e->cfg.pixfmt == PIX_GRAY8 ? 1 : 4;
    canvas cv; if (!rd_canvas_init(&cv, w, h)) return; page_render(e->pg, &cv, e->sx, e->sy);
    size_t need = (size_t)w * (size_t)h * (size_t)bpp;
    if (need != e->fb_len) { if (e->fb) mem_region_free(MEM_PAINT, e->fb, e->fb_len); e->fb = mem_region(MEM_PAINT, need); e->fb_len = e->fb ? need : 0; }
    if (e->fb) { convert(cv.px, e->fb, (size_t)w * (size_t)h, e->cfg.pixfmt); e->host.present(e->host.user, 0, 0, w, h, e->fb, w * bpp, e->cfg.pixfmt); }
    rd_canvas_free(&cv);
}
int engine_tick(engine *e) {
    if (!e) return 0;
    int did = 0; uint64_t t = now(e); double ms = e->last ? (double)(t - e->last) : 0; e->last = t;
    if (e->pending) { e->pending = 0; load(e); did = 1; }
    else if (e->pg) {
        if (page_tick(e->pg, ms)) did = 1;
        if (page_pending_url(e->pg, 0)) { if (page_follow(e->pg)) { e->sx = e->sy = 0; } e->repaint = 1; did = 1; }
    }
    if (!e->pg) return did;
    int x, y; page_scroll(e->pg, &x, &y); if (x != e->sx || y != e->sy) { e->sx = x; e->sy = y; e->repaint = 1; }
    if (page_needs_paint(e->pg)) e->repaint = 1;
    if (e->repaint) { e->repaint = 0; page_sync(e->pg); paint(e); did = 1; }
    const char *ti = page_title(e->pg); if (strcmp(ti ? ti : "", e->title)) { snprintf(e->title, sizeof e->title, "%s", ti ? ti : ""); if (e->host.title_changed) e->host.title_changed(e->host.user, e->title); }
    double nx = page_next_timer_ms(e->pg); if (nx >= 0 && e->host.request_wakeup) e->host.request_wakeup(e->host.user, nx);
    return did;
}
void engine_resize(engine *e, uint16_t w, uint16_t h) {
    if (!e || !w || !h) return; e->cfg.width = w; e->cfg.height = h; if (e->pg) { page_set_viewport(e->pg, w, h); e->repaint = 1; }
}
void engine_input_pointer(engine *e, int type, int x, int y) { if (e && e->pg) page_pointer(e->pg, type, x + e->sx, y + e->sy); }
int engine_history(engine *e, int delta) { if (!e || !e->pg || !page_history(e->pg, delta)) return 0; e->sx = e->sy = 0; e->repaint = 1; return 1; }
void engine_input_scroll(engine *e, int dx, int dy) { if (e && e->pg) { page_set_scroll(e->pg, e->sx + dx, e->sy + dy); e->repaint = 1; } }
void engine_input_key(engine *e, int keycode, int ch, int mods, int down) { if (e && e->pg) page_key(e->pg, keycode, ch, mods, down); }
const char *engine_url(const engine *e) { return e && e->pg ? page_url(e->pg) : ""; }
const char *engine_title(const engine *e) { return e ? e->title : ""; }
size_t engine_mem_used(const engine *e) { (void)e; return mem_total(); }
void engine_destroy(engine *e) {
    if (!e) return;
    page_close(e->pg); if (e->fb) mem_region_free(MEM_PAINT, e->fb, e->fb_len);
    font_shutdown(); mem_region_free(MEM_CORE, e, sizeof *e);
}

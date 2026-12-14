#include "wii_ui.h"
#include "../platform/wii/wii.h"
#include "wii_stream.h"
#include "../paint/font.h"
#include "ui.h"
#include "wii_cursor.h"
#include "../third_party/miniav/wii/player.h"
#include <gccore.h>
#include <unistd.h>
#include <ogc/mutex.h>
#include <wiiuse/wpad.h>
#include <input_wii.h>
#include <wiiosk.h>
#include <wiiupdate.h>
#include <fat.h>
#include <sys/stat.h>
#include <ogc/lwp_watchdog.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STACK (1u << 20)
#define DIR_SD "sd:/parallax"
#ifndef APP_VERSION
#define APP_VERSION "0"
#endif
#ifndef UPDATE_OWNER
#define UPDATE_OWNER "Parallax-Browser"
#endif
#ifndef UPDATE_REPO
#define UPDATE_REPO "Browser"
#endif
static GXRModeObj *mode;
static uint32_t *xfb[2];
static int cur, sd, quit_wanted;
static uint32_t *shadow;

static void convert(const canvas *cv, int y0, int y1_, uint32_t *out) {
    for (int y = y0; y < y1_; y++) {
        const uint32_t *s = cv->px + (size_t)y * cv->w; uint32_t *d = out + (size_t)y * (cv->w / 2);
        uint32_t lastp = 0, lastw = 0; int have = 0;
        for (int x = 0; x + 1 < cv->w; x += 2) {
            uint32_t a = s[x], b = s[x + 1];
            if (have && a == lastp && b == a) { d[x / 2] = lastw; continue; }
            int r1 = (a >> 16) & 255, g1 = (a >> 8) & 255, b1 = a & 255, r2 = (b >> 16) & 255, g2 = (b >> 8) & 255, b2 = b & 255;
            int y1 = (66 * r1 + 129 * g1 + 25 * b1 + 4224) >> 8, y2 = (66 * r2 + 129 * g2 + 25 * b2 + 4224) >> 8;
            int r = r1 + r2, g = g1 + g2, bl = b1 + b2;
            int u = (-38 * r - 74 * g + 112 * bl + 65792) >> 9, v = (112 * r - 94 * g - 18 * bl + 65792) >> 9;
            uint32_t w = (uint32_t)y1 << 24 | (uint32_t)u << 16 | (uint32_t)y2 << 8 | (uint32_t)v;
            d[x / 2] = w; if (a == b) { lastp = a; lastw = w; have = 1; }
        }
    }
}
static void read_pointer(int W, int H, int *px, int *py);
static struct { lwp_t thread; mutex_t lock; volatile int stop, pause, paused, dirty, hand; int px, py; u32 down, held; u16 gdown, gheld; } ui = { .px = -1 };
static void present(int w, int h, int px, int py);
static void *ui_thread(void *unused) {
    (void)unused; int W = mode->fbWidth, H = mode->xfbHeight, px = -1, py = 0;
    while (!ui.stop) {
        if (ui.pause) { ui.paused = 1; VIDEO_WaitVSync(); continue; }
        ui.paused = 0; INPUT_Update();
        u32 down = INPUT_ButtonsDown(), held = INPUT_ButtonsHeld(); u16 gd = PAD_ButtonsDown(0), gh = PAD_ButtonsHeld(0);
        int ox = px, oy = py; read_pointer(W, H, &px, &py); int moved = px != ox || (px >= 0 && py != oy);
        LWP_MutexLock(ui.lock);
        ui.down |= down; ui.gdown |= gd; ui.held = held; ui.gheld = gh; ui.px = px; ui.py = py;
        if (moved || ui.dirty) { ui.dirty = 0; present(W, H, px, py); LWP_MutexUnlock(ui.lock); }
        else { LWP_MutexUnlock(ui.lock); VIDEO_WaitVSync(); }
    }
    return 0;
}
static void show_canvas(wui *u, int y0, int y1) { LWP_MutexLock(ui.lock); convert(wui_canvas(u), y0, y1, shadow); ui.dirty = 1; LWP_MutexUnlock(ui.lock); }
static void ui_suspend(int on) { ui.dirty = 1; ui.pause = on; if (on) while (!ui.paused) usleep(2000); }
static void present(int w, int h, int px, int py) {
    uint32_t *out = xfb[cur ^= 1]; int stride = w / 2;
    memcpy(out, shadow, (size_t)h * stride * 4);
    if (px >= 0) for (int j = 0; j < CURSOR_H; j++) for (int i = 0; i < CURSOR_W; i++) {
        int a = (ui.hand ? hand_alpha : cursor_alpha)[j * CURSOR_W + i], x = px - (ui.hand ? HAND_HOT_X : CURSOR_HOT_X) + i, y = py - (ui.hand ? HAND_HOT_Y : CURSOR_HOT_Y) + j; if (!a || x < 0 || y < 0 || x >= w || y >= h) continue;
        uint32_t *q = out + (size_t)y * stride + x / 2, v = *q;
        int at = x & 1 ? 8 : 24, Y = (int)(v >> at & 255), grey = 16 + (ui.hand ? hand_luma : cursor_luma)[j * CURSOR_W + i] * 219 / 255;
        v = (v & ~(255u << at)) | (uint32_t)(Y + (grey - Y) * a / 255) << at;
        for (int shift = 16; shift >= 0; shift -= 16) { int c = (int)(v >> shift & 255); v = (v & ~(255u << shift)) | (uint32_t)(c + (128 - c) * a / 510) << shift; }
        *q = v;
    }
    DCFlushRange(out, (u32)h * stride * 4);
    VIDEO_SetNextFramebuffer(out); VIDEO_Flush(); VIDEO_WaitVSync();
}

/* Text entry for the UI: libwiiosk's keyboard takes over the screen until OK or Cancel, then puts the page back. */
static int osk_prompt(void *ctx, const char *title, const char *initial, char *out, size_t cap) {
    (void)ctx;
    osk_config cfg; memset(&cfg, 0, sizeof cfg);
    cfg.title = title; cfg.initial = initial; cfg.max_chars = 1024; cfg.layout = OSK_SystemLayout();
    cfg.flags = OSK_FLAG_NO_DICTIONARY; cfg.theme = OSK_DefaultTheme();
    ui_suspend(1);
    osk_status st = OSK_Prompt(&cfg, mode, xfb[cur], out, cap);
    WPAD_SetVRes(WPAD_CHAN_0, mode->fbWidth, mode->xfbHeight);
    for (int i = 0; i < 60; i++) { INPUT_Update(); if (!INPUT_ButtonsHeld() && !PAD_ButtonsHeld(0)) break; VIDEO_WaitVSync(); }
    LWP_MutexLock(ui.lock); ui.down = 0; ui.gdown = 0; LWP_MutexUnlock(ui.lock);
    ui_suspend(0);
    return st == OSK_STATUS_DONE;
}
static void settings_load(wui_settings *s) {
    memset(s, 0, sizeof *s); s->js = 1; s->images = 1; s->updates = 1;
    FILE *f = sd ? fopen(DIR_SD "/settings.txt", "r") : 0; if (!f) return;
    char k[32]; int v;
    while (fscanf(f, " %31[a-z_]=%d", k, &v) == 2) {
        if (!strcmp(k, "opera_ua")) s->opera_ua = v != 0; else if (!strcmp(k, "js")) s->js = v != 0;
        else if (!strcmp(k, "images")) s->images = v != 0; else if (!strcmp(k, "stats")) s->stats = v != 0;
        else if (!strcmp(k, "welcomed")) s->welcomed = v != 0; else if (!strcmp(k, "updates")) s->updates = v != 0;
    }
    fclose(f);
}
static void settings_save(const wui_settings *s) {
    if (!sd) return; mkdir(DIR_SD, 0777);
    FILE *f = fopen(DIR_SD "/settings.txt", "w"); if (!f) return;
    fprintf(f, "opera_ua=%d\njs=%d\nimages=%d\nstats=%d\nwelcomed=%d\nupdates=%d\n", s->opera_ua, s->js, s->images, s->stats, s->welcomed, s->updates); fclose(f);
}
static void seed(void) {
    unsigned char b[32]; if (!sd) return;
    FILE *f = fopen(DIR_SD "/random.bin", "rb"); if (f) { size_t n = fread(b, 1, sizeof b, f); plat_wii_stir(b, n); fclose(f); }
    mkdir(DIR_SD, 0777); plat_wii_random(b, sizeof b);
    f = fopen(DIR_SD "/random.bin", "wb"); if (f) { fwrite(b, 1, sizeof b, f); fclose(f); }
}

static void read_pointer(int W, int H, int *px, int *py);
static struct { volatile int on, done, failed; lwp_t thread; mutex_t lock;
     double t, dur; int paused, user_toggled;
     double want_seek; int want_paused;
} film = { .want_seek = -1, .want_paused = -1 };

static void yield(void *ctx) {
    (void)ctx; if (film.on) return;
    if ((ui.down & WPAD_BUTTON_HOME) || (ui.gdown & PAD_BUTTON_START)) quit_wanted = 1;
}

static int film_read(void *ctx, uint64_t off, void *dst, uint32_t len) { return wstream_read(ctx, off, dst, len); }
#define BAR_W 608
#define BAR_H 32
static struct { wstream *st; uint32_t bar[BAR_W * BAR_H]; } screen;

#define TIME_PX 17
static const char time_chars[] = "0123456789:/ ";
static struct { int x0, y0, w, h, adv; uint8_t a[16 * 20]; } time_glyph[sizeof time_chars - 1];
static void time_font_load(void) {
    static int loaded; if (loaded) return;
    for (int k = 0; time_chars[k]; k++) {
        glyph_bmp b = { 0 };
        time_glyph[k].adv = (font_advance(FONT_SANS, (uint32_t)time_chars[k]) * TIME_PX + 1024) / 2048;
        if (!font_render(FONT_SANS, (uint32_t)time_chars[k], TIME_PX, 0, 0, &b) || b.w > 16 || b.h > 20) continue;
        time_glyph[k].x0 = b.x0; time_glyph[k].y0 = b.y0; time_glyph[k].w = b.w; time_glyph[k].h = b.h;
        if (b.w && b.h) memcpy(time_glyph[k].a, b.a, (size_t)b.w * (size_t)b.h);
    }
    loaded = 1;
}
static void time_text(canvas *cv, int x, int base, const char *s) {
    for (; *s; s++) {
        const char *at = strchr(time_chars, *s); if (!at) continue; int k = (int)(at - time_chars);
        for (int r = 0; r < time_glyph[k].h; r++) for (int c = 0; c < time_glyph[k].w; c++) {
            int px = x + time_glyph[k].x0 + c, py = base + time_glyph[k].y0 + r, a = time_glyph[k].a[r * time_glyph[k].w + c];
            if (px < 0 || py < 0 || px >= cv->w || py >= cv->h || !a) continue;
            uint32_t v = cv->px[py * cv->w + px], out = 0;
            for (int sh = 0; sh < 24; sh += 8) { int d = (int)(v >> sh & 255); out |= (uint32_t)(d + (255 - d) * a / 255) << sh; }
            cv->px[py * cv->w + px] = out;
        }
        x += time_glyph[k].adv;
    }
}
static int bar_text(char *tm, size_t cap, double t, double dur) { int a = (int)t, z = (int)dur; snprintf(tm, cap, "%d:%02d / %d:%02d", a / 60, a % 60, z / 60, z % 60);
    int w = 0; for (const char *c = tm; *c; c++) { const char *at = strchr(time_chars, *c); if (at) w += time_glyph[at - time_chars].adv; }
    return w; }
static void film_bar(double t, double dur) {
    canvas cv = { screen.bar, BAR_W, BAR_H }; int cy = BAR_H / 2;
    fill(&cv, 0, 0, BAR_W, BAR_H, 0x303030);
    if (!wii_player_paused()) { fill(&cv, 14, cy - 8, 5, 16, 0xffffff); fill(&cv, 23, cy - 8, 5, 16, 0xffffff); }
    else for (int i = 0; i < 13; i++) fill(&cv, 15 + i, cy - 9 + (i * 9) / 13, 1, 18 - 2 * ((i * 9) / 13), 0xffffff);
    char tm[64]; int tw = bar_text(tm, sizeof tm, dur, dur), x0 = 42, x1 = BAR_W - tw - 22;
    fill(&cv, x0, cy - 3, x1 - x0, 6, 0x606060); if (dur > 0) fill(&cv, x0, cy - 3, (int)((x1 - x0) * (t / dur > 1 ? 1 : t / dur)), 6, wii_player_buffering() ? 0x909090 : 0xe0e0e0);
    int w = bar_text(tm, sizeof tm, t, dur); time_text(&cv, BAR_W - w - 12, cy + 6, tm);
}
static void *film_thread(void *unused) {
    (void)unused;
    int W = mode->fbWidth, H = mode->xfbHeight, bar_x = (W - BAR_W) / 2, bar_y = H - BAR_H - 20, px = -1, py = 0, last_second = -1, last_state = -1;
    uint64_t show_until = ticks_to_millisecs(gettime()) + 4000;
    for (;;) {
        INPUT_Update();
        u32 down = INPUT_ButtonsDown(); u16 gd = PAD_ButtonsDown(0); int ox = px, oy = py; read_pointer(W, H, &px, &py);
        uint64_t now = ticks_to_millisecs(gettime()); int pressed = down || gd, moved = px != ox || py != oy, toggled = 0;
        if (pressed || moved) show_until = now + 3000;
        if ((down & (WPAD_BUTTON_B | WPAD_BUTTON_HOME)) || (gd & (PAD_BUTTON_B | PAD_BUTTON_START))) break;
        double t = wii_player_time(), dur = wii_player_duration(), to = -1;
        if ((down & WPAD_BUTTON_LEFT) || (gd & PAD_BUTTON_LEFT)) to = t > 10 ? t - 10 : 0;
        if ((down & WPAD_BUTTON_RIGHT) || (gd & PAD_BUTTON_RIGHT)) to = t + 10;
        if ((down & WPAD_BUTTON_A) || (gd & PAD_BUTTON_A)) {
            if (px >= bar_x && px < bar_x + BAR_W && py >= bar_y - 6 && py < bar_y + BAR_H + 6 && px >= bar_x + 40) {
                char tm[64]; int x0 = 42, x1 = BAR_W - bar_text(tm, sizeof tm, dur, dur) - 22, rx = px - bar_x;
                if (rx <= x1 + 4) to = rx > x0 ? dur * (rx - x0) / (x1 - x0) : 0;
            } else toggled = 1;
        }
        LWP_MutexLock(film.lock);
        if (film.want_seek >= 0 && to < 0) to = film.want_seek;
        int want = film.want_paused; film.want_seek = -1; film.want_paused = -1;
        LWP_MutexUnlock(film.lock);
        if (toggled) wii_player_pause(!wii_player_paused()); else if (want >= 0) wii_player_pause(want);
        if (to >= 0) wii_player_seek(to);
        t = wii_player_time();
        LWP_MutexLock(film.lock); film.t = t; film.dur = dur; film.paused = wii_player_paused(); if (toggled) film.user_toggled = 1; LWP_MutexUnlock(film.lock);
        int visible = wii_player_paused() || wii_player_buffering() || now < show_until;
        int state = visible | wii_player_paused() << 1 | wii_player_buffering() << 2, second = (int)t;
        int changed = state != last_state || (visible && (second != last_second || moved || pressed));
        last_state = state; last_second = second;
        if (changed && visible) film_bar(t, dur);
        wii_overlay ov = { screen.bar, BAR_W, BAR_H, bar_x, bar_y, visible, changed, W, H, visible ? px : -1, py, cursor_luma, cursor_alpha, CURSOR_W, CURSOR_H };
        int r = wii_player_step(&ov);
        if (r == WII_PLAY_ENDED) break;
        if (r == WII_PLAY_FAILED) { film.failed = 1; break; }
        if (r == WII_PLAY_IDLE) VIDEO_WaitVSync();
    }
    film.done = 1; return 0;
}
static void film_close(wui *u, int finished) {
    LWP_JoinThread(film.thread, 0); LWP_MutexDestroy(film.lock);
    double at = wii_player_time(); char msg[260] = "";
    if (film.failed) snprintf(msg, sizeof msg, "Cannot play: %s", wstream_error(screen.st)[0] ? wstream_error(screen.st) : wii_player_error());
    page_external_end(wui_page(u), at, finished);
    wii_player_close(); wstream_close(screen.st); screen.st = 0; film.on = 0;
    wui_message(u, msg[0] ? msg : 0);
}
static void film_open(wui *u, const char *url) {
    char err[200] = "";
    screen.st = wstream_open(url, WUI_UA_PARALLAX, err, sizeof err);
    if (screen.st) {
        wii_source src = { screen.st, film_read, wstream_size(screen.st) };
        if (!wii_player_open(&src, mode, xfb[0], xfb[1])) {
            film.done = film.failed = film.user_toggled = film.paused = 0; film.t = 0; film.dur = 0; film.want_seek = -1; film.want_paused = -1; film.on = 1;
            time_font_load();
            if (LWP_MutexInit(&film.lock, false) >= 0 && LWP_CreateThread(&film.thread, film_thread, 0, 0, 128 * 1024, 70) >= 0) return;
            film.on = 0; wii_player_close(); snprintf(err, sizeof err, "not enough memory");
        } else snprintf(err, sizeof err, "%s", wstream_error(screen.st)[0] ? wstream_error(screen.st) : wii_player_error());
        wstream_close(screen.st); screen.st = 0;
    }
    page_external_end(wui_page(u), 0, 0);
    char msg[260]; snprintf(msg, sizeof msg, "Cannot play: %s", err); wui_message(u, msg); SYS_Report("[parallax] film %s: %s\n", url, err);
}
static void film_page(wui *u, double ms) {
    wui_tick(u, ms);
    if (film.done) { film_close(u, !film.failed && film.dur > 0 && film.t >= film.dur - 1); return; }
    LWP_MutexLock(film.lock);
    double t = film.t, dur = film.dur; int paused = film.paused, toggled = film.user_toggled; film.user_toggled = 0;
    LWP_MutexUnlock(film.lock);
    if (toggled) page_external_set(wui_page(u), !paused);
    double seek; int want = page_external_sync(wui_page(u), t, dur, &seek);
    LWP_MutexLock(film.lock);
    if (seek >= 0) film.want_seek = seek;
    if (want >= 0 && want == paused) film.want_paused = !want;
    LWP_MutexUnlock(film.lock);
    usleep(20000);
}
static void read_pointer(int W, int H, int *px, int *py) {
    ir_t ir; WPAD_IR(0, &ir);
    int nx = ir.valid ? (int)ir.x : -1, ny = ir.valid ? (int)ir.y : 0, sx = PAD_StickX(0), sy = PAD_StickY(0);
    if (sx > 20 || sx < -20 || sy > 20 || sy < -20) { nx = (*px < 0 ? W / 2 : *px) + sx / 8; ny = (*px < 0 ? H / 2 : *py) - sy / 8; if (nx < 0) nx = 0; if (nx >= W) nx = W - 1; if (ny < 0) ny = 0; if (ny >= H) ny = H - 1; }
    else if (!ir.valid && *px >= 0) { nx = *px; ny = *py; }
    if (nx >= W || ny < 0 || ny >= H) nx = -1;
    *px = nx; *py = ny;
}

static void *run(void *unused) {
    (void)unused;
    int W = mode->fbWidth, H = mode->xfbHeight;
    shadow = memalign(32, (size_t)W * H * 2); if (!shadow) return 0;
    sd = fatInitDefault(); seed();
    wui_settings set; settings_load(&set);
    wui *u = wui_new(W, H, &set, settings_save, yield, 0); if (!u) { SYS_Report("[parallax] out of memory\n"); return 0; }
    wui_set_prompt(u, osk_prompt, 0);
    if (set.updates && WIIUPDATE_Start(UPDATE_OWNER, UPDATE_REPO, APP_VERSION) != 0) SYS_Report("[parallax] update check not started\n");
    FILE *f = sd ? fopen(DIR_SD "/index.html", "rb") : 0;
    if (f) { fclose(f); wui_open(u, DIR_SD "/index.html"); } else wui_open(u, 0);
    int px = -1, py = 0, frames = 0, pop_open = 0; uint64_t last = ticks_to_millisecs(gettime());
    if (LWP_MutexInit(&ui.lock, false) < 0 || LWP_CreateThread(&ui.thread, ui_thread, 0, 0, 32 * 1024, 80) < 0) return 0;
    while (film.on || (!wui_quit(u) && !quit_wanted)) {
        if (film.on) {
            uint64_t at = ticks_to_millisecs(gettime()); double step = (double)(at - last); last = at;
            film_page(u, step);
            if (!film.on) { ui.hand = 0; wui_pointer(u, -1, 0); last = ticks_to_millisecs(gettime()); ui_suspend(0); }
            continue;
        }
        LWP_MutexLock(ui.lock);
        u32 down = ui.down, held = ui.held; u16 gd = ui.gdown, gh = ui.gheld; ui.down = 0; ui.gdown = 0;
        int nx = ui.px, ny = ui.py;
        LWP_MutexUnlock(ui.lock);
        if ((down & WPAD_BUTTON_HOME) || (gd & PAD_BUTTON_START)) break;
        {   /* a newer release was found: libwiiupdate runs the popup, the page gets no buttons while it is open */
            wiiupdate_popup pop; u32 pb = (down & (WPAD_BUTTON_A | WPAD_BUTTON_B)) | ((gd & PAD_BUTTON_A) ? WPAD_BUTTON_A : 0) | ((gd & PAD_BUTTON_B) ? WPAD_BUTTON_B : 0);
            int pr = WIIUPDATE_Popup(pb, &pop);
            if (pr == WIIUPDATE_POPUP_EXIT) break;
            int swallow = pop_open || pr == WIIUPDATE_POPUP_OPEN;   /* the press that closes the popup must not reach the page either */
            pop_open = pr == WIIUPDATE_POPUP_OPEN;
            if (pop_open) { wui_popup p = { pop.title, pop.text, pop.detail, pop.hint, pop.progress }; wui_set_popup(u, &p); } else wui_set_popup(u, 0);
            if (swallow) { down = 0; gd = 0; held = 0; gh = 0; }
        }
        int moved = nx != px || (nx >= 0 && ny != py); px = nx; py = ny; wui_pointer(u, px, py);
        if (ui.hand != wui_over_link(u)) { ui.hand = wui_over_link(u); ui.dirty = 1; }
        if (moved && px >= 0) { int pos[2] = { px, py }; plat_wii_stir(pos, sizeof pos); }
        if ((down & WPAD_BUTTON_A) || (gd & PAD_BUTTON_A)) wui_button(u, WUI_CLICK);
        if ((down & WPAD_BUTTON_B) || (gd & PAD_BUTTON_B)) wui_button(u, WUI_BACK);
        if ((down & WPAD_BUTTON_PLUS) || (gd & PAD_BUTTON_X)) wui_button(u, WUI_MENU);
        if ((down & WPAD_BUTTON_MINUS) || (gd & PAD_BUTTON_Y)) wui_button(u, WUI_ADDRESS);
        if (down & WPAD_BUTTON_2) wui_button(u, WUI_KEYBOARD);
        if ((down & WPAD_BUTTON_1) || (gd & PAD_TRIGGER_Z)) wui_button(u, WUI_STATS);
        if ((down & WPAD_BUTTON_RIGHT) || (gd & PAD_BUTTON_RIGHT)) wui_button(u, WUI_PAGE_DOWN);
        if ((down & WPAD_BUTTON_LEFT) || (gd & PAD_BUTTON_LEFT)) wui_button(u, WUI_PAGE_UP);
        if ((held & WPAD_BUTTON_DOWN) || (gh & PAD_BUTTON_DOWN)) wui_scroll(u, 24);
        if ((held & WPAD_BUTTON_UP) || (gh & PAD_BUTTON_UP)) wui_scroll(u, -24);
        const char *v = wui_take_video(u);
        if (v) {
            int a0, a1; wui_message(u, "Opening film ..."); if (wui_render(u, 0, &a0, &a1)) show_canvas(u, a0, a1);
            usleep(40000); ui_suspend(1); film_open(u, v); last = ticks_to_millisecs(gettime()); if (film.on) continue; ui_suspend(0);
        }
        uint64_t now = ticks_to_millisecs(gettime()); double ms = (double)(now - last); last = now;
        int y0, y1;
        if (wui_render(u, ms, &y0, &y1)) {
            show_canvas(u, y0, y1);
            if (frames < 3 || frames % 120 == 0) SYS_Report("[parallax] frame %d: %u ms, MEM1 free %u KB, MEM2 free %u KB\n", frames, (unsigned)(ticks_to_millisecs(gettime()) - now), (unsigned)(SYS_GetArena1Size() / 1024), (unsigned)(SYS_GetArena2Size() / 1024));
            frames++;
        } else usleep(8000);
#ifdef WII_AUTOTEST
        static int tick; if (++tick == 120) wui_open(u, "https://example.com/"); if (tick == 900) SYS_Report("[parallax] autotest done\n");
#endif
    }
    ui.stop = 1; LWP_JoinThread(ui.thread, 0);
    wui_free(u); return 0;
}

int main(int argc, char **argv) {
    if (argc > 0 && argv && argv[0]) WIIUPDATE_SetAppPath(argv[0]);
    VIDEO_Init(); WPAD_Init(); PAD_Init();
    if (INPUT_Init() < 0) SYS_Report("[parallax] libwiiinput init failed\n");
    mode = VIDEO_GetPreferredMode(0);
    for (int i = 0; i < 2; i++) xfb[i] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
    VIDEO_Configure(mode); VIDEO_ClearFrameBuffer(mode, xfb[0], COLOR_BLACK); VIDEO_SetNextFramebuffer(xfb[0]); VIDEO_SetBlack(false); VIDEO_Flush(); VIDEO_WaitVSync();
    WPAD_SetDataFormat(WPAD_CHAN_0, WPAD_FMT_BTNS_ACC_IR); WPAD_SetVRes(WPAD_CHAN_0, mode->fbWidth, mode->xfbHeight);
    plat_wii_init();
    static lwp_t th; void *stack = memalign(32, STACK);
    if (stack && LWP_CreateThread(&th, run, 0, stack, STACK, 64) >= 0) LWP_JoinThread(th, 0); else SYS_Report("[parallax] cannot start\n");
    return 0;
}

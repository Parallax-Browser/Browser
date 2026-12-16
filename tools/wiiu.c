#include "../platform/platform.h"
#include "wii_ui.h"
#include "../platform/wiiu/wiiu.h"
#include "../paint/font.h"
#include "wii_stream.h"
#include "ui.h"
#include "../third_party/miniav/wiiu/player.h"
#include "../third_party/miniav/wiiu/hwdec.h"
#include <coreinit/screen.h>
#include <coreinit/cache.h>
#include <coreinit/memheap.h>
#include <coreinit/memory.h>
#include <coreinit/time.h>
#include <coreinit/debug.h>
#include <coreinit/thread.h>
#include <vpad/input.h>
#include <whb/proc.h>
#include <whb/sdcard.h>
#include <sys/stat.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define W 854
#define H 480
#define TVW 1280
#define TVH 720

static const char *dir;
static void trace(const char *m) {
    OSReport("[parallax] %s\n", m);
    FILE *on = fopen("/vol/external01/parallax-trace-on", "rb"); if (on) { fclose(on); FILE *f = fopen("/vol/external01/parallax-trace.txt", "a"); if (f) { fprintf(f, "%s\n", m); fclose(f); } }
}
static int tracing(void) { FILE *on = fopen("/vol/external01/parallax-trace-on", "rb"); if (!on) return 0; fclose(on); return 1; }
static void dump(const canvas *cv, const char *name) {
    FILE *f = fopen(name, "wb"); if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", cv->w, cv->h);
    for (int i = 0; i < cv->w * cv->h; i++) { unsigned char c[3] = { (unsigned char)(cv->px[i] >> 16), (unsigned char)(cv->px[i] >> 8), (unsigned char)cv->px[i] }; fwrite(c, 1, 3, f); }
    fclose(f);
}
static const char *wiiu_storage(void) {
    static char path[128];
    if (!WHBMountSdCard()) return 0;
    char *m = WHBGetSdCardMountPath(); if (!m) return 0;
    snprintf(path, sizeof path, "%s/parallax", m); mkdir(path, 0777); return path;
}
static const char *wiiu_path(const char *name) { static char p[160]; snprintf(p, sizeof p, "%s/%s", dir, name); return p; }

static void settings_load(wui_settings *s) {
    memset(s, 0, sizeof *s); s->js = 1; s->images = 1;
    FILE *f = dir ? fopen(wiiu_path("settings.txt"), "r") : 0; if (!f) return;
    char k[32]; int v;
    while (fscanf(f, " %31[a-z_]=%d", k, &v) == 2) {
        if (!strcmp(k, "ua")) s->ua = v >= 0 && v < WUI_UA_COUNT ? v : 0; else if (!strcmp(k, "js")) s->js = v != 0;
        else if (!strcmp(k, "images")) s->images = v != 0; else if (!strcmp(k, "stats")) s->stats = v != 0;
        else if (!strcmp(k, "welcomed")) s->welcomed = v != 0; else if (!strcmp(k, "mirror")) s->mirror = v != 0;
    }
    fclose(f);
}
static wui_settings live_set;
static void settings_save(const wui_settings *s) {
    live_set = *s;
    if (!dir) return;
    FILE *f = fopen(wiiu_path("settings.txt"), "w"); if (!f) return;
    fprintf(f, "ua=%d\njs=%d\nimages=%d\nstats=%d\nwelcomed=%d\nmirror=%d\n", s->ua, s->js, s->images, s->stats, s->welcomed, s->mirror); fclose(f);
}
static void seed(void) {
    unsigned char b[32]; if (!dir) return;
    FILE *f = fopen(wiiu_path("random.bin"), "rb"); if (f) { size_t n = fread(b, 1, sizeof b, f); plat_wiiu_stir(b, n); fclose(f); }
    plat_wiiu_random(b, sizeof b);
    f = fopen(wiiu_path("random.bin"), "wb"); if (f) { fwrite(b, 1, sizeof b, f); fclose(f); }
}

typedef struct { uint8_t *base; uint32_t size, pitch, back[2]; int ok, flips; } surface;
static surface scr[2];
static void *screen_mem;
static uint16_t tv_xmap[TVW];

static void calibrate(OSScreenID id, surface *s) {
    uint32_t words = s->size / 4;
    const uint32_t *m = (const uint32_t *)s->base;
    s->ok = 1;
    for (int f = 0; f < 2 && s->ok; f++) {
        OSScreenClearBufferEx(id, 0);
        uint32_t m1 = 0x11223344u + (uint32_t)f * 0x01010101u, m2 = 0x55667788u + (uint32_t)f * 0x01010101u;
        OSScreenPutPixelEx(id, 5, 3, m1); OSScreenPutPixelEx(id, 5, 4, m2);
        uint32_t a = 0, b = 0;
        for (uint32_t i = 0; i < words; i++) { if (m[i] == m1 && !a) a = i + 1; else if (m[i] == m2 && !b) b = i + 1; }
        if (!a || !b || b <= a) { s->ok = 0; break; }
        uint32_t pitch = b - a;
        if (f == 0) s->pitch = pitch; else if (pitch != s->pitch) s->ok = 0;
        if (a - 1 < 3 * pitch + 5) { s->ok = 0; break; }
        s->back[f] = (a - 1 - (3 * pitch + 5)) * 4;
        OSScreenFlipBuffersEx(id);
    }
    OSScreenClearBufferEx(id, 0); OSScreenFlipBuffersEx(id);
    OSScreenClearBufferEx(id, 0);
    char t[96]; snprintf(t, sizeof t, "screen %d: ok=%d pitch=%u back=%u/%u size=%u", (int)id, s->ok, (unsigned)s->pitch, (unsigned)s->back[0], (unsigned)s->back[1], (unsigned)s->size); trace(t);
}
static void screen_open(void) {
    OSScreenInit();
    uint32_t tv = OSScreenGetBufferSizeEx(SCREEN_TV), drc = OSScreenGetBufferSizeEx(SCREEN_DRC);
    screen_mem = memalign(0x100, tv + drc); if (!screen_mem) return;
    memset(screen_mem, 0, tv + drc);
    scr[0].base = screen_mem; scr[0].size = tv; scr[1].base = (uint8_t *)screen_mem + tv; scr[1].size = drc;
    OSScreenSetBufferEx(SCREEN_TV, scr[0].base); OSScreenSetBufferEx(SCREEN_DRC, scr[1].base);
    OSScreenEnableEx(SCREEN_TV, 1); OSScreenEnableEx(SCREEN_DRC, 1);
    calibrate(SCREEN_TV, &scr[0]); calibrate(SCREEN_DRC, &scr[1]);
    for (int x = 0; x < TVW; x++) tv_xmap[x] = (uint16_t)(x * W / TVW);
}
static void present_slow(const canvas *cv) {
    OSScreenClearBufferEx(SCREEN_DRC, 0);
    for (int y = 0; y < H && y < cv->h; y++) {
        const uint32_t *s = cv->px + (size_t)y * cv->w;
        for (int x = 0; x < W && x < cv->w; x++) OSScreenPutPixelEx(SCREEN_DRC, (uint32_t)x, (uint32_t)y, s[x] << 8 | 0xffu);
    }
    OSScreenFlipBuffersEx(SCREEN_DRC);
}
static int need_full = 1;
static void put_rows(const canvas *cv, int half, int y0, int y1, int mirror) {
    surface *d = &scr[1], *t = &scr[0];
    uint32_t *o = (uint32_t *)(d->base + d->back[half]);
    if (y0 < 0) y0 = 0; if (y1 > H) y1 = H; if (y1 > cv->h) y1 = cv->h;
    for (int y = y0; y < y1; y++) {
        const uint32_t *s = cv->px + (size_t)y * cv->w; uint32_t *r = o + (size_t)y * d->pitch;
        for (int x = 0; x < W && x < cv->w; x++) r[x] = s[x] << 8 | 0xffu;
    }
    if (y1 > y0) DCFlushRange(o + (size_t)y0 * d->pitch, (uint32_t)(y1 - y0) * d->pitch * 4);
    if (mirror && t->ok) {
        int ty0 = y0 * TVH / H, ty1 = (y1 * TVH + H - 1) / H; if (ty1 > TVH) ty1 = TVH;
        uint32_t *to = (uint32_t *)(t->base + t->back[half]);
        for (int y = ty0; y < ty1; y++) {
            const uint32_t *s = cv->px + (size_t)(y * H / TVH) * cv->w; uint32_t *r = to + (size_t)y * t->pitch;
            for (int x = 0; x < TVW; x++) r[x] = s[tv_xmap[x]] << 8 | 0xffu;
        }
        if (ty1 > ty0) DCFlushRange(to + (size_t)ty0 * t->pitch, (uint32_t)(ty1 - ty0) * t->pitch * 4);
    }
}
static void present(const canvas *cv, int mirror, int y0, int y1, int both) {
    surface *d = &scr[1], *t = &scr[0];
    if (!d->ok) { present_slow(cv); return; }
    if (need_full) { y0 = 0; y1 = H; both = 1; need_full = 0; }
    put_rows(cv, d->flips & 1, y0, y1, mirror);
    if (both) put_rows(cv, (d->flips & 1) ^ 1, y0, y1, mirror);
    OSScreenFlipBuffersEx(SCREEN_DRC); d->flips++;
    OSScreenFlipBuffersEx(SCREEN_TV); t->flips++;
}

static uint64_t now_ms(void) { return (uint64_t)OSTicksToMilliseconds(OSGetSystemTime()); }
static void pump_audio(page *pg) {
    int16_t buf[2 * 1024];
    for (int i = 0; i < 12; i++) {
        if (wiiu_audio_queued() >= 48000 / 5) return;
        if (!page_media_audio(pg, buf, 1024)) return;
        wiiu_audio_write(buf, 1024);
    }
}
static int quit_wanted;
static void yield(void *ctx) { (void)ctx; if (!WHBProcIsRunning()) quit_wanted = 1; }

static struct { int on; wstream *st; uint32_t *comp; double t, dur; int user_toggled, failed, bar_until_valid; uint64_t bar_until; double want_seek; } film = { .want_seek = -1 };
#define BAR_H 44
static int bar_x0 = 56, bar_x1 = W - 150;

static int film_read(void *ctx, uint64_t off, void *dst, uint32_t len) { return wstream_read(ctx, off, dst, len); }
static void film_bar(canvas *cv, double t, double dur) {
    int y0 = H - BAR_H, cy = y0 + BAR_H / 2;
    fill(cv, 0, y0, W, BAR_H, 0x303030);
    if (!wiiu_player_paused()) { fill(cv, 18, cy - 9, 6, 18, 0xffffff); fill(cv, 29, cy - 9, 6, 18, 0xffffff); }
    else for (int i = 0; i < 14; i++) fill(cv, 18 + i, cy - 10 + (i * 10) / 14, 1, 20 - 2 * ((i * 10) / 14), 0xffffff);
    fill(cv, bar_x0, cy - 3, bar_x1 - bar_x0, 6, 0x606060);
    if (dur > 0) fill(cv, bar_x0, cy - 3, (int)((bar_x1 - bar_x0) * (t / dur > 1 ? 1 : t / dur)), 6, wiiu_player_buffering() ? 0x909090 : 0xe0e0e0);
    char tm[64]; int a = (int)t, z = (int)dur; snprintf(tm, sizeof tm, "%d:%02d / %d:%02d", a / 60, a % 60, z / 60, z % 60);
    text(cv, bar_x1 + 14, cy + 6, tm, 0, 15, 0xffffff, 0, W);
}
static const uint32_t *film_cur;
static int film_synced = 1;
static int at_cx, at_cy, at_click, at_toggle;
static void film_close(wui *u, int finished) {
    double at = wiiu_player_time(); char msg[260] = "";
    { char m[200]; snprintf(m, sizeof m, "film close t=%.2f finished=%d failed=%d decoder=%s err=%s", at, finished, film.failed, wiiu_player_decoder(), wiiu_player_error()); trace(m); }
    if (film.failed) snprintf(msg, sizeof msg, "Cannot play: %s", wstream_error(film.st)[0] ? wstream_error(film.st) : wiiu_player_error());
    page_external_end(wui_page(u), at, finished);
    wiiu_player_close(); wstream_close(film.st); film.st = 0; film.on = 0; free(film.comp); film.comp = 0; need_full = 1; film_cur = 0;
    wui_message(u, msg[0] ? msg : 0);
}
static void film_open(wui *u, const char *url) {
    char err[200] = "";
    film.st = wstream_open(url, wui_ua_string(WUI_UA_PARALLAX), err, sizeof err);
    if (film.st) {
        wiiu_source src = { film.st, film_read, wstream_size(film.st) };
        film.comp = calloc((size_t)W * H, 4);
        FILE *nh = fopen("/vol/external01/parallax-nohw", "rb"); int hwok = !nh; if (nh) fclose(nh);
        if (film.comp && !wiiu_player_open(&src, W, H, hwok)) {
            trace("film open ok");
            film_synced = 1; film.failed = film.user_toggled = 0; film.t = 0; film.dur = wiiu_player_duration(); film.want_seek = -1; film.on = 1; film.bar_until = 0;
            return;
        }
        snprintf(err, sizeof err, "%s", !film.comp ? "not enough memory" : wstream_error(film.st)[0] ? wstream_error(film.st) : wiiu_player_error());
        wstream_close(film.st); film.st = 0; free(film.comp); film.comp = 0;
    }
    page_external_end(wui_page(u), 0, 0);
    char msg[260]; snprintf(msg, sizeof msg, "Cannot play: %s", err); wui_message(u, msg); trace(msg);
}

int main(void) {
    WHBProcInit(); VPADInit(); trace("start"); { char mm[80]; snprintf(mm, sizeof mm, "mem available %lu", (unsigned long)plat_mem_available()); trace(mm); }
    plat_wiiu_init(); screen_open();
    if (!screen_mem) { WHBProcShutdown(); return 1; }
    dir = wiiu_storage(); seed();
    wui_settings set; settings_load(&set); live_set = set;
    wui *u = wui_new(W, H, &set, settings_save, yield, 0);
    if (!u) { OSReport("[parallax] out of memory\n"); WHBProcShutdown(); return 1; }
    char home[160] = ""; if (dir) snprintf(home, sizeof home, "%s", wiiu_path("index.html"));
    FILE *f = dir ? fopen(home, "rb") : 0;
    if (f) { fclose(f); wui_open(u, home); } else wui_open(u, 0);
    { FILE *a = dir ? fopen(wiiu_path("autotest.txt"), "r") : 0; if (a) { char url[400] = ""; if (fgets(url, sizeof url, a)) { url[strcspn(url, "\r\n")] = 0; if (url[0]) wui_open(u, url); } fclose(a); } }
    int acc0 = H, acc1 = 0, forced_full = 1, last_mirror = live_set.mirror; uint64_t st_present = 0, st_step = 0, st_t0 = 0; int st_frames = 0, st_loops = 0; int page_dumped = 0, film_frames = 0, film_state = -1; uint64_t t_start = now_ms(); int quit_after = 0;
    { FILE *a = dir ? fopen(wiiu_path("autotest.txt"), "r") : 0; if (a) { char l[400]; if (fgets(l, sizeof l, a) && fgets(l, sizeof l, a)) quit_after = atoi(l); if (fgets(l, sizeof l, a)) sscanf(l, "%d %d %d", &at_cx, &at_cy, &at_click); if (fgets(l, sizeof l, a)) sscanf(l, "%d", &at_toggle); fclose(a); } }
    int px = -1, py = 0, sx0 = 0, sy0 = 0, touching = 0, tap_ok = 0, dirty = 1, bar_drag = 0;
    uint64_t last_flip = 0, last = (uint64_t)OSTicksToMilliseconds(OSGetSystemTime()), touch_start = 0;
    int at_done = 0, at_tdone = 0, last_pz = -1; uint64_t film_since = 0;
    while (WHBProcIsRunning() && !quit_wanted && !wui_quit(u) && !(quit_after && now_ms() - t_start > (uint64_t)quit_after * 1000)) {
        VPADStatus sts[16], st; VPADReadError err = VPAD_READ_SUCCESS;
        int ns = VPADRead(VPAD_CHAN_0, sts, 16, &err), got = ns > 0 && err == VPAD_READ_SUCCESS;
        uint64_t now = (uint64_t)OSTicksToMilliseconds(OSGetSystemTime());
        uint32_t down = 0, held = 0;
        if (got) { st = sts[0]; held = st.hold; for (int k = 0; k < ns; k++) down |= sts[k].trigger; }
        int tapped = 0, released = 0, tx = -1, ty = -1, moved_y = 0;
        if (got) {
            VPADTouchData tp; VPADGetTPCalibratedPointEx(VPAD_CHAN_0, VPAD_TP_854X480, &tp, &st.tpNormal);
            if (tp.touched) {
                int nx = (int)tp.x, ny = (int)tp.y;
                if (!touching) { touching = 1; tap_ok = 1; touch_start = now; px = nx; py = ny; sx0 = nx; sy0 = ny; tx = nx; ty = ny; if (!film.on) wui_pointer(u, px, py); }
                else {
                    int dy = ny - py; px = nx; py = ny; tx = nx; ty = ny;
                    int fx = nx - sx0, fy = ny - sy0; if (fx * fx + fy * fy > 100) tap_ok = 0;
                    if (!tap_ok) moved_y = dy;
                }
            } else if (touching) {
                touching = 0; released = 1; tapped = tap_ok && now - touch_start < 700; tx = px; ty = py;
                if (!film.on) { if (tapped) { wui_pointer(u, px, py); wui_button(u, WUI_CLICK); } wui_pointer(u, -1, 0); dirty = 1; forced_full = 1; }
                px = -1;
            }
        }
        if (at_click > 0 && !at_done && !film.on && now_ms() - t_start > (uint64_t)at_click * 1000) { at_done = 1; wui_pointer(u, at_cx, at_cy); wui_button(u, WUI_CLICK); wui_pointer(u, -1, 0); if (tracing()) trace("autotest: clicked"); }
        if (film.on) {
            if (!film_since) film_since = now;
            if (at_toggle > 0 && !at_tdone && now - film_since > (uint64_t)at_toggle * 1000) { at_tdone = 1; wiiu_player_pause(!wiiu_player_paused()); film.user_toggled = 1; film.bar_until = now + 3000; if (tracing()) trace("autotest: toggled"); }
            if (tracing() && wiiu_player_paused() != last_pz) { last_pz = wiiu_player_paused(); char m[60]; snprintf(m, sizeof m, "player paused=%d at %lu ms", last_pz, (unsigned long)(now - film_since)); trace(m); }
            st_loops++;
            double t = wiiu_player_time(), dur = wiiu_player_duration(), to = -1; int redraw = 0;
            int in_bar = ty >= H - BAR_H;
            if (tx >= 0 && !released && in_bar && tx >= bar_x0 - 6 && tx <= bar_x1 + 6 && (touching)) { if (!bar_drag) bar_drag = 1; if (dur > 0) to = dur * (tx - bar_x0) / (double)(bar_x1 - bar_x0); if (to < 0) to = 0; film.bar_until = now + 3000; }
            if (released) { if (bar_drag) { bar_drag = 0; } else if (tapped && !in_bar) { wiiu_player_pause(!wiiu_player_paused()); film.user_toggled = 1; film.bar_until = now + 3000; } else if (tapped && tx < 50) { wiiu_player_pause(!wiiu_player_paused()); film.user_toggled = 1; } }
            if (down & (VPAD_BUTTON_B | VPAD_BUTTON_HOME)) { film_close(u, 0); dirty = 1; continue; }
            if (down & VPAD_BUTTON_A) { wiiu_player_pause(!wiiu_player_paused()); film.user_toggled = 1; film.bar_until = now + 3000; }
            if (down & VPAD_BUTTON_LEFT) { to = t > 10 ? t - 10 : 0; film.bar_until = now + 3000; }
            if (down & VPAD_BUTTON_RIGHT) { to = t + 10; film.bar_until = now + 3000; }
            if (touching && !bar_drag) film.bar_until = now + 3000;
            if (film.want_seek >= 0 && to < 0) to = film.want_seek;
            film.want_seek = -1;
            if (to >= 0 && !(bar_drag && now - last < 120 && 0)) wiiu_player_seek(to);
            double ms = (double)(now - last); last = now; wui_tick(u, ms);
            t = wiiu_player_time(); film.t = t; film.dur = dur;
            if (film.user_toggled) { film_synced = !wiiu_player_paused(); page_external_set(wui_page(u), film_synced); film.user_toggled = 0; if (tracing()) trace(film_synced ? "state: play (user)" : "state: pause (user)"); }
            double seek; int want = page_external_sync(wui_page(u), t, dur, &seek);
            if (seek >= 0) film.want_seek = seek;
            if (want >= 0 && want != film_synced) { if (tracing()) trace(want ? "state: page script asked for play, ignored" : "state: page script asked for pause, ignored"); page_external_set(wui_page(u), film_synced); }
            uint64_t ts0 = plat_now_ms(); const uint32_t *fr = 0; int r = wiiu_player_step(&fr); st_step += plat_now_ms() - ts0;
            if (r == WIIU_PLAY_ENDED) { film_close(u, 1); dirty = 1; continue; }
            if (r == WIIU_PLAY_FAILED) { film.failed = 1; film_close(u, 0); dirty = 1; continue; }
            int bar = wiiu_player_paused() || wiiu_player_buffering() || now < film.bar_until;
            if (r == WIIU_PLAY_DREW) { film_cur = fr; redraw = 1; }
            else {
                int state = bar | wiiu_player_paused() << 1 | wiiu_player_buffering() << 2 | ((bar ? (int)t : 0) << 3);
                if (state != film_state || bar_drag || to >= 0) redraw = 1;
            }
            { int state = bar | wiiu_player_paused() << 1 | wiiu_player_buffering() << 2 | ((bar ? (int)t : 0) << 3); film_state = state; }
            if (!bar && now - last_flip < 1000 && !redraw) { OSSleepTicks(OSMillisecondsToTicks(6)); continue; }
            if (redraw || now - last_flip >= 1000) {
                uint64_t tp0 = plat_now_ms(); canvas shot = { film_cur ? (uint32_t *)film_cur : film.comp, W, H };
                if (bar) { if (film_cur) memcpy(film.comp, film_cur, (size_t)W * H * 4); shot.px = film.comp; film_bar(&shot, t, dur); }
                if (live_set.mirror != last_mirror) { need_full = 1; last_mirror = live_set.mirror; } present(&shot, live_set.mirror, 0, H, 0); last_flip = now; st_present += plat_now_ms() - tp0; st_frames++;
                if (tracing() && plat_now_ms() - st_t0 >= 1000) { char m[160]; snprintf(m, sizeof m, "film stats: %d presents, present %lu ms, step %lu ms, loops %d", st_frames, (unsigned long)st_present, (unsigned long)st_step, st_loops); trace(m); st_frames = 0; st_present = st_step = 0; st_loops = 0; st_t0 = plat_now_ms(); }
                if (r == WIIU_PLAY_DREW && ++film_frames == 40 && tracing()) { dump(&shot, "/vol/external01/parallax-film.ppm"); char m[160]; snprintf(m, sizeof m, "film frame 40 t=%.2f decoder=%s audio_played=%ld hw=%s", t, wiiu_player_decoder(), wiiu_player_audio_played(), wiiu_player_hw_status()); trace(m); }
            } else OSSleepTicks(OSMillisecondsToTicks(4));
            continue;
        }
        if (got) {
            if (moved_y) { wui_scroll(u, -moved_y); dirty = 1; forced_full = 1; }
            if (down & VPAD_BUTTON_B) wui_button(u, WUI_BACK);
            if (down & VPAD_BUTTON_X) wui_button(u, WUI_MENU);
            if (down & VPAD_BUTTON_Y) wui_button(u, WUI_ADDRESS);
            if (down & VPAD_BUTTON_PLUS) wui_button(u, WUI_KEYBOARD);
            if (down & VPAD_BUTTON_MINUS) wui_button(u, WUI_STATS);
            if (down & (VPAD_BUTTON_RIGHT | VPAD_BUTTON_R)) wui_button(u, WUI_PAGE_DOWN);
            if (down & (VPAD_BUTTON_LEFT | VPAD_BUTTON_L)) wui_button(u, WUI_PAGE_UP);
            if (held & VPAD_BUTTON_DOWN) wui_scroll(u, 24);
            if (held & VPAD_BUTTON_UP) wui_scroll(u, -24);
        }
        const char *v = wui_take_video(u);
        if (v) { trace(v);
            int a0, a1; wui_message(u, "Opening film ..."); wui_render(u, 0, &a0, &a1); need_full = 1; present(wui_canvas(u), live_set.mirror, 0, H, 1);
            film_open(u, v); last = (uint64_t)OSTicksToMilliseconds(OSGetSystemTime()); bar_drag = 0; continue;
        }
        pump_audio(wui_page(u));
        if (quit_after && !page_dumped && now_ms() - t_start > (uint64_t)(quit_after - 3) * 1000 && tracing()) { page_dumped = 1; dump(wui_canvas(u), "/vol/external01/parallax-page.ppm"); char m[100]; snprintf(m, sizeof m, "page dumped, audio played=%ld, in-page hw opens=%ld outputs=%ld", wiiu_audio_total(), whd_stats(1), whd_stats(0)); trace(m); }
        double ms = (double)(now - last); last = now;
        int y0, y1;
        if (wui_render(u, ms, &y0, &y1)) { dirty = 1; if (y0 < acc0) acc0 = y0; if (y1 > acc1) acc1 = y1; }
        if (!dirty && now - last_flip >= 1000) dirty = 1;
        if (dirty) {
            if (live_set.mirror != last_mirror) { need_full = 1; last_mirror = live_set.mirror; }
            if (acc1 <= acc0 && forced_full) { acc0 = 0; acc1 = H; }
            present(wui_canvas(u), live_set.mirror, acc0, acc1, 1); dirty = 0; last_flip = now; acc0 = H; acc1 = 0; forced_full = 0;
        } else OSSleepTicks(OSMillisecondsToTicks(8));
    }
    if (film.on) film_close(u, 0);
    wui_free(u);
    OSScreenShutdown(); WHBProcShutdown();
    return 0;
}

#include "../embed/page.h"
#include "../paint/font.h"
#include "../core/mem.h"
#include "../platform/platform.h"
#include <SDL.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define BAR_H 44
#define SB 12
#include "ui.h"

#define URL_MAX 2048

typedef struct {
    SDL_Window *win; SDL_Surface *scr; canvas ui, view; page *p;
    char addr[URL_MAX]; size_t cur; int editing, sel_all;
    char status[URL_MAX], hover[URL_MAX];
    int shown_sx, shown_sy; int w, h, mx, my, drag, drag_off, buttons_down, dirty_page, dirty_ui, quit, mute_dialogs, in_dialog, hbar;
    FILE *script; Uint32 wait_until;
    struct { page *pg; uint32_t node; int ax, ay, ah, w, n, hot, top, rows; } pop;
    page_opts opts;
    int menu, set_ua, set_js, set_images; char settings[512];
    SDL_Event q[1024]; int qhead, qtail;
} app;
static app A;
#ifndef DISABLE_GPU
static SDL_Renderer *gpu; static SDL_Texture *gpu_tex;
#endif

static int view_w(void) { return A.w - SB > 1 ? A.w - SB : 1; }
static int view_h(void) { int h = A.h - BAR_H - (A.hbar ? SB : 0); return h > 1 ? h : 1; }
typedef struct { int pos, len, max, track; } thumb;
static thumb bar_thumb(int horizontal) {
    int sx, sy; page_scroll(A.p, &sx, &sy); int view = horizontal ? view_w() : view_h(), doc = horizontal ? page_doc_width(A.p) : page_doc_height(A.p), s = horizontal ? sx : sy;
    thumb t = { 0, view, doc - view > 0 ? doc - view : 0, view };
    if (t.max) { t.len = (int)((long long)view * view / doc); if (t.len < 20) t.len = 20; t.pos = (int)((long long)(s > t.max ? t.max : s) * (view - t.len) / t.max); }
    return t;
}
static void scroll_to(int x, int y) { page_set_scroll(A.p, x, y); A.dirty_page = 1; }
static void scroll_by(int dx, int dy) { int sx, sy; page_scroll(A.p, &sx, &sy); scroll_to(sx + dx, sy + dy); }

static const struct { const char *name, *ua; } UA[] = {
    { "Parallax", "Mozilla/5.0 (X11; Linux x86_64) Parallax/0.1" },
    { "Mobile", "Mozilla/5.0 (Linux; Android 10; Mobile) Parallax/0.1" },
    { "Opera (original Wii)", "Opera/9.30 (Nintendo Wii; U; ; 3642; en)" },
    { "Nintendo 3DS", "Mozilla/5.0 (New Nintendo 3DS like iPhone) AppleWebKit/536.30 (KHTML, like Gecko) NX/3.0.0.5.22 Mobile NintendoBrowser/1.10.10166.JP" },
};
#define UA_N ((int)(sizeof UA / sizeof *UA))
static void settings_path(char *out, size_t cap, int scripted) {
    const char *e = getenv("PARALLAX_CONFIG"), *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
    out[0] = 0;
    if (e) snprintf(out, cap, "%s", e);
    else if (scripted) return;
    else if (x && *x) snprintf(out, cap, "%s/parallax/settings.txt", x);
    else if (h && *h) snprintf(out, cap, "%s/.config/parallax/settings.txt", h);
}
static void settings_load(void) {
    A.set_ua = 0; A.set_js = A.set_images = 1;
    FILE *f = A.settings[0] ? fopen(A.settings, "r") : 0; if (!f) return;
    char line[128]; int v;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "user_agent=%d", &v) == 1 && v >= 0 && v < UA_N) A.set_ua = v;
        else if (sscanf(line, "js=%d", &v) == 1) A.set_js = v != 0;
        else if (sscanf(line, "images=%d", &v) == 1) A.set_images = v != 0;
    }
    fclose(f);
}
static void settings_save(void) {
    if (!A.settings[0]) return;
    char dir[512]; snprintf(dir, sizeof dir, "%s", A.settings);
    for (char *s = dir + 1; (s = strchr(s, '/')); s++) { *s = 0; mkdir(dir, 0700); *s = '/'; }
    FILE *f = fopen(A.settings, "w"); if (!f) return;
    fprintf(f, "user_agent=%d\njs=%d\nimages=%d\n", A.set_ua, A.set_js, A.set_images); fclose(f);
}

#define BTN_N 3
#define BTN_Y 6
static int btn_x(int i) { return 6 + i * (BTN_W + 2); }
static int btn_at(int x, int y) { for (int i = 0; i < BTN_N; i++) if (x >= btn_x(i) && x < btn_x(i) + BTN_W && y >= BTN_Y && y < BTN_Y + BTN_W) return i; return -1; }
static int btn_enabled(int i) { return i == 2 ? page_loading(A.p) == 2 || strncmp(page_url(A.p), "about:", 6) != 0 : page_can_history(A.p, i ? 1 : -1); }
#define ADDR_X 114
#define ADDR_Y 7
#define ADDR_H 30
static int menu_x(void) { return A.w - BTN_W - 6; }
static int addr_w(void) { return menu_x() - ADDR_X - 6; }
#define MENU_N 5
#define MENU_ROW 34
static void menu_rect(int r[4]) { r[2] = A.w - 16 < 380 ? A.w - 16 : 380; r[3] = 48 + MENU_N * MENU_ROW + 8; r[0] = A.w - 8 - r[2]; r[1] = BAR_H + 4; }
static int menu_at(int x, int y) { int r[4]; menu_rect(r); if (x < r[0] || x >= r[0] + r[2] || y < r[1] + 48 || y >= r[1] + 48 + MENU_N * MENU_ROW) return -1; return (y - r[1] - 48) / MENU_ROW; }
static void menu_draw(void) {
    if (!A.menu) return;
    canvas *cv = &A.ui; int r[4]; menu_rect(r); int x = r[0], y = r[1], w = r[2], h = r[3], hot = menu_at(A.mx, A.my);
    for (int j = BAR_H; j < A.h; j++) for (int i = 0; i < A.w; i++) blend(cv, i, j, 0x000000, 60);
    round_box(cv, x, y, w, h, 12, UI_LINE, 0xffffff); text(cv, x + 18, y + 30, "Settings", 0, 18, UI_ACCENT, x, x + w);
    static const char *const name[MENU_N] = { "User agent", "JavaScript", "Images", "Start page", "Quit" };
    for (int i = 0; i < MENU_N; i++) {
        int ry = y + 48 + i * MENU_ROW, on = i == 1 ? A.set_js : i == 2 ? A.set_images : -1;
        if (i == hot) fill(cv, x + 2, ry, w - 4, MENU_ROW, UI_HOVER);
        fill(cv, x + 12, ry, w - 24, 1, UI_LINE);
        text(cv, x + 18, ry + 22, name[i], 0, 14, UI_TEXT, x, x + w);
        if (i == 0) { int tw = text(0, 0, 0, UA[A.set_ua].name, 0, 14, 0, 0, 0); text(cv, x + w - 18 - tw, ry + 22, UA[A.set_ua].name, 0, 14, UI_ACCENT, x, x + w); }
        else if (on >= 0) { int sx = x + w - 58; round_fill(cv, sx, ry + 7, 40, 20, 10, on ? UI_ACCENT : UI_OFF); round_fill(cv, on ? sx + 22 : sx + 2, ry + 9, 16, 16, 8, 0xffffff); }
    }
}
static void menu_close(void) { A.menu = 0; A.dirty_page = A.dirty_ui = 1; }
static void menu_toggle(void);
static int secure(void) { return !A.editing && !strncmp(A.addr, "https:", 6); }
static int addr_text_x(void) { return ADDR_X + (secure() ? 34 : 14); }
static void draw_toolbar(void) {
    canvas *cv = &A.ui; fill(cv, 0, 0, A.w, BAR_H, UI_BAR); fill(cv, 0, BAR_H - 1, A.w, 1, UI_LINE);
    int hot = A.my < BAR_H ? btn_at(A.mx, A.my) : -1;
    for (int i = 0; i < BTN_N; i++) { int on = btn_enabled(i); if (on && i == hot) round_fill(cv, btn_x(i), BTN_Y, BTN_W, BTN_W, 8, UI_HOVER); draw_icon(cv, i, btn_x(i), BTN_Y, on ? UI_TEXT : UI_OFF, page_loading(A.p) == 2); }
    if (A.menu || (A.my < BAR_H && A.mx >= menu_x() && A.mx < menu_x() + BTN_W)) round_fill(cv, menu_x(), BTN_Y, BTN_W, BTN_W, 8, UI_HOVER);
    for (int k = 0; k < 3; k++) fill(cv, menu_x() + 8, BTN_Y + 9 + k * 6, 16, 2, UI_TEXT);
    int aw = addr_w(); if (aw < 40) return;
    round_box(cv, ADDR_X, ADDR_Y, aw, ADDR_H, ADDR_H / 2, A.editing ? UI_ACCENT : UI_LINE, 0xffffff);
    if (A.editing) round_box(cv, ADDR_X + 1, ADDR_Y + 1, aw - 2, ADDR_H - 2, ADDR_H / 2 - 1, UI_ACCENT, 0xffffff);
    if (secure()) draw_lock(cv, ADDR_X + 14, ADDR_Y + 9, UI_MUTED);
    int tx = addr_text_x(), inner = ADDR_X + aw - 14 - tx;
    int cx = text(0, 0, 0, A.addr, A.addr + A.cur, 14, 0, 0, 0), off = A.editing && cx > inner ? cx - inner : 0, x = tx - off;
    if (A.editing && A.sel_all) { int tw = text(0, 0, 0, A.addr, 0, 14, 0, 0, 0); fill(cv, tx, ADDR_Y + 6, tw < inner ? tw : inner, 18, 0xc9dafc); }
    if (!A.addr[0]) text(cv, tx, ADDR_Y + 20, "Type an address", 0, 14, UI_OFF, tx, ADDR_X + aw - 10);
    text(cv, x, ADDR_Y + 20, A.addr, 0, 14, UI_TEXT, tx - 2, ADDR_X + aw - 10);
    if (A.editing && !A.sel_all) fill(cv, x + cx, ADDR_Y + 6, 1, 18, UI_TEXT);
    if (page_loading(A.p)) { int seg = A.w / 4, pos = (int)(SDL_GetTicks() / 3 % (unsigned)(A.w + seg)) - seg; fill(cv, pos, BAR_H - 2, seg, 2, UI_ACCENT); }
}
static void draw_status(void) {
    canvas *cv = &A.ui; const char *s = A.hover[0] ? A.hover : A.status; if (!s[0]) return;
    int tw = text(0, 0, 0, s, 0, 12, 0, 0, 0), max = A.w - SB - 24, w = (tw < max ? tw : max) + 16, y = BAR_H + view_h() - 28;
    round_box(cv, 6, y, w, 22, 6, UI_LINE, UI_BAR); text(cv, 14, y + 15, s, 0, 12, UI_MUTED, 10, 6 + w - 6);
}
static void fit_hbar(void) {
    page_sync(A.p); int need = page_doc_width(A.p) > view_w(); if (need == A.hbar) return;
    A.hbar = need; rd_canvas_free(&A.view); if (!rd_canvas_init(&A.view, view_w(), view_h())) exit(1);
    page_set_viewport(A.p, view_w(), view_h()); A.dirty_page = 1;
}
#define POP_ROW 20
static void pop_close(void) { if (A.pop.pg) { A.pop.pg = 0; A.dirty_ui = 1; } }
static void pop_rect(int r[4]) {
    int h = A.pop.rows * POP_ROW + 2, y = A.pop.ay + A.pop.ah, x = A.pop.ax;
    if (y + h > BAR_H + view_h() && A.pop.ay - h >= BAR_H) y = A.pop.ay - h;
    if (x + A.pop.w > view_w()) x = view_w() - A.pop.w;
    r[0] = x < 0 ? 0 : x; r[1] = y; r[2] = A.pop.w; r[3] = h;
}
static void pop_show(int i) { if (i < A.pop.top) A.pop.top = i; if (i >= A.pop.top + A.pop.rows) A.pop.top = i - A.pop.rows + 1; }
static int pop_open(int x, int y) {
    int sx, sy, rc[4], cur = 0; uint32_t node = 0; page_scroll(A.p, &sx, &sy);
    page *pg = page_select_at(A.p, x + sx, y - BAR_H + sy, &node, rc); if (!pg) return 0;
    int n = page_select_info(A.p, pg, node, &cur); if (n <= 0) return 0;
    A.pop.pg = pg; A.pop.node = node; A.pop.n = n; A.pop.ax = rc[0] - sx; A.pop.ay = rc[1] - sy + BAR_H; A.pop.ah = rc[3];
    int below = BAR_H + view_h() - A.pop.ay - A.pop.ah, above = A.pop.ay - BAR_H, room = ((below > above ? below : above) - 2) / POP_ROW;
    A.pop.rows = n < room ? n : room; if (A.pop.rows > 20) A.pop.rows = 20; if (A.pop.rows < 1) A.pop.rows = 1;
    A.pop.w = rc[2]; for (int i = 0; i < n && i < 500; i++) { char b[256]; if (!page_select_label(pg, node, i, b, sizeof b)) continue; int w = text(0, 0, 0, b, 0, 13, 0, 0, 0) + 20; if (w > A.pop.w) A.pop.w = w; }
    if (A.pop.w > view_w()) A.pop.w = view_w();
    A.pop.hot = cur; A.pop.top = 0; pop_show(cur < 0 ? 0 : cur); A.dirty_ui = 1; return 1;
}
static void pop_draw(void) {
    int cur, r[4]; if (!A.pop.pg) return; if (page_select_info(A.p, A.pop.pg, A.pop.node, &cur) != A.pop.n) { A.pop.pg = 0; return; }
    pop_rect(r); round_box(&A.ui, r[0], r[1], r[2], r[3], 4, UI_OFF, 0xffffff);
    for (int k = 0; k < A.pop.rows; k++) {
        int i = A.pop.top + k, y = r[1] + 1 + k * POP_ROW; char b[256]; int st = page_select_label(A.pop.pg, A.pop.node, i, b, sizeof b); if (!st) break;
        if (i == A.pop.hot) fill(&A.ui, r[0] + 1, y, r[2] - 2, POP_ROW, UI_ACCENT);
        text(&A.ui, r[0] + 6, y + 15, b, 0, 13, i == A.pop.hot ? 0xffffff : st < 0 ? 0x909090 : 0x000000, r[0] + 1, r[0] + r[2] - 1);
    }
    if (A.pop.n > A.pop.rows) { int th = (r[3] - 2) * A.pop.rows / A.pop.n; if (th < 8) th = 8; int ty = r[1] + 1 + (r[3] - 2 - th) * A.pop.top / (A.pop.n - A.pop.rows); fill(&A.ui, r[0] + r[2] - 6, ty, 4, th, 0x8a8a8a); }
}
static int pop_row_at(int x, int y) { int r[4]; pop_rect(r); if (x < r[0] || x >= r[0] + r[2] || y < r[1] + 1 || y >= r[1] + r[3] - 1) return -1; return A.pop.top + (y - r[1] - 1) / POP_ROW; }
static void pop_pick(int i) {
    char b[8]; int cur; if (A.pop.pg && page_select_info(A.p, A.pop.pg, A.pop.node, &cur) > 0) { if (page_select_label(A.pop.pg, A.pop.node, i, b, sizeof b) < 0) return; page *pg = A.pop.pg; pop_close(); page_select_pick(pg, A.pop.node, i); A.dirty_page = 1; return; }
    pop_close();
}
static void pop_move(int d) { int i = A.pop.hot + d; if (i < 0) i = 0; if (i >= A.pop.n) i = A.pop.n - 1; A.pop.hot = i; pop_show(i); A.dirty_ui = 1; }
static void compose(void) {
    if (A.dirty_page && !A.in_dialog) fit_hbar();
    if (A.dirty_page) { int sx, sy; page_scroll(A.p, &sx, &sy); page_render_view(A.p, &A.view, sx, sy); A.shown_sx = sx; A.shown_sy = sy; A.dirty_page = 0; if (page_oom(A.p)) snprintf(A.status, sizeof A.status, "Out of memory: the page was stopped"); }
    for (int y = 0; y < view_h(); y++) memcpy(&A.ui.px[(y + BAR_H) * A.ui.w], &A.view.px[y * A.view.w], (size_t)view_w() * 4);
    double r[4];
    if (!A.editing && page_focus_rect(A.p, r)) {
        int sx, sy; page_scroll(A.p, &sx, &sy); int x = (int)r[0] - sx - 1, y = (int)r[1] - sy - 1, w = (int)r[2] + 2, h = (int)r[3] + 2;
        if (x >= 0 && y >= 0 && x + w <= view_w() && y + h <= view_h()) frame(&A.ui, x, y + BAR_H, w, h, 0x2060d0);
    }
    fill(&A.ui, view_w(), BAR_H, SB, view_h(), UI_BAR); thumb v = bar_thumb(0); if (v.max) round_fill(&A.ui, view_w() + 3, BAR_H + v.pos + 1, SB - 6, v.len - 2, 3, UI_OFF);
    if (A.hbar) { thumb t = bar_thumb(1); fill(&A.ui, 0, A.h - SB, A.w, SB, UI_BAR); round_fill(&A.ui, t.pos + 1, A.h - SB + 3, t.len - 2, SB - 6, 3, UI_OFF); }
    pop_draw();
    draw_toolbar(); draw_status(); menu_draw();
}
static void gpu_open(void) {
#ifndef DISABLE_GPU
    const char *v = getenv("DISABLE_GPU"); if (v && *v && strcmp(v, "0")) return;
    gpu = SDL_CreateRenderer(A.win, -1, SDL_RENDERER_ACCELERATED);
    SDL_RendererInfo ri; if (getenv("PARALLAX_TIMING")) fprintf(stderr, "[gpu] %s\n", gpu && !SDL_GetRendererInfo(gpu, &ri) ? ri.name : "none, using the window surface");
#endif
}
static void gpu_close(void) {
#ifndef DISABLE_GPU
    if (gpu_tex) SDL_DestroyTexture(gpu_tex); gpu_tex = 0; if (gpu) SDL_DestroyRenderer(gpu); gpu = 0;
#endif
}
static int gpu_show(void) {
#ifndef DISABLE_GPU
    if (!gpu) return 0;
    int tw = 0, th = 0; if (gpu_tex) SDL_QueryTexture(gpu_tex, 0, 0, &tw, &th);
    if (tw != A.ui.w || th != A.ui.h) { if (gpu_tex) SDL_DestroyTexture(gpu_tex); gpu_tex = SDL_CreateTexture(gpu, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, A.ui.w, A.ui.h); }
    if (!gpu_tex || SDL_UpdateTexture(gpu_tex, 0, A.ui.px, A.ui.w * 4) || SDL_RenderCopy(gpu, gpu_tex, 0, 0)) { gpu_close(); return 0; }
    SDL_RenderPresent(gpu); return 1;
#else
    return 0;
#endif
}
static void show(void) {
    if (gpu_show()) return;
    A.scr = SDL_GetWindowSurface(A.win); if (!A.scr) return;
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormatFrom(A.ui.px, A.ui.w, A.ui.h, 32, A.ui.w * 4, SDL_PIXELFORMAT_ARGB8888); if (!s) return;
    SDL_BlitSurface(s, 0, A.scr, 0); SDL_FreeSurface(s); SDL_UpdateWindowSurface(A.win);
}
static void refresh(void) { compose(); show(); }
static void resize(int w, int h) {
    pop_close();
    if (w < 200) w = 200; if (h < 120) h = 120; A.w = w; A.h = h;
    rd_canvas_free(&A.ui); rd_canvas_free(&A.view); if (!rd_canvas_init(&A.ui, w, h) || !rd_canvas_init(&A.view, view_w(), view_h())) exit(1);
    if (A.p) page_set_viewport(A.p, view_w(), view_h()); A.dirty_page = A.dirty_ui = 1;
}

static const char *script_key(const char *name, SDL_Keycode *k) {
    static const struct { const char *n; SDL_Keycode k; } t[] = { { "enter", SDLK_RETURN }, { "tab", SDLK_TAB }, { "esc", SDLK_ESCAPE }, { "backspace", SDLK_BACKSPACE }, { "delete", SDLK_DELETE }, { "up", SDLK_UP }, { "down", SDLK_DOWN },
        { "left", SDLK_LEFT }, { "right", SDLK_RIGHT }, { "pageup", SDLK_PAGEUP }, { "pagedown", SDLK_PAGEDOWN }, { "home", SDLK_HOME }, { "end", SDLK_END }, { "f5", SDLK_F5 }, { "space", SDLK_SPACE } };
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) if (!strcmp(name, t[i].n)) { *k = t[i].k; return name; }
    if (strlen(name) == 1) { *k = (SDL_Keycode)name[0]; return name; }
    return 0;
}
static void push_event(const SDL_Event *e) { if (A.qtail < (int)(sizeof A.q / sizeof *A.q)) A.q[A.qtail++] = *e; }
static void push_button(Uint32 type, int x, int y) { SDL_Event e; memset(&e, 0, sizeof e); e.type = type; e.button.button = SDL_BUTTON_LEFT; e.button.x = x; e.button.y = y; push_event(&e); }
static void push_motion(int x, int y) { SDL_Event e; memset(&e, 0, sizeof e); e.type = SDL_MOUSEMOTION; e.motion.x = x; e.motion.y = y; push_event(&e); }
static void script_step(void) {
    char line[1024], cmd[32], a[900]; int x = 0, y = 0;
    if (!fgets(line, sizeof line, A.script)) { A.quit = 1; return; }
    line[strcspn(line, "\n")] = 0; a[0] = 0; if (sscanf(line, "%31s %899[^\n]", cmd, a) < 1 || cmd[0] == '#') return;
    if (!strcmp(cmd, "quit")) A.quit = 1;
    else if (!strcmp(cmd, "mem")) { mem_report_csv(plat_log); fprintf(stderr, "js_live_heap,%zu\njs_ast_arena,%zu\n", page_js_heap(A.p), page_js_ast(A.p)); }
    else if (!strcmp(cmd, "idle")) { if (page_loading(A.p) && (!A.wait_until || !SDL_TICKS_PASSED(SDL_GetTicks(), A.wait_until + 30000))) { fseek(A.script, -(long)(strlen(line) + 1), SEEK_CUR); SDL_Delay(20); } }
    else if (!strcmp(cmd, "wait")) A.wait_until = SDL_GetTicks() + (Uint32)atoi(a);
    else if (!strcmp(cmd, "js")) { static char out[4000]; page_eval(A.p, a, out, sizeof out); printf("js: %s\n", out); fflush(stdout); }
    else if (!strcmp(cmd, "shot")) { if (!A.in_dialog) refresh(); rd_write_png(&A.ui, a); }
    else if (!strcmp(cmd, "print")) { printf("%s=%s\n", a, !strcmp(a, "url") ? page_url(A.p) : !strcmp(a, "title") ? page_title(A.p) : !strcmp(a, "addr") ? A.addr : A.hover[0] ? A.hover : A.status); fflush(stdout); }
    else if (!strcmp(cmd, "click") && sscanf(a, "%d %d", &x, &y) == 2) { push_motion(x, y); push_button(SDL_MOUSEBUTTONDOWN, x, y); push_button(SDL_MOUSEBUTTONUP, x, y); }
    else if (!strcmp(cmd, "move") && sscanf(a, "%d %d", &x, &y) == 2) push_motion(x, y);
    else if (!strcmp(cmd, "down") && sscanf(a, "%d %d", &x, &y) == 2) push_button(SDL_MOUSEBUTTONDOWN, x, y);
    else if (!strcmp(cmd, "up") && sscanf(a, "%d %d", &x, &y) == 2) push_button(SDL_MOUSEBUTTONUP, x, y);
    else if (!strcmp(cmd, "wheel") && sscanf(a, "%d %d", &y, &x) >= 1) { SDL_Event e; memset(&e, 0, sizeof e); e.type = SDL_MOUSEWHEEL; e.wheel.y = -y; e.wheel.x = x; push_event(&e); }
    else if (!strcmp(cmd, "text")) { for (const char *s = a; *s;) { const char *b = s; utf8_next(&s); SDL_Event e; memset(&e, 0, sizeof e); e.type = SDL_TEXTINPUT; memcpy(e.text.text, b, (size_t)(s - b)); push_event(&e); } }
    else if (!strcmp(cmd, "key")) { char n[32] = "", m[32] = ""; sscanf(a, "%31s %31s", n, m); SDL_Keycode k; if (!script_key(n, &k)) return;
        SDL_Event e; memset(&e, 0, sizeof e); e.type = SDL_KEYDOWN; e.key.keysym.sym = k; e.key.keysym.mod = !strcmp(m, "ctrl") ? KMOD_LCTRL : !strcmp(m, "alt") ? KMOD_LALT : !strcmp(m, "shift") ? KMOD_LSHIFT : 0; push_event(&e); if (k == SDLK_SPACE) { SDL_Event t; memset(&t, 0, sizeof t); t.type = SDL_TEXTINPUT; strcpy(t.text.text, " "); push_event(&t); } e.type = SDL_KEYUP; push_event(&e); }
    else fprintf(stderr, "auto: unknown: %s\n", line);
}
static void lag(const char *what, Uint32 *t) { static int on = -1; if (on < 0) on = getenv("PARALLAX_TIMING") != 0; if (!on) return; Uint32 n = SDL_GetTicks(); if (n - *t >= 30) fprintf(stderr, "[lag] %s %u ms\n", what, (unsigned)(n - *t)); *t = n; }
static int next_event(SDL_Event *e, int timeout) {
    if (!A.script) return SDL_WaitEventTimeout(e, timeout);
    SDL_Event real; while (SDL_PollEvent(&real)) if (real.type == SDL_QUIT) A.quit = 1;
    if (A.qhead == A.qtail) { A.qhead = A.qtail = 0; if (SDL_TICKS_PASSED(SDL_GetTicks(), A.wait_until)) script_step(); else SDL_Delay(5); }
    if (A.qhead == A.qtail) return 0;
    *e = A.q[A.qhead++]; return 1;
}

static int dialog(int kind, const char *msg, const char *def, char *out, int cap) {
    if (A.mute_dialogs || A.quit) return 0;
    char in[512]; snprintf(in, sizeof in, "%s", def ? def : ""); int result = -1, preset = 1;
    compose(); A.in_dialog = 1; canvas back; if (!rd_canvas_init(&back, A.ui.w, A.ui.h)) return 0; memcpy(back.px, A.ui.px, (size_t)back.w * (size_t)back.h * 4);
    fprintf(stderr, "[%s] %s\n", kind == 0 ? "alert" : kind == 1 ? "confirm" : "prompt", msg);
    while (result < 0) {
        memcpy(A.ui.px, back.px, (size_t)back.w * (size_t)back.h * 4);
        int bw = A.w - 40 < 440 ? A.w - 40 : 440, bh = kind == 2 ? 170 : 140, bx = (A.w - bw) / 2, by = BAR_H + 20;
        for (int y = BAR_H; y < A.h; y++) for (int x = 0; x < A.w; x++) blend(&A.ui, x, y, 0x000000, 70);
        round_box(&A.ui, bx, by, bw, bh, 10, UI_LINE, 0xffffff);
        const char *s = msg; for (int line = 0; line < 3 && *s; line++) {
            const char *e = s; while (*e && *e != '\n') { const char *n = e; utf8_next(&n); if (text(0, 0, 0, s, n, 14, 0, 0, 0) > bw - 32) break; e = n; }
            text(&A.ui, bx + 16, by + 28 + line * 19, s, e, 14, 0x101010, bx, bx + bw - 8); s = *e == '\n' ? e + 1 : e; }
        if (kind == 2) { round_box(&A.ui, bx + 16, by + 88, bw - 32, 24, 5, UI_ACCENT, 0xffffff); int tw = text(&A.ui, bx + 22, by + 105, in, 0, 14, 0x101010, bx + 18, bx + bw - 18); fill(&A.ui, bx + 23 + tw, by + 92, 1, 16, 0); }
        int okx = bx + bw - 90, cax = bx + bw - 180, yb = by + bh - 36;
        round_fill(&A.ui, okx, yb, 74, 26, 6, UI_ACCENT); text(&A.ui, okx + 27, yb + 18, "OK", 0, 14, 0xffffff, 0, A.w);
        if (kind) { round_box(&A.ui, cax, yb, 82, 26, 6, UI_OFF, 0xffffff); text(&A.ui, cax + 19, yb + 18, "Cancel", 0, 13, UI_TEXT, 0, A.w); }
        text(&A.ui, bx + 16, yb + 18, "Shift+Esc: no more dialogs", 0, 11, 0x707070, bx, kind ? cax - 6 : okx - 6);
        show();
        SDL_Event e; if (!next_event(&e, 100)) { if (A.quit) result = 0; continue; }
        if (e.type == SDL_QUIT) { A.quit = 1; result = 0; }
        else if (e.type == SDL_KEYDOWN) {
            SDL_Keycode k = e.key.keysym.sym;
            if (k == SDLK_RETURN || k == SDLK_KP_ENTER) result = 1;
            else if (k == SDLK_ESCAPE) { result = 0; if (e.key.keysym.mod & KMOD_SHIFT) A.mute_dialogs = 1; }
            else if (k == SDLK_BACKSPACE) { size_t l = strlen(in); while (l && ((unsigned char)in[--l] & 0xc0) == 0x80) {} in[l] = 0; preset = 0; }
        }
        else if (e.type == SDL_TEXTINPUT && kind == 2) { if (preset) { in[0] = 0; preset = 0; } if (strlen(in) + strlen(e.text.text) < sizeof in - 1) strcat(in, e.text.text); }
        else if (e.type == SDL_MOUSEBUTTONDOWN) { int x = e.button.x, y = e.button.y; if (y >= yb && y < yb + 26) { if (x >= okx && x < okx + 74) result = 1; else if (kind && x >= cax && x < cax + 82) result = 0; } }
    }
    memcpy(A.ui.px, back.px, (size_t)back.w * (size_t)back.h * 4); rd_canvas_free(&back); show(); A.in_dialog = 0;
    if (result && kind == 2 && out && cap > 0) snprintf(out, (size_t)cap, "%s", in);
    return result;
}
static void on_alert(void *u, const char *m) { (void)u; dialog(0, m, 0, 0, 0); }
static int on_confirm(void *u, const char *m) { (void)u; return dialog(1, m, 0, 0, 0); }
static int on_prompt(void *u, const char *m, const char *d, char *out, int cap) { (void)u; return dialog(2, m, d, out, cap); }

static int on_busy(void *u) {
    (void)u; if (A.script || A.in_dialog || !A.ui.px) return 0;
    SDL_PumpEvents(); SDL_Event ev[64]; int n = SDL_PeepEvents(ev, 64, SDL_PEEKEVENT, SDL_FIRSTEVENT, SDL_LASTEVENT), stop = 0;
    for (int i = 0; i < n; i++) {
        if (ev[i].type == SDL_QUIT) { A.quit = 1; stop = 1; }
        else if (ev[i].type == SDL_KEYDOWN && ev[i].key.keysym.sym == SDLK_ESCAPE) stop = 1;
        else if (ev[i].type == SDL_MOUSEBUTTONDOWN && btn_at(ev[i].button.x, ev[i].button.y) == 2) stop = 1;
    }
    int seg = A.w / 4, pos = (int)(SDL_GetTicks() / 3 % (unsigned)(A.w + seg)) - seg;
    fill(&A.ui, 0, BAR_H - 2, A.w, 2, UI_LINE); fill(&A.ui, pos, BAR_H - 2, seg, 2, UI_ACCENT); show();
    return stop;
}
static void set_address(const char *u) { snprintf(A.addr, sizeof A.addr, "%s", u); A.cur = strlen(A.addr); }
static char g_failed[URL_MAX];
static const char *shown_url(void) { return g_failed[0] ? g_failed : page_url(A.p); }
static void arrived(int ok, const char *what) {
    pop_close();
    if (ok) g_failed[0] = 0; else if (strchr(what, ':') || strchr(what, '/') || strchr(what, '.')) { snprintf(g_failed, sizeof g_failed, "%s", what); if (!A.editing) set_address(g_failed); }
    if (ok) { if (!A.editing) set_address(page_url(A.p)); A.status[0] = 0; A.mute_dialogs = 0; }
    else snprintf(A.status, sizeof A.status, "Cannot load: %.900s%s%s", what, res_last_error()[0] ? " - " : "", res_last_error());
    const char *t = page_title(A.p); char title[320]; snprintf(title, sizeof title, "%s%sParallax", t ? t : "", t && *t ? " - " : ""); SDL_SetWindowTitle(A.win, title);
    A.hover[0] = 0; A.dirty_page = A.dirty_ui = 1;
}
static char g_loading[URL_MAX];
static void busy(const char *u) { snprintf(g_loading, sizeof g_loading, "%s", u); snprintf(A.status, sizeof A.status, "Loading %s ...", u); A.hover[0] = 0; A.dirty_ui = 1; refresh(); }
static void started(int ok, const char *what) { if (ok && page_loading(A.p) == 2) { A.dirty_page = A.dirty_ui = 1; return; } arrived(ok, what); }
static void poll_load(void) { int r = page_load_poll(A.p); if (r) arrived(r > 0, g_loading); }
static void open_url(const char *in) {
    char u[URL_MAX]; while (isspace((unsigned char)*in)) in++; if (!*in) return;
    if (!strncmp(in, "~/", 2) && getenv("HOME")) snprintf(u, sizeof u, "%s%s", getenv("HOME"), in + 1); else snprintf(u, sizeof u, "%s", in);
    size_t n = strlen(u); while (n && isspace((unsigned char)u[n - 1])) u[--n] = 0;
    if (!strstr(u, "://") && strncmp(u, "about:", 6) && strncmp(u, "data:", 5) && strncmp(u, "file:", 5) && u[0] != '/' && u[0] != '.' && access(u, F_OK)) {
        char t[URL_MAX];
        if (!strchr(u, ' ') && (strchr(u, '.') || !strncmp(u, "localhost", 9))) snprintf(t, sizeof t, "%s%.2000s", strncmp(u, "localhost", 9) ? "https://" : "http://", u);
        else ui_search_url(u, t, sizeof t);
        strcpy(u, t);
    }
    busy(u); int ok = page_load(A.p, u); started(ok, u); if (!ok) A.editing = 0;
}
static void history(int d) { pop_close(); if (page_history(A.p, d)) { if (page_loading(A.p) == 2) busy("history"); else arrived(1, ""); } }
static void reload(void) { pop_close(); char u[URL_MAX]; snprintf(u, sizeof u, "%s", shown_url()); if (!strncmp(u, "about:", 6)) return; busy(u); started(page_load(A.p, u), u); }
static void stop_loading(void) { page_load_cancel(A.p); A.status[0] = 0; g_failed[0] = 0; set_address(page_url(A.p)); A.dirty_ui = 1; }
static void follow(void) {
    for (int i = 0; i < 4; i++) {
        const char *u = page_pending_url(A.p, 0); if (!u) return; char t[URL_MAX]; snprintf(t, sizeof t, "%s", u); busy(t);
        int ok = page_follow(A.p); if (!ok && !strcmp(page_url(A.p), t)) ok = 1;
        started(ok, t);
    }
}
static void on_open_window(void *u, const char *url, const char *name) { (void)u; (void)name; snprintf(A.status, sizeof A.status, "window.open: %.1900s (type it into the address bar)", url); A.dirty_ui = 1; }

static int mods_of(int m) { return (m & KMOD_SHIFT ? 1 : 0) | (m & KMOD_CTRL ? 2 : 0) | (m & KMOD_ALT ? 4 : 0); }
static void addr_insert(const char *s) {
    if (A.sel_all) { A.addr[0] = 0; A.cur = 0; A.sel_all = 0; }
    for (; *s; s++) { size_t l = strlen(A.addr); if (l + 1 >= sizeof A.addr) break; if ((unsigned char)*s < 32) continue; memmove(A.addr + A.cur + 1, A.addr + A.cur, l - A.cur + 1); A.addr[A.cur++] = *s; }
    A.dirty_ui = 1;
}
static void addr_focus(void) { A.editing = 1; A.sel_all = 1; A.cur = strlen(A.addr); A.dirty_ui = 1; }
static void addr_leave(void) { A.editing = 0; set_address(shown_url()); A.dirty_ui = 1; }
static size_t prev_char(size_t i) { while (i && ((unsigned char)A.addr[--i] & 0xc0) == 0x80) {} return i; }
static size_t next_char(size_t i) { if (A.addr[i]) i++; while (((unsigned char)A.addr[i] & 0xc0) == 0x80) i++; return i; }
static void addr_key(SDL_Keycode k, int mod) {
    size_t l = strlen(A.addr);
    if (k == SDLK_RETURN || k == SDLK_KP_ENTER) { A.editing = 0; char u[URL_MAX]; snprintf(u, sizeof u, "%s", A.addr); open_url(u); return; }
    if (k == SDLK_ESCAPE) { addr_leave(); return; }
    if ((mod & KMOD_CTRL) && k == 'a') { A.sel_all = 1; }
    else if ((mod & KMOD_CTRL) && k == 'c') SDL_SetClipboardText(A.addr);
    else if ((mod & KMOD_CTRL) && k == 'v') { char *c = SDL_GetClipboardText(); if (c) { addr_insert(c); SDL_free(c); } }
    else if ((k == SDLK_BACKSPACE || k == SDLK_DELETE) && A.sel_all) { A.addr[0] = 0; A.cur = 0; A.sel_all = 0; }
    else if (k == SDLK_BACKSPACE && A.cur) { size_t p = prev_char(A.cur); memmove(A.addr + p, A.addr + A.cur, l - A.cur + 1); A.cur = p; }
    else if (k == SDLK_DELETE && A.addr[A.cur]) { size_t n = next_char(A.cur); memmove(A.addr + A.cur, A.addr + n, l - n + 1); }
    else if (k == SDLK_LEFT) { A.cur = A.sel_all ? 0 : prev_char(A.cur); A.sel_all = 0; }
    else if (k == SDLK_RIGHT) { A.cur = A.sel_all ? l : next_char(A.cur); A.sel_all = 0; }
    else if (k == SDLK_HOME) { A.cur = 0; A.sel_all = 0; }
    else if (k == SDLK_END) { A.cur = l; A.sel_all = 0; }
    A.dirty_ui = 1;
}
static int dom_key(SDL_Keycode k) {
    switch (k) {
    case SDLK_RETURN: case SDLK_KP_ENTER: return 13; case SDLK_TAB: return 9; case SDLK_BACKSPACE: return 8; case SDLK_ESCAPE: return 27; case SDLK_DELETE: return 46;
    case SDLK_LEFT: return 37; case SDLK_UP: return 38; case SDLK_RIGHT: return 39; case SDLK_DOWN: return 40; case SDLK_PAGEUP: return 33; case SDLK_PAGEDOWN: return 34; case SDLK_HOME: return 36; case SDLK_END: return 35;
    default: return 0;
    }
}
static void default_scroll(int key, int mods) {
    int page = view_h() - 40 > 20 ? view_h() - 40 : 20;
    switch (key) {
    case 38: scroll_by(0, -40); break; case 40: scroll_by(0, 40); break; case 37: scroll_by(-40, 0); break; case 39: scroll_by(40, 0); break;
    case 33: scroll_by(0, -page); break; case 34: scroll_by(0, page); break; case 32: scroll_by(0, mods & 1 ? -page : page); break;
    case 36: scroll_to(0, 0); break; case 35: scroll_to(0, page_doc_height(A.p)); break;
    default: break;
    }
}
static void key_down(SDL_Keycode k, int mod) {
    if (A.pop.pg) {
        if (k == SDLK_UP) pop_move(-1); else if (k == SDLK_DOWN) pop_move(1); else if (k == SDLK_PAGEUP) pop_move(-A.pop.rows); else if (k == SDLK_PAGEDOWN) pop_move(A.pop.rows);
        else if (k == SDLK_HOME) pop_move(-A.pop.n); else if (k == SDLK_END) pop_move(A.pop.n);
        else if (k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_TAB) pop_pick(A.pop.hot); else if (k == SDLK_ESCAPE) pop_close(); else if ((mod & KMOD_CTRL) && (k == 'q' || k == 'w')) A.quit = 1;
        return;
    }
    if ((mod & KMOD_CTRL) && (k == 'q' || k == 'w')) { A.quit = 1; return; }
    if (k == SDLK_F10 || ((mod & KMOD_ALT) && k == 'm')) { menu_toggle(); return; }
    if (A.menu) { if (k == SDLK_ESCAPE) menu_close(); return; }
    if (k == SDLK_ESCAPE && page_loading(A.p) == 2) { stop_loading(); return; }
    if (((mod & KMOD_CTRL) && k == 'l') || k == SDLK_F6) { addr_focus(); return; }
    if (k == SDLK_F5 || ((mod & KMOD_CTRL) && k == 'r')) { reload(); return; }
    if ((mod & KMOD_ALT) && (k == SDLK_LEFT || k == SDLK_RIGHT)) { history(k == SDLK_LEFT ? -1 : 1); return; }
    if (A.editing) { addr_key(k, mod); return; }
    if ((mod & KMOD_CTRL) && (k == 'c' || k == 'x')) { char *t = page_selected_text(A.p, k == 'x'); if (t) { SDL_SetClipboardText(t); if (A.script) printf("copied=%s\n", t); free(t); A.dirty_page = 1; } return; }
    if ((mod & KMOD_CTRL) && k == 'a') { if (!page_key(A.p, 'A', 0, mods_of(mod), 1)) { page_select_all(A.p); A.dirty_page = 1; } return; }
    if ((mod & KMOD_CTRL) && k == 'v') { char *c = SDL_GetClipboardText(); for (const char *s = c ? c : ""; *s;) { uint32_t cp = utf8_next(&s); if (cp >= 32) page_key(A.p, 0, (int)cp, 0, 1); } SDL_free(c); A.dirty_page = 1; return; }
    int m = mods_of(mod), d = dom_key(k);
    if (!d && (mod & (KMOD_CTRL | KMOD_ALT)) && k >= 'a' && k <= 'z') d = toupper((int)k);
    if (d) { if (!page_key(A.p, d, 0, m, 1)) default_scroll(d, m); A.dirty_ui = 1; }
}
static void key_up(SDL_Keycode k, int mod) { int d = dom_key(k); if (!d && k >= 32 && k < 127) d = toupper((int)k); if (d && !A.editing) page_key(A.p, d, 0, mods_of(mod), 0); }
static void text_input(const char *s) {
    if (A.editing) { addr_insert(s); return; }
    while (*s) { uint32_t cp = utf8_next(&s); int code = cp < 128 && isalnum((int)cp) ? toupper((int)cp) : cp == 32 ? 32 : 0; if (!page_key(A.p, code, (int)cp, 0, 1) && cp == 32) default_scroll(32, SDL_GetModState() & KMOD_SHIFT ? 1 : 0); A.dirty_ui = 1; }
}
static void pointer(int type, int x, int y) {
    int sx, sy; page_scroll(A.p, &sx, &sy); page_set_modifiers(A.p, mods_of(SDL_GetModState())); page_pointer(A.p, type, x + sx, y - BAR_H + sy);
}
static int in_view(int x, int y) { return x >= 0 && x < view_w() && y >= BAR_H && y < BAR_H + view_h(); }
static void drag_bar(int x, int y) {
    int hor = A.drag == 2; thumb t = bar_thumb(hor); if (!t.max || t.track <= t.len) return;
    int s = (int)((long long)((hor ? x : y - BAR_H) - A.drag_off) * t.max / (t.track - t.len)), sx, sy; page_scroll(A.p, &sx, &sy); if (s < 0) s = 0;
    scroll_to(hor ? s : sx, hor ? sy : s);
}
static void file_pick(int x, int y) {
    int sx, sy; uint32_t node = 0; page_scroll(A.p, &sx, &sy); page *pg = page_file_at(A.p, x + sx, y - BAR_H + sy, &node); if (!pg) return;
    char path[512]; A.buttons_down = 0; if (dialog(2, "File to upload (path):", "", path, sizeof path) > 0) page_file_set(pg, node, path);
    A.dirty_page = 1;
}
static const char START[];
static void start_page(void);
static void apply_settings(void) {
    A.opts.js = A.set_js; A.opts.images = A.set_images; A.opts.user_agent = UA[A.set_ua].ua;
    page_set_options(A.p, &A.opts);
}
static void menu_pick(int i) {
    if (i == 0) A.set_ua = (A.set_ua + 1) % UA_N; else if (i == 1) A.set_js = !A.set_js; else if (i == 2) A.set_images = !A.set_images;
    else if (i == 3) { menu_close(); start_page(); return; }
    else { A.quit = 1; return; }
    settings_save(); apply_settings(); reload(); A.dirty_page = A.dirty_ui = 1;
}
static void menu_toggle(void) { if (A.menu) { menu_close(); return; } pop_close(); if (A.editing) addr_leave(); A.menu = 1; A.dirty_ui = 1; }
static void mouse_down(int x, int y, int button) {
    if (button == SDL_BUTTON_X1) { history(-1); return; } if (button == SDL_BUTTON_X2) { history(1); return; }
    if (button != SDL_BUTTON_LEFT) return;
    if (A.pop.pg) { int i = pop_row_at(x, y); if (i >= 0) pop_pick(i); else pop_close(); return; }
    if (A.menu) {
        int i = menu_at(x, y), r[4]; menu_rect(r);
        if (i >= 0) menu_pick(i); else if (!(x >= r[0] && y >= r[1] && x < r[0] + r[2] && y < r[1] + r[3])) menu_close();
        return;
    }
    if (y < BAR_H) {
        if (x >= menu_x()) { if (x < menu_x() + BTN_W) menu_toggle(); return; }
        if (x >= ADDR_X) { if (!A.editing) addr_focus(); else { A.sel_all = 0; size_t i = 0; while (A.addr[i] && addr_text_x() + text(0, 0, 0, A.addr, A.addr + next_char(i), 14, 0, 0, 0) <= x) i = next_char(i); A.cur = i; A.dirty_ui = 1; } return; }
        if (A.editing) addr_leave();
        int i = btn_at(x, y); if (i < 0 || !btn_enabled(i)) return;
        if (i < 2) history(i ? 1 : -1); else if (page_loading(A.p) == 2) stop_loading(); else reload();
        return;
    }
    if (A.editing) addr_leave();
    int hor = A.hbar && y >= A.h - SB && x < view_w(), ver = x >= view_w() && y < BAR_H + view_h();
    if (hor || ver) {
        thumb t = bar_thumb(hor); int c = hor ? x : y - BAR_H; if (!t.max) return;
        A.drag = hor ? 2 : 1; A.drag_off = c >= t.pos && c < t.pos + t.len ? c - t.pos : t.len / 2; drag_bar(x, y); return;
    }
    if (in_view(x, y)) { A.buttons_down = 1; pointer(1, x, y); A.dirty_ui = 1; if (pop_open(x, y)) A.buttons_down = 0; else file_pick(x, y); }
}
static void mouse_move(int x, int y) {
    if (y < BAR_H || A.my < BAR_H) A.dirty_ui = 1;
    A.mx = x; A.my = y;
    if (A.menu) { A.dirty_page = A.dirty_ui = 1; return; }
    if (A.drag) { drag_bar(x, y); return; }
    if (A.pop.pg) { int i = pop_row_at(x, y); if (i >= 0 && i < A.pop.n && i != A.pop.hot) { A.pop.hot = i; A.dirty_ui = 1; } return; }
    char u[URL_MAX] = "";
    if (in_view(x, y)) { pointer(0, x, y); int sx, sy; page_scroll(A.p, &sx, &sy); page_link_at(A.p, x + sx, y - BAR_H + sy, u, sizeof u); }
    if (strcmp(u, A.hover)) {
        static SDL_Cursor *arrow, *hand; if (!arrow) { arrow = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_ARROW); hand = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_HAND); }
        snprintf(A.hover, sizeof A.hover, "%s", u); if (u[0] ? hand != 0 : arrow != 0) SDL_SetCursor(u[0] ? hand : arrow); A.dirty_ui = 1;
    }
}
static void handle(const SDL_Event *e) {
    switch (e->type) {
    case SDL_QUIT: A.quit = 1; break;
    case SDL_WINDOWEVENT: if (e->window.event == SDL_WINDOWEVENT_SIZE_CHANGED) resize(e->window.data1, e->window.data2); else A.dirty_ui = 1; break;
    case SDL_KEYDOWN: key_down(e->key.keysym.sym, e->key.keysym.mod); break;
    case SDL_KEYUP: key_up(e->key.keysym.sym, e->key.keysym.mod); break;
    case SDL_TEXTINPUT: text_input(e->text.text); break;
    case SDL_MOUSEBUTTONDOWN: mouse_down(e->button.x, e->button.y, e->button.button); break;
    case SDL_MOUSEBUTTONUP: if (e->button.button != SDL_BUTTON_LEFT) break; if (A.drag) A.drag = 0; else if (A.buttons_down) { A.buttons_down = 0; pointer(2, e->button.x, e->button.y); A.dirty_ui = 1; } break;
    case SDL_MOUSEMOTION: mouse_move(e->motion.x, e->motion.y); break;
    case SDL_MOUSEWHEEL: {
        int dx = e->wheel.x * 60, dy = -e->wheel.y * 60; if (e->wheel.direction == SDL_MOUSEWHEEL_FLIPPED) { dx = -dx; dy = -dy; }
        if (SDL_GetModState() & KMOD_SHIFT) { dx = dy; dy = 0; }
        if (A.pop.pg) { int t = A.pop.top + (dy > 0 ? 3 : dy < 0 ? -3 : 0); if (t > A.pop.n - A.pop.rows) t = A.pop.n - A.pop.rows; A.pop.top = t < 0 ? 0 : t; A.dirty_ui = 1; break; }
        int sx, sy; page_scroll(A.p, &sx, &sy); page_wheel(A.p, A.mx + sx, A.my - BAR_H + sy, dx, dy); A.dirty_ui = 1; break; }
    default: break;
    }
}

static const char START[] = "<!DOCTYPE html><title>Start</title><style>body{font-family:sans-serif;margin:0;background:#f6f6f8;color:#1d1d22}"
    "main{max-width:520px;margin:48px auto;padding:28px 32px;background:#fff;border:1px solid #d9d9de;border-radius:12px}h1{margin:0 0 4px;font-size:30px;color:#3565d8}"
    "p{color:#6e6e78;margin:0 0 20px}table{width:100%;border-collapse:collapse}td{padding:7px 0;border-top:1px solid #ececf0}td+td{text-align:right;color:#6e6e78}</style>"
    "<main><h1>Parallax</h1><p>Type an address or search words above and press Enter.</p><table>"
    "<tr><td>Address bar<td>Ctrl+L<tr><td>Reload<td>F5, Ctrl+R<tr><td>Stop loading<td>Esc<tr><td>Back, forward<td>Alt+Left, Alt+Right"
    "<tr><td>Scroll<td>Arrows, PageUp/Down, Space<tr><td>Next field or link<td>Tab<tr><td>Settings<td>F10<tr><td>Quit<td>Ctrl+Q</table></main>";
static void start_page(void) {
    page_load_cancel(A.p); page_set_html(A.p, "about:start", START, sizeof START - 1); arrived(1, ""); set_address(""); A.dirty_page = A.dirty_ui = 1;
}

static void pump_audio(void) {
    static SDL_AudioDeviceID dev; static int dead; int16_t buf[2 * 1024];
    if (dead) return;
    for (int i = 0; i < 12; i++) {
        if (dev && SDL_GetQueuedAudioSize(dev) >= 48000 / 5 * 4) return;
        if (!page_media_audio(A.p, buf, 1024)) return;
        if (!dev) { SDL_AudioSpec want; memset(&want, 0, sizeof want); want.freq = 48000; want.format = AUDIO_S16SYS; want.channels = 2; want.samples = 1024;
            if (SDL_InitSubSystem(SDL_INIT_AUDIO) || !(dev = SDL_OpenAudioDevice(0, 0, &want, 0, 0))) { fprintf(stderr, "audio: %s\n", SDL_GetError()); dead = 1; return; }
            SDL_PauseAudioDevice(dev, 0); }
        SDL_QueueAudio(dev, buf, sizeof buf);
    }
}
int main(int argc, char **argv) {
    const char *start = 0, *script = 0; int w = 1024, h = 720, nojs = 0, noimg = 0; page_opts *o = &A.opts;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--nojs")) nojs = 1; else if (!strcmp(argv[i], "--noimg")) noimg = 1;
        else if (!strcmp(argv[i], "--size") && i + 1 < argc) sscanf(argv[++i], "%dx%d", &w, &h);
        else if (!strcmp(argv[i], "--auto") && i + 1 < argc) script = argv[++i];
        else if (argv[i][0] == '-') { fprintf(stderr, "usage: browser [file|url] [--size WxH] [--nojs] [--noimg] [--auto script]\n"); return 2; }
        else start = argv[i];
    }
    if (script && !(A.script = fopen(script, "r"))) { perror(script); return 1; }
    if (SDL_Init(SDL_INIT_VIDEO)) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    A.win = SDL_CreateWindow("Parallax", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, w, h, SDL_WINDOW_RESIZABLE);
    if (!A.win) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    gpu_open();
    SDL_StartTextInput();
    settings_path(A.settings, sizeof A.settings, script != 0); settings_load();
    o->on_alert = on_alert; o->on_confirm = on_confirm; o->on_prompt = on_prompt; o->on_open = on_open_window; o->on_busy = on_busy; o->async = 1;
    o->js = A.set_js && !nojs; o->images = A.set_images && !noimg; o->user_agent = UA[A.set_ua].ua;
    resize(w, h);
    A.p = page_open(o); if (!A.p) return 1; page_set_viewport(A.p, view_w(), view_h());
    page_set_html(A.p, "about:start", START, sizeof START - 1); arrived(1, ""); set_address("");
    if (start) { set_address(start); refresh(); open_url(start); } else addr_focus();
    Uint32 last = SDL_GetTicks();
    while (!A.quit) {
        Uint32 lt = SDL_GetTicks(); follow(); lag("Navigation", &lt); poll_load(); lag("apply page", &lt);
        if (!A.script) { int ww, wh; SDL_GetWindowSize(A.win, &ww, &wh); if (ww != A.w || wh != A.h) if (ww >= 200 && wh >= 120) resize(ww, wh); }
        if (page_needs_paint(A.p)) A.dirty_page = 1;
        { static Uint32 anim; if (page_loading(A.p) && SDL_GetTicks() - anim >= 60) { anim = SDL_GetTicks(); A.dirty_ui = 1; } }
        { int sx, sy; page_scroll(A.p, &sx, &sy); if (sx != A.shown_sx || sy != A.shown_sy) A.dirty_page = 1; }
        static Uint32 painted; int later = A.dirty_page && !A.dirty_ui && SDL_GetTicks() - painted < 50 && page_quiet(A.p);
        if (!later && (A.dirty_page || A.dirty_ui)) { A.dirty_ui = 0; painted = SDL_GetTicks(); refresh(); lag("paint", &lt); }
        pump_audio(); lag("audio", &lt);
        double nx = page_next_timer_ms(A.p); int wait = nx < 0 || nx > 500 ? 500 : nx < 5 ? 5 : (int)nx; if (page_loading(A.p) && wait > 25) wait = 25;
        if (later && wait > 50) wait = 50;
        SDL_Event e;
        if (next_event(&e, wait)) { lt = SDL_GetTicks(); do { handle(&e); lag(e.type == SDL_MOUSEMOTION ? "mouse move" : e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP ? "mouse click" : "input", &lt); } while (!A.quit && !page_pending_url(A.p, 0) && (A.script ? A.qhead < A.qtail && next_event(&e, 0) : SDL_PollEvent(&e))); }
        Uint32 now = SDL_GetTicks(); lt = now; if (now != last) { page_tick(A.p, (double)(now - last)); lag("scripts/timers", &lt); last = now; }
    }
    page_close(A.p); rd_canvas_free(&A.ui); rd_canvas_free(&A.view); font_shutdown(); gpu_close(); SDL_DestroyWindow(A.win); SDL_Quit(); if (A.script) fclose(A.script);
    return 0;
}

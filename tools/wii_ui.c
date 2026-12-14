#include "wii_ui.h"
#include "../core/mem.h"
#include "../paint/font.h"
#include "../platform/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "ui.h"

#define BAR_H 48
#define PAD_X 16
#define BTN_Y 8
#define KEY_H 36
#define KB_H (5 * (KEY_H + 4) + 8)
#define URL_MAX 2048
#define ROW_H 40

enum { K_CHAR, K_SHIFT, K_SYM, K_TEXT, K_SPACE, K_BACK, K_ENTER, K_CLOSE };
typedef struct { int x, y, w, kind; char s[8]; } wkey;

struct wui {
    int w, h;
    canvas ui, view; page *p;
    wui_settings set; void (*save)(const wui_settings *); void (*yield)(void *); void *ctx;
    int px, py, hot, quit;
    int kb, shift, sym; wkey key[64]; int nkey;
    int editing, sel_all; char addr[URL_MAX];
    int was_fetching;
    char failed[URL_MAX];
    int menu;
    int notice;
    struct { page *pg; uint32_t node; int n, top; } pop;
    char status[256], hover[URL_MAX], loading[URL_MAX];
    int dirty_page, dirty_bar, dirty_all, shown_sx, shown_sy;
    unsigned t_load, t_layout, t_paint; uint64_t load_start, spin, spin_drawn; uint64_t page_drawn;
    uint64_t await_field;
    uint64_t clicked_until; char video[URL_MAX];
    wui_prompt_fn prompt; void *prompt_ctx;
    struct { int on, progress; char title[48], text[160], detail[160], hint[64]; } popup;
};

static const char START[] =
    "<!DOCTYPE html><meta charset=utf-8><title>Parallax</title><style>body{font-family:sans-serif;margin:0;background:#f6f6f8;color:#1d1d22}"
    "main{max-width:520px;margin:20px auto;padding:18px 24px;background:#fff;border:1px solid #d9d9de;border-radius:12px}h1{margin:0;font-size:30px;color:#3565d8}"
    "p{color:#6e6e78;margin:4px 0 12px}a{display:block;padding:9px 0;border-top:1px solid #ececf0;color:#3565d8;text-decoration:none;font-size:17px}</style>"
    "<main><h1>Parallax</h1><p>Point at the address bar and press A.</p>"
    "<a href=\"https://lite.duckduckgo.com/lite/\">Search (DuckDuckGo Lite)</a><a href=\"https://en.m.wikipedia.org/\">Wikipedia</a>"
    "<a href=\"https://news.ycombinator.com/\">Hacker News</a><a href=\"http://example.com/\">example.com</a>"
    "<p style=\"margin-top:14px\">A click, B back, D-pad scroll, + menu, &minus; address, 2 keyboard, HOME quit</p></main>";

static int view_h(const wui *u) { int h = u->h - BAR_H - (u->kb ? KB_H : 0); return h > 16 ? h : 16; }
static int at_start(const wui *u) { return !strncmp(page_url(u->p), "about:", 6); }
static int loading(const wui *u) { return page_loading(u->p) == 2; }
static int fetching(const wui *u) { return page_loading(u->p) != 0; }

static void fit_view(wui *u) {
    if (u->view.h == view_h(u)) return;
    rd_canvas_free(&u->view); if (!rd_canvas_init(&u->view, u->w, view_h(u))) { u->quit = 1; return; }
    page_set_viewport(u->p, u->w, view_h(u)); u->dirty_page = 1;
}
static void set_address(wui *u, const char *s) { snprintf(u->addr, sizeof u->addr, "%s", strncmp(s, "about:", 6) ? s : ""); }
static void keyboard(wui *u, int on);
static void run_prompt(wui *u);
static const char *shown_url(const wui *u) { return u->failed[0] ? u->failed : page_url(u->p); }
static void arrived(wui *u, int ok) {
    u->pop.pg = 0; u->hover[0] = 0; u->await_field = 0; if (u->kb && !u->editing) keyboard(u, 0);
    if (ok) u->failed[0] = 0; else if (strchr(u->loading, ':')) snprintf(u->failed, sizeof u->failed, "%s", u->loading);
    if (ok) { if (!u->editing) set_address(u, page_url(u->p)); u->status[0] = 0; }
    else snprintf(u->status, sizeof u->status, "Cannot load%s%.200s", res_last_error()[0] ? ": " : "", res_last_error());
    u->t_load = (unsigned)(plat_now_ms() - u->load_start); u->dirty_page = u->dirty_bar = u->dirty_all = 1;
}
static void started(wui *u, int ok) { if (ok && loading(u)) { u->dirty_bar = 1; return; } arrived(u, ok); }
static void begin(wui *u, const char *what) {
    snprintf(u->loading, sizeof u->loading, "%s", what); snprintf(u->status, sizeof u->status, "Loading %.230s ...", what);
    u->load_start = plat_now_ms(); u->hover[0] = 0; u->dirty_all = 1;
}
static void start_page(wui *u) { page_load_cancel(u->p); page_set_html(u->p, "about:start", START, sizeof START - 1); u->load_start = plat_now_ms(); arrived(u, 1); }

static void complete_url(const char *in, char *out, size_t cap) {
    while (*in == ' ') in++;
    if (strstr(in, "://") || !strncmp(in, "sd:", 3) || !strncmp(in, "data:", 5) || !strncmp(in, "file:", 5)) { snprintf(out, cap, "%s", in); return; }
    if (!strchr(in, ' ') && (strchr(in, '.') || strchr(in, ':'))) { snprintf(out, cap, "https://%s", in); return; }
    ui_search_url(in, out, cap);
}
void wui_open(wui *u, const char *url) {
    if (!url || !*url) { start_page(u); return; }
    char full[URL_MAX]; complete_url(url, full, sizeof full); if (!full[0]) return;
    size_t n = strcspn(full, "?#"); if (n > 4 && !strncasecmp(full + n - 4, ".mp4", 4)) { snprintf(u->video, sizeof u->video, "%s", full); return; }
    begin(u, full); set_address(u, full); int ok = page_load(u->p, full); started(u, ok);
}
static void stop(wui *u) { page_load_cancel(u->p); u->status[0] = 0; u->failed[0] = 0; set_address(u, page_url(u->p)); u->dirty_all = 1; }
static void reload(wui *u) {
    if (at_start(u) && !u->failed[0]) { start_page(u); return; }
    char cur[URL_MAX]; snprintf(cur, sizeof cur, "%s", shown_url(u)); begin(u, cur); started(u, page_load(u->p, cur));
}
static int can_back(const wui *u) { return page_can_history(u->p, -1) || !at_start(u); }
static void back(wui *u) {
    if (loading(u)) { stop(u); return; }
    if (page_can_history(u->p, -1)) { begin(u, "previous page"); if (page_history(u->p, -1)) started(u, 1); else arrived(u, 0); }
    else if (!at_start(u)) start_page(u);
}
static void forward(wui *u) { if (page_can_history(u->p, 1)) { begin(u, "next page"); if (page_history(u->p, 1)) started(u, 1); else arrived(u, 0); } }
static void follow(wui *u) {
    for (int i = 0; i < 4; i++) {
        const char *to = page_pending_url(u->p, 0); if (!to) return; char t[URL_MAX]; snprintf(t, sizeof t, "%s", to); begin(u, t);
        int ok = page_follow(u->p); if (!ok && !strcmp(page_url(u->p), t)) ok = 1;
        started(u, ok);
    }
}

static void on_alert(void *ctx, const char *m) { wui *u = ctx; snprintf(u->status, sizeof u->status, "Page says: %.200s", m); u->dirty_all = 1; }
static void on_open_window(void *ctx, const char *url, const char *name) { wui *u = ctx; (void)name; snprintf(u->status, sizeof u->status, "Pop-up blocked: %.200s", url); u->dirty_all = 1; }
static int on_play(void *ctx, const char *url) { wui *u = ctx; if (u->spin >= u->clicked_until) return 0; snprintf(u->video, sizeof u->video, "%s", url); u->clicked_until = 0; return 1; }
static int on_busy(void *ctx) { wui *u = ctx; if (u->yield) u->yield(u->ctx); return u->quit; }
static void options(wui *u, page_opts *o) {
    memset(o, 0, sizeof *o); o->images = u->set.images; o->js = u->set.js; o->user_agent = u->set.opera_ua ? WUI_UA_OPERA : WUI_UA_PARALLAX;
    o->async = 1; o->img_max_px = 640 * 480; o->img_budget = 8u << 20;
    o->ui = u; o->on_alert = on_alert; o->on_open = on_open_window; o->on_busy = on_busy; o->play_external = on_play;
}

wui *wui_new(int w, int h, const wui_settings *s, void (*save)(const wui_settings *), void (*yield)(void *), void *ctx) {
    wui *u = calloc(1, sizeof *u); if (!u) return 0;
    u->w = w; u->h = h; u->set = *s; u->save = save; u->yield = yield; u->ctx = ctx; u->px = -1; u->hot = -1; u->notice = !s->welcomed;
    page_opts o; options(u, &o); u->p = page_open(&o);
    if (!u->p || !rd_canvas_init(&u->ui, w, h) || !rd_canvas_init(&u->view, w, view_h(u))) { wui_free(u); return 0; }
    page_set_viewport(u->p, w, view_h(u)); u->dirty_all = u->dirty_page = 1; return u;
}
void wui_free(wui *u) { if (!u) return; if (u->p) page_close(u->p); rd_canvas_free(&u->ui); rd_canvas_free(&u->view); free(u); }
const canvas *wui_canvas(const wui *u) { return &u->ui; }
int wui_quit(const wui *u) { return u->quit; }
int wui_over_link(const wui *u) { return u->hover[0] != 0; }
const char *wui_take_video(wui *u) { static char v[URL_MAX]; if (!u->video[0]) return 0; snprintf(v, sizeof v, "%s", u->video); u->video[0] = 0; return v; }
void wui_message(wui *u, const char *m) { snprintf(u->status, sizeof u->status, "%s", m ? m : ""); u->dirty_all = 1; }

static const char *const ROWS[3][4] = {
    { "1234567890-", "qwertzuiop@", "asdfghjkl:/", "yxcvbnm,._?" },
    { "!\"#$%&'()=+", "QWERTZUIOP*", "ASDFGHJKL;\\", "YXCVBNM<>|~" },
    { "[]{}^`´°§€£", "äöüÄÖÜßéèáà", "íìóòúùñçâêî", "ôû«»„“”…•×÷" } };
static void keys_build(wui *u) {
    u->nkey = 0; if (!u->kb) return;
    const int layer = u->sym ? 2 : u->shift ? 1 : 0, top = u->h - KB_H + 6, kw = (u->w - 2 * PAD_X) / 11, left = (u->w - 11 * kw) / 2;
    for (int r = 0; r < 4; r++) {
        const char *s = ROWS[layer][r];
        for (int c = 0; c < 11 && *s; c++) {
            wkey *k = &u->key[u->nkey++]; const char *b = s; utf8_next(&s);
            k->x = left + c * kw; k->y = top + r * (KEY_H + 4); k->w = kw - 4; k->kind = K_CHAR; memcpy(k->s, b, (size_t)(s - b)); k->s[s - b] = 0;
        }
    }
    static const struct { int kind, units; const char *s; } last[] = { { K_SHIFT, 3, "Shift" }, { K_SYM, 3, "#+=" }, { K_TEXT, 3, ".com" }, { K_SPACE, 6, "Space" }, { K_BACK, 3, "Del" }, { K_ENTER, 4, "Enter" }, { K_CLOSE, 3, "Hide" } };
    int x = left, total = 11 * kw, sum = 0; for (int i = 0; i < 7; i++) sum += last[i].units;
    for (int i = 0; i < 7; i++) {
        wkey *k = &u->key[u->nkey++]; int w = total * last[i].units / sum; k->x = x; k->y = top + 4 * (KEY_H + 4); k->w = w - 4; k->kind = last[i].kind; snprintf(k->s, sizeof k->s, "%s", last[i].s); x += w;
    }
}
static int key_at(const wui *u, int x, int y) { for (int i = 0; i < u->nkey; i++) { const wkey *k = &u->key[i]; if (x >= k->x && x < k->x + k->w + 4 && y >= k->y && y < k->y + KEY_H + 4) return i; } return -1; }
static void keyboard(wui *u, int on) {
    if (on && u->prompt) { run_prompt(u); return; }
    if (u->kb == on) return;
    u->kb = on; u->shift = u->sym = 0; fit_view(u); keys_build(u); u->dirty_all = 1;
    if (!on) { u->editing = 0; set_address(u, shown_url(u)); return; }
    double r[4]; int sx, sy; page_scroll(u->p, &sx, &sy);
    if (!u->editing && page_focus_rect(u->p, r) && (r[1] + r[3] > sy + view_h(u) || r[1] < sy)) page_set_scroll(u->p, sx, (int)r[1] - view_h(u) / 2);
}
static void edit_address(wui *u) { u->editing = 1; u->sel_all = 1; u->menu = 0; u->pop.pg = 0; set_address(u, shown_url(u)); if (!u->kb) keyboard(u, 1); u->dirty_all = 1; }
static void type_text(wui *u, const char *s) {
    if (u->editing) {
        if (u->sel_all) { u->addr[0] = 0; u->sel_all = 0; }
        size_t n = strlen(u->addr); if (n + strlen(s) < sizeof u->addr) strcpy(u->addr + n, s);
        u->dirty_bar = 1; return;
    }
    while (*s) { uint32_t cp = utf8_next(&s); int code = cp < 128 && ((cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z') || (cp >= '0' && cp <= '9')) ? (int)(cp >= 'a' && cp <= 'z' ? cp - 32 : cp) : cp == 32 ? 32 : 0; page_key(u->p, code, (int)cp, 0, 1); page_key(u->p, code, (int)cp, 0, 0); }
    u->dirty_page = 1;
}
/* The platform's own text entry instead of the soft keyboard: the address bar gets the typed address,
 * a focused page field gets the text typed into it. */
static void run_prompt(wui *u) {
    char t[URL_MAX]; int address = u->editing; t[0] = 0;
    int ok = u->prompt(u->prompt_ctx, address ? "Address" : "Text", address ? u->addr : "", t, sizeof t);
    if (address) {
        u->editing = 0; u->sel_all = 0;
        if (ok && t[0]) wui_open(u, t); else set_address(u, shown_url(u));
    } else if (ok && t[0]) type_text(u, t);
    u->dirty_all = 1;
}
static void key_press(wui *u, const wkey *k) {
    switch (k->kind) {
    case K_CHAR: case K_TEXT: type_text(u, k->s); if (u->shift) { u->shift = 0; keys_build(u); u->dirty_all = 1; } break;
    case K_SPACE: type_text(u, " "); break;
    case K_SHIFT: u->shift = !u->shift; u->sym = 0; keys_build(u); u->dirty_all = 1; break;
    case K_SYM: u->sym = !u->sym; u->shift = 0; keys_build(u); u->dirty_all = 1; break;
    case K_BACK:
        if (u->editing) { size_t n = strlen(u->addr); if (u->sel_all) n = 0; else while (n && ((unsigned char)u->addr[--n] & 0xc0) == 0x80) {} u->addr[n] = 0; u->sel_all = 0; u->dirty_bar = 1; }
        else { page_key(u->p, 8, 0, 0, 1); page_key(u->p, 8, 0, 0, 0); u->dirty_page = 1; }
        break;
    case K_ENTER:
        if (u->editing) { char t[URL_MAX]; snprintf(t, sizeof t, "%s", u->addr); u->editing = 0; keyboard(u, 0); if (t[0]) wui_open(u, t); }
        else { page_key(u->p, 13, 0, 0, 1); page_key(u->p, 13, 0, 0, 0); u->dirty_page = 1; follow(u); if (!page_editing(u->p)) keyboard(u, 0); }
        break;
    case K_CLOSE: keyboard(u, 0); break;
    }
}

#define MENU_N 7
static void menu_rect(const wui *u, int *x, int *y, int *w, int *h) { *w = u->w - 2 * PAD_X < 440 ? u->w - 2 * PAD_X : 440; *h = 56 + MENU_N * ROW_H; *x = u->w - PAD_X - *w; *y = BAR_H + 6; }
static int menu_at(const wui *u, int x, int y) { int mx, my, mw, mh; menu_rect(u, &mx, &my, &mw, &mh); if (x < mx || x >= mx + mw || y < my + 48 || y >= my + 48 + MENU_N * ROW_H) return -1; return (y - my - 48) / ROW_H; }
static void apply(wui *u, int reload_page) { page_opts o; options(u, &o); page_set_options(u->p, &o); if (u->save) u->save(&u->set); if (reload_page) reload(u); u->dirty_all = 1; }
static void menu_pick(wui *u, int i) {
    switch (i) {
    case 0: u->set.opera_ua = !u->set.opera_ua; apply(u, 1); break;
    case 1: u->set.js = !u->set.js; apply(u, 1); break;
    case 2: u->set.images = !u->set.images; apply(u, 1); break;
    case 3: u->set.stats = !u->set.stats; apply(u, 0); break;
    case 4: u->set.updates = !u->set.updates; apply(u, 0); break;
    case 5: u->menu = 0; start_page(u); break;
    case 6: u->quit = 1; break;
    }
}
static void draw_menu(wui *u) {
    canvas *cv = &u->ui; int x, y, w, h; menu_rect(u, &x, &y, &w, &h);
    for (int j = BAR_H; j < u->h; j++) for (int i = 0; i < u->w; i++) blend(cv, i, j, 0x000000, 70);
    round_box(cv, x, y, w, h, 12, UI_LINE, 0xffffff); text(cv, x + 18, y + 30, "Settings", 0, 19, UI_ACCENT, x, x + w);
    static const char *const name[MENU_N] = { "User agent", "JavaScript", "Images", "Timings", "Update check", "Start page", "Quit" };
    for (int i = 0; i < MENU_N; i++) {
        int ry = y + 48 + i * ROW_H, on = i == 1 ? u->set.js : i == 2 ? u->set.images : i == 3 ? u->set.stats : i == 4 ? u->set.updates : -1;
        if (i == menu_at(u, u->px, u->py)) fill(cv, x + 2, ry, w - 4, ROW_H, UI_HOVER);
        fill(cv, x + 12, ry, w - 24, 1, UI_LINE);
        text(cv, x + 18, ry + 25, name[i], 0, 16, UI_TEXT, x, x + w);
        if (i == 0) {
            const char *v = u->set.opera_ua ? "Opera (original Wii)" : "Parallax"; int tw = text(0, 0, 0, v, 0, 16, 0, 0, 0); text(cv, x + w - 18 - tw, ry + 25, v, 0, 16, UI_ACCENT, x, x + w);
        } else if (on >= 0) {
            int sx = x + w - 62; round_fill(cv, sx, ry + 9, 44, 22, 11, on ? UI_ACCENT : UI_OFF); round_fill(cv, on ? sx + 24 : sx + 2, ry + 11, 18, 18, 9, 0xffffff);
        }
    }
    const char *ua = u->set.opera_ua ? WUI_UA_OPERA : WUI_UA_PARALLAX;
    round_box(cv, x, y + h + 4, w, 24, 6, UI_LINE, UI_BAR); text(cv, x + 10, y + h + 21, ua, 0, 12, UI_MUTED, x + 6, x + w - 6);
}

static void notice_rect(const wui *u, int *x, int *y, int *w, int *h) { *w = u->w - 2 * PAD_X < 480 ? u->w - 2 * PAD_X : 480; *h = 236; *x = (u->w - *w) / 2; *y = (u->h - *h) / 2; }
static int notice_ok_at(const wui *u, int px, int py) { int x, y, w, h; notice_rect(u, &x, &y, &w, &h); int bx = x + (w - 140) / 2, by = y + h - 58; return px >= bx && px < bx + 140 && py >= by && py < by + 40; }
static void draw_notice(wui *u) {
    canvas *cv = &u->ui; int x, y, w, h; notice_rect(u, &x, &y, &w, &h);
    for (int j = 0; j < u->h; j++) for (int i = 0; i < u->w; i++) blend(cv, i, j, 0x000000, 110);
    round_box(cv, x, y, w, h, 12, UI_LINE, 0xffffff); text(cv, x + 24, y + 38, "Parallax is experimental", 0, 21, UI_ACCENT, x, x + w);
    static const char *const line[] = { "This is an early version. A lot will still change,", "including performance and website compatibility.", "Some pages may look wrong or not work at all." };
    for (int i = 0; i < 3; i++) text(cv, x + 24, y + 78 + i * 26, line[i], 0, 16, UI_TEXT, x + 8, x + w - 8);
    int bx = x + (w - 140) / 2, by = y + h - 58, tw = text(0, 0, 0, "OK", 0, 18, 0, 0, 0);
    round_fill(cv, bx, by, 140, 40, 10, UI_ACCENT); if (notice_ok_at(u, u->px, u->py)) round_box(cv, bx - 3, by - 3, 146, 46, 12, UI_ACCENT, UI_ACCENT);
    text(cv, bx + (140 - tw) / 2, by + 26, "OK", 0, 18, 0xffffff, bx, bx + 140);
}
static void draw_popup(wui *u) {
    canvas *cv = &u->ui; int w = u->w - 2 * PAD_X < 480 ? u->w - 2 * PAD_X : 480, h = 190, x = (u->w - w) / 2, y = (u->h - h) / 2;
    for (int j = 0; j < u->h; j++) for (int i = 0; i < u->w; i++) blend(cv, i, j, 0x000000, 110);
    round_box(cv, x, y, w, h, 12, UI_LINE, 0xffffff); text(cv, x + 24, y + 38, u->popup.title, 0, 21, UI_ACCENT, x, x + w);
    text(cv, x + 24, y + 76, u->popup.text, 0, 16, UI_TEXT, x + 8, x + w - 8);
    if (u->popup.detail[0]) text(cv, x + 24, y + 102, u->popup.detail, 0, 13, UI_MUTED, x + 8, x + w - 8);
    if (u->popup.progress >= 0) {
        int bx = x + 24, bw = w - 48, fw = bw * (u->popup.progress > 100 ? 100 : u->popup.progress) / 100;
        round_fill(cv, bx, y + 112, bw, 10, 5, UI_OFF); if (fw > 0) round_fill(cv, bx, y + 112, fw < 10 ? 10 : fw, 10, 5, UI_ACCENT);
    }
    if (u->popup.hint[0]) { int tw = text(0, 0, 0, u->popup.hint, 0, 16, 0, 0, 0); text(cv, x + (w - tw) / 2, y + h - 24, u->popup.hint, 0, 16, UI_TEXT, x + 8, x + w - 8); }
}
void wui_set_prompt(wui *u, wui_prompt_fn fn, void *ctx) { u->prompt = fn; u->prompt_ctx = ctx; }
void wui_set_popup(wui *u, const wui_popup *p) {
    if (!p) { if (u->popup.on) { u->popup.on = 0; u->dirty_all = 1; } return; }
    char title[sizeof u->popup.title], body[sizeof u->popup.text], detail[sizeof u->popup.detail], hint[sizeof u->popup.hint];
    snprintf(title, sizeof title, "%s", p->title ? p->title : ""); snprintf(body, sizeof body, "%s", p->text ? p->text : "");
    snprintf(detail, sizeof detail, "%s", p->detail ? p->detail : ""); snprintf(hint, sizeof hint, "%s", p->hint ? p->hint : "");
    if (u->popup.on && u->popup.progress == p->progress && !strcmp(title, u->popup.title) && !strcmp(body, u->popup.text) && !strcmp(detail, u->popup.detail) && !strcmp(hint, u->popup.hint)) return;
    u->popup.on = 1; u->popup.progress = p->progress;
    memcpy(u->popup.title, title, sizeof title); memcpy(u->popup.text, body, sizeof body); memcpy(u->popup.detail, detail, sizeof detail); memcpy(u->popup.hint, hint, sizeof hint);
    u->dirty_all = 1;
}

static int pop_rows(const wui *u) { int room = (u->h - BAR_H - 24) / ROW_H; return u->pop.n < room ? u->pop.n : room; }
static void pop_rect(const wui *u, int *x, int *y, int *w, int *h) { *w = 420 < u->w - 2 * PAD_X ? 420 : u->w - 2 * PAD_X; *h = pop_rows(u) * ROW_H + 8; *x = (u->w - *w) / 2; *y = BAR_H + (u->h - BAR_H - *h) / 2; }
static int pop_at(const wui *u, int x, int y) { int px, py, w, h; pop_rect(u, &px, &py, &w, &h); if (x < px || x >= px + w || y < py + 4 || y >= py + h - 4) return -1; return u->pop.top + (y - py - 4) / ROW_H; }
static void draw_pop(wui *u) {
    canvas *cv = &u->ui; int x, y, w, h; pop_rect(u, &x, &y, &w, &h); int hot = pop_at(u, u->px, u->py);
    for (int j = BAR_H; j < u->h; j++) for (int i = 0; i < u->w; i++) blend(cv, i, j, 0x000000, 70);
    round_box(cv, x, y, w, h, 10, UI_LINE, 0xffffff);
    for (int r = 0; r < pop_rows(u); r++) {
        int i = u->pop.top + r, ry = y + 4 + r * ROW_H; char label[200]; int st = page_select_label(u->pop.pg, u->pop.node, i, label, sizeof label);
        if (i == hot && st > 0) fill(cv, x + 2, ry, w - 4, ROW_H, UI_HOVER);
        text(cv, x + 16, ry + 25, label, 0, 16, st < 0 ? UI_OFF : UI_TEXT, x + 6, x + w - 6);
    }
}
static void pop_scroll(wui *u, int d) { int max = u->pop.n - pop_rows(u); u->pop.top += d; if (u->pop.top > max) u->pop.top = max; if (u->pop.top < 0) u->pop.top = 0; u->dirty_all = 1; }

static int btn_x(const wui *u, int i) { return i == 3 ? u->w - PAD_X - BTN_W : PAD_X + i * (BTN_W + 4); }
static int btn_at(const wui *u, int x, int y) { for (int i = 0; i < 4; i++) if (x >= btn_x(u, i) && x < btn_x(u, i) + BTN_W && y >= BTN_Y && y < BTN_Y + BTN_W) return i; return -1; }
#define ADDR_X (PAD_X + 3 * (BTN_W + 4) + 6)
#define ADDR_Y 9
#define ADDR_H 30
static void draw_toolbar(wui *u) {
    canvas *cv = &u->ui; fill(cv, 0, 0, u->w, BAR_H, UI_BAR); fill(cv, 0, BAR_H - 1, u->w, 1, UI_LINE);
    int hot = btn_at(u, u->px, u->py);
    for (int i = 0; i < 4; i++) {
        int on = i == 0 ? can_back(u) : i == 1 ? page_can_history(u->p, 1) : 1, x = btn_x(u, i);
        if (on && i == hot) round_fill(cv, x, BTN_Y, BTN_W, BTN_W, 8, UI_HOVER);
        if (i < 3) draw_icon(cv, i, x, BTN_Y, on ? UI_TEXT : UI_OFF, loading(u));
        else for (int k = 0; k < 3; k++) stroke(cv, (float)x + 9, (float)BTN_Y + 10 + (float)k * 6, (float)x + 23, (float)BTN_Y + 10 + (float)k * 6, 2, UI_TEXT);
    }
    int aw = btn_x(u, 3) - 6 - ADDR_X, secure = !u->editing && !strncmp(u->addr, "https:", 6), tx = ADDR_X + (secure ? 34 : 14), inner = ADDR_X + aw - 14 - tx;
    round_box(cv, ADDR_X, ADDR_Y, aw, ADDR_H, ADDR_H / 2, u->editing ? UI_ACCENT : UI_LINE, 0xffffff);
    if (u->editing) round_box(cv, ADDR_X + 1, ADDR_Y + 1, aw - 2, ADDR_H - 2, ADDR_H / 2 - 1, UI_ACCENT, 0xffffff);
    if (secure) draw_lock(cv, ADDR_X + 14, ADDR_Y + 9, UI_MUTED);
    int cx = text(0, 0, 0, u->addr, 0, 15, 0, 0, 0), off = u->editing && cx > inner ? cx - inner : 0;
    if (u->editing && u->sel_all && cx) fill(cv, tx, ADDR_Y + 6, cx < inner ? cx : inner, 18, 0xc9dafc);
    if (!u->addr[0]) text(cv, tx, ADDR_Y + 20, u->editing ? "" : "Type an address or search words", 0, 15, UI_OFF, tx, ADDR_X + aw - 10);
    text(cv, tx - off, ADDR_Y + 20, u->addr, 0, 15, UI_TEXT, tx - 2, ADDR_X + aw - 10);
    if (u->editing && !u->sel_all) fill(cv, tx - off + cx, ADDR_Y + 6, 1, 18, UI_TEXT);
    if (fetching(u)) { int seg = u->w / 4, pos = (int)(u->spin / 3 % (uint64_t)(u->w + seg)) - seg; fill(cv, pos, BAR_H - 3, seg, 3, UI_ACCENT); }
}
static void draw_keyboard(wui *u) {
    canvas *cv = &u->ui; fill(cv, 0, u->h - KB_H, u->w, KB_H, UI_BAR); fill(cv, 0, u->h - KB_H, u->w, 1, UI_LINE);
    for (int i = 0; i < u->nkey; i++) {
        const wkey *k = &u->key[i]; int active = (k->kind == K_SHIFT && u->shift) || (k->kind == K_SYM && u->sym), enter = k->kind == K_ENTER;
        round_box(cv, k->x, k->y, k->w, KEY_H, 7, UI_LINE, active || enter ? UI_ACCENT : i == u->hot ? UI_HOVER : 0xffffff);
        if (enter && i == u->hot) frame(cv, k->x + 2, k->y + 2, k->w - 4, KEY_H - 4, 0xffffff);
        float px = k->kind == K_CHAR ? 19 : 14; int tw = text(0, 0, 0, k->s, 0, px, 0, 0, 0);
        text(cv, k->x + (k->w - tw) / 2, k->y + 24, k->s, 0, px, active || enter ? 0xffffff : UI_TEXT, k->x, k->x + k->w);
    }
}
static void compose(wui *u) {
    canvas *cv = &u->ui; int vh = view_h(u);
    for (int y = 0; y < vh && y + BAR_H < u->h; y++) memcpy(&cv->px[(size_t)(y + BAR_H) * u->w], &u->view.px[(size_t)y * u->w], (size_t)u->w * 4);
    const char *s = u->hover[0] ? u->hover : u->status;
    char line[160];
    if (!s[0] && u->set.stats) { snprintf(line, sizeof line, "load %u ms   layout %u ms   paint %u ms   engine %u KB", u->t_load, u->t_layout, u->t_paint, (unsigned)(mem_total() / 1024)); s = line; }
    if (s[0]) {
        int tw = text(0, 0, 0, s, 0, 13, 0, 0, 0), max = u->w - 2 * PAD_X - 16, w = (tw < max ? tw : max) + 16, y = BAR_H + vh - 28;
        round_box(cv, PAD_X, y, w, 23, 6, UI_LINE, UI_BAR); text(cv, PAD_X + 8, y + 16, s, 0, 13, UI_MUTED, PAD_X + 4, PAD_X + w - 4);
    }
    if (u->kb) draw_keyboard(u);
    if (u->menu) draw_menu(u);
    if (u->pop.pg) draw_pop(u);
    draw_toolbar(u);
    if (u->notice) draw_notice(u);
    if (u->popup.on) draw_popup(u);
}

static int target(const wui *u, int x, int y) {
    if (x < 0) return -1;
    if (u->notice) return notice_ok_at(u, x, y) ? 4000 : -1;
    if (y < BAR_H) return btn_at(u, x, y) >= 0 ? 1000 + btn_at(u, x, y) : -1;
    if (u->pop.pg) return 2000 + pop_at(u, x, y);
    if (u->menu) return 3000 + menu_at(u, x, y);
    if (u->kb && y >= u->h - KB_H) return key_at(u, x, y);
    return -1;
}
void wui_pointer(wui *u, int x, int y) {
    if (x == u->px && y == u->py) return;
    int before = target(u, u->px, u->py); u->px = x; u->py = y; int after = target(u, x, y);
    u->hot = after >= 0 && after < 1000 ? after : -1;
    if (before != after) u->dirty_all = 1;
    char link[URL_MAX] = "";
    if (x >= 0 && !u->notice && !u->menu && !u->pop.pg && y >= BAR_H && y < BAR_H + view_h(u)) {
        int sx, sy; page_scroll(u->p, &sx, &sy); page_pointer(u->p, 0, x + sx, y - BAR_H + sy);
        if (!page_link_at(u->p, x + sx, y - BAR_H + sy, link, sizeof link)) link[0] = 0;
    }
    if (strcmp(link, u->hover)) { snprintf(u->hover, sizeof u->hover, "%s", link); u->dirty_all = 1; }
}
static void page_click_at(wui *u, int x, int y) {
    int sx, sy; page_scroll(u->p, &sx, &sy);
    uint32_t node; int rc[4]; page *pg = page_select_at(u->p, x + sx, y - BAR_H + sy, &node, rc);
    if (pg) {
        int cur = 0, n = page_select_info(u->p, pg, node, &cur);
        if (n > 0) { u->pop.pg = pg; u->pop.node = node; u->pop.n = n; u->pop.top = 0; keyboard(u, 0); pop_scroll(u, cur - pop_rows(u) / 2); return; }
    }
    u->clicked_until = u->spin + 4000;
    page_pointer(u->p, 1, x + sx, y - BAR_H + sy); page_pointer(u->p, 2, x + sx, y - BAR_H + sy); u->dirty_page = 1; u->status[0] = 0;
    follow(u);
    if (page_editing(u->p)) keyboard(u, 1); else { if (u->kb) keyboard(u, 0); u->await_field = u->spin + 4000; }
}
static void click(wui *u) {
    int x = u->px, y = u->py; if (x < 0) return;
    if (y < BAR_H) {
        int b = btn_at(u, x, y);
        if (b == 0) back(u); else if (b == 1) forward(u); else if (b == 2) { if (loading(u)) stop(u); else reload(u); }
        else if (b == 3) wui_button(u, WUI_MENU);
        else if (x >= ADDR_X && x < btn_x(u, 3) - 6) { if (!u->editing) edit_address(u); else { u->sel_all = 0; u->dirty_bar = 1; } }
        return;
    }
    if (u->pop.pg) {
        int i = pop_at(u, x, y);
        if (i >= 0 && i < u->pop.n) { char l[8]; if (page_select_label(u->pop.pg, u->pop.node, i, l, sizeof l) <= 0) return; page_select_pick(u->pop.pg, u->pop.node, i); follow(u); }
        u->pop.pg = 0; u->dirty_page = u->dirty_all = 1; return;
    }
    if (u->menu) { int i = menu_at(u, x, y); if (i >= 0) menu_pick(u, i); else { u->menu = 0; u->dirty_all = 1; } return; }
    if (u->kb && y >= u->h - KB_H) { int i = key_at(u, x, y); if (i >= 0) key_press(u, &u->key[i]); return; }
    if (u->editing) { keyboard(u, 0); return; }
    page_click_at(u, x, y);
}
void wui_scroll(wui *u, int dy) {
    if (u->notice || u->menu) return;
    if (u->pop.pg) { pop_scroll(u, dy > 0 ? 1 : -1); return; }
    int sx, sy; page_scroll(u->p, &sx, &sy); page_set_scroll(u->p, sx, sy + dy);
}
void wui_button(wui *u, int button) {
    if (u->notice) {
        if (button == WUI_CLICK && (u->px < 0 || notice_ok_at(u, u->px, u->py))) { u->notice = 0; u->set.welcomed = 1; if (u->save) u->save(&u->set); u->dirty_all = u->dirty_page = 1; }
        return;
    }
    switch (button) {
    case WUI_CLICK: click(u); break;
    case WUI_BACK:
        if (u->pop.pg) u->pop.pg = 0; else if (u->menu) u->menu = 0; else if (u->kb) keyboard(u, 0); else back(u);
        u->dirty_all = 1; break;
    case WUI_PAGE_UP: case WUI_PAGE_DOWN: {
        int d = button == WUI_PAGE_UP ? -1 : 1;
        if (u->pop.pg) pop_scroll(u, d * pop_rows(u)); else wui_scroll(u, d * (view_h(u) - 40));
        break; }
    case WUI_MENU: u->menu = !u->menu; if (u->menu) { keyboard(u, 0); u->pop.pg = 0; } u->dirty_all = 1; break;
    case WUI_ADDRESS: edit_address(u); break;
    case WUI_KEYBOARD: keyboard(u, !u->kb); break;
    case WUI_STATS: u->set.stats = !u->set.stats; apply(u, 0); break;
    }
}
page *wui_page(wui *u) { return u->p; }
void wui_tick(wui *u, double ms) { u->spin += (uint64_t)ms; if (page_loading(u->p)) page_load_poll(u->p); page_tick(u->p, ms); follow(u); }
int wui_render(wui *u, double ms, int *y0, int *y1) {
    u->spin += (uint64_t)ms;
    if (loading(u)) {
        int r = page_load_poll(u->p); if (r) arrived(u, r > 0); else if (u->spin - u->spin_drawn >= 60) { u->spin_drawn = u->spin; u->dirty_bar = 1; }
    } else if (page_loading(u->p)) { page_load_poll(u->p);
        if (u->spin - u->spin_drawn >= 100) { u->spin_drawn = u->spin; u->dirty_bar = 1; } }
    if (u->was_fetching != fetching(u)) { u->was_fetching = fetching(u); u->dirty_bar = 1; }
    page_tick(u->p, ms);
    follow(u);
    if (u->await_field && u->spin < u->await_field && !u->kb && !u->menu && !u->pop.pg && page_editing(u->p)) { u->await_field = 0; keyboard(u, 1); }
    int sx, sy; page_scroll(u->p, &sx, &sy);
    if (sx != u->shown_sx || sy != u->shown_sy || page_needs_paint(u->p)) u->dirty_page = 1;
    if (!u->dirty_page && !u->dirty_bar && !u->dirty_all) return 0;
    if (!u->dirty_bar && !u->dirty_all && u->spin - u->page_drawn < 50 && page_quiet(u->p)) return 0;
    if (u->dirty_page) u->page_drawn = u->spin;
    if (u->dirty_page) {
        uint64_t t = plat_now_ms(); page_sync(u->p); uint64_t t2 = plat_now_ms(); if (t2 - t > 0) u->t_layout = (unsigned)(t2 - t);
        sx = sy = 0; page_scroll(u->p, &sx, &sy); page_render_view(u->p, &u->view, sx, sy); u->t_paint = (unsigned)(plat_now_ms() - t2);
        u->shown_sx = sx; u->shown_sy = sy;
    }
    int bar_only = !u->dirty_page && !u->dirty_all && !u->notice && !u->popup.on;
    if (bar_only) draw_toolbar(u); else compose(u);
    *y0 = 0; *y1 = bar_only ? BAR_H : u->h;
    u->dirty_page = u->dirty_bar = u->dirty_all = 0; return 1;
}

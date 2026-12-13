#ifndef PARALLAX_UI_H
#define PARALLAX_UI_H
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define UI_BAR    0xf6f6f8
#define UI_LINE   0xd9d9de
#define UI_HOVER  0xe7e7ec
#define UI_TEXT   0x1d1d22
#define UI_MUTED  0x6e6e78
#define UI_OFF    0xbcbcc4
#define UI_ACCENT 0x3565d8
#define UI_UNUSED __attribute__((unused))
#define BTN_W 32
UI_UNUSED static void ui_search_url(const char *words, char *out, size_t cap) {
    size_t n = (size_t)snprintf(out, cap, "https://lite.duckduckgo.com/lite/?q=");
    for (const unsigned char *s = (const unsigned char *)words; *s && n + 4 < cap; s++) {
        if ((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || strchr("-_.~", *s)) out[n++] = (char)*s;
        else if (*s == ' ') out[n++] = '+';
        else n += (size_t)snprintf(out + n, cap - n, "%%%02X", *s);
    }
    out[n] = 0;
}
UI_UNUSED static void fill(canvas *cv, int x, int y, int w, int h, uint32_t c) {
    if (x < 0) { w += x; x = 0; } if (y < 0) { h += y; y = 0; } if (x + w > cv->w) w = cv->w - x; if (y + h > cv->h) h = cv->h - y;
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) cv->px[(y + j) * cv->w + x + i] = 0xff000000u | c;
}
UI_UNUSED static void frame(canvas *cv, int x, int y, int w, int h, uint32_t c) { fill(cv, x, y, w, 1, c); fill(cv, x, y + h - 1, w, 1, c); fill(cv, x, y, 1, h, c); fill(cv, x + w - 1, y, 1, h, c); }
UI_UNUSED static void blend(canvas *cv, int x, int y, uint32_t color, unsigned a) {
    if (x < 0 || y < 0 || x >= cv->w || y >= cv->h || !a) return;
    uint32_t *d = &cv->px[y * cv->w + x], o = *d, r = 0; for (int sh = 0; sh < 24; sh += 8) r |= ((((color >> sh) & 255) * a + ((o >> sh) & 255) * (255 - a)) / 255) << sh; *d = 0xff000000u | r;
}
UI_UNUSED static unsigned cover(float d) { return d <= -0.5f ? 255 : d >= 0.5f ? 0 : (unsigned)((0.5f - d) * 255.0f); }
UI_UNUSED static void round_fill(canvas *cv, int x, int y, int w, int h, int r, uint32_t color) {
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
        float dx = i < r ? (float)(r - i) - 0.5f : i >= w - r ? (float)(i - (w - r)) + 0.5f : 0, dy = j < r ? (float)(r - j) - 0.5f : j >= h - r ? (float)(j - (h - r)) + 0.5f : 0;
        blend(cv, x + i, y + j, color, dx > 0 && dy > 0 ? cover(sqrtf(dx * dx + dy * dy) - (float)r) : 255);
    }
}
UI_UNUSED static void round_box(canvas *cv, int x, int y, int w, int h, int r, uint32_t edge, uint32_t inside) {
    round_fill(cv, x, y, w, h, r, edge); round_fill(cv, x + 1, y + 1, w - 2, h - 2, r > 0 ? r - 1 : 0, inside);
}
UI_UNUSED static void stroke(canvas *cv, float x0, float y0, float x1, float y1, float width, uint32_t color) {
    float vx = x1 - x0, vy = y1 - y0, l2 = vx * vx + vy * vy, m = width / 2 + 1;
    for (int y = (int)((y0 < y1 ? y0 : y1) - m); y <= (int)((y0 > y1 ? y0 : y1) + m); y++) for (int x = (int)((x0 < x1 ? x0 : x1) - m); x <= (int)((x0 > x1 ? x0 : x1) + m); x++) {
        float px = (float)x + 0.5f - x0, py = (float)y + 0.5f - y0, t = l2 > 0 ? (px * vx + py * vy) / l2 : 0; t = t < 0 ? 0 : t > 1 ? 1 : t; px -= t * vx; py -= t * vy;
        blend(cv, x, y, color, cover(sqrtf(px * px + py * py) - width / 2));
    }
}
UI_UNUSED static void triangle(canvas *cv, float ax, float ay, float bx, float by, float cx, float cy, uint32_t color) {
    float x0 = fminf(ax, fminf(bx, cx)), y0 = fminf(ay, fminf(by, cy)), x1 = fmaxf(ax, fmaxf(bx, cx)), y1 = fmaxf(ay, fmaxf(by, cy));
    for (int y = (int)y0; y <= (int)y1; y++) for (int x = (int)x0; x <= (int)x1; x++) {
        int in = 0;
        for (int k = 0; k < 16; k++) {
            float px = (float)x + ((float)(k & 3) + 0.5f) / 4, py = (float)y + ((float)(k >> 2) + 0.5f) / 4;
            float e0 = (bx - ax) * (py - ay) - (by - ay) * (px - ax), e1 = (cx - bx) * (py - by) - (cy - by) * (px - bx), e2 = (ax - cx) * (py - cy) - (ay - cy) * (px - cx);
            in += (e0 >= 0 && e1 >= 0 && e2 >= 0) || (e0 <= 0 && e1 <= 0 && e2 <= 0);
        }
        blend(cv, x, y, color, (unsigned)(in * 255 / 16));
    }
}
UI_UNUSED static uint32_t utf8_next(const char **s) {
    const unsigned char *p = (const unsigned char *)*s; uint32_t c = *p++; int k = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
    if (k) c &= 0x3fu >> k; while (k-- && (*p & 0xc0) == 0x80) c = c << 6 | (*p++ & 63); *s = (const char *)p; return c;
}
UI_UNUSED static int text(canvas *cv, int x, int y, const char *s, const char *end, float px, uint32_t color, int clip0, int clip1) {
    float pen = (float)x;
    while (*s && (!end || s < end)) {
        uint32_t cp = utf8_next(&s); glyph_bmp g;
        if (cv && font_render(FONT_SANS, cp, px, pen - (float)(int)pen, 0, &g)) for (int j = 0; j < g.h; j++) for (int i = 0; i < g.w; i++) {
            int dx = (int)pen + g.x0 + i, dy = y + g.y0 + j; unsigned a = g.a[j * g.w + i]; if (!a || dx < clip0 || dx >= clip1 || dx < 0 || dx >= cv->w || dy < 0 || dy >= cv->h) continue;
            uint32_t *d = &cv->px[dy * cv->w + dx], o = *d, r = 0; for (int sh = 0; sh < 24; sh += 8) r |= ((((color >> sh) & 255) * a + ((o >> sh) & 255) * (255 - a)) / 255) << sh; *d = 0xff000000u | r;
        }
        pen += (float)font_advance(FONT_SANS, cp) * px / 2048.0f;
    }
    return (int)pen - x;
}

UI_UNUSED static void draw_icon(canvas *cv, int i, int x, int y, uint32_t c, int loading) {
    float cx = (float)x + BTN_W / 2.0f, cy = (float)y + BTN_W / 2.0f;
    if (i < 2) {
        float d = i ? 1.0f : -1.0f;
        stroke(cv, cx - 7 * d, cy, cx + 7 * d, cy, 2, c); stroke(cv, cx + 7 * d, cy, cx + 1 * d, cy - 6, 2, c); stroke(cv, cx + 7 * d, cy, cx + 1 * d, cy + 6, 2, c);
    } else if (loading) {
        stroke(cv, cx - 5, cy - 5, cx + 5, cy + 5, 2, c); stroke(cv, cx + 5, cy - 5, cx - 5, cy + 5, 2, c);
    } else {
        const float r = 7.0f, a0 = 0.25f, a1 = 5.25f; float px = cx + r * cosf(a0), py = cy + r * sinf(a0);
        for (int k = 1; k <= 24; k++) { float a = a0 + (a1 - a0) * (float)k / 24, nx = cx + r * cosf(a), ny = cy + r * sinf(a); stroke(cv, px, py, nx, ny, 2, c); px = nx; py = ny; }
        float ux = cosf(a1), uy = sinf(a1);
        triangle(cv, px - uy * 5.5f, py + ux * 5.5f, px + ux * 4, py + uy * 4, px - ux * 4, py - uy * 4, c);
    }
}
UI_UNUSED static void draw_lock(canvas *cv, int lx, int ly, uint32_t c) {
    stroke(cv, lx + 2, ly + 5, lx + 2, ly + 2, 1.5f, c); stroke(cv, lx + 2, ly + 2, lx + 5, ly, 1.5f, c); stroke(cv, lx + 5, ly, lx + 8, ly + 2, 1.5f, c); stroke(cv, lx + 8, ly + 2, lx + 8, ly + 5, 1.5f, c); round_fill(cv, lx, ly + 5, 11, 8, 2, c);
}
#endif

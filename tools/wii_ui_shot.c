#define _POSIX_C_SOURCE 200809L
#include "wii_ui.h"
#include "../platform/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void run(wui *u, int ms) { int y0, y1; for (int t = 0; t < ms; t += 16) { wui_render(u, 16, &y0, &y1); struct timespec ts = { 0, 16000000 }; nanosleep(&ts, 0); } }
int main(int argc, char **argv) {
    if (argc < 2) return 2;
    wui_settings set = { 0, 1, 1, 0, 0 }; wui *u = wui_new(640, 480, &set, 0, 0, 0); if (!u) return 1;
    wui_open(u, 0); run(u, 100);
    char line[2400], cmd[16], arg[2200];
    while (fgets(line, sizeof line, stdin)) {
        arg[0] = 0; if (sscanf(line, "%15s %2199[^\n]", cmd, arg) < 1) continue;
        int a = 0, b = 0; sscanf(arg, "%d %d", &a, &b);
        if (!strcmp(cmd, "move")) wui_pointer(u, a, b);
        else if (!strcmp(cmd, "click")) { wui_pointer(u, a, b); run(u, 50); wui_button(u, WUI_CLICK); }
        else if (!strcmp(cmd, "button")) wui_button(u, a);
        else if (!strcmp(cmd, "scroll")) wui_scroll(u, a);
        else if (!strcmp(cmd, "open")) wui_open(u, arg);
        else if (!strcmp(cmd, "wait")) run(u, a);
        else if (!strcmp(cmd, "shot")) {
            run(u, 50); const canvas *cv = wui_canvas(u); char path[2400]; snprintf(path, sizeof path, "%s/%s.ppm", argv[1], arg);
            FILE *f = fopen(path, "wb"); if (!f) return 1; fprintf(f, "P6\n%d %d\n255\n", cv->w, cv->h);
            for (int i = 0; i < cv->w * cv->h; i++) { uint32_t p = cv->px[i]; unsigned char c[3] = { (unsigned char)(p >> 16), (unsigned char)(p >> 8), (unsigned char)p }; fwrite(c, 1, 3, f); }
            fclose(f);
        }
        run(u, 30); { const char *v = wui_take_video(u); if (v) printf("play: %s\n", v); }
    }
    wui_free(u); return 0;
}

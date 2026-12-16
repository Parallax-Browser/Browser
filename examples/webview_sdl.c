#include "demo.h"
#include <SDL.h>
#include <stdlib.h>

static int write_ppm(const demo *d, const plx_view *view, const char *path) {
    FILE *f = fopen(path, "wb"); if (!f) return 0;
    int w = d->px->width(view), h = d->px->height(view); const uint32_t *p = d->px->pixels(view);
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; i++) { unsigned char c[3] = { (unsigned char)(p[i] >> 16), (unsigned char)(p[i] >> 8), (unsigned char)p[i] }; fwrite(c, 1, 3, f); }
    return !fclose(f);
}
static void click(demo *d, plx_view *view, const char *id) {
    char script[160], out[64]; int x, y;
    snprintf(script, sizeof script, "var r=document.getElementById('%s').getBoundingClientRect();Math.round(r.left+r.width/2)+' '+Math.round(r.top+r.height/2)", id);
    if (!d->px->eval(view, script, out, sizeof out) || sscanf(out, "%d %d", &x, &y) != 2) return;
    d->px->pointer(view, PLX_POINTER_MOVE, x, y); d->px->pointer(view, PLX_POINTER_DOWN, x, y); d->px->pointer(view, PLX_POINTER_UP, x, y);
}
static int self_test(demo *d, const char *picture) {
    plx_view *view = demo_open(d, 640, 420); if (!view) return 1;
    d->px->update(view, 16); demo_step(d, view, 1000); d->px->update(view, 16);
    click(d, view, "m"); d->px->update(view, 16);
    click(d, view, "g"); d->px->update(view, 16);
    char out[200] = ""; d->px->eval(view, "document.getElementById('s').textContent+'|'+document.getElementById('o').textContent", out, sizeof out);
    d->px->update(view, 16);
    int ok = !strcmp(out, "1|Hello friend, this is C on Linux.");
    printf("%s\n", out);
    if (picture) ok = write_ppm(d, view, picture) && ok;
    click(d, view, "q"); d->px->update(view, 16); ok = d->quit && ok;
    d->px->destroy(view); printf("webview self test: %s\n", ok ? "ok" : "FAILED");
    return !ok;
}
static void pump_audio(const demo *d, plx_view *view) {
    static SDL_AudioDeviceID device; static int failed; int16_t samples[2 * 1024];
    for (int i = 0; i < 12 && !failed; i++) {
        if (device && SDL_GetQueuedAudioSize(device) >= 48000 / 5 * 4) return;
        if (!d->px->audio(view, samples, 1024)) return;
        if (!device) {
            SDL_AudioSpec want; memset(&want, 0, sizeof want); want.freq = 48000; want.format = AUDIO_S16SYS; want.channels = 2; want.samples = 1024;
            if (SDL_InitSubSystem(SDL_INIT_AUDIO) || !(device = SDL_OpenAudioDevice(0, 0, &want, 0, 0))) { fprintf(stderr, "audio: %s\n", SDL_GetError()); failed = 1; return; }
            SDL_PauseAudioDevice(device, 0);
        }
        SDL_QueueAudio(device, samples, sizeof samples);
    }
}
static int options(demo *d, int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *next = i + 1 < argc ? argv[i + 1] : 0;
        if (!strcmp(a, "--no-cors")) site_line(&d->web, "nocors", "", "");
        else if (!strcmp(a, "--keyboard")) site_line(&d->web, "keyboard", "", "");
        else if (!strcmp(a, "--config") && next) { if (!site_file(&d->web, next, 0)) return 0; i++; }
        else if ((!strcmp(a, "--script") || !strcmp(a, "--block") || !strcmp(a, "--blocklist")) && next) { if (!site_line(&d->web, a + 2, next, "")) return 0; i++; }
        else if (a[0] != '-') site_line(&d->web, "url", a, "");
        else { fprintf(stderr, "usage: webview [url] [--config file] [--script file] [--block pattern] [--blocklist file] [--no-cors] [--keyboard]\n"); return 0; }
    }
    return 1;
}
static int dom_key(SDL_Keycode k) {
    switch (k) {
    case SDLK_BACKSPACE: return 8; case SDLK_TAB: return 9; case SDLK_RETURN: case SDLK_KP_ENTER: return 13; case SDLK_ESCAPE: return 27;
    case SDLK_PAGEUP: return 33; case SDLK_PAGEDOWN: return 34; case SDLK_END: return 35; case SDLK_HOME: return 36;
    case SDLK_LEFT: return 37; case SDLK_UP: return 38; case SDLK_RIGHT: return 39; case SDLK_DOWN: return 40; case SDLK_DELETE: return 46;
    default: return 0;
    }
}
int main(int argc, char **argv) {
    static demo d; d.px = plx_get_api(); d.host = "Linux";
    if (argc > 1 && !strcmp(argv[1], "--test")) return self_test(&d, argc > 2 ? argv[2] : 0);
    if (!options(&d, argc, argv)) return 2;
    int w = 800, h = 500;
    if (SDL_Init(SDL_INIT_VIDEO)) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    SDL_Window *win = SDL_CreateWindow("Parallax WebView", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, w, h, SDL_WINDOW_RESIZABLE);
    SDL_Renderer *ren = win ? SDL_CreateRenderer(win, -1, 0) : 0;
    SDL_Texture *tex = ren ? SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h) : 0;
    plx_view *view = tex ? demo_open(&d, w, h) : 0;
    if (!view) { fprintf(stderr, "cannot start\n"); SDL_Quit(); return 1; }
    SDL_StartTextInput();
    Uint32 last = SDL_GetTicks();
    while (!d.quit) {
        SDL_Event e; int expose = 0;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) d.quit = 1;
            else if (e.type == SDL_MOUSEMOTION) d.px->pointer(view, PLX_POINTER_MOVE, e.motion.x, e.motion.y);
            else if ((e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP) && e.button.button == SDL_BUTTON_LEFT)
                d.px->pointer(view, e.type == SDL_MOUSEBUTTONDOWN ? PLX_POINTER_DOWN : PLX_POINTER_UP, e.button.x, e.button.y);
            else if (e.type == SDL_MOUSEWHEEL) { int x, y; SDL_GetMouseState(&x, &y); d.px->scroll(view, x, y, -e.wheel.x * 40, -e.wheel.y * 40); }
            else if (e.type == SDL_TEXTINPUT) d.px->text(view, e.text.text);
            else if (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) {
                int k = dom_key(e.key.keysym.sym), m = e.key.keysym.mod;
                if (k) d.px->key(view, k, 0, (m & KMOD_SHIFT ? PLX_MOD_SHIFT : 0) | (m & KMOD_CTRL ? PLX_MOD_CTRL : 0) | (m & KMOD_ALT ? PLX_MOD_ALT : 0), e.type == SDL_KEYDOWN);
            } else if (e.type == SDL_WINDOWEVENT) {
                expose = 1;
                if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED && d.px->resize(view, e.window.data1, e.window.data2)) {
                    w = e.window.data1; h = e.window.data2; SDL_DestroyTexture(tex);
                    tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h); if (!tex) d.quit = 1;
                }
            }
        }
        Uint32 now = SDL_GetTicks(); demo_step(&d, view, now - last);
        int changed = d.px->update(view, now - last); last = now;
        pump_audio(&d, view);
        if (tex && (changed || expose)) {
            SDL_UpdateTexture(tex, 0, d.px->pixels(view), w * 4); SDL_RenderCopy(ren, tex, 0, 0); SDL_RenderPresent(ren);
        }
        SDL_Delay(10);
    }
    d.px->destroy(view); site_free(&d.web); SDL_DestroyTexture(tex); SDL_DestroyRenderer(ren); SDL_DestroyWindow(win); SDL_Quit();
    return 0;
}

#include "demo.h"
#include "../tools/wii_storage.h"
#include <gccore.h>
#include <malloc.h>
#include <ogc/lwp_watchdog.h>
#include <stdlib.h>
#include <unistd.h>
#include <wiiuse/wpad.h>
#ifdef PLX_MODULE
#include "../include/parallax_loader.h"
static const plx_api *load_module(const char *dir, char *error, size_t cap) {
    if (!dir) { snprintf(error, cap, "no SD card or USB drive"); return 0; }
    char path[96]; snprintf(path, sizeof path, "%s", wii_path(dir, "parallax.plm"));
    FILE *f = fopen(path, "rb"); if (!f) { snprintf(error, cap, "%s is missing", path); return 0; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    void *file = n > 0 ? malloc((size_t)n) : 0;
    int got = file && fread(file, 1, (size_t)n, f) == (size_t)n; fclose(f);
    const plx_api *api = 0;
    if (got) {
        size_t need = plx_module_size(file, (size_t)n); void *memory = need ? memalign(32, need) : 0;
        api = plx_module_load(file, (size_t)n, memory, need, plx_imports, plx_import_count, error, cap);
        if (!api) free(memory);
    } else snprintf(error, cap, "cannot read %s", path);
    free(file);
    if (api && api->version != PLX_API_VERSION) { snprintf(error, cap, "the module has another version"); return 0; }
    return api;
}
#endif

static GXRModeObj *mode;
static uint32_t *xfb[2], *shadow;
static int current;

static void present(int px, int py) {
    int w = mode->fbWidth, h = mode->xfbHeight, stride = w / 2; uint32_t *out = xfb[current ^= 1];
    memcpy(out, shadow, (size_t)h * stride * 4);
    if (px >= 0) for (int j = 0; j < 14; j++) for (int i = 0; i <= j / 2; i++) {
        int x = (px + i) / 2, y = py + j;
        if (x >= 0 && y >= 0 && x < stride && y < h) out[(size_t)y * stride + x] = i == j / 2 || j == 13 ? 0x10801080u : 0xeb80eb80u;
    }
    DCFlushRange(out, (u32)h * stride * 4);
    VIDEO_SetNextFramebuffer(out); VIDEO_Flush(); VIDEO_WaitVSync();
}

int main(void) {
    VIDEO_Init(); WPAD_Init(); PAD_Init();
    mode = VIDEO_GetPreferredMode(0);
    for (int i = 0; i < 2; i++) xfb[i] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
    VIDEO_Configure(mode); VIDEO_ClearFrameBuffer(mode, xfb[0], COLOR_BLACK); VIDEO_SetNextFramebuffer(xfb[0]); VIDEO_SetBlack(false); VIDEO_Flush(); VIDEO_WaitVSync();
    WPAD_SetDataFormat(WPAD_CHAN_0, WPAD_FMT_BTNS_ACC_IR); WPAD_SetVRes(WPAD_CHAN_0, mode->fbWidth, mode->xfbHeight);
    int w = mode->fbWidth, h = mode->xfbHeight;
    const char *dir = wii_storage();
    static demo d; d.host = "the Wii";
    if (dir) { char path[96]; snprintf(path, sizeof path, "%s", wii_path(dir, "webview.txt")); FILE *config = fopen(path, "rb"); if (config) { fclose(config); site_file(&d.web, path, 0); } }
#ifdef PLX_MODULE
    char error[160] = ""; d.px = load_module(dir, error, sizeof error);
    if (!d.px) { SYS_Report("[webview] %s\n", error); return 1; }
#else
    d.px = plx_get_api();
#endif
    shadow = memalign(32, (size_t)w * h * 2);
    plx_view *view = shadow ? demo_open(&d, w, h) : 0;
    if (!view) { SYS_Report("[webview] out of memory\n"); return 1; }
    memset(shadow, 0, (size_t)w * h * 2);
    uint64_t last = ticks_to_millisecs(gettime()); int px = w / 2, py = h / 2;
    while (!d.quit) {
        WPAD_ScanPads(); PAD_ScanPads();
        u32 down = WPAD_ButtonsDown(0), up = WPAD_ButtonsUp(0), held = WPAD_ButtonsHeld(0);
        u16 gdown = PAD_ButtonsDown(0), gup = PAD_ButtonsUp(0);
        if ((down & WPAD_BUTTON_HOME) || (gdown & PAD_BUTTON_START)) break;
        ir_t ir; WPAD_IR(0, &ir);
        int nx = px, ny = py, sx = PAD_StickX(0), sy = PAD_StickY(0);
        if (ir.valid) { nx = (int)ir.x; ny = (int)ir.y; }
        if (sx > 20 || sx < -20) nx += sx / 8;
        if (sy > 20 || sy < -20) ny -= sy / 8;
        nx = nx < 0 ? 0 : nx >= w ? w - 1 : nx; ny = ny < 0 ? 0 : ny >= h ? h - 1 : ny;
        if (nx != px || ny != py) { px = nx; py = ny; d.px->pointer(view, PLX_POINTER_MOVE, px, py); int pos[2] = { px, py }; d.px->add_entropy(pos, sizeof pos); }
        if ((down & WPAD_BUTTON_A) || (gdown & PAD_BUTTON_A)) d.px->pointer(view, PLX_POINTER_DOWN, px, py);
        if ((up & WPAD_BUTTON_A) || (gup & PAD_BUTTON_A)) d.px->pointer(view, PLX_POINTER_UP, px, py);
        if ((down & WPAD_BUTTON_B) || (gdown & PAD_BUTTON_B)) d.px->go(view, -1);
        if (held & WPAD_BUTTON_DOWN) d.px->scroll(view, px, py, 0, 24);
        if (held & WPAD_BUTTON_UP) d.px->scroll(view, px, py, 0, -24);
        uint64_t now = ticks_to_millisecs(gettime()); double ms = (double)(now - last); last = now;
        demo_step(&d, view, ms);
        if (d.px->update(view, ms)) d.px->to_yuyv(d.px->pixels(view), w, h, shadow);
        present(px, py);
    }
    d.px->destroy(view);
    return 0;
}

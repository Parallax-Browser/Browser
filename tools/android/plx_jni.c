#include <jni.h>
#include <android/bitmap.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <sys/stat.h>
#include "../../include/parallax.h"
#include "../../platform/platform.h"

static plx_view *g_view;
static char g_dir[512];

static void on_alert(void *user, plx_view *view, const char *text) { (void)user; (void)view; plat_log(text ? text : ""); }
static int allow_nav(void *user, plx_view *view, const char *url) { (void)user; (void)view; (void)url; return 1; }

JNIEXPORT jint JNICALL Java_xyz_parallax_browser_Native_create(JNIEnv *env, jclass c, jstring dir, jint w, jint h, jstring ua, jint js, jint images) {
    (void)c;
    if (g_view) { plx_destroy(g_view); g_view = 0; }
    const char *d = (*env)->GetStringUTFChars(env, dir, 0); snprintf(g_dir, sizeof g_dir, "%s", d); (*env)->ReleaseStringUTFChars(env, dir, d);
    mkdir(g_dir, 0777); setenv("HOME", g_dir, 1);
    static char uabuf[512];
    const char *u = ua ? (*env)->GetStringUTFChars(env, ua, 0) : 0; snprintf(uabuf, sizeof uabuf, "%s", u ? u : ""); if (u) (*env)->ReleaseStringUTFChars(env, ua, u);
    plx_config cfg; memset(&cfg, 0, sizeof cfg);
    cfg.width = w; cfg.height = h; cfg.no_javascript = !js; cfg.no_images = !images; cfg.keyboard = PLX_KEYBOARD_OFF;
    cfg.user_agent = uabuf[0] ? uabuf : 0; cfg.on_alert = on_alert; cfg.allow_navigation = allow_nav;
    g_view = plx_create(&cfg);
    return g_view != 0;
}
JNIEXPORT void JNICALL Java_xyz_parallax_browser_Native_destroy(JNIEnv *env, jclass c) { (void)env; (void)c; if (g_view) { plx_destroy(g_view); g_view = 0; } }
JNIEXPORT void JNICALL Java_xyz_parallax_browser_Native_zoom(JNIEnv *env, jclass c, jfloat z) { (void)env; (void)c; plx_set_zoom(z); }
JNIEXPORT jint JNICALL Java_xyz_parallax_browser_Native_resize(JNIEnv *env, jclass c, jint w, jint h) { (void)env; (void)c; return g_view ? plx_resize(g_view, w, h) : 0; }
JNIEXPORT jint JNICALL Java_xyz_parallax_browser_Native_load(JNIEnv *env, jclass c, jstring url) {
    (void)c; if (!g_view) return 0;
    const char *u = (*env)->GetStringUTFChars(env, url, 0); int r = plx_load_url(g_view, u); (*env)->ReleaseStringUTFChars(env, url, u); return r;
}
JNIEXPORT jint JNICALL Java_xyz_parallax_browser_Native_go(JNIEnv *env, jclass c, jint delta) { (void)env; (void)c; return g_view ? plx_go(g_view, delta) : 0; }
JNIEXPORT jint JNICALL Java_xyz_parallax_browser_Native_reload(JNIEnv *env, jclass c) { (void)env; (void)c; return g_view ? plx_reload(g_view) : 0; }
JNIEXPORT jstring JNICALL Java_xyz_parallax_browser_Native_url(JNIEnv *env, jclass c) { (void)c; const char *u = g_view ? plx_url(g_view) : 0; return (*env)->NewStringUTF(env, u ? u : ""); }
JNIEXPORT jstring JNICALL Java_xyz_parallax_browser_Native_title(JNIEnv *env, jclass c) { (void)c; const char *u = g_view ? plx_title(g_view) : 0; return (*env)->NewStringUTF(env, u ? u : ""); }
JNIEXPORT void JNICALL Java_xyz_parallax_browser_Native_pointer(JNIEnv *env, jclass c, jint type, jint x, jint y) { (void)env; (void)c; if (g_view) plx_pointer(g_view, type, x, y); }
JNIEXPORT void JNICALL Java_xyz_parallax_browser_Native_scroll(JNIEnv *env, jclass c, jint x, jint y, jint dx, jint dy) { (void)env; (void)c; if (g_view) plx_scroll(g_view, x, y, dx, dy); }
JNIEXPORT void JNICALL Java_xyz_parallax_browser_Native_key(JNIEnv *env, jclass c, jint code, jint ch, jint mods, jint down) { (void)env; (void)c; if (g_view) plx_key(g_view, code, ch, mods, down); }
JNIEXPORT void JNICALL Java_xyz_parallax_browser_Native_text(JNIEnv *env, jclass c, jstring s) {
    (void)c; if (!g_view) return;
    const char *t = (*env)->GetStringUTFChars(env, s, 0); plx_text(g_view, t); (*env)->ReleaseStringUTFChars(env, s, t);
}

JNIEXPORT jint JNICALL Java_xyz_parallax_browser_Native_update(JNIEnv *env, jclass c, jdouble ms, jobject bmp) {
    (void)c; if (!g_view) return 0;
    int changed = plx_update(g_view, ms), flags = 0;
    if (plx_loading(g_view)) flags |= 2;
    if (plx_editing(g_view)) flags |= 4;
    if (changed && bmp) {
        const uint32_t *src = plx_pixels(g_view); int w = plx_width(g_view), h = plx_height(g_view); AndroidBitmapInfo info; void *px = 0;
        if (src && AndroidBitmap_getInfo(env, bmp, &info) == 0 && AndroidBitmap_lockPixels(env, bmp, &px) == 0) {
            for (int y = 0; y < h && (uint32_t)y < info.height; y++) {
                const uint32_t *s = src + (size_t)y * (size_t)w; uint32_t *d = (uint32_t *)((uint8_t *)px + (size_t)y * info.stride);
                int n = w < (int)info.width ? w : (int)info.width;
                for (int x = 0; x < n; x++) { uint32_t p = s[x]; d[x] = 0xff000000u | (p & 0xff00u) | ((p & 0xffu) << 16) | ((p >> 16) & 0xffu); }
            }
            AndroidBitmap_unlockPixels(env, bmp); flags |= 1;
        }
    }
    return flags;
}
JNIEXPORT jint JNICALL Java_xyz_parallax_browser_Native_audio(JNIEnv *env, jclass c, jshortArray buf, jint frames) {
    (void)c; if (!g_view) return 0;
    jshort *p = (*env)->GetShortArrayElements(env, buf, 0); int r = plx_audio(g_view, (int16_t *)p, frames); (*env)->ReleaseShortArrayElements(env, buf, p, 0); return r;
}

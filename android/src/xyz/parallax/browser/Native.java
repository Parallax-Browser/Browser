package xyz.parallax.browser;

import android.graphics.Bitmap;

final class Native {
    static { System.loadLibrary("parallax"); }
    static native int create(String dir, int w, int h, String ua, int js, int images);
    static native void destroy();
    static native void zoom(float z);
    static native int resize(int w, int h);
    static native int load(String url);
    static native int go(int delta);
    static native int reload();
    static native String url();
    static native String title();
    static native void pointer(int type, int x, int y);
    static native void scroll(int x, int y, int dx, int dy);
    static native void key(int code, int ch, int mods, int down);
    static native void text(String s);
    static native int update(double ms, Bitmap bmp);
    static native int audio(short[] buf, int frames);
}

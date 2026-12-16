package xyz.parallax.browser;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.drawable.GradientDrawable;
import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioTrack;
import android.net.Uri;
import android.os.Bundle;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.SurfaceHolder;
import android.view.VelocityTracker;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.PopupMenu;
import android.widget.ProgressBar;
import android.widget.TextView;

import java.util.concurrent.LinkedBlockingQueue;

public class MainActivity extends Activity implements SurfaceHolder.Callback, PageView.Sink {
    private static final String MOBILE_UA = "Mozilla/5.0 (Linux; Android 14; Mobile) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/120.0 Mobile Safari/537.36 Parallax/0.1";
    private static final String DESKTOP_UA = "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/120.0 Safari/537.36 Parallax/0.1";

    private PageView page;
    private EditText address;
    private ProgressBar progress;
    private TextView back, reload;
    private final LinkedBlockingQueue<Runnable> queue = new LinkedBlockingQueue<Runnable>();
    private volatile boolean running;
    private Thread thread;
    private Bitmap bitmap;
    private int sw, sh, lw, lh;
    private float scale = 1f;
    private String startUrl = "";
    private boolean desktop, js = true, images = true, editing, loading;
    private String shownUrl = "";
    private SharedPreferences prefs;

    private int dp(float v) { return Math.round(v * getResources().getDisplayMetrics().density); }

    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        prefs = getSharedPreferences("parallax", MODE_PRIVATE);
        desktop = prefs.getBoolean("desktop", false);
        js = prefs.getBoolean("js", true);
        images = prefs.getBoolean("images", true);
        getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
        getWindow().setStatusBarColor(Color.rgb(24, 28, 36));
        getWindow().setNavigationBarColor(Color.rgb(24, 28, 36));
        startUrl = urlOf(getIntent());

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(Color.rgb(24, 28, 36));
        root.setFitsSystemWindows(true);

        LinearLayout bar = new LinearLayout(this);
        bar.setOrientation(LinearLayout.HORIZONTAL);
        bar.setGravity(Gravity.CENTER_VERTICAL);
        bar.setPadding(dp(4), dp(4), dp(4), dp(4));
        back = button("‹", new View.OnClickListener() { public void onClick(View v) { post(new Runnable() { public void run() { Native.go(-1); } }); } });
        address = new EditText(this);
        address.setSingleLine(true);
        address.setTextColor(Color.WHITE);
        address.setHintTextColor(Color.rgb(150, 156, 170));
        address.setHint("Search or enter address");
        address.setTextSize(15);
        address.setInputType(android.text.InputType.TYPE_CLASS_TEXT | android.text.InputType.TYPE_TEXT_VARIATION_URI);
        address.setImeOptions(EditorInfo.IME_ACTION_GO | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        address.setSelectAllOnFocus(true);
        GradientDrawable pill = new GradientDrawable();
        pill.setColor(Color.rgb(44, 50, 62));
        pill.setCornerRadius(dp(20));
        address.setBackground(pill);
        address.setPadding(dp(14), dp(8), dp(14), dp(8));
        address.setOnEditorActionListener(new TextView.OnEditorActionListener() {
            public boolean onEditorAction(TextView v, int id, KeyEvent e) {
                go(address.getText().toString());
                page.requestFocus();
                hideKeyboard(address);
                return true;
            }
        });
        reload = button("↻", new View.OnClickListener() {
            public void onClick(View v) { post(new Runnable() { public void run() { if (loading) Native.load("about:blank"); else Native.reload(); } }); }
        });
        TextView menu = button("⋮", new View.OnClickListener() { public void onClick(View v) { showMenu(v); } });
        bar.addView(back, new LinearLayout.LayoutParams(dp(40), dp(40)));
        bar.addView(address, new LinearLayout.LayoutParams(0, dp(40), 1f));
        bar.addView(reload, new LinearLayout.LayoutParams(dp(40), dp(40)));
        bar.addView(menu, new LinearLayout.LayoutParams(dp(40), dp(40)));
        root.addView(bar, new LinearLayout.LayoutParams(-1, -2));

        FrameLayout body = new FrameLayout(this);
        page = new PageView(this);
        page.setSink(this);
        page.getHolder().addCallback(this);
        page.setOnTouchListener(new View.OnTouchListener() { public boolean onTouch(View v, MotionEvent e) { return touch(e); } });
        body.addView(page, new FrameLayout.LayoutParams(-1, -1));
        progress = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        progress.setIndeterminate(true);
        progress.setVisibility(View.INVISIBLE);
        body.addView(progress, new FrameLayout.LayoutParams(-1, dp(3)));
        root.addView(body, new LinearLayout.LayoutParams(-1, 0, 1f));
        setContentView(root);
    }

    private TextView button(String glyph, View.OnClickListener l) {
        TextView t = new TextView(this);
        t.setText(glyph);
        t.setTextColor(Color.WHITE);
        t.setTextSize(24);
        t.setGravity(Gravity.CENTER);
        t.setOnClickListener(l);
        return t;
    }

    private void showMenu(View anchor) {
        PopupMenu m = new PopupMenu(this, anchor);
        m.getMenu().add(0, 1, 0, "Forward");
        m.getMenu().add(0, 2, 1, "Desktop site").setCheckable(true).setChecked(desktop);
        m.getMenu().add(0, 3, 2, "JavaScript").setCheckable(true).setChecked(js);
        m.getMenu().add(0, 4, 3, "Images").setCheckable(true).setChecked(images);
        m.getMenu().add(0, 5, 4, "Text size: " + Math.round(prefs.getFloat("scale", 1f) * 100) + "%");
        m.setOnMenuItemClickListener(new PopupMenu.OnMenuItemClickListener() {
            public boolean onMenuItemClick(android.view.MenuItem it) {
                int id = it.getItemId();
                if (id == 5) {
                    float cur = prefs.getFloat("scale", 1f), next = cur < 0.9f ? 1f : cur < 1.1f ? 1.25f : cur < 1.4f ? 1.5f : cur < 1.7f ? 0.8f : 1f;
                    prefs.edit().putFloat("scale", next).apply();
                    startUrl = shownUrl;
                    restart();
                } else if (id == 1) post(new Runnable() { public void run() { Native.go(1); } });
                else {
                    if (id == 2) desktop = !desktop; else if (id == 3) js = !js; else images = !images;
                    prefs.edit().putBoolean("desktop", desktop).putBoolean("js", js).putBoolean("images", images).apply();
                    startUrl = shownUrl;
                    restart();
                }
                return true;
            }
        });
        m.show();
    }

    private void go(String text) {
        final String t = text.trim();
        if (t.isEmpty()) return;
        final String url;
        if (t.contains("://") || t.startsWith("about:") || t.startsWith("data:") || t.startsWith("file:")) url = t;
        else if (t.contains(".") && !t.contains(" ")) url = t;
        else url = "https://duckduckgo.com/html/?q=" + Uri.encode(t);
        post(new Runnable() { public void run() { Native.load(url); } });
    }

    private void post(Runnable r) { queue.offer(r); }

    private static String urlOf(Intent i) {
        Uri u = i == null ? null : i.getData();
        return u == null ? "" : u.toString();
    }

    @Override
    protected void onNewIntent(Intent i) {
        super.onNewIntent(i);
        final String u = urlOf(i);
        if (!u.isEmpty()) post(new Runnable() { public void run() { Native.load(u); } });
    }

    public void text(final String s) { post(new Runnable() { public void run() { Native.text(s); } }); }

    public void key(final int code, final int ch, final int down) { post(new Runnable() { public void run() { Native.key(code, ch, 0, down); } }); }

    private float downX, downY, lastY, lastX;
    private boolean dragging;
    private VelocityTracker vt;

    private boolean touch(MotionEvent e) {
        final int x = Math.round(e.getX() / scale), y = Math.round(e.getY() / scale);
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                downX = lastX = e.getX(); downY = lastY = e.getY(); dragging = false; fling = 0;
                if (vt != null) vt.recycle();
                vt = VelocityTracker.obtain(); vt.addMovement(e);
                break;
            case MotionEvent.ACTION_MOVE:
                if (vt != null) vt.addMovement(e);
                float slop = ViewConfiguration.get(this).getScaledTouchSlop();
                if (!dragging && (Math.abs(e.getY() - downY) > slop || Math.abs(e.getX() - downX) > slop)) dragging = true;
                if (dragging) {
                    final int dy = Math.round((lastY - e.getY()) / scale), dx = Math.round((lastX - e.getX()) / scale);
                    lastY = e.getY(); lastX = e.getX();
                    final int cx = x, cy = y;
                    if (dx != 0 || dy != 0) post(new Runnable() { public void run() { Native.scroll(cx, cy, dx, dy); } });
                }
                break;
            case MotionEvent.ACTION_UP:
                if (!dragging) {
                    post(new Runnable() { public void run() { Native.pointer(0, x, y); Native.pointer(1, x, y); Native.pointer(2, x, y); } });
                } else if (vt != null) {
                    vt.addMovement(e); vt.computeCurrentVelocity(1000);
                    fling = -vt.getYVelocity() / scale; flingX = x; flingY = y;
                }
                if (vt != null) { vt.recycle(); vt = null; }
                break;
            case MotionEvent.ACTION_CANCEL:
                if (vt != null) { vt.recycle(); vt = null; }
                break;
        }
        return true;
    }

    private volatile float fling, flingX, flingY;

    @Override
    public void surfaceCreated(SurfaceHolder h) {}

    @Override
    public void surfaceChanged(SurfaceHolder h, int f, int w, int hh) {
        sw = w; sh = hh;
        lw = w; lh = hh; scale = 1f;
        if (running) {
            final int nw = lw, nh = lh;
            final Bitmap nb = Bitmap.createBitmap(nw, nh, Bitmap.Config.ARGB_8888);
            post(new Runnable() { public void run() { Native.resize(nw, nh); bitmap = nb; forceDraw = true; } });
        } else startEngine();
    }

    @Override
    public void surfaceDestroyed(SurfaceHolder h) { stopEngine(); }

    private volatile boolean forceDraw;

    private void restart() {
        stopEngine();
        if (sw > 0) {
            lw = sw; lh = sh; scale = 1f;
            startEngine();
        }
    }

    private void startEngine() {
        if (running) return;
        bitmap = Bitmap.createBitmap(lw, lh, Bitmap.Config.ARGB_8888);
        final String url = startUrl;
        running = true;
        thread = new Thread(null, new Runnable() { public void run() { engine(url); } }, "parallax", 16L << 20);
        thread.start();
    }

    private void stopEngine() {
        running = false;
        if (thread != null) { try { thread.join(3000); } catch (InterruptedException e) {} thread = null; }
    }

    private void engine(String url) {
        Native.zoom(getResources().getDisplayMetrics().density * prefs.getFloat("scale", 1f));
        if (Native.create(getFilesDir().getAbsolutePath() + "/parallax", lw, lh, desktop ? DESKTOP_UA : MOBILE_UA, js ? 1 : 0, images ? 1 : 0) == 0) { running = false; return; }
        if (url != null && !url.isEmpty()) Native.load(url); else Native.load("about:blank");
        SurfaceHolder h = page.getHolder();
        AudioTrack track = null;
        short[] pcm = new short[2048 * 2];
        long written = 0;
        long last = System.nanoTime(), idle = 0;
        String lastUrl = "";
        boolean wasEditing = false, wasLoading = false;
        while (running) {
            Runnable r;
            while ((r = queue.poll()) != null) r.run();
            if (fling != 0) {
                float f = fling; int step = Math.round(f / 60f);
                if (Math.abs(f) < 40 || step == 0) fling = 0; else { Native.scroll((int) flingX, (int) flingY, 0, step); fling = f * 0.95f; }
            }
            long now = System.nanoTime();
            double ms = (now - last) / 1e6; last = now;
            Bitmap bmp = bitmap;
            int flags = Native.update(ms, bmp);
            boolean edit = (flags & 4) != 0, load = (flags & 2) != 0;
            if (edit != wasEditing) { wasEditing = edit; editing = edit; ui(edit ? 1 : 2, null); }
            if (load != wasLoading) { wasLoading = load; loading = load; ui(load ? 3 : 4, null); }
            if ((flags & 1) != 0 || forceDraw || ++idle > 90) {
                idle = 0; forceDraw = false;
                Canvas c = h.lockCanvas();
                if (c != null) { c.drawBitmap(bmp, null, new Rect(0, 0, sw, sh), paintFilter); h.unlockCanvasAndPost(c); }
            }
            int got = 0;
            long queued = track == null ? 0 : written - (track.getPlaybackHeadPosition() & 0xffffffffL);
            for (int k = 0; k < 4 && queued < 9600; k++) {
                got = Native.audio(pcm, 2048);
                if (got <= 0) break;
                if (track == null) {
                    int bytes = Math.max(AudioTrack.getMinBufferSize(48000, AudioFormat.CHANNEL_OUT_STEREO, AudioFormat.ENCODING_PCM_16BIT), 48000 * 4);
                    track = new AudioTrack.Builder()
                        .setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).setContentType(AudioAttributes.CONTENT_TYPE_MOVIE).build())
                        .setAudioFormat(new AudioFormat.Builder().setSampleRate(48000).setChannelMask(AudioFormat.CHANNEL_OUT_STEREO).setEncoding(AudioFormat.ENCODING_PCM_16BIT).build())
                        .setBufferSizeInBytes(bytes).setTransferMode(AudioTrack.MODE_STREAM).build();
                    track.play();
                }
                int w = track.write(pcm, 0, got * 2, AudioTrack.WRITE_NON_BLOCKING);
                if (w > 0) { written += w / 2; queued += w / 2; }
            }
            String u = Native.url();
            if (!u.equals(lastUrl)) { lastUrl = u; shownUrl = u; ui(5, u); }
            try { Thread.sleep((flags & 1) != 0 ? 3 : 10); } catch (InterruptedException e) { break; }
        }
        if (track != null) { track.stop(); track.release(); }
        Native.destroy();
    }

    private final Paint paintFilter = new Paint(Paint.FILTER_BITMAP_FLAG);

    private void ui(final int what, final String s) {
        runOnUiThread(new Runnable() {
            public void run() {
                switch (what) {
                    case 1: page.requestFocus(); ((InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE)).showSoftInput(page, 0); break;
                    case 2: hideKeyboard(page); break;
                    case 3: progress.setVisibility(View.VISIBLE); reload.setText("✕"); break;
                    case 4: progress.setVisibility(View.INVISIBLE); reload.setText("↻"); break;
                    case 5: if (!address.hasFocus()) address.setText(s); break;
                }
            }
        });
    }

    private void hideKeyboard(View v) {
        ((InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE)).hideSoftInputFromWindow(v.getWindowToken(), 0);
    }

    @Override
    public boolean onKeyDown(int code, KeyEvent e) {
        if (code == KeyEvent.KEYCODE_BACK) { post(new Runnable() { public void run() { if (Native.go(-1) == 0) runOnUiThread(new Runnable() { public void run() { finish(); } }); } }); return true; }
        return super.onKeyDown(code, e);
    }

    @Override
    protected void onDestroy() {
        stopEngine();
        super.onDestroy();
    }
}

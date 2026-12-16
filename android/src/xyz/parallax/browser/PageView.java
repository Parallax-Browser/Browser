package xyz.parallax.browser;

import android.content.Context;
import android.text.InputType;
import android.view.KeyEvent;
import android.view.SurfaceView;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;

final class PageView extends SurfaceView {
    interface Sink {
        void text(String s);
        void key(int code, int ch, int down);
    }

    private Sink sink;

    PageView(Context c) {
        super(c);
        setFocusable(true);
        setFocusableInTouchMode(true);
    }

    void setSink(Sink s) { sink = s; }

    @Override
    public boolean onCheckIsTextEditor() { return true; }

    @Override
    public InputConnection onCreateInputConnection(EditorInfo out) {
        out.inputType = InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS | InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD;
        out.imeOptions = EditorInfo.IME_FLAG_NO_EXTRACT_UI | EditorInfo.IME_FLAG_NO_FULLSCREEN | EditorInfo.IME_ACTION_GO;
        return new BaseInputConnection(this, false) {
            @Override
            public boolean commitText(CharSequence t, int pos) {
                if (sink != null && t != null && t.length() > 0) sink.text(t.toString());
                return true;
            }

            @Override
            public boolean setComposingText(CharSequence t, int pos) { return commitText(t, pos); }

            @Override
            public boolean deleteSurroundingText(int before, int after) {
                if (sink == null) return true;
                for (int i = 0; i < before; i++) { sink.key(8, 8, 1); sink.key(8, 8, 0); }
                for (int i = 0; i < after; i++) { sink.key(46, 0, 1); sink.key(46, 0, 0); }
                return true;
            }

            @Override
            public boolean sendKeyEvent(KeyEvent e) {
                if (sink == null) return true;
                int code = e.getKeyCode(), down = e.getAction() == KeyEvent.ACTION_DOWN ? 1 : 0;
                if (code == KeyEvent.KEYCODE_DEL) sink.key(8, 8, down);
                else if (code == KeyEvent.KEYCODE_FORWARD_DEL) sink.key(46, 0, down);
                else if (code == KeyEvent.KEYCODE_ENTER) sink.key(13, 13, down);
                else if (down == 1 && e.getUnicodeChar() != 0) sink.text(new String(Character.toChars(e.getUnicodeChar())));
                return true;
            }

            @Override
            public boolean performEditorAction(int action) {
                if (sink != null) { sink.key(13, 13, 1); sink.key(13, 13, 0); }
                return true;
            }
        };
    }
}

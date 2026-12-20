package org.nakedui;

import android.content.ClipData;
import android.content.ClipboardManager;
import android.graphics.Canvas;
import android.graphics.Rect;
import android.os.Handler;
import android.os.Looper;
import android.text.InputType;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.ExtractedText;
import android.view.inputmethod.ExtractedTextRequest;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;
import java.text.BreakIterator;
import java.util.Locale;

/** The native editor owns committed text. Composition is an IME-local overlay until committed. */
final class EditorBridge {
    static final int MULTI = 1, SECRET = 2, READ_ONLY = 4, NUMBER = 8, DECIMAL = 16;
    private final NakedUIView view;
    private final InputMethodManager ime;
    private final EditorHandles handles;
    private long generation;
    private int options;
    private Connection connection;
    private int[] last;
    private boolean keyboard;

    EditorBridge(NakedUIView view) {
        this.view = view;
        ime = view.getContext().getSystemService(InputMethodManager.class);
        handles = new EditorHandles(view, this);
    }
    private long id() { return view.nativeHandle(); }
    private boolean valid() { return generation != 0 && id() != 0 && focused(id()) == generation; }
    boolean secret() { return (options & SECRET) != 0; }
    boolean editable() { return (options & READ_ONLY) == 0; }
    boolean isEditor() { return valid() && editable() && view.hasFocus(); }
    int[] positions(boolean reveal) { return valid() ? selection(id(), generation, reveal) : null; }
    private String body() {
        String s = valid() ? content(id(), generation) : null;
        return s == null ? "" : s;
    }

    void sync() {
        long g = id() != 0 && view.hasFocus() ? focused(id()) : 0;
        if (generation != g) {
            reset(false);
            if (g == 0) return;
            generation = g;
            options = flags(id(), g);
            if (editable()) {
                ime.restartInput(view);
                show();
            }
        }
        if (!valid()) return;
        int[] a = positions(false);
        if (a != null && !java.util.Arrays.equals(last, a)) {
            boolean selectionChanged = last == null || last[0] != a[0] || last[1] != a[1];
            last = a;
            if (selectionChanged) report();
            handles.moved();
        }
    }
    void resized() { last = null; }
    void tap() {
        if (!valid()) return;
        show();
        int[] p = positions(false);
        if (p != null && p[0] == p[1]) handles.cursor();
        else handles.begin();
    }
    void show() {
        if (!isEditor()) return;
        keyboard = true;
        long expected = generation;
        view.post(() -> {
            if (keyboard && expected == generation && isEditor())
                ime.showSoftInput(view, InputMethodManager.SHOW_IMPLICIT);
        });
    }
    private void report() {
        if (!isEditor()) return;
        int[] s = positions(true);
        if (s == null) return;
        int a = s[0], b = s[1], cs = -1, ce = -1;
        if (connection != null && connection.preedit != null) {
            cs = a;
            ce = a + connection.preedit.length();
            a = b = cs + connection.cursor;
        }
        ime.updateSelection(view, a, b, cs, ce);
        int pad = (int)(12 * view.getResources().getDisplayMetrics().density);
        view.requestRectangleOnScreen(new Rect(s[8], s[9] - pad, s[8] + 2, s[9] + s[10] + pad), true);
    }
    private void reset(boolean clearFocus) {
        handles.end();
        if (valid()) {
            compose(id(), generation, "", 0);
            if (clearFocus) blur(id(), generation);
        }
        if (keyboard && view.hasFocus()) ime.hideSoftInputFromWindow(view.getWindowToken(), 0);
        keyboard = false;
        connection = null;
        generation = 0;
        last = null;
    }
    void deactivate() { reset(true); }
    boolean back() {
        if (handles.end()) return true;
        if (!keyboard || !valid()) return false;
        keyboard = false;
        if (android.os.Build.VERSION.SDK_INT >= 30 && view.getRootWindowInsets() != null &&
                !view.getRootWindowInsets().isVisible(android.view.WindowInsets.Type.ime())) return false;
        return ime.hideSoftInputFromWindow(view.getWindowToken(), 0);
    }
    InputConnection createConnection(EditorInfo info) {
        if (!isEditor()) return null;
        final boolean multi = (options & MULTI) != 0;
        info.inputType = (options & NUMBER) != 0 ? InputType.TYPE_CLASS_NUMBER |
                ((options & DECIMAL) != 0 ? InputType.TYPE_NUMBER_FLAG_DECIMAL : 0) :
                InputType.TYPE_CLASS_TEXT | (multi ? InputType.TYPE_TEXT_FLAG_MULTI_LINE : 0);
        if (secret()) info.inputType |= (options & NUMBER) != 0 ?
                InputType.TYPE_NUMBER_VARIATION_PASSWORD : InputType.TYPE_TEXT_VARIATION_PASSWORD;
        info.imeOptions = EditorInfo.IME_FLAG_NO_EXTRACT_UI | (multi ? EditorInfo.IME_ACTION_NONE : EditorInfo.IME_ACTION_DONE);
        if (secret()) info.imeOptions |= EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
        int[] s = positions(false);
        info.initialSelStart = s[0];
        info.initialSelEnd = s[1];
        if (android.os.Build.VERSION.SDK_INT >= 30 && !secret()) info.setInitialSurroundingText(body());
        if (connection != null) compose(id(), generation, "", 0);
        connection = new Connection();
        return connection;
    }
    boolean longPress(float x, float y) {
        sync();
        if (!valid()) return false;
        if (connection != null) connection.finishComposingText();
        int offset = offsetAt(id(), generation, (int)x, (int)y);
        String t = body();
        if (!secret() && !t.isEmpty() && offset >= 0) {
            BreakIterator words = BreakIterator.getWordInstance(Locale.getDefault());
            words.setText(t);
            int pos = Math.min(t.length() - 1, offset);
            int a = words.preceding(pos + 1), b = words.following(pos);
            if (a >= 0 && b > a) select(id(), generation, a, b);
        }
        handles.begin();
        report();
        return true;
    }
    boolean onTouch(MotionEvent event) { return valid() && handles.touch(event); }
    void draw(Canvas canvas) { if (valid()) handles.draw(canvas); }
    void dragTo(boolean first, int fixed, int x, int y) {
        if (!valid()) return;
        int offset = offsetAt(id(), generation, x, y);
        if (offset < 0) return;
        if (fixed < 0) select(id(), generation, offset, offset);
        else if (first) select(id(), generation, fixed, Math.min(offset, fixed));
        else select(id(), generation, fixed, Math.max(fixed, offset));
        report();
        view.invalidate();
    }
    boolean action(int action) {
        if (!valid()) return false;
        if (connection != null) connection.finishComposingText();
        int[] s = positions(false);
        if (s == null) return false;
        ClipboardManager cb = view.getContext().getSystemService(ClipboardManager.class);
        if (action == android.R.id.selectAll) return select(id(), generation, 0, body().length());
        if (action == android.R.id.copy || action == android.R.id.cut) {
            if (secret() || s[0] == s[1] || (!editable() && action == android.R.id.cut)) return false;
            cb.setPrimaryClip(ClipData.newPlainText("NakedUI", body().substring(s[0], s[1])));
            return action == android.R.id.copy || replace(id(), generation, s[0], s[1], "");
        }
        if (action == android.R.id.paste && editable()) {
            ClipData clip = cb.getPrimaryClip();
            if (clip == null || clip.getItemCount() == 0) return false;
            CharSequence text = clip.getItemAt(0).getText();
            return text != null && replace(id(), generation, s[0], s[1], text.toString());
        }
        return action == android.R.id.undo && editable() && key(id(), generation, 'Z', 2);
    }

    boolean onKeyDown(int code, KeyEvent event) {
        if (!valid()) return false;
        if (event.getAction() != KeyEvent.ACTION_DOWN) return false;
        if (event.isCtrlPressed()) {
            switch (code) {
                case KeyEvent.KEYCODE_C: return action(android.R.id.copy);
                case KeyEvent.KEYCODE_X: return action(android.R.id.cut);
                case KeyEvent.KEYCODE_V: return action(android.R.id.paste);
                case KeyEvent.KEYCODE_A: return action(android.R.id.selectAll);
                case KeyEvent.KEYCODE_Z: return action(android.R.id.undo);
            }
        }
        int vk;
        switch (code) {
            case KeyEvent.KEYCODE_DEL: vk = 8; break;
            case KeyEvent.KEYCODE_FORWARD_DEL: vk = 46; break;
            case KeyEvent.KEYCODE_ENTER: vk = 13; break;
            case KeyEvent.KEYCODE_TAB: vk = 9; break;
            case KeyEvent.KEYCODE_DPAD_LEFT: vk = 37; break;
            case KeyEvent.KEYCODE_DPAD_UP: vk = 38; break;
            case KeyEvent.KEYCODE_DPAD_RIGHT: vk = 39; break;
            case KeyEvent.KEYCODE_DPAD_DOWN: vk = 40; break;
            case KeyEvent.KEYCODE_MOVE_HOME: vk = 36; break;
            case KeyEvent.KEYCODE_MOVE_END: vk = 35; break;
            default:
                int cp = event.getUnicodeChar();
                if (!editable() || cp < 32 || !Character.isValidCodePoint(cp)) return false;
                int[] s = positions(false);
                return s != null && replace(id(), generation, s[0], s[1], new String(Character.toChars(cp)));
        }
        return key(id(), generation, vk, (event.isShiftPressed() ? 1 : 0) | (event.isCtrlPressed() ? 2 : 0));
    }

    private final class Connection extends BaseInputConnection {
        private final long token = generation;
        private String preedit;
        private int cursor;
        private int batch;
        Connection() { super(view, true); }
        private boolean ok() { return this == connection && token == generation && isEditor(); }
        private void changed() { if (batch == 0) report(); }
        @Override public Handler getHandler() { return new Handler(Looper.getMainLooper()); }
        @Override public boolean beginBatchEdit() { if (!ok()) return false; ++batch; return true; }
        @Override public boolean endBatchEdit() {
            if (!ok() || batch == 0) return false;
            --batch;
            changed();
            return batch > 0;
        }
        private String visibleText(int[] s) {
            String t = body();
            if (preedit == null) return t;
            return t.substring(0, s[0]) + preedit + t.substring(s[1]);
        }
        @Override public CharSequence getTextBeforeCursor(int n, int flags) {
            if (!ok() || secret() || n <= 0) return "";
            int[] s = positions(false);
            int end = s[0] + (preedit == null ? 0 : cursor);
            String t = visibleText(s);
            int start = Math.max(0, end - n);
            if (start < end && Character.isLowSurrogate(t.charAt(start))) ++start;
            return t.substring(start, end);
        }
        @Override public CharSequence getTextAfterCursor(int n, int flags) {
            if (!ok() || secret() || n <= 0) return "";
            int[] s = positions(false);
            int start = preedit == null ? s[1] : s[0] + cursor;
            String t = visibleText(s);
            int end = start + Math.min(n, t.length() - start);
            if (end > start && Character.isHighSurrogate(t.charAt(end - 1))) --end;
            return t.substring(start, end);
        }
        @Override public CharSequence getSelectedText(int flags) {
            if (!ok() || secret() || preedit != null) return null;
            int[] s = positions(false);
            return s[0] == s[1] ? null : body().substring(s[0], s[1]);
        }
        @Override public android.view.inputmethod.SurroundingText getSurroundingText(
                int before, int after, int flags) {
            if (android.os.Build.VERSION.SDK_INT < 31 || !ok() || secret() || before < 0 || after < 0)
                return null;
            int[] s = positions(false);
            String text = visibleText(s);
            int a = preedit == null ? s[0] : s[0] + cursor;
            int b = preedit == null ? s[1] : a;
            int start = Math.max(0, a - before), end = b + Math.min(after, text.length() - b);
            if (start < a && Character.isLowSurrogate(text.charAt(start))) ++start;
            if (end > b && Character.isHighSurrogate(text.charAt(end - 1))) --end;
            return new android.view.inputmethod.SurroundingText(text.substring(start,end), a-start, b-start, start);
        }
        @Override public ExtractedText getExtractedText(ExtractedTextRequest request, int flags) {
            if (!ok() || secret()) return null;
            ExtractedText t = new ExtractedText();
            int[] s = positions(false);
            t.text = visibleText(s);
            t.selectionStart = preedit == null ? s[0] : s[0] + cursor;
            t.selectionEnd = preedit == null ? s[1] : t.selectionStart;
            if ((options & MULTI) == 0) t.flags = ExtractedText.FLAG_SINGLE_LINE;
            return t;
        }
        @Override public boolean setSelection(int a, int b) {
            if (!ok() || a < 0 || b < 0) return false;
            if (preedit != null) {
                int[] s = positions(false);
                if (a == b && a >= s[0] && a <= s[0] + preedit.length()) {
                    cursor = a - s[0];
                    return compose(id(), token, preedit, cursor);
                }
                if (!finishComposingText()) return false;
            }
            boolean result = select(id(), token, a, b);
            changed();
            return result;
        }
        @Override public boolean setComposingRegion(int a, int b) {
            if (!ok() || secret()) return false;
            if (!finishComposingText()) return false;
            int begin = Math.max(0, Math.min(a, b)), end = Math.max(a, b);
            String t = body();
            if (begin >= end || end > t.length() || !select(id(), token, begin, end)) return false;
            return setComposingText(t.substring(begin, end), 1);
        }
        @Override public boolean setComposingText(CharSequence value, int position) {
            if (!ok() || value == null) return false;
            preedit = value.toString();
            cursor = position > 0 ? preedit.length() : 0;
            boolean result = compose(id(), token, preedit, cursor);
            changed();
            return result;
        }
        @Override public boolean commitText(CharSequence value, int position) {
            if (!ok() || value == null) return false;
            int[] s = positions(false);
            preedit = null;
            if (!replace(id(), token, s[0], s[1], value.toString())) return false;
            if (position != 1 && ok()) {
                int base = position > 0 ? positions(false)[1] : s[0];
                int dest = Math.max(0, base + position - (position > 0 ? 1 : 0));
                select(id(), token, dest, dest);
            }
            changed();
            return true;
        }
        @Override public boolean finishComposingText() {
            if (!ok()) return false;
            return preedit == null || commitText(preedit, 1);
        }
        @Override public boolean deleteSurroundingText(int before, int after) {
            return deleteRange(before, after, false);
        }
        @Override public boolean deleteSurroundingTextInCodePoints(int before, int after) {
            return deleteRange(before, after, true);
        }
        private boolean deleteRange(int before, int after, boolean points) {
            if (!ok() || before < 0 || after < 0) return false;
            if (!finishComposingText()) return false;
            int[] s = positions(false);
            String t = body();
            int a = s[0], b = s[1];
            if (points) {
                a = t.offsetByCodePoints(a, -Math.min(before, t.codePointCount(0, a)));
                b = t.offsetByCodePoints(b, Math.min(after, t.codePointCount(b, t.length())));
            } else {
                a = Math.max(0, a - before);
                b += Math.min(after, t.length() - b);
                if (a > 0 && Character.isHighSurrogate(t.charAt(a - 1))) --a;
                if (b < t.length() && Character.isLowSurrogate(t.charAt(b))) ++b;
            }
            // InputConnection 的 surrounding 范围不含选区，先删右侧，避免左侧偏移改变。
            if (b > s[1] && !replace(id(), token, s[1], b, "")) return false;
            if (a < s[0] && !replace(id(), token, a, s[0], "")) return false;
            select(id(), token, a, a + s[1] - s[0]);
            changed();
            return true;
        }
        @Override public boolean sendKeyEvent(KeyEvent event) { return ok() && onKeyDown(event.getKeyCode(), event); }
        @Override public boolean performContextMenuAction(int code) { return ok() && action(code); }
        @Override public boolean performEditorAction(int code) {
            if (!ok() || !finishComposingText()) return false;
            key(id(), token, 13, 0);
            if (code == EditorInfo.IME_ACTION_DONE) back();
            return true;
        }
        @Override public void closeConnection() {
            if (ok()) {
                compose(id(), token, "", 0);
                connection = null;
            }
            super.closeConnection();
        }
    }

    private static native long focused(long id);
    private static native int flags(long id, long generation);
    private static native String content(long id, long generation);
    private static native int[] selection(long id, long generation, boolean reveal);
    private static native int offsetAt(long id, long generation, int x, int y);
    private static native boolean select(long id, long generation, int start, int end);
    private static native boolean replace(long id, long generation, int start, int end, String text);
    private static native boolean compose(long id, long generation, String text, int cursor);
    private static native boolean key(long id, long generation, int code, int modifiers);
    private static native void blur(long id, long generation);
}

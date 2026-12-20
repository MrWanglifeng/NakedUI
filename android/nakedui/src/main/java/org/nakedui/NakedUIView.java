package org.nakedui;

import android.app.Activity;
import android.app.Application;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.res.AssetManager;
import android.content.res.TypedArray;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.Parcel;
import android.os.Parcelable;
import android.util.DisplayMetrics;
import android.util.AttributeSet;
import android.util.LongSparseArray;
import android.view.Choreographer;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import java.util.ArrayList;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.function.Consumer;

/**
 * 一个 Android View 对应一个 C++ Window。主线程构造、发送消息和关闭。
 * Activity 在销毁时自动释放视图。动态永久移除时请显式调用 close()。
 */
public final class NakedUIView extends View implements AutoCloseable {
    private static final Handler UI = new Handler(Looper.getMainLooper());
    private static final AtomicBoolean WAKE_PENDING = new AtomicBoolean();
    private static final LongSparseArray<NakedUIView> VIEWS = new LongSparseArray<>();
    private static ClipboardManager clipboard;
    private static boolean scheduled;
    private static long previousFrame;
    private static String library;
    private final String pageId, viewId;
    private final int[] location = new int[2];
    private final Activity owner;
    private final EditorBridge editor;
    private final TouchBridge touch;
    private boolean closed, active, shown;
    private long handle;
    private Bitmap buffer;
    private String savedModel, savedWidgets;
    private Consumer<String> listener;
    private final ArrayList<String> pending = new ArrayList<>();

    public static void loadLibrary(String name) {
        checkUi();
        if (name.equals(library)) return;
        if (library != null) throw new IllegalStateException("NakedUI already loaded from " + library);
        System.loadLibrary(name);
        library = name;
    }

    public NakedUIView(Context context, String pageId, String viewId) {
        this(context, null, pageId, viewId);
    }
    public NakedUIView(Context context, AttributeSet attrs) {
        this(context, attrs, null, null);
    }
    private NakedUIView(Context context, AttributeSet attrs, String pageId, String viewId) {
        super(context, attrs);
        checkUi();
        if (attrs != null) {
            TypedArray a = context.obtainStyledAttributes(attrs, R.styleable.NakedUIView);
            try {
                pageId = a.getString(R.styleable.NakedUIView_nuiPageId);
                viewId = a.getString(R.styleable.NakedUIView_nuiViewId);
            } finally { a.recycle(); }
        }
        if (library == null) throw new IllegalStateException("Call NakedUIView.loadLibrary first");
        if (pageId == null || viewId == null || pageId.isEmpty() || viewId.isEmpty())
            throw new IllegalArgumentException("Page and view IDs are required");
        this.pageId = pageId;
        this.viewId = viewId;
        Context c = context;
        while (c instanceof ContextWrapper && !(c instanceof Activity)) c = ((ContextWrapper)c).getBaseContext();
        owner = c instanceof Activity ? (Activity)c : null;
        if (owner != null) owner.getApplication().registerActivityLifecycleCallbacks(lifecycle);
        setFocusableInTouchMode(true);
        setClickable(true);
        setNestedScrollingEnabled(true);
        setSaveEnabled(true);
        setImportantForAutofill(IMPORTANT_FOR_AUTOFILL_NO_EXCLUDE_DESCENDANTS);
        clipboard = context.getApplicationContext().getSystemService(ClipboardManager.class);
        editor = new EditorBridge(this);
        touch = new TouchBridge(this);
    }

    private final Application.ActivityLifecycleCallbacks lifecycle = new Application.ActivityLifecycleCallbacks() {
        @Override public void onActivityDestroyed(Activity a) { if (a == owner) close(); }
        @Override public void onActivityCreated(Activity a, Bundle b) {}
        @Override public void onActivityStarted(Activity a) {}
        @Override public void onActivityResumed(Activity a) {}
        @Override public void onActivityPaused(Activity a) { if (a == owner) cancelInput(); }
        @Override public void onActivityStopped(Activity a) {}
        @Override public void onActivitySaveInstanceState(Activity a, Bundle b) {}
    };

    private static void checkUi() {
        if (Looper.myLooper() != Looper.getMainLooper()) throw new IllegalStateException("Android UI thread required");
    }

    private void ensureCreated() {
        if (closed || handle != 0) return;
        DisplayMetrics d = getResources().getDisplayMetrics();
        float hz = getDisplay() == null ? 60f : getDisplay().getRefreshRate();
        init(getContext().getApplicationContext().getAssets(), getContext().getFilesDir().getPath(),
             d.widthPixels, d.heightPixels, d.density, hz);
        handle = create(pageId, viewId, savedModel, savedWidgets);
        savedModel = savedWidgets = null;
        VIEWS.put(handle, this);
        setActive(handle, active, false);
        for (String value : pending) receive(handle, value);
        pending.clear();
        postFrame();
    }

    public void setOnMessageListener(Consumer<String> listener) { checkUi(); this.listener = listener; }
    public void send(String value) {
        checkUi();
        if (closed) throw new IllegalStateException("NakedUIView has been closed");
        if (handle == 0) pending.add(value);
        else receive(handle, value);
    }
    /** 绘制帧数、光栅化纳秒、格式转换纳秒、C++ 像素缓存容量，均为本实例。 */
    public long[] renderStatistics() {
        checkUi();
        return handle == 0 ? new long[4] : statistics(handle);
    }
    public boolean handleBack() {
        checkUi();
        return handle != 0 && (editor.back() || dismiss(handle));
    }
    long nativeHandle() { return handle; }
    void requestFrame() { if (active) postFrame(); }
    void syncEditor() { if (active && hasFocus()) editor.sync(); }
    void showEditor() { editor.tap(); }
    boolean onLongPress(float x, float y) { return editor.longPress(x, y); }

    private static void publish(long id, String message) {
        UI.post(() -> {
            NakedUIView v = VIEWS.get(id);
            if (v != null && v.listener != null) v.listener.accept(message);
        });
    }
    private static void wake() {
        if (WAKE_PENDING.compareAndSet(false, true)) UI.post(() -> {
            WAKE_PENDING.set(false);
            drain();
            postFrame();
        });
    }
    private static void scheduleTimer(int id, int ms) {
        UI.postDelayed(() -> { timer(id); postFrame(); }, ms);
    }
    private static void postFrame() {
        if (scheduled || VIEWS.size() == 0) return;
        scheduled = true;
        Choreographer.getInstance().postFrameCallback(NakedUIView::doFrame);
    }
    private static void doFrame(long now) {
        scheduled = false;
        boolean visible = false;
        for (int i = 0; i < VIEWS.size(); ++i) visible |= VIEWS.valueAt(i).active;
        if (!visible) { previousFrame = 0; return; }
        double dt = previousFrame == 0 ? 0 : Math.min(64.0, (now - previousFrame) / 1e6);
        previousFrame = now;
        boolean again = frame(dt);
        for (int i = 0; i < VIEWS.size(); ++i) {
            NakedUIView v = VIEWS.valueAt(i);
            if (!v.active) continue;
            again |= v.touch.tick();
            if (dirty(v.handle)) v.invalidate();
        }
        if (again) postFrame();
        else if (!scheduled) previousFrame = 0;
    }
    private static String readClipboard() {
        ClipData clip = clipboard.getPrimaryClip();
        if (clip == null || clip.getItemCount() == 0) return "";
        CharSequence s = clip.getItemAt(0).getText();
        return s == null ? "" : s.toString();
    }
    private static void writeClipboard(String text) {
        clipboard.setPrimaryClip(ClipData.newPlainText("NakedUI", text));
    }

    @Override protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        shown = isShown() && getWindowVisibility() == VISIBLE;
        updateActivity();
    }
    @Override public void onVisibilityAggregated(boolean visible) {
        super.onVisibilityAggregated(visible);
        shown = visible;
        updateActivity();
    }
    private void updateActivity() {
        boolean value = !closed && shown && isAttachedToWindow();
        if (active == value) return;
        active = value;
        if (!active) cancelInput();
        if (handle != 0) setActive(handle, value, false);
        if (active) { invalidate(); postFrame(); }
    }
    private void cancelInput() {
        if (handle == 0) return;
        touch.cancel();
        editor.deactivate();
    }
    @Override protected void onFocusChanged(boolean focused, int direction, android.graphics.Rect previous) {
        super.onFocusChanged(focused, direction, previous);
        if (!focused) cancelInput();
        else syncEditor();
    }
    @Override protected void onDetachedFromWindow() {
        shown = active = false;
        cancelInput();
        if (handle != 0) setActive(handle, false, true);
        buffer = null;
        super.onDetachedFromWindow();
    }
    @Override public void close() {
        checkUi();
        if (closed) return;
        closed = true;
        active = false;
        cancelInput();
        if (owner != null) owner.getApplication().unregisterActivityLifecycleCallbacks(lifecycle);
        if (handle != 0) {
            VIEWS.remove(handle);
            destroy(handle);
            handle = 0;
        }
        pending.clear();
        listener = null;
        buffer = null;
        invalidate();
    }

    @Override protected void onDraw(Canvas canvas) {
        if (!active || getWidth() <= 0 || getHeight() <= 0) return;
        ensureCreated();
        if (buffer == null || buffer.getWidth() != getWidth() || buffer.getHeight() != getHeight()) {
            buffer = Bitmap.createBitmap(getWidth(), getHeight(), Bitmap.Config.ARGB_8888);
            buffer.setDensity(Bitmap.DENSITY_NONE);
            editor.resized();
        }
        getLocationOnScreen(location);
        position(handle, location[0], location[1], getResources().getDisplayMetrics().density);
        if (render(handle, buffer)) canvas.drawBitmap(buffer, 0f, 0f, null);
        if (hasFocus()) { editor.sync(); editor.draw(canvas); }
    }
    @Override public boolean onTouchEvent(MotionEvent e) {
        if (!active || handle == 0) return false;
        if (e.getActionMasked() == MotionEvent.ACTION_DOWN) {
            touch.cancel();
            requestFocus();
        }
        if (editor.onTouch(e)) return true;
        boolean handled = touch.onTouch(e);
        if (touch.clicked()) performClick();
        return handled;
    }
    @Override public boolean performClick() {
        super.performClick();
        return true; // C++ 已经派发点按，Android 仅补发 View 的点击通知。
    }
    @Override public boolean onCheckIsTextEditor() { return editor != null && editor.isEditor(); }
    @Override public InputConnection onCreateInputConnection(EditorInfo out) { return editor.createConnection(out); }
    @Override public boolean onKeyDown(int key, KeyEvent e) {
        return editor.onKeyDown(key, e) || super.onKeyDown(key, e);
    }

    @Override protected Parcelable onSaveInstanceState() {
        SavedState s = new SavedState(super.onSaveInstanceState());
        s.page = pageId;
        s.view = viewId;
        s.model = handle == 0 ? savedModel : save(handle, true);
        s.widgets = handle == 0 ? savedWidgets : save(handle, false);
        return s;
    }
    @Override protected void onRestoreInstanceState(Parcelable value) {
        if (!(value instanceof SavedState)) { super.onRestoreInstanceState(value); return; }
        SavedState s = (SavedState)value;
        super.onRestoreInstanceState(s.getSuperState());
        if (s.version == 1 && pageId.equals(s.page) && viewId.equals(s.view) && handle == 0) {
            savedModel = s.model;
            savedWidgets = s.widgets;
        }
    }
    public static final class SavedState extends BaseSavedState {
        int version = 1;
        String page, view, model, widgets;
        SavedState(Parcelable parent) { super(parent); }
        private SavedState(Parcel in) {
            super(in);
            version = in.readInt();
            page = in.readString();
            view = in.readString();
            model = in.readString();
            widgets = in.readString();
        }
        @Override public void writeToParcel(Parcel out, int flags) {
            super.writeToParcel(out, flags);
            out.writeInt(version);
            out.writeString(page);
            out.writeString(view);
            out.writeString(model);
            out.writeString(widgets);
        }
        public static final Parcelable.Creator<SavedState> CREATOR = new Parcelable.Creator<SavedState>() {
            public SavedState createFromParcel(Parcel source) { return new SavedState(source); }
            public SavedState[] newArray(int n) { return new SavedState[n]; }
        };
    }

    private static native void init(AssetManager manager, String files, int w, int h, float density, float hz);
    private static native long create(String page, String view, String model, String snapshot);
    private static native void setActive(long id, boolean active, boolean detach);
    private static native void position(long id, int x, int y, float density);
    private static native boolean render(long id, Bitmap bitmap);
    private static native boolean dirty(long id);
    private static native boolean dismiss(long id);
    private static native void destroy(long id);
    private static native void receive(long id, String value);
    private static native String save(long id, boolean model);
    private static native long[] statistics(long id);
    private static native void drain();
    private static native void timer(int id);
    private static native boolean frame(double dt);
}

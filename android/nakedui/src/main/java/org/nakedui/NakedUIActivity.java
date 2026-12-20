package org.nakedui;

import android.app.Activity;
import android.os.Build;
import android.os.Bundle;
import android.view.KeyEvent;
import android.view.View;
import android.view.WindowInsets;

/** 默认全屏宿主。嵌入模式可直接使用 NakedUIView。 */
public abstract class NakedUIActivity extends Activity {
    private NakedUIView content;
    protected abstract String nativeLibrary();
    protected abstract String pageId();
    protected String viewId() { return "main"; }
    protected void onPageMessage(String message) {}

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        NakedUIView.loadLibrary(nativeLibrary());
        content = new NakedUIView(this, pageId(), viewId());
        content.setId(android.R.id.primary);
        content.setOnMessageListener(this::onPageMessage);
        setContentView(content);
        applyInsets((View)content.getParent());
        if (Build.VERSION.SDK_INT >= 33)
            getOnBackInvokedDispatcher().registerOnBackInvokedCallback(0, () -> {
                if (!content.handleBack()) super.onBackPressed();
            });
    }

    public static void applyInsets(View root) {
        if (Build.VERSION.SDK_INT < 30) return; // 较早版本由系统 adjustResize 调整内容区
        root.setOnApplyWindowInsetsListener((view, insets) -> {
            android.graphics.Insets bars = insets.getInsets(WindowInsets.Type.systemBars()
                | WindowInsets.Type.displayCutout() | WindowInsets.Type.ime());
            view.setPadding(bars.left, bars.top, bars.right, bars.bottom);
            return insets;
        });
        root.requestApplyInsets();
    }
    @Override public boolean onKeyUp(int code, KeyEvent event) {
        if (Build.VERSION.SDK_INT < 33 && code == KeyEvent.KEYCODE_BACK &&
                event.isTracking() && !event.isCanceled() && content.handleBack()) return true;
        return super.onKeyUp(code, event);
    }
}

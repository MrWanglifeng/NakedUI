package org.nakedui.embedded;

import android.app.Activity;
import android.os.Build;
import android.os.Bundle;
import android.view.KeyEvent;
import android.view.View;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.TextView;
import org.nakedui.NakedUIActivity;
import org.nakedui.NakedUIView;

public final class MainActivity extends Activity {
    private static final int MATCH = LinearLayout.LayoutParams.MATCH_PARENT;
    private static final int WRAP = LinearLayout.LayoutParams.WRAP_CONTENT;
    private LinearLayout layout;
    private NakedUIView palette, controls;
    private EditText nativeField;
    private String color;
    private boolean compact;

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        NakedUIView.loadLibrary("nakedui_demo");
        color = state == null ? "#358AD4" : state.getString("color", "#358AD4");
        compact = state != null && state.getBoolean("compact");
        layout = new LinearLayout(this);
        layout.setOrientation(LinearLayout.VERTICAL);
        layout.setBackgroundColor(0xffedf2f8);
        setContentView(layout);
        NakedUIActivity.applyInsets(layout);

        LinearLayout bar = new LinearLayout(this);
        layout.addView(bar, MATCH, WRAP);
        TextView title = new TextView(this);
        title.setText("  原生页面");
        title.setTextSize(18);
        bar.addView(title, new LinearLayout.LayoutParams(0, WRAP, 1));
        Button resize = new Button(this);
        resize.setId(R.id.resize_palette);
        resize.setText("调整高度");
        bar.addView(resize);
        Button toggle = new Button(this);
        toggle.setId(R.id.toggle_palette);
        bar.addView(toggle);

        LinearLayout inputRow = new LinearLayout(this);
        layout.addView(inputRow, MATCH, WRAP);
        nativeField = new EditText(this);
        nativeField.setId(R.id.native_color);
        nativeField.setHint("原生输入框 · #RRGGBB");
        nativeField.setSingleLine();
        nativeField.setText(color);
        inputRow.addView(nativeField, new LinearLayout.LayoutParams(0, WRAP, 1));
        Button apply = new Button(this);
        apply.setId(R.id.apply_color);
        apply.setText("应用颜色");
        inputRow.addView(apply);

        controls = new NakedUIView(this, "embedded", "controls");
        controls.setId(R.id.controls);
        layout.addView(controls, new LinearLayout.LayoutParams(MATCH, 0, 1));
        controls.setOnMessageListener(value -> changeColor(controls, value));
        if (state == null || state.getBoolean("showPalette", true)) addPalette();
        toggle.setText(palette == null ? "添加取色器" : "移除取色器");
        toggle.setOnClickListener(v -> {
            if (palette == null) addPalette();
            else {
                layout.removeView(palette);
                palette.close();
                palette = null;
            }
            toggle.setText(palette == null ? "添加取色器" : "移除取色器");
        });
        resize.setOnClickListener(v -> {
            compact = !compact;
            if (palette != null) palette.setLayoutParams(paletteLayout());
        });
        apply.setOnClickListener(v -> {
            String value = nativeField.getText().toString().trim();
            if (!value.matches("#[0-9A-Fa-f]{6}")) {
                nativeField.setError("请输入六位十六进制颜色，如 #358AD4");
                return;
            }
            changeColor(null, value);
        });
        if (Build.VERSION.SDK_INT >= 33)
            getOnBackInvokedDispatcher().registerOnBackInvokedCallback(0, () -> {
                if (!dismissActiveView()) super.onBackPressed();
            });
    }
    private LinearLayout.LayoutParams paletteLayout() {
        return new LinearLayout.LayoutParams(MATCH, 0, compact ? .65f : 1.25f);
    }
    private void addPalette() {
        palette = new NakedUIView(this, "embedded", "palette");
        palette.setId(R.id.palette);
        palette.setOnMessageListener(value -> changeColor(palette, value));
        layout.addView(palette, 1, paletteLayout());
        palette.send(color);
    }
    private void changeColor(NakedUIView source, String value) {
        if (!value.matches("#[0-9A-Fa-f]{6}") || value.equals(color)) return;
        color = value;
        if (source != null) nativeField.setText(color);
        if (palette != null && palette != source) palette.send(color);
        if (controls != source) controls.send(color);
    }
    @Override protected void onSaveInstanceState(Bundle out) {
        out.putString("color", color);
        out.putBoolean("compact", compact);
        out.putBoolean("showPalette", palette != null);
        super.onSaveInstanceState(out);
    }
    private boolean dismissActiveView() {
        View focused = getCurrentFocus();
        return focused instanceof NakedUIView && ((NakedUIView)focused).handleBack();
    }
    @Override public boolean onKeyUp(int code, KeyEvent event) {
        if (Build.VERSION.SDK_INT < 33 && code == KeyEvent.KEYCODE_BACK &&
                event.isTracking() && !event.isCanceled() && dismissActiveView()) return true;
        return super.onKeyUp(code, event);
    }
}

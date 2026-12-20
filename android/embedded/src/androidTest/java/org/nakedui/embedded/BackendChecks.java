package org.nakedui.embedded;

import android.app.Activity;
import android.app.Instrumentation;
import android.content.Intent;
import android.os.Bundle;
import android.os.SystemClock;
import android.view.MotionEvent;
import android.view.ViewGroup;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.widget.EditText;
import org.nakedui.NakedUIView;
import java.util.concurrent.Callable;
import java.util.concurrent.FutureTask;

/** Run on an unlocked test device. All checks use the same three views as the embedded example. */
public final class BackendChecks extends Instrumentation {
    private MainActivity activity;
    private <T> T ui(Callable<T> action) throws Exception {
        FutureTask<T> task = new FutureTask<>(action);
        runOnMainSync(task);
        return task.get();
    }
    private static void check(boolean condition, String reason) {
        if (!condition) throw new AssertionError(reason);
    }
    private NakedUIView page(int id) { return activity.findViewById(id); }
    private long[] painted(int id, long after) throws Exception {
        long end = SystemClock.uptimeMillis() + 20000;
        do {
            long[] s = ui(() -> page(id).renderStatistics());
            if (s[0] > after && s[3] > 0) return s;
            SystemClock.sleep(40);
        } while (SystemClock.uptimeMillis() < end);
        throw new AssertionError("Timed out waiting for a rasterized frame");
    }
    private void tap(NakedUIView view, int x, int y) {
        long now = SystemClock.uptimeMillis();
        for (int action : new int[]{MotionEvent.ACTION_DOWN, MotionEvent.ACTION_UP}) {
            MotionEvent event = MotionEvent.obtain(now, now + action*15L, action, x, y, 0);
            try { check(view.dispatchTouchEvent(event), "Touch rejected"); }
            finally { event.recycle(); }
        }
    }

    @Override public void onCreate(Bundle args) { super.onCreate(args); start(); }
    @Override public void onStart() {
        Bundle result = new Bundle();
        try {
            Intent launch = new Intent(getTargetContext(), MainActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            activity = (MainActivity)startActivitySync(launch);
            long[] palette = painted(R.id.palette, 0);
            long[] controls = painted(R.id.controls, 0);
            String metrics = "\npalette=" + java.util.Arrays.toString(palette) +
                    " controls=" + java.util.Arrays.toString(controls);
            ui(() -> {
                EditText field = activity.findViewById(R.id.native_color);
                field.setText("#AA11EE");
                activity.findViewById(R.id.apply_color).performClick();
                return null;
            });
            painted(R.id.palette, palette[0]);
            painted(R.id.controls, controls[0]);
            NakedUIView old = ui(() -> {
                NakedUIView first = page(R.id.palette);
                activity.findViewById(R.id.toggle_palette).performClick();
                check(page(R.id.palette) == null && first.renderStatistics()[0] == 0, "Removed view retained");
                return first;
            });
            waitForIdleSync();
            InputConnection stale = ui(() -> {
                NakedUIView v = page(R.id.controls);
                // Scan the real layout at a density-dependent interval. No fixed display resolution.
                int step = Math.max(1, Math.round(10 * v.getResources().getDisplayMetrics().density));
                for (int y=step; y<v.getHeight(); y+=step) {
                    tap(v, v.getWidth()/2, y);
                    if (!v.onCheckIsTextEditor()) continue;
                    InputConnection c = v.onCreateInputConnection(new EditorInfo());
                    check(c != null && c.setComposingText("zhong", 1), "Preedit failed");
                    check(c.commitText("中😀", 1), "Commit failed");
                    check("中😀".contentEquals(c.getTextBeforeCursor(3, 0)), "UTF-16 text mismatch");
                    check(c.deleteSurroundingTextInCodePoints(1,0), "Delete failed");
                    check("中".contentEquals(c.getTextBeforeCursor(3, 0)), "Code point split");
                    activity.findViewById(R.id.native_color).requestFocus();
                    return c;
                }
                throw new AssertionError("No visible text field. Use portrait orientation.");
            });
            ui(() -> {
                check(!stale.commitText("stale", 1), "Old connection accepted text");
                activity.findViewById(R.id.toggle_palette).performClick();
                check(page(R.id.palette) != old, "Closed view reused");
                return null;
            });
            painted(R.id.palette, 0);
            long before = ui(() -> {
                NakedUIView v = page(R.id.controls);
                long frame = v.renderStatistics()[0];
                ViewGroup parent = (ViewGroup)v.getParent();
                int index = parent.indexOfChild(v);
                ViewGroup.LayoutParams params = v.getLayoutParams();
                parent.removeView(v);
                parent.addView(v, index, params);
                return frame;
            });
            painted(R.id.controls, before);
            ui(() -> {
                for (int id : new int[]{R.id.palette, R.id.controls}) {
                    NakedUIView v = page(id);
                    ((ViewGroup)v.getParent()).removeView(v);
                    v.close();
                }
                activity.findViewById(R.id.toggle_palette).performClick();
                activity.findViewById(R.id.toggle_palette).performClick();
                return null;
            });
            painted(R.id.palette, 0);
            result.putString("stream", "PASS Android drawing, messages, editing, stale connection, reattach, last removal" + metrics);
            finish(Activity.RESULT_OK, result);
        } catch (Throwable error) {
            result.putString("stream", "FAIL " + android.util.Log.getStackTraceString(error));
            finish(Activity.RESULT_CANCELED, result);
        }
    }
}

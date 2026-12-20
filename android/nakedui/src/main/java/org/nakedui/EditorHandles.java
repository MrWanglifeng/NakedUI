package org.nakedui;

import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import android.view.ActionMode;
import android.view.Menu;
import android.view.MenuItem;
import android.view.MotionEvent;
import android.view.View;

/** Handle coordinates are derived from the editor's current line layout in device pixels. */
final class EditorHandles extends ActionMode.Callback2 {
    private final NakedUIView view;
    private final EditorBridge bridge;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final float radius;
    private ActionMode mode;
    private boolean visible, first;
    private int pointer = -1, fixed, x, y;
    private final Runnable hideCursor = this::end;
    private final Runnable scroll = new Runnable() {
        @Override public void run() {
            if (pointer < 0) return;
            bridge.dragTo(first, fixed, x, y);
            if (pointer >= 0) view.postOnAnimation(this);
        }
    };

    EditorHandles(NakedUIView view, EditorBridge bridge) {
        this.view = view;
        this.bridge = bridge;
        radius = 7 * view.getResources().getDisplayMetrics().density;
        paint.setColor(0xff196ac4);
    }
    void moved() {
        if (mode != null) {
            mode.invalidate();
            mode.invalidateContentRect();
        }
    }
    void cursor() {
        end();
        visible = true;
        view.postDelayed(hideCursor, 3500);
        view.invalidate();
    }
    void begin() {
        view.removeCallbacks(hideCursor);
        visible = true;
        if (mode == null) mode = view.startActionMode(this, ActionMode.TYPE_FLOATING);
        view.invalidate();
    }
    private void release() {
        if (pointer < 0) return;
        pointer = -1;
        view.removeCallbacks(scroll);
        if (view.getParent() != null) view.getParent().requestDisallowInterceptTouchEvent(false);
    }
    boolean end() {
        view.removeCallbacks(hideCursor);
        boolean wasVisible = visible;
        release();
        visible = false;
        if (mode != null) mode.finish();
        if (wasVisible) view.invalidate();
        return wasVisible;
    }
    void draw(Canvas canvas) {
        if (!visible) return;
        int[] s = bridge.positions(false);
        if (s == null) return;
        if (s[0] != s[1]) drawHandle(canvas, s, 2);
        drawHandle(canvas, s, 5);
    }
    private void drawHandle(Canvas canvas, int[] s, int i) {
        float top = s[i+1] + s[i+2];
        canvas.drawRect(s[i]-1, top, s[i]+1, top+radius, paint);
        canvas.drawCircle(s[i], top+radius, radius, paint);
    }
    private double distance(MotionEvent e, int[] s, int i) {
        return Math.hypot(e.getX()-s[i], e.getY()-s[i+1]-s[i+2]-radius);
    }
    boolean touch(MotionEvent e) {
        int action = e.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) {
            if (!visible) return false;
            int[] s = bridge.positions(false);
            if (s == null || (s[0] == s[1] && e.getY() < s[6] + s[7]) ||
                    Math.min(distance(e,s,2), distance(e,s,5)) > radius*3) {
                end();
                return false;
            }
            first = s[0] != s[1] && distance(e,s,2) < distance(e,s,5);
            view.removeCallbacks(hideCursor);
            fixed = s[0] == s[1] ? -1 : first ? s[1] : s[0];
            pointer = e.getPointerId(0);
            if (view.getParent() != null) view.getParent().requestDisallowInterceptTouchEvent(true);
            if (mode != null) mode.hide(-1);
            return true;
        }
        if (pointer < 0) return false;
        int i = e.findPointerIndex(pointer);
        if (action == MotionEvent.ACTION_CANCEL || action == MotionEvent.ACTION_UP || i < 0 ||
                (action == MotionEvent.ACTION_POINTER_UP && i == e.getActionIndex())) {
            release();
            if (action == MotionEvent.ACTION_CANCEL) end();
            else begin();
        } else if (action == MotionEvent.ACTION_MOVE) {
            x = Math.round(e.getX(i));
            y = Math.round(e.getY(i) - radius*2);
            view.removeCallbacks(scroll);
            scroll.run();
        }
        return true;
    }
    @Override public boolean onCreateActionMode(ActionMode m, Menu menu) {
        menu.add(0, android.R.id.selectAll, 0, android.R.string.selectAll);
        menu.add(0, android.R.id.copy, 1, android.R.string.copy);
        menu.add(0, android.R.id.cut, 2, android.R.string.cut);
        menu.add(0, android.R.id.paste, 3, android.R.string.paste);
        menu.add(0, android.R.id.undo, 4, "撤销");
        return onPrepareActionMode(m, menu);
    }
    @Override public boolean onPrepareActionMode(ActionMode m, Menu menu) {
        int[] s = bridge.positions(false);
        boolean selected = s != null && s[0] != s[1] && !bridge.secret();
        menu.findItem(android.R.id.copy).setVisible(selected);
        menu.findItem(android.R.id.cut).setVisible(selected && bridge.editable());
        menu.findItem(android.R.id.paste).setVisible(bridge.editable());
        menu.findItem(android.R.id.undo).setVisible(bridge.editable());
        return true;
    }
    @Override public boolean onActionItemClicked(ActionMode m, MenuItem item) {
        if (!bridge.action(item.getItemId())) return false;
        if (item.getItemId() != android.R.id.selectAll) end();
        view.syncEditor();
        view.invalidate();
        return true;
    }
    @Override public void onGetContentRect(ActionMode m, View v, Rect r) {
        int[] s = bridge.positions(false);
        if (s == null) { r.setEmpty(); return; }
        r.set(Math.min(s[2],s[5]), Math.min(s[3],s[6]), Math.max(s[2],s[5])+1,
              Math.max(s[3]+s[4],s[6]+s[7]));
    }
    @Override public void onDestroyActionMode(ActionMode m) {
        if (mode == m) {
            mode = null;
            release();
            visible = false;
            view.invalidate();
        }
    }
}

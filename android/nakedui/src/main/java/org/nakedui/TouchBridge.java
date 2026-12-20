package org.nakedui;

import android.view.MotionEvent;
import android.view.VelocityTracker;
import android.view.View;
import android.view.ViewConfiguration;
import android.widget.OverScroller;

/** MotionEvent indices are transient. Only pointer IDs are passed to the window. */
final class TouchBridge {
    // Keep in sync with TouchAction and TouchResponse.
    private static final int DOWN = 0, MOVE = 1, UP = 2, HOLD = 3, CANCEL = 4;
    private static final int HANDLED = 1, SCROLL = 2, TAP = 3, EDITOR = 4;
    private final NakedUIView view;
    private final OverScroller fling;
    private final ViewConfiguration config;
    private final int slop;
    private final int[] consumed = new int[2], offset = new int[2];
    private final Runnable longPress = this::hold;
    private VelocityTracker velocity;
    private int primary = -1, startX, startY, lastX, lastY, flingX, flingY;
    private long tapTime;
    private int tapX, tapY;
    private boolean scrolling, multiple, click;
    boolean clicked() { return click; }

    TouchBridge(NakedUIView view) {
        this.view = view;
        config = ViewConfiguration.get(view.getContext());
        slop = config.getScaledTouchSlop();
        fling = new OverScroller(view.getContext());
    }
    private void capture(boolean on) {
        if (view.getParent() != null) view.getParent().requestDisallowInterceptTouchEvent(on);
    }
    private void hold() {
        if (primary < 0 || multiple || scrolling) return;
        int result = point(view.nativeHandle(), HOLD, primary, startX, startY, slop, false);
        if (result == EDITOR) view.onLongPress(startX, startY);
    }
    private boolean isDouble(MotionEvent e, int x, int y) {
        return tapTime > 0 && e.getEventTime() - tapTime <= ViewConfiguration.getDoubleTapTimeout() &&
                Math.hypot(x-tapX, y-tapY) <= config.getScaledDoubleTapSlop();
    }
    boolean onTouch(MotionEvent e) {
        click = false;
        int action = e.getActionMasked(), index = e.getActionIndex();
        long id = view.nativeHandle();
        if (action == MotionEvent.ACTION_CANCEL) { cancel(); return true; }
        if (action == MotionEvent.ACTION_DOWN) {
            primary = e.getPointerId(0);
            startX = lastX = Math.round(e.getX());
            startY = lastY = Math.round(e.getY());
            velocity = VelocityTracker.obtain();
            view.postDelayed(longPress, ViewConfiguration.getLongPressTimeout());
            if (view.startNestedScroll(View.SCROLL_AXIS_HORIZONTAL | View.SCROLL_AXIS_VERTICAL)) capture(true);
        }
        if (velocity == null) return false;
        velocity.addMovement(e);
        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN) {
            if (action == MotionEvent.ACTION_POINTER_DOWN) {
                multiple = true;
                view.removeCallbacks(longPress);
                capture(true);
            }
            int result = point(id, DOWN, e.getPointerId(index), Math.round(e.getX(index)),
                    Math.round(e.getY(index)), slop, false);
            if (result == HANDLED) capture(true);
        } else if (action == MotionEvent.ACTION_MOVE) {
            for (int i = 0; i < e.getPointerCount(); ++i) {
                int pid = e.getPointerId(i), x = Math.round(e.getX(i)), y = Math.round(e.getY(i));
                int result = point(id, MOVE, pid, x, y, slop, false);
                if (pid != primary) continue;
                if (Math.hypot(x-startX, y-startY) > slop) view.removeCallbacks(longPress);
                if (result == HANDLED) capture(true);
                if (result == SCROLL) {
                    scrolling = true;
                    capture(true);
                    move(lastX-x, lastY-y);
                    lastX = x-offset[0];
                    lastY = y-offset[1];
                }
            }
        } else if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_POINTER_UP) {
            view.removeCallbacks(longPress);
            int pid = e.getPointerId(index), x = Math.round(e.getX(index)), y = Math.round(e.getY(index));
            boolean twice = !multiple && isDouble(e, x, y);
            int result = point(id, UP, pid, x, y, slop, twice);
            view.syncEditor();
            if (result == EDITOR || result == TAP) {
                tapTime = twice ? 0 : e.getEventTime();
                tapX = x;
                tapY = y;
                if (result == EDITOR) view.showEditor();
                else click = true;
            } else tapTime = 0;
            if (action == MotionEvent.ACTION_UP) {
                if (scrolling && !multiple) startFling();
                finishPointers();
                if (fling.isFinished()) view.stopNestedScroll();
            }
        }
        view.requestFrame();
        return true;
    }

    private boolean move(int dx, int dy) {
        offset[0] = offset[1] = consumed[0] = consumed[1] = 0;
        boolean pre = view.dispatchNestedPreScroll(dx, dy, consumed, offset);
        int ox = offset[0], oy = offset[1];
        dx -= consumed[0];
        dy -= consumed[1];
        consumed[0] = consumed[1] = offset[0] = offset[1] = 0;
        scroll(view.nativeHandle(), dx, dy, consumed);
        boolean post = view.dispatchNestedScroll(consumed[0], consumed[1],
                dx-consumed[0], dy-consumed[1], offset);
        offset[0] += ox;
        offset[1] += oy;
        return pre || post || consumed[0] != 0 || consumed[1] != 0;
    }
    private void startFling() {
        velocity.computeCurrentVelocity(1000, config.getScaledMaximumFlingVelocity());
        int vx = (int)-velocity.getXVelocity(primary), vy = (int)-velocity.getYVelocity(primary);
        if (Math.hypot(vx, vy) < config.getScaledMinimumFlingVelocity() ||
                view.dispatchNestedPreFling(vx, vy)) return;
        view.dispatchNestedFling(vx, vy, true);
        flingX = flingY = 0;
        fling.fling(0, 0, vx, vy, Integer.MIN_VALUE, Integer.MAX_VALUE, Integer.MIN_VALUE, Integer.MAX_VALUE);
        view.requestFrame();
    }
    boolean tick() {
        if (fling.isFinished()) return false;
        if (fling.computeScrollOffset()) {
            int x = fling.getCurrX(), y = fling.getCurrY();
            if ((x != flingX || y != flingY) && !move(x-flingX, y-flingY)) fling.forceFinished(true);
            flingX = x;
            flingY = y;
        }
        if (fling.isFinished()) view.stopNestedScroll();
        return !fling.isFinished();
    }
    private void finishPointers() {
        view.removeCallbacks(longPress);
        if (velocity != null) { velocity.recycle(); velocity = null; }
        primary = -1;
        multiple = scrolling = false;
        capture(false);
    }
    void cancel() {
        fling.forceFinished(true);
        finishPointers();
        view.stopNestedScroll();
        if (view.nativeHandle() != 0) point(view.nativeHandle(), CANCEL, -1, 0, 0, 0, false);
    }
    private static native int point(long id, int action, int pointer, int x, int y, int slop, boolean twice);
    private static native void scroll(long id, int x, int y, int[] consumed);
}

#include "touch_state.h"
#include "nakedui/core/touch_target.h"
#include "nakedui/widgets/colorpicker.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/plaintextedit.h"
#include "nakedui/widgets/scrollview.h"
#include "nakedui/widgets/slider.h"

#include <algorithm>
#include <cmath>

namespace nui {
namespace {
// 只有明确支持连续拖动的控件才提前接收按下。多个控件不能共用鼠标抓取。
void drag(Widget& w, MouseAction action, Point p, bool cancel = false) {
    const Rect r = w.windowRect();
    Point local{p.x - r.x, p.y - r.y};
    MouseEvent e(action, local, w.mapToGlobal(local), MouseButton::Left,
                 cancel || action == MouseRelease ? NoButton : LeftButton, 0, NoModifier);
    if (action == MousePress) w.mousePressEvent(e);
    else if (action == MouseMove) w.mouseMoveEvent(e);
    else w.mouseReleaseEvent(e);
}
}

bool Window::touchActive() const { return touch_ && !touch_->contacts.empty(); }

void Window::frameTouchCancel() {
    if (!touch_) return;
    auto state = std::move(touch_);
    for (auto& [id, c] : state->contacts) {
        if (!c.guard.alive()) continue;
        if (c.mode == TouchState::Mode::Drag) {
            if (auto* slider = dynamic_cast<Slider*>(c.target)) slider->cancelDrag();
            else drag(*c.target, MouseMove, c.last, true); // 取色器只释放抓取，不提交
        } else if (auto* custom = dynamic_cast<TouchTarget*>(c.target)) {
            custom->touchPointEvent({TouchAction::Cancel, id, c.last});
            if (c.guard.alive()) custom->touchGestureEvent({TouchGestureKind::Cancel, id, c.last, true});
        }
    }
}

TouchResponse Window::frameTouch(const TouchEvent& e) {
    using Mode = TouchState::Mode;
    using Response = TouchResponse;
    const Point pos = e.position;
    if (e.action == TouchAction::Cancel) {
        frameTouchCancel();
        return Response::Handled;
    }
    if (!touch_) touch_ = std::make_unique<TouchState>();
    auto& contacts = touch_->contacts;
    if (e.action == TouchAction::Down) {
        if (contacts.count(e.id)) return Response::Ignored;
        Widget* hit = overlayAt(pos);
        if (!hit && !topOverlay()) hit = childAt(pos);
        if (!hit) hit = this;
        for (auto* w = hit; w; w = w->parent()) {
            if (dynamic_cast<TouchTarget*>(w)) { hit = w; break; }
        }
        auto& c = contacts.emplace(e.id, TouchState::Contact{hit, hit->guard(), pos, pos}).first->second;
        auto* custom = dynamic_cast<TouchTarget*>(hit);
        if (custom) c.mode = Mode::Custom;
        for (auto& [id, other] : contacts) {
            if (id == e.id) continue;
            other.multiple = c.multiple = true;
            if (other.target != hit || !other.guard.alive()) continue;
            if (!custom) c.mode = Mode::Suppressed;
            else if (other.partner < 0 && c.partner < 0) {
                c.partner = id;
                other.partner = e.id;
                other.start = other.last;
            }
        }
        if (custom) custom->touchPointEvent(e);
        return custom ? Response::Handled : Response::Pending;
    }
    auto it = contacts.find(e.id);
    if (it == contacts.end()) return Response::Ignored;
    auto& c = it->second;
    const auto previous = c.last;
    c.last = pos;
    const bool up = e.action == TouchAction::Up;
    const bool hold = e.action == TouchAction::LongPress;
    const int dx = pos.x - c.start.x, dy = pos.y - c.start.y;
    if (!hold && std::hypot(dx, dy) > std::max(0, e.slop)) c.moved = true;
    auto* target = c.target;
    if (!c.guard.alive() || target->window() != this || !target->isEnabled() || !target->isVisible()) {
        if (up) contacts.erase(it);
        return Response::Ignored;
    }
    if (c.mode == Mode::Custom) {
        auto* custom = dynamic_cast<TouchTarget*>(target);
        auto kind = hold ? TouchGestureKind::LongPress : e.doubleTap ? TouchGestureKind::DoubleTap : TouchGestureKind::Tap;
        TouchGestureResult g{kind, e.id, pos, up};
        c.held |= hold;
        const bool tapped = up && !c.multiple && !c.moved && !c.held;
        bool send = hold || tapped;
        if (auto paired = contacts.find(c.partner); paired != contacts.end()) {
            auto& p = paired->second;
            g = pinchGesture(e.id, c.start, p.start, pos, p.last);
            g.ended = up;
            send = true;
            if (up) {
                p.partner = -1;
                p.start = p.last;
                p.moved = true;
            }
        } else if (c.moved && !hold) {
            g.kind = TouchGestureKind::Scroll;
            g.scrollX = float(pos.x - previous.x);
            g.scrollY = float(pos.y - previous.y);
            send = true;
        }
        Guard guard = c.guard;
        if (up) contacts.erase(it);
        custom->touchPointEvent(e);
        if (guard.alive() && send) custom->touchGestureEvent(g);
        return tapped ? Response::Tap : Response::Handled;
    }

    if (c.mode == Mode::Pending && c.moved && !up) {
        const bool horizontal = std::abs(dx) > std::abs(dy);
        bool handlesDrag = dynamic_cast<Slider*>(target) && horizontal;
        if (auto* picker = dynamic_cast<ColorPickerPanel*>(target)) {
            const Rect r = picker->windowRect();
            const Point local{c.start.x-r.x, c.start.y-r.y};
            handlesDrag = picker->svRect().contains(local) || (horizontal &&
                (picker->hueRect().contains(local) ||
                 (picker->alphaVisible() && picker->alphaRect().contains(local))));
        }
        if (handlesDrag) {
            c.mode = Mode::Drag;
            Guard live = c.guard;
            drag(*target, MousePress, c.start);
            if (!live.alive() || !touch_ || !touch_->contacts.contains(e.id)) return Response::Ignored;
        } else if (!c.multiple) {
            c.mode = Mode::Scroll;
            touch_->scroller = target;
            touch_->scrollGuard = c.guard;
        } else c.mode = Mode::Suppressed;
    }
    auto mode = c.mode;
    const bool tap = mode == Mode::Pending && !c.moved && !c.multiple;
    const Point start = c.start;
    if (hold && tap && (dynamic_cast<LineEdit*>(target) || dynamic_cast<PlainTextEdit*>(target)))
        c.mode = Mode::Suppressed;
    if (up) contacts.erase(it);
    if (mode == Mode::Drag) {
        drag(*target, up ? MouseRelease : MouseMove, pos);
        return Response::Handled;
    }
    if (mode == Mode::Scroll) return Response::Scroll;
    if (!tap || (!up && !hold)) return mode == Mode::Pending ? Response::Pending : Response::Ignored;
    const bool editor = dynamic_cast<LineEdit*>(target) || dynamic_cast<PlainTextEdit*>(target);
    if (hold && !editor) return Response::Ignored;
    // 避免按下后控件树发生变化，抬起却点中同一位置新出现的控件。
    Widget* hit = overlayAt(start);
    if (!hit && !topOverlay()) hit = childAt(start);
    if ((hit ? hit : this) != target) return Response::Ignored;
    framePointer(e.doubleTap ? PointerAction::DoubleClick : PointerAction::Press, start,
                 MouseButton::Left, LeftButton, 0, NoModifier);
    framePointer(PointerAction::Release, start, MouseButton::Left, NoButton, 0, NoModifier);
    return editor ? Response::Editor : Response::Tap;
}

Point Window::frameTouchScroll(Point delta) {
    Point used{};
    if (!touch_ || !touch_->scrollGuard.alive()) return used;
    auto* target = touch_->scroller;
    if (target->window() != this) return used;
    for (Widget* w = target; w && (delta.x != used.x || delta.y != used.y); w = w->parent()) {
        Guard live = w->guard();
        if (auto* s = dynamic_cast<ScrollView*>(w)) {
            const int x = s->scrollX(), y = s->scrollY();
            s->scrollBy(delta.x-used.x, delta.y-used.y);
            if (!live.alive()) break;
            used.x += s->scrollX()-x;
            used.y += s->scrollY()-y;
        } else if (auto* p = dynamic_cast<PlainTextEdit*>(w)) {
            const int x = p->scrollOffsetX(), y = p->scrollOffsetY();
            p->setScrollOffset(x+delta.x-used.x, y+delta.y-used.y);
            if (!live.alive()) break;
            used.x += p->scrollOffsetX()-x;
            used.y += p->scrollOffsetY()-y;
        }
    }
    return used;
}
} // namespace nui

#include "nakedui/widgets/timefield.h"
#include "nakedui/core/language.h"
#include "nakedui/graphics/canvas.h"
#include "nakedui/theme/theme.h"
#include "motion_util.h"
#include <algorithm>
#include <cstdio>

namespace nui {
namespace {
constexpr int kGapDp = 18;   // 两列之间的空隙（要能塞下一个冒号）
constexpr int kWheelDp = 40; // 单列宽
} // namespace

TimeWheel::TimeWheel(int count, Widget* parent) : Widget(parent) { count_ = std::max(1, count); }

void TimeWheel::setCount(int count) {
    const int next = std::max(1, count);
    if (next == count_) return;
    count_ = next;
    const int clamped = ((value_ % count_) + count_) % count_;
    if (clamped != value_) {
        value_ = clamped;
        changed.emit(value_);
    }
    update();
}

Size TimeWheel::minimumSizeHint() const { return {dp(24), dp(48)}; }

void TimeWheel::setEnabled(bool on) {
    if (isEnabled() == on) return;
    Widget::setEnabled(on);
    if (!on) {
        anim::stopTransition(this, &shift_);
        shift_ = 0.f;
    }
    update();
}

void TimeWheel::setValue(int value) {
    const int next = ((value % count_) + count_) % count_;
    if (next == value_) return;
    const int dir = next > value_ ? 1 : -1;
    value_ = next;
    anim::stopTransition(this, &shift_);
    shift_ = static_cast<float>(dir);
    anim::transition(this, shift_, 0.f, theme().motionFastMs, ease::outCubic());
    changed.emit(value_);
    update();
}

int TimeWheel::rowHeight() const { return std::max(dp(16), height() / 3); }

int TimeWheel::rowTop() const { return (height() - rowHeight()) / 2; }

int TimeWheel::rowAt(Point p) const {
    const int top = rowTop();
    if (p.y < top) return -1;
    if (p.y >= top + rowHeight()) return 1;
    return 0;
}

bool TimeWheel::mousePressEvent(MouseEvent& e) {
    if (e.button() != MouseButton::Left) return false;
    if (!isEnabled()) return false;
    setFocus();
    e.accept();
    if (const int dir = rowAt(e.pos())) step(dir);
    return true;
}

bool TimeWheel::wheelEvent(MouseEvent& e) {
    const int delta = e.wheelDelta();
    if (!delta || !isEnabled()) return false;
    e.accept();
    step(delta > 0 ? -1 : 1);
    return true;
}

bool TimeWheel::keyPressEvent(KeyEvent& e) {
    if (!isEnabled()) return false;
    switch (e.key()) {
    case Key_Up: step(-1); e.accept(); return true;
    case Key_Down: step(1); e.accept(); return true;
    case Key_PageUp: step(-5); e.accept(); return true;
    case Key_PageDown: step(5); e.accept(); return true;
    default: return false;
    }
}

void TimeWheel::focusInEvent() {
    Widget::focusInEvent();
    // 键盘上下键要能看到焦点落在哪一列，这里只做一道很淡的强调色描边，
    // 光晕仍然走全库统一的 focusGlow，不自绘。
    anim::transition(this, focus_, 1.f, theme().motionFastMs, ease::outCubic());
    update();
}

void TimeWheel::focusOutEvent() {
    Widget::focusOutEvent();
    anim::transition(this, focus_, 0.f, theme().motionFastMs, ease::outCubic());
    update();
}

void TimeWheel::paint(Canvas& c) {
    const auto& t = theme();
    const int rowH = rowHeight();
    const int top = rowTop();
    const bool on = isEnabled();
    c.setFont(FontSpec{t.fontFamily, t.fontNormal, false, false});
    const Color centerInk = on ? t.textPrimary : t.textDisabled;
    const Color otherInk = on ? t.textSecondary : t.textDisabled;
    for (int i = -1; i <= 1; ++i) {
        const int shown = ((value_ + i) % count_ + count_) % count_;
        const int y = top + static_cast<int>(std::lround((i + shift_) * rowH));
        char buf[8];
        std::snprintf(buf, sizeof buf, "%02d", shown);
        const bool center = i == 0;
        if (center) {
            const int radius = std::min(t.radius, rowH / 2);
            c.fillRoundRect(Rect(dp(1), y + dp(2), std::max(0, width() - dp(2)), rowH - dp(4)), radius,
                            t.controlHover.withAlpha(150));
        }
        const Color base = center ? centerInk : otherInk;
        const auto color = center ? base : base.withAlpha(static_cast<int>(base.a * 0.5f));
        c.drawText(Rect(0, y, width(), rowH), buf, color, AlignHCenter | AlignVCenter);
    }
    if (focus_ > 0.001f && on)
        c.strokeRoundRect(Rect(dp(1), dp(1), std::max(0, width() - dp(2)), std::max(0, height() - dp(2))),
                          std::min(t.radius, height() / 2), t.accent.withAlpha(static_cast<int>(120 * focus_)),
                          std::max(1, dp(1)));
}

TimeField::TimeField(Widget* parent) : Widget(parent) {
    wheels_[0] = new TimeWheel(24, this);
    wheels_[1] = new TimeWheel(60, this);
    wheels_[2] = new TimeWheel(60, this);
    for (TimeWheel* wheel : wheels_) wheel->changed.connect([this](int) { emitChanged(); });
    layoutWheels();
}

Time TimeField::time() const {
    Time value;
    value.hour = wheels_[0]->value();
    value.minute = wheels_[1]->value();
    value.second = wheels_[2]->value();
    return value;
}

void TimeField::setTime(const Time& value) {
    // 非法时间不动控件，免得出现"面板显示 25 点"这种状态
    if (!value.isValid()) return;
    wheels_[0]->setValue(value.hour);
    wheels_[1]->setValue(value.minute);
    wheels_[2]->setValue(value.second);
    update();
}

void TimeField::emitChanged() {
    update();
    changed.emit(time());
}

Size TimeField::sizeHint() const {
    return {dp(kWheelDp) * 3 + dp(kGapDp) * 2, dp(88)};
}

Size TimeField::minimumSizeHint() const {
    return {dp(96), dp(48)};
}

void TimeField::setGeometry(const Rect& r) {
    Widget::setGeometry(r);
    layoutWheels();
}

void TimeField::resizeEvent(const Size&) { layoutWheels(); }

void TimeField::setEnabled(bool on) {
    if (isEnabled() == on) return;
    Widget::setEnabled(on);
    update();
}

void TimeField::layoutWheels() {
    const int gap = dp(kGapDp);
    const int total = std::max(0, width() - gap * 2);
    const int wheelW = total / 3;
    for (int i = 0; i < 3; ++i) {
        const int x = i * (wheelW + gap);
        wheels_[i]->setGeometry(Rect(x, 0, wheelW, height()));
    }
}

void TimeField::paint(Canvas& c) {
    const auto& t = theme();
    const int gap = dp(kGapDp);
    const int total = std::max(0, width() - gap * 2);
    const int wheelW = total / 3;
    const int cy = height() / 2;
    // 两个冒号分别落在两段空隙的正中，用列的几何算出来，不靠猜
    c.setFont(FontSpec{t.fontFamily, t.fontNormal, true, false});
    for (int k = 1; k <= 2; ++k) {
        const int cx = k * wheelW + (k - 1) * gap + gap / 2;
        c.drawText(Rect(cx - dp(6), cy - dp(10), dp(12), dp(20)), ":", t.textSecondary, AlignHCenter | AlignVCenter);
    }
}
} // namespace nui

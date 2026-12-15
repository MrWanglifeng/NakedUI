#include "nakedui/widgets/switch.h"
#include "nakedui/core/visual.h"

#include "nakedui/anim/anim.h"

#include <algorithm>

namespace nui {

Switch::Switch(const std::string& text, Widget* parent) : Widget(parent), text_(text) {
    setCursor(CursorShape::Hand);
}

void Switch::setText(const std::string& text) {
    if (text_ == text) return;
    text_ = text;
    updateGeometry();
    update();
}

void Switch::setChecked(bool on) {
    if (checked_ == on) return;
    checked_ = on;
    // 程序设置直接落位：回填数据时不该有一串滑块在滑。
    // 先摘掉在飞的 tween，否则它下一帧会把 knob01_ 又写回旧目标。
    anim::cancelFor(this);
    knob01_ = on ? 1.f : 0.f;
    update();
}

void Switch::toggle() {
    if (!isEnabled()) return;
    // 顺序照 QAbstractButton：先 clicked（此时状态已落定），再 toggled。
    // 之前只有 toggled，应用侧连 clicked 就会"点了没反应"。
    checked_ = !checked_;
    animateKnobTo(checked_ ? 1.f : 0.f);
    update();
    clicked.emit();
    toggled.emit(checked_);
}

void Switch::setFontSize(int pointSize) {
    fontSize_ = pointSize;
    updateGeometry();
    update();
}

void Switch::setStyle(const SwitchStyle& s) {
    style_ = s;
    hasStyle_ = true;
    styleDirty_ = false;
    updateGeometry();
    update();
}

void Switch::clearStyle() {
    if (!hasStyle_) return;
    hasStyle_ = false;
    styleDirty_ = true;
    updateGeometry();
    update();
}

void Switch::notifyStyleChanged() {
    styleDirty_ = true;
    Widget::notifyStyleChanged();
}

const SwitchStyle& Switch::style() const {
    ensureStyle();
    return style_;
}

void Switch::ensureStyle() const {
    if (!styleDirty_) return;
    styleDirty_ = false;
    if (!hasStyle_) style_ = resolveSwitch(theme());
}

void Switch::animateHoverTo(float target) {
    if (hover01_ == target) return;
    anim::tween(&hover01_, hover01_, target, style().hover.ms, style().hover.ease)->attach(this)->start();
}

void Switch::animateKnobTo(float target) {
    if (knob01_ == target) return;
    anim::tween(&knob01_, knob01_, target, style().knobMove.ms, style().knobMove.ease)->attach(this)->start();
}

// ------------------------------------------------------------------ 几何

Rect Switch::trackRect() const {
    const SwitchStyle& s = style();
    const Rect r = rect();
    // 轨道首选项是样式里那对逻辑尺寸（默认 32×18），但**不能超过控件自己的矩形**：
    // 调用方把它塞进一条 20 高的标题栏行、或显式 setFixedSize(26,15) 时，
    // 轨道再按 32×18 画就会被控件边界裁掉半个 —— 看起来就是"开关显示不全"。
    // 这里按控件可用空间夹一次，纵向居中，小号开关因此也能正确成形。
    const int tw = std::min(dp(std::max(1, s.trackWidth)), std::max(0, r.w));
    const int th = std::min(dp(std::max(1, s.trackHeight)), std::max(0, r.h));
    return Rect(r.x, r.y + (r.h - th) / 2, tw, th);
}

Rect Switch::labelRect() const {
    const SwitchStyle& s = style();
    const Rect r = rect();
    const Rect tr = trackRect();
    const int x = tr.right() + dp(std::max(0, s.gap));
    return Rect(x, r.y, std::max(0, r.right() - x), r.h);
}

Size Switch::sizeHint() const {
    const SwitchStyle& s = style();
    const int tw = dp(std::max(1, s.trackWidth));
    const int th = dp(std::max(1, s.trackHeight));
    int w = tw;
    int h = std::max(th, dp(theme().controlHeightSmall));
    if (!text_.empty()) {
        FontSpec f;
        f.family = theme().fontFamily;
        f.pointSize = fontSize_ > 0 ? fontSize_ : s.fontPt;
        const Size m = measureTextStandalone(text_, f, scaleFactor());
        w += dp(std::max(0, s.gap)) + m.w;
        h = std::max(h, m.h);
    }
    return Size(w, h);
}

Size Switch::minimumSizeHint() const {
    const SwitchStyle& s = style();
    return Size(dp(std::max(1, s.trackWidth)), dp(std::max(1, s.trackHeight)));
}

// ------------------------------------------------------------------ 绘制

void Switch::paint(Canvas& c) {
    const SwitchStyle& s = style();
    const Rect tr = trackRect();
    if (tr.isEmpty()) return;

    VisualState st;
    st.enabled = isEnabled();
    st.hovered = hover01_ > 0.001f;
    st.hover01 = hover01_;
    st.pressed = pressed_;
    st.focused = hasFocus() && focusVisible();

    paintSwitchVisual(c, tr, theme(), s, st, knob01_, text_, labelRect(), fontSize_);
}

// ------------------------------------------------------------------ 事件

bool Switch::mousePressEvent(MouseEvent& e) {
    if (!isEnabled()) return false;
    if (e.button() != MouseButton::Left) return false;
    if (!rect().contains(e.pos())) return false;
    pressed_ = true;
    update();
    e.accept();
    return true;
}

bool Switch::mouseReleaseEvent(MouseEvent& e) {
    if (!pressed_) return false;
    pressed_ = false;
    update();
    if (isEnabled() && rect().contains(e.pos())) toggle();
    e.accept();
    return true;
}

bool Switch::mouseMoveEvent(MouseEvent& e) {
    if (!pressed_) return false;
    const bool inside = rect().contains(e.pos());
    if (inside != hovered_) {
        hovered_ = inside;
        animateHoverTo(inside ? 1.f : 0.f);
        update();
    }
    e.accept();
    return true;
}

bool Switch::keyPressEvent(KeyEvent& e) {
    if (!isEnabled()) return false;
    if (e.key() == Key_Space) {
        toggle();
        e.accept();
        return true;
    }
    return false;
}

void Switch::enterEvent() {
    hovered_ = true;
    animateHoverTo(1.f);
    update();
}

void Switch::leaveEvent() {
    hovered_ = false;
    animateHoverTo(0.f);
    update();
}

}  // namespace nui
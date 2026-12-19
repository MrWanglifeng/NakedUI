#include "nakedui/widgets/switch.h"
#include "nakedui/core/visual.h"

#include "nakedui/anim/anim.h"
#include "nakedui/core/window.h"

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
    const float target = on ? 1.f : 0.f;
    if (knob01_ == target) {
        update();
        return;
    }
    // 程序入口也走默认动画（窗口已显示时才播；构造/回填尚未上屏时直接落位）。
    anim::stopTransition(this, &knob01_);
    if (window() && window()->isShown() && isVisible() && motionEnabled()) {
        animateKnobTo(target);
    } else {
        knob01_ = target;
    }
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

void Switch::animatePressTo(float target) {
    if (press01_ == target) return;
    anim::tween(&press01_, press01_, target, style().press.ms, style().press.ease)->attach(this)->start();
}

bool Switch::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled()) return false;
    const float strength = std::max(hover01_ * 0.45f, press01_ * 0.85f);
    if (strength <= 0.001f) return false;
    const SwitchStyle& s = style();
    const Color glow = s.focusRing.a > 0 ? s.focusRing : theme().focusRing;
    if (glow.a <= 0) return false;
    const Rect tr = trackRect();
    if (tr.isEmpty()) return false;

    // 与 paintSwitchVisual 同一套滑块几何：光晕跟的是滑块而不是整条轨道。
    const int inset = dp(std::max(0, s.knobInset));
    const int d = std::max(2, tr.h - inset * 2);
    const float on = std::min(1.f, std::max(0.f, knob01_));
    const int xOff = static_cast<int>((tr.w - inset * 2 - d) * on + 0.5f);
    const Rect knob(tr.x + inset + xOff, tr.y + inset, d, d);
    out.rect = knob;
    out.radius = std::max(1, static_cast<int>(std::lround(static_cast<float>(d) * 0.5f / std::max(0.01f, scaleFactor()))));
    out.color = glow;
    out.strength = std::min(strength, 0.95f);
    return true;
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
    const bool en = isEnabled();
    st.enabled = en;
    st.hovered = en && hover01_ > 0.001f;
    st.hover01 = en ? hover01_ : 0.f;
    st.pressed = pressed_ && en;
    st.focused = hasFocus() && focusVisible() && en;

    paintSwitchVisual(c, tr, theme(), s, st, knob01_, text_, labelRect(), fontSize_);
}

// ------------------------------------------------------------------ 事件

bool Switch::mousePressEvent(MouseEvent& e) {
    if (!isEnabled()) return false;
    if (e.button() != MouseButton::Left) return false;
    if (!rect().contains(e.pos())) return false;
    pressed_ = true;
    animatePressTo(1.f);
    update();
    e.accept();
    return true;
}

bool Switch::mouseReleaseEvent(MouseEvent& e) {
    if (!pressed_) return false;
    pressed_ = false;
    animatePressTo(0.f);
    update();
    if (isEnabled() && rect().contains(e.pos())) toggle();
    e.accept();
    return true;
}

bool Switch::mouseMoveEvent(MouseEvent& e) {
    if (!isEnabled() || !pressed_) return false;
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
    hovered_ = isEnabled();
    if (!hovered_) return;
    animateHoverTo(1.f);
    update();
}

void Switch::leaveEvent() {
    hovered_ = false;
    animateHoverTo(0.f);
    update();
}

}  // namespace nui
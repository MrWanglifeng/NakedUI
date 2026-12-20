#include "nakedui/widgets/slider.h"
#include "nakedui/core/visual.h"
#include "nakedui/anim/anim.h"

#include <algorithm>
#include <cmath>

namespace nui {

namespace {
int dpOf(const Widget& w, int v) {
    const float s = w.scaleFactor();
    return static_cast<int>(std::lround(static_cast<float>(v) * s));
}
} // namespace

Slider::Slider(Widget* parent) : Widget(parent) {
    setCursor(CursorShape::Hand);
    accent_ = theme().accent;
}

void Slider::setRange(int minimum, int maximum) {
    if (maximum < minimum) std::swap(minimum, maximum);
    min_ = minimum;
    max_ = maximum;
    setValueInternal(value_, false);
    update();
}

void Slider::setValue(int value) { setValueInternal(value, true); }

void Slider::setAccentColor(const Color& c) {
    accent_ = c;
    hasAccent_ = true;
    update();
}

void Slider::setValueInternal(int v, bool emitSignal) {
    v = std::clamp(v, min_, max_);
    if (v == value_) {
        value_ = v;
        return;
    }
    value_ = v;
    update();
    if (emitSignal) valueChanged.emit(value_);
}

Size Slider::sizeHint() const {
    return Size(dpOf(*this, 200), dpOf(*this, 28));
}

Size Slider::minimumSizeHint() const {
    return Size(dpOf(*this, 80), dpOf(*this, 28));
}

int Slider::knobRadius() const { return dpOf(*this, style().knobRadius); }
int Slider::trackLeft() const { return knobRadius() + dpOf(*this, 2); }
int Slider::trackWidth() const {
    const int w = width() - (trackLeft() * 2);
    return std::max(1, w);
}

int Slider::valueToX(int v) const {
    if (max_ <= min_) return trackLeft();
    const double t = static_cast<double>(v - min_) / static_cast<double>(max_ - min_);
    return trackLeft() + static_cast<int>(std::lround(t * trackWidth()));
}

int Slider::xToValue(int x) const {
    if (max_ <= min_) return min_;
    const double t = static_cast<double>(x - trackLeft()) / static_cast<double>(trackWidth());
    return min_ + static_cast<int>(std::lround(t * (max_ - min_)));
}

void Slider::setStyle(const SliderStyle& s) {
    style_ = s;
    hasStyle_ = true;
    styleDirty_ = false;
    update();
}

void Slider::notifyStyleChanged() {
    styleDirty_ = true;
    Widget::notifyStyleChanged();
}

const SliderStyle& Slider::style() const {
    if (styleDirty_) {
        styleDirty_ = false;
        if (!hasStyle_) style_ = resolveSlider(theme());
    }
    return style_;
}

bool Slider::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled()) return false;
    const float strength = std::max(hover01_ * 0.45f, press01_ * 0.85f);
    if (strength <= 0.001f) return false;
    const SliderStyle& s = style();
    const Color glow = s.focusRing.a > 0 ? s.focusRing : theme().focusRing;
    if (glow.a <= 0) return false;

    const int kr = knobRadius();
    const float p01 = std::clamp(press01_, 0.f, 1.f);
    const int drawKr = kr + static_cast<int>(std::lround(static_cast<float>(kr) * 0.10f * p01));
    const int cx = valueToX(value_);
    const int cy = height() / 2;
    out.rect = Rect(cx - drawKr, cy - drawKr, drawKr * 2, drawKr * 2);
    out.radius = std::max(1, visualLogicalRadiusForPx(drawKr, scaleFactor()));
    out.color = glow;
    out.strength = std::min(strength, 0.95f);
    return true;
}

void Slider::paint(Canvas& c) {
    const bool en = isEnabled();
    VisualState st;
    st.enabled = en;
    st.hovered = hovered_ && en;
    st.hover01 = en ? hover01_ : 0.f;
    st.pressed = dragging_ && en;
    st.press01 = en ? press01_ : 0.f;
    st.focused = hasFocus() && focusVisible() && en;
    const float t01 = max_ > min_ ? static_cast<float>(value_ - min_) / static_cast<float>(max_ - min_) : 0.f;
    paintSliderVisual(c, rect(), theme(), style(), st, t01, hasAccent_, accent_);
}

void Slider::tweenHover(float target) {
    const Motion m = style().hover;
    if (!motionEnabled() || m.ms <= 0) {
        hover01_ = target;
        update();
        return;
    }
    anim::tween(&hover01_, hover01_, target, m.ms, m.ease)->attach(this)->start();
}

void Slider::tweenPress(float target) {
    const Motion m = style().press;
    if (!motionEnabled() || m.ms <= 0) {
        press01_ = target;
        update();
        return;
    }
    anim::tween(&press01_, press01_, target, m.ms, m.ease)->attach(this)->start();
}

void Slider::enterEvent() {
    hovered_ = isEnabled();
    if (!hovered_) return;
    tweenHover(1.f);
}

void Slider::leaveEvent() {
    hovered_ = false;
    tweenHover(0.f);
}

bool Slider::mousePressEvent(MouseEvent& e) {
    if (!isEnabled() || e.button() != MouseButton::Left) return false;
    dragging_ = true;
    tweenPress(1.f);
    setValueInternal(xToValue(e.pos().x), true);
    update();
    e.accept();
    return true;
}

bool Slider::mouseMoveEvent(MouseEvent& e) {
    if (!dragging_) return false;
    setValueInternal(xToValue(e.pos().x), true);
    e.accept();
    return true;
}

bool Slider::mouseReleaseEvent(MouseEvent& e) {
    if (!dragging_) return false;
    dragging_ = false;
    tweenPress(0.f);
    setValueInternal(xToValue(e.pos().x), true);
    update();
    e.accept();
    return true;
}

void Slider::cancelDrag() {
    if (!dragging_) return;
    dragging_ = false;
    tweenPress(0.f);
    update();
}

bool Slider::keyPressEvent(KeyEvent& e) {
    const int step = (e.modifiers() & ShiftModifier) ? 10 : 1;
    if (e.key() == Key_Left || e.key() == Key_Down) {
        setValueInternal(value_ - step, true);
        e.accept();
        return true;
    }
    if (e.key() == Key_Right || e.key() == Key_Up) {
        setValueInternal(value_ + step, true);
        e.accept();
        return true;
    }
    return false;
}

} // namespace nui

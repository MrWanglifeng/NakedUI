#include "nakedui/widgets/button.h"
#include "nakedui/core/visual.h"

#include "nakedui/anim/anim.h"
#include "nakedui/core/color_util.h"
#include "motion_util.h"

namespace nui {

Button::Button(const std::string& text, Widget* parent) : Widget(parent), text_(text) {
    setCursor(CursorShape::Hand);
}

void Button::setText(const std::string& text) {
    if (text_ == text) return;
    text_ = text;
    // 文字变了 sizeHint 就变了：必须通知父布局重排，否则按钮会一直停在旧宽度上
    // （之前只有 update()，塞进标题栏插槽后表现为"文字变长但按钮不变宽"）
    updateGeometry();
    update();
}

void Button::setPrimary(bool primary) { setVariant(primary ? ButtonVariant::Primary : ButtonVariant::Secondary); }

void Button::setVariant(ButtonVariant v) {
    if (variant_ == v) return;
    variant_ = v;
    styleDirty_ = true;
    update();
}

void Button::setStyle(const ButtonStyle& s) {
    style_ = s;
    hasStyle_ = true;
    styleDirty_ = false;
    update();
}

void Button::clearStyle() {
    if (!hasStyle_) return;
    hasStyle_ = false;
    styleDirty_ = true;
    update();
}

void Button::notifyStyleChanged() {
    styleDirty_ = true;
    Widget::notifyStyleChanged();
}

const ButtonStyle& Button::style() const {
    ensureStyle();
    return style_;
}

void Button::ensureStyle() const {
    if (!styleDirty_) return;
    styleDirty_ = false;
    if (!hasStyle_) style_ = resolveButton(theme(), variant_);
}

// hover 过渡：只动一个浮点系数，不重算任何颜色表
void Button::animateHoverTo(float target) {
    hover01_ = hover01_ < 0.f ? 0.f : (hover01_ > 1.f ? 1.f : hover01_);
    const ButtonStyle& s = style();
    anim::transition(this, hover01_, target, s.hover.ms, s.hover.ease);
}

void Button::animatePressTo(float target) {
    const ButtonStyle& s = style();
    detail::animateTo01(this, press01_, target, s.press);
}

Size Button::sizeHint() const {
    const ButtonStyle& s = style();
    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = fontSize_ > 0 ? fontSize_ : s.fontPt;
    f.bold = s.bold;
    const float sc = scaleFactor();
    const Size m = measureTextStandalone(text_, f, sc);
    return Size(m.w + dp(s.padX * 2), dp(theme().controlHeight));
}

Size Button::minimumSizeHint() const {
    const ButtonStyle& s = style();
    return Size(dp(s.padX * 2 + 20), dp(theme().controlHeight));
}

bool Button::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled()) return false;
    const float strength = std::max(hover01_ * 0.45f, press01_ * 0.85f);
    if (strength <= 0.001f) return false;
    const ButtonStyle& s = style();
    const Color glow = s.focusRing.a > 0 ? s.focusRing : theme().focusRing;
    if (glow.a <= 0) return false;
    const SurfaceGeometry g = makeSurfaceGeometry(
        rect(), s.radius, s.borderWidth, s.borderWidth > 0 && s.border.a > 0, scaleFactor());
    out.rect = g.outer;
    out.radius = g.glowRadius;
    out.color = glow;
    out.strength = std::min(strength, 0.95f);
    return true;
}

void Button::paint(Canvas& c) {
    VisualState st;
    const bool en = isEnabled();
    st.enabled = en;
    st.hovered = hovered_ && en;
    st.pressed = pressed_ && en;
    st.focused = hasFocus() && focusVisible() && en;
    st.hover01 = en ? hover01_ : 0.f;
    st.press01 = en ? press01_ : 0.f;
    paintButtonVisual(c, rect(), theme(), style(), st, text_, fontSize_);
}

bool Button::mousePressEvent(MouseEvent& e) {
    if (!isEnabled()) return false;
    if (e.button() != MouseButton::Left) return false;
    if (!rect().contains(e.pos())) return false;
    pressed_ = true;
    animatePressTo(1.f);
    update();
    e.accept();
    return true;
}

bool Button::mouseReleaseEvent(MouseEvent& e) {
    if (!pressed_) return false;
    pressed_ = false;
    animatePressTo(0.f);
    // 按住拖出按钮再松手：鼠标这次没有回到控件上，hover 必须在这里收掉，
    // 否则按钮会一直亮着（leaveEvent 在按住状态下不一定送得到）。
    const bool inside = isEnabled() && rect().contains(e.pos());
    if (!inside && hovered_) {
        hovered_ = false;
        animateHoverTo(0.f);
    }
    update();
    if (inside) clicked.emit();
    e.accept();
    return true;
}

bool Button::mouseMoveEvent(MouseEvent& e) {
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

bool Button::keyPressEvent(KeyEvent& e) {
    if (!isEnabled()) return false;
    if (e.key() == Key_Space || e.key() == Key_Return) {
        clicked.emit();
        e.accept();
        return true;
    }
    return false;
}

void Button::enterEvent() {
    hovered_ = isEnabled();
    if (!hovered_) return;
    animateHoverTo(1.f);
    update();
}

void Button::leaveEvent() {
    hovered_ = false;
    animateHoverTo(0.f);
    update();
}

} // namespace nui

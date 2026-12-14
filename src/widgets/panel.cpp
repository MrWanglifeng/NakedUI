#include "nakedui/widgets/panel.h"

#include "nakedui/core/visual.h"

#include <algorithm>

namespace nui {

Panel::Panel(Widget* parent) : Widget(parent) { setCursor(CursorShape::Arrow); }

void Panel::setBackground(const Color& c) {
    background_ = c;
    bgSet_ = true;
    update();
}

void Panel::setBorderColor(const Color& c) {
    border_ = c;
    borderSet_ = true;
    update();
}

void Panel::setRadius(int radius) {
    radius_ = radius;
    radiusSet_ = true;
    update();
}

void Panel::setAccentBar(bool on) {
    accentBar_ = on;
    update();
}

void Panel::setAccentColor(const Color& c) {
    accent_ = c;
    update();
}

void Panel::setStyle(const PanelStyle& s) {
    style_ = s;
    hasStyle_ = true;
    styleDirty_ = false;
    update();
}

void Panel::notifyStyleChanged() {
    styleDirty_ = true;
    Widget::notifyStyleChanged();
}

const PanelStyle& Panel::style() const {
    if (styleDirty_) {
        styleDirty_ = false;
        if (!hasStyle_) style_ = resolvePanel(theme());
    }
    return style_;
}

void Panel::paint(Canvas& c) {
    const Theme& t = theme();
    // 显式覆盖（setBackground / setBorderColor / setRadius）优先：合成进临时 Style 再交给样式函数
    PanelStyle s = style();
    if (bgSet_) s.bg = background_;
    if (borderSet_) s.border = border_;
    if (radiusSet_) s.radius = radius_;

    VisualState st;
    st.enabled = isEnabled();
    paintPanelVisual(c, rect(), t, s, st);

    if (accentBar_) {
        const Rect r = rect();
        const Color barColor = accent_.a > 0 ? accent_ : t.accent;
        const int barWidth = std::max(2, c.dp(3));
        const int inset = c.dp(10);
        const Rect bar(r.left() + c.dp(1), r.top() + inset, barWidth, std::max(0, r.h - inset * 2));
        if (!bar.isEmpty()) c.fillRoundRect(bar, barWidth / 2, barColor);
    }
}

} // namespace nui
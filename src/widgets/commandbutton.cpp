#include "nakedui/widgets/commandbutton.h"

#include "nakedui/anim/anim.h"
#include "nakedui/core/visual.h"
#include "nakedui/core/color_util.h"
#include "nakedui/graphics/canvas.h"
#include "nakedui/graphics/font.h"
#include "nakedui/theme/theme.h"

#include <algorithm>
#include <string>
#include <utility>

namespace nui {

CommandButton::CommandButton(std::string text, IconId icon, Widget* parent)
    : Widget(parent), text_(std::move(text)), icon_(icon) {
    setCursor(CursorShape::Hand);
}

// ------------------------------------------------------------------ 内容

void CommandButton::setText(std::string text) {
    if (text_ == text) return;
    text_ = std::move(text);
    updateGeometry();   // 自由宽度：字变了按钮就该变宽
    update();
}

void CommandButton::setIcon(IconId icon) {
    if (icon_ == icon) return;
    icon_ = icon;
    updateGeometry();
    update();
}

void CommandButton::setShowText(bool on) {
    if (showText_ == on) return;
    showText_ = on;
    updateGeometry();
    update();
}

void CommandButton::setSize(CommandButtonSize sz) {
    if (size_ == sz) return;
    size_ = sz;
    styleDirty_ = true;   // 换档要换一份度量
    updateGeometry();
    update();
}

void CommandButton::setChecked(bool on) {
    if (checked_ == on) return;
    checked_ = on;
    update();
}

void CommandButton::setFocusable(bool on) {
    if (focusable_ == on) return;
    focusable_ = on;
    // 摘掉 Tab 停留点后，若焦点正停在自己身上（比如刚被鼠标点过），
    // 把焦点交回父级（命令组），键盘导航才不会掉到"没人接"的控件上。
    if (!on && window() && hasFocus()) {
        for (Widget* p = parent(); p; p = p->parent()) {
            if (p->acceptsFocus()) {
                p->setFocus();
                break;
            }
        }
    }
    update();
}

// ------------------------------------------------------------------ 度量 / 样式

void CommandButton::setMetrics(const CommandButtonMetrics& m) {
    if (hasMetrics_ && metrics_ == m) return;
    hasMetrics_ = true;
    metrics_ = m;
    styleDirty_ = true;
    // 刻意不调 updateGeometry()：这套度量是宿主在重排过程中灌下来的，
    // 再反过来请求一次重排会在布局里递归（CommandGroup::ensureLayout 就在灌它）。
    // 宿主要尺寸变化自己会重新 layout。
    update();
}

void CommandButton::clearMetrics() {
    if (!hasMetrics_) return;
    hasMetrics_ = false;
    styleDirty_ = true;
    updateGeometry();
    update();
}

void CommandButton::setStyle(const CommandButtonStyle& s) {
    style_ = s;
    hasStyle_ = true;
    styleDirty_ = false;
    applyMetricsOverride();
    updateGeometry();
    update();
}

void CommandButton::clearStyle() {
    if (!hasStyle_) return;
    hasStyle_ = false;
    styleDirty_ = true;
    updateGeometry();
    update();
}

void CommandButton::notifyStyleChanged() {
    styleDirty_ = true;
    Widget::notifyStyleChanged();
}

const CommandButtonStyle& CommandButton::style() const {
    ensureStyle();
    return style_;
}

void CommandButton::ensureStyle() const {
    if (!styleDirty_) return;
    styleDirty_ = false;
    if (!hasStyle_) style_ = resolveCommandButton(theme(), scaleFactor(), nullptr);
    applyMetricsOverride();
    applyRadiusOverride();
}

void CommandButton::applyMetricsOverride() const {
    if (hasMetrics_) style_.metricsFor(size_) = metrics_;
}

void CommandButton::applyRadiusOverride() const {
    if (radiusOverride_ >= 0 && !hasStyle_) style_.radius = radiusOverride_;
}

void CommandButton::setCornerRadius(int dpRadius) {
    const int v = std::max(0, dpRadius);
    if (radiusOverride_ == v) return;
    radiusOverride_ = v;
    // 显式 setStyle() 过的按钮不被组改写（L4 覆盖优先）
    if (!hasStyle_) {
        style_.radius = v;
        update();
    }
}

int CommandButton::cornerRadius() const {
    ensureStyle();
    return style_.radius;
}

const CommandButtonMetrics& CommandButton::metrics() const {
    ensureStyle();
    return style_.metricsFor(size_);
}

// ------------------------------------------------------------------ 尺寸

int CommandButton::textWidthPx() const {
    if (text_.empty()) return 0;
    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = metrics().fontPt;
    return measureTextStandalone(text_, f, scaleFactor()).w;
}

int CommandButton::lineHeightPx() const {
    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = metrics().fontPt;
    return measureTextStandalone(std::string("Ag"), f, scaleFactor()).h;
}

Size CommandButton::sizeForMetrics(const CommandButtonMetrics& m) const {
    const int tw = showText_ ? textWidthPx() : 0;
    const int lh = lineHeightPx();
    const int iconW = (icon_ != IconId::None) ? m.iconPx : 0;

    int w = 0;
    int h = 0;
    if (m.iconAboveText) {
        // 竖排：宽取"图标 / 文字"里较宽的那个 —— 这就是自由宽度
        w = std::max(iconW, tw) + m.padX * 2;
        h = m.height > 0 ? m.height
                         : iconW + (iconW > 0 && tw > 0 ? m.gap : 0) + (tw > 0 ? lh : 0) + m.padY * 2;
    } else {
        w = iconW + (iconW > 0 && tw > 0 ? m.gap : 0) + tw + m.padX * 2;
        h = m.height > 0 ? m.height : std::max(iconW, lh) + m.padY * 2;
    }
    return Size(std::max(m.minWidth, w), std::max(1, h));
}

Size CommandButton::sizeHint() const { return sizeForMetrics(metrics()); }

// 与 paint 里"2. 图标 + 文字"那一段**同一套**算法，改一处必须改两处。
// 单独提出来是为了让 KeyTip 徽标能贴着文字上沿落位。
Rect CommandButton::labelRect() const {
    const Rect r = rect();
    if (r.isEmpty()) return Rect();
    const CommandButtonMetrics &m = metrics();
    const bool hasIcon = (icon_ != IconId::None) && m.iconPx > 0;
    const int tw = showText_ ? textWidthPx() : 0;
    if (tw <= 0) return Rect();
    const int lh = lineHeightPx();
    if (m.iconAboveText) {
        const int contentH = (hasIcon ? m.iconPx : 0) + (hasIcon ? m.gap : 0) + lh;
        const int top = r.y + std::max(0, (r.h - contentH) / 2) + (hasIcon ? m.iconPx + m.gap : 0);
        const int avail = std::max(0, r.w - m.padX * 2);
        return Rect(r.x + m.padX, top, avail, lh);
    }
    const int gap = hasIcon ? m.gap : 0;
    const int avail = std::max(0, r.w - m.padX * 2);
    const int shownTw = std::min(tw, std::max(0, avail - (hasIcon ? m.iconPx + gap : 0)));
    if (shownTw <= 0) return Rect();
    const int contentW = (hasIcon ? m.iconPx : 0) + gap + shownTw;
    const int startX = contentAlign_ == ContentAlign::Left ? m.padX : std::max(0, (r.w - contentW) / 2);
    const int x = r.x + startX + (hasIcon ? m.iconPx + gap : 0);
    return Rect(x, r.y, shownTw, r.h);
}

Size CommandButton::minimumSizeHint() const {
    const CommandButtonMetrics& m = metrics();
    const int h = m.height > 0 ? m.height : std::max(m.iconPx, lineHeightPx()) + m.padY * 2;
    return Size(m.minWidth, std::max(1, h));
}

// ------------------------------------------------------------------ 绘制

bool CommandButton::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled()) return false;
    const float strength = std::max(hover01_ * 0.45f, press01_ * 0.85f);
    if (strength <= 0.001f) return false;
    const CommandButtonStyle& s = style();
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

void CommandButton::paint(Canvas& c) {
    const Rect r = rect();
    if (r.isEmpty()) return;

    const CommandButtonStyle& s = style();
    const CommandButtonMetrics& m = metrics();
    const Theme& t = theme();
    const bool en = isEnabled();

    VisualState st;
    st.enabled = en;
    st.hovered = (hovered_ || pressed_) && en;
    st.pressed = pressed_ && en;
    st.focused = hasFocus() && focusVisible() && en;
    st.hover01 = en ? hover01_ : 0.f;
    st.press01 = en ? press01_ : 0.f;
    st.checkT = checked_ ? 1.f : 0.f;

    const int radius = std::max(0, s.radius);

    // ---- 1. 底板（背景 / 边框 / 焦点环）----
    if (s.shape) {
        // 外观函数接管底板：库里不再画背景，只画内容（换皮不碰库代码）
        s.shape.call(c, r, st);
    } else {
        Color bg = s.bg;
        if (!en) {
            bg = s.bgDisabled;
        } else if (checked_ && pillSuppressed_) {
            // 选中底片由 CommandGroup 统一绘制，且父级先画、子按钮后画：
            // 选中的按钮自己再叠 hover / press 底色会把滑动药丸盖住，这里只留空。
            bg = Color(0, 0, 0, 0);
        } else if (checked_ && !pillSuppressed_ && press01_ < 0.001f) {
            bg = s.bgChecked;
        } else {
            if (pressed_) bg = s.bgPressed;
            else if (hover01_ > 0.001f) bg = mixColor(s.bg, s.bgHover, hover01_);
            // 按下 / 松开做淡入淡出，而不是硬切
            if (press01_ > 0.001f) {
                const Color normal = bg;
                bg = mixColor(normal, s.bgPressed, press01_);
            }
        }

        const SurfaceGeometry g = makeSurfaceGeometry(
            r, s.radius, s.borderWidth, s.borderWidth > 0 && s.border.a > 0, c.scaleFactor());
        if (s.hasBrush) c.fillRoundRect(g.fill, g.fillRadius, s.brush);
        else if (bg.a > 0) c.fillRoundRect(g.fill, g.fillRadius, bg);

        // 边框恢复绘制，且与 hover 底色/光晕共用 makeSurfaceGeometry：
        // 边框外沿 = outer，底色四边内收 1px，边框正好比底色每边大 1px。
        paintSurfaceBorder(c, g, s.border);
    }

    // ---- 2. 图标 + 文字 ----
    const bool hasIcon = (icon_ != IconId::None) && m.iconPx > 0;
    const int tw = showText_ ? textWidthPx() : 0;
    const int lh = lineHeightPx();

    FontSpec f;
    f.family = t.fontFamily;
    f.pointSize = m.fontPt;
    c.setFont(f);

    const Color fg = !en ? s.fgDisabled
                     : checked_ ? s.fgChecked
                     : mixColor(s.fg, s.fgHover, pressed_ ? 1.f : hover01_);
    const Color ic = !en ? s.iconDisabled
                     : checked_ ? s.iconChecked
                     : mixColor(s.icon, s.iconHover, pressed_ ? 1.f : hover01_);

    if (m.iconAboveText) {
        // 竖排（Large）：图标在上、文字在下，整块垂直居中
        const int contentH = (hasIcon ? m.iconPx : 0) + (hasIcon && tw > 0 ? m.gap : 0) + (tw > 0 ? lh : 0);
        int top = r.y + std::max(0, (r.h - contentH) / 2);
        if (hasIcon) {
            const PathRef g = iconPaintGeometry(icon_, m.iconPx, std::max(1.f, m.iconPx / 12.f));
            if (g) c.fillPath(g, Point(static_cast<float>(r.x + (r.w - m.iconPx) / 2), static_cast<float>(top)), ic);
            top += m.iconPx + (tw > 0 ? m.gap : 0);
        }
        if (tw > 0) {
            // 文字框必须占满内容宽再居中：宽度取 min(tw, avail) 时框只包住文字本身，
            // AlignHCenter 在等宽框里等于左贴，视觉上就偏到左边去了。
            const int avail = std::max(0, r.w - m.padX * 2);
            c.drawText(Rect(r.x + m.padX, top, avail, lh), text_, fg,
                       AlignHCenter | AlignVCenter | TextEllipsis);
        }
    } else {
        // 横排（Medium / Small）：图标在左、文字在右，整块水平居中
        const int gap = (hasIcon && tw > 0) ? m.gap : 0;
        const int avail = std::max(0, r.w - m.padX * 2);
        const int shownTw = std::min(tw, std::max(0, avail - (hasIcon ? m.iconPx + gap : 0)));
        const int contentW = (hasIcon ? m.iconPx : 0) + gap + shownTw;
        const int startX = contentAlign_ == ContentAlign::Left ? m.padX : std::max(0, (r.w - contentW) / 2);
        int x = r.x + startX;
        if (hasIcon) {
            const PathRef g = iconPaintGeometry(icon_, m.iconPx, std::max(1.f, m.iconPx / 12.f));
            if (g) {
                // 以图标自身高度在按钮内垂直居中（文字行高更大时不能拿 max 当图标高，
                // 否则图标会被顶到偏上）。
                const int top = r.y + std::max(0, (r.h - m.iconPx) / 2);
                c.fillPath(g, Point(static_cast<float>(x), static_cast<float>(top)), ic);
            }
            x += m.iconPx + gap;
        }
        if (shownTw > 0) {
            c.drawText(Rect(x, r.y, shownTw, r.h), text_, fg, AlignLeft | AlignVCenter | TextEllipsis);
        }
    }

    // ---- 3. 焦点环 ----
    if (st.focused && !s.shape) {
        const int ring = std::max(1, dp(2));
        c.strokeRoundRect(r, radius, s.focusRing, ring);
    }

    // ---- 4. 自定义装饰（阴影 / 角标 / 发光）----
    if (s.decor) s.decor.call(c, r, st);
}

// ------------------------------------------------------------------ 交互

void CommandButton::animateHoverTo(float target) {
    hover01_ = hover01_ < 0.f ? 0.f : (hover01_ > 1.f ? 1.f : hover01_);
    const CommandButtonStyle& s = style();
    anim::transition(this, hover01_, target, s.hover.ms, s.hover.ease);
}

void CommandButton::animatePressTo(float target) {
    press01_ = press01_ < 0.f ? 0.f : (press01_ > 1.f ? 1.f : press01_);
    if (press01_ == target) return;
    if (!window() || !isVisible() || !anim::allowsMotion(this)) {
        anim::stopTransition(this, &press01_);
        press01_ = target;
        return;
    }
    const Motion m = style().press;
    anim::tween(&press01_, press01_, target, m.ms, m.ease)->attach(this)->start();
}

bool CommandButton::mousePressEvent(MouseEvent& e) {
    if (!isEnabled()) return false;
    if (e.button() != MouseButton::Left) return false;
    if (!rect().contains(e.pos())) return false;
    pressed_ = true;
    animatePressTo(1.f);
    update();
    e.accept();
    return true;
}

bool CommandButton::mouseReleaseEvent(MouseEvent& e) {
    if (!pressed_) return false;
    pressed_ = false;
    animatePressTo(0.f);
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

bool CommandButton::mouseMoveEvent(MouseEvent& e) {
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

bool CommandButton::keyPressEvent(KeyEvent& e) {
    if (!isEnabled()) return false;
    if (e.key() == Key_Space || e.key() == Key_Return) {
        activated.emit();
        clicked.emit();
        e.accept();
        return true;
    }
    return false;
}

void CommandButton::enterEvent() {
    hovered_ = isEnabled();
    if (!hovered_) return;
    animateHoverTo(1.f);
    update();
}

void CommandButton::leaveEvent() {
    hovered_ = false;
    animateHoverTo(0.f);
    if (pressed_) {
        pressed_ = false;
        animatePressTo(0.f);
    }
    update();
}

}   // namespace nui

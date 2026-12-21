// NakedUI - 标题栏里那种"图标 + 文字"的按钮
//
// 为什么单独一个类，而不是给 Button 加 setIcon、也不是塞一条 Toolbar 进去：
//   · Button 是正文控件，有边框、有整块底色、有最小高度，标题栏里要的是
//     "平时透明、悬停才落一层浅底"的另一套外观；
//   · Toolbar 天生带溢出菜单、悬停底色按"工具条条目"算，语义与标题栏按钮错位；
//     宿主为了塞进标题栏还得写 5 行 setButtonStyle/setIconSize/setItemHeight/
//     setOverflowEnabled/setStyle。
//   · 这里是**一枚控件** —— 标题栏直接 addTrailingWidget(this)，尺寸自己报。
//
// 尺寸口径：全部 dp（逻辑像素），内部乘 DPI。默认 26dp 高 / 18dp 图标，
// 与 Ribbon 快速访问栏（QuickAccessBar）同一档，标题栏里几件东西才对得齐。
#include "nakedui/widgets/titlebarbutton.h"

#include "motion_util.h"
#include "nakedui/core/visual.h"
#include "nakedui/core/window.h"
#include "nakedui/graphics/canvas.h"
#include "nakedui/graphics/icon.h"

#include <algorithm>

namespace nui {

namespace {
// 字与图标的垂直居中都按"墨迹中心"对齐：图标字形的 ink box 常常偏上/偏下，
// 直接按方框居中会看着一高一低。
constexpr int kHoverShrinkDp = 0;
} // namespace

TitleBarButton::TitleBarButton(IconId icon, std::string text, std::string tip, Widget* parent)
    : Widget(parent), icon_(icon), text_(std::move(text)) {
    if (!tip.empty()) setToolTip(tip);
    setFocusVisible(false);   // 标题栏里的按钮不参与 Tab 焦点环（与系统标题栏一致）
}

void TitleBarButton::setIcon(IconId id) {
    if (icon_ == id) return;
    icon_ = id;
    updateGeometry();
    update();
}

void TitleBarButton::setText(std::string text) {
    if (text_ == text) return;
    text_ = std::move(text);
    updateGeometry();
    update();
}

void TitleBarButton::setTextVisible(bool on) {
    if (textVisible_ == on) return;
    textVisible_ = on;
    updateGeometry();
    update();
}

void TitleBarButton::setIconSize(int dp) {
    if (iconDp_ == dp) return;
    iconDp_ = std::max(8, dp);
    updateGeometry();
    update();
}

void TitleBarButton::setHeight(int dp) {
    if (heightDp_ == dp) return;
    heightDp_ = std::max(12, dp);
    updateGeometry();
    update();
}

void TitleBarButton::setPadX(int dp) {
    if (padXDp_ == dp) return;
    padXDp_ = std::max(0, dp);
    updateGeometry();
    update();
}

int TitleBarButton::iconExtent() const { return dp(iconDp_); }

Size TitleBarButton::sizeHint() const {
    const int iconPx = iconExtent();
    const bool hasIcon = icon_ != IconId::None;
    const bool hasText = textVisible_ && !text_.empty();
    int w = dp(padXDp_) * 2;
    if (hasIcon) w += iconPx;
    if (hasIcon && hasText) w += dp(gapDp_);
    if (hasText) {
        FontSpec f;
        f.family = theme().fontFamily;
        f.pointSize = theme().fontNormal;
        w += measureTextStandalone(text_, f, scaleFactor()).w;
    }
    return Size(std::max(w, dp(16)), dp(heightDp_));
}

Size TitleBarButton::minimumSizeHint() const { return sizeHint(); }

bool TitleBarButton::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled()) return false;
    const float strength = std::max(hover01_ * 0.45f, press01_ * 0.85f);
    if (strength <= 0.001f) return false;
    const Color glow = theme().focusRing;
    if (glow.a <= 0) return false;
    const Rect r(0, 0, width(), height());
    if (r.isEmpty()) return false;
    const SurfaceGeometry g =
        makeSurfaceGeometry(r, std::max(2, theme().radiusSmall), 0, false, scaleFactor());
    out.rect = g.outer;
    out.radius = g.glowRadius;
    out.color = glow;
    out.strength = std::min(strength, 0.95f);
    return true;
}

void TitleBarButton::paint(Canvas& c) {
    const Rect r(0, 0, width(), height());
    const Theme& t = theme();
    const SurfaceGeometry g =
        makeSurfaceGeometry(r, std::max(2, t.radiusSmall), 0, false, c.scaleFactor());
    if (isEnabled() && (hover01_ > 0.001f || press01_ > 0.001f)) {
        Color bg = detail::mix01(t.controlHover, t.controlPressed, press01_);
        if (press01_ <= 0.001f) bg = t.controlHover;
        bg.a = static_cast<int>(static_cast<float>(bg.a) * (press01_ > 0.001f ? 1.f : hover01_));
        if (bg.a > 0) c.fillRoundRect(g.fill, g.fillRadius, bg);
    }
    (void)kHoverShrinkDp;

    const Color fg = isEnabled() ? detail::mix01(t.textSecondary, t.textPrimary, pressed_ ? 1.f : hover01_)
                                 : t.textDisabled;

    const int iconPx = iconExtent();
    const bool hasIcon = icon_ != IconId::None;
    const bool hasText = textVisible_ && !text_.empty();

    FontSpec f;
    f.family = t.fontFamily;
    f.pointSize = t.fontNormal;
    const int textW = hasText ? measureTextStandalone(text_, f, scaleFactor()).w : 0;

    // 内容整体居中：图标 + 间距 + 文字
    const int contentW = (hasIcon ? iconPx : 0) + (hasIcon && hasText ? dp(gapDp_) : 0) + textW;
    int x = (r.w - contentW) / 2;
    x = std::max(x, dp(2));

    if (hasIcon) {
        const PathRef g = iconPaintGeometry(icon_, iconPx, std::max(1.f, iconPx / 12.f));
        if (g) {
            const Rect ib = g->bounds;
            const float inkCy = ib.y + static_cast<float>(ib.h) / 2.f;
            const float cy = static_cast<float>(r.y) + static_cast<float>(r.h) / 2.f;
            const float ix = static_cast<float>(x + (iconPx - ib.w) / 2);
            c.fillPath(g, Point(ix, cy - inkCy), fg);
        }
        x += iconPx + (hasText ? dp(gapDp_) : 0);
    }
    if (hasText) {
        c.setFont(f);
        c.drawText(Rect(x, 0, std::max(0, r.right() - dp(2) - x), r.h), text_, fg,
                   AlignLeft | AlignVCenter | TextEllipsis);
    }
}

bool TitleBarButton::mousePressEvent(MouseEvent& e) {
    if (e.button() != MouseButton::Left) return false;
    if (!isEnabled()) return false;
    pressed_ = true;
    hover_ = true;
    const Motion m{theme().motionFastMs, ease::outCubic()};
    detail::animateTo01(this, hover01_, 1.f, m);
    detail::animateTo01(this, press01_, 1.f, m);
    update();
    e.accept();
    return true;
}

bool TitleBarButton::mouseMoveEvent(MouseEvent& e) {
    const bool inside = isEnabled() && Rect(0, 0, width(), height()).contains(e.pos());
    if (hover_ != inside) {
        hover_ = inside;
        detail::animate01(this, hover01_, inside, Motion{theme().motionFastMs, ease::outCubic()});
        update();
    }
    return false;
}

bool TitleBarButton::mouseReleaseEvent(MouseEvent& e) {
    if (e.button() != MouseButton::Left) return false;
    const bool was = pressed_;
    pressed_ = false;
    detail::animate01(this, press01_, false, Motion{theme().motionFastMs, ease::outCubic()});
    update();
    if (!was) return false;
    e.accept();
    if (Rect(0, 0, width(), height()).contains(e.pos()) && isEnabled()) clicked.emit();
    return true;
}

void TitleBarButton::enterEvent() {
    if (!isEnabled() || hover_) return;
    hover_ = true;
    detail::animateTo01(this, hover01_, 1.f, Motion{theme().motionFastMs, ease::outCubic()});
    update();
}

void TitleBarButton::leaveEvent() {
    if (!hover_ && !pressed_ && hover01_ <= 0.001f && press01_ <= 0.001f) return;
    hover_ = false;
    pressed_ = false;
    const Motion m{theme().motionFastMs, ease::outCubic()};
    detail::animate01(this, hover01_, false, m);
    detail::animate01(this, press01_, false, m);
    update();
}

} // namespace nui
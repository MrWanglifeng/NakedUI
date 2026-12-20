#include "nakedui/widgets/accordionwindow.h"

#include "nakedui/core/guard.h"
#include "nakedui/core/window.h"
#include "nakedui/theme/theme.h"
#include "nakedui/widgets/expander.h"

#include <algorithm>
#include <cmath>

namespace nui {

AccordionWindow::AccordionWindow(Widget* parent) : Widget(parent) {
    setCursor(CursorShape::Arrow);
    setClipRadius(cornerRadius());
}

void AccordionWindow::setAccordion(AccordionMenu* menu) {
    if (accordion_ == menu) return;
    if (accordion_ && accordion_->parent() == this) {
        accordion_->setDerivedSurfaceOpacity(false);
        accordion_->setVisible(false);
        releaseChild(accordion_);
    }
    accordion_ = menu;
    if (accordion_ && accordion_->parent() != this) addChild(accordion_);
    if (accordion_) {
        // 侧栏在 Acrylic 下是透明/低 alpha 着色，内部控件表面随窗口着色强度派生透明度。
        accordion_->setDerivedSurfaceOpacity(true);
        const Guard alive = guard();
        AccordionMenu* watched = accordion_;
        accordion_->collapsedChanged.connect([this, alive, watched](bool) {
            if (!alive.alive() || accordion_ != watched) return;
            // 窄轨展开/收起由 AccordionMenu 自己按帧推进 railProgress；宿主侧同步登记动画，
            // 每帧按插值宽度重排两栏，否则外部容器会像原来一样瞬间跳到终值。
            setAnimated(watched->isAnimated());
            layoutChildren();
            update();
        });
    }
    layoutChildren();
    updateGeometry();
    update();
}

void AccordionWindow::setAccordionWidth(int dpWidth) {
    const int w = std::max(0, dpWidth);
    if (accordionWidthDp_ == w) return;
    accordionWidthDp_ = w;
    layoutChildren();
    updateGeometry();
    update();
}

void AccordionWindow::setContent(Widget* content) {
    if (content_ == content) return;
    if (content_ && content_->parent() == this) {
        content_->setDerivedSurfaceOpacity(false);
        content_->setVisible(false);
        releaseChild(content_);
    }
    content_ = content;
    if (content_ && content_->parent() != this) addChild(content_);
    // 两侧内容控件表面都随窗口 Acrylic 透明度派生：右侧工作区同样是半透明着色，
    // 里面若出现 LineEdit/ComboBox 等控件不能保持实心色块；非 Acrylic 窗口 k=1 时无效果。
    if (content_) content_->setDerivedSurfaceOpacity(true);
    layoutChildren();
    updateGeometry();
    update();
}

void AccordionWindow::setCornerRadius(int dpRadius) {
    const int v = dpRadius < 0 ? -1 : dpRadius;
    if (cornerRadiusDp_ == v) return;
    cornerRadiusDp_ = v;
    setClipRadius(cornerRadius());
    update();
}

int AccordionWindow::cornerRadius() const {
    if (cornerRadiusDp_ >= 0) return cornerRadiusDp_;
    // 铺在顶层窗口里时，手风琴圆角直接跟随原生窗体当前圆角（Win11 圆角/最大化方角），
    // 保证自绘描边与系统外轮廓完全重合；单独作为控件使用时才退回主题大圆角。
    if (const Window* w = window(); w && !w->isPopup()) return w->cornerRadius();
    return theme().radiusLarge;
}

void AccordionWindow::setAccordionTransparent(bool on) {
    if (accordionTransparent_ == on) return;
    accordionTransparent_ = on;
    if (accordion_) accordion_->setDerivedSurfaceOpacity(true);
    if (content_) content_->setDerivedSurfaceOpacity(true);
    update();
}

Rect AccordionWindow::accordionRect() const {
    if (!accordion_) return Rect();
    const int totalW = width();
    const int wide = dp(accordionWidthDp_);
    const int rail = accordion_->railWidth();
    // 展开与收起都按 railProgress 插值：展开途中 collapsed_ 已是 false，但进度仍在从 1 回到 0，
    // 不能按 isCollapsed() 直接跳回全宽，否则只有收起有动画、展开是瞬间弹开。
    const float p = std::clamp(accordion_->railProgress(), 0.f, 1.f);
    int w = wide + static_cast<int>(std::lround(static_cast<float>(rail - wide) * p));
    w = std::clamp(w, 0, std::max(0, totalW));
    return Rect(0, 0, w, height());
}

bool AccordionWindow::animate(double dtMs) {
    (void)dtMs;
    if (!accordion_ || !accordion_->isAnimated()) {
        setAnimated(false);
        layoutChildren();
        update();
        return false;
    }
    layoutChildren();
    update();
    return true;
}

Rect AccordionWindow::contentRect() const {
    const int totalW = width();
    const int aw = accordionRect().w;
    const int cw = std::max(0, totalW - aw);
    return Rect(aw, 0, cw, height());
}

Size AccordionWindow::sizeHint() const {
    const Size cs = content_ ? content_->sizeHint() : Size(dp(320), dp(240));
    const Size as = accordion_ ? accordion_->sizeHint() : Size(0, 0);
    int aw = accordion_ ? (accordion_->isCollapsed() ? accordion_->railWidth() : dp(accordionWidthDp_)) : 0;
    return Size(aw + cs.w, std::max(cs.h, as.h));
}

Size AccordionWindow::minimumSizeHint() const {
    const Size cs = content_ ? content_->minimumSizeHint() : Size(dp(160), dp(120));
    int aw = accordion_ ? (accordion_->isCollapsed() ? accordion_->railWidth()
                                                    : std::min(dp(accordionWidthDp_), dp(160)))
                        : 0;
    return Size(aw + cs.w, cs.h);
}

void AccordionWindow::layoutChildren() {
    if (accordion_) accordion_->setGeometry(accordionRect());
    if (content_) content_->setGeometry(contentRect());
}

void AccordionWindow::setGeometry(const Rect& r) {
    Widget::setGeometry(r);
    layoutChildren();
}

void AccordionWindow::resizeEvent(const Size& oldSize) {
    (void)oldSize;
    // 窗口最大化/还原、跨进顶层 Window 时会改变原生窗体圆角；同步外层裁剪半径。
    setClipRadius(cornerRadius());
    layoutChildren();
}

void AccordionWindow::notifyStyleChanged() {
    Widget::notifyStyleChanged();
    setClipRadius(cornerRadius());
    update();
}

void AccordionWindow::paint(Canvas& c) {
    const Theme& t = theme();
    const Rect r = rect();
    const Rect ar = accordionRect();
    const Rect cr = contentRect();
    Window* win = window();
    const bool acrylic = win && win->acrylicBackdropActive();
    // 内容面板先铺满整块（外轮廓由 setClipRadius 统一切成窗口圆角），左侧手风琴面板再覆盖上去；
    // 两栏之间不插圆角：分界线是直角，只在接缝处画一条细分隔线。
    // Acrylic 窗口下两栏改为半透明着色，让 DWM 材质从背景透出；文字与控件仍不透明。
    // 右侧内容区始终跟随 Acrylic 半透明模式（“仅侧栏额外透明”只影响左侧 sideBg）；
    // 右侧标题栏/工作区/状态栏各自在其上叠加 Acrylic 着色，保持整窗一致的半透明层次。
    const Color contentBg = acrylic ? win->acrylicTint(t.surface, 0.45f) : t.surface;
    Color sideBg = acrylic ? win->acrylicTint(t.surfaceAlt, 0.60f) : t.surfaceAlt;
    // 手风琴侧栏单独透明：仅去掉侧栏自身的着色层，让同一块原生 Acrylic 材质直接透出；
    // 非 Acrylic 下仍铺主题底色，否则会露出窗口根的默认背景。
    if (acrylic && accordionTransparent_) sideBg = Color(0, 0, 0, 0);
    // 两栏分别铺底，不能先整窗铺 contentBg 再叠透明侧栏——那样右侧的不透明底会把
    // 左侧 Acrylic 材质一起盖住（侧栏 alpha=0 无法“擦除”下面已画的不透明像素）。
    if (!ar.isEmpty() && sideBg.a > 0) c.fillRect(ar, sideBg);
    if (!cr.isEmpty()) c.fillRect(cr, contentBg);
    if (!ar.isEmpty() && !cr.isEmpty()) {
        const int lw = std::max(1, dp(1));
        const int sx = ar.right() - lw;
        c.fillRect(Rect(sx, 0, lw, height()), t.border);
    }
    const int radius = cornerRadius();
    if (radius > 0) {
        // 描边内收 1px：外轮廓由系统/裁剪圆角切掉，压在线中心会有一半被裁掉，边缘显细；
        // 内收后的描边半径同步减 1，与外部轮廓保持同心，避免角部出现"双层弧线"。
        const Rect borderRect = r.adjusted(1, 1, -1, -1);
        if (!borderRect.isEmpty()) {
            c.strokeRoundRect(borderRect, std::max(0, radius - 1), t.borderStrong,
                              static_cast<float>(std::max(1, dp(1))));
        }
    }
}

} // namespace nui
#include "nakedui/widgets/dockautohide.h"

#include "nakedui/canvas.h"
#include "nakedui/icon.h"
#include "nakedui/visual.h"
#include "nakedui/widgets/dockmanager.h"
#include "nakedui/widgets/dockwidget.h"
#include "nakedui/window.h"

#include <algorithm>

namespace nui {

namespace {

constexpr int kBarExtent = 28;
constexpr int kTabExtent = 96;

FontSpec barFont(const Theme& t) {
    FontSpec f;
    f.family = t.fontFamily;
    f.pointSize = t.fontSmall;
    return f;
}

// 竖排文字：与 PipeUI 的 DockAutoHideSideBar 一致 —— 真转 -90°，字头朝左、自下而上读。
// 用 Canvas 的 TextVertical：栅格化阶段就按竖排布点（早先是 TextRotate90 旋转整行，
// 字距与基线在 90° 下会有半像素抖动；一码点一行的假竖排又顶不住长标题）。
void drawVerticalText(Canvas& c, const Rect& box, const std::string& utf8, const Color& color, const FontSpec& f) {
    c.setFont(f);
    c.drawText(box, utf8, color,
               AlignHCenter | AlignVCenter | TextEllipsis | TextClip | TextVertical);
}

// 弹出层标题条右侧的两个键（与 PipeUI 的 flyout 头一致）：停靠回容器 / 关闭浮出。
Rect flyoutButtonRect(const Widget* w, bool closeButton) {
    const int side = w->dp(22);
    const int gap = w->dp(4);
    const int x = closeButton ? w->width() - side - gap : w->width() - side * 2 - gap * 2;
    return Rect(x, w->dp(3), side, side);
}

// 与标题带同一套笔与几何：路径照搬 PipeUI（dock_back / close）
void drawFlyoutGlyph(const Widget* w, Canvas& c, IconId id, const Rect& r, const Color& fg) {
    const int side = std::max(8, std::min(w->dp(12), std::min(r.w, r.h)));
    const int x0 = r.x + (r.w - side) / 2;
    const int y0 = r.y + (r.h - side) / 2;
    const float stroke = id == IconId::DockBack ? std::max(1.f, static_cast<float>(side) / 12.f)
                                                : std::max(1.5f, static_cast<float>(side) * 0.09f);
    if (PathRef g = iconGeometry(id, side, stroke)) c.fillPath(g, Point(float(x0), float(y0)), fg);
}

}  // namespace

// ================================================================ DockAutoHideBar

DockAutoHideBar::DockAutoHideBar(DockManager* manager, DockSide side, Widget* parent)
    : Widget(parent), manager_(manager), side_(side) {
    setCursor(CursorShape::Arrow);
    setVisible(false);
}

int DockAutoHideBar::extent() const { return dp(kBarExtent); }

void DockAutoHideBar::addDock(DockWidget* dock) {
    if (!dock) return;
    if (hasDock(dock)) return;
    docks_.push_back(dock);
    setVisible(!docks_.empty());
    update();
}

void DockAutoHideBar::removeDock(DockWidget* dock) {
    const auto it = std::find(docks_.begin(), docks_.end(), dock);
    if (it == docks_.end()) return;
    docks_.erase(it);
    if (hover_ >= static_cast<int>(docks_.size())) hover_ = -1;
    setVisible(!docks_.empty());
    update();
}

bool DockAutoHideBar::hasDock(const DockWidget* dock) const {
    return std::find(docks_.begin(), docks_.end(), dock) != docks_.end();
}

Rect DockAutoHideBar::tabRect(int index) const {
    if (index < 0 || index >= static_cast<int>(docks_.size())) return Rect();
    const int step = dp(kTabExtent);
    if (side_ == DockSide::Left || side_ == DockSide::Right) {
        return Rect(0, index * step, width(), step);
    }
    return Rect(index * step, 0, step, height());
}

int DockAutoHideBar::tabAt(const Point& p) const {
    for (int i = 0; i < static_cast<int>(docks_.size()); ++i) {
        if (tabRect(i).contains(p)) return i;
    }
    return -1;
}

Size DockAutoHideBar::sizeHint() const {
    const int want = static_cast<int>(docks_.size()) * dp(kTabExtent);
    if (side_ == DockSide::Left || side_ == DockSide::Right) return Size(dp(kBarExtent), want);
    return Size(want, dp(kBarExtent));
}

Size DockAutoHideBar::minimumSizeHint() const {
    if (side_ == DockSide::Left || side_ == DockSide::Right) return Size(dp(kBarExtent), 0);
    return Size(0, dp(kBarExtent));
}

void DockAutoHideBar::paint(Canvas& c) {
    const Theme& t = theme();
    c.fillRect(rect(), t.surfaceAlt);
    // 与容器之间的分界
    if (side_ == DockSide::Left) c.fillRect(Rect(width() - 1, 0, 1, height()), t.border);
    else if (side_ == DockSide::Right) c.fillRect(Rect(0, 0, 1, height()), t.border);
    else if (side_ == DockSide::Top) c.fillRect(Rect(0, height() - 1, width(), 1), t.border);
    else c.fillRect(Rect(0, 0, width(), 1), t.border);

    const FontSpec f = barFont(t);
    for (int i = 0; i < static_cast<int>(docks_.size()); ++i) {
        const Rect r = tabRect(i);
        if (i == hover_) c.fillRoundRect(Rect(r.x + dp(2), r.y + dp(2), r.w - dp(4), r.h - dp(4)),
                                         dp(t.radiusSmall), t.controlHover);
        DockWidget* d = docks_[static_cast<size_t>(i)];
        if (!d) continue;
        drawVerticalText(c, Rect(r.x + dp(2), r.y + dp(6), r.w - dp(4), r.h - dp(12)), d->title(),
                         i == hover_ ? t.textPrimary : t.textSecondary, f);
        if (i + 1 < static_cast<int>(docks_.size())) {
            if (side_ == DockSide::Left || side_ == DockSide::Right)
                c.fillRect(Rect(r.x + dp(6), r.y + r.h - 1, r.w - dp(12), 1), t.border);
            else
                c.fillRect(Rect(r.x + r.w - 1, r.y + dp(6), 1, r.h - dp(12)), t.border);
        }
    }
}

bool DockAutoHideBar::mousePressEvent(MouseEvent& e) {
    if (e.button() != MouseButton::Left) return false;
    const int i = tabAt(e.pos());
    if (i < 0) return false;
    e.accept();
    activated.emit(docks_[static_cast<size_t>(i)]);
    return true;
}

bool DockAutoHideBar::mouseMoveEvent(MouseEvent& e) {
    const int i = tabAt(e.pos());
    if (i != hover_) {
        hover_ = i;
        update();
    }
    return i >= 0;
}

void DockAutoHideBar::leaveEvent() {
    if (hover_ != -1) {
        hover_ = -1;
        update();
    }
}

// ================================================================ DockFlyout

DockFlyout::DockFlyout(DockManager* manager, DockSide side, DockWidget* dock)
    : Widget(nullptr), manager_(manager), side_(side), dock_(dock) {
    setAnimated(true);
    setCursor(CursorShape::Arrow);
    if (dock_) {
        addChild(dock_);
        dock_->setVisible(true);
    }
}

DockFlyout::~DockFlyout() = default;

void DockFlyout::open(const Rect& clientRect, const Rect& barRect) {
    const int w = dp(300);
    const int h = dp(360);
    Rect g;
    switch (side_) {
    case DockSide::Left:
        g = Rect(barRect.x + barRect.w, barRect.y, w, std::max(dp(160), clientRect.h - barRect.y));
        break;
    case DockSide::Right:
        g = Rect(barRect.x - w, barRect.y, w, std::max(dp(160), clientRect.h - barRect.y));
        break;
    case DockSide::Top:
        g = Rect(barRect.x, barRect.y + barRect.h, std::max(dp(160), clientRect.w - barRect.x), h);
        break;
    default:
        g = Rect(barRect.x, barRect.y - h, std::max(dp(160), clientRect.w - barRect.x), h);
        break;
    }
    // 夹回客户区
    g.x = std::clamp(g.x, 0, std::max(0, clientRect.w - dp(80)));
    g.y = std::clamp(g.y, 0, std::max(0, clientRect.h - dp(80)));
    setGeometry(g);
    if (dock_) dock_->setGeometry(Rect(0, dp(28), g.w, std::max(0, g.h - dp(28))));
    enter01_ = 0.f;
    setAnimated(true);
    update();
}

void DockFlyout::close() {
    if (closing_) return;
    closing_ = true;
    if (Window* w = window()) {
        if (w->hasOverlay(this)) {
            w->closeOverlay(this);
            return;
        }
    }
    // 没有挂成浮层（不该发生）：直接从父控件摘掉
    if (dock_) dock_->setVisible(false);
    if (parent()) parent()->releaseChild(this);
}

void DockFlyout::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    if (dock_) {
        dock_->setGeometry(Rect(0, dp(28), width(), std::max(0, height() - dp(28))));
        dock_->updateGeometry();
    }
}

void DockFlyout::paint(Canvas& c) {
    const Theme& t = theme();
    const float k = std::clamp(enter01_, 0.f, 1.f);
    Color bg = t.surface;
    bg.a = static_cast<uint8_t>(static_cast<float>(bg.a) * k);
    c.fillRect(rect(), bg);
    c.strokeRoundRect(Rect(0, 0, width(), height()), 0, t.borderStrong, 1);

    // 顶部小标题条：标题 + 停靠回容器 / 关闭浮出（与 PipeUI 的 flyout 头同两个键）
    const Rect head(0, 0, width(), dp(28));
    c.fillRect(head, t.surfaceAlt);
    c.fillRect(Rect(0, head.h - 1, width(), 1), t.border);
    c.setFont(barFont(t));
    c.drawText(Rect(dp(10), 0, std::max(1, width() - dp(56)), head.h), dock_ ? dock_->title() : std::string(),
               t.textPrimary, AlignLeft | AlignVCenter | TextEllipsis);

    drawFlyoutGlyph(this, c, IconId::DockBack, flyoutButtonRect(this, false), t.textSecondary);
    drawFlyoutGlyph(this, c, IconId::Close, flyoutButtonRect(this, true), t.textSecondary);
}

bool DockFlyout::mousePressEvent(MouseEvent& e) {
    if (e.button() != MouseButton::Left) return false;
    // 停靠回容器：取消自动隐藏，面板停回原来的容器位置
    if (flyoutButtonRect(this, false).contains(e.pos())) {
        if (manager_ && dock_) manager_->setDockWidgetAutoHidden(dock_, false);
        e.accept();
        return true;
    }
    // 关闭：只收掉这扇浮出，面板继续留在侧栏里（与 Esc 同义）
    if (flyoutButtonRect(this, true).contains(e.pos())) {
        close();
        e.accept();
        return true;
    }
    return false;
}

bool DockFlyout::mouseMoveEvent(MouseEvent& e) {
    (void)e;
    return false;
}

bool DockFlyout::keyPressEvent(KeyEvent& e) {
    if (e.key() == Key_Escape) {
        close();
        e.accept();
        return true;
    }
    return false;
}

bool DockFlyout::animate(double dtMs) {
    if (enter01_ >= 1.f) {
        setAnimated(false);
        return false;
    }
    enter01_ = std::min(1.f, enter01_ + static_cast<float>(dtMs) / 120.f);
    update();
    return true;
}

}  // namespace nui
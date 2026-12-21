#include "nakedui/widgets/dockautohide.h"

#include "nakedui/graphics/canvas.h"
#include "nakedui/core/visual.h"
#include "nakedui/graphics/font.h"
#include "nakedui/graphics/icon.h"
#include "dockpaint.h"
#include "nakedui/widgets/dockarea.h"
#include "nakedui/widgets/dockmanager.h"
#include "nakedui/widgets/dockwidget.h"
#include "nakedui/core/window.h"

#include "platform/platform.h"
#include "../motion_util.h"

#include <algorithm>
#include <cmath>

namespace nui {
namespace {

// 收起条上一格的三段尺寸：图标方框 / 图标与文字的缝 / 两端与两侧的内缩。
// 三个数在 cellExtent() 和 paint() 里必须用同一份，否则"量出来的格"和"画出来的内容"
// 对不上，就会出现图标不居中、图标和文字之间空一大截。
constexpr int kBarPad = 6;     // 条宽方向（自由轴）两侧内缩
constexpr int kCellEnd = 4;    // 长度方向两端内缩
constexpr int kIconBox = 16;   // 图标方框边长
constexpr int kIconGapV = 2;   // 竖排：图标与文字的缝（文字块自带行首空白，这里压到视觉上正好）
constexpr int kIconGapH = 5;   // 横排：图标与文字的缝
constexpr int kIconInk = 14;   // 图标墨迹目标边长
constexpr int kRailButtonInset = 3;  // 收起条按钮四周留白（dp），给 hover 光晕留间隙

bool sideIsVertical(DockSide side) {
    return side == DockSide::Left || side == DockSide::Right;
}

FontSpec labelFont(const Theme& theme) {
    return {theme.fontFamily, theme.fontSmall, false};
}

// 图标在 24 栅格里的落位并不统一：`iconGeometry` 只对"纯 path 画出来"的图标做了
// 墨迹居中，搬家自 PipeDraw 的那批（fromGlyph）保留原始栅格坐标，栅格里的留白一偏，
// 画到收起条这种窄条上就明显不居中。所以这里自己量一次墨迹框（几何点集极值，
// strokeToFill 已经把描边外扩算进点里了），再按墨迹中心对上方框中心。
// 缓存与 iconGeometry 同域：只在 UI 线程（录制阶段）访问。
Rect iconInkBox(IconId id, int size) {
    struct Entry {
        int id;
        int size;
        Rect box;
    };
    static std::vector<Entry> cache;
    for (const Entry& e : cache) if (e.id == static_cast<int>(id) && e.size == size) return e.box;
    Rect out;
    if (PathRef path = iconGeometry(id, size, std::max(1.f, size / 12.f))) {
        if (!path->pts.empty()) {
            float x0 = path->pts[0].x, x1 = x0;
            float y0 = path->pts[0].y, y1 = y0;
            for (const PointF& p : path->pts) {
                x0 = std::min(x0, p.x);
                x1 = std::max(x1, p.x);
                y0 = std::min(y0, p.y);
                y1 = std::max(y1, p.y);
            }
            out = Rect(static_cast<int>(std::floor(x0)), static_cast<int>(std::floor(y0)),
                       static_cast<int>(std::ceil(x1 - x0)), static_cast<int>(std::ceil(y1 - y0)));
        }
    }
    cache.push_back({static_cast<int>(id), size, out});
    return out;
}

void paintIcon(Canvas& c, IconId icon, const Rect& box, int size, Color color) {
    PathRef path = iconGeometry(icon, size, std::max(1.f, size / 12.f));
    if (!path) return;
    const Rect ink = iconInkBox(icon, size);
    float dx = box.x + box.w * 0.5f;
    float dy = box.y + box.h * 0.5f;
    if (!ink.isEmpty()) {
        dx -= ink.x + ink.w * 0.5f;
        dy -= ink.y + ink.h * 0.5f;
    }
    c.fillPath(path, Point(static_cast<int>(std::lround(dx)), static_cast<int>(std::lround(dy))), color);
}

Rect headerButton(const Widget& widget, bool close) {
    const int size = widget.dp(22);
    const int right = widget.width() - widget.dp(5);
    return Rect(right - size * (close ? 1 : 2) - (close ? 0 : widget.dp(4)), widget.dp(4), size, size);
}

// 竖排文字（TextRotate90）是"整段绕矩形中心转"，但字形块在字身盒里（基线上方 ascent、
// 下方 descent），墨迹块心比矩形中心偏 (descent - ascent)/2 —— 直接用居中矩形，字会偏前
// 半个字身（实测 9pt 下偏 4~5px）。这里把矩形中心后移同样的量补回来。
int rotateCenterShift(const Font& font) {
    FontEngine* fe = fontEngine();
    const int asc = fe ? fe->ascent(font.id()) : 0;
    const int lh = font.lineHeight();
    if (asc <= 0 || lh <= 0) return 0;
    return (asc - std::max(0, lh - asc)) / 2;
}

} // namespace

DockAutoHideBar::DockAutoHideBar(DockManager* manager, DockSide side, Widget* parent)
    : Widget(parent), manager_(manager), side_(side) {
    setVisible(false);
}

void DockAutoHideBar::addDock(DockWidget* dock) {
    if (!dock || hasDock(dock)) return;
    docks_.push_back(dock);
    cells_.push_back(dock);
    setVisible(true);
    update();
}

void DockAutoHideBar::removeDock(DockWidget* dock) {
    std::erase(docks_, dock);
    std::erase(cells_, dock);
    hover_ = -1;
    setVisible(!cells_.empty());
    update();
}

bool DockAutoHideBar::hasDock(const DockWidget* dock) const {
    return std::ranges::find(docks_, dock) != docks_.end();
}

void DockAutoHideBar::setAreas(std::vector<DockArea*> areas, DockAutoHideTabMode mode,
                              DockAutoHideLabelMode label, DockAutoHideTabOrientation orientation) {
    docks_.clear();
    cells_.clear();
    for (DockArea* area : areas) {
        docks_.insert(docks_.end(), area->docks().begin(), area->docks().end());
        if (mode == DockAutoHideTabMode::DockTabs) {
            cells_.insert(cells_.end(), area->docks().begin(), area->docks().end());
        } else if (auto* active = area->currentDock()) {
            cells_.push_back(active);
        }
    }
    labelMode_ = label;
    orientation_ = orientation;
    hover_ = -1;
    if (std::ranges::find(cells_, active_) == cells_.end()) active_ = nullptr;
    setVisible(!cells_.empty());
    update();
}

void DockAutoHideBar::setActiveDock(DockWidget* dock) {
    if (active_ == dock) return;
    active_ = dock;
    update();
}

bool DockAutoHideBar::rotated() const {
    return orientation_ == DockAutoHideTabOrientation::Vertical ||
           (orientation_ == DockAutoHideTabOrientation::FollowSide && sideIsVertical(side_));
}

int DockAutoHideBar::extent() const {
    if (rotated() == sideIsVertical(side_)) return dp(28);
    int widest = dp(28);
    for (int i = 0; i < cellCount(); ++i) widest = std::max(widest, cellExtent(i));
    return widest;
}

int DockAutoHideBar::cellExtent(int index) const {
    DockWidget* dock = cells_[index];
    const bool icon = labelMode_ != DockAutoHideLabelMode::TextOnly && dock->icon() != 0;
    const bool label = labelMode_ != DockAutoHideLabelMode::IconOnly;
    const int text = label ? measureTextStandalone(dock->title(), labelFont(theme()), scaleFactor()).w : 0;
    const int gap = rotated() ? dp(kIconGapV) : dp(kIconGapH);
    // 长度 = 两端内缩 + 图标方框 + 缝 + 文字（竖排时文字宽度就是条上的长度）。
    // 末尾留余量：measureTextStandalone 给的是纯步进，排版按字形取整落笔会再占几个像素，
    // 贴着量出来的宽度会触发"省略号吃光"（横条上直接显示成 图…）。竖排空一行无所谓，
    // 横排要留够，否则四个字的标题会被裁字。
    const int slack = rotated() ? dp(2) : dp(6);
    const int length = dp(kCellEnd) * 2 + (icon ? dp(kIconBox) : 0) + (icon && label ? gap : 0) + text +
                       (label ? slack : 0);
    return std::clamp(length, dp(28), dp(160));
}

Rect DockAutoHideBar::tabRect(int index) const {
    if (index < 0 || index >= cellCount()) return {};
    const bool vertical = sideIsVertical(side_);
    const bool along = vertical == rotated();
    int start = 0;
    for (int i = 0; i < index; ++i) start += along ? cellExtent(i) : dp(28);
    const int length = along ? cellExtent(index) : dp(28);
    return vertical ? Rect(0, start, width(), length) : Rect(start, 0, length, height());
}

int DockAutoHideBar::tabAt(const Point& p) const {
    for (int i = 0; i < cellCount(); ++i) if (tabRect(i).contains(p)) return i;
    return -1;
}

DockArea* DockAutoHideBar::areaAt(int cell) const {
    return cell >= 0 && cell < cellCount() ? cells_[cell]->area() : nullptr;
}

void DockAutoHideBar::setDropMarker(int cell, bool insertion) {
    if (dropCell_ == cell && insertMarker_ == insertion) return;
    dropCell_ = cell;
    insertMarker_ = insertion;
    update();
}

Size DockAutoHideBar::sizeHint() const {
    const Rect last = tabRect(cellCount() - 1);
    return sideIsVertical(side_) ? Size(extent(), last.y + last.h) : Size(last.x + last.w, extent());
}

Size DockAutoHideBar::minimumSizeHint() const {
    return sideIsVertical(side_) ? Size(extent(), 0) : Size(0, extent());
}

void DockAutoHideBar::paint(Canvas& c) {
    const auto& t = theme();
    const DockStyle& ds = detail::dockStyleOf(*this);
    const bool vertical = sideIsVertical(side_);
    if (ds.railShape) {
        VisualState vs;
        vs.enabled = isEnabled();
        ds.railShape.call(c, rect(), vs);
    } else {
        c.fillRect(rect(), ds.railBg);
    }
    if (vertical) c.fillRect(Rect(side_ == DockSide::Left ? width() - 1 : 0, 0, 1, height()), ds.railEdge);
    else c.fillRect(Rect(0, side_ == DockSide::Top ? height() - 1 : 0, width(), 1), ds.railEdge);

    c.setFont(labelFont(t));
    for (int i = 0; i < cellCount(); ++i) {
        const Rect cell = tabRect(i);
        const Rect cellButton = cell.adjusted(dp(kRailButtonInset), dp(kRailButtonInset),
                                              dp(kRailButtonInset), dp(kRailButtonInset));
        const float level = cells_[i] == active_ || (i == dropCell_ && !insertMarker_) ? 1.f :
                            i == lastHover_ ? hover01_ : 0.f;
        if (level > 0.f) {
            const SurfaceGeometry g = makeSurfaceGeometry(cellButton, 4, 0, false, c.scaleFactor());
            c.fillRoundRect(g.fill, g.fillRadius, ds.railCellHover.withAlpha(int(level * ds.railCellHover.a)));
        }
        const auto* page = cells_[i];
        const bool showIcon = labelMode_ != DockAutoHideLabelMode::TextOnly && page->icon() != 0;
        const bool showText = labelMode_ != DockAutoHideLabelMode::IconOnly;
        // 内容盒：两侧各内缩 kBarPad（竖排时就是条宽方向），两端各内缩 kCellEnd。
        // 注意 Rect::adjusted 的三、四两个参数是"从右边/下边再往里收多少"，收边要给正数。
        Rect content = cell.adjusted(dp(kBarPad), dp(kCellEnd), dp(kBarPad), dp(kCellEnd));
        if (rotated()) {
            // 竖排：图标占满条宽、贴格子顶端，下面留固定一条缝再排文字。
            // 格子长度按"两端内缩 + 图标方框 + 缝 + 文字"量出来，所以这里不需要再靠
            // 居中去凑，图标和文字之间的间距就是 iconGap()。
            if (showIcon) {
                paintIcon(c, static_cast<IconId>(page->icon()),
                          Rect(content.x, content.y, content.w, dp(kIconBox)), dp(kIconInk), ds.railIcon);
                content.y += dp(kIconBox) + dp(kIconGapV);
                content.h -= dp(kIconBox) + dp(kIconGapV);
            }
            if (showText && !content.isEmpty()) {
                c.save();
                c.clipRect(content);
                Rect text = content;
                text.x += rotateCenterShift(Font(labelFont(t), scaleFactor()));
                c.drawText(text, page->title(), ds.railText,
                           AlignHCenter | AlignVCenter | TextEllipsis | TextRotate90);
                c.restore();
            }
        } else {
            // 横排（上/下边条）：图标贴左，文字从图标右边紧接开始
            if (showIcon) {
                paintIcon(c, static_cast<IconId>(page->icon()),
                          Rect(content.x, content.y, dp(kIconBox), content.h), dp(kIconInk), ds.railIcon);
                content.x += dp(kIconBox) + dp(kIconGapH);
                content.w -= dp(kIconBox) + dp(kIconGapH);
            }
            if (showText && !content.isEmpty()) {
                c.drawText(content, page->title(), ds.railText,
                           AlignLeft | AlignVCenter | TextEllipsis | TextClip);
            }
        }
    }
    if (dropCell_ >= 0 && insertMarker_) {
        const Rect reference = tabRect(std::min(dropCell_, cellCount() - 1));
        const int offset = dropCell_ < cellCount() ? (vertical ? reference.y : reference.x)
            : (vertical ? reference.y + reference.h : reference.x + reference.w);
        c.fillRect(vertical ? Rect(0, offset, width(), dp(2)) : Rect(offset, 0, dp(2), height()), ds.railActiveBar);
    }
}

bool DockAutoHideBar::mousePressEvent(MouseEvent& e) {
    const int index = tabAt(e.pos());
    if (e.button() != MouseButton::Left || index < 0) return false;
    activated.emit(cells_[index]);
    e.accept();
    return true;
}

bool DockAutoHideBar::mouseDoubleClickEvent(MouseEvent& e) {
    DockArea* area = areaAt(tabAt(e.pos()));
    if (e.button() != MouseButton::Left || !area) return false;
    manager_->restoreAutoHideDockArea(area);
    return true;
}

bool DockAutoHideBar::mouseMoveEvent(MouseEvent& e) {
    const int index = tabAt(e.pos());
    if (index != hover_) {
        hover_ = index;
        if (index >= 0) lastHover_ = index;
        detail::animate01(this, hover01_, index >= 0, Motion{theme().motionFastMs, ease::outCubic()});
        setToolTip(index >= 0 ? cells_[index]->title() : std::string{});
        if (index >= 0 && !manager_->isDragging() && !detail::platformLeftButtonDown()) activated.emit(cells_[index]);
        update();
    }
    return index >= 0;
}

void DockAutoHideBar::leaveEvent() {
    hover_ = -1;
    detail::animate01(this, hover01_, false, Motion{theme().motionFastMs, ease::outCubic()});
    update();
}

bool DockAutoHideBar::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled()) return false;
    int idx = hover_;
    if (idx < 0 && hover01_ > 0.001f) idx = lastHover_;
    if (idx < 0 || idx >= cellCount()) return false;
    const Color glow = theme().focusRing;
    if (glow.a <= 0) return false;
    const Rect r = tabRect(idx).adjusted(dp(kRailButtonInset), dp(kRailButtonInset),
                                                          dp(kRailButtonInset), dp(kRailButtonInset));
    if (r.isEmpty()) return false;
    const SurfaceGeometry g = makeSurfaceGeometry(r, 4, 0, false, scaleFactor());
    out.rect = g.outer;
    out.radius = g.glowRadius;
    out.color = glow;
    out.strength = std::min(0.45f * hover01_, 0.95f);
    return out.strength > 0.001f;
}

DockFlyout::DockFlyout(DockManager* manager, DockSide side, DockWidget* dock)
    : manager_(manager), side_(side), directDock_(dock) {
    if (dock) addChild(dock);
}

DockFlyout::DockFlyout(DockManager* manager, DockSide side, DockArea* area, bool single)
    : manager_(manager), side_(side), area_(area), single_(single), titleWasVisible_(area->titleBar()->isVisible()) {
    addChild(area);
    area->setVisible(true);
    if (single_) area->setTitleBarVisible(false);
}

DockFlyout::~DockFlyout() {
    if (manager_ && manager_->flyout_ == this) {
        manager_->flyout_ = nullptr;
        manager_->expandedArea_ = nullptr;
        manager_->autoHideTimer_.stop();
        if (area_) {
            DockArea* area = area_;
            detachArea();
            area->setParent(manager_);
            area->setVisible(false);
        }
    }
}

DockWidget* DockFlyout::dock() const {
    return area_ ? area_->currentDock() : directDock_;
}

void DockFlyout::detachArea() {
    if (!area_) return;
    area_->setTitleBarVisible(titleWasVisible_);
    area_->setParent(nullptr);
    area_ = nullptr;
}

bool DockFlyout::vertical() const { return sideIsVertical(side_); }

// 滑动入场的第 progress 帧：0 = 整份藏在窗口外，1 = 正好落在 target_ 上。
// 注意：收边条的弹出层**默认不走**入场动画（见 setEnterAnimation），因为它的落点是
// 容器区（收边条右边一格），从窗口外滑进来必然要横穿收边条那一条：横穿的这几帧里
// 竖条被面板压住、悬停高亮又被 leaveEvent 抹掉，看起来就是"鼠标一放上去竖条闪一下"。
// 动画本体留着（外壳参数化），要动效时再开。
Rect DockFlyout::frameFor(float progress) const {
    const int offset = static_cast<int>((1.f - progress) * (vertical() ? target_.w : target_.h));
    Rect frame = target_;
    if (side_ == DockSide::Left) frame.x -= offset;
    else if (side_ == DockSide::Right) frame.x += offset;
    else if (side_ == DockSide::Top) frame.y -= offset;
    else frame.y += offset;
    return frame;
}

void DockFlyout::position(const Rect& container, int extent) {
    const int limit = vertical() ? container.w : container.h;
    const int size = std::clamp(dp(extent), 0, std::max(0, limit - dp(40)));
    target_ = container;
    if (vertical()) {
        target_.w = size;
        if (side_ == DockSide::Right) target_.x += container.w - size;
    } else {
        target_.h = size;
        if (side_ == DockSide::Bottom) target_.y += container.h - size;
    }
    if (animatedIn_) {
        setGeometry(target_);
        return;
    }
    if (!enterAnimated_) {
        // 直接落位：收边条的弹出层走这条，避免滑入过程压着收边条那一条
        progress_ = 1.f;
        animatedIn_ = true;
        setGeometry(target_);
        return;
    }
    // 还没进场：直接落到滑入起点（窗口外），再打开动画。
    progress_ = 0.f;
    setGeometry(frameFor(progress_));
    setAnimated(true);
}

void DockFlyout::open(const Rect& client, const Rect& bar) {
    Rect available = client;
    switch (side_) {
    case DockSide::Left: available.x += bar.w; available.w -= bar.w; break;
    case DockSide::Right: available.w -= bar.w; break;
    case DockSide::Top: available.y += bar.h; available.h -= bar.h; break;
    case DockSide::Bottom: available.h -= bar.h; break;
    default: break;
    }
    position(available, 300);
    setVisible(true);
}

void DockFlyout::close() {
    if (manager_ && manager_->flyout_ == this) manager_->closeAutoHideFlyout();
    else setVisible(false);
}

Rect DockFlyout::resizeGrip() const {
    const int grab = dp(5);
    if (vertical()) return Rect(side_ == DockSide::Left ? width() - grab : 0, 0, grab, height());
    return Rect(0, side_ == DockSide::Top ? height() - grab : 0, width(), grab);
}

void DockFlyout::paint(Canvas& c) {
    const auto& t = theme();
    const DockStyle& ds = detail::dockStyleOf(*this);
    c.fillRect(rect(), ds.flyoutBg);
    c.strokeRect(rect(), ds.flyoutBorder, 1);
    c.fillRect(Rect(1, 1, std::max(0, width() - 2), dp(30)), ds.flyoutHeaderBg);
    c.setFont(labelFont(t));
    c.drawText(Rect(dp(8), 0, std::max(0, width() - dp(60)), dp(30)), dock() ? dock()->title() : "",
               ds.flyoutHeaderText, AlignVCenter | TextEllipsis);
    detail::paintDockButtonIcon(c, IconId::DockBack, headerButton(*this, false), ds.flyoutHeaderText);
    detail::paintDockButtonIcon(c, IconId::Close, headerButton(*this, true), ds.flyoutHeaderText);
}

void DockFlyout::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    const int border = dp(5);
    const Rect content(border, dp(30), std::max(0, width() - 2 * border), std::max(0, height() - dp(30) - border));
    if (area_) area_->setGeometry(content);
    else if (directDock_) directDock_->setGeometry(content);
}

bool DockFlyout::mousePressEvent(MouseEvent& e) {
    if (e.button() != MouseButton::Left) return false;
    if (resizable_ && resizeGrip().contains(e.pos())) {
        resizing_ = true;
        resizeStart_ = e.globalPos();
        startExtent_ = vertical() ? width() : height();
        if (Window* host = window()) host->setMouseGrab(this);
        return true;
    }
    if (headerButton(*this, false).contains(e.pos())) {
        if (area_) manager_->restoreAutoHideDockArea(area_);
        else if (directDock_) manager_->setDockWidgetAutoHidden(directDock_, false);
        return true;
    }
    if (headerButton(*this, true).contains(e.pos())) {
        const std::vector<DockWidget*> pages = single_ || !area_ ? std::vector<DockWidget*>{dock()} : area_->docks();
        close();
        for (DockWidget* page : pages) if (page && page->hasFeature(DockFeature::Closable)) page->close();
        return true;
    }
    return false;
}

bool DockFlyout::mouseMoveEvent(MouseEvent& e) {
    setCursor(resizable_ && (resizing_ || resizeGrip().contains(e.pos()))
        ? (vertical() ? CursorShape::SizeWE : CursorShape::SizeNS) : CursorShape::Arrow);
    if (!resizing_) return false;
    int delta = vertical() ? e.globalPos().x - resizeStart_.x : e.globalPos().y - resizeStart_.y;
    if (side_ == DockSide::Right || side_ == DockSide::Bottom) delta = -delta;
    manager_->resizeAutoHideFlyout(startExtent_ + delta);
    return true;
}

bool DockFlyout::mouseReleaseEvent(MouseEvent&) {
    if (!resizing_) return false;
    resizing_ = false;
    if (Window* host = window()) host->setMouseGrab(nullptr);
    return true;
}

bool DockFlyout::keyPressEvent(KeyEvent& e) {
    if (e.key() != Key_Escape) return false;
    close();
    return true;
}

bool DockFlyout::animate(double dtMs) {
    // 滑出时长/曲线走 DockStyle.flyout（默认 140ms 线性，与写死时代一致）
    const Motion m = detail::dockStyleOf(*this).flyout;
    const float ms = static_cast<float>(std::max(1, m.ms));
    progress_ = std::min(1.f, progress_ + static_cast<float>(dtMs) / ms);
    setGeometry(frameFor(m.ease(progress_)));
    animatedIn_ = progress_ >= 1.f;
    if (animatedIn_) setAnimated(false);
    return !animatedIn_;
}

} // namespace nui


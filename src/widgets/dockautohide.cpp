#include "nakedui/widgets/dockautohide.h"

#include "nakedui/canvas.h"
#include "nakedui/icon.h"
#include "dockpaint.h"
#include "nakedui/widgets/dockarea.h"
#include "nakedui/widgets/dockmanager.h"
#include "nakedui/widgets/dockwidget.h"
#include "nakedui/window.h"

#include "platform/platform.h"

#include <algorithm>
#include <cmath>

namespace nui {
namespace {

bool sideIsVertical(DockSide side) {
    return side == DockSide::Left || side == DockSide::Right;
}

FontSpec labelFont(const Theme& theme) {
    return {theme.fontFamily, theme.fontSmall, false};
}

void paintIcon(Canvas& c, IconId icon, const Rect& box, int size, Color color) {
    if (PathRef path = iconGeometry(icon, size, std::max(1.f, size / 12.f))) {
        c.fillPath(path, Point(box.x + (box.w - size) / 2, box.y + (box.h - size) / 2), color);
    }
}

Rect headerButton(const Widget& widget, bool close) {
    const int size = widget.dp(22);
    const int right = widget.width() - widget.dp(5);
    return Rect(right - size * (close ? 1 : 2) - (close ? 0 : widget.dp(4)), widget.dp(4), size, size);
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
    setVisible(!cells_.empty());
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
    return std::clamp(dp(14) + (icon ? dp(16) : 0) + (icon && label ? dp(5) : 0) + text, dp(28), dp(160));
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
    const bool vertical = sideIsVertical(side_);
    c.fillRect(rect(), t.surfaceAlt);
    if (vertical) c.fillRect(Rect(side_ == DockSide::Left ? width() - 1 : 0, 0, 1, height()), t.border);
    else c.fillRect(Rect(0, side_ == DockSide::Top ? height() - 1 : 0, width(), 1), t.border);

    c.setFont(labelFont(t));
    for (int i = 0; i < cellCount(); ++i) {
        const Rect cell = tabRect(i);
        if (i == hover_ || (i == dropCell_ && !insertMarker_)) c.fillRect(cell, t.controlHover);
        const auto* page = cells_[i];
        const bool showIcon = labelMode_ != DockAutoHideLabelMode::TextOnly && page->icon() != 0;
        const bool showText = labelMode_ != DockAutoHideLabelMode::IconOnly;
        Rect label = cell.adjusted(dp(6), dp(4), -dp(6), -dp(4));
        if (showIcon) {
            Rect icon = label;
            if (showText && rotated()) {
                icon.y = label.y + label.h - dp(16);
                icon.h = dp(16);
                label.h = std::max(0, label.h - dp(20));
            } else if (showText) {
                icon.w = dp(16);
                label.x += dp(21);
                label.w = std::max(0, label.w - dp(21));
            }
            paintIcon(c, static_cast<IconId>(page->icon()), icon, dp(14), t.textSecondary);
        }
        if (showText && !label.isEmpty()) {
            const int flags = AlignHCenter | AlignVCenter | TextEllipsis | TextClip;
            if (rotated()) {
                c.save();
                c.clipRect(label);
                c.drawText(Rect(label.x - dp(2), label.y, label.w, label.h), page->title(), t.textPrimary,
                           (flags & ~TextClip) | TextRotate90);
                c.restore();
            } else {
                c.drawText(label, page->title(), t.textPrimary, flags);
            }
        }
    }
    if (dropCell_ >= 0 && insertMarker_) {
        const Rect reference = tabRect(std::min(dropCell_, cellCount() - 1));
        const int offset = dropCell_ < cellCount() ? (vertical ? reference.y : reference.x)
            : (vertical ? reference.y + reference.h : reference.x + reference.w);
        c.fillRect(vertical ? Rect(0, offset, width(), dp(2)) : Rect(offset, 0, dp(2), height()), t.accent);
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
        setToolTip(index >= 0 ? cells_[index]->title() : std::string{});
        if (index >= 0 && !manager_->isDragging() && !detail::platformLeftButtonDown()) activated.emit(cells_[index]);
        update();
    }
    return index >= 0;
}

void DockAutoHideBar::leaveEvent() {
    hover_ = -1;
    update();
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
    if (!animatedIn_) setAnimated(true);
    setGeometry(target_);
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
    c.fillRect(rect(), t.surface);
    c.strokeRect(rect(), t.border, 1);
    c.fillRect(Rect(1, 1, std::max(0, width() - 2), dp(30)), t.surfaceAlt);
    c.setFont(labelFont(t));
    c.drawText(Rect(dp(8), 0, std::max(0, width() - dp(60)), dp(30)), dock() ? dock()->title() : "",
               t.textPrimary, AlignVCenter | TextEllipsis);
    detail::paintDockButtonIcon(c, IconId::DockBack, headerButton(*this, false), t.textPrimary);
    detail::paintDockButtonIcon(c, IconId::Close, headerButton(*this, true), t.textPrimary);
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
    progress_ = std::min(1.f, progress_ + static_cast<float>(dtMs / 140.0));
    const int offset = static_cast<int>((1.f - progress_) * (vertical() ? target_.w : target_.h));
    Rect frame = target_;
    if (side_ == DockSide::Left) frame.x -= offset;
    else if (side_ == DockSide::Right) frame.x += offset;
    else if (side_ == DockSide::Top) frame.y -= offset;
    else frame.y += offset;
    setGeometry(frame);
    animatedIn_ = progress_ >= 1.f;
    if (animatedIn_) setAnimated(false);
    return !animatedIn_;
}

} // namespace nui

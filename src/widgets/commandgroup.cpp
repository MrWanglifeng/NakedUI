#include "nakedui/widgets/commandgroup.h"

#include "nakedui/graphics/canvas.h"
#include "nakedui/core/color_util.h"
#include "nakedui/graphics/font.h"
#include "nakedui/theme/theme.h"

#include <algorithm>
#include <utility>

namespace nui {

namespace {

constexpr int kPadX = 10;      // 按钮内左右留白（dp）
constexpr int kGap = 8;        // 图标与文字之间（dp）

int clampInt(int v, int lo, int hi) { return std::max(lo, std::min(hi, v)); }

}   // namespace

CommandGroup::CommandGroup(Widget* parent) : Widget(parent) { setCursor(CursorShape::Arrow); }

CommandGroup::CommandGroup(Orientation orientation, Widget* parent) : Widget(parent), orientation_(orientation) {
    setCursor(CursorShape::Arrow);
}

// ------------------------------------------------------------------ 内容

int CommandGroup::addButton(std::string text, IconId icon) {
    Item item;
    item.text = std::move(text);
    item.icon = icon;
    items_.push_back(std::move(item));
    updateGeometry();
    update();
    return count() - 1;
}

void CommandGroup::addSeparator() {
    Item item;
    item.separator = true;
    items_.push_back(std::move(item));
    updateGeometry();
    update();
}

void CommandGroup::clearItems() {
    if (items_.empty()) return;
    items_.clear();
    current_ = -1;
    hovered_ = -1;
    pressed_ = -1;
    scrollOffset_ = 0;
    updateGeometry();
    update();
}

int CommandGroup::count() const {
    int n = 0;
    for (const Item& it : items_) {
        if (!it.separator) ++n;
    }
    return n;
}

int CommandGroup::separatorCount() const { return static_cast<int>(items_.size()) - count(); }

const CommandGroup::Item* CommandGroup::itemByButton(int button) const {
    if (button < 0) return nullptr;
    int n = 0;
    for (const Item& it : items_) {
        if (it.separator) continue;
        if (n == button) return &it;
        ++n;
    }
    return nullptr;
}

int CommandGroup::buttonIndexOf(const Item* item) const {
    if (!item) return -1;
    int n = 0;
    for (const Item& it : items_) {
        if (&it == item) return it.separator ? -1 : n;
        if (!it.separator) ++n;
    }
    return -1;
}

std::string CommandGroup::buttonText(int index) const {
    const Item* it = itemByButton(index);
    return it ? it->text : std::string();
}

IconId CommandGroup::buttonIcon(int index) const {
    const Item* it = itemByButton(index);
    return it ? it->icon : IconId::None;
}

void CommandGroup::setButtonText(int index, std::string text) {
    Item* it = const_cast<Item*>(itemByButton(index));
    if (!it || it->text == text) return;
    it->text = std::move(text);
    updateGeometry();
    update();
}

void CommandGroup::setButtonIcon(int index, IconId icon) {
    Item* it = const_cast<Item*>(itemByButton(index));
    if (!it || it->icon == icon) return;
    it->icon = icon;
    update();
}

// ------------------------------------------------------------------ 选择

void CommandGroup::setCurrentIndex(int index) {
    if (index < -1 || index >= count()) return;
    if (index == current_) return;
    current_ = index;
    update();
    currentIndexChanged.emit(current_);
}

void CommandGroup::setExclusive(bool on) {
    if (on == exclusive_) return;
    exclusive_ = on;
    if (exclusive_ && current_ < 0 && count() > 0) {
        current_ = 0;
        currentIndexChanged.emit(current_);
    }
    update();
}

// ------------------------------------------------------------------ 尺寸

void CommandGroup::setSpacing(int dpValue) {
    const int v = std::max(0, dpValue);
    if (v == spacing_) return;
    spacing_ = v;
    updateGeometry();
    update();
}

void CommandGroup::setIconSize(int dpValue) {
    const int v = std::max(0, dpValue);
    if (v == iconSize_) return;
    iconSize_ = v;
    updateGeometry();
    update();
}

void CommandGroup::setItemCornerRadius(int dpValue) {
    const int v = std::max(0, dpValue);
    if (v == itemRadius_) return;
    itemRadius_ = v;
    update();
}

void CommandGroup::setItemMinExtent(int dpValue) {
    const int v = std::max(0, dpValue);
    if (v == minExtent_) return;
    minExtent_ = v;
    updateGeometry();
    update();
}

void CommandGroup::setScrollable(bool on) {
    if (on == scrollable_) return;
    scrollable_ = on;
    clampScroll();
    updateGeometry();
    update();
}

void CommandGroup::setOrientation(Orientation o) {
    if (o == orientation_) return;
    orientation_ = o;
    scrollOffset_ = 0;
    updateGeometry();
    update();
}

// ------------------------------------------------------------------ 几何

int CommandGroup::iconPx() const {
    const int want = dp(iconSize_);
    return std::max(1, std::min(want, crossExtentPx() - dp(4)));
}

int CommandGroup::arrowExtentPx() const { return std::max(dp(12), dp(14)); }

int CommandGroup::crossExtentPx() const {
    const Rect r = rect();
    return orientation_ == Orientation::Horizontal ? r.h : r.w;
}

bool CommandGroup::textFits(int itemIndex) const {
    const Item& it = items_[static_cast<size_t>(itemIndex)];
    if (it.text.empty()) return false;
    if (orientation_ == Orientation::Horizontal) return true;   // 横向：文字占的是轴向，总能放
    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = theme().fontNormal;
    const int tw = measureTextStandalone(it.text, f, scaleFactor()).w;
    return crossExtentPx() >= tw + iconPx() + dp(kGap) + dp(kPadX) * 2;
}

int CommandGroup::itemExtentPx(int itemIndex) const {
    const Item& it = items_[static_cast<size_t>(itemIndex)];
    if (it.separator) return std::max(1, dp(1));
    const int pad = dp(kPadX);
    int extent = 0;
    if (it.icon != IconId::None) extent += iconPx();
    if (textFits(itemIndex)) {
        FontSpec f;
        f.family = theme().fontFamily;
        f.pointSize = theme().fontNormal;
        const int tw = measureTextStandalone(it.text, f, scaleFactor()).w;
        if (extent > 0) extent += dp(kGap);
        extent += tw;
    }
    if (extent == 0) extent = iconPx();
    return std::max(dp(minExtent_), extent + pad * 2);
}

int CommandGroup::totalExtentPx() const {
    int total = 0;
    for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
        total += itemExtentPx(i);
        if (i + 1 < static_cast<int>(items_.size())) total += dp(spacing_);
    }
    return total;
}

bool CommandGroup::hasOverflow() const {
    if (!scrollable_) return false;
    const Rect r = rect();
    const int full = orientation_ == Orientation::Horizontal ? r.w : r.h;
    return totalExtentPx() > full;
}

int CommandGroup::contentExtentPx() const {
    const Rect r = rect();
    const int full = orientation_ == Orientation::Horizontal ? r.w : r.h;
    if (!hasOverflow()) return full;
    return std::max(0, full - arrowExtentPx() * 2);
}

int CommandGroup::maxScrollPx() const {
    if (!hasOverflow()) return 0;
    return std::max(0, totalExtentPx() - contentExtentPx());
}

void CommandGroup::clampScroll() { scrollOffset_ = clampInt(scrollOffset_, 0, maxScrollPx()); }

Rect CommandGroup::itemRectAt(int itemIndex) const {
    const Rect r = rect();
    const int cross = orientation_ == Orientation::Horizontal ? r.h : r.w;
    const int start = hasOverflow() ? arrowExtentPx() : 0;
    int at = start - scrollOffset_;
    for (int i = 0; i < itemIndex && i < static_cast<int>(items_.size()); ++i) {
        at += itemExtentPx(i) + dp(spacing_);
    }
    const int extent = itemExtentPx(itemIndex);
    if (orientation_ == Orientation::Horizontal) return Rect(at, 0, extent, cross);
    return Rect(0, at, cross, extent);
}

Rect CommandGroup::buttonRect(int index) const {
    const Item* it = itemByButton(index);
    if (!it) return Rect();
    for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
        if (&items_[static_cast<size_t>(i)] == it) return itemRectAt(i);
    }
    return Rect();
}

int CommandGroup::buttonAt(const Point& local) const {
    int n = 0;
    for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
        const Item& it = items_[static_cast<size_t>(i)];
        if (it.separator) continue;
        if (itemRectAt(i).contains(local)) return n;
        ++n;
    }
    return -1;
}

int CommandGroup::hitArrow(const Point& local) const {
    if (!hasOverflow()) return 0;
    const Rect r = rect();
    const int a = arrowExtentPx();
    if (orientation_ == Orientation::Horizontal) {
        if (local.x < a) return -1;
        if (local.x >= r.w - a) return 1;
        return 0;
    }
    if (local.y < a) return -1;
    if (local.y >= r.h - a) return 1;
    return 0;
}

void CommandGroup::scrollBy(int px) {
    if (!hasOverflow()) return;
    const int before = scrollOffset_;
    scrollOffset_ = clampInt(scrollOffset_ + px, 0, maxScrollPx());
    if (scrollOffset_ != before) {
        hovered_ = -1;
        update();
    }
}

Size CommandGroup::sizeHint() const {
    int extent = 0;
    int cross = 0;
    for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
        extent += itemExtentPx(i);
        if (i + 1 < static_cast<int>(items_.size())) extent += dp(spacing_);
    }
    cross = std::max(dp(minExtent_), iconPx() + dp(kPadX) * 2);
    if (items_.empty()) extent = std::max(dp(60), extent);
    return orientation_ == Orientation::Horizontal ? Size(extent, cross) : Size(cross, extent);
}

Size CommandGroup::minimumSizeHint() const {
    if (scrollable_) {
        const int cross = std::max(dp(minExtent_), iconPx() + dp(kPadX) * 2);
        return orientation_ == Orientation::Horizontal ? Size(dp(40), cross) : Size(cross, dp(40));
    }
    return sizeHint();
}

void CommandGroup::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    clampScroll();
}

// ------------------------------------------------------------------ 绘制

void CommandGroup::paint(Canvas& c) {
    const Theme& t = theme();
    const Rect r = rect();
    if (r.isEmpty()) return;
    const int radius = std::max(1, dp(itemRadius_));
    const int cross = crossExtentPx();
    const int icon = iconPx();

    // ---- 1. 未选中按钮的 hover / 按下底 ----
    int n = 0;
    for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
        if (items_[static_cast<size_t>(i)].separator) continue;
        const int button = n++;
        if (button == current_ || !isEnabled()) continue;
        const Rect b = itemRectAt(i);
        if (button == pressed_) c.fillRoundRect(b, radius, t.controlPressed);
        else if (button == hovered_) c.fillRoundRect(b, radius, t.controlHover);
    }

    // ---- 2. 选中滑块（唯一的"实体"）----
    const Rect pill = buttonRect(current_);
    if (!pill.isEmpty() && isEnabled()) {
        c.fillRoundRect(pill, radius, mixColor(t.surface, t.accent, 0.22f));
    }

    // ---- 3. 图标 + 文字 ----
    FontSpec f;
    f.family = t.fontFamily;
    f.pointSize = t.fontNormal;
    c.setFont(f);
    n = 0;
    for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
        const Item& it = items_[static_cast<size_t>(i)];
        if (it.separator) continue;
        const int button = n++;
        const Rect b = itemRectAt(i);
        if (b.isEmpty()) continue;
        // 滚出可视区的按钮直接跳过
        if (orientation_ == Orientation::Horizontal) {
            if (b.right() <= 0 || b.x >= r.w) continue;
        } else {
            if (b.bottom() <= 0 || b.y >= r.h) continue;
        }

        const bool selected = (button == current_);
        const bool hot = (button == hovered_) || (button == pressed_);
        const Color textColor = !isEnabled() ? t.textDisabled
                                : selected ? t.textPrimary
                                : hot      ? t.textPrimary
                                           : t.textSecondary;
        const Color iconColor = !isEnabled() ? t.textDisabled
                                : selected ? t.accent
                                : hot      ? t.textPrimary
                                           : t.textSecondary;

        const bool withText = textFits(i);
        int content = (it.icon != IconId::None ? icon : 0);
        const int tw = withText ? measureTextStandalone(it.text, f, scaleFactor()).w : 0;
        if (withText) content += (content > 0 ? dp(kGap) : 0) + tw;

        if (orientation_ == Orientation::Horizontal) {
            int x = b.x + (b.w - content) / 2;
            if (it.icon != IconId::None) {
                const PathRef g = iconGeometry(it.icon, icon, 1.6f);
                if (g) c.fillPath(g, Point(x, b.y + (b.h - icon) / 2), iconColor);
                x += icon + (withText ? dp(kGap) : 0);
            }
            if (withText) {
                c.drawText(Rect(x, b.y, tw, b.h), it.text, textColor, AlignLeft | AlignVCenter | TextEllipsis);
            }
        } else {
            // 竖向：先竖向排列（图标在上、文字在下行不通），所以只画图标或图标 + 右侧文字
            if (withText) {
                int x = b.x + (b.w - content) / 2;
                if (it.icon != IconId::None) {
                    const PathRef g = iconGeometry(it.icon, icon, 1.6f);
                    if (g) c.fillPath(g, Point(x, b.y + (b.h - icon) / 2), iconColor);
                    x += icon + dp(kGap);
                }
                c.drawText(Rect(x, b.y, tw, b.h), it.text, textColor, AlignLeft | AlignVCenter | TextEllipsis);
            } else if (it.icon != IconId::None) {
                const PathRef g = iconGeometry(it.icon, icon, 1.6f);
                if (g) c.fillPath(g, Point(b.x + (b.w - icon) / 2, b.y + (b.h - icon) / 2), iconColor);
            } else if (!it.text.empty()) {
                c.drawText(b, it.text, textColor, AlignHCenter | AlignVCenter | TextEllipsis);
            }
        }
    }

    // ---- 4. 分割线（贯通交叉方向，两侧留出完整间距）----
    const Color line = mixColor(t.border, t.accent, 0.10f);
    const int lw = std::max(1, dp(1));
    for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
        if (!items_[static_cast<size_t>(i)].separator) continue;
        const Rect b = itemRectAt(i);
        if (orientation_ == Orientation::Horizontal) {
            c.fillRect(Rect(b.x, dp(6), lw, std::max(0, cross - dp(12))), line);
        } else {
            c.fillRect(Rect(dp(6), b.y, std::max(0, cross - dp(12)), lw), line);
        }
    }

    // ---- 5. 两头的滚动箭头 ----
    if (hasOverflow()) {
        const int a = arrowExtentPx();
        const int g = std::max(dp(8), icon / 2);
        for (int dir = -1; dir <= 1; dir += 2) {
            const bool canScroll = dir < 0 ? scrollOffset_ > 0 : scrollOffset_ < maxScrollPx();
            const Color col = !canScroll ? t.textDisabled : (hoverArrow_ == dir ? t.textPrimary : t.textSecondary);
            const IconId arrow = orientation_ == Orientation::Horizontal
                                     ? (dir < 0 ? IconId::ChevronLeft : IconId::ChevronRight)
                                     : (dir < 0 ? IconId::ChevronUp : IconId::ChevronDown);
            const PathRef path = iconGeometry(arrow, g, 1.6f);
            if (!path) continue;
            const int cx = orientation_ == Orientation::Horizontal ? (dir < 0 ? a / 2 : r.w - a / 2) : cross / 2;
            const int cy = orientation_ == Orientation::Horizontal ? cross / 2 : (dir < 0 ? a / 2 : r.h - a / 2);
            c.fillPath(path, Point(cx - g / 2, cy - g / 2), col);
        }
    }

    // ---- 6. 焦点环：只圈当前滑块 ----
    if (hasFocus() && focusVisible() && !pill.isEmpty()) {
        const int ring = std::max(1, dp(2));
        c.strokeRoundRect(Rect(pill.x, pill.y, std::max(0, pill.w - ring), std::max(0, pill.h - ring)), radius,
                          t.focusRing, ring);
    }
}

// ------------------------------------------------------------------ 交互

bool CommandGroup::mousePressEvent(MouseEvent& e) {
    if (!isEnabled()) return false;
    if (e.button() != MouseButton::Left) return false;
    setFocus();
    setFocusVisible(false);
    const int arrow = hitArrow(e.pos());
    if (arrow != 0) {
        pressedArrow_ = arrow;
        update();
        e.accept();
        return true;
    }
    const int idx = buttonAt(e.pos());
    if (idx < 0) return false;
    pressed_ = idx;
    update();
    e.accept();
    return true;
}

bool CommandGroup::mouseReleaseEvent(MouseEvent& e) {
    if (pressedArrow_ != 0) {
        const int dir = pressedArrow_;
        pressedArrow_ = 0;
        if (hitArrow(e.pos()) == dir) {
            const int page = std::max(dp(40), contentExtentPx() - dp(20));
            scrollBy(dir < 0 ? -page : page);
        }
        update();
        e.accept();
        return true;
    }
    if (pressed_ < 0) return false;
    const int was = pressed_;
    pressed_ = -1;
    if (buttonAt(e.pos()) == was) {
        buttonClicked.emit(was);
        if (exclusive_) {
            setCurrentIndex(was);
        } else {
            setCurrentIndex(was == current_ ? -1 : was);
        }
        update();
        e.accept();
        return true;
    }
    update();
    return false;
}

bool CommandGroup::mouseMoveEvent(MouseEvent& e) {
    if (!isEnabled()) return false;
    const int arrow = hitArrow(e.pos());
    const int idx = arrow != 0 ? -1 : buttonAt(e.pos());
    if (arrow != hoverArrow_ || idx != hovered_) {
        hoverArrow_ = arrow;
        hovered_ = idx;
        setCursor((idx >= 0 || arrow != 0) ? CursorShape::Hand : CursorShape::Arrow);
        update();
    }
    return false;
}

bool CommandGroup::wheelEvent(MouseEvent& e) {
    if (!hasOverflow()) return false;
    const int delta = e.wheelDelta();
    if (delta == 0) return false;
    const int step = std::max(dp(24), dp(40));
    scrollBy(delta > 0 ? -step : step);
    e.accept();
    return true;
}

void CommandGroup::leaveEvent() {
    if (hovered_ < 0 && hoverArrow_ == 0 && pressed_ < 0 && pressedArrow_ == 0) return;
    hovered_ = -1;
    hoverArrow_ = 0;
    setCursor(CursorShape::Arrow);
    update();
}

bool CommandGroup::keyPressEvent(KeyEvent& e) {
    if (!isEnabled()) return false;
    const int n = count();
    if (n == 0) return false;
    const int cur = current_ < 0 ? 0 : current_;
    const bool vertical = orientation_ == Orientation::Vertical;
    switch (e.key()) {
        case Key_Left:
            if (vertical) return false;
            setCurrentIndex(std::max(0, cur - 1));
            e.accept();
            return true;
        case Key_Right:
            if (vertical) return false;
            setCurrentIndex(std::min(n - 1, cur + 1));
            e.accept();
            return true;
        case Key_Up:
            if (!vertical) return false;
            setCurrentIndex(std::max(0, cur - 1));
            e.accept();
            return true;
        case Key_Down:
            if (!vertical) return false;
            setCurrentIndex(std::min(n - 1, cur + 1));
            e.accept();
            return true;
        case Key_Home:
            setCurrentIndex(0);
            e.accept();
            return true;
        case Key_End:
            setCurrentIndex(n - 1);
            e.accept();
            return true;
        case Key_Return:
        case Key_Space:
            if (current_ >= 0) buttonClicked.emit(current_);
            e.accept();
            return true;
        default:
            return false;
    }
}

}   // namespace nui

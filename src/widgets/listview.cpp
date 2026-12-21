#include "nakedui/widgets/listview.h"

#include <algorithm>
#include <utility>

namespace nui {

class ListView::Row final : public Widget {
public:
    explicit Row(ListView& owner) : owner_(owner) {}
    void bind(int row) {
        first_ = row * owner_.columns_;
        items.clear();
        for (int i = 0; i < owner_.columns_ && first_ + i < owner_.count_; ++i)
            items.push_back(owner_.provider_(first_ + i));
        update();
    }
    void paint(Canvas& canvas) override {
        const auto& t = theme();
        const bool icons = owner_.mode_ == Mode::Icons;
        canvas.fillRect(rect(), t.surface);
        canvas.setFont(FontSpec{t.fontFamily, t.fontSmall, false, false});
        for (int i = 0; i < static_cast<int>(items.size()); ++i) {
            const int index = first_ + i;
            const auto& item = items[i];
            const auto cell = owner_.itemRect(index).translated(0, -geometry().y);
            const bool selected = index == owner_.currentIndex();
            canvas.save();
            canvas.clipRect(cell);
            if (selected) {
                canvas.fillRect(cell, t.accent.withAlpha(38));
                canvas.fillRect(Rect{cell.x, cell.y, dp(3), cell.h}, t.accent);
            }
            else if (const auto fade = owner_.itemHover_.level(index + 1); fade > 0)
                canvas.fillRect(cell, t.accent.withAlpha(static_cast<int>(26 * fade)));
            const int padding = dp(6);
            const int size = std::min({dp(icons ? 32 : 18), cell.w, std::max(0, cell.h - 2 * padding)});
            const bool hasIcon = item.icon != IconId::None && size > 0;
            if (hasIcon) {
                const int x = cell.x + (icons ? (cell.w - size) / 2 : padding);
                const int y = cell.y + (icons ? padding : (cell.h - size) / 2);
                paintIcon(canvas, item.icon, {x, y}, size, selected ? t.accent : t.textSecondary);
            }
            const int left = !icons && hasIcon ? size + 2 * padding : padding;
            const int top = icons && hasIcon ? size + padding : 0;
            const auto label = cell.adjusted(left, top, padding, 0);
            if (!label.isEmpty())
                canvas.drawText(label, item.text, isEnabled() ? t.textPrimary : t.textSecondary,
                                (icons ? AlignHCenter : AlignLeft) | AlignVCenter);
            canvas.restore();
        }
    }
    std::vector<ListItem> items;
private:
    ListView& owner_;
    int first_ = 0;
};

ListView::ListView(Widget* parent) : VirtualList(parent) {
    setItemFactory([this] { return new Row(*this); });
    setItemBinder([](Widget* w, int row) { static_cast<Row*>(w)->bind(row); });
    reflow(false);
}

void ListView::setItems(int count, Provider provider) {
    const bool hadSelection = selected_ >= 0;
    pressed_ = selected_ = -1;
    count_ = provider ? std::max(0, count) : 0;
    provider_ = std::move(provider);
    setScrollOffset(0, 0);
    reflow(true);
    setAccessibleRows([this](int index) { return provider_(index).text; });
    if (hadSelection) currentChanged.emit(-1);
}

void ListView::setMode(Mode mode) {
    if (mode_ == mode) return;
    mode_ = mode;
    reflow(true);
}

void ListView::setItemSize(Size logical) {
    auto& size = mode_ == Mode::Icons ? iconSize_ : listSize_;
    size = {std::max(1, logical.w), std::max(1, logical.h)};
    reflow(true);
}

void ListView::setOverscan(int rows) {
    VirtualList::setOverscan(rows);
    trimUnusedRows();
}

void ListView::reflow(bool rebind) {
    itemHover_.clear(this);
    pressed_ = -1;
    const int anchor = selected_ >= 0 ? selected_ : std::max(0, rowIndexAt(scrollY())) * columns_;
    const int oldColumns = columns_;
    const auto& size = mode_ == Mode::Icons ? iconSize_ : listSize_;
    setRowHeight(std::max(1, dp(size.h)));
    // 预留滚动条会改变可用宽度。先按全宽计算，确定是否需要条带后再收窄。
    const auto layout = [&](int pixels) {
        columns_ = mode_ == Mode::Icons ? std::max(1, pixels / std::max(1, dp(size.w))) : 1;
        setItemCount(count_ / columns_ + (count_ % columns_ != 0));
    };
    layout(width());
    if (viewport().w != width()) layout(viewport().w);
    VirtualList::onViewportResized();
    if (rebind || oldColumns != columns_) refreshRows(firstVisibleRow(), lastVisibleRow() - 1);
    if (selected_ >= 0) ensureVisible(selected_);
    else if (oldColumns != columns_) setScrollOffset(0, rowOffsetOf(anchor / columns_));
    trimUnusedRows();
    update();
}

void ListView::onViewportResized() { reflow(false); }
void ListView::onScrollChanged() {
    itemHover_.clear(this);
    VirtualList::onScrollChanged();
    trimUnusedRows();
}
void ListView::refreshItems(int first, int last) {
    if (last < 0 || first > last || first >= count_) return;
    refreshRows(std::max(0, first) / columns_, std::min(last, count_ - 1) / columns_);
}

std::optional<ListItem> ListView::boundItem(int index) const {
    if (index < 0 || index >= count_) return {};
    const auto* row = static_cast<Row*>(rowWidgetOf(index / columns_));
    if (!row || index % columns_ >= static_cast<int>(row->items.size())) return {};
    return row->items[index % columns_];
}

Rect ListView::itemRect(int index) const {
    if (index < 0 || index >= count_) return {};
    const auto row = rowRectOf(index / columns_);
    const int col = index % columns_;
    const auto edge = [&](int c) { return static_cast<int>(std::int64_t(c) * row.w / columns_); };
    return {edge(col), row.y, edge(col + 1) - edge(col), row.h};
}

int ListView::itemAt(Point p) const {
    const int w = viewport().w;
    if (p.x < 0 || p.x >= w || p.y < 0 || p.y >= totalHeight()) return -1;
    const int col = static_cast<int>(((std::int64_t(p.x) + 1) * columns_ - 1) / w);
    const int index = rowIndexAt(p.y) * columns_ + col;
    return index < count_ ? index : -1;
}

bool ListView::mouseMoveEvent(MouseEvent& e) {
    itemHover_.move(this, isEnabled() ? hit(e.pos()) + 1 : 0, {theme().motionFastMs, ease::outCubic()});
    return VirtualList::mouseMoveEvent(e);
}

void ListView::leaveEvent() {
    itemHover_.move(this, 0, {theme().motionFastMs, ease::outCubic()});
    VirtualList::leaveEvent();
}

int ListView::hit(Point local) const {
    return viewport().contains(local) ? itemAt(local - childOffset()) : -1;
}

void ListView::ensureVisible(int index) {
    if (index >= 0 && index < count_) ScrollView::ensureVisible(itemRect(index));
}

std::optional<std::uint64_t> ListView::currentId() const {
    if (selected_ < 0) return {};
    if (const auto bound = boundItem(selected_)) return bound->id;
    return provider_(selected_).id;
}

void ListView::setCurrentIndex(int index, bool ensureScroll) {
    if (index < -1 || index >= count_) return;
    const bool changed = index != selected_;
    selected_ = index;
    if (ensureScroll) ensureVisible(index);
    if (changed) {
        update();
        currentChanged.emit(index);
    }
}

bool ListView::keyPressEvent(KeyEvent& e) {
    if (!isEnabled() || !count_) return false;
    const int step = std::max(1, viewport().h / rowHeight()) * columns_;
    int next = selected_;
    switch (e.key()) {
    case Key_Return:
    case Key_Space:
        if (selected_ < 0) return false;
        e.accept();
        itemActivated.emit(selected_);
        return true;
    case Key_Left: --next; break;
    case Key_Right: ++next; break;
    case Key_Up: next -= columns_; break;
    case Key_Down: next += columns_; break;
    case Key_PageUp: next -= step; break;
    case Key_PageDown: next += step; break;
    case Key_Home: next = 0; break;
    case Key_End: next = count_ - 1; break;
    default: return ScrollView::keyPressEvent(e);
    }
    if (selected_ < 0 && e.key() != Key_End && e.key() != Key_Home)
        next = std::max(0, rowIndexAt(scrollY())) * columns_;
    e.accept();
    setCurrentIndex(std::clamp(next, 0, count_ - 1));
    return true;
}

bool ListView::mousePressEvent(MouseEvent& e) {
    pressed_ = -1;
    if (!isEnabled() || e.button() != MouseButton::Left) return false;
    if (ScrollView::mousePressEvent(e)) return true;
    pressed_ = hit(e.pos());
    if (pressed_ < 0) return false;
    e.accept();
    setCurrentIndex(pressed_, false);
    return true;
}

bool ListView::mouseReleaseEvent(MouseEvent& e) {
    const int item = std::exchange(pressed_, -1);
    if (ScrollView::mouseReleaseEvent(e)) return true;
    if (!isEnabled() || item < 0 || e.button() != MouseButton::Left || hit(e.pos()) != item) return false;
    e.accept();
    itemClicked.emit(item);
    return true;
}

bool ListView::mouseDoubleClickEvent(MouseEvent& e) {
    const int item = hit(e.pos());
    if (!isEnabled() || item < 0 || e.button() != MouseButton::Left) return false;
    const auto life = guard();
    e.accept();
    setCurrentIndex(item, false);
    if (life.alive() && selected_ == item) itemActivated.emit(item);
    return true;
}

} // namespace nui

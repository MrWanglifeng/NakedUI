#include "nakedui/widgets/virtuallist.h"

#include <algorithm>

namespace nui {

void VirtualList::setAccessibleRows(std::function<std::string(int)> names) {
    accessibleRows_ = std::move(names);
    ++accessibleRevision_;
    accessibleRowsChanged.emit();
}

std::string VirtualList::accessibleRowName(int row) const {
    return accessibleRows_ && row >= 0 && row < itemCount() ? accessibleRows_(row) : std::string();
}

VirtualList::VirtualList(Widget* parent) : ScrollView(parent) {}

// ------------------------------------------------------------------ 配置

void VirtualList::setItemCount(int count) {
    count = std::max(0, count);
    if (count == itemCount_) return;
    itemCount_ = count;
    rebuildMetrics();
    if (current_ >= itemCount_) current_ = itemCount_ - 1;
    rowsDirty_ = true;
    setScrollOffset(scrollX(), scrollY());  // 行数变少后要夹回范围
    updateRows();
    update();
    if (accessibleRows_) {
        ++accessibleRevision_;
        accessibleRowsChanged.emit();
    }
}

void VirtualList::setRowHeight(int h) {
    h = std::max(1, h);
    if (h == rowH_ && !heightFn_) return;
    rowH_ = h;
    heightFn_ = nullptr;
    rebuildMetrics();
    rowsDirty_ = true;
    setScrollOffset(scrollX(), scrollY());
    updateRows();
    update();
}

void VirtualList::setRowHeightProvider(RowHeightFn fn) {
    heightFn_ = std::move(fn);
    rebuildMetrics();
    rowsDirty_ = true;
    setScrollOffset(scrollX(), scrollY());
    updateRows();
    update();
}

void VirtualList::setItemFactory(RowFactory f) {
    clearPool();
    factory_ = std::move(f);
    rowsDirty_ = true;
    updateRows();
    update();
}

void VirtualList::setItemBinder(RowBinder f) {
    binder_ = std::move(f);
    // 已绑的行按新规则重刷一遍
    for (size_t i = 0; i < bound_.size(); ++i) bound_[i] = -1;
    rowsDirty_ = true;
    updateRows();
    update();
}

void VirtualList::setOverscan(int rows) {
    rows = std::max(0, rows);
    if (rows == overscan_) return;
    overscan_ = rows;
    rowsDirty_ = true;
    updateRows();
    update();
}

void VirtualList::trimUnusedRows() {
    while (static_cast<int>(pool_.size()) > boundCount_) {
        auto* row = pool_.back();
        pool_.pop_back();
        bound_.pop_back();
        releaseChild(row);
        delete row;
    }
}

void VirtualList::clearPool() {
    for (Widget* w : pool_) {
        releaseChild(w);
        delete w;
    }
    pool_.clear();
    bound_.clear();
    boundCount_ = 0;
    first_ = last_ = 0;
}

// ------------------------------------------------------------------ 度量

void VirtualList::rebuildMetrics() {
    if (!heightFn_ || itemCount_ <= 0) {
        offsets_.clear();
        return;
    }
    // 前缀和：之后 "第几行在哪" 是二分，"总共多高" 是查表
    offsets_.assign(static_cast<size_t>(itemCount_) + 1, 0);
    int y = 0;
    for (int i = 0; i < itemCount_; ++i) {
        offsets_[static_cast<size_t>(i)] = y;
        const int h = heightFn_(i);
        y += h < 1 ? 1 : h;
    }
    offsets_[static_cast<size_t>(itemCount_)] = y;
}

int VirtualList::totalHeight() const {
    if (!offsets_.empty()) return offsets_.back();
    return itemCount_ * rowH_;
}

int VirtualList::rowOffsetOf(int index) const {
    if (index <= 0) return 0;
    if (index >= itemCount_) return totalHeight();
    if (!offsets_.empty()) return offsets_[static_cast<size_t>(index)];
    return index * rowH_;
}

int VirtualList::rowHeightOf(int index) const {
    if (!offsets_.empty()) {
        const int i = std::clamp(index, 0, std::max(0, itemCount_ - 1));
        return offsets_[static_cast<size_t>(i) + 1] - offsets_[static_cast<size_t>(i)];
    }
    return rowH_;
}

int VirtualList::rowIndexAt(int contentY) const {
    if (itemCount_ <= 0) return -1;
    if (contentY < 0) return 0;
    if (!offsets_.empty()) {
        const auto it = std::upper_bound(offsets_.begin(), offsets_.end() - 1, contentY);
        int i = static_cast<int>(it - offsets_.begin()) - 1;
        return std::clamp(i, 0, itemCount_ - 1);
    }
    return std::clamp(contentY / std::max(1, rowH_), 0, itemCount_ - 1);
}

Rect VirtualList::rowRectOf(int index) const {
    if (index < 0 || index >= itemCount_) return Rect();
    return Rect(0, rowOffsetOf(index), std::max(1, viewport().w), rowHeightOf(index));
}

Size VirtualList::contentSize() const { return Size(viewport().w, totalHeight()); }

// ------------------------------------------------------------------ 回收

Widget* VirtualList::rowWidgetOf(int index) const {
    if (index < 0) return nullptr;
    for (size_t i = 0; i < bound_.size(); ++i) {
        if (bound_[i] == index) return pool_[i];
    }
    return nullptr;
}

void VirtualList::updateRows() {
    rowsDirty_ = false;

    if (itemCount_ <= 0 || !factory_) {
        for (Widget* w : pool_) {
            if (w->isVisible()) w->setVisible(false);
        }
        for (size_t i = 0; i < bound_.size(); ++i) bound_[i] = -1;
        boundCount_ = 0;
        first_ = last_ = 0;
        return;
    }

    const Rect vp = viewport();
    // 视口覆盖的行区间 + overscan。注意这是"行号区间"，不是像素——
    // 总行数 100 万时它照样只有一屏
    int first = rowIndexAt(scrollY()) - overscan_;
    int last = rowIndexAt(scrollY() + std::max(0, vp.h - 1)) + 1 + overscan_;
    first = std::max(0, first);
    last = std::min(itemCount_, std::max(last, first + 1));
    const int need = last - first;

    while (static_cast<int>(pool_.size()) < need) {
        Widget* w = factory_();
        if (!w) break;  // 工厂没给东西，别死循环
        addChild(w);    // 所有权交给列表：列表亡则行亡
        w->setVisible(false);
        pool_.push_back(w);
        bound_.push_back(-1);
    }

    int boundCount = 0;
    for (int i = 0; i < static_cast<int>(pool_.size()); ++i) {
        Widget* w = pool_[i];
        if (i >= need) {
            if (w->isVisible()) w->setVisible(false);
            bound_[i] = -1;
            continue;
        }
        const int idx = first + i;
        if (bound_[i] != idx) {
            // 位置回收：这个控件要换成另一行的数据。
            // 先补一次 leaveEvent，让任何"悬停/按下/动画"状态自己收尾，
            // 否则滚过去之后高亮会粘在换了数据的那一行上。
            if (bound_[i] >= 0) w->leaveEvent();
            if (binder_) binder_(w, idx);
            bound_[i] = idx;
        }
        ++boundCount;
        if (!w->isVisible()) w->setVisible(true);
        w->setGeometry(Rect(0, rowOffsetOf(idx), std::max(1, vp.w), rowHeightOf(idx)));
    }

    boundCount_ = boundCount;
    first_ = first;
    last_ = last;
}

void VirtualList::refreshRows(int first, int last) {
    if (itemCount_ <= 0 || first > last) return;
    first = std::max(0, first);
    last = std::min(itemCount_ - 1, last);
    if (first > last) return;

    // 已经在 pool 里的行：就地重绑（内容变了，行高可能不变，位置不用动）
    int dirtyTop = INT32_MAX;
    int dirtyBottom = -1;
    for (int i = 0; i < static_cast<int>(pool_.size()); ++i) {
        const int idx = bound_[i];
        if (idx < first || idx > last) continue;
        if (binder_) binder_(pool_[i], idx);
        dirtyTop = std::min(dirtyTop, rowOffsetOf(idx));
        dirtyBottom = std::max(dirtyBottom, rowOffsetOf(idx) + rowHeightOf(idx));
    }

    // 变高行：区间内的行高可能变了，前缀和要重建（否则后面所有行的 y 都是错的），
    // 重建后整段重排 + 重绑，代价等同一次滚动，但不会给出错位的结果。
    if (heightFn_) {
        rebuildMetrics();
        rowsDirty_ = true;
        updateRows();
        update();
        return;
    }
    if (dirtyBottom < 0) return;   // 区间完全没被绑定（视口外），无需重画
    update(Rect(0, dirtyTop - scrollY(), width(), dirtyBottom - dirtyTop));
    // 区间外的行可能因为卷动边界变化需要重绑，交给下一帧的正常路径
    if (rowsDirty_) updateRows();
}

void VirtualList::onScrollChanged() { updateRows(); }

void VirtualList::onViewportResized() {
    rebuildMetrics();  // 变高行的行高可能跟宽度有关
    rowsDirty_ = true;
    updateRows();
}

int VirtualList::wheelStep() const { return std::max(1, rowH_ * 3); }
int VirtualList::lineStep() const { return std::max(1, rowH_); }
// 注意：滚轮实际位移在 ScrollView::wheelEvent 里按小数累积（不再丢小 delta）

void VirtualList::ensureVisible(int index) {
    if (index < 0 || index >= itemCount_) return;
    ScrollView::ensureVisible(rowRectOf(index));
}

void VirtualList::setCurrentIndex(int index, bool ensureScroll) {
    if (itemCount_ <= 0) {
        current_ = -1;
        return;
    }
    const int i = std::clamp(index, 0, itemCount_ - 1);
    const bool changed = i != current_;
    current_ = i;
    if (ensureScroll) ensureVisible(i);
    if (changed) {
        currentChanged.emit(current_);
        update();
    }
}

// ------------------------------------------------------------------ 绘制

void VirtualList::paintContent(Canvas& c, const Rect& view) {
    if (rowsDirty_) updateRows();
    paintChildrenInView(c, view, &paintedRows_);
}

Widget* VirtualList::hitTestContent(const Point& contentPos) const {
    const int idx = rowIndexAt(contentPos.y);
    if (idx < 0) return nullptr;
    Widget* w = rowWidgetOf(idx);
    if (!w || !w->isVisible()) return nullptr;
    const Rect g = w->geometry();
    if (!g.contains(contentPos)) return nullptr;
    if (Widget* deep = w->childAt(Point(contentPos.x - g.x, contentPos.y - g.y))) return deep;
    return w;
}

// ------------------------------------------------------------------ 事件

bool VirtualList::mousePressEvent(MouseEvent& e) {
    if (ScrollView::mousePressEvent(e)) return true;  // 滚动条优先，别当成点行
    if (e.button() != MouseButton::Left) return false;
    const Point p(e.pos().x + scrollX(), e.pos().y + scrollY());
    const int idx = rowIndexAt(p.y);
    if (idx < 0 || idx >= itemCount_) return false;
    if (!rowRectOf(idx).translated(-scrollX(), -scrollY()).contains(e.pos())) return false;
    pressedIndex_ = idx;
    setCurrentIndex(idx, false);
    e.accept();
    return true;
}

bool VirtualList::mouseReleaseEvent(MouseEvent& e) {
    if (ScrollView::mouseReleaseEvent(e)) return true;
    const int pressed = pressedIndex_;
    pressedIndex_ = -1;
    if (pressed < 0 || e.button() != MouseButton::Left) return false;
    const Point p(e.pos().x + scrollX(), e.pos().y + scrollY());
    const int idx = rowIndexAt(p.y);
    if (idx == pressed) {
        itemClicked.emit(idx);
        e.accept();
        return true;
    }
    return false;
}

bool VirtualList::mouseDoubleClickEvent(MouseEvent& e) {
    const Point p(e.pos().x + scrollX(), e.pos().y + scrollY());
    const int idx = rowIndexAt(p.y);
    if (idx < 0 || idx >= itemCount_) return false;
    itemActivated.emit(idx);
    e.accept();
    return true;
}

bool VirtualList::keyPressEvent(KeyEvent& e) {
    switch (e.key()) {
    case Key_Up:
        if (current_ < 0) {
            setCurrentIndex(rowIndexAt(scrollY()));
        } else {
            setCurrentIndex(current_ - 1);
        }
        e.accept();
        return true;
    case Key_Down:
        setCurrentIndex(current_ < 0 ? rowIndexAt(scrollY()) : current_ + 1);
        e.accept();
        return true;
    case Key_Home:
        setCurrentIndex(0);
        e.accept();
        return true;
    case Key_End:
        setCurrentIndex(itemCount_ - 1);
        e.accept();
        return true;
    case Key_Return:
    case Key_Space:
        if (current_ >= 0) itemActivated.emit(current_);
        e.accept();
        return true;
    default:
        break;
    }
    return ScrollView::keyPressEvent(e);  // PageUp/PageDown 等交给基类
}

} // namespace nui

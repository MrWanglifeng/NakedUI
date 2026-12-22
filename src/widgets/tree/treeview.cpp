// NakedUI - TreeView 模型投影、行几何、展开与选择
#include "nakedui/widgets/treeview.h"

#include "nakedui/widgets/lineedit.h"

#include "nakedui/core/window.h"
#include <cmath>
#include <algorithm>
#include <limits>
#include <utility>

namespace nui {

namespace {
constexpr int kMaxExtent = std::numeric_limits<int>::max() / 2;
constexpr int kMaxLogicalSize = 100000;
}

TreeView::TreeView(Widget* parent)
    : ScrollView(parent), owned_(std::make_unique<VectorTreeModel>()) {
    ordered_.changed.connect([this] { onStructureChanged(); });
    ordered_.nodeInserted.connect([this](int parentId, int index) { onChildInserted(parentId, index); });
    ordered_.nodeRemoved.connect([this](int parentId, int index) { onChildRemoved(parentId, index); });
    ordered_.nodeChanged.connect([this](int id) { onNodeChanged(id); });
    ordered_.checkChanged.connect([this](int id, bool on) { checkChanged.emit(id, on); });
    setModel(nullptr);
}

TreeView::~TreeView() = default;

void TreeView::setModel(TreeModel* model) {
    if (model == model_ || (model && model == this->model())) return;
    history_.clear();
    cancelEdit();
    resetDrag();
    clearFactoryWidgets();
    explicitWidgets_.clear();
    collapsed_.clear();
    openedLazy_.clear();
    selectionAnchor_ = 0;
    setSelection(0, {}, false);
    if (!model) {
        owned_->setCheckAggregation(checkMode_ == CheckMode::TriState);
        owned_->setAllCheckable(checkMode_ != CheckMode::None);
    }
    TreeModel* const source = model ? model : owned_.get();
    if (ordered_.sourceModel() == source) onStructureChanged();
    else {
        ++modelRevision_;
        ordered_.setSourceModel(source);
    }
    setScrollOffset(0, 0);
    refreshLayout();
}

int TreeView::addNode(int parentId, const std::string& text) {
    return insertNode(parentId, -1, text);
}

int TreeView::insertNode(int parentId, int index, const std::string& text) {
    if (!usingDefaultModel()) return 0;
    const int id = owned_->insertNode(parentId, index, text);
    if (id != 0 && checkMode_ != CheckMode::None) owned_->setCheckable(id, true);
    return id;
}

bool TreeView::removeNode(int id) { return usingDefaultModel() && owned_->removeNode(id); }

void TreeView::clear() {
    if (!usingDefaultModel()) return;
    owned_->clear();
    setScrollOffset(0, 0);
}

int TreeView::nodeCount() const { return usingDefaultModel() ? owned_->nodeCount() : 0; }
bool TreeView::contains(int id) const { return model_->contains(id); }
int TreeView::parentOf(int id) const { return model_->parentOf(id); }
int TreeView::childCount(int id) const { return model_->childCount(id); }
int TreeView::childIdAt(int id, int index) const { return model_->childAt(id, index); }

int TreeView::depthOf(int id) const {
    const int row = rowOfId(id);
    if (row >= 0) return rows_[static_cast<size_t>(row)].depth;
    int depth = 0;
    for (int parent = parentOf(id); parent != 0; parent = parentOf(parent)) ++depth;
    return depth;
}

void TreeView::setText(int id, const std::string& text, int col) {
    if (usingDefaultModel()) owned_->setText(id, text, col);
}

std::string TreeView::text(int id, int col) const {
    return std::string(model_->cellText(id, col));
}

void TreeView::setIcon(int id, IconId icon) {
    if (usingDefaultModel()) owned_->setIcon(id, icon);
}

IconId TreeView::icon(int id) const { return model_->nodeIcon(id); }

void TreeView::setData(int id, const std::string& data) {
    if (usingDefaultModel()) owned_->setData(id, data);
}

std::string TreeView::data(int id) const {
    return usingDefaultModel() ? owned_->data(id) : std::string();
}

void TreeView::setDim(int id, bool dim) {
    if (usingDefaultModel()) owned_->setDim(id, dim);
}

bool TreeView::isDim(int id) const { return model_->nodeDim(id); }

void TreeView::setCheckMode(CheckMode mode) {
    if (checkMode_ == mode) return;
    checkMode_ = mode;
    if (usingDefaultModel()) {
        owned_->setCheckAggregation(mode == CheckMode::TriState);
        owned_->setAllCheckable(mode != CheckMode::None);
    }
    refreshLayout();
}

void TreeView::setCheckState(int id, CheckState state) {
    if (!model_->checkable(id)) return;
    seedPaintCaches(id);
    if (usingDefaultModel()) {
        const int value = state == CheckState::Checked ? 1 : (state == CheckState::Partial ? 2 : 0);
        owned_->setCheckState(id, value);
    } else {
        model_->setChecked(id, state == CheckState::Checked);
    }
}

TreeView::CheckState TreeView::checkState(int id) const {
    if (!model_->checkable(id)) return CheckState::Unchecked;
    if (model_->indeterminate(id)) return CheckState::Partial;
    return model_->checked(id) ? CheckState::Checked : CheckState::Unchecked;
}

void TreeView::toggleCheck(int id) {
    if (!model_->checkable(id)) return;
    seedPaintCaches(id);
    model_->setChecked(id, checkState(id) != CheckState::Checked);
}

// 展开状态只存例外。未知子树默认收起；过滤代理要求展开的路径优先显示。
bool TreeView::isOpen(int id) const {
    return model_->wantsExpanded(id) ||
           (!collapsed_.contains(id) && (!model_->isLazy(id) || openedLazy_.contains(id)));
}

bool TreeView::isExpanded(int id) const {
    return contains(id) && model_->hasChildren(id) && isOpen(id);
}

// 分支动画的几何全部停在内容坐标系里（rowTop 是内容 y，滚动不改它），
// 所以滚动/改视口只需要按新视口重算可见高度，动画本身照走。
TreeView::Branch TreeView::branchSnapshot(int id, bool opening) const {
    Branch next;
    const int row = rowOfId(id);
    if (row < 0) return next;
    const Rect view = contentViewport();
    const int end = subtreeEnd(row);
    next.top = rowTop(row + 1);
    next.height = rowTop(end) - next.top;
    if (next.height <= 0 || next.top >= view.bottom()) return next;
    next.extent = std::min(next.height, view.bottom() - next.top);
    next.id = id;
    next.parent = row;
    next.opening = opening;
    next.tail = opening ? end : row + 1;
    if (!opening) {
        // 收起前把要退场的子行几何一次性抄下来：结构一改，这些行就从 rows_ 里没了。
        const auto widths = columnWidths();
        for (int i = row + 1; i < end && rowTop(i) < view.bottom(); ++i)
            next.children.emplace_back(idAtRow(i), geomOfRow(i, widths, viewport().w));
    }
    return next;
}

void TreeView::resetBranch() {
    anim::stopTransition(this, &reveal_);
    branch_ = {};
    branchPainted_ = false;
}

void TreeView::cancelBranch() {
    if (!branch_.id) return;
    if (!branchPainted_) {
        // 起步第一帧里来的结构/布局抖动：几何还能用，重锚让动画活下来。
        reanchorBranch();
        return;
    }
    resetBranch();
}

void TreeView::reanchorBranch() {
    if (!branch_.id) return;
    const Rect view = contentViewport();
    const int visible = std::max(0, view.bottom() - branch_.top);
    branch_.extent = std::min(branch_.height, visible);
    if (branch_.extent <= 0) {
        // 整个分支滚出视口：留着几何会让 treePoint 把命中区算错。
        // 丢掉几何但保留 reveal_ 的 tween，让它自己走完（onFinished 会再清一次）。
        branch_ = {};
        branchPainted_ = false;
        return;
    }
    // 收起中的子行一旦从 rows_ 里消失就定位不回来了（行的位置没有变，抄下来的几何仍然有效），
    // 还在 rows_ 里的按当前行位置修正，避免同一帧里插入/删除行把退场子行画错位置。
    if (!branch_.opening) {
        const auto widths = columnWidths();
        for (auto& [id, geom] : branch_.children) {
            const int row = rowOfId(id);
            if (row >= 0) geom = geomOfRow(row, widths, viewport().w);
        }
    }
}

void TreeView::seedPaintCaches(int id) {
    if (!chevronAnim01_.contains(id) && model_->hasChildren(id))
        chevronAnim01_.emplace(id, isOpen(id) ? 1.f : 0.f);
    if (!checkAnim01_.contains(id) && checkMode_ != CheckMode::None && model_->checkable(id))
        checkAnim01_.emplace(id, checkState(id) == CheckState::Unchecked ? 0.f : 1.f);
}

int TreeView::revealedHeight() const {
    return static_cast<int>(std::lround(branch_.extent * static_cast<double>(std::clamp(reveal_, 0.f, 1.f))));
}

Point TreeView::treePoint(Point local) const {
    auto p = toContent(local);
    if (branch_.id && p.y >= branch_.top) {
        const int h = revealedHeight();
        if (p.y < branch_.top + h) {
            if (!branch_.opening) p.y = -1;  // 退场的子行已不参与交互
        } else p.y += (branch_.opening ? branch_.height : 0) - h;
    }
    return p;
}

void TreeView::setExpanded(int id, bool on) {
    if (!contains(id) || (!on && model_->wantsExpanded(id)) || on == isOpen(id)) return;
    const float from = branch_.id == id ? reveal_ : (on ? 0.f : 1.f);
    resetBranch();
    const auto motion = style().expand;
    const auto view = contentViewport();
    // 动画不再要求「已经挂在显示的窗口上」：tween 走全局动画表，没窗口时推进无害，
    // 等控件挂进窗口正好接上。还能不能画出来由几何决定（行是否落在视口里）。
    const bool animate = motion.ms > 0 && motionEnabled() &&
        !widgetFactory_ && explicitWidgets_.empty() && !editor_ && !rowRect(id).intersected(view).isEmpty();
    Branch next;
    seedPaintCaches(id);
    if (on) {
        collapsed_.erase(id);
        if (model_->isLazy(id)) {
            openedLazy_.insert(id);
            model_->fetchChildren(id);
        }
    } else {
        if (animate) next = branchSnapshot(id, false);
        collapsed_.insert(id);
        openedLazy_.erase(id);
    }
    if (contains(id)) {
        reflowBranch(id);
        if (animate && on) next = branchSnapshot(id, true);
        if (next.id && view.y == scrollY() && rowOfId(id) == next.parent && isOpen(id) == on) {
            branch_ = std::move(next);
            branchPainted_ = false;
            reveal_ = from;
            anim::tween(&reveal_, from, on ? 1.f : 0.f, motion.ms, motion.ease)
                ->attach(this)->onFinished([this] { branch_ = {}; })->start();
        }
        expandedChanged.emit(id, on);
    }
}

void TreeView::setAllExpanded(bool on) {
    const ViewAnchor anchor = viewAnchor();
    collapsed_.clear();
    if (!on) {
        openedLazy_.clear();
        std::vector<int> stack;
        for (int i = 0; i < model_->rootCount(); ++i) stack.push_back(model_->childAt(0, i));
        while (!stack.empty()) {
            const int id = stack.back();
            stack.pop_back();
            if (id == 0) continue;
            if (model_->hasChildren(id)) collapsed_.insert(id);
            for (int i = 0, count = model_->childCount(id); i < count; ++i) {
                stack.push_back(model_->childAt(id, i));
            }
        }
    }
    rebuild();
    finishStructure(anchor, false);
}

void TreeView::reflowBranch(int id) {
    const int row = rowOfId(id);
    if (row < 0) return;
    const ViewAnchor anchor = viewAnchor();
    std::vector<Row> replacement;
    if (isOpen(id)) appendChildren(id, rows_[static_cast<size_t>(row)].depth + 1, replacement);
    replaceRows(row + 1, subtreeEnd(row), replacement);
    finishStructure(anchor, false);
}

// 已知孩子只从模型读取一次。未展开节点既不枚举孩子，也不调用 fetchChildren。
void TreeView::appendBranch(int id, int depth, std::vector<Row>& into) const {
    if (!id) return;
    into.push_back({id, depth, logicalHeightFor(id)});
    if (!isOpen(id)) return;

    struct Frame {
        int id;
        int depth;
        int next;
        int count;
    };
    const int count = model_->childCount(id);
    if (count == 0) return;
    std::vector<Frame> stack{{id, depth, 0, count}};
    while (!stack.empty()) {
        auto& frame = stack.back();
        if (frame.next == frame.count) {
            stack.pop_back();
            continue;
        }
        const int child = model_->childAt(frame.id, frame.next++);
        if (child == 0) continue;
        const int childDepth = frame.depth + 1;
        into.push_back({child, childDepth, logicalHeightFor(child)});
        if (!isOpen(child)) continue;
        const int childCount = model_->childCount(child);
        if (childCount > 0) stack.push_back({child, childDepth, 0, childCount});
    }
}

void TreeView::appendChildren(int parent, int depth, std::vector<Row>& into) const {
    const int count = parent == 0 ? model_->rootCount() : model_->childCount(parent);
    for (int i = 0; i < count; ++i) appendBranch(model_->childAt(parent, i), depth, into);
}

void TreeView::rebuild() {
    resetBranch();
    rows_.clear();
    rows_.reserve(static_cast<size_t>(model_->rootCount()));
    appendChildren(0, 0, rows_);
    rowIndex_.clear();
    rowIndex_.reserve(rows_.size());
    reindexRows(0);
}

void TreeView::replaceRows(int first, int end, const std::vector<Row>& replacement) {
    resetBranch();
    for (int i = first; i < end; ++i) rowIndex_.erase(idAtRow(i));
    rows_.erase(rows_.begin() + first, rows_.begin() + end);
    rows_.insert(rows_.begin() + first, replacement.begin(), replacement.end());
    reindexRows(first);
}

void TreeView::reindexRows(int first) {
    for (int i = first; i < visibleRowCount(); ++i) rowIndex_[idAtRow(i)] = i;
    updateRowTops(first);
}

int TreeView::subtreeEnd(int row) const {
    const int depth = rows_[static_cast<size_t>(row)].depth;
    int end = row + 1;
    while (end < visibleRowCount() && rows_[static_cast<size_t>(end)].depth > depth) ++end;
    return end;
}

int TreeView::insertionRow(int parentRow, int previousSibling) const {
    if (previousSibling == 0) return parentRow + 1;
    const int previousRow = rowOfId(previousSibling);
    return previousRow < 0 ? -1 : subtreeEnd(previousRow);
}

void TreeView::onStructureChanged() {
    auto* root = model();
    while (auto* proxy = dynamic_cast<TreeProxyModel*>(root)) root = proxy->sourceModel();
    if (root != historyRoot_) {
        historyRoot_ = root;
        history_.clear();
    }
    const ViewAnchor anchor = viewAnchor();
    if (columnCount() > 0) {
        bool allHidden = true;
        for (int col = 0; col < columnCount(); ++col) allHidden = allHidden && isColumnHidden(col);
        if (allHidden) hiddenColumns_.erase(0);
    }
    rebuild();
    finishStructure(anchor, true);
}

void TreeView::onChildInserted(int parent, int index) {
    cancelBranch();
    const int parentRow = rowOfId(parent);
    if (parent != 0 && (parentRow < 0 || !isOpen(parent))) {
        update();  // 被折叠的父节点可能需要显示箭头
        structureChanged.emit();
        return;
    }
    const int id = model_->childAt(parent, index);
    const int first = insertionRow(parentRow, index == 0 ? 0 : model_->childAt(parent, index - 1));
    if (!id || first < 0) {
        onStructureChanged();
        return;
    }
    const ViewAnchor anchor = viewAnchor();
    const int depth = parentRow < 0 ? 0 : rows_[static_cast<size_t>(parentRow)].depth + 1;
    std::vector<Row> replacement;
    appendBranch(id, depth, replacement);
    replaceRows(first, first, replacement);
    finishStructure(anchor, false);
}

void TreeView::onChildRemoved(int parent, int index) {
    cancelBranch();
    const ViewAnchor anchor = viewAnchor();
    const int parentRow = rowOfId(parent);
    const bool hadVisibleChildren = parentRow >= 0 && parentRow + 1 < visibleRowCount() &&
        rows_[static_cast<size_t>(parentRow + 1)].depth > rows_[static_cast<size_t>(parentRow)].depth;
    if (parent == 0 || hadVisibleChildren) {
        const int first = insertionRow(parentRow, index == 0 ? 0 : model_->childAt(parent, index - 1));
        if (first >= 0 && first < visibleRowCount() && !model_->contains(idAtRow(first))) {
            replaceRows(first, subtreeEnd(first), {});
        } else {
            rebuild();
        }
    }
    finishStructure(anchor, true);
}

void TreeView::onNodeChanged(int id) {
    const int row = rowOfId(id);
    if (row < 0) return;
    if (rowHeightProvider_) {
        auto& item = rows_[static_cast<size_t>(row)];
        const int height = logicalHeightFor(id);
        if (height != item.heightLogical) {
            const ViewAnchor anchor = viewAnchor();
            cancelBranch();
            item.heightLogical = height;
            updateRowTops(row);
            restoreAnchor(anchor);
        }
    }
    refreshCellWidgets(id);
    update();
}

int TreeView::visibleAncestor(int id) const {
    for (; id != 0; id = parentOf(id)) {
        if (rowOfId(id) >= 0) return id;
    }
    return 0;
}

TreeView::ViewAnchor TreeView::viewAnchor() const {
    const int row = rowAtContentY(scrollY());
    const int currentRow = rowOfId(current_);
    const auto [first, end] = visibleRows(contentViewport());
    return {idAtRow(row), row, row < 0 ? 0 : scrollY() - rowTop(row),
            currentRow >= first && currentRow < end};
}

void TreeView::restoreAnchor(const ViewAnchor& anchor) {
    int row = rowOfId(visibleAncestor(anchor.id));
    if (row < 0 && anchor.row >= 0) row = std::min(anchor.row, visibleRowCount() - 1);
    const int y = row < 0 ? scrollY() :
        rowTop(row) + std::clamp(anchor.offset, 0, std::max(0, rowHeightAt(row) - 1));
    setScrollOffset(scrollX(), y);
}

void TreeView::finishStructure(const ViewAnchor& anchor, bool prune) {
    const int oldCurrent = current_;
    bool selectionDidChange = false;
    if (prune) {
        const auto removed = [this](int id) { return !model_->retainsId(id); };
        std::erase_if(collapsed_, removed);
        std::erase_if(openedLazy_, removed);
        selectionDidChange = std::erase_if(selected_, removed) != 0;
        if (removed(selectionAnchor_)) selectionAnchor_ = 0;
        if (dragId_ != 0 && removed(dragId_)) resetDrag();
        pruneCellWidgets();
    }
    if (current_ != 0 && rowOfId(current_) < 0) {
        current_ = visibleAncestor(current_);
        if (selectionMode_ == SelectionMode::Single && selected_.erase(oldCurrent) != 0) {
            if (current_ != 0) selected_.insert(current_);
            selectionDidChange = true;
        }
    }
    rowHover_.clear(this);
    hoverRow_ = -1;
    dropTarget_.reset();
    clearCellToolTip();
    restoreAnchor(anchor);
    if (anchor.currentWasOnscreen) {
        const int row = rowOfId(current_);
        if (row >= 0 && rowRect(current_).intersected(contentViewport()).isEmpty()) scrollRowIntoView(row);
    }
    refreshLayout();
    if (oldCurrent != current_) currentChanged.emit(current_);
    if (selectionDidChange) selectionChanged.emit();
    structureChanged.emit();
}

int TreeView::rowOfId(int id) const {
    const auto it = rowIndex_.find(id);
    return it == rowIndex_.end() ? -1 : it->second;
}

int TreeView::idAtRow(int row) const {
    return row >= 0 && row < visibleRowCount() ? rows_[static_cast<size_t>(row)].id : 0;
}

Rect TreeView::rowRect(int id) const {
    const int row = rowOfId(id);
    if (row < 0) return {};
    return Rect(0, rowTop(row), std::max(viewport().w, contentSize().w), rowHeightAt(row));
}

int TreeView::idAt(const Point& localPos) const {
    return viewport().contains(localPos) ? idAtRow(rowAtContentY(treePoint(localPos).y)) : 0;
}

int TreeView::rowTop(int row) const {
    if (rowHeightProvider_) return rowTops_[static_cast<size_t>(row)];
    return static_cast<int>(std::min(static_cast<long long>(row) * rowHeight(), static_cast<long long>(kMaxExtent)));
}

int TreeView::rowHeightAt(int row) const {
    return rowHeightProvider_ ? rowTop(row + 1) - rowTop(row) : rowHeight();
}

int TreeView::rowAtContentY(int y) const {
    if (rows_.empty() || y < 0 || y >= rowTop(visibleRowCount())) return -1;
    if (!rowHeightProvider_) return y / rowHeight();
    return static_cast<int>(std::upper_bound(rowTops_.begin(), rowTops_.end(), y) - rowTops_.begin()) - 1;
}

std::pair<int, int> TreeView::visibleRows(const Rect& view) const {
    if (view.isEmpty() || rows_.empty()) return {0, 0};
    const int first = rowAtContentY(std::max(0, view.y));
    if (first < 0) return {0, 0};
    const int last = rowAtContentY(std::min(view.bottom(), rowTop(visibleRowCount())) - 1);
    return {first, last + 1};
}

Rect TreeView::contentViewport() const {
    const Rect vp = viewport();
    return Rect(scrollX(), scrollY(), vp.w, vp.h);
}

void TreeView::scrollRowIntoView(int row) {
    if (row < 0) return;
    // 垂直定位行，不因为选行而把已经横滚的列拉回到最左端。
    ensureVisible(Rect(scrollX(), rowTop(row), 1, rowHeightAt(row)));
}

void TreeView::scrollToId(int id) { scrollRowIntoView(rowOfId(id)); }

void TreeView::setRowHeight(int logicalPx) {
    logicalPx = std::clamp(logicalPx, 14, kMaxLogicalSize);
    if (rowLogical_ == logicalPx) return;
    const ViewAnchor anchor = viewAnchor();
    rowLogical_ = logicalPx;
    updateRowTops(0);
    restoreAnchor(anchor);
    refreshLayout();
}

int TreeView::rowHeight() const { return std::max(1, dp(rowLogical_)); }

void TreeView::setRowHeightProvider(RowHeightProvider provider) {
    const ViewAnchor anchor = viewAnchor();
    rowHeightProvider_ = std::move(provider);
    for (Row& row : rows_) row.heightLogical = logicalHeightFor(row.id);
    updateRowTops(0);
    restoreAnchor(anchor);
    refreshLayout();
}

void TreeView::invalidateRowHeights() {
    if (!rowHeightProvider_) return;
    const ViewAnchor anchor = viewAnchor();
    for (Row& row : rows_) row.heightLogical = logicalHeightFor(row.id);
    updateRowTops(0);
    restoreAnchor(anchor);
    refreshLayout();
}

int TreeView::logicalHeightFor(int id) const {
    return rowHeightProvider_ ? std::clamp(rowHeightProvider_(id), 0, kMaxLogicalSize) : 0;
}

void TreeView::updateRowTops(int first) {
    if (!rowHeightProvider_) {
        rowTops_.clear();
        return;
    }
    rowTops_.resize(rows_.size() + 1);
    for (int row = first; row < visibleRowCount(); ++row) {
        const int logical = rows_[static_cast<size_t>(row)].heightLogical;
        const int height = logical > 0 ? std::max(1, dp(logical)) : rowHeight();
        rowTops_[static_cast<size_t>(row) + 1] = std::min(kMaxExtent, rowTop(row) + height);
    }
}

void TreeView::setIndent(int logicalPx) {
    logicalPx = std::clamp(logicalPx, 8, kMaxLogicalSize);
    if (indentLogical_ == logicalPx) return;
    indentLogical_ = logicalPx;
    refreshLayout();
}

int TreeView::indent() const { return dp(indentLogical_); }

void TreeView::setEmptyText(const std::string& text) {
    emptyText_ = text;
    update();
}

Size TreeView::sizeHint() const { return Size(dp(240), dp(240)); }

Size TreeView::contentSize() const {
    int w = 0;
    for (int col = 0; col < columnCount(); ++col) {
        if (isColumnHidden(col)) continue;
        int width = columnWidth(col);
        if (width == 0 && headerVisible_) width = dp(24);
        w = std::min(kMaxExtent, w + width);
    }
    return Size(std::max(1, w), rowTop(visibleRowCount()) + dp(4));
}

void TreeView::refreshLayout() {
    cancelBranch();
    setScrollOffset(scrollX(), scrollY());
    layoutCellWidgets();
    update();
}

void TreeView::notifyStyleChanged() {
    ScrollView::notifyStyleChanged();
    updateRowTops(0);
    refreshLayout();
}

void TreeView::onViewportResized() { reanchorBranch(); layoutCellWidgets(); }
void TreeView::onScrollChanged() { reanchorBranch(); layoutCellWidgets(); }

void TreeView::setSelection(int current, std::set<int> ids, bool scroll) {
    const bool currentDidChange = current_ != current;
    const bool selectionDidChange = selected_ != ids;
    current_ = current;
    selected_ = std::move(ids);
    if (scroll && currentDidChange) scrollToId(current);
    if (currentDidChange || selectionDidChange) update();
    if (currentDidChange) currentChanged.emit(current_);
    if (selectionDidChange) selectionChanged.emit();
}

void TreeView::setCurrentId(int id) {
    if (id != 0 && !contains(id)) return;
    if (selectionMode_ == SelectionMode::Single) {
        selectionAnchor_ = id;
        setSelection(id, id == 0 ? std::set<int>{} : std::set<int>{id}, true);
    } else if (current_ != id) {
        current_ = id;
        scrollToId(id);
        update();
        currentChanged.emit(id);
    }
}

void TreeView::setSelectionMode(SelectionMode mode) {
    if (selectionMode_ == mode) return;
    selectionMode_ = mode;
    if (mode == SelectionMode::Single) {
        const int id = current_ != 0 ? current_ : (selected_.empty() ? 0 : *selected_.begin());
        setCurrentId(id);
    }
}

std::vector<int> TreeView::selectedIds() const { return {selected_.begin(), selected_.end()}; }

void TreeView::setSelectedIds(const std::vector<int>& ids) {
    std::set<int> selection;
    int first = 0;
    for (int id : ids) {
        if (!contains(id)) continue;
        if (first == 0) first = id;
        selection.insert(id);
        if (selectionMode_ == SelectionMode::Single) break;
    }
    selectionAnchor_ = first;
    setSelection(selectionMode_ == SelectionMode::Single ? first : current_, std::move(selection), false);
}

void TreeView::setIdSelected(int id, bool on) {
    if (!contains(id) || isSelected(id) == on) return;
    if (selectionMode_ == SelectionMode::Single) {
        setCurrentId(on ? id : 0);
        return;
    }
    if (on) selected_.insert(id);
    else selected_.erase(id);
    update();
    selectionChanged.emit();
}

void TreeView::selectRow(int row, int modifiers, bool click) {
    const int id = idAtRow(row);
    if (!id) return;
    const bool ctrl = (modifiers & ControlModifier) != 0;
    const bool shift = (modifiers & ShiftModifier) != 0;
    if (selectionMode_ == SelectionMode::Single) {
        setCurrentId(id);
        return;
    }
    if ((selectionMode_ == SelectionMode::Multi && !click && !shift) || (ctrl && !click && !shift)) {
        setCurrentId(id);
        return;
    }
    if (shift) {
        int anchor = rowOfId(selectionAnchor_);
        if (anchor < 0) anchor = rowOfId(current_);
        if (anchor < 0) anchor = row;
        selectionAnchor_ = idAtRow(anchor);
        auto selection = ctrl ? selected_ : std::set<int>{};
        for (int i = std::min(anchor, row); i <= std::max(anchor, row); ++i) selection.insert(idAtRow(i));
        setSelection(id, std::move(selection), true);
    } else {
        selectionAnchor_ = id;
        auto selection = ctrl || selectionMode_ == SelectionMode::Multi ? selected_ : std::set<int>{};
        if (selection.erase(id) == 0) selection.insert(id);
        setSelection(id, std::move(selection), true);
    }
}

void TreeView::moveCurrent(int delta, int modifiers) {
    const int count = visibleRowCount();
    if (count == 0) return;
    int row = rowOfId(current_);
    if (row < 0) row = delta >= 0 ? -1 : count;
    selectRow(std::clamp(row + delta, 0, count - 1), modifiers, false);
}

}   // namespace nui

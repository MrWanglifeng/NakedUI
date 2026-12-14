#include "nakedui/model/tree_proxy_model.h"

#include <algorithm>
#include <utility>

namespace nui {

TreeProxyModel::~TreeProxyModel() { disconnectSource(); }

void TreeProxyModel::disconnectSource() {
    if (!source_) return;
    source_->changed.disconnect(changedConn_);
    source_->nodeInserted.disconnect(insertedConn_);
    source_->nodeRemoved.disconnect(removedConn_);
    source_->nodeChanged.disconnect(nodeConn_);
    source_->checkChanged.disconnect(checkConn_);
    source_->destroying.disconnect(destroyingConn_);
}

void TreeProxyModel::setSourceModel(TreeModel* model) {
    for (auto* proxy = dynamic_cast<TreeProxyModel*>(model); proxy;
         proxy = dynamic_cast<TreeProxyModel*>(proxy->sourceModel())) {
        if (proxy == this) return;
    }
    if (source_ == model) return;
    disconnectSource();
    source_ = model;
    if (source_) {
        changedConn_ = source_->changed.connect([this] { sourceStructureChanged(); });
        insertedConn_ = source_->nodeInserted.connect([this](int parent, int index) {
            if (projectsStructure()) sourceStructureChanged();
            else nodeInserted.emit(parent, index);
        });
        removedConn_ = source_->nodeRemoved.connect([this](int parent, int index) {
            if (projectsStructure()) sourceStructureChanged();
            else nodeRemoved.emit(parent, index);
        });
        nodeConn_ = source_->nodeChanged.connect([this](int id) { sourceNodeChanged(id); });
        checkConn_ = source_->checkChanged.connect([this](int id, bool on) {
            if (contains(id)) checkChanged.emit(id, on);
        });
        destroyingConn_ = source_->destroying.connect([this] {
            source_ = nullptr;
            sourceStructureChanged();
        });
    }
    sourceStructureChanged();
}

void TreeProxyModel::sourceStructureChanged() {
    resetStructure();
    changed.emit();
}

FilterTreeModel::FilterTreeModel(TreeModel* source) { setSourceModel(source); }

void FilterTreeModel::setPredicate(Predicate predicate) {
    predicate_ = std::move(predicate);
    invalidateFilter();
}

void FilterTreeModel::invalidateFilter() {
    resetStructure();
    changed.emit();
}

const std::vector<int>* FilterTreeModel::childrenOf(int id) const {
    const auto it = children_.find(id);
    return it == children_.end() ? nullptr : &it->second;
}

int FilterTreeModel::childCount(int id) const {
    if (!predicate_) return TreeProxyModel::childCount(id);
    const auto* children = childrenOf(id);
    return children ? static_cast<int>(children->size()) : 0;
}

int FilterTreeModel::childAt(int id, int index) const {
    if (!predicate_) return TreeProxyModel::childAt(id, index);
    const auto* children = childrenOf(id);
    return children && index >= 0 && index < static_cast<int>(children->size())
               ? (*children)[static_cast<size_t>(index)] : 0;
}

int FilterTreeModel::parentOf(int id) const {
    return contains(id) ? TreeProxyModel::parentOf(id) : 0;
}

int FilterTreeModel::indexOf(int id) const {
    if (!predicate_) return TreeProxyModel::indexOf(id);
    const auto it = positions_.find(id);
    return it == positions_.end() ? -1 : it->second;
}

bool FilterTreeModel::contains(int id) const {
    return predicate_ ? positions_.contains(id) : TreeProxyModel::contains(id);
}

bool FilterTreeModel::hasChildren(int id) const {
    return sourceModel() && ((!predicate_ && sourceModel()->hasChildren(id)) ||
                            (predicate_ && (childCount(id) > 0 || isLazy(id))));
}

bool FilterTreeModel::wantsExpanded(int id) const {
    return (predicate_ && childCount(id) > 0) || TreeProxyModel::wantsExpanded(id);
}

bool FilterTreeModel::canMoveNode(int id, int parent, int index) const {
    return !predicate_ && sourceModel() && sourceModel()->canMoveNode(id, parent, index);
}

bool FilterTreeModel::moveNode(int id, int parent, int index) {
    return canMoveNode(id, parent, index) && sourceModel()->moveNode(id, parent, index);
}

void FilterTreeModel::resetStructure() {
    children_.clear();
    positions_.clear();
    const auto* source = sourceModel();
    if (!source || !predicate_) return;

    // 后序遍历，先知道哪些孩子命中，再决定是否保留祖先。栈深只随树的深度增长。
    struct Frame { int id; int next; int count; };
    std::vector<Frame> stack{{0, 0, source->rootCount()}};
    while (!stack.empty()) {
        Frame& frame = stack.back();
        if (frame.next < frame.count) {
            const int child = source->childAt(frame.id, frame.next++);
            if (child != 0) stack.push_back({child, 0, source->childCount(child)});
            continue;
        }
        const int id = frame.id;
        stack.pop_back();
        if (id == 0 || (!children_.contains(id) && !predicate_(*source, id))) continue;
        auto& siblings = children_[stack.back().id];
        positions_[id] = static_cast<int>(siblings.size());
        siblings.push_back(id);
    }
}

void FilterTreeModel::sourceNodeChanged(int id) {
    if (!predicate_) {
        nodeChanged.emit(id);
        return;
    }
    auto previous = std::move(children_);
    resetStructure();
    if (children_ != previous) changed.emit();
    else if (contains(id)) nodeChanged.emit(id);
}

SortTreeModel::SortTreeModel(TreeModel* source) { setSourceModel(source); }

void SortTreeModel::sortByColumn(int column, bool ascending) {
    if (column < -1 || column >= columnCount()) return;
    if (!less_ && column_ == column && ascending_ == ascending) return;
    less_ = {};
    column_ = column;
    ascending_ = ascending;
    resetStructure();
    changed.emit();
}

void SortTreeModel::setComparator(Less less) {
    less_ = std::move(less);
    column_ = -1;
    resetStructure();
    changed.emit();
}

bool SortTreeModel::projectsStructure() const {
    return sourceModel() && (less_ || (column_ >= 0 && column_ < columnCount()));
}

bool SortTreeModel::hasChildren(int id) const {
    return sourceModel() && sourceModel()->hasChildren(id);
}

const SortTreeModel::Siblings& SortTreeModel::orderedChildren(int parent) const {
    auto [it, fresh] = ordered_.try_emplace(parent);
    auto& order = it->second;
    if (!fresh) return order;
    const TreeModel& source = *sourceModel();
    const int count = parent == 0 ? source.rootCount() : source.childCount(parent);
    order.ids.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) order.ids.push_back(source.childAt(parent, i));
    std::stable_sort(order.ids.begin(), order.ids.end(), [&](int left, int right) {
        if (less_) return less_(source, left, right);
        if (!ascending_) std::swap(left, right);
        return source.cellText(left, column_) < source.cellText(right, column_);
    });
    for (int i = 0; i < count; ++i) order.positions.emplace(order.ids[static_cast<size_t>(i)], i);
    return order;
}

int SortTreeModel::childAt(int id, int index) const {
    if (!projectsStructure()) return TreeProxyModel::childAt(id, index);
    if (index < 0 || index >= childCount(id)) return 0;
    return orderedChildren(id).ids[static_cast<size_t>(index)];
}

int SortTreeModel::indexOf(int id) const {
    if (!projectsStructure()) return TreeProxyModel::indexOf(id);
    if (!contains(id)) return -1;
    const auto& positions = orderedChildren(parentOf(id)).positions;
    const auto pos = positions.find(id);
    return pos == positions.end() ? -1 : pos->second;
}

bool SortTreeModel::canMoveNode(int id, int parent, int index) const {
    return !projectsStructure() && sourceModel() && sourceModel()->canMoveNode(id, parent, index);
}

bool SortTreeModel::moveNode(int id, int parent, int index) {
    return canMoveNode(id, parent, index) && sourceModel()->moveNode(id, parent, index);
}

void SortTreeModel::resetStructure() { ordered_.clear(); }

void SortTreeModel::sourceNodeChanged(int id) {
    if (!projectsStructure() || !contains(id)) {
        nodeChanged.emit(id);
        return;
    }
    const int parent = parentOf(id);
    const auto it = ordered_.find(parent);
    if (it != ordered_.end()) {
        auto previous = std::move(it->second.ids);
        ordered_.erase(it);
        if (orderedChildren(parent).ids != previous) {
            changed.emit();
            return;
        }
    }
    nodeChanged.emit(id);
}

}   // namespace nui

// NakedUI - 内置内存树模型实现
#include "nakedui/model/vector_tree_model.h"

#include <algorithm>
#include <utility>

namespace nui {

// ------------------------------------------------------------------ 结构

int VectorTreeModel::addNode(int parentId, std::string text) {
    return insertNode(parentId, -1, std::move(text));
}

int VectorTreeModel::insertNode(int parentId, int index, std::string text) {
    Node* parent = find(parentId);
    if (parentId != 0 && !parent) return 0;

    Node n;
    n.id = nextId_++;
    n.parent = parentId;
    n.cells.assign(static_cast<size_t>(std::max(1, columns_)), std::string());
    n.cells[0] = std::move(text);

    const int id = n.id;
    auto& siblings = parent ? parent->children : roots_;
    if (index < 0 || index > static_cast<int>(siblings.size())) index = static_cast<int>(siblings.size());
    const auto node = nodes_.emplace(id, std::move(n)).first;
    try {
        siblings.insert(siblings.begin() + index, id);
    } catch (...) {
        nodes_.erase(node);
        throw;
    }

    nodeInserted.emit(parentId, index);
    return id;
}

bool VectorTreeModel::removeNode(int id) {
    const Node* node = find(id);
    if (!node) return false;
    const int parentId = node->parent;
    const int index = indexOf(id);
    auto& siblings = parentId == 0 ? roots_ : find(parentId)->children;
    // 收集完再修改数据。移除子树只需要从外部同级列表摘掉根。
    std::vector<int> doomed{id};
    for (size_t i = 0; i < doomed.size(); ++i) {
        const auto& children = find(doomed[i])->children;
        doomed.insert(doomed.end(), children.begin(), children.end());
    }
    siblings.erase(siblings.begin() + index);
    for (int d : doomed) {
        auto style = styles_.lower_bound({d, 0});
        while (style != styles_.end() && style->first.first == d) style = styles_.erase(style);
        nodes_.erase(d);
    }
    nodeRemoved.emit(parentId, index);
    return true;
}

bool VectorTreeModel::canMoveNode(int id, int parentId, int index) const {
    const Node* node = find(id);
    const Node* parent = find(parentId);
    if (!node || (parentId != 0 && !parent)) return false;
    const bool sameParent = node->parent == parentId;
    const int count = childCount(parentId) - (sameParent ? 1 : 0);
    if (index < 0 || index > count || (sameParent && index == indexOf(id))) return false;
    for (; parent; parent = find(parent->parent)) {
        if (parent->id == id) return false;
    }
    return true;
}

bool VectorTreeModel::moveNode(int id, int parentId, int index) {
    if (!canMoveNode(id, parentId, index)) return false;
    Node* node = find(id);
    const int oldIndex = indexOf(id);
    auto& from = node->parent == 0 ? roots_ : find(node->parent)->children;
    auto& to = parentId == 0 ? roots_ : find(parentId)->children;
    if (&from != &to) to.reserve(to.size() + 1);
    from.erase(from.begin() + oldIndex);
    to.insert(to.begin() + index, id);
    node->parent = parentId;
    changed.emit();
    return true;
}

void VectorTreeModel::clear() {
    const bool wasEmpty = nodes_.empty() && roots_.empty();
    nodes_.clear();
    roots_.clear();
    styles_.clear();
    if (!wasEmpty) changed.emit();
}

int VectorTreeModel::childCount(int parentId) const {
    if (parentId == 0) return static_cast<int>(roots_.size());
    const Node* n = find(parentId);
    return n ? static_cast<int>(n->children.size()) : 0;
}

int VectorTreeModel::childAt(int parentId, int index) const {
    if (index < 0) return 0;
    if (parentId == 0) {
        return index < static_cast<int>(roots_.size()) ? roots_[static_cast<size_t>(index)] : 0;
    }
    const Node* n = find(parentId);
    if (!n || index >= static_cast<int>(n->children.size())) return 0;
    return n->children[static_cast<size_t>(index)];
}

int VectorTreeModel::parentOf(int id) const {
    const Node* n = find(id);
    return n ? n->parent : 0;
}

int VectorTreeModel::indexOf(int id) const {
    const Node* n = find(id);
    if (!n) return -1;
    if (n->parent == 0) {
        for (size_t i = 0; i < roots_.size(); ++i) {
            if (roots_[i] == id) return static_cast<int>(i);
        }
        return -1;
    }
    const Node* p = find(n->parent);
    if (!p) return -1;
    for (size_t i = 0; i < p->children.size(); ++i) {
        if (p->children[i] == id) return static_cast<int>(i);
    }
    return -1;
}

bool VectorTreeModel::contains(int id) const { return id != 0 && nodes_.find(id) != nodes_.end(); }

int VectorTreeModel::depthOf(int id) const {
    int d = 0;
    const Node* n = find(id);
    while (n && n->parent != 0 && d < 64) {
        ++d;
        n = find(n->parent);
    }
    return d;
}

// ------------------------------------------------------------------ 行内容

std::string_view VectorTreeModel::cellText(int id, int col) const {
    const Node* n = find(id);
    if (!n || col < 0 || col >= static_cast<int>(n->cells.size())) return {};
    return n->cells[static_cast<size_t>(col)];
}

int VectorTreeModel::columnAlign(int col) const {
    if (col < 0 || col >= static_cast<int>(aligns_.size())) return AlignLeft | AlignVCenter;
    return aligns_[static_cast<size_t>(col)];
}

IconId VectorTreeModel::nodeIcon(int id) const {
    const Node* n = find(id);
    return n ? n->icon : IconId::None;
}

const VectorTreeModel::CellStyle* VectorTreeModel::cellStyle(int id, int col) const {
    const auto it = styles_.find({id, col});
    return it == styles_.end() ? nullptr : &it->second;
}

IconId VectorTreeModel::cellIcon(int id, int col) const {
    const auto* style = cellStyle(id, col);
    return style && style->icon ? *style->icon : TreeModel::cellIcon(id, col);
}

std::optional<Color> VectorTreeModel::cellForeground(int id, int col) const {
    const auto* style = cellStyle(id, col);
    return style ? style->foreground : std::nullopt;
}

std::optional<Color> VectorTreeModel::cellBackground(int id, int col) const {
    const auto* style = cellStyle(id, col);
    return style ? style->background : std::nullopt;
}

std::optional<FontSpec> VectorTreeModel::cellFont(int id, int col) const {
    const auto* style = cellStyle(id, col);
    return style ? style->font : std::nullopt;
}

void VectorTreeModel::setCellStyle(int id, int col, CellStyle style) {
    if (!contains(id) || col < 0) return;
    if (style.icon || style.foreground || style.background || style.font) {
        styles_.insert_or_assign({id, col}, std::move(style));
    } else {
        styles_.erase({id, col});
    }
    nodeChanged.emit(id);
}

bool VectorTreeModel::nodeDim(int id) const {
    const Node* n = find(id);
    return n && n->dim;
}

void VectorTreeModel::setText(int id, std::string text, int col) {
    Node* n = find(id);
    if (!n || col < 0) return;
    if (static_cast<int>(n->cells.size()) <= col) n->cells.resize(static_cast<size_t>(col) + 1);
    if (n->cells[static_cast<size_t>(col)] == text) return;
    n->cells[static_cast<size_t>(col)] = std::move(text);
    nodeChanged.emit(id);
}

void VectorTreeModel::setIcon(int id, IconId icon) {
    Node* n = find(id);
    if (!n || n->icon == icon) return;
    n->icon = icon;
    nodeChanged.emit(id);
}

void VectorTreeModel::setData(int id, std::string data) {
    if (Node* n = find(id)) n->data = std::move(data);   // 纯调用方数据：不发通知
}

std::string VectorTreeModel::data(int id) const {
    const Node* n = find(id);
    return n ? n->data : std::string();
}

void VectorTreeModel::setDim(int id, bool dim) {
    Node* n = find(id);
    if (!n || n->dim == dim) return;
    n->dim = dim;
    nodeChanged.emit(id);
}

void VectorTreeModel::setColumnCount(int n) {
    n = std::max(1, n);
    if (n == columns_) return;
    columns_ = n;
    for (auto& kv : nodes_) kv.second.cells.resize(static_cast<size_t>(n));
    aligns_.resize(static_cast<size_t>(n), AlignLeft | AlignVCenter);
    changed.emit();
}

void VectorTreeModel::setColumnAlign(int col, int align) {
    if (col < 0) return;
    if (static_cast<int>(aligns_.size()) <= col) aligns_.resize(static_cast<size_t>(col) + 1, AlignLeft | AlignVCenter);
    if (aligns_[static_cast<size_t>(col)] == align) return;
    aligns_[static_cast<size_t>(col)] = align;
    changed.emit();
}

// ------------------------------------------------------------------ 勾选

bool VectorTreeModel::checkable(int id) const {
    const Node* n = find(id);
    return n && n->checkable;
}

bool VectorTreeModel::checked(int id) const { return checkState(id) == 1; }

bool VectorTreeModel::indeterminate(int id) const { return checkState(id) == 2; }

int VectorTreeModel::checkState(int id) const {
    const Node* n = find(id);
    if (!n) return 0;
    if (aggregate_ && !n->children.empty()) return computeState(*n);
    return n->check;
}

void VectorTreeModel::setCheckable(int id, bool on) {
    Node* n = find(id);
    if (!n || n->checkable == on) return;
    n->checkable = on;
    nodeChanged.emit(id);
}

void VectorTreeModel::setAllCheckable(bool on) {
    bool any = false;
    for (auto& kv : nodes_) {
        if (kv.second.checkable == on) continue;
        kv.second.checkable = on;
        any = true;
    }
    if (any) changed.emit();
}

void VectorTreeModel::setChecked(int id, bool on) {
    Node* n = find(id);
    if (!n || !n->checkable) return;
    const int want = on ? 1 : 0;
    if (checkState(id) == want) return;

    if (aggregate_) {
        applyDown(id, want);
        refreshParents(id);
    } else {
        n->check = want;   // 各管各的：只动这一个节点，不向下级联
    }
    nodeChanged.emit(id);
    checkChanged.emit(id, on);
}

void VectorTreeModel::setCheckState(int id, int state) {
    Node* n = find(id);
    if (!n || !n->checkable) return;
    state = state == 2 ? 2 : (state == 1 ? 1 : 0);
    if (aggregate_) {
        applyDown(id, state);
        refreshParents(id);
    } else if (n->check != state) {
        n->check = state;
    } else {
        return;
    }
    nodeChanged.emit(id);
    checkChanged.emit(id, state == 1);
}

void VectorTreeModel::setCheckAggregation(bool on) {
    if (aggregate_ == on) return;
    aggregate_ = on;
    if (on) {
        // 打开聚合：父节点先按当前子节点汇总一遍，之后才有一致的起点
        for (auto& kv : nodes_) {
            if (!kv.second.children.empty()) kv.second.check = computeState(kv.second);
        }
    }
    changed.emit();
}

void VectorTreeModel::applyDown(int id, int state) {
    Node* n = find(id);
    if (!n) return;
    if (n->checkable) n->check = state;
    for (int c : n->children) applyDown(c, state);
}

void VectorTreeModel::refreshParents(int fromId) {
    int cur = fromId != 0 ? parentOf(fromId) : 0;
    while (cur != 0) {
        Node* p = find(cur);
        if (!p) break;
        const int want = computeState(*p);
        if (p->check != want) {
            p->check = want;
            nodeChanged.emit(cur);
            checkChanged.emit(cur, want == 1);
        }
        cur = p->parent;
    }
}

int VectorTreeModel::computeState(const Node& n) const {
    if (n.children.empty()) return n.check;
    bool allOn = true;
    bool allOff = true;
    for (int c : n.children) {
        const int s = checkState(c);
        if (s != 1) allOn = false;
        if (s != 0) allOff = false;
    }
    if (allOn) return 1;
    if (allOff) return 0;
    return 2;
}

// ------------------------------------------------------------------ 内部

VectorTreeModel::Node* VectorTreeModel::find(int id) {
    auto it = nodes_.find(id);
    return it == nodes_.end() ? nullptr : &it->second;
}

const VectorTreeModel::Node* VectorTreeModel::find(int id) const {
    auto it = nodes_.find(id);
    return it == nodes_.end() ? nullptr : &it->second;
}

}   // namespace nui

// NakedUI - TreeView 的可序列化视图状态
#include "nakedui/widgets/treeview.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace nui {

namespace {

JsonValue intArray(const std::vector<int>& values) {
    auto json = JsonValue::array();
    for (int value : values) json.push(value);
    return json;
}

bool readInt(const JsonValue& json, int& result) {
    const double number = json.asNumber();
    if (!json.isNumber() || !std::isfinite(number) || std::trunc(number) != number ||
        number < std::numeric_limits<int>::min() || number > std::numeric_limits<int>::max()) return false;
    result = static_cast<int>(number);
    return true;
}

bool readArray(const JsonValue& json, std::vector<int>& result) {
    if (!json.isArray()) return false;
    result.reserve(json.size());
    for (size_t i = 0; i < json.size(); ++i) {
        int value = 0;
        if (!readInt(json.at(i), value)) return false;
        result.push_back(value);
    }
    return true;
}

}   // namespace

JsonValue TreeView::State::toJson() const {
    auto json = JsonValue::object();
    json.set("version", 1);
    json.set("collapsed", intArray(collapsed));
    json.set("openedLazy", intArray(openedLazy));
    json.set("columnWidths", intArray(columnWidths));
    json.set("hiddenColumns", intArray(hiddenColumns));
    json.set("selected", intArray(selected));
    json.set("current", current);
    json.set("scrollX", scroll.x);
    json.set("scrollY", scroll.y);
    return json;
}

std::optional<TreeView::State> TreeView::State::fromJson(const JsonValue& json) {
    int version = 0;
    if (!json.isObject() || !readInt(json["version"], version) || version != 1) return {};
    State state;
    if (!readArray(json["collapsed"], state.collapsed) ||
        !readArray(json["openedLazy"], state.openedLazy) ||
        !readArray(json["columnWidths"], state.columnWidths) ||
        !readArray(json["hiddenColumns"], state.hiddenColumns) ||
        !readArray(json["selected"], state.selected) ||
        !readInt(json["current"], state.current) ||
        !readInt(json["scrollX"], state.scroll.x) ||
        !readInt(json["scrollY"], state.scroll.y)) return {};
    return state;
}

TreeView::State TreeView::saveState() const {
    State state;
    state.collapsed.assign(collapsed_.begin(), collapsed_.end());
    state.openedLazy.assign(openedLazy_.begin(), openedLazy_.end());
    std::sort(state.collapsed.begin(), state.collapsed.end());
    std::sort(state.openedLazy.begin(), state.openedLazy.end());
    state.columnWidths = colWidthLogical_;
    state.hiddenColumns.assign(hiddenColumns_.begin(), hiddenColumns_.end());
    state.selected = selectedIds();
    state.current = current_;
    state.scroll = Point(scrollX(), scrollY());
    return state;
}

void TreeView::restoreState(const State& state) {
    cancelEdit();
    resetDrag();
    clearCellToolTip();
    hoverRow_ = -1;
    collapsed_.clear();
    for (int id : state.collapsed) {
        if (model_->retainsId(id)) collapsed_.insert(id);
    }

    const auto previousLazy = std::move(openedLazy_);
    openedLazy_.clear();
    for (int id : state.openedLazy) {
        if (model_->retainsId(id) && !collapsed_.contains(id)) openedLazy_.insert(id);
    }
    colWidthLogical_ = state.columnWidths;
    for (int& width : colWidthLogical_) width = std::clamp(width, 0, 100000);
    hiddenColumns_.clear();
    for (int col : state.hiddenColumns) {
        if (col >= 0 && col < columnCount()) hiddenColumns_.insert(col);
    }
    if (static_cast<int>(hiddenColumns_.size()) == columnCount()) hiddenColumns_.erase(0);

    rebuild();
    std::vector<int> fetch;
    std::erase_if(openedLazy_, [&](int id) {
        if (!contains(id) || !model_->isLazy(id) || previousLazy.contains(id)) return false;
        if (rowOfId(id) < 0) return true;
        fetch.push_back(id);
        return false;
    });
    for (int id : fetch) {
        if (contains(id) && model_->isLazy(id)) model_->fetchChildren(id);
    }
    if (!fetch.empty()) rebuild();

    std::set<int> ids;
    int current = visibleAncestor(state.current);
    if (selectionMode_ == SelectionMode::Single) {
        for (int id : state.selected) {
            if (const int visible = visibleAncestor(id)) {
                ids.insert(visible);
                if (current == 0) current = visible;
                break;
            }
        }
    } else {
        for (int id : state.selected) {
            if (model_->retainsId(id)) ids.insert(id);
        }
    }
    selectionAnchor_ = current;
    setScrollOffset(state.scroll.x, state.scroll.y);
    refreshLayout();
    setSelection(current, std::move(ids), false);
}

}   // namespace nui

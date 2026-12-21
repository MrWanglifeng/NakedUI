#include "nakedui/core/language.h"
#include "nakedui/widgets/tableview.h"

#include "nakedui/data/json.h"
#include "nakedui/widgets/menu.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <unordered_set>

namespace nui {

bool TableView::isColumnHidden(int col) const {
    return col >= 0 && col < static_cast<int>(hidden_.size()) && hidden_[col];
}

void TableView::applyColumnLayout() {
    cancelRangeDrag();
    cancelHeaderDrag();
    closeFilterPanel();
    if (isColumnHidden(editCol_)) cancelEdit();
    if (isColumnHidden(anchorCol_) || isColumnHidden(activeCol_)) clearSelection();
    if (isColumnHidden(currentCol_)) currentCol_ = -1;
    hoverCol_ = headerHoverCol_ = lastHeaderHoverCol_ = -1;
    clearPartHover();
    resizeSections();
    refreshMerges(false);
    recomputeRowHeights();
    updateScrollBars();
    setScrollOffset(scrollX(), scrollY());
    positionEditor();
    update();
}

void TableView::setColumnHidden(int col, bool hidden) {
    if (col < 0 || col >= columnCount() || isColumnHidden(col) == hidden) return;
    if (hidden && visibleColumnCount() <= 1) return;
    auto next = hidden_;
    next[col] = hidden;
    if (!acceptColumnLayout(fullOrder_, next, frozenColumns_)) return;
    hidden_ = std::move(next);
    applyColumnLayout();
}

void TableView::showAllColumns() {
    if (!acceptColumnLayout(fullOrder_, std::vector<bool>(hidden_.size()), frozenColumns_)) return;
    std::fill(hidden_.begin(), hidden_.end(), false);
    applyColumnLayout();
}

void TableView::resetColumnLayout() {
    std::vector<int> next(fullOrder_.size());
    std::iota(next.begin(), next.end(), 0);
    if (!acceptColumnLayout(next, std::vector<bool>(hidden_.size()), 0)) return;
    fullOrder_ = std::move(next);
    std::fill(hidden_.begin(), hidden_.end(), false);
    columnLogical_.clear();
    colModes_.clear();
    frozenColumns_ = 0;
    stretchLast_ = false;
    applyColumnLayout();
}

void TableView::openColumnMenu(Point local) {
    std::vector<MenuItem> items;
    for (int col : fullOrder_) {
        MenuItem item;
        item.id = col + 1;
        item.label = std::string(model_->headerText(col));
        if (item.label.empty()) {
            item.labelKey = "table.column";
            item.labelArgs = {std::to_string(col + 1)};
            item.label = tr(item.labelKey, item.labelArgs);
        }
        item.checked = !isColumnHidden(col);
        item.enabled = !item.checked || visibleColumnCount() > 1;
        items.push_back(std::move(item));
    }
    MenuItem separator;
    separator.separator = true;
    items.push_back(separator);
    for (int id : {-1, -2}) {
        MenuItem action;
        action.labelKey = id == -1 ? "table.showAll" : "table.reset";
        action.label = tr(action.labelKey);
        action.id = id;
        action.showCheck = false;
        items.push_back(std::move(action));
    }
    const Rect wr = windowRect();
    if (auto* menu = Menu::popupAt(this, Rect(wr.x + local.x, wr.y + local.y, 1, 1), std::move(items))) {
        menu->setCheckable(true);
        menu->triggered.connect(guard(), [this, source = model_](int id) {
            if (source != model_ || !model_) return;
            if (id == -1) showAllColumns();
            else if (id == -2) resetColumnLayout();
            else if (id > 0) setColumnHidden(id - 1, !isColumnHidden(id - 1));
        });
    }
}

void TableView::setFrozenColumnCount(int count) {
    count = std::clamp(count, 0, visibleColumnCount());
    if (frozenColumns_ == count) return;
    if (!acceptColumnLayout(fullOrder_, hidden_, count)) return;
    frozenColumns_ = count;
    applyColumnLayout();
}

int TableView::frozenWidth() const {
    return frozenColumns_ > 0 ? columnEdges_[frozenColumns_ - 1] : 0;
}

int TableView::columnOffset(int visual) const {
    return visual >= 0 && visual < frozenColumns_ ? scrollX() : 0;
}

int TableView::firstScrollableColumn() const {
    if (frozenWidth() >= viewport().w || frozenColumns_ == visibleColumnCount()) return -1;
    return visualIndexAt(scrollX() + frozenWidth());
}

Rect TableView::columnClip(int col) const {
    const int split = std::min(frozenWidth(), viewport().w);
    const bool fixed = visualColumnIndex(col) < frozenColumns_;
    return Rect(scrollX() + (fixed ? 0 : split), scrollY(), fixed ? split : viewport().w - split, viewport().h);
}

void TableView::ensureColumnVisible(int col) {
    if (visualColumnIndex(col) < frozenColumns_ || frozenWidth() >= viewport().w) return;
    const int left = columnX(col);
    const int right = left + columnWidth(col);
    if (left < scrollX() + frozenWidth() || columnWidth(col) >= viewport().w - frozenWidth())
        setScrollOffset(left - frozenWidth(), scrollY());
    else if (right > scrollX() + viewport().w)
        setScrollOffset(right - viewport().w, scrollY());
}

std::string TableView::saveState() const {
    if (!model_) return {};
    auto root = JsonValue::object();
    root.set("version", 1);
    root.set("frozen", frozenColumns_);
    root.set("stretchLast", stretchLast_);
    auto columns = JsonValue::array();
    std::unordered_set<std::string> ids;
    for (int col : fullOrder_) {
        auto entry = JsonValue::object();
        const std::string id(model_->columnId(col));
        if (!id.empty() && !ids.insert(id).second) return {};
        entry.set("id", id);
        entry.set("header", std::string(model_->headerText(col)));
        entry.set("index", col);
        const double width = col < static_cast<int>(columnLogical_.size()) ? columnLogical_[col] : defaultColumnLogical_;
        entry.set("width", width);
        entry.set("mode", static_cast<int>(columnResizeMode(col)));
        entry.set("hidden", isColumnHidden(col));
        columns.push(std::move(entry));
    }
    root.set("columns", std::move(columns));
    return root.dump(0);
}

namespace {
bool integerInRange(const JsonValue& value, int maximum) {
    const double n = value.asNumber(-1);
    return n >= 0 && n <= maximum && n == std::floor(n);
}
} // namespace

bool TableView::restoreState(const std::string& state) {
    if (!model_) return false;
    const auto root = JsonValue::parse(state);
    const auto& columns = root["columns"];
    if (root["version"].asNumber() != 1 || !columns.isArray() || !root["stretchLast"].isBool() ||
        columns.size() > 1000000 || !integerInRange(root["frozen"], static_cast<int>(columns.size()))) return false;

    const int count = columnCount();
    std::unordered_map<std::string, int> current;
    bool byId = true;
    for (int col = 0; col < count; ++col) {
        const std::string id(model_->columnId(col));
        if (id.empty()) byId = false;
        else if (!current.emplace(id, col).second) return false;
    }
    std::unordered_set<std::string> saved;
    std::vector<bool> indices(columns.size(), false);
    int visible = 0;
    for (size_t i = 0; i < columns.size(); ++i) {
        const auto& c = columns.at(i);
        const double width = c["width"].asNumber();
        if (!c["id"].isString() || !c["header"].isString() || !c["hidden"].isBool() ||
            !integerInRange(c["index"], static_cast<int>(columns.size()) - 1) ||
            !integerInRange(c["mode"], static_cast<int>(ResizeMode::ResizeToContents)) ||
            !(width > 0 && width <= 1000000)) return false;
        const int index = c["index"].asInt();
        if (indices[index]) return false;
        indices[index] = true;
        const auto& id = c["id"].asString();
        if (id.empty()) byId = false;
        else if (!saved.insert(id).second) return false;
        if (!c["hidden"].asBool()) ++visible;
    }
    if ((!columns.empty() && visible == 0) || root["frozen"].asInt() > visible ||
        (!byId && static_cast<int>(columns.size()) != count)) return false;

    // 将候选布局完整校验后再替换。缺少稳定 ID 时，禁止按同名标题猜测。
    std::vector<int> order;
    std::vector<bool> hidden(count, false), seen(count, false);
    std::vector<float> widths(count, static_cast<float>(defaultColumnLogical_));
    std::vector<std::uint8_t> modes(count, static_cast<std::uint8_t>(defaultMode_));
    for (size_t i = 0; i < columns.size(); ++i) {
        const auto& c = columns.at(i);
        int col = c["index"].asInt();
        if (byId) {
            const auto it = current.find(c["id"].asString());
            if (it == current.end()) continue;
            col = it->second;
        } else if (model_->headerText(col) != c["header"].asString() || model_->columnId(col) != c["id"].asString()) {
            return false;
        }
        order.push_back(col);
        seen[col] = true;
        hidden[col] = c["hidden"].asBool();
        widths[col] = static_cast<float>(c["width"].asNumber());
        modes[col] = static_cast<std::uint8_t>(c["mode"].asInt());
    }
    for (int col = 0; col < count; ++col) if (!seen[col]) order.push_back(col);
    if (count && std::all_of(hidden.begin(), hidden.end(), [](bool value) { return value; })) return false;
    double total = 0;
    for (float width : widths) total += std::max<double>(width, minColumnLogical_);
    if (total * std::max(1.f, scaleFactor()) > 1000000000.) return false;
    if (!acceptColumnLayout(order, hidden, root["frozen"].asInt())) return false;
    fullOrder_ = std::move(order);
    hidden_ = std::move(hidden);
    columnLogical_ = std::move(widths);
    colModes_ = std::move(modes);
    stretchLast_ = root["stretchLast"].asBool();
    frozenColumns_ = root["frozen"].asInt();
    applyColumnLayout();
    return true;
}

} // namespace nui

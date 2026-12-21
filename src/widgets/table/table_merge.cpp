#include "nakedui/widgets/tableview.h"
#include "nakedui/model/filter_table_model.h"

#include <algorithm>

namespace nui {
namespace {
bool intersects(const TableView::CellRange& a, const TableView::CellRange& b) {
    return a.valid() && b.valid() && a.top <= b.bottom && b.top <= a.bottom &&
           a.left <= b.right && b.left <= a.right;
}

bool crosses(int left, int right, int frozen) { return left < frozen && right >= frozen; }
}

void TableView::setConditionalFormat(ConditionalFormat format) {
    format_ = std::move(format);
    update();
}

bool TableView::rejectMerge(MergeError error) {
    mergeError_ = error;
    mergeRejected.emit(error);
    return false;
}

const TableView::Merge* TableView::mergeAt(int row, int col) const {
    if (merges_.empty() || row < 0 || col < 0) return nullptr;
    const int visual = visualColumnIndex(col);
    for (const auto& m : merges_) {
        const auto& r = m.range;
        if (row >= r.top && row <= r.bottom && visual >= r.left && visual <= r.right) return &m;
    }
    return nullptr;
}

TableView::CellRange TableView::mergedRange(int row, int col) const {
    if (const auto* m = mergeAt(row, col)) return m->range;
    return {};
}

TableView::CellPosition TableView::masterCell(int row, int col) const {
    if (!model_ || row < 0 || row >= model_->rowCount() || col < 0 || col >= columnCount()) return {};
    if (const auto* m = mergeAt(row, col)) return {m->range.top, m->columns.front()};
    return {row, col};
}

TableView::CellPosition TableView::cellAt(Point local) const {
    if (!viewport().contains(local) || local.y < headerHeight()) return {};
    return masterCell(rowAtLocal(local.y), columnIndexAt(local.x + scrollX()));
}

std::string_view TableView::cellText(int row, int col) const {
    const auto pos = masterCell(row, col);
    return pos.valid() ? model_->cellText(pos.row, pos.column) : std::string_view{};
}

std::vector<TableView::CellRange> TableView::visibleMerges() const {
    std::vector<CellRange> out;
    for (const auto& m : merges_) if (m.range.valid()) out.push_back(m.range);
    return out;
}

TableView::CellRange TableView::expandRange(CellRange range) const {
    // 扩大一边可能触及另一块合并区域，直至边界不再变化。
    bool changed;
    do {
        changed = false;
        for (const auto& m : merges_) {
            const auto& r = m.range;
            if (!intersects(range, r)) continue;
            if (r.top < range.top) { range.top = r.top; changed = true; }
            if (r.bottom > range.bottom) { range.bottom = r.bottom; changed = true; }
            if (r.left < range.left) { range.left = r.left; changed = true; }
            if (r.right > range.right) { range.right = r.right; changed = true; }
        }
    } while (changed);
    return range;
}

bool TableView::mergeCells(CellRange range) {
    if (!model_ || !range.valid() || range.bottom >= model_->rowCount() || range.right >= visibleColumnCount() ||
        (range.top == range.bottom && range.left == range.right)) return rejectMerge(MergeError::InvalidRange);
    if (isEditing()) return rejectMerge(MergeError::ActiveEditor);
    if (crosses(range.left, range.right, frozenColumns_)) return rejectMerge(MergeError::FrozenBoundary);
    for (const auto& m : merges_)
        if (intersects(range, m.range)) return rejectMerge(MergeError::Overlap);

    Merge m;
    m.range = range;
    m.columns.assign(columnOrder_.begin() + range.left, columnOrder_.begin() + range.right + 1);
    for (int col : m.columns) m.columnIds.emplace_back(model_->columnId(col));
    for (int r = range.top; r <= range.bottom; ++r) {
        const auto id = model_->recordId(r);
        if (!id || model_->rowForRecord(id) != r) {
            // 无稳定行标识的静态模型只保留到下次结构重置。
            if (dynamic_cast<FilterValueProvider*>(model_) || dynamic_cast<SortableTableModel*>(model_))
                return rejectMerge(MergeError::NoStableRecords);
            m.records.clear();
            break;
        }
        m.records.push_back(id);
    }
    cancelQuery();
    merges_.push_back(std::move(m));
    if (merges_.size() == 1) watchMerges();
    mergeError_ = MergeError::None;
    update();
    return true;
}

bool TableView::unmergeCell(int row, int col) {
    const auto* m = mergeAt(row, col);
    if (!m) return rejectMerge(MergeError::InvalidRange);
    if (isEditing()) return rejectMerge(MergeError::ActiveEditor);
    cancelQuery();
    merges_.erase(merges_.begin() + (m - merges_.data()));
    if (merges_.empty()) mergeChecks_.clear();
    mergeError_ = MergeError::None;
    update();
    return true;
}

void TableView::clearMerges() {
    if (merges_.empty()) return;
    cancelQuery();
    mergeChecks_.clear();
    merges_.clear();
    mergeError_ = MergeError::None;
    positionEditor();
    update();
}

bool TableView::acceptColumnLayout(const std::vector<int>& order, const std::vector<bool>& hidden, int frozen) {
    if (merges_.empty()) return true;
    std::vector<int> indices(order.size(), -1);
    int next = 0;
    for (int col : order) if (!hidden[col]) indices[col] = next++;
    for (const auto& m : merges_) {
        int expected = indices[m.columns.front()];
        if (expected < 0) return rejectMerge(MergeError::SplitColumns);
        for (int col : m.columns)
            if (indices[col] != expected++) return rejectMerge(MergeError::SplitColumns);
        if (crosses(indices[m.columns.front()], expected - 1, frozen))
            return rejectMerge(MergeError::FrozenBoundary);
    }
    mergeError_ = MergeError::None;
    return true;
}

bool TableView::acceptRowOrder(const TableModel::RowLocator& locate) {
    for (const auto& m : merges_) {
        if (m.records.size() < 2) continue;
        const int first = locate(m.records.front());
        // 可以整块筛掉，不能拆散或调换主格。
        for (size_t i = 1; i < m.records.size(); ++i)
            if (locate(m.records[i]) != (first < 0 ? -1 : first + static_cast<int>(i)))
                return rejectMerge(MergeError::SplitRows);
    }
    mergeError_ = MergeError::None;
    return true;
}

bool TableView::acceptFilterEdit(std::uint64_t id, int col, std::string_view text) {
    auto* root = model_->recordSource();
    if (!root) return false;
    const int row = root->rowForRecord(id);
    if (row < 0) return false;
    bool was = true, next = true;
    for (auto* p = dynamic_cast<FilterTableModel*>(model_); p; p = dynamic_cast<FilterTableModel*>(p->source())) {
        const auto& f = p->filter();
        for (int c = 0; c < std::min(root->columnCount(), static_cast<int>(f.columns.size())); ++c) {
            if (!f.columnBlocked(c) && f.columnValues(c).empty()) continue;
            const auto old = root->cellText(row, c);
            was &= f.accepts(old, c);
            next &= f.accepts(c == col ? text : old, c);
        }
    }
    if (was == next) return true;
    for (const auto& m : merges_) {
        if (m.records.size() < 2) continue;
        if (std::find(m.records.begin(), m.records.end(), id) != m.records.end() ||
            (next && m.range.valid() && row > root->rowForRecord(m.records.front()) &&
             row < root->rowForRecord(m.records.back()))) return rejectMerge(MergeError::SplitRows);
    }
    return true;
}

void TableView::watchMerges() {
    mergeChecks_.clear();
    auto* root = model_->recordSource();
    mergeSource_ = root ? root->modelGuard() : Guard{};
    // 每个视图独立持有连接。换源、解除合并或析构后，不再限制共享同一模型的其它视图。
    for (auto* layer = model_; layer;) {
        mergeChecks_.push_back(layer->orderChecks_.scopedConnect(guard(),
            [this](const TableModel::RowLocator& locate, bool* allowed) {
                if (*allowed) *allowed = acceptRowOrder(locate);
            }));
        auto* proxy = dynamic_cast<FilterTableModel*>(layer);
        layer = proxy ? proxy->source() : nullptr;
    }
    if (root && root != model_)
        mergeChecks_.push_back(root->editChecks_.scopedConnect(guard(),
            [this](std::uint64_t record, int col, std::string_view text, bool* allowed) {
                if (*allowed) *allowed = acceptFilterEdit(record, col, text);
            }));
}

void TableView::refreshMerges(bool rowsChanged) {
    if (merges_.empty()) return;
    auto* root = model_->recordSource();
    const bool sameSource = root && mergeSource_.sameSource(root->modelGuard());
    const auto resolve = [&](Merge& m) {
        if (!sameSource || (rowsChanged && m.records.empty())) return false;
        const int left = visualColumnIndex(m.columns.front());
        if (left < 0) return false;
        for (size_t i = 0; i < m.columns.size(); ++i) {
            const int col = m.columns[i];
            if (visualColumnIndex(col) != left + static_cast<int>(i) ||
                (rowsChanged && model_->columnId(col) != m.columnIds[i])) return false;
        }
        m.range.left = left;
        m.range.right = left + static_cast<int>(m.columns.size()) - 1;
        if (crosses(left, m.range.right, frozenColumns_)) return false;
        if (!rowsChanged) return true;
        const int top = model_->rowForRecord(m.records.front());
        for (size_t i = 0; i < m.records.size(); ++i) {
            const int expected = top < 0 ? -1 : top + static_cast<int>(i);
            if (root->rowForRecord(m.records[i]) < 0 || model_->rowForRecord(m.records[i]) != expected)
                return false;
        }
        m.range.top = top;
        m.range.bottom = top < 0 ? -1 : top + static_cast<int>(m.records.size()) - 1;
        return true;
    };
    for (auto& m : merges_) if (!resolve(m)) m.columns.clear();
    const auto removed = std::erase_if(merges_, [](const Merge& m) { return m.columns.empty(); });
    if (merges_.empty()) mergeChecks_.clear();
    if (removed) rejectMerge(MergeError::SourceChanged);
}

} // namespace nui

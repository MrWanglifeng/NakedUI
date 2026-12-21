#include "table_history.h"
#include <unordered_map>

namespace nui {
namespace {
struct Batch {
    explicit Batch(TableModel& m) : source(m), life(m.modelGuard()) { source.beginBatchEdit(); }
    ~Batch() { if (life.alive()) source.endBatchEdit(); }
    TableModel& source;
    Guard life;
};

int uniqueColumn(const TableModel& source, const std::string& id) {
    int found = -1;
    for (int c = 0; c < source.columnCount(); ++c) {
        if (source.columnId(c) != id) continue;
        if (found >= 0) return -1;
        found = c;
    }
    return found;
}
} // namespace

void TableView::syncHistorySource() {
    auto* source = model_ ? model_->recordSource() : nullptr;
    const auto life = source ? source->modelGuard() : Guard{};
    if (!historySource_.sameSource(life)) {
        historySource_ = life;
        history_.clear();
    }
}

void TableView::setUndoEnabled(bool on) {
    if (undoEnabled_ == on) return;
    undoEnabled_ = on;
    history_.clear();
}

UndoResult TableView::undo() {
    if (!undoEnabled_ || !isEnabled() || isEditing()) return {UndoError::Rejected};
    return history_.undo();
}

UndoResult TableView::redo() {
    if (!undoEnabled_ || !isEnabled() || isEditing()) return {UndoError::Rejected};
    return history_.redo();
}

TableOperation::TableOperation(TableView& view) : view_(view), enabled_(view.undoEnabled_) {
    if (!enabled_) return;
    viewLife_ = view.guard();
    model_ = view.model_;
    modelLife_ = model_ ? model_->modelGuard() : Guard{};
    source_ = model_ ? model_->recordSource() : nullptr;
    sourceLife_ = view.historySource_;
}

bool TableOperation::capture(int row, int col, Change& cell) const {
    if (viewLife_.expired() || modelLife_.expired() || sourceLife_.expired() ||
        view_.model_ != model_ || model_->recordSource() != source_) return false;
    cell.record = model_->recordId(row);
    cell.column = model_->columnId(col);
    if (!cell.record || cell.column.empty()) return false;
    const int r = source_->rowForRecord(cell.record), c = uniqueColumn(*source_, cell.column);
    if (r < 0 || r >= source_->rowCount() || source_->recordId(r) != cell.record || c < 0) return false;
    cell.before = source_->cellText(r, c);
    return true;
}

bool TableOperation::complete(Change& cell) const {
    if (sourceLife_.expired()) return false;
    const int r = source_->rowForRecord(cell.record), c = uniqueColumn(*source_, cell.column);
    if (r < 0 || r >= source_->rowCount() || source_->recordId(r) != cell.record || c < 0) return false;
    cell.after = source_->cellText(r, c);
    return true;
}

void TableOperation::finish(const char* label) {
    if (!enabled_ || viewLife_.expired() || !view_.undoEnabled_ || view_.model_ != model_ ||
        !view_.historySource_.sameSource(sourceLife_)) return;
    if (invalid_) {
        view_.history_.clear();
        if (viewLife_.alive()) view_.history_.failed.emit({UndoError::MissingTarget});
        return;
    }
    if (changes_.empty()) return;
    view_.history_.pushExecuted({label, [source = source_, life = sourceLife_,
                                       cells = std::move(changes_)](bool redo) -> UndoResult {
        if (life.expired()) return {UndoError::MissingTarget};
        return replay(*source, cells, redo);
    }});
}

UndoResult TableOperation::replay(TableModel& source, const std::vector<Change>& cells, bool redo) {
    // 先核对全批的原值与可写性，再开始任何写入。筛选后不可见的记录仍按源模型 ID 定位。
    std::unordered_map<std::string, int> columns;
    for (int c = 0; c < source.columnCount(); ++c) {
        const auto [it, inserted] = columns.emplace(source.columnId(c), c);
        if (!inserted) it->second = -1;
    }
    const auto apply = [&](const Change& cell, bool forward, bool checkOnly) -> UndoResult {
        const auto it = columns.find(cell.column);
        const int row = source.rowForRecord(cell.record);
        if (row < 0 || row >= source.rowCount() || source.recordId(row) != cell.record ||
            it == columns.end() || it->second < 0 || it->second >= source.columnCount() ||
            source.columnId(it->second) != cell.column)
            return {UndoError::MissingTarget, cell.record, cell.column};
        const int col = it->second;
        if (source.cellText(row, col) != (forward ? cell.before : cell.after))
            return {UndoError::Conflict, cell.record, cell.column};
        if (!source.isCellEditable(row, col) ||
            (!checkOnly && !source.setCellText(row, col, forward ? cell.after : cell.before)))
            return {UndoError::Rejected, cell.record, cell.column};
        return {};
    };
    for (const auto& cell : cells) {
        if (auto result = apply(cell, redo, true); !result) return result;
    }
    Batch batch(source);
    for (size_t i = 0; i < cells.size(); ++i) {
        if (batch.life.expired()) return {UndoError::MissingTarget, cells[i].record, cells[i].column};
        auto result = apply(cells[i], redo, false);
        if (result) continue;
        while (i != 0) {
            --i;
            if (batch.life.expired() || !apply(cells[i], !redo, false))
                result = {UndoError::RollbackFailed, cells[i].record, cells[i].column};
        }
        return result;
    }
    return {};
}
} // namespace nui

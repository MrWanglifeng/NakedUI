#include "nakedui/model/vector_table_model.h"

#include <algorithm>

namespace nui {

namespace {

const std::string& emptyCell() {
    static const std::string kEmpty;
    return kEmpty;
}

} // namespace

// ------------------------------------------------------------------ 只读查询

std::string_view VectorTableModel::cellText(int row, int col) const {
    if (row < 0 || col < 0 || row >= rowCount() || col >= columns_) return {};
    return rows_[static_cast<size_t>(phys(row))][static_cast<size_t>(col)];
}

int VectorTableModel::cellAlign(int row, int col) const {
    (void)row;
    if (col < 0 || col >= columns_) return AlignLeft | AlignVCenter;
    return aligns_[static_cast<size_t>(col)];
}

std::string_view VectorTableModel::headerText(int col) const {
    if (col < 0 || col >= static_cast<int>(headers_.size())) return {};
    return headers_[static_cast<size_t>(col)];
}

const std::string& VectorTableModel::cell(int row, int col) const {
    if (row < 0 || col < 0 || row >= rowCount() || col >= columns_) return emptyCell();
    return rows_[static_cast<size_t>(phys(row))][static_cast<size_t>(col)];
}

// ------------------------------------------------------------------ 结构变更

void VectorTableModel::setRowCount(int n) {
    const int want = std::max(0, n);
    if (want == rowCount()) return;
    // 新增行按当前列数铺成空格子；已有行的内容不动
    rows_.resize(static_cast<size_t>(want), std::vector<std::string>(static_cast<size_t>(columns_)));
    order_.clear();   // 行数变了，显示顺序映射作废（退回原始顺序）
    changed.emit();
}

void VectorTableModel::setColumnCount(int n) {
    const int want = std::max(0, n);
    if (want == columns_) return;
    columns_ = want;
    normalize();
    changed.emit();
}

void VectorTableModel::setHeaders(std::vector<std::string> headers) {
    // 表头数量即列数：这张表有几列本来就要靠表头说清楚，
    // 两处各写一遍只会写出不一致的状态。
    const int want = static_cast<int>(headers.size());
    headers_ = std::move(headers);
    const bool colsChanged = (want != columns_);
    columns_ = want;
    normalize();
    if (colsChanged) changed.emit();
}

// ------------------------------------------------------------------ 内容变更

bool VectorTableModel::setCell(int row, int col, std::string text) {
    if (row < 0 || col < 0 || row >= rowCount() || col >= columns_) return false;
    std::string& slot = rows_[static_cast<size_t>(phys(row))][static_cast<size_t>(col)];
    if (slot == text) return true;  // 值没变就不发信号，别白脏一格
    slot = std::move(text);
    if (batchDepth_ > 0) {
        const Rect cell(col, row, 1, 1);
        dirtyCells_ = dirtyCells_.isEmpty() ? cell : dirtyCells_.united(cell);
    } else {
        cellChanged.emit(row, col);
    }
    return true;
}

void VectorTableModel::endBatchEdit() {
    if (batchDepth_ == 0 || --batchDepth_ != 0 || dirtyCells_.isEmpty()) return;
    const Rect dirty = dirtyCells_;
    dirtyCells_ = {};
    notifyDataChanged(dirty.y, dirty.bottom() - 1, dirty.x, dirty.right() - 1);
}

void VectorTableModel::setRow(int row, std::vector<std::string> texts) {
    if (row < 0 || row >= rowCount()) return;
    const int count = std::min(columns_, static_cast<int>(texts.size()));
    for (int c = 0; c < count; ++c) setCell(row, c, std::move(texts[static_cast<size_t>(c)]));
}

void VectorTableModel::setColumnAlign(int col, int align) {
    if (col < 0 || col >= columns_) return;
    if (aligns_[static_cast<size_t>(col)] == align) return;
    aligns_[static_cast<size_t>(col)] = align;
    // 整列都要重画：逐格发信号比一次整表失效还贵
    changed.emit();
}

void VectorTableModel::clear() {
    if (rows_.empty() && columns_ == 0 && headers_.empty()) return;
    rows_.clear();
    headers_.clear();
    aligns_.clear();
    order_.clear();
    columns_ = 0;
    changed.emit();
}

// ------------------------------------------------------------------ 排序

bool VectorTableModel::sortByColumn(int col, SortOrder order, const CellComparator* cmp) {
    if (col < 0 || col >= columns_) return false;
    const int n = rowCount();
    if (order == SortOrder::None) {
        // 三态的第三下：退回原始（导入）顺序
        if (order_.empty()) return true;
        order_.clear();
        changed.emit();
        return true;
    }
    if (n <= 0) return true;

    std::vector<int> pos(static_cast<size_t>(n));
    for (int r = 0; r < n; ++r) pos[static_cast<size_t>(r)] = r;

    const NumberComparator numeric;
    const TextComparator text;
    // 默认按整列类型选一套序：半列数字半列文本时"逐对判断"不满足传递性，
    // 那会让 std::sort 走进未定义行为（真的会越界）。
    const CellComparator* use = cmp;
    if (!use) use = columnLooksNumeric(*this, col) ? static_cast<const CellComparator*>(&numeric)
                                                   : static_cast<const CellComparator*>(&text);
    if (!sortRowsByColumn(pos, *this, col, *use, order)) return false;

    // 排的是"显示位置"，再复合到物理行上：rows_ 一动不动，取消排序随时能还原。
    std::vector<int> next(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) next[static_cast<size_t>(i)] = phys(pos[static_cast<size_t>(i)]);
    order_ = std::move(next);
    changed.emit();
    return true;
}

// ------------------------------------------------------------------ 内部

void VectorTableModel::normalize() {
    for (auto& row : rows_) row.resize(static_cast<size_t>(columns_));
    aligns_.resize(static_cast<size_t>(columns_), AlignLeft | AlignVCenter);
    headers_.resize(static_cast<size_t>(columns_));
}

} // namespace nui

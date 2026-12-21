#include "nakedui/model/vector_table_model.h"

#include <algorithm>
#include <numeric>
#include <typeinfo>

namespace nui {

namespace {

const std::string& emptyCell() {
    static const std::string kEmpty;
    return kEmpty;
}

} // namespace

class VectorTableModel::Snapshot final : public TableReadSnapshot {
public:
    explicit Snapshot(const VectorTableModel& model)
        : TableReadSnapshot(model.snapshotVersion()), rows_(model.rowCount()), columns_(model.columnCount()),
          firstId_(model.firstRecordId_), blocks_(model.blocks_.begin(), model.blocks_.end()), order_(model.order_) {}
    int rowCount() const override { return rows_; }
    int columnCount() const override { return columns_; }
    std::string_view cellText(int row, int col) const override {
        if (row < 0 || row >= rows_ || col < 0 || col >= columns_) return {};
        const int index = physical(row);
        return (*blocks_[index / blockSize])[index % blockSize][col];
    }
    std::uint64_t recordId(int row) const override {
        return row >= 0 && row < rows_ ? firstId_ + physical(row) : 0;
    }
private:
    int physical(int row) const { return order_.empty() ? row : order_[row]; }
    int rows_, columns_;
    std::uint64_t firstId_;
    std::vector<std::shared_ptr<const Block>> blocks_;
    std::vector<int> order_;
};

std::shared_ptr<const TableReadSnapshot> VectorTableModel::readSnapshot() const {
    // 派生类可能改写了 cellText 或 rowMatches，不能默认按原始存储替代它。
    if (batchDepth_ || typeid(*this) != typeid(VectorTableModel)) return {};
    return std::make_shared<Snapshot>(*this);
}

VectorTableModel::Block& VectorTableModel::writableBlock(int index) {
    auto& block = blocks_[index];
    if (block.use_count() > 1) block = std::make_shared<Block>(*block);
    return *block;
}

// ------------------------------------------------------------------ 只读查询

std::string_view VectorTableModel::cellText(int row, int col) const {
    if (row < 0 || col < 0 || row >= rowCount() || col >= columns_) return {};
    return physicalRow(phys(row))[col];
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
    return physicalRow(phys(row))[col];
}

// ------------------------------------------------------------------ 结构变更

std::uint64_t VectorTableModel::recordId(int row) const {
    if (row < 0 || row >= rowCount()) return 0;
    return firstRecordId_ + static_cast<std::uint64_t>(phys(row));
}

int VectorTableModel::rowForRecord(std::uint64_t id) const {
    if (id < firstRecordId_ || id - firstRecordId_ >= static_cast<std::uint64_t>(rowCount_)) return -1;
    const int index = static_cast<int>(id - firstRecordId_);
    return inverseOrder_.empty() ? index : inverseOrder_[index];
}

void VectorTableModel::setColumnReadOnly(int col, bool readOnly) {
    if (col < 0 || col >= columns_ || readOnly_[col] == readOnly) return;
    readOnly_[col] = readOnly;
    changed.emit();
}

bool VectorTableModel::isCellEditable(int row, int col) const {
    return row >= 0 && row < rowCount() && col >= 0 && col < columns_ && !readOnly_[col];
}

void VectorTableModel::setRowCount(int n) {
    const int want = std::max(0, n);
    if (want == rowCount()) return;
    // 缩表后不复用已删除记录的 ID，避免旧历史误写后来补入的新行。
    invalidateSnapshots();
    if (want < rowCount()) firstRecordId_ += rowCount_;
    // 新增行按当前列数铺成空格子；已有行的内容不动
    const int count = want / blockSize + (want % blockSize != 0);
    blocks_.resize(count);
    for (int i = std::min(rowCount_, want) / blockSize; i < count; ++i) {
        if (!blocks_[i]) blocks_[i] = std::make_shared<Block>();
        writableBlock(i).resize(std::min(blockSize, want - i * blockSize), Row(columns_));
    }
    rowCount_ = want;
    order_.clear();
    inverseOrder_.clear();   // 行数变了，显示顺序映射作废（退回原始顺序）
    changed.emit();
}

std::string_view VectorTableModel::columnId(int col) const {
    if (col < 0 || col >= static_cast<int>(columnIds_.size())) return {};
    return columnIds_[col];
}

bool VectorTableModel::setColumnIds(std::vector<std::string> ids) {
    if (!ids.empty() && static_cast<int>(ids.size()) != columns_) return false;
    if (columnIds_ != ids) {
        columnIds_ = std::move(ids);
        changed.emit();
    }
    return true;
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
    const int index = phys(row);
    if (physicalRow(index)[col] == text) return true;
    if (!acceptsEdit(firstRecordId_ + index, col, text)) return false;
    invalidateSnapshots();
    writableBlock(index / blockSize)[index % blockSize][col] = std::move(text);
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
    if (!rowCount_ && columns_ == 0 && headers_.empty()) return;
    invalidateSnapshots();
    firstRecordId_ += rowCount_;
    readOnly_.clear();
    blocks_.clear();
    rowCount_ = 0;
    headers_.clear();
    columnIds_.clear();
    aligns_.clear();
    order_.clear();
    inverseOrder_.clear();
    columns_ = 0;
    changed.emit();
}

// ------------------------------------------------------------------ 排序

bool VectorTableModel::sortByColumn(int col, SortOrder order, const CellComparator* cmp) {
    if (col < 0 || col >= columns_) return false;
    const int n = rowCount();
    if (order == SortOrder::None) {
        // 三态的第三下：退回原始（导入）顺序
        return order_.empty() || applyOrder({});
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

    // 排的是"显示位置"，再复合到物理行上：数据块一动不动，取消排序随时能还原。
    std::vector<int> next(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) next[static_cast<size_t>(i)] = phys(pos[static_cast<size_t>(i)]);
    return applyOrder(std::move(next));
}

bool VectorTableModel::applyOrder(std::vector<int> order) {
    std::vector<int> inverse(order.size());
    for (int i = 0; i < static_cast<int>(order.size()); ++i) inverse[order[i]] = i;
    if (hasOrderChecks() && !acceptsOrder([&](std::uint64_t id) {
        if (id < firstRecordId_ || id - firstRecordId_ >= static_cast<std::uint64_t>(rowCount_)) return -1;
        const int index = static_cast<int>(id - firstRecordId_);
        return inverse.empty() ? index : inverse[index];
    })) return false;
    invalidateSnapshots();
    order_ = std::move(order);
    inverseOrder_ = std::move(inverse);
    changed.emit();
    return true;
}

bool VectorTableModel::sortByColumns(const std::vector<TableSortKey>& keys, const CellComparator* cmp) {
    if (keys.empty()) return false;
    if (keys.size() == 1) return sortByColumn(keys.front().column, keys.front().order, cmp);
    std::vector<bool> seen(columns_, false);
    NumberComparator number;
    TextComparator text;
    std::vector<const CellComparator*> comparators;
    for (const auto& key : keys) {
        const int col = key.column;
        if (col < 0 || col >= columns_ || seen[col] ||
            (key.order != SortOrder::Ascending && key.order != SortOrder::Descending)) return false;
        seen[col] = true;
        // 同一键只用一种比较方式，避免逐对猜测数值类型产生非传递关系。
        const CellComparator* use = cmp;
        if (!use) use = columnLooksNumeric(*this, col, rowCount()) ?
            static_cast<const CellComparator*>(&number) : static_cast<const CellComparator*>(&text);
        comparators.push_back(use);
    }
    std::vector<int> positions(rowCount_);
    std::iota(positions.begin(), positions.end(), 0);
    std::stable_sort(positions.begin(), positions.end(), [&](int a, int b) {
        for (size_t i = 0; i < keys.size(); ++i) {
            const auto& key = keys[i];
            const int result = comparators[i]->compare(cellText(a, key.column), cellText(b, key.column));
            if (result) return key.order == SortOrder::Ascending ? result < 0 : result > 0;
        }
        return false;
    });
    for (int& row : positions) row = phys(row);
    return applyOrder(std::move(positions));
}

// ------------------------------------------------------------------ 内部

void VectorTableModel::normalize() {
    invalidateSnapshots();
    readOnly_.resize(static_cast<size_t>(columns_));
    if (!columnIds_.empty()) columnIds_.resize(static_cast<size_t>(columns_));
    if (rowCount_ && physicalRow(0).size() != static_cast<size_t>(columns_)) {
        for (int i = 0; i < static_cast<int>(blocks_.size()); ++i)
            for (auto& row : writableBlock(i)) row.resize(static_cast<size_t>(columns_));
    }
    aligns_.resize(static_cast<size_t>(columns_), AlignLeft | AlignVCenter);
    headers_.resize(static_cast<size_t>(columns_));
}

} // namespace nui

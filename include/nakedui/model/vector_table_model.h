// NakedUI - 内置的内存表模型
//
// 把 std::vector<std::string> 包成 TableModel：写法和 QStandardItemModel 一个定位，
// 是"只想放一张静态表"时的默认实现，不是唯一实现。
#pragma once

#include "table_model.h"

#include <string>
#include <vector>

namespace nui {

class VectorTableModel : public TableModel, public SortableTableModel {
public:
    VectorTableModel() = default;

    // SortableTableModel：稳定排序，相等行保持原有先后。
    // 排序只动"显示顺序"（order_），数据块永远保持导入时的物理顺序，
    // 所以 order == None 能一键退回原始顺序，编辑也照旧落在物理行上。
    // 列越界返回 false。cmp 为空用 SmartComparator。
    bool sortByColumn(int col, SortOrder order, const CellComparator* cmp = nullptr) override;
    bool sortByColumns(const std::vector<TableSortKey>& keys, const CellComparator* cmp = nullptr) override;

    int rowCount() const override { return rowCount_; }
    std::shared_ptr<const TableReadSnapshot> readSnapshot() const override;
    int columnCount() const override { return columns_; }

    std::string_view cellText(int row, int col) const override;
    int cellAlign(int row, int col) const override;
    std::string_view headerText(int col) const override;
    std::string_view columnId(int col) const override;
    bool setColumnIds(std::vector<std::string> ids);
    std::uint64_t recordId(int row) const override;
    int rowForRecord(std::uint64_t id) const override;
    void setColumnReadOnly(int col, bool readOnly);
    bool isCellEditable(int row, int col) const override;

    // ---- 结构变更：都发 changed（整表失效），行/列越界一律按 0 处理 ----
    void setRowCount(int n);
    void setColumnCount(int n);
    void setHeaders(std::vector<std::string> headers);

    // ---- 内容变更：真的变了才发 cellChanged(row, col) ----
    // 返回 false 表示越界被丢弃（不崩、不发信号）。
    // 写入后旧的 cellText() 视图可能失效（vector 扩容），只保证一帧内有效。
    bool setCell(int row, int col, std::string text);
    // 写整行：逐格发 cellChanged，View 只脏真正变了的那些格子
    void setRow(int row, std::vector<std::string> texts);

    // TableModel 的可编辑入口：等价于 setCell
    bool setCellText(int row, int col, std::string text) override {
        return isCellEditable(row, col) && setCell(row, col, std::move(text));
    }
    void beginBatchEdit() override { ++batchDepth_; }
    void endBatchEdit() override;

    // 每列的对齐（AlignLeft / AlignHCenter / AlignRight | AlignVCenter），越界忽略
    void setColumnAlign(int col, int align);

    // 清空所有内容与结构（已经空着就不发信号）
    void clear();

    // 原始存储（调试 / 测试用；改它不会发任何通知）
    const std::string& cell(int row, int col) const;

private:
    void normalize();  // 把每行补齐/截到 columns_，aligns_ 同宽
    bool applyOrder(std::vector<int> order);
    int phys(int row) const {
        return order_.empty() ? row : order_[static_cast<std::size_t>(row)];
    }

    // 分块共享。快照只复制块引用和显示顺序，编辑仅分离被写入的块。
    static constexpr int blockSize = 512;
    using Row = std::vector<std::string>;
    using Block = std::vector<Row>;
    class Snapshot;
    const Row& physicalRow(int row) const { return (*blocks_[row / blockSize])[row % blockSize]; }
    Block& writableBlock(int index);
    int rowCount_ = 0;
    std::vector<std::shared_ptr<Block>> blocks_;
    std::vector<std::string> headers_;
    std::vector<std::string> columnIds_;
    std::uint64_t firstRecordId_ = 1;
    std::vector<int> inverseOrder_;
    std::vector<bool> readOnly_;
    std::vector<int> aligns_;
    std::vector<int> order_;   // 显示行 -> 物理行；空 = 未排序（原始顺序）
    int columns_ = 0;
    int batchDepth_ = 0;
    Rect dirtyCells_;    // x/y 分别为列号、行号
};

} // namespace nui

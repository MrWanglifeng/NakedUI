// NakedUI - 筛选代理模型
//
// 用法和 QSortFilterProxyModel 一样：夹在 View 与真正的数据 Model 之间，
// View 只看到"筛完的行"，源 Model 一行都不改。
//
// 为什么不用"写死一个 VectorTableModel 子类"：筛选是视图层的能力，
// 数据可能来自数据库游标、现算的公式表，谁也不该为了能被筛选改自己的存储。
//
// 三个必须说清的点（也是三个坑）：
//   1. 行号会变：displayRow（View 看到的）≠ sourceRow（数据里的）。
//      外面要写数据、要比对，一律用 sourceRow(displayRow)。
//   2. 重扫是 O(源行数)：值集合筛选没有索引，1000 万行就是 1000 万次 rowMatches。
//      实测（20 线程的 13900K 级机器，Release）1000 万行筛出 250 万行约 155 ms，
//      其中覆写算术 rowMatches 只比默认实现快 7%——因为默认实现也只取被筛的那一列、
//      命中的是静态字面量。真正的成本是逐行判定本身和 250 万行结果表的增长，
//      不是"拼不拼字符串"。（别信"覆写就能压到毫秒"，那是想当然；数字见 DEVELOPMENT §4.3）
//   3. 源 Model 的 cellChanged 要按行号翻译后再转发，否则 View 会脏错行。
#pragma once

#include "table_model.h"

#include <utility>
#include <vector>

namespace nui {

class FilterTableModel : public TableModel, public FilterValueProvider, public SortableTableModel {
public:
    FilterTableModel() = default;
    ~FilterTableModel() override;

    FilterTableModel(const FilterTableModel&) = delete;
    FilterTableModel& operator=(const FilterTableModel&) = delete;

    // 不持有源模型；传 nullptr 断开旧源
    void setSource(TableModel* src);
    TableModel* source() const { return src_; }

    // ---- 筛选 ----
    const TableFilter& filter() const { return filter_; }
    void setFilter(TableFilter f);
    bool trySetFilter(TableFilter f);          // 重扫 → changed
    void setColumnFilter(int col, std::vector<std::string> values);
    void clearFilters();
    int matchedRows() const { return static_cast<int>(rows_.size()); }
    int scannedRows() const { return scanned_; }        // 上次扫描了多少源行（诊断用）

    // ---- 行号映射 ----
    int sourceRow(int displayRow) const;
    int displayRowOf(int sourceRow) const;   // 二分；不在结果里返回 -1

    // ---- 值集合的候选值（PipeUI 的"级联"语义）----
    // cascade = false：这一列的全量去重值（来自常驻索引，不随筛选变化）。
    // cascade = true ：其它列有筛选时，只统计"其它列仍然通过"的行。
    // 本列自己的条件不计入级联 —— 否则越筛候选越少，面板里就"选不回来"了。
    std::vector<std::string> uniqueValues(int col, bool cascade = true) const;

    // ---- 值索引（常驻）----
    // 索引按列懒建，建好之后一直留着：排序、改筛选都不会让它作废。
    // 行的内容或数量变了（导入/清空/重载）由这里失效：
    //   行数变了会自动发现；行数不变但整批换数据（同规模重载）请显式调 invalidateValueIndex()。
    // 想要"导入完成时就建好、面板零等待"，导入后调一次 buildValueIndex()。
    void buildValueIndex(int col = -1) const;       // col < 0 = 所有列
    void invalidateValueIndex(int col = -1) const;  // col < 0 = 所有列
    bool hasValueIndex(int col) const;
    int valueIndexSize(int col) const;              // 去重后的值个数（未建 = -1）

    // ---- FilterValueProvider：表头漏斗弹层直接用这三个 ----
    std::vector<std::string> filterValues(int col, bool cascade = true) const override {
        return uniqueValues(col, cascade);
    }
    std::vector<std::string> columnFilter(int col) const override { return filter_.columnValues(col); }
    bool columnFilterNone(int col) const override { return filter_.columnBlocked(col); }
    void applyColumnFilter(int col, std::vector<std::string> values) override {
        setColumnFilter(col, std::move(values));
    }
    void applyColumnNone(int col) override {
        TableFilter f = filter_;
        f.setColumnNone(col);
        setFilter(std::move(f));   // 走 setFilter：重扫 + 发 changed，和别的筛选入口一条路
    }

    // SortableTableModel：转给源模型；源不是 SortableTableModel 就返回 false（View 不改箭头）
    bool sortByColumn(int col, SortOrder order, const CellComparator* cmp = nullptr) override;
    bool sortByColumns(const std::vector<TableSortKey>& keys, const CellComparator* cmp = nullptr) override;

    // ---- TableModel ----
    int rowCount() const override;
    std::shared_ptr<const TableReadSnapshot> readSnapshot() const override;
    int columnCount() const override;
    std::string_view cellText(int row, int col) const override;
    int cellAlign(int row, int col) const override;
    std::string_view headerText(int col) const override;
    std::string_view columnId(int col) const override { return src_ ? src_->columnId(col) : std::string_view{}; }
    std::uint64_t recordId(int row) const override {
        const int source = sourceRow(row);
        return source >= 0 ? src_->recordId(source) : 0;
    }
    int rowForRecord(std::uint64_t id) const override {
        return src_ ? displayRowOf(src_->rowForRecord(id)) : -1;
    }
    TableModel* recordSource() override { return src_ ? src_->recordSource() : nullptr; }
    bool isCellEditable(int row, int col) const override {
        const int source = sourceRow(row);
        return source >= 0 && src_->isCellEditable(source, col);
    }
    void cellPaint(int row, int col, Canvas& c, const Rect& cell, const CellState& st) override;
    bool setCellText(int row, int col, std::string text) override;
    void beginBatchEdit() override;
    void endBatchEdit() override;
    // 格内部件协议也要转：代理是 View 眼里的 Model，漏转一个虚函数，
    // 上层看到的就是"部件列在筛选后就消失了"。
    void cellLayout(int row, int col, const CellMetrics& m, CellLayout& out) const override;
    bool cellPartActivated(int row, int col, std::uint16_t id) override;

    int liveConnections() const { return static_cast<int>(sourceConnections_.size()); }

private:
    friend class TableView;
    bool publishFilter(TableFilter filter, std::vector<int> rows, int scanned);
    void rescan();
    void ensureValueColumn(int col) const; // 行数变了/没建过 → 建这一列；建过就直接用
    void buildValueColumn(int col) const;  // 只建某一列的 distinct 值索引
    void disconnectSource();
    void onSourceChanged();
    void onSourceCellChanged(int row, int col);
    void onSourceDataChanged(int firstRow, int lastRow, int firstCol, int lastCol);

    TableModel* src_ = nullptr;
    TableFilter filter_;
    std::vector<int> rows_;      // 匹配的源行号，升序
    int scanned_ = 0;

    Guard sourceGuard_;
    std::vector<Connection> sourceConnections_;
    int batchDepth_ = 0;
    TableModel* batchSource_ = nullptr;
    bool batchReset_ = false;
    Rect batchRange_;   // x 是模型列，y 是源行

    // 值集合索引：建好常驻，改筛选不丢；源数据重置、增删行时作废。
    // 按列懒建而不是一次性建全表：点开「规格」只扫规格这一列，别为它顺带把 8 列都哈希一遍。
    mutable std::vector<std::vector<std::string>> valueCache_;
    mutable std::vector<char> valueCacheBuilt_;
    mutable int valueCacheRows_ = -1;   // 建索引时的源行数；变了就说明换了一批数据
};

} // namespace nui

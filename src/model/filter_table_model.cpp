#include "nakedui/model/filter_table_model.h"

#include <algorithm>
#include <cstdint>
#include <unordered_set>

namespace nui {

FilterTableModel::~FilterTableModel() { disconnectSource(); }

void FilterTableModel::disconnectSource() {
    if (!src_) return;
    if (changedConn_) src_->changed.disconnect(changedConn_);
    if (cellConn_) src_->cellChanged.disconnect(cellConn_);
    if (dataConn_) src_->dataChanged.disconnect(dataConn_);
    changedConn_ = 0;
    cellConn_ = 0;
    dataConn_ = 0;
}

void FilterTableModel::setSource(TableModel* src) {
    if (src == src_) return;
    disconnectSource();
    src_ = src;
    invalidateValueIndex();   // 换源 = 换了一份数据，值索引整体作废
    if (src_) {
        changedConn_ = src_->changed.connect([this] { onSourceChanged(); });
        cellConn_ = src_->cellChanged.connect([this](int row, int col) { onSourceCellChanged(row, col); });
        dataConn_ = src_->dataChanged.connect(
            [this](int r0, int r1, int c0, int c1) { onSourceDataChanged(r0, r1, c0, c1); });
    }
    rescan();
}

void FilterTableModel::setFilter(TableFilter f) {
    filter_ = std::move(f);
    rescan();
}

void FilterTableModel::setColumnFilter(int col, std::vector<std::string> values) {
    filter_.setColumn(col, std::move(values));
    rescan();
}

void FilterTableModel::clearFilters() {
    if (filter_.empty()) return;
    filter_.clear();
    rescan();
}

void FilterTableModel::rescan() {
    rows_.clear();
    scanned_ = 0;
    // 注意：这里**不**清值索引。筛选只改"哪些行通过"，不改变列里出现过哪些值；
    // 以前每次重扫都把索引扔掉，于是每换一次筛选、每排一次序，面板首开都要重建一遍。
    if (src_) {
        const int n = src_->rowCount();
        scanned_ = n;
        if (filter_.empty()) {
            // 没筛选时不留一份 1000 万 int 的索引表：直接走"恒等映射"
            rows_.shrink_to_fit();
        } else {
            rows_.reserve(static_cast<std::size_t>(std::min(n, 1 << 20)));
            for (int r = 0; r < n; ++r)
                if (src_->rowMatches(r, filter_)) rows_.push_back(r);
        }
    }
    changed.emit();
}

int FilterTableModel::rowCount() const {
    if (!src_) return 0;
    return rows_.empty() && filter_.empty() ? src_->rowCount() : static_cast<int>(rows_.size());
}

int FilterTableModel::sourceRow(int displayRow) const {
    if (!src_) return -1;
    if (rows_.empty() && filter_.empty())
        return displayRow >= 0 && displayRow < src_->rowCount() ? displayRow : -1;
    if (displayRow < 0 || displayRow >= static_cast<int>(rows_.size())) return -1;
    return rows_[static_cast<std::size_t>(displayRow)];
}

int FilterTableModel::displayRowOf(int sourceRow) const {
    if (!src_) return -1;
    if (rows_.empty() && filter_.empty()) return sourceRow;
    auto it = std::lower_bound(rows_.begin(), rows_.end(), sourceRow);
    if (it == rows_.end() || *it != sourceRow) return -1;
    return static_cast<int>(it - rows_.begin());
}

int FilterTableModel::columnCount() const { return src_ ? src_->columnCount() : 0; }

std::string_view FilterTableModel::cellText(int row, int col) const {
    const int s = sourceRow(row);
    return s < 0 ? std::string_view{} : src_->cellText(s, col);
}

int FilterTableModel::cellAlign(int row, int col) const {
    const int s = sourceRow(row);
    return s < 0 ? (AlignLeft | AlignVCenter) : src_->cellAlign(s, col);
}

std::string_view FilterTableModel::headerText(int col) const { return src_ ? src_->headerText(col) : std::string_view{}; }

void FilterTableModel::cellPaint(int row, int col, Canvas& c, const Rect& cell, const CellState& st) {
    const int s = sourceRow(row);
    if (s >= 0 && src_) src_->cellPaint(s, col, c, cell, st);
}

void FilterTableModel::cellLayout(int row, int col, const CellMetrics& m, CellLayout& out) const {
    const int s = sourceRow(row);
    if (s < 0 || !src_) {
        out.clear();
        return;
    }
    src_->cellLayout(s, col, m, out);
}

bool FilterTableModel::cellPartActivated(int row, int col, std::uint16_t id) {
    const int s = sourceRow(row);
    if (s < 0 || !src_) return false;
    // 源 Model 改了值会发 cellChanged，本代理照常把行号翻译过去；
    // 若那一格因此掉出结果集，走的是既有的"整表重扫"路径。
    return src_->cellPartActivated(s, col, id);
}
bool FilterTableModel::setCellText(int row, int col, std::string text) {
    const int s = sourceRow(row);
    if (s < 0 || !src_) return false;
    return src_->setCellText(s, col, std::move(text));
}

std::vector<std::string> FilterTableModel::uniqueValues(int col, bool cascade) const {
    std::vector<std::string> out;
    if (!src_ || col < 0 || col >= src_->columnCount()) return out;
    const std::size_t ci = static_cast<std::size_t>(col);

    ensureValueColumn(col);

    // 没有筛选、或者只有本列在筛：直接给全量索引（本列筛了也要列出所有项，
    // 否则用户永远选不回被筛掉的值）。这两条是最常走的路径，零扫描。
    if (!cascade || filter_.empty()) return valueCache_[ci];

    TableFilter others;   // 其它列仍然生效的筛选
    others.columns = filter_.columns;
    others.none = filter_.none;
    if (col < static_cast<int>(others.columns.size())) others.columns[ci].clear();
    if (col < static_cast<int>(others.none.size())) others.none[ci] = 0;
    if (others.empty()) return valueCache_[ci];

    // 级联：候选值 = "其它列筛选后仍然存活的行"里这一列出现过的值。
    // 先把值拷进 out 再去重排序：cellText 只保证视图在本帧/本次调用内有效，
    // 把它塞进 unordered_set 当 key，后一次取格会覆盖同一块缓冲，
    // 于是新值被判成"已存在"而丢掉 —— 面板就少了一大半值，勾选状态也跟着丢。
    const int n = src_->rowCount();
    out.reserve(static_cast<std::size_t>(std::min(n, 1 << 16)));
    for (int r = 0; r < n; ++r) {
        if (!src_->rowMatches(r, others)) continue;
        const std::string_view v = src_->cellText(r, col);
        if (!v.empty()) out.emplace_back(v);
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

void FilterTableModel::ensureValueColumn(int col) const {
    const std::size_t ci = static_cast<std::size_t>(col);
    if (ci >= valueCache_.size()) {
        valueCache_.resize(ci + 1);
        valueCacheBuilt_.resize(ci + 1, 0);
    }
    // 行数变了 = 换了一批数据（导入、清空、重载）。排序/筛选不改行数，索引照旧有效。
    const int n = src_ ? src_->rowCount() : 0;
    if (valueCacheRows_ != n) {
        for (std::vector<std::string>& v : valueCache_) v.clear();
        std::fill(valueCacheBuilt_.begin(), valueCacheBuilt_.end(), 0);
        valueCacheRows_ = n;
    }
    if (!valueCacheBuilt_[ci]) buildValueColumn(col);
}

void FilterTableModel::buildValueColumn(int col) const {
    const std::size_t ci = static_cast<std::size_t>(col);
    if (ci >= valueCache_.size()) {
        valueCache_.resize(ci + 1);
        valueCacheBuilt_.resize(ci + 1, 0);
    }
    std::vector<std::string>& out = valueCache_[ci];
    out.clear();
    valueCacheBuilt_[ci] = 1;
    if (!src_ || col < 0 || col >= src_->columnCount()) return;

    // 边扫边去重：只给"新值"分配字符串，重复值直接在哈希表里查到已存的那一份。
    // 不能直接把 string_view 当哈希 key：cellText 的视图可能指向 Model 的复用缓冲
    // （gallery 的现拼列就是），下一次取格就把上一个 key 的内容改掉，表里的 key 全成脏数据。
    // 也不能先把 n 个值全拷下来再 sort+unique：104 万行 × 150 字的列等于现场拷 150MB
    // 再排 100 万条长串，点一次漏斗就卡死几秒。这里只在"没见过的值"上分配。
    const int n = src_->rowCount();
    constexpr std::uint32_t kEmptySlot = 0xFFFFFFFFu;
    out.reserve(static_cast<std::size_t>(std::min(n, 1 << 16)));
    if (n > 0) {
        std::size_t cap = 64;
        while (cap < static_cast<std::size_t>(n) * 2 && cap < (std::size_t{1} << 28)) cap <<= 1;
        std::vector<std::uint32_t> slots(cap, kEmptySlot);
        const std::uint64_t mask = cap - 1;
        int r = 0;
        for (; r < n; ++r) {
            const std::string_view v = src_->cellText(r, col);
            if (v.empty()) continue;
            std::uint64_t h = 1469598103934665603ull;   // FNV-1a
            for (unsigned char ch : v) { h ^= ch; h *= 1099511628211ull; }
            std::size_t at = static_cast<std::size_t>(h) & mask;
            bool fresh = false;
            for (;;) {
                const std::uint32_t slot = slots[at];
                if (slot == kEmptySlot) {
                    fresh = true;
                    slots[at] = static_cast<std::uint32_t>(out.size());
                    break;
                }
                if (out[slot] == v) break;              // 见过：直接用已存的那份
                at = (at + 1) & mask;
            }
            if (fresh) {
                out.emplace_back(v);
                // 装填率到 3/4 就退回"先全拷再排重"，绝不让探测环被塞满
                if ((out.size() * 4) >= (cap * 3)) { ++r; break; }
            }
        }
        if (r < n) {
            for (; r < n; ++r) {
                const std::string_view v = src_->cellText(r, col);
                if (!v.empty()) out.emplace_back(v);
            }
            std::sort(out.begin(), out.end());
            out.erase(std::unique(out.begin(), out.end()), out.end());
            return;
        }
    }
    std::sort(out.begin(), out.end());
}

void FilterTableModel::buildValueIndex(int col) const {
    if (!src_) return;
    const int cols = src_->columnCount();
    if (col >= 0) {
        if (col < cols) ensureValueColumn(col);
        return;
    }
    // 全列预建：导入完成后调一次，之后面板打开不再有任何扫描。
    // 代价是每列一份去重值常驻内存（列基数大时按需调用，别在超大表上无脑全建）。
    if (valueCacheRows_ != src_->rowCount()) {
        valueCache_.clear();
        valueCacheBuilt_.clear();
        valueCacheRows_ = src_->rowCount();
    }
    for (int c = 0; c < cols; ++c) buildValueColumn(c);
}

void FilterTableModel::invalidateValueIndex(int col) const {
    if (!src_ && col < 0) {
        valueCache_.clear();
        valueCacheBuilt_.clear();
        valueCacheRows_ = -1;
        return;
    }
    if (col < 0) {
        for (std::vector<std::string>& v : valueCache_) v.clear();
        std::fill(valueCacheBuilt_.begin(), valueCacheBuilt_.end(), 0);
        valueCacheRows_ = -1;
        return;
    }
    const std::size_t ci = static_cast<std::size_t>(col);
    if (ci < valueCacheBuilt_.size()) {
        valueCacheBuilt_[ci] = 0;
        valueCache_[ci].clear();
    }
}

bool FilterTableModel::hasValueIndex(int col) const {
    return col >= 0 && col < static_cast<int>(valueCacheBuilt_.size()) && valueCacheBuilt_[static_cast<std::size_t>(col)];
}

int FilterTableModel::valueIndexSize(int col) const {
    if (!hasValueIndex(col)) return -1;
    return static_cast<int>(valueCache_[static_cast<std::size_t>(col)].size());
}

bool FilterTableModel::sortByColumn(int col, SortOrder order, const CellComparator* cmp) {
    if (!src_) return false;
    auto* sortable = dynamic_cast<SortableTableModel*>(src_);
    if (!sortable) return false;
    // 源排序后会发 changed，本代理的 onSourceChanged 负责重扫、把新顺序映射过来。
    // SortOrder::None 也往下传：三态的第三下要能回到原始顺序。
    return sortable->sortByColumn(col, order, cmp);
}

void FilterTableModel::beginBatchEdit() {
    if (++batchDepth_ == 1 && src_) src_->beginBatchEdit();
}

void FilterTableModel::endBatchEdit() {
    if (batchDepth_ == 0 || --batchDepth_ != 0) return;
    // 内置源模型会在这里发一次 dataChanged。逐格通知的自定义源则在下面统一刷新。
    if (src_) src_->endBatchEdit();
    if (batchChanged_) {
        batchChanged_ = false;
        if (filter_.empty()) notifyAllChanged();
        else rescan();
    }
}

void FilterTableModel::onSourceChanged() {
    if (batchDepth_ > 0) {
        batchChanged_ = true;
        invalidateValueIndex();
        return;
    }
    rescan();
}

void FilterTableModel::onSourceDataChanged(int r0, int r1, int c0, int c1) {
    for (int col = c0; col <= c1 && col < static_cast<int>(valueCacheBuilt_.size()); ++col)
        invalidateValueIndex(col);
    if (batchDepth_ > 0) {
        batchChanged_ = true;
        return;
    }
    if (filter_.empty()) {
        notifyDataChanged(r0, r1, c0, c1);
        return;
    }
    // 源模型的区间可能包含原先被过滤掉的行。重建映射后再通知视图。
    rescan();
}

void FilterTableModel::onSourceCellChanged(int row, int col) {
    // 这一列的值集合可能少了旧值/多了新值：只作废这一列，下次开面板重建它
    if (col >= 0 && col < static_cast<int>(valueCacheBuilt_.size()))
        valueCacheBuilt_[static_cast<std::size_t>(col)] = 0;
    if (batchDepth_ > 0) {
        batchChanged_ = true;
        return;
    }
    // 源行号 → 显示行号；这一行可能刚变得不再匹配，也可能本来不在结果里
    const int d = displayRowOf(row);
    const bool stillMatches = src_ && src_->rowMatches(row, filter_);

    if (d >= 0 && !stillMatches) {
        rows_.erase(rows_.begin() + d);
        changed.emit();
        return;
    }
    if (d < 0 && stillMatches) {
        rescan();        // 新插进来的行：开销可控，直接重扫（一次单格编辑不值得为它写插入逻辑）
        return;
    }
    if (d >= 0) cellChanged.emit(d, col);
}

} // namespace nui

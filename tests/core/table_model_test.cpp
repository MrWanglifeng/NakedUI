// NakedUI - 表格数据层单测：越界保护、通知次数与参数、空表
// 期望输出末行 fails=0。
#include "nakedui/model/vector_table_model.h"
#include "nakedui/model/filter_table_model.h"
#include "nakedui/data/sort.h"

#include <cstdio>
#include <chrono>
#include <numeric>
#include <algorithm>
#include <random>
#include <string>
#include <utility>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const std::string& tag, const std::string& detail) {
    if (!ok) ++g_fails;
    std::printf("%s %-38s %s\n", ok ? "PASS" : "FAIL", tag.c_str(), detail.c_str());
}

void expectInt(const char* tag, int got, int want) {
    char buf[128];
    std::snprintf(buf, sizeof buf, "got=%d want=%d", got, want);
    check(got == want, tag, buf);
}

void expectStr(const char* tag, std::string_view got, std::string_view want) {
    char buf[256];
    std::snprintf(buf, sizeof buf, "got=[%.*s] want=[%.*s]", static_cast<int>(got.size()), got.data(),
                  static_cast<int>(want.size()), want.data());
    check(got == want, tag, buf);
}

// 记录通知：次数 + 参数，测试里反复用到
struct Recorder {
    int resets = 0;
    int cells = 0;
    std::vector<std::pair<int, int>> last;

    void attach(TableModel& m) {
        m.changed.connect([this]() { ++resets; });
        m.cellChanged.connect([this](int r, int c) {
            ++cells;
            last.emplace_back(r, c);
        });
    }
    void reset() {
        resets = 0;
        cells = 0;
        last.clear();
    }
};

// ---- 1. 空表：所有查询都安全 ----
void testEmpty() {
    std::printf("\n[1] 空表\n");
    VectorTableModel m;
    Recorder rec;
    rec.attach(m);

    expectInt("rowCount", m.rowCount(), 0);
    expectInt("columnCount", m.columnCount(), 0);
    expectStr("cellText(0,0)", m.cellText(0, 0), "");
    expectStr("cellText(-1,-1)", m.cellText(-1, -1), "");
    expectStr("headerText(0)", m.headerText(0), "");
    check(m.cell(0, 0).empty(), "cell(0,0) 空引用", "empty");
    check(!m.setCell(0, 0, "x"), "空表 setCell 被丢弃", "false");
    expectInt("空表 setCell 不发信号", rec.cells, 0);

    // 空表上重复 clear 不该刷屏
    m.clear();
    expectInt("空表 clear 不发信号", rec.resets, 0);
}

// ---- 2. 结构变更：只有真变了才发 changed ----
void testStructure() {
    std::printf("\n[2] 结构变更\n");
    VectorTableModel m;
    Recorder rec;
    rec.attach(m);

    m.setRowCount(3);
    expectInt("setRowCount(3) 发 1 次 changed", rec.resets, 1);
    m.setRowCount(3);
    expectInt("相同的行数不再发", rec.resets, 1);
    m.setRowCount(-5);
    expectInt("负数按 0 处理", m.rowCount(), 0);
    expectInt("setRowCount(-5) 发 changed", rec.resets, 2);

    rec.reset();
    m.setColumnCount(2);
    expectInt("setColumnCount(2) 发 1 次 changed", rec.resets, 1);
    expectInt("columnCount", m.columnCount(), 2);
    expectStr("新格子是空的", m.cellText(0, 1), "");
    m.setColumnCount(2);
    expectInt("相同列数不再发", rec.resets, 1);

    // 扩列不丢已有内容
    m.setRowCount(1);
    m.setCell(0, 0, "keep");
    m.setColumnCount(4);
    expectStr("扩列后旧内容还在", m.cellText(0, 0), "keep");
    expectStr("扩出来的列是空的", m.cellText(0, 3), "");
}

// ---- 3. 单格变更：值变了才发，参数正确 ----
void testCellSignal() {
    std::printf("\n[3] 单格通知\n");
    VectorTableModel m;
    Recorder rec;
    rec.attach(m);
    m.setRowCount(2);
    m.setColumnCount(2);
    rec.reset();

    check(m.setCell(1, 1, "abc"), "setCell 成功", "true");
    expectInt("发 1 次 cellChanged", rec.cells, 1);
    expectInt("changed 不动", rec.resets, 0);
    check(!rec.last.empty() && rec.last.back() == std::make_pair(1, 1), "参数是 (1,1)", "yes");
    expectStr("写入后能读回", m.cellText(1, 1), "abc");

    m.setCell(1, 1, "abc");
    expectInt("同值不再发信号", rec.cells, 1);

    m.setCell(1, 1, "abd");
    expectInt("改值再发一次", rec.cells, 2);
    expectStr("读回新值", m.cellText(1, 1), "abd");
}

// ---- 4. 越界：丢弃且不崩 ----
void testBounds() {
    std::printf("\n[4] 越界保护\n");
    VectorTableModel m;
    Recorder rec;
    rec.attach(m);
    m.setRowCount(2);
    m.setColumnCount(3);
    rec.reset();

    check(!m.setCell(2, 0, "x"), "行越界被丢弃", "false");
    check(!m.setCell(0, 3, "x"), "列越界被丢弃", "false");
    check(!m.setCell(-1, 0, "x"), "负行被丢弃", "false");
    check(!m.setCell(0, -1, "x"), "负列被丢弃", "false");
    expectInt("越界不发任何信号", rec.cells + rec.resets, 0);
    expectStr("越界读也是空", m.cellText(9, 9), "");

    m.setColumnAlign(9, AlignRight);
    expectInt("越界列对齐被忽略，不发信号", rec.resets, 0);
}

// ---- 5. 整行写入：只脏真正变了的格子 ----
void testRowWrite() {
    std::printf("\n[5] setRow 只脏变了的格子\n");
    VectorTableModel m;
    Recorder rec;
    rec.attach(m);
    m.setColumnCount(3);
    m.setRowCount(1);
    m.setRow(0, {"a", "b", "c"});
    rec.reset();

    m.setRow(0, {"a", "B", "c"});
    expectInt("只发 1 次 cellChanged", rec.cells, 1);
    check(!rec.last.empty() && rec.last.back() == std::make_pair(0, 1), "只有第 1 列脏", "yes");

    rec.reset();
    m.setRow(0, {"a", "b", "c", "d"});
    expectInt("只有第 1 列真正变了", rec.cells, 1);  // B→b；多出来的第 4 个值被忽略
    expectStr("第 0 列不变", m.cellText(0, 0), "a");
}

// ---- 6. 表头：数量即列数 ----
void testHeaders() {
    std::printf("\n[6] 表头\n");
    VectorTableModel m;
    Recorder rec;
    rec.attach(m);
    m.setRowCount(1);
    rec.reset();

    m.setHeaders({"编号", "名称", "数量"});
    expectInt("表头决定列数", m.columnCount(), 3);
    expectInt("列数变化发 changed", rec.resets, 1);
    expectStr("headerText(1)", m.headerText(1), "名称");
    expectStr("headerText 越界", m.headerText(9), "");

    rec.reset();
    m.setColumnAlign(2, AlignRight | AlignVCenter);
    expectInt("改对齐整表失效一次", rec.resets, 1);
    check(m.cellAlign(0, 2) == (AlignRight | AlignVCenter), "第 2 列右对齐", "yes");
    check(m.cellAlign(0, 0) == (AlignLeft | AlignVCenter), "第 0 列默认左对齐", "yes");
}

// ---- 7. clear ----
void testClear() {
    std::printf("\n[7] clear\n");
    VectorTableModel m;
    Recorder rec;
    rec.attach(m);
    m.setHeaders({"a", "b"});
    m.setRowCount(2);
    m.setCell(0, 0, "x");
    rec.reset();

    m.clear();
    expectInt("clear 发 1 次 changed", rec.resets, 1);
    expectInt("行数归零", m.rowCount(), 0);
    expectInt("列数归零", m.columnCount(), 0);
    expectStr("表头清空", m.headerText(0), "");

    m.clear();
    expectInt("再 clear 不发", rec.resets, 1);
}

// ---- 8. 抽象接口可以被别的数据源实现（证明 View 只依赖 TableModel）----
class ComputedModel : public TableModel {
public:
    int rowCount() const override { return 3; }
    int columnCount() const override { return 1; }
    // 不存任何格子：每格现算
    std::string_view cellText(int row, int col) const override {
        (void)col;
        buf_ = std::to_string(row * row);
        return buf_;
    }

private:
    mutable std::string buf_;
};

void testPolymorphism() {
    std::printf("\n[8] 另一个 Model 实现（现算，不存格子）\n");
    ComputedModel computed;
    TableModel* base = &computed;
    expectInt("rowCount 走虚函数", base->rowCount(), 3);
    expectStr("cellText(2,0)", base->cellText(2, 0), "4");
    expectStr("默认 cellAlign", base->cellAlign(0, 0) == (AlignLeft | AlignVCenter) ? "ok" : "bad", "ok");
    expectStr("默认 headerText 为空", base->headerText(0), "");
}

// ---- 9. 勾选全空（none）：这一列一个值都不许过，不是"清除筛选" ----
// 这条语义踩过两次坑（默认 rowMatches、gallery 的算术版 rowMatches 都把它当空=不筛跳过了），
// 而它跟"空 values = 不筛"在数据结构上是同一个空 vector，所以必须在这里钉死。
void testFilterNone() {
    std::printf("\n[9] 筛选 none 语义\n");
    VectorTableModel src;
    src.setColumnCount(2);
    src.setHeaders({"名称", "规格"});
    src.setRowCount(3);
    src.setRow(0, {"闸阀", "DN50"});
    src.setRow(1, {"闸阀", "DN80"});
    src.setRow(2, {"弯头", "DN50"});

    TableFilter f;
    check(f.empty(), "空筛选 empty()", "true");
    f.setColumnNone(0);
    check(!f.empty(), "setColumnNone 后 empty()=false", "false");
    check(f.columnBlocked(0), "columnBlocked(0)", "true");
    check(!src.rowMatches(0, f), "rowMatches 被 none 挡住", "false");

    f.clearColumn(0);
    check(f.empty(), "clearColumn 后回到 empty()", "true");
    check(src.rowMatches(0, f), "rowMatches 放行", "true");

    // 代理模型：none → 0 行；clearFilters → 全回来
    FilterTableModel fm;
    fm.setSource(&src);
    expectInt("无筛选行数", fm.rowCount(), 3);
    fm.applyColumnNone(1);
    expectInt("规格列 none → 0 行", fm.rowCount(), 0);
    fm.applyColumnFilter(1, {"DN50"});
    expectInt("改回具体值 → 2 行", fm.rowCount(), 2);
    fm.applyColumnNone(1);
    expectInt("再全是 none → 0 行", fm.rowCount(), 0);
    fm.clearFilters();
    expectInt("clearFilters 恢复 3 行", fm.rowCount(), 3);
}

// ---- 10. 级联候选值：本列筛了也要列全，其它列筛了才收缩 ----
void testCascadeValues() {
    std::printf("\n[10] 筛选候选值（级联）\n");
    VectorTableModel src;
    src.setColumnCount(2);
    src.setHeaders({"名称", "规格"});
    src.setRowCount(3);
    src.setRow(0, {"闸阀", "DN50"});
    src.setRow(1, {"闸阀", "DN80"});
    src.setRow(2, {"弯头", "DN50"});

    FilterTableModel fm;
    fm.setSource(&src);

    // 本列筛了 DN50：候选值仍是 DN50 + DN80（否则筛完就再也勾不回 DN80）
    fm.applyColumnFilter(1, {"DN50"});
    expectInt("筛 DN50 后行数", fm.rowCount(), 2);
    expectInt("本列候选值个数", static_cast<int>(fm.filterValues(1, true).size()), 2);

    // 其它列筛了名称=闸阀：规格候选值应该只剩闸阀实际出现过的
    fm.clearFilters();
    fm.applyColumnFilter(0, {"闸阀"});
    const std::vector<std::string> specs = fm.filterValues(1, true);
    expectInt("闸阀下的规格个数", static_cast<int>(specs.size()), 2);   // DN50 / DN80

    // 索引缓存：无筛选时两列都能拿到全量 distinct 值
    fm.clearFilters();
    expectInt("名称列全量候选", static_cast<int>(fm.filterValues(0, true).size()), 2);
    expectInt("规格列全量候选", static_cast<int>(fm.filterValues(1, true).size()), 2);
}

// 104 万行的长文本列：点一次漏斗不能在 UI 线程里卡几秒。
// 旧实现把 n 个值全拷下来再 sort+unique（150MB + 100 万条长串比较），
// 新实现边扫边哈希去重，只有“没见过的值”才分配字符串。
class LongTextModel : public TableModel {
public:
    LongTextModel(int rows, int distinctDays) : rows_(rows), days_(distinctDays) {}
    int rowCount() const override { return rows_; }
    int columnCount() const override { return 1; }
    std::string_view cellText(int row, int) const override {
        buf_.assign("库位 ");
        buf_ += static_cast<char>('A' + row % 6);
        buf_ += '-';
        buf_ += std::to_string(row % 40);
        buf_ += " 号货架 · 批次 2026-";
        buf_ += std::to_string(1 + row % days_);
        buf_ += '-';
        buf_ += std::to_string(1 + row % 28);
        buf_ += " · 检验员 王工 · 复检合格 · 需避光存放，先进先出 · 领用需车间主任签字";
        return buf_;
    }
    std::string_view headerText(int) const override { return "备注"; }
    // row%6 / row%40 / row%days / row%28 的公共周期：这几个模数的最小公倍数
    int distinctCount() const { return 840; }

private:
    int rows_;
    int days_;
    mutable std::string buf_;
};

void testHugeLongTextIndex() {
    LongTextModel src(1040000, 12);
    FilterTableModel fm;
    fm.setSource(&src);
    const auto t0 = std::chrono::steady_clock::now();
    const std::vector<std::string> vals = fm.filterValues(0, true);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - t0).count();
    expectInt("长文本列去重值个数", static_cast<int>(vals.size()), src.distinctCount());
    std::printf("      (104 万行长文本建索引耗时 %lld ms)\n", static_cast<long long>(ms));
    check(ms < 5000, "长文本列建索引耗时可接受", std::to_string(ms) + " ms");
}

// 104 万行数值列：排序只取一次 key，算法自己实现，不该再出现几秒的假死
class NumericModel : public TableModel {
public:
    explicit NumericModel(int rows) : rows_(rows) {}
    int rowCount() const override { return rows_; }
    int columnCount() const override { return 1; }
    std::string_view cellText(int row, int) const override {
        buf_.assign(std::to_string((row * 37) % 1000003));
        return buf_;
    }
    std::string_view headerText(int) const override { return "数量"; }

private:
    int rows_;
    mutable std::string buf_;
};

void testHugeNumericSort() {
    NumericModel src(1040000);
    std::vector<int> rows(static_cast<std::size_t>(src.rowCount()));
    std::iota(rows.begin(), rows.end(), 0);
    const NumberComparator cmp;
    const auto t0 = std::chrono::steady_clock::now();
    const bool ok = sortRowsByColumn(rows, src, 0, cmp, SortOrder::Ascending, SortAlgorithm::Merge);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - t0).count();
    check(ok, "大表归并排序可用", "true");
    double prev = -1e300;
    bool sorted = true;
    for (int r : rows) {
        double v = 0;
        parseNumber(src.cellText(r, 0), &v);
        if (v < prev) { sorted = false; break; }
        prev = v;
    }
    check(sorted, "104 万行数值升序", "true");
    std::printf("      (104 万行数值归并排序耗时 %lld ms)\n", static_cast<long long>(ms));
    check(ms < 4000, "大表排序耗时可接受", std::to_string(ms) + " ms");
}

// 只发增删区间，整批结束时允许另发一次汇总通知。
class RowSource : public TableModel {
public:
    std::vector<std::string> data;
    bool summarize = false;
    int rowCount() const override { return static_cast<int>(data.size()); }
    int columnCount() const override { return 1; }
    std::string_view cellText(int row, int col) const override {
        return col == 0 && row >= 0 && row < rowCount() ? std::string_view(data[row]) : std::string_view{};
    }
    void insert(int at, std::string value) {
        data.insert(data.begin() + at, std::move(value));
        rowsInserted.emit(at, at);
    }
    void remove(int at) {
        data.erase(data.begin() + at);
        rowsRemoved.emit(at, at);
    }
    void endBatchEdit() override {
        if (summarize) changed.emit();
    }
};

bool sameAsScan(FilterTableModel& proxy, RowSource& rows) {
    std::vector<std::string> distinct = rows.data;
    std::sort(distinct.begin(), distinct.end());
    distinct.erase(std::unique(distinct.begin(), distinct.end()), distinct.end());
    if (proxy.filterValues(0, false) != distinct || proxy.filterValues(0, true) != distinct)
        return false;
    int d = 0;
    for (int s = 0; s < rows.rowCount(); ++s) {
        if (!proxy.filter().accepts(rows.data[s], 0)) {
            if (proxy.displayRowOf(s) != -1) return false;
            continue;
        }
        if (proxy.displayRowOf(s) != d || proxy.sourceRow(d) != s || proxy.cellText(d, 0) != rows.data[s])
            return false;
        ++d;
    }
    return d == proxy.rowCount() && proxy.sourceRow(-1) == -1 && proxy.sourceRow(d) == -1 &&
           proxy.displayRowOf(-1) == -1 && proxy.displayRowOf(rows.rowCount()) == -1;
}

void testStructuralSignals() {
    RowSource a, b;
    FilterTableModel proxy;
    proxy.setSource(&a);
    proxy.setColumnFilter(0, {"A", "C"});
    expectInt("源信号全部连接（含模型销毁）", proxy.liveConnections(), 6);
    int updates = 0;
    proxy.changed.connect([&] { ++updates; });
    a.insert(0, "A");
    a.insert(1, "B");
    a.insert(1, "C");
    a.insert(0, "D");
    check(sameAsScan(proxy, a), "首中尾插入后映射和候选正确", "");
    a.remove(0);
    a.remove(1);
    a.remove(a.rowCount() - 1);
    check(sameAsScan(proxy, a), "首中尾删除后映射和候选正确", "");
    a.data[0] = "F";
    a.changed.emit();
    check(sameAsScan(proxy, a), "行数不变时重置值索引", "");
    for (bool summary : {false, true}) {
        a.summarize = summary;
        updates = 0;
        proxy.beginBatchEdit();
        proxy.beginBatchEdit();
        a.remove(0);
        a.insert(0, summary ? "C" : "A");
        proxy.endBatchEdit();
        expectInt("嵌套批处理未提前广播", updates, 0);
        proxy.endBatchEdit();
        expectInt("同数量增删仅重建一次", updates, 1);
        check(sameAsScan(proxy, a), "同数量替换刷新候选", "");
    }
    proxy.setSource(&b);
    updates = 0;
    a.remove(0);
    a.insert(0, "C");
    a.changed.emit();
    expectInt("旧源不再通知", updates, 0);
    std::mt19937 rng(0x4e554931u);
    int step = 0;
    for (; step < 1000; ++step) {
        if (step % 41 == 0) proxy.clearFilters();
        if (step % 41 == 1) proxy.setColumnFilter(0, {"B", "D"});
        if (step % 41 == 23) proxy.applyColumnNone(0);
        if (b.data.empty() || rng() % 2) {
            const int at = static_cast<int>(rng() % (b.data.size() + 1));
            b.insert(at, std::string(1, static_cast<char>('A' + rng() % 6)));
        } else {
            b.remove(static_cast<int>(rng() % b.data.size()));
        }
        if (!sameAsScan(proxy, b)) break;
    }
    expectInt("固定种子增删逐步对照", step, 1000);
    proxy.clearFilters();
    updates = 0;
    proxy.beginBatchEdit();
    while (!b.data.empty()) b.remove(b.rowCount() - 1);
    b.insert(0, "A");
    b.remove(0);
    proxy.endBatchEdit();
    expectInt("无筛选批量清空也要通知一次", updates, 1);
    check(sameAsScan(proxy, b), "空表映射无越界", "");
    proxy.setSource(nullptr);
    expectInt("断开全部源信号", proxy.liveConnections(), 0);
}

} // namespace

int main() {
    testEmpty();
    testStructure();
    testCellSignal();
    testBounds();
    testRowWrite();
    testHeaders();
    testClear();
    testPolymorphism();
    testFilterNone();
    testCascadeValues();
    testStructuralSignals();
    testHugeLongTextIndex();
    testHugeNumericSort();
    std::printf("\nfails=%d\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}

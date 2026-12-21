// NakedUI - 表格数据层（抽象 Model）
//
// 这一层不认识控件、不认识窗口，只回答"有多少行列、这一格是什么"。
// TableView 只依赖这个抽象接口，所以数据可以来自 std::vector（VectorTableModel）、
// 数据库游标、或者现算的公式表 —— 换数据源不动一行渲染代码。
#pragma once

#include "nakedui/graphics/canvas.h"
#include "nakedui/graphics/geometry.h"
#include "nakedui/core/signal.h"
#include "nakedui/data/sort.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace nui {

// 委托画一格时能拿到的全部"外观输入"。
//
// 只放外观相关的东西（选中 / 悬停 / 焦点 / 是否禁用），不放数据语义。
// "这一格是压力还是温度""该不该标红"是 Model 的事：Model 自己重写 cellPaint
// 就能完全接管这一格，不需要往 CellState 里加字段。
struct CellState {
    bool selected = false;
    bool hovered = false;
    bool focused = false;
    bool enabled = true;
    // 悬停淡入进度 0..1，直接来自 tween：值域收在结构里，委托不用自己算
    float hover01 = 0.f;
    // 鼠标落在这一格的哪个部件上（CellLayout 里的 id），-1 = 没落在任何部件上。
    // 有了它，委托画"格内按钮"时不用自己再算一遍:hover 态由 View 的整型状态给。
    int hoverPart = -1;
    int pressedPart = -1;
};

// ------------------------------------------------------------------ 单元格部件
//
// 一格可以有"容器 + 里面几个部件"，而且部件还能再嵌套。这里用一棵**定容小树**
// 表达它，不是控件树：节点是纯数据（矩形 + id + 类型），没有事件、没有布局重排、
// 没有生命周期。整棵树建在栈上，每帧重建，零分配。
//
// 为什么不做成控件：120 个可见格 × 6 个部件就是 720 个对象，滚动时要全部重排 +
// 全部重绑，比 VirtualList 的行池还重一层；而这棵小树每帧只是 24×120 次整数运算。
// 真要"能输入"的部件（文本框、下拉），那是另一条路：一格建一个真控件，离开就删
// （编辑框已经证明了这条路可行）。
//
// 绘制和命中共用同一棵树，所以 build 函数必须是纯几何：只依赖 (row, col, 当前列宽)，
// **不许缓存**——拖完列宽还拿着旧矩形，点击位置就全错了。
enum class CellKind : std::uint8_t {
    Container,   // 容器：只提供矩形与裁剪，自己不上色（背景交给 Custom 或 cellPaint）
    Label,       // 文字：左对齐、垂直居中、超出省略
    Button,      // 按钮：paintButtonVisual
    Check,       // 勾选框：paintCheckVisual（方框），勾选态由 CellChecked 位给
    Dot,         // 实心圆点：状态灯
    Badge,       // 徽标：强调色圆角底 + 文字
    Custom,      // 自绘：框架不画，Model 在 cellPaint 里按同一矩形画
};

// CellNode::flags
enum CellPartFlags : std::uint8_t {
    CellClip = 1 << 0,           // 这个节点开裁剪（容器必须开，否则子部件溢到邻格）
    CellEnabled = 1 << 1,        // 默认开；关掉画禁用态
    CellHoverable = 1 << 2,      // 参与悬停高亮
    CellChecked = 1 << 3,        // Check / 可作徽标的勾选态
    CellIndeterminate = 1 << 4,  // Check 半选
};

struct CellNode {
    Rect rect;                  // 相对父节点左上角
    std::string_view text;      // Label/Button/Badge 的文字；生命周期与 cellText 同规则（本帧内有效）
    std::int16_t parent = -1;   // -1 = 根（格子本身）
    std::uint16_t id = 0;       // 命中标识，0 = 不参与命中（纯装饰）
    CellKind kind = CellKind::Container;
    std::uint8_t flags = CellClip | CellEnabled;
};

class CellLayout {
public:
    // 容量按"容器 + 4 个部件 + 两层嵌套"留的余量；超了截断（不动态扩容，
    // 一扩容就退化成每帧堆分配，虚拟化就白做了）。
    static constexpr int kMaxNodes = 24;

    void clear() { count_ = 0; }
    int count() const { return count_; }
    const CellNode& node(int i) const { return nodes_[i]; }
    CellNode& node(int i) { return nodes_[i]; }

    // 返回节点下标（父节点必须已经 add 过）。parent < 0 表示挂在格子根上。
    int add(int parent, const Rect& r, CellKind kind, std::uint16_t id = 0, std::uint8_t flags = 0,
            std::string_view text = {}) {
        if (count_ >= kMaxNodes) return -1;
        CellNode& n = nodes_[count_];
        n.rect = r;
        n.text = text;
        n.parent = static_cast<std::int16_t>(parent);
        n.id = id;
        n.kind = kind;
        n.flags = static_cast<std::uint8_t>(flags == 0 ? (CellClip | CellEnabled) : flags);
        return count_++;
    }

    // 累加父链得到相对格子的矩形（下标一定比父大，所以顺序遍历即可）
    Rect absoluteRect(int i) const {
        Rect r = nodes_[i].rect;
        for (int p = nodes_[i].parent; p >= 0 && p < count_; p = nodes_[p].parent) {
            r.x += nodes_[p].rect.x;
            r.y += nodes_[p].rect.y;
        }
        return r;
    }

private:
    CellNode nodes_[kMaxNodes];
    int count_ = 0;
};

// 建树时能拿到的度量。纯值、不含 Theme：Model 负责几何，颜色由绘制方给。
struct CellMetrics {
    int w = 0;     // 单元格宽（设备像素）
    int h = 0;     // 单元格高
    int padX = 0;  // 单元格左右内边距（已按 dp 换算）
    int gap = 0;   // 部件之间的间隔
};

// 值集合筛选：每列一组"允许值"，空表示该列不筛；多列之间取交集。
// 语义对齐 PipeUI 的 FilterTableWidget（每列多选、列间 AND），只是这里没有弹层，
// 值从哪儿来（ComboBox、勾选列表、代码）由调用方决定。
struct TableFilter {
    std::vector<std::vector<std::string>> columns;   // 下标 = 列号
    // 「一个值都不允许」的单列标记。为什么需要它：values 为空表示"这列不筛"（快速路径），
    // 而面板里把勾全部取消掉的语义是"这列一行都不许过"，两者结果完全不同
    // （前者 = 全表，后者 = 0 行）。不给它一个独立位，就只能往里塞一个数据里不存在的假值，
    // 那种"约定出来的魔法字符串"迟早会撞上真实数据。
    std::vector<char> none;

    bool empty() const {
        for (std::size_t i = 0; i < columns.size(); ++i)
            if (!columns[i].empty() || columnBlocked(static_cast<int>(i))) return false;
        return true;
    }

    bool columnBlocked(int col) const {
        return col >= 0 && col < static_cast<int>(none.size()) && none[static_cast<std::size_t>(col)] != 0;
    }

    const std::vector<std::string>& columnValues(int col) const {
        static const std::vector<std::string> kEmpty;
        return col >= 0 && col < static_cast<int>(columns.size()) ? columns[static_cast<std::size_t>(col)]
                                                                  : kEmpty;
    }

    void setColumn(int col, std::vector<std::string> values) {
        if (col < 0) return;
        if (static_cast<int>(columns.size()) <= col) columns.resize(static_cast<std::size_t>(col) + 1);
        if (static_cast<int>(none.size()) <= col) none.resize(static_cast<std::size_t>(col) + 1, 0);
        // 排一次序：accepts 就能二分。百万行 × 上千个允许值时，
        // 线性扫这张表是 O(行×值)，二分是 O(行×log值)。
        std::sort(values.begin(), values.end());
        columns[static_cast<std::size_t>(col)] = std::move(values);
        none[static_cast<std::size_t>(col)] = 0;
    }

    // 这一列一个值都不允许（勾选全空）→ 一行都过不去
    void setColumnNone(int col) {
        if (col < 0) return;
        if (static_cast<int>(columns.size()) <= col) columns.resize(static_cast<std::size_t>(col) + 1);
        if (static_cast<int>(none.size()) <= col) none.resize(static_cast<std::size_t>(col) + 1, 0);
        columns[static_cast<std::size_t>(col)].clear();
        none[static_cast<std::size_t>(col)] = 1;
    }

    void clearColumn(int col) {
        if (col < 0) return;
        if (col < static_cast<int>(columns.size())) columns[static_cast<std::size_t>(col)].clear();
        if (col < static_cast<int>(none.size())) none[static_cast<std::size_t>(col)] = 0;
    }

    void clear() {
        columns.clear();
        none.clear();
    }

    bool accepts(std::string_view text, int col) const {
        if (columnBlocked(col)) return false;
        const std::vector<std::string>& vals = columnValues(col);
        if (vals.empty()) return true;
        // setColumn 保证了有序；std::string 与 string_view 可直接比较
        return std::binary_search(vals.begin(), vals.end(), text);
    }

    template<class Rows> bool matches(const Rows& data, int row) const {
        const int cols = std::min(static_cast<int>(columns.size()), data.columnCount());
        for (int c = 0; c < cols; ++c) {
            // 空集合表示不限；显式全不选优先，不能把零命中误当成清空筛选。
            if (columnBlocked(c)) return false;
            if (columns[c].empty()) continue;
            if (!accepts(data.cellText(row, c), c)) return false;
        }
        return true;
    }
};

// 仅在 UI 线程创建。实现须持有不可变数据，返回的视图保持有效直至快照析构。
// 过期只禁止发布结果，后台仍可以安全读取旧数据，不能引用控件或活动模型。
class TableReadSnapshot {
public:
    explicit TableReadSnapshot(Guard version) : version_(std::move(version)) {}
    virtual ~TableReadSnapshot() = default;
    virtual int rowCount() const = 0;
    virtual int columnCount() const = 0;
    virtual std::string_view cellText(int row, int column) const = 0;
    virtual std::uint64_t recordId(int row) const = 0;
    virtual bool rowMatches(int row, const TableFilter& f) const { return f.matches(*this, row); }
    virtual bool current() const { return version_.alive(); }
private:
    Guard version_;
};

// 表头漏斗弹层（FilterPanel）需要的三件事：这一列有哪些候选值、现在筛的是哪些、
// 改完之后谁来重算。做成独立接口而不是往 TableModel 里加虚函数，理由有两条：
//   1. 只读的 Model（现算的公式表、数据库游标）不该被迫实现"改我的筛选状态"；
//   2. View 不需要认识 FilterTableModel，只需要 dynamic_cast 到这个接口 ——
//      没有它，点漏斗就退化成只发 filterClicked 信号，由调用方自己弹面板。
class FilterValueProvider {
public:
    virtual ~FilterValueProvider() = default;

    // 候选值（升序去重）。cascade = true 时只统计"其它列筛选仍然通过"的行，
    // 也就是 PipeUI 的级联语义：A 列筛完，B 列的可选值跟着缩。
    // 这是全表扫，只在打开面板时调，别放进帧循环。
    virtual std::vector<std::string> filterValues(int col, bool cascade = true) const = 0;
    // 空值列表通常表示清除筛选，支持全不选的模型另答 columnFilterNone。
    virtual std::vector<std::string> columnFilter(int col) const = 0;
    virtual bool columnFilterNone(int /*col*/) const { return false; }
    // 应用（空 = 清除该列筛选），实现方负责重扫并发 changed
    virtual void applyColumnFilter(int col, std::vector<std::string> values) = 0;
    // 这一列"一个值都不允许"（面板里勾选全空）。空 values 已经用来表示"清除筛选"了，
    // 所以这条语义必须单独给一个入口，不能挤进上面那个。
    virtual void applyColumnNone(int col) = 0;
};

// 可排序模型。排序是数据层的事（内存表要真的搬行，数据库表要改 ORDER BY），
// 所以 View 只负责"表头点击 → 切换方向 → 把意图交给模型"，不直接动数据。
// 不实现这个接口的模型，点表头仍然只发 headerClicked，由调用方自己处理。
struct TableSortKey {
    int column = -1;
    SortOrder order = SortOrder::Ascending;
    bool operator==(const TableSortKey&) const = default;
};

class SortableTableModel {
public:
    virtual ~SortableTableModel() = default;
    // cmp 为空时用 SmartComparator（能当数字按数值，否则按文本）。
    // 返回 false = 这一列不支持排序，View 不该改排序指示。
    virtual bool sortByColumn(int col, SortOrder order, const CellComparator* cmp = nullptr) = 0;
    // 老模型可继续只实现单列排序。拒绝附加键时视图保留上一次排序状态。
    virtual bool sortByColumns(const std::vector<TableSortKey>& keys, const CellComparator* cmp = nullptr) {
        return keys.size() == 1 && sortByColumn(keys.front().column, keys.front().order, cmp);
    }
};

class TableModel {
public:
    virtual ~TableModel() { invalidateSnapshots(); auto life = modelGuard(); life.reset(); destroying.emit(); }
    Signal<> destroying;

    TableModel(const TableModel&) = delete;
    TableModel& operator=(const TableModel&) = delete;

    virtual int rowCount() const = 0;
    virtual int columnCount() const = 0;
    // 非空 ID 应在同一数据结构内唯一且跨重建稳定，缺省只允许相同结构恢复布局。
    virtual std::string_view columnId(int) const { return {}; }
    // 0 表示没有可跨排序、筛选识别的记录 ID。代理应把数据身份转交给原始模型。
    virtual std::uint64_t recordId(int) const { return 0; }
    virtual int rowForRecord(std::uint64_t) const { return -1; }
    virtual TableModel* recordSource() { return this; }
    // 不能提供线程安全快照时返回空，仍可使用所有同步接口。
    virtual std::shared_ptr<const TableReadSnapshot> readSnapshot() const { return {}; }
    const Guard& modelGuard() const { return lifetime_.guard(); }
    // 旧模型继续由 setCellText 最终决定是否接受写入。
    virtual bool isCellEditable(int, int) const { return true; }

    // 返回 view 而非 string：10 万格每帧各拷一次就是 10 万次堆分配。
    // 代价是 Model 必须持有真实存储，且改数据前先发通知（view 只在这一帧内有效）。
    virtual std::string_view cellText(int row, int col) const {
        (void)row;
        (void)col;
        return {};
    }

    // 实现了就完全接管这一格（自绘进度条、等级条、色块）。
    // 不实现则走默认委托：按 cellText + cellAlign 画文字。
    // 默认委托的调用顺序是「先 cellPaint、再画非空 cellText」，
    // 所以真要整格接管时请让 cellText 返回空串，别让默认文字盖在自绘内容上。
    virtual void cellPaint(int row, int col, Canvas& c, const Rect& cell, const CellState& st) {
        (void)row;
        (void)col;
        (void)c;
        (void)cell;
        (void)st;
    }

    // 返回 AlignLeft / AlignHCenter / AlignRight 与 AlignVCenter 的组合
    virtual int cellAlign(int row, int col) const {
        (void)row;
        (void)col;
        return AlignLeft | AlignVCenter;
    }

    // 单元格内部布局：容器 + 部件 + 嵌套，见上面的 CellLayout。
    // 默认空 = 这格没有部件，走 cellText 的默认文字绘制。
    //
    // 提供了布局之后，绘制顺序固定为：布局树（框架按 kind 调样式函数）→ cellPaint
    // （Model 自绘，可以叠在上面）→ cellText（**只有布局为空时才画**，避免压住按钮）。
    // 命中由 View 负责：同一棵树、取包含鼠标点的最深节点。
    virtual void cellLayout(int row, int col, const CellMetrics& m, CellLayout& out) const {
        (void)row;
        (void)col;
        (void)m;
        (void)out;
    }

    // 部件被点击（左键按下并松开在同一部件上）。返回 true 表示 Model 自己处理了，
    // View 就不再发 cellPartClicked —— 单元格里的数据开关（勾选列）走这条，省掉外部接线。
    virtual bool cellPartActivated(int row, int col, std::uint16_t id) {
        (void)row;
        (void)col;
        (void)id;
        return false;
    }

    virtual std::string_view headerText(int col) const {
        (void)col;
        return {};
    }

    // 单元格编辑框矩形：默认盖住整格；名称格要保留左侧图标时返回图标右侧的矩形。
    virtual Rect cellEditRect(int row, int col, const Rect& cell) const {
        (void)row;
        (void)col;
        return cell;
    }

    // 单元格编辑框左右内边距（逻辑像素，<0 = 用表格默认的单元格边距）。
    virtual int cellEditInnerPadding(int row, int col) const {
        (void)row;
        (void)col;
        return -1;
    }

    // 单元格编辑时末尾不可改动的 UTF-8 字节数（重命名锁定扩展名用）。
    // 默认 0：整格可编辑。
    virtual std::size_t cellTextReadOnlySuffix(int row, int col) const {
        (void)row;
        (void)col;
        return 0;
    }

    // 写一格。返回 false = 这个 Model 只读（默认）。实现了就自己发 cellChanged。
    virtual bool setCellText(int row, int col, std::string text) {
        (void)row;
        (void)col;
        (void)text;
        return false;
    }

    // 批量写入期间保持行映射稳定，结束时可合并变更通知。默认仍逐格写入。
    virtual void beginBatchEdit() {}
    virtual void endBatchEdit() {}

    // 一行是否通过筛选（FilterTableModel 逐行问它）。
    // 默认实现：把被筛的列挨个取 cellText 比对。
    // 数据是现算的 Model（1000 万行程序生成的那种）覆写它是为了"不去拼没被筛的列"，
    // 实测收益只有 7% 左右——决定成本的是一行判定的次数，不是字符串怎么来。
    // 真要把 1000 万行的筛选压下去，得上索引/倒排，改这里的函数体没用。
    virtual bool rowMatches(int row, const TableFilter& f) const { return f.matches(*this, row); }

    // 整表失效（行数/列数变了、排序/筛选换了顺序）
    Signal<> changed;
    // 只有这一格变了：View 据此只脏一格
    Signal<int, int> cellChanged;

    // ---------------- 区间通知（对齐 Qt 的 dataChanged / rowsInserted）----------------
    //
    // cellChanged 适合"改一格"，但"一页缩略图渲染完了 40 行"、"筛选结果整段平移"
    // 这类场景逐格发信号会把 View 的脏区合并逻辑逼到调用方去写。区间信号一条到位：
    //   dataChanged(r0, r1, c0, c1) —— 闭区间，含端点；r0 > r1 视为空区间，不触发
    //   rowsInserted / rowsRemoved(first, last) —— 结构变化（行数变了）
    // View 对 dataChanged 只脏可见交集，对结构变化做一次重排（行高缓存要整体平移）。
    Signal<int, int, int, int> dataChanged;   // firstRow, lastRow, firstCol, lastCol
    Signal<int, int> rowsInserted;            // first, last
    Signal<int, int> rowsRemoved;             // first, last
    Signal<int, int> columnsInserted;
    Signal<int, int> columnsRemoved;

    // 发区间通知的便捷入口（Model 子类在改完数据后调）。
    // 参数是**明确**的闭区间，不做哨兵推断：负数、first > last 一律当空区间吞掉。
    //   notifyDataChanged(r0, r1, c0, c1)  给定矩形
    //   notifyRowsChanged(r0, r1)          整行（全列）
    //   notifyAllChanged()                 整表
    void notifyDataChanged(int firstRow, int lastRow, int firstCol, int lastCol) const {
        if (firstRow < 0 || firstCol < 0 || firstRow > lastRow || firstCol > lastCol) return;
        dataChanged.emit(firstRow, lastRow, firstCol, lastCol);
    }
    void notifyRowsChanged(int firstRow, int lastRow) const {
        if (firstRow < 0 || firstRow > lastRow) return;
        const int cols = columnCount();
        dataChanged.emit(firstRow, lastRow, 0, cols > 0 ? cols - 1 : -1);
    }
    void notifyAllChanged() const { notifyRowsChanged(0, rowCount() - 1); }

protected:
    TableModel() = default;

    // 排序、筛选先给视图检查候选行序，整组通过后才能发布，期间不发模型变更通知。
    using RowLocator = std::function<int(std::uint64_t)>;
    bool hasOrderChecks() const { return !orderChecks_.empty(); }
    bool acceptsOrder(const RowLocator& locate) {
        bool allowed = true;
        orderChecks_.emit(locate, &allowed);
        return allowed;
    }
    bool acceptsEdit(std::uint64_t record, int col, std::string_view value) {
        if (editChecks_.empty()) return true;
        bool allowed = true;
        editChecks_.emit(record, col, value, &allowed);
        return allowed;
    }
    // 支持快照的模型在内容或映射变化时调用，包括正在批量编辑、尚未发通知的写入。
    Guard snapshotVersion() const {
        if (!version_) version_ = Guard::make();
        return version_;
    }
    void invalidateSnapshots() {
        if (version_) { version_.reset(); version_ = {}; }
    }

private:
    friend class TableView;
    Signal<const RowLocator&, bool*> orderChecks_;
    Signal<std::uint64_t, int, std::string_view, bool*> editChecks_;
    mutable Guard version_;
    Trackable lifetime_;
};

} // namespace nui

#include "nakedui/widgets/tableview.h"

#include "nakedui/graphics/icon.h"
#include "nakedui/core/placement.h"
#include "nakedui/core/visual.h"
#include "nakedui/widgets/filterpanel.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/popup_window.h"
#include "nakedui/core/window.h"
#include "../motion_util.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <numeric>
#include <string>

namespace nui {

namespace {

// 编辑框：只补一件事 —— Esc 取消。
// 焦点在 LineEdit 身上时，按键只发给焦点控件、不沿父链冒泡（见 Window::frameKey），
// 所以 TableView::keyPressEvent 里的 Esc 在真编辑时永远收不到；这里派生一层补上。
// 注意 cancelEdit() 会 delete 编辑框，本函数返回后不再碰任何成员。
class CellEditor : public LineEdit {
public:
    explicit CellEditor(Widget* parent) : LineEdit(parent) {}
    std::function<void()> onEscape;

    bool keyPressEvent(KeyEvent& e) override {
        if (e.key() == Key_Escape && onEscape) {
            e.accept();
            onEscape();
            return true;
        }
        return LineEdit::keyPressEvent(e);
    }
};

// 单元格左右各留多少（逻辑像素）。比 theme.padX 小一号：
// 表格式密排，14dp 的边距会让 6 列吃掉 168px；但 8dp 又让右对齐的数字
// 跟下一列的文字贴在一起（截图里"100.0已入库"像一串），所以取 12dp。
constexpr int kCellPadX = 12;
// 拖动列宽时命中的半宽（逻辑像素）：3dp 内算点到边界
constexpr int kEdgeGrab = 3;
// 列宽下限见 TableView::minColumnLogical_（默认 24dp）。
// 双击列边界自动适配列宽：看多少行由 resizePrecision_ 决定（默认 200 行，
// 1000 万行的表不能扫到底），结果上限钉在 kAutoFitMax，不然一格长备注能把整列撑到屏幕外
constexpr int kAutoFitMax = 480;
// colModes_ 里的"没单独设过"，用默认模式
constexpr std::uint8_t kModeUnset = 0xFF;

// 表头右端的图标：漏斗贴最右，箭头在它左边，文字再往左让位（顺序不能反，
// 反了就会"图标压字"——窄列尤其明显）。
constexpr int kFunnelW = 18;      // 漏斗占位宽度（= 图形本身，槽里不再留空）
constexpr int kSortArrowW = 16;   // 排序箭头占位宽度（同上）
constexpr int kIconGap = 3;       // 漏斗与箭头之间
constexpr int kHeaderIconRight = 5; // 图标条右沿到列分隔线（用户口径：留 5px）
constexpr int kHeaderTextGap = 8; // 图标区与文字之间
constexpr int kFunnelIcon = 18;   // 漏斗图形边长（逻辑像素）
constexpr int kSortArrowIcon = 16; // 箭头图形边长（逻辑像素）

// 表头两枚图标都走矢量图标管线（SVG 路径 → 描边转填充 → 一次填充）：
//   · 形状是一体的，不会出现"竖杆和两条斜线拼不起来"的接缝
//   · 几何按 (图标, 像素, 线宽) 缓存，一帧里 N 列表头只付一次转换成本
//   · 抗锯齿由填充负责，不再依赖 1px 折线，缩放后也不歪
void paintFunnel(Canvas& c, const Rect& r, const Color& col, bool solid, const Color& solidFg) {
    (void)solidFg;
    const int side = std::min(r.w, r.h);
    if (side <= 0) return;
    // 已筛选态：漏斗轮廓直接填实（不是衬一个圆底）——扫一眼就知道哪列在筛，
    // 小尺寸下也不会像"图标 + 圆点"那样糊成一团。
    if (solid) {
        const PathRef fg = iconFilledGeometry(IconId::Funnel, side);
        if (fg) c.fillPath(fg, Point(r.x, r.y), col);
        return;
    }
    const PathRef g = iconGeometry(IconId::Funnel, side, std::max(1.f, static_cast<float>(side) / 12.f));
    if (!g) return;
    c.fillPath(g, Point(r.x, r.y), col);
}

// 排序箭头：带杆的 ↑ / ↓（同一套图标，方向和竖杆一体）
void paintSortArrow(Canvas& c, const Rect& r, bool up, const Color& col) {
    const int side = std::min(r.w, r.h);
    if (side <= 0) return;
    const PathRef g = iconGeometry(up ? IconId::ArrowUp : IconId::ArrowDown, side,
                                   std::max(1.f, static_cast<float>(side) / 12.f));
    if (!g) return;
    c.fillPath(g, Point(r.x, r.y), col);
}

} // namespace

TableView::TableView(Widget* parent) : ScrollView(parent) {
    // 焦点不用自己抢：ScrollView::acceptsFocus 已经是 true，Window 点击时会派发
    // 表格默认：浮层滚动条（不占视口/列宽，静止半透明，鼠标进入边缘带加宽加深）。
        setScrollBarPolicy(ScrollView::BarPolicy::AsNeeded);
    syncMetrics();
}

TableView::~TableView() {
    // 面板是窗口的浮层（不归 TableView 所有），但它持有的回调捕获了 this：
    // 不在这里关掉，窗口继续活着的时候回调就会打到已析构的表上。
    if (filterPanel_) {
        FilterPanel* p = filterPanel_;
        filterPanel_ = nullptr;
        if (filterPanelHost_ && filterPanelHost_->guard().alive()) {
            p->onDismiss = nullptr;
            p->onClosed = nullptr;
            filterPanelHost_->dismiss();
        } else if (Window* w = window()) {
            w->closeOverlay(p);
        }
        filterPanelHost_ = nullptr;
    }
}

// ------------------------------------------------------------------ 模型

void TableView::setModel(TableModel* m) {
    if (m == model_) return;
    closeFindReplace();
    currentCol_ = -1;
    cancelHeaderDrag();
    columnOrder_.clear();
    cancelEdit();   // 换模型后原来那一格可能已经不存在了
    if (model_) {
        model_->changed.disconnect(changedConn_);
        model_->cellChanged.disconnect(cellConn_);
        model_->dataChanged.disconnect(dataConn_);
        model_->rowsInserted.disconnect(rowsInsertedConn_);
        model_->rowsRemoved.disconnect(rowsRemovedConn_);
    }
    model_ = m;
    changedConn_ = 0;
    cellConn_ = 0;
    dataConn_ = 0;
    rowsInsertedConn_ = 0;
    rowsRemovedConn_ = 0;
    if (model_) {
        changedConn_ = model_->changed.connect(guard(), [this]() { onModelChanged(); });
        cellConn_ = model_->cellChanged.connect(guard(), [this](int r, int c) { onModelCellChanged(r, c); });
        // 区间通知：一条信号覆盖"一整段变了"，View 只脏可见交集
        dataConn_ = model_->dataChanged.connect(guard(),
            [this](int r0, int r1, int c0, int c1) { onModelDataChanged(r0, r1, c0, c1); });
        // 结构变化（行增删）：行高缓存按行索引存，必须整体重排 —— 这条不能省
        rowsInsertedConn_ = model_->rowsInserted.connect(guard(), [this](int, int) { onModelChanged(); });
        rowsRemovedConn_ = model_->rowsRemoved.connect(guard(), [this](int, int) { onModelChanged(); });
    }
    selected_ = -1;
    hover_ = -1;
    hoverCol_ = -1;
    pressed_ = -1;
    selRows_.clear();
    selAnchor_ = -1;
    rowDragging_ = false;
    anchorRow_ = anchorCol_ = activeRow_ = activeCol_ = -1;
    sortCol_ = -1;
    syncHeaderAuto();
    syncMetrics();
    resizeSections();       // 换了模型/列数：按模式重算一遍宽度
    recomputeRowHeights();
    updateScrollBars();
    setScrollOffset(scrollX(), scrollY());  // 换模型后总高变了，滚到哪儿要重新夹
    update();
}

void TableView::onModelChanged() {
    ++resets_;
    currentCol_ = -1;
    if (isEditing()) {
        // 换顺序/换筛选之后原来那一格可能已经不是它了，直接收掉编辑态
        cancelEdit();
    }
    if (model_) {
        const int rows = model_->rowCount();
        if (selected_ >= rows) selected_ = -1;
        if (hover_ >= rows) hover_ = -1;
        if (anchorRow_ >= rows || activeRow_ >= rows || anchorCol_ >= model_->columnCount() ||
            activeCol_ >= model_->columnCount()) {
            anchorRow_ = anchorCol_ = activeRow_ = activeCol_ = -1;
        }
        // 多选集跟着夹：排序/筛选换了行序，旧行号就指到别人身上了，
        // 与其留着错的选择，不如只保留仍合法的那些（越界一律丢）。
        // 当前行掉出去时退到选集里最后一行，而不是把整份选择清掉 —— 删几条结果
        // 不该让用户重选一遍。
        if (!selRows_.empty()) {
            selRows_.erase(std::remove_if(selRows_.begin(), selRows_.end(),
                                          [rows](int r) { return r < 0 || r >= rows; }),
                           selRows_.end());
        }
        if (selectionMode_ == SelectionMode::MultiRow) {
            if (selected_ < 0) selected_ = selRows_.empty() ? -1 : selRows_.back();
            else if (!std::binary_search(selRows_.begin(), selRows_.end(), selected_))
                selected_ = selRows_.empty() ? -1 : selRows_.back();
        }
        if (selAnchor_ >= rows) selAnchor_ = -1;
        if (selected_ < 0) selRows_.clear();
    }
    hover_ = -1;
    hoverCol_ = -1;
    syncHeaderAuto();
    // 排序/筛选只是换显示顺序，列宽不该跟着被"打回设计值"：只有列数真变了才重建度量
    if (!headerVisible_) cancelHeaderDrag();
    if (columnCount() != static_cast<int>(columnOrder_.size())) resizeSections();
    recomputeRowHeights();   // 筛选/排序会换掉整批行，行高跟着重算
    updateScrollBars();
    setScrollOffset(scrollX(), scrollY());
    update();
}

void TableView::onModelCellChanged(int row, int col) {
    ++repaintedCells_;
    if (!model_) return;
    // 改了文字，折行要几行可能变了：自动行高模式下必须重算，否则新内容被旧行高裁掉
    if (autoRowHeight_ && wrap_) {
        recomputeRowHeights();
        updateScrollBars();
        setScrollOffset(scrollX(), scrollY());
    }
    if (row < firstVisibleRow() || row > lastVisibleRow()) return;      // 视口外的格子不值得脏
    const Rect cr = cellRect(row, col);
    update(cr.translated(-scrollX(), -scrollY()).intersected(viewport()));
}

void TableView::onModelDataChanged(int firstRow, int lastRow, int firstCol, int lastCol) {
    if (!model_) return;
    ++repaintedRanges_;
    // 自动行高 + 折行：内容变了行高可能变（换个更长的标题就多一行），
    // 不重算就会被旧行高裁掉。这一段与单格路径同口径。
    if (autoRowHeight_ && wrap_) {
        recomputeRowHeights();
        updateScrollBars();
        setScrollOffset(scrollX(), scrollY());
    }
    // 只脏"可见窗口 ∩ 区间"：一页 40 张缩略图渲染完，视口里可能只露出 6 张
    const int r0 = std::max(firstRow, firstVisibleRow());
    const int r1 = std::min(lastRow, lastVisibleRow());
    if (r0 < 0 || r0 > r1) return;
    // 模型列区间在换序后可能不连续，只扫描可见列，合并成一个脏矩形。
    const int first = visualIndexAt(scrollX());
    const int last = lastVisibleVisualIndex();
    if (first < 0) return;
    int x0 = -1, x1 = -1;
    for (int i = first; i <= last; ++i) {
        const int col = columnOrder_[i];
        if (col < firstCol || col > lastCol) continue;
        if (x0 < 0) x0 = columnX(col);
        x1 = columnEdges_[i];
    }
    if (x0 < 0) return;
    const int y0 = rowTop(r0);
    update(Rect(x0 - scrollX(), y0 - scrollY(), x1 - x0, rowTop(r1) + rowHeightAt(r1) - y0)
               .intersected(viewport()));
}

void TableView::syncHeaderAuto() {
    if (headerExplicit_ || !model_) return;
    bool any = false;
    const int cols = model_->columnCount();
    for (int c = 0; c < cols && !any; ++c) any = !model_->headerText(c).empty();
    headerVisible_ = any;
}

// ------------------------------------------------------------------ 度量

void TableView::syncMetrics() {
    rowH_ = std::max(1, dp(rowHeightLogical_));
    headerH_ = dp(headerHeightLogical_);
}

void TableView::notifyStyleChanged() {
    ScrollView::notifyStyleChanged();
    syncMetrics();  // DPI 可能变了：行高/列宽/表头高全部按新比例重算
    resizeSections();
    recomputeRowHeights();   // 字号/DPI 变了，折行要几行也变了
    positionEditor();
    updateScrollBars();
    update();
}

void TableView::resizeEvent(const Size& oldSize) {
    ScrollView::resizeEvent(oldSize);
    resizeSections();   // 视口宽变了：末列铺满要跟着重算
    // 末列被拉宽/收窄后，自动换行要几行也变了：行高不重算，视觉上就像"没重新布局"
    recomputeRowHeights();
    updateScrollBars();   // 视口宽变了：横向滚动条该出现/该收起来
    update();
}

int TableView::columnCount() const { return model_ ? model_->columnCount() : 0; }

// 行底与网格的开关：只影响 paintRow 的两个分支，不改任何度量/滚动状态，
// 所以不需要 syncMetrics（换主题时颜色本来每帧从 Theme 取）。
void TableView::setAlternatingRowColors(bool on) {
    if (alternatingRows_ == on) return;
    alternatingRows_ = on;
    update();
}

void TableView::setGridLines(bool horizontal, bool vertical) {
    if (horizontalGrid_ == horizontal && verticalGrid_ == vertical) return;
    horizontalGrid_ = horizontal;
    verticalGrid_ = vertical;
    update();
}

void TableView::setRowHeight(int logicalPx) {
    logicalPx = std::max(1, logicalPx);
    if (logicalPx == rowHeightLogical_) return;
    rowHeightLogical_ = logicalPx;
    syncMetrics();
    recomputeRowHeights();
    updateScrollBars();      // 行高变了总高也变了，滚动条范围要跟上
    setScrollOffset(scrollX(), scrollY());
    update();
}

void TableView::setColumnWidths(std::vector<int> logicalWidths) {
    columnLogical_.assign(logicalWidths.begin(), logicalWidths.end());
    resizeSections();   // 末列铺满要在列宽重建之后做
    recomputeRowHeights();      // 列宽变了：自动换行的行高要重算
    positionEditor();   // 列宽变了，编辑框要跟着格子走（尤其是最后一列）
    updateScrollBars();
    setScrollOffset(scrollX(), scrollY());
    update();
}

void TableView::setMinimumColumnWidth(int logicalPx) {
    minColumnLogical_ = std::max(8, logicalPx);
    resizeSections();
    recomputeRowHeights();
    positionEditor();
    updateScrollBars();
    setScrollOffset(scrollX(), scrollY());
    update();
}

void TableView::setColumnWidth(int col, int logicalPx) {
    if (col < 0) return;
    const ResizeMode m = columnResizeMode(col);
    if (m == ResizeMode::Stretch || m == ResizeMode::ResizeToContents) return;   // Qt：这两种模式改不了
    if (static_cast<int>(columnLogical_.size()) <= col) {
        columnLogical_.resize(static_cast<size_t>(col) + 1, defaultColumnLogical_);
    }
    int v = std::max(minColumnLogical_, logicalPx);
    if (maxColumnLogical_ > 0) v = std::min(v, std::max(minColumnLogical_, maxColumnLogical_));
    columnLogical_[static_cast<size_t>(col)] = v;
    resizeSections();
    recomputeRowHeights();
    positionEditor();
    updateScrollBars();
    setScrollOffset(scrollX(), scrollY());
    update();
}

// 这一列"存着的宽度"（设备像素）：逻辑值是源，DPI 变了按同一比例重算
int TableView::storedWidth(int col) const {
    const float logical = col >= 0 && col < static_cast<int>(columnLogical_.size())
                              ? columnLogical_[static_cast<size_t>(col)]
                              : defaultColumnLogical_;
    return std::max(1, static_cast<int>(std::lround(logical * scaleFactor())));
}

void TableView::applyDeviceWidth(int col, int deviceWidth) {
    if (col < 0 || col >= columnCount()) return;
    const ResizeMode m = columnResizeMode(col);
    // Stretch / ResizeToContents 的宽度不由代码决定（Qt 同口径）：先改模式再改宽度
    if (m == ResizeMode::Stretch || m == ResizeMode::ResizeToContents) return;
    const int minW = std::max(1, dp(minColumnLogical_));
    const int maxW = maxColumnLogical_ > 0 ? std::max(minW, dp(maxColumnLogical_)) : 0;
    int w = std::max(minW, deviceWidth);
    if (maxW > 0) w = std::min(w, maxW);
    if (w == columnWidth(col)) return;
    // 逻辑宽度跟着回写：下次换 DPI 还能按同比例重算，而不是退回默认值
    const float s = scaleFactor() > 0.f ? scaleFactor() : 1.f;
    if (col >= static_cast<int>(columnLogical_.size())) {
        columnLogical_.resize(static_cast<size_t>(col) + 1, defaultColumnLogical_);
    }
    columnLogical_[static_cast<size_t>(col)] = w / s;
    resizeSections();
    recomputeRowHeights();   // 拖列宽时行高实时跟着变
    positionEditor();        // 编辑框得跟着变宽变窄
    updateScrollBars();
    setScrollOffset(scrollX(), scrollY());
    update();
}

int TableView::columnWidth(int col) const {
    if (col < 0) return 0;
    if (col < static_cast<int>(widths_.size())) return widths_[static_cast<size_t>(col)];
    return std::max(1, dp(defaultColumnLogical_));
}

int TableView::totalColumnWidth() const {
    return columnEdges_.empty() ? 0 : columnEdges_.back();
}

// ---- 列宽重算（Qt QHeaderView::resizeSections 的口径）----
// 每列先按自己的模式定基础宽度：
//   Interactive / Fixed  → 存着的宽度（用户拖出来的 / 代码设的）
//   ResizeToContents     → 内容最优宽度（autoFitWidth，自带上下限）
//   Stretch              → 先占下限，第二趟再分剩余空间
// 第二趟：
//   有 Stretch 段        → 平分"视口 − 其它列"，余数给最后一个 Stretch；
//                          不吃 maximumSectionSize（Qt 明确写了 Stretch 是例外）
//   否则 stretchLastSection → 末列吃掉右边剩下的全部（覆盖末列自己的模式）
// 合计超过视口就照实超：横向滚动条自己会出来（AsNeeded），不在这里硬压列宽。
void TableView::resizeSections() {
    const int cols = columnCount();
    if (cols != static_cast<int>(columnOrder_.size())) {
        cancelHeaderDrag();
        columnOrder_.resize(std::max(0, cols));
        std::iota(columnOrder_.begin(), columnOrder_.end(), 0);
    }
    if (cols <= 0) {
        widths_.clear();
        visualIndices_.clear();
        columnEdges_.clear();
        return;
    }
    widths_.resize(static_cast<size_t>(cols), 1);
    visualIndices_.resize(cols);
    columnEdges_.resize(cols);
    for (int i = 0; i < cols; ++i) visualIndices_[columnOrder_[i]] = i;

    const int minW = std::max(1, dp(minColumnLogical_));
    const int maxW = maxColumnLogical_ > 0 ? std::max(minW, dp(maxColumnLogical_)) : 0;
    const int vpw = viewport().w > 0 ? viewport().w : 1;

    int stretchCount = 0;
    int sum = 0;
    for (int c = 0; c < cols; ++c) {
        const ResizeMode m = columnResizeMode(c);
        int w = 0;
        switch (m) {
        case ResizeMode::ResizeToContents:
            w = autoFitWidth(c);
            break;
        case ResizeMode::Stretch:
            w = minW;   // 先占下限；第二趟拿真正的份额
            ++stretchCount;
            break;
        case ResizeMode::Fixed:
        case ResizeMode::Interactive:
        default:
            w = storedWidth(c);
            break;
        }
        if (m != ResizeMode::Stretch) {
            w = std::max(minW, w);
            if (maxW > 0) w = std::min(w, maxW);
        }
        widths_[static_cast<size_t>(c)] = w;
        sum += w;
    }

    if (stretchCount > 0) {
        const int others = sum - stretchCount * minW;
        const int avail = vpw - others;                 // 可能为负：那就一起挤到下限、留横条
        int share = avail / stretchCount;
        if (share < minW) share = minW;
        int lastStretch = -1;
        for (int c : columnOrder_) {
            if (columnResizeMode(c) != ResizeMode::Stretch) continue;
            lastStretch = c;
            widths_[c] = share;
        }
        // 除不尽的零头给最后一个 Stretch 段：合计正好等于视口，右边不留一条缝
        const int rest = avail - share * stretchCount;
        if (rest > 0 && lastStretch >= 0) widths_[static_cast<size_t>(lastStretch)] += rest;
    } else if (stretchLast_ && cols > 0) {
        const int last = columnOrder_.back();
        const int others = sum - widths_[last];
        widths_[last] = std::max(minW, vpw - others);
    }
    int x = 0;
    for (int i = 0; i < cols; ++i) {
        x += widths_[columnOrder_[i]];
        columnEdges_[i] = x;
    }
}

TableView::ResizeMode TableView::columnResizeMode(int col) const {
    if (col >= 0 && col < static_cast<int>(colModes_.size())) {
        const std::uint8_t m = colModes_[static_cast<size_t>(col)];
        if (m != kModeUnset) return static_cast<ResizeMode>(m);
    }
    return defaultMode_;
}

bool TableView::columnUserResizable(int col) const {
    if (col < 0 || col >= columnCount()) return false;
    if (stretchLast_ && visualColumnIndex(col) == columnCount() - 1) return false;
    return columnResizeMode(col) == ResizeMode::Interactive;
}

void TableView::setResizeMode(ResizeMode m) {
    if (defaultMode_ == m && colModes_.empty()) return;
    defaultMode_ = m;
    colModes_.clear();   // 全部回到默认模式
    resizeSections();
    recomputeRowHeights();
    positionEditor();
    updateScrollBars();
    setScrollOffset(scrollX(), scrollY());
    update();
}

void TableView::setColumnResizeMode(int col, ResizeMode m) {
    if (col < 0) return;
    if (static_cast<int>(colModes_.size()) <= col) colModes_.resize(static_cast<size_t>(col) + 1, kModeUnset);
    const std::uint8_t v = (m == defaultMode_) ? kModeUnset : static_cast<std::uint8_t>(m);
    if (colModes_[static_cast<size_t>(col)] == v) return;
    colModes_[static_cast<size_t>(col)] = v;
    resizeSections();
    recomputeRowHeights();
    positionEditor();
    updateScrollBars();
    setScrollOffset(scrollX(), scrollY());
    update();
}

void TableView::setStretchLastSection(bool on) {
    if (stretchLast_ == on) return;
    stretchLast_ = on;
    resizeSections();
    recomputeRowHeights();
    positionEditor();
    updateScrollBars();
    setScrollOffset(scrollX(), scrollY());
    update();
}

void TableView::setMaximumSectionSize(int logicalPx) {
    const int v = logicalPx < 0 ? -1 : std::max(minColumnLogical_, logicalPx);
    if (v == maxColumnLogical_) return;
    maxColumnLogical_ = v;
    resizeSections();
    recomputeRowHeights();
    positionEditor();
    updateScrollBars();
    setScrollOffset(scrollX(), scrollY());
    update();
}

void TableView::setResizeContentsPrecision(int n) {
    const int v = n < -1 ? -1 : n;
    if (v == resizePrecision_) return;
    resizePrecision_ = v;
    resizeSections();
    recomputeRowHeights();
    positionEditor();
    updateScrollBars();
    setScrollOffset(scrollX(), scrollY());
    update();
}

void TableView::setColumnStretch(ColumnStretch mode) {
    // 兼容层：三档老语义 → Qt 模式（见头文件注释）
    const ResizeMode m = mode == ColumnStretch::Proportional ? ResizeMode::Stretch : ResizeMode::Interactive;
    const bool last = mode == ColumnStretch::LastColumn;
    if (defaultMode_ == m && colModes_.empty() && stretchLast_ == last) return;
    defaultMode_ = m;
    colModes_.clear();
    stretchLast_ = last;
    resizeSections();
    recomputeRowHeights();   // 列宽一变，换行行高跟着变
    positionEditor();
    updateScrollBars();
    setScrollOffset(scrollX(), scrollY());
    update();
}

TableView::ColumnStretch TableView::columnStretch() const {
    if (defaultMode_ == ResizeMode::Stretch) return ColumnStretch::Proportional;
    return stretchLast_ ? ColumnStretch::LastColumn : ColumnStretch::None;
}

void TableView::setStretchLastColumn(bool on) { setStretchLastSection(on); }

void TableView::updateScrollBars() {
    // 条子要不要出现、摆在哪、什么时候显形，全部归 ScrollView（策略 + 内容尺寸判定）。
    // 表格不再替它做主：以前那条"浮层就常亮横条"的逻辑已经删了，
    // 留着会把调用方显式设的 AlwaysOn 覆盖回 AsNeeded。
}

int TableView::headerHeight() const {
    if (!headerVisible_ || headerH_ <= 0) return 0;
    const int vp = viewport().h;
    return std::min(headerH_, std::max(1, vp - 1));   // 表头不许把表体挤成 0
}

int TableView::scrollBarTopInset() const { return headerHeight(); }

int TableView::bodyHeight() const { return std::max(1, viewport().h - headerHeight()); }

int TableView::rowHeightAt(int row) const {
    if (rowTops_.size() >= 2) {
        const int r = std::clamp(row, 0, static_cast<int>(rowTops_.size()) - 2);
        return std::max(1, rowTops_[static_cast<std::size_t>(r) + 1] - rowTops_[static_cast<std::size_t>(r)]);
    }
    return std::max(1, rowH_);
}

int TableView::rowTop(int row) const {
    if (rowTops_.size() >= 2) {
        const int r = std::clamp(row, 0, static_cast<int>(rowTops_.size()) - 2);
        return headerHeight() + rowTops_[static_cast<std::size_t>(r)];
    }
    return headerHeight() + row * rowH_;
}

Size TableView::contentSize() const {
    const int rows = model_ ? model_->rowCount() : 0;
    const int w = std::max({1, viewport().w, totalColumnWidth()});
    const int bodyH = rowTops_.size() >= 2 ? rowTops_.back() : rows * rowH_;
    return Size(w, std::max(0, bodyH + headerHeight()));
}

int TableView::liveChildren() const { return static_cast<int>(children().size()); }

// ------------------------------------------------------------------ 表头

void TableView::setHeaderVisible(bool on) {
    headerExplicit_ = true;
    if (on == headerVisible_) return;
    headerVisible_ = on;
    if (!on) cancelHeaderDrag();
    setScrollOffset(scrollX(), scrollY());
    update();
}

void TableView::setHeaderHeight(int logicalPx) {
    logicalPx = std::max(0, logicalPx);
    if (logicalPx == headerHeightLogical_) return;
    headerHeightLogical_ = logicalPx;
    if (!logicalPx) cancelHeaderDrag();
    syncMetrics();
    setScrollOffset(scrollX(), scrollY());
    update();
}

void TableView::setSortIndicator(int col, bool ascending) {
    sortCol_ = col;
    sortAsc_ = ascending;
    update();
}

void TableView::clearSortIndicator() {
    if (sortCol_ < 0) return;
    sortCol_ = -1;
    update();
}

void TableView::setClickSortEnabled(bool on) { clickSort_ = on; }

void TableView::setSortComparator(std::shared_ptr<const CellComparator> cmp) { sortCmp_ = std::move(cmp); }

// 点表头：同一列在升/降之间切换，换一列从升序开始；Model 不接就什么都不改。
bool TableView::applyHeaderSort(int col) {
    if (!model_ || col < 0 || col >= model_->columnCount()) return false;
    auto* sortable = dynamic_cast<SortableTableModel*>(model_);
    if (!sortable) return false;

    // 三态：升 -> 降 -> 取消（回到原始顺序）
    SortOrder order = SortOrder::Ascending;
    if (col == sortCol_) order = sortAsc_ ? SortOrder::Descending : SortOrder::None;
    // 排序是 O(n log n)，别在按下/移动时来回触发：只在这里（松开并确认点击）调一次
    if (!sortable->sortByColumn(col, order, sortCmp_.get())) return false;

    if (order == SortOrder::None) {
        sortCol_ = -1;
        sortAsc_ = true;
    } else {
        sortCol_ = col;
        sortAsc_ = order == SortOrder::Ascending;
    }
    update();
    sortChanged.emit(col, order);
    return true;
}

// ------------------------------------------------------------------ 几何

Rect TableView::rowRect(int row) const {
    if (row < 0 || !model_ || row >= model_->rowCount()) return Rect();
    return Rect(0, rowTop(row), std::max({1, viewport().w, totalColumnWidth()}), rowHeightAt(row));
}

Rect TableView::cellRect(int row, int col) const {
    if (row < 0 || col < 0 || !model_) return Rect();
    if (row >= model_->rowCount() || col >= model_->columnCount()) return Rect();
    return Rect(columnX(col), rowTop(row), columnWidth(col), rowHeightAt(row));
}

int TableView::rowIndexAt(int contentY) const {
    if (!model_ || rowH_ <= 0) return -1;
    const int rows = model_->rowCount();
    if (rows <= 0) return -1;
    const int y = contentY - headerHeight();   // 表体从表头底下开始
    if (y < 0) return -1;
    if (rowTops_.size() >= 2) {
        // 前缀和上二分：第一个 rowTops_[i+1] > y 的就是命中行
        const auto it = std::upper_bound(rowTops_.begin(), rowTops_.end(), y);
        const int row = static_cast<int>(it - rowTops_.begin()) - 1;
        return row >= 0 && row < rows ? row : -1;
    }
    const int row = y / rowH_;
    return row < rows ? row : -1;
}

int TableView::logicalColumnIndex(int visualIndex) const {
    return visualIndex >= 0 && visualIndex < static_cast<int>(columnOrder_.size()) ? columnOrder_[visualIndex] : -1;
}

int TableView::visualColumnIndex(int col) const {
    return col >= 0 && col < static_cast<int>(visualIndices_.size()) ? visualIndices_[col] : -1;
}

int TableView::columnX(int col) const {
    const int index = visualColumnIndex(col);
    return index > 0 ? columnEdges_[index - 1] : 0;
}

int TableView::visualIndexAt(int contentX) const {
    if (contentX < 0 || contentX >= totalColumnWidth()) return -1;
    const auto it = std::upper_bound(columnEdges_.begin(), columnEdges_.end(), contentX);
    return static_cast<int>(it - columnEdges_.begin());
}

int TableView::columnIndexAt(int contentX) const {
    return logicalColumnIndex(visualIndexAt(contentX));
}

int TableView::rowAtLocal(int localY) const { return rowIndexAt(localY + scrollY()); }

int TableView::rowAtLocalClamped(int localY) const {
    const int rows = model_ ? model_->rowCount() : 0;
    if (rows <= 0) return -1;
    const int row = rowAtLocal(localY);
    if (row >= 0) return row;
    return localY < headerHeight() ? std::max(0, firstVisibleRow()) : std::max(0, lastVisibleRow());
}

int TableView::firstVisibleRow() const {
    if (!model_ || model_->rowCount() <= 0) return -1;
    const int rows = model_->rowCount();
    const int row = rowIndexAt(scrollY());
    if (row >= 0) return row;
    if (rowTops_.size() >= 2) {
        // 有前缀和（自动行高）时不能拿"最后一行"兜底：滚到最顶/回弹到 0 时
        // scrollY 落在表头之上，rowIndexAt 返回 -1，按最后一行算就整屏空白了。
        return scrollY() <= headerHeight() ? 0 : rows - 1;
    }
    // 固定行高：scrollY 落在表头之上就是第 0 行；落在末尾之下夹到最后一行
    return std::clamp(scrollY() / std::max(1, rowH_), 0, rows - 1);
}

int TableView::lastVisibleRow() const {
    if (!model_ || model_->rowCount() <= 0) return -1;
    const int rows = model_->rowCount();
    if (viewport().h <= 0) return firstVisibleRow();
    // 视口底边落在哪一行；表头那一段不算
    const int y = scrollY() + headerHeight() + bodyHeight() - 1;
    int row = rowIndexAt(y);
    if (row < 0) row = rows - 1;
    return std::min(rows - 1, std::max(row, 0));
}

int TableView::firstVisibleColumn() const {
    return columnIndexAt(scrollX());
}

int TableView::lastVisibleVisualIndex() const {
    return visualIndexAt(std::min(totalColumnWidth(), scrollX() + viewport().w) - 1);
}

int TableView::lastVisibleColumn() const {
    return logicalColumnIndex(lastVisibleVisualIndex());
}

int TableView::visibleRowCount() const {
    const int first = firstVisibleRow();
    const int last = lastVisibleRow();
    if (first < 0 || last < first) return 1;
    return std::max(1, last - first + 1);
}

// ------------------------------------------------------------------ 自动列宽

// 一列"内容有多宽"：表头文字 + 图标条，表体的文字和格内部件都量一遍，取最大值。
// 只按不换行的宽度算（跟 Excel 一致）：开自动换行的列也照样按一行量，
// 否则一行长备注会让"自动适配"变成一个没意义的巨宽列。
int TableView::autoFitWidth(int col) const {
    if (!model_ || col < 0 || col >= columnCount()) return 0;
    const float scale = scaleFactor() > 0.f ? scaleFactor() : 1.f;
    const int padX = dp(kCellPadX);
    const int pad = padX * 2 + dp(2);   // 左右内边距 + 一点余量
    int widest = 0;

    // 表头：文字宽度 + 右端图标条（漏斗/箭头永不隐藏，不给它们留位就会被盖住）
    const FontSpec headSpec{theme().fontFamily, theme().fontNormal, true, false};
    const int headText = measureTextStandalone(std::string(model_->headerText(col)), headSpec, scale).w;
    const int iconReserve = filterEnabled_ ? dp(kFunnelW) + dp(kIconGap) + dp(kSortArrowW)
                                           : (col == sortCol_ ? dp(kSortArrowW) : 0);
    widest = std::max(widest, headText + iconReserve);

    const FontSpec cellSpec{theme().fontFamily, theme().fontNormal, false, false};
    // 和第几行有关的口径跟 Qt 的 resizeContentsPrecision 一致：
    //   -1 全表、0 只看可见区、n 看前 n 行（默认 200，一万行的表不该每帧量到底）
    const int rows = model_->rowCount();
    int first = 0;
    int last = rows - 1;
    if (resizePrecision_ == 0) {
        first = std::max(0, firstVisibleRow());
        last = lastVisibleRow();
    } else if (resizePrecision_ > 0) {
        last = std::min(rows - 1, resizePrecision_ - 1);
    }
    if (last < first) last = first;
    for (int r = first; r <= last; ++r) {
        const std::string_view sv = model_->cellText(r, col);
        if (!sv.empty())
            widest = std::max(widest, measureTextStandalone(std::string(sv), cellSpec, scale).w);

        // 格内部件（徽标/按钮/勾选/嵌套容器）：量它们的"固有宽度"。
        // 给一个很宽的可用宽度，布局函数才不会为了塞进窄格而压缩部件 ——
        // 量出来的是内容本身需要多宽，不是当前列宽下被压成什么样。
        CellLayout lay;
        const CellMetrics m{dp(4000), std::max(1, rowHeightAt(r)), padX, dp(6)};
        model_->cellLayout(r, col, m, lay);
        for (int i = 0; i < lay.count(); ++i) {
            // 容器节点只是布局盒，宽度就是给它的整格宽度（上面故意给了 4000），
            // 量进来会把每一列都顶到上限；只量叶子部件（按钮/徽标/勾选…）。
            if (lay.node(i).kind == CellKind::Container) continue;
            const Rect ar = lay.absoluteRect(i);
            if (!ar.isEmpty()) widest = std::max(widest, ar.right());
        }

        if (widest + pad >= dp(kAutoFitMax)) break;   // 已经到顶，别再量了
    }

    const int dev = widest + pad;
    return std::clamp(dev, dp(minColumnLogical_), dp(kAutoFitMax));
}

void TableView::autoFitColumn(int col) {
    const int w = autoFitWidth(col);
    if (w <= 0) return;
    applyDeviceWidth(col, w);
    columnResized.emit(col, columnWidth(col));
    update();
}

int TableView::columnEdgeAt(int localX) const {
    const int grab = dp(kEdgeGrab);
    const int contentX = localX + scrollX();
    const auto it = std::lower_bound(columnEdges_.begin(), columnEdges_.end(), contentX - grab);
    if (it == columnEdges_.end() || *it > contentX + grab) return -1;
    const int col = columnOrder_[it - columnEdges_.begin()];
    return columnUserResizable(col) ? col : -1;
}

// ------------------------------------------------------------------ 选择

void TableView::setSelectionMode(SelectionMode m) {
    if (m == selectionMode_) return;
    selectionMode_ = m;
    // 换模式一律把"另一套"选择状态清干净：两套语义混着留，等于给上层埋脏数据
    selRows_.clear();
    selAnchor_ = -1;
    rowDragging_ = false;
    if (m == SelectionMode::None) {
        const int old = selected_;
        selected_ = -1;
        anchorRow_ = anchorCol_ = activeRow_ = activeCol_ = -1;
        updateRow(old);
        update();
    } else if (m == SelectionMode::SingleRow) {
        anchorRow_ = anchorCol_ = activeRow_ = activeCol_ = -1;
    } else if (m == SelectionMode::MultiRow) {
        // 进多选时把原来的单选那一行接过来，别让"切模式"看起来像"清选择"
        anchorRow_ = anchorCol_ = activeRow_ = activeCol_ = -1;
        if (selected_ >= 0) {
            selRows_.push_back(selected_);
            selAnchor_ = selected_;
        }
        update();
    }
}

void TableView::selectRow(int row) {
    if (selectionMode_ == SelectionMode::MultiRow) {
        setRowSelection(row >= 0 ? std::vector<int>{row} : std::vector<int>{}, row, false);
        selAnchor_ = row;
        return;
    }
    setSelectedRow(row, false);
}

void TableView::setSelectedRow(int row, bool ensureScroll) {
    // 多选模式下"程序设当前行"就是"只选这一行"，不留下前后不一致的两份状态
    if (selectionMode_ == SelectionMode::MultiRow) {
        setRowSelection(row >= 0 ? std::vector<int>{row} : std::vector<int>{}, row, ensureScroll);
        return;
    }
    const int rows = model_ ? model_->rowCount() : 0;
    if (rows <= 0) row = -1;
    else row = std::clamp(row, -1, rows - 1);
    if (row == selected_) {
        if (ensureScroll && row >= 0) ensureRowVisible(row);
        return;
    }
    const int old = selected_;
    selected_ = row;
    if (ensureScroll && row >= 0) ensureRowVisible(row);   // 可能改 scrollY，先滚再算脏区
    updateRow(old);
    updateRow(row);
    if (row >= 0) rowSelected.emit(row);
}

void TableView::selectRows(const std::vector<int>& rows) {
    // 当前行取"最后一个仍合法"的那一行（上层通常是"这批里最后点的那条"）
    std::vector<int> in;
    in.reserve(rows.size());
    const int n = model_ ? model_->rowCount() : 0;
    for (int r : rows)
        if (r >= 0 && r < n) in.push_back(r);
    const int current = in.empty() ? -1 : in.back();
    if (selectionMode_ != SelectionMode::MultiRow) {
        setSelectedRow(current, false);
        return;
    }
    if (selAnchor_ < 0 && current >= 0) selAnchor_ = current;
    setRowSelection(std::move(in), current, false);
}

void TableView::setRowSelection(std::vector<int> rows, int current, bool ensureScroll) {
    const int n = model_ ? model_->rowCount() : 0;
    std::sort(rows.begin(), rows.end());
    rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
    rows.erase(std::remove_if(rows.begin(), rows.end(), [n](int r) { return r < 0 || r >= n; }),
               rows.end());
    current = (n <= 0) ? -1 : std::clamp(current, -1, n - 1);
    if (rows == selRows_ && current == selected_) {
        if (ensureScroll && current >= 0) ensureRowVisible(current);
        return;
    }
    const int oldRow = selected_;
    selRows_.swap(rows);
    selected_ = current;
    if (ensureScroll && current >= 0) ensureRowVisible(current);
    // 多选可能一次改动几百行，逐个 updateRow 反而更贵：脏整表，
    // 而 TableView 一帧只画可见那几行，代价被视口高度锁死
    updateRow(oldRow);
    update();
    if (current != oldRow && current >= 0) rowSelected.emit(current);
    selectionChanged.emit();
}

void TableView::toggleRowSelected(int row) {
    const int n = model_ ? model_->rowCount() : 0;
    if (row < 0 || row >= n) return;
    std::vector<int> rows = selRows_;
    const auto it = std::lower_bound(rows.begin(), rows.end(), row);
    const bool wasSelected = (it != rows.end() && *it == row);
    if (wasSelected) rows.erase(it);
    else rows.insert(it, row);
    // 当前行必须落在选集里：取消掉当前行时，光标退到最近的邻居（优先较小的那一行），
    // 否则会出现"有焦点框却没选中"的怪状态，键盘也没法接着走
    int current = row;
    if (wasSelected) {
        if (rows.empty()) {
            current = -1;
        } else {
            const auto next = std::lower_bound(rows.begin(), rows.end(), row);
            current = (next == rows.end()) ? rows.back() : *next;
        }
    }
    setRowSelection(std::move(rows), current, false);
}

void TableView::extendRowSelectionTo(int row) {
    const int n = model_ ? model_->rowCount() : 0;
    if (n <= 0) return;
    row = std::clamp(row, 0, n - 1);
    const int from = (selAnchor_ >= 0) ? selAnchor_ : row;
    const int lo = std::min(from, row);
    const int hi = std::max(from, row);
    std::vector<int> rows;
    rows.reserve(static_cast<size_t>(hi - lo + 1));
    for (int r = lo; r <= hi; ++r) rows.push_back(r);
    setRowSelection(std::move(rows), row, true);
}

bool TableView::isRowSelected(int row) const {
    if (row < 0) return false;
    if (selectionMode_ == SelectionMode::SingleRow) return row == selected_;
    if (selectionMode_ != SelectionMode::MultiRow) return false;
    return std::binary_search(selRows_.begin(), selRows_.end(), row);
}

void TableView::selectAll() {
    const int n = model_ ? model_->rowCount() : 0;
    if (n <= 0) return;
    if (selectionMode_ != SelectionMode::MultiRow) {
        setSelectedRow(0, true);
        return;
    }
    if (static_cast<int>(selRows_.size()) == n) return;   // 已全选，别白造一遍 1M 个整数
    std::vector<int> rows(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) rows[static_cast<size_t>(i)] = i;
    selAnchor_ = 0;
    setRowSelection(std::move(rows), selected_ >= 0 ? selected_ : 0, false);
}

void TableView::clearSelection() {
    currentCol_ = -1;
    if (selectionMode_ == SelectionMode::MultiRow) {
        selAnchor_ = -1;
        setRowSelection({}, -1, false);
        return;
    }
    setSelectedRow(-1, false);
    anchorRow_ = anchorCol_ = activeRow_ = activeCol_ = -1;
    update();
}

void TableView::selectRange(const CellRange& r) {
    const int last = columnCount() - 1;
    if (!r.valid() || last < 0) return;
    setRangeFrom(r.top, logicalColumnIndex(std::min(r.left, last)),
                 r.bottom, logicalColumnIndex(std::min(r.right, last)));
}

TableView::CellRange TableView::selection() const {
    CellRange r;
    if (anchorRow_ < 0 || anchorCol_ < 0 || activeRow_ < 0 || activeCol_ < 0) return r;
    r.top = std::min(anchorRow_, activeRow_);
    r.bottom = std::max(anchorRow_, activeRow_);
    const int a = visualColumnIndex(anchorCol_);
    const int b = visualColumnIndex(activeCol_);
    r.left = std::min(a, b);
    r.right = std::max(a, b);
    return r;
}

bool TableView::isCellSelected(int row, int col) const {
    if (selectionMode_ == SelectionMode::SingleRow) return row == selected_;
    if (selectionMode_ == SelectionMode::MultiRow) return isRowSelected(row);
    if (selectionMode_ != SelectionMode::Range) return false;
    const CellRange r = selection();
    const int visual = visualColumnIndex(col);
    return r.valid() && row >= r.top && row <= r.bottom && visual >= r.left && visual <= r.right;
}

void TableView::setRangeFrom(int ar, int ac, int br, int bc) {
    const int rows = model_ ? model_->rowCount() : 0;
    const int cols = columnCount();
    if (rows <= 0 || cols <= 0) return;
    anchorRow_ = std::clamp(ar, 0, rows - 1);
    anchorCol_ = std::clamp(ac, 0, cols - 1);
    activeRow_ = std::clamp(br, 0, rows - 1);
    activeCol_ = std::clamp(bc, 0, cols - 1);
    currentCol_ = activeCol_;
    update();
    const CellRange r = selection();
    rangeChanged.emit(r.top, r.left, r.bottom, r.right);
}

void TableView::ensureRowVisible(int row) {
    if (row < 0) return;
    const Rect rr = rowRect(row);
    if (rr.isEmpty()) return;
    const int top = scrollY() + headerHeight();
    const int bottom = scrollY() + viewport().h;
    int y = scrollY();
    if (rr.y < top) y = rr.y - headerHeight();          // 行顶贴到表体顶
    else if (rr.bottom() > bottom) y = rr.bottom() - viewport().h;
    setScrollOffset(scrollX(), y);
}

void TableView::updateHeaderBand() {
    const int hh = headerHeight();
    if (hh <= 0) return;
    // 表头钉在视口顶：局部坐标 y 恒为 0，宽度取视口宽（整条重画也只是一条带）
    update(Rect(0, 0, std::max(1, viewport().w), hh));
}

void TableView::setHeaderHoverCol(int col) {
    if (headerHoverCol_ == col) return;
    headerHoverCol_ = col;
    if (col >= 0) {
        lastHeaderHoverCol_ = col;
        detail::fadeIn01(this, headerHover01_, style().hover);
    } else {
        detail::animate01(this, headerHover01_, false, style().hover);
    }
    updateHeaderBand();
}

bool TableView::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled() || !model_) return false;
    const Theme& t = theme();
    const Color glow = t.focusRing;
    if (glow.a <= 0) return false;
    const int sx = scrollX();
    const int sy = scrollY();

    struct Candidate {
        bool ok = false;
        Rect rect;
        int radius = 0;
        float strength = 0.f;
    };
    auto partCandidate = [&](int row, int col, int id, float strength) -> Candidate {
        Candidate cand;
        if (row < 0 || col < 0 || id == 0 || strength <= 0.001f) return cand;
        const int rows = model_->rowCount();
        const int cols = model_->columnCount();
        if (row >= rows || col >= cols) return cand;
        const Rect cell = cellRect(row, col);
        CellLayout lay;
        if (!buildCellLayout(row, col, cell, lay)) return cand;
        for (int i = 0; i < lay.count(); ++i) {
            if (lay.node(i).id != id) continue;
            Rect abs = lay.absoluteRect(i).translated(cell.x, cell.y);
            if (abs.isEmpty()) break;
            const CellKind kind = lay.node(i).kind;
            if (kind == CellKind::Check) {
                const int side = std::min(abs.w, abs.h);
                abs = Rect(abs.x, abs.y + (abs.h - side) / 2, side, side);
                cand.radius = resolveCheck(t).radius;
            } else if (kind == CellKind::Button) {
                cand.radius = resolveButton(t, ButtonVariant::Secondary).radius;
            } else {
                break;
            }
            abs = abs.translated(-sx, -sy);
            if (abs.intersected(rect()).isEmpty()) break;
            cand.ok = true;
            cand.rect = abs;
            cand.strength = std::min(strength, 0.95f);
            break;
        }
        return cand;
    };

    Candidate best;
    const bool pressOn = pressPartRow_ >= 0 && pressPartId_ != 0;
    const int pr = pressOn ? pressPartRow_ : lastPressPartRow_;
    const int pc = pressOn ? pressPartCol_ : lastPressPartCol_;
    const int pid = pressOn ? pressPartId_ : lastPressPartId_;
    Candidate pressing = partCandidate(pr, pc, pid, pressPart01_ * 0.85f);
    if (pressing.ok && pressing.strength > 0.001f) best = pressing;

    const bool hoverOn = hoverPartRow_ >= 0 && hoverPartId_ != 0;
    const int hr = hoverOn ? hoverPartRow_ : lastHoverPartRow_;
    const int hc = hoverOn ? hoverPartCol_ : lastHoverPartCol_;
    const int hid = hoverOn ? hoverPartId_ : lastHoverPartId_;
    Candidate hovering = partCandidate(hr, hc, hid, hoverPart01_ * 0.45f);
    if (hovering.ok && hovering.strength > 0.001f &&
        (!best.ok || hovering.strength > best.strength ||
         (hovering.rect.x == best.rect.x && hovering.rect.y == best.rect.y))) {
        if (best.ok && hovering.rect.x == best.rect.x && hovering.rect.y == best.rect.y)
            hovering.strength = std::max(hovering.strength, best.strength);
        best = hovering;
    }

    if (!best.ok || best.strength <= 0.001f) {
        const bool headerOn = headerHoverCol_ >= 0;
        const int col = headerOn ? headerHoverCol_ : lastHeaderHoverCol_;
        const float hs = headerHover01_ * 0.45f;
        if (col >= 0 && col < model_->columnCount() && hs > 0.001f) {
            const Rect cell(columnX(col), sy, columnWidth(col), headerHeight());
            const Rect fr = funnelRect(cell);
            const int pad = dp(4);
            const Rect target = Rect(fr.x - pad, fr.y - pad, fr.w + pad * 2, fr.h + pad * 2).translated(-sx, -sy);
            if (!target.isEmpty() && !target.intersected(rect()).isEmpty()) {
                best.ok = true;
                best.rect = target;
                best.radius = 4;
                best.strength = std::min(hs, 0.95f);
            }
        }
    }

    if (!best.ok || best.strength <= 0.001f || best.rect.isEmpty()) return false;
    out.rect = best.rect;
    out.radius = std::max(0, best.radius);
    out.color = glow;
    out.strength = best.strength;
    return true;
}

void TableView::updateRow(int row) {
    if (row < 0) return;
    const int y = rowTop(row) - scrollY();  // 内容坐标 -> 控件局部坐标
    const Rect local(0, y, std::max({1, viewport().w, totalColumnWidth()}), rowHeightAt(row));
    if (local.intersected(rect()).isEmpty()) return;  // 视口外：脏了也没人看
    update(local);
}

// ------------------------------------------------------------------ 绘制

void TableView::paintContent(Canvas& c, const Rect& view) {
    paintedRows_ = 0;
    paintedCells_ = 0;
    layoutNodes_ = 0;
    if (!model_) return;
    const int rows = model_->rowCount();
    const int hh = headerHeight();
    const Theme& t = theme();

    const int firstCol = visualIndexAt(scrollX());
    const int lastCol = lastVisibleVisualIndex();
    const Rect body(scrollX(), scrollY() + hh, viewport().w, bodyHeight());
    const int first = firstVisibleRow();
    const int last = lastVisibleRow();
    if (rows > 0 && first >= 0 && last >= first && firstCol >= 0) {
        // 表体行必须裁到表头下边框以下：表头底色是半透明的，不裁的话
        // 滚到表头底下的行会从表头里透出来，和列名叠在一起。
        if (hh > 0) {
            c.save();
            c.clipRect(body);
        }
        // 字体一帧设一次：setFont 会打断文本图元的分批
        c.setFont(FontSpec{t.fontFamily, t.fontNormal, false, false});
        for (int r = first; r <= last; ++r) {
            const Rect rr = rowRect(r);
            if (rr.intersected(view).isEmpty()) continue;  // 半截行只在视口外才跳过
            paintRow(c, r, rr, firstCol, lastCol);
            ++paintedRows_;
        }
        if (findReplaceOpen() && currentCol_ >= 0) {
            const int row = selectionMode_ == SelectionMode::Range ? activeRow_ : selected_;
            const Rect hit = cellRect(row, currentCol_);
            if (!hit.isEmpty()) c.strokeRect(hit, t.accent, dp(2), StrokeAlign::Inner);
        }
        if (hh > 0) c.restore();
    }

    if (hh > 0 && firstCol >= 0) {
        // 表头钉在视口顶上：画在内容坐标 scrollY 处，正好落在局部 y = 0
        paintHeader(c, Rect(scrollX(), scrollY(), viewport().w, hh), firstCol, lastCol);
    }

    // 编辑态那一个 LineEdit 是唯一的子控件，按内容坐标画在最上层（滚动由 childOffset 负责）
    if (editor_) {
        c.save();
        c.clipRect(body);
        paintChildrenInView(c, view, nullptr);
        c.restore();
    }
}

void TableView::setStyle(const TableViewStyle& s) {
    style_ = s;
    hasStyle_ = true;
    update();
}

void TableView::clearStyle() {
    hasStyle_ = false;
    update();
}

const ItemViewStyle& TableView::itemViewStyle() const {
    if (hasItemView_) return itemView_;
    return window()->itemViewStyle();
}

const TableViewStyle& TableView::style() const {
    if (hasStyle_) return style_;   // 控件自己的样式最优先，整份接管
    cached_ = resolveTableView(theme());
    // 合并样式作备用：先看本实例，再看窗口级；都没设就完全不叠加
    if (hasItemView_) {
        applyItemView(cached_, itemView_);
    } else if (Window* w = window(); w && w->hasItemViewStyle()) {
        applyItemView(cached_, w->itemViewStyle());
    }
    return cached_;
}

void TableView::paintRow(Canvas& c, int row, const Rect& rr, int firstCol, int lastCol) {
    const TableViewStyle& s = style();
    const bool rangeMode = (selectionMode_ == SelectionMode::Range);
    // hover 口径与选中口径同步：按行选的模式整行 hover，按单元格选的模式只 hover 当前格
    const bool rowSelectMode =
        (selectionMode_ == SelectionMode::SingleRow || selectionMode_ == SelectionMode::MultiRow);
    const bool rowSel = !rangeMode && isRowSelected(row);
    // 焦点框只画在当前行上：多选几十行时每行都描一圈焦点环，看着像全坏了
    const bool focusRow = rowSel && hasFocus() &&
                          (selectionMode_ != SelectionMode::MultiRow || row == selected_);
    const bool hov = !rowSel && (row == hover_);

    // 行底/底色只画到"表格实际宽度"为止：列宽合计比视口窄时（没开末列铺满），
    // 右边那片空白是面板底色，不能拖出一条没有数据的网格线。
    const int tableW = totalColumnWidth();
    const Rect band(rr.x, rr.y, std::min(rr.w, tableW), rr.h);

    if (s.rowShape) {
        VisualState vs;
        vs.enabled = isEnabled();
        vs.hovered = hov;
        vs.focused = focusRow;
        vs.hover01 = hov ? hover01_ : 0.f;
        vs.checkT = rowSel ? 1.f : 0.f;
        s.rowShape.call(c, band, vs);
    } else if (rowSel) {
        c.fillRect(band, s.rowSelected);
    } else if (alternatingRows_ && (row % 2 != 0)) {
        // 与 TreeView::paint 同一算式：斑马行不能比 surface 亮太多，
        // 否则和 hover 抢眼（hover 是 controlHover，斑马是它的 35% 混合）
        c.fillRect(band, s.rowAlt);
    }
    // 行底已由 rowShape 整行铺过 hover 底色时不再叠第二层
    if (hov && !s.rowShape) {
        const Color& hb = s.rowHover;
        const Color hcCol = detail::mix01(Color(hb.r, hb.g, hb.b, 0), hb, hover01_);
        if (rowSelectMode) {
            c.fillRect(band, hcCol);   // 整行选择：hover 也整行
        } else if (visualColumnIndex(hoverCol_) >= firstCol && visualColumnIndex(hoverCol_) <= lastCol) {
            const Rect hc(columnX(hoverCol_), rr.y, columnWidth(hoverCol_), rr.h);
            c.fillRect(hc, hcCol);     // 单元格选择：hover 只画当前格
        }
    }

    CellState st;
    st.selected = rowSel;
    st.hovered = false;      // 逐格判定，见下面的 cellState
    st.focused = focusRow;
    st.enabled = isEnabled();
    st.hover01 = 0.f;

    const Color textColor = st.enabled ? s.text : s.textDisabled;
    const int padX = dp(kCellPadX);
    const int stroke = visualStroke(c, 1);
    const int gap = dp(6);

    int x = firstCol > 0 ? columnEdges_[firstCol - 1] : 0;
    for (int i = firstCol; i <= lastCol; ++i) {
        const int col = columnOrder_[i];
        const Rect cell(x, rr.y, columnWidth(col), rr.h);
        ++paintedCells_;
        const bool cellSel = rangeMode && isCellSelected(row, col);
        if (cellSel) c.fillRect(cell, s.cellSelected);

        // 只有一半落在视口里的格子才需要额外裁剪；整格可见时省掉 save/clip/restore
        const bool needsClip = cell.x < scrollX() || cell.right() > scrollX() + viewport().w;
        if (needsClip) {
            c.save();
            c.clipRect(cell);
        }
        // 列很窄时左右内边距会把书写宽度吃成 0 —— 那样 drawText 拿到 maxWidth<=0
        // 就直接放弃换行，文字横向溢出（用户看到的"窄列不换行"）。这里按格宽夹一下。
        const int cellPad = std::min(padX, std::max(0, (cell.w - dp(4)) / 2));
        // 默认委托：先给 Model 机会整格接管（自绘进度条、色块），再画它给的文字。
        // 接管了就返回空 text —— 这样默认文字不会盖在自绘内容上。
        CellState cellState = st;
        cellState.selected = st.selected || cellSel;
        cellState.hovered = hov && (rowSelectMode || col == hoverCol_);
        cellState.hover01 = cellState.hovered ? 1.f : 0.f;
        cellState.hoverPart = (row == hoverPartRow_ && col == hoverPartCol_) ? hoverPartId_ : 0;
        cellState.pressedPart = (row == pressPartRow_ && col == pressPartCol_) ? pressPartId_ : 0;

        // 格内部件：同一棵树既用于绘制也用于命中，所以这里按当前列宽实时重建，绝不缓存
        CellLayout lay;
        const CellMetrics cm{cell.w, cell.h, cellPad, gap};
        model_->cellLayout(row, col, cm, lay);
        if (lay.count() > 0) {
            layoutNodes_ += lay.count();
            paintCellLayout(c, lay, cell, row, col);
        }

        model_->cellPaint(row, col, c, cell, cellState);
        const std::string_view sv = model_->cellText(row, col);
        // 有布局树的格子不再画默认文字：那会把按钮/勾选框盖住
        if (lay.count() == 0 && !sv.empty()) {
            // adjusted(l,t,r,b) 的四个参数是"往里缩"，所以右边也是 +padX 而不是 -padX。
            // TextClip：换行模式下超出的行、单行模式下超出的字，一律裁在格子里
            // （以前只靠 needsClip，整格可见时字会压到隔壁列/表头上）。
            int flags = columnAlignment(col) >= 0 ? columnAlignment(col) : model_->cellAlign(row, col);
            flags |= wrap_ ? TextWordWrap : TextEllipsis;   // 换行模式下超出部分被格子裁掉
            flags |= TextClip;
            c.drawText(cell.adjusted(cellPad, 0, cellPad, 0), std::string(sv), textColor, flags);
        }
        if (needsClip) c.restore();
        x += cell.w;
    }

    // 网格线最后画：半透明选中底色不会把线吃掉
    if (horizontalGrid_) {
        c.drawLine(Point(band.x, rr.bottom()), Point(band.right(), rr.bottom()), s.gridLine, stroke);
    }
    if (verticalGrid_) {
        for (int i = firstCol; i < lastCol; ++i) {
            const int gx = columnEdges_[i];
            c.drawLine(Point(gx, rr.y), Point(gx, rr.bottom()), s.gridLine, stroke);
        }
    }
}

// ------------------------------------------------------------------ 单元格部件

bool TableView::buildCellLayout(int row, int col, const Rect& cell, CellLayout& out) const {
    out.clear();
    if (!model_ || row < 0 || col < 0) return false;
    // 内边距按格宽夹一次：极窄列里 12dp 的边距会算出负的可用宽度
    const int padX = dp(kCellPadX);
    const int cellPad = std::min(padX, std::max(0, (cell.w - dp(4)) / 2));
    const CellMetrics m{cell.w, cell.h, cellPad, dp(6)};
    model_->cellLayout(row, col, m, out);
    return out.count() > 0;
}

// 取包含该点的最深节点：按数组顺序遍历，后写的（子/上面的）覆盖先写的。
// 只对"当前这一格"跑，节点上限 24，不进帧循环。
int TableView::hitCellNode(const CellLayout& lay, const Point& inCell) const {
    int hit = -1;
    for (int i = 0; i < lay.count(); ++i) {
        if (lay.node(i).id == 0) continue;   // 纯装饰不参与命中
        if (lay.absoluteRect(i).contains(inCell)) hit = i;
    }
    return hit;
}

void TableView::paintCellLayout(Canvas& c, const CellLayout& lay, const Rect& cell, int row, int col) {
    for (int i = 0; i < lay.count(); ++i) {
        if (lay.node(i).parent < 0) paintCellNode(c, lay, i, cell, row, col);
    }
}

void TableView::paintCellNode(Canvas& c, const CellLayout& lay, int index, const Rect& cell, int row, int col) {
    const CellNode& n = lay.node(index);
    const Rect abs = lay.absoluteRect(index).translated(cell.x, cell.y);
    if (abs.isEmpty()) return;

    // 容器开裁剪：子部件不能溢到相邻格去（半截格已经在外面裁过一层了）
    const bool clip = (n.flags & CellClip) != 0;
    if (clip) {
        c.save();
        c.clipRect(abs);
    }

    const Theme& t = theme();
    const TableViewStyle& ts = style();
    VisualState st;
    st.enabled = isEnabled() && (n.flags & CellEnabled) != 0;
    const bool hovActive = n.id != 0 && row == hoverPartRow_ && col == hoverPartCol_ && n.id == hoverPartId_;
    const bool hovFading = !hovActive && hoverPartRow_ < 0 && hoverPart01_ > 0.001f && n.id != 0 &&
                           row == lastHoverPartRow_ && col == lastHoverPartCol_ && n.id == lastHoverPartId_;
    const bool hov = hovActive || hovFading;
    const bool prsActive = n.id != 0 && row == pressPartRow_ && col == pressPartCol_ && n.id == pressPartId_;
    const bool prsFading = !prsActive && pressPartId_ == 0 && pressPart01_ > 0.001f && n.id != 0 &&
                           row == lastPressPartRow_ && col == lastPressPartCol_ && n.id == lastPressPartId_;
    const bool prs = prsActive || prsFading;
    st.hovered = hov;
    st.pressed = prs || pressPart01_ > 0.001f;
    st.hover01 = hov ? hoverPart01_ : 0.f;
    st.press01 = st.pressed ? pressPart01_ : 0.f;

    switch (n.kind) {
    case CellKind::Label:
        if (!n.text.empty()) {
            c.setFont(FontSpec{t.fontFamily, t.fontNormal, false, false});
            c.drawText(abs, std::string(n.text), st.enabled ? ts.text : ts.textDisabled,
                       AlignLeft | AlignVCenter | TextEllipsis);
        }
        break;
    case CellKind::Button: {
        // 外观复用：和真 Button 同一条函数，只是状态从 View 的整数来
        paintButtonVisual(c, abs, t, resolveButton(t, ButtonVariant::Secondary), st, std::string(n.text));
        break;
    }
    case CellKind::Check: {
        const CheckStyle cs = resolveCheck(t);
        const int side = std::min(abs.w, abs.h);
        const Rect box(abs.x, abs.y + (abs.h - side) / 2, side, side);
        // 格内勾选框是绘制节点（不是实体 CheckBox）：自己维护过渡系数，
        // 初次出现直接取当前值，之后勾选/取消用 selection 时长淡入淡出。
        const std::uint64_t key = (static_cast<std::uint64_t>(row) << 40) ^
                                  (static_cast<std::uint64_t>(col) << 24) ^ static_cast<std::uint64_t>(n.id);
        const float want = (n.flags & CellChecked) ? 1.f : 0.f;
        auto [it, inserted] = checkAnim01_.try_emplace(key, want);
        if (!inserted) detail::animateTo01(this, it->second, want, ts.selection);
        paintCheckVisual(c, box, t, cs, st, it->second,
                         (n.flags & CellIndeterminate) != 0, CheckShape::Box, std::string(), Rect(), 0);
        break;
    }
    case CellKind::Dot: {
        const int d = std::min(abs.w, abs.h);
        c.fillEllipse(Rect(abs.x, abs.y + (abs.h - d) / 2, d, d), st.enabled ? ts.dot : ts.textDisabled);
        break;
    }
    case CellKind::Badge: {
        // 圆角半径跟着文字宽度走：pill（h/2）只在徽标明显比文字宽时才用。
        // 「A 级」这种 46dp 的窄徽标套 pill 会把两端圆角压到字上（左右各吃掉一个字形），
        // 所以留白不够时退成小圆角矩形。宽度够的「已入库」仍然是标准 pill，外观不变。
        int radius = std::max(2, abs.h / 2);
        int textW = 0;
        if (!n.text.empty()) {
            c.setFont(FontSpec{t.fontFamily, t.fontNormal, false, false});
            textW = c.measureText(std::string(n.text)).w;
            const int flat = (abs.w - textW) / 2;   // 文字与徽标边缘之间的留白
            if (flat < radius) radius = std::max(3, std::min(radius, flat + 2));
        }
        c.fillRoundRect(abs, radius, st.enabled ? ts.badge : ts.badgeDisabled);
        if (!n.text.empty()) {
            c.drawText(abs, std::string(n.text), ts.badgeText, AlignHCenter | AlignVCenter);
        }
        break;
    }
    case CellKind::Container:
    case CellKind::Custom:
    default:
        break;   // 容器只提供矩形/裁剪；Custom 交给 cellPaint 自己画
    }

    // 子节点：数组里不一定连续，扫一遍 parent == index 的（≤24 个，代价可忽略）
    for (int j = index + 1; j < lay.count(); ++j) {
        if (lay.node(j).parent == index) paintCellNode(c, lay, j, cell, row, col);
    }
    if (clip) c.restore();
}

void TableView::paintHeader(Canvas& c, const Rect& hr, int firstCol, int lastCol) {
    const Theme& t = theme();
    const TableViewStyle& s = style();
    const int stroke = visualStroke(c, 1);
    // 表头底色也只铺到表格宽度：右边空白不画线、也不铺表头色（否则像多出一个空格子）
    const Rect band(hr.x, hr.y, std::min(hr.w, totalColumnWidth()), hr.h);
    // 表头是"表面"而不是指示器：透明窗体下按窗口着色强度派生 alpha。
    const Color headerFill = c.deriveSurfaceFill(s.headerBg);
    if (s.headerShape) {
        VisualState vs;
        vs.enabled = isEnabled();
        s.headerShape.call(c, band, vs);
    } else {
        c.fillRect(band, headerFill);
    }
    c.drawLine(Point(band.x, band.bottom()), Point(band.right(), band.bottom()), s.headerBottomLine, stroke);

    c.setFont(FontSpec{t.fontFamily, t.fontNormal, true, false});
    const int padX = dp(kCellPadX);
    const int h = hr.h;

    int x = firstCol > 0 ? columnEdges_[firstCol - 1] : 0;
    for (int i = firstCol; i <= lastCol; ++i) {
        const int col = columnOrder_[i];
        const int w = columnWidth(col);
        const Rect cell(x, hr.y, w, h);
        const std::string_view sv = model_->headerText(col);
        const bool sorted = (col == sortCol_);
        const bool wantsFunnel = filterEnabled_;
        const Rect fr = funnelRect(cell);
        const Rect ar = sortRect(cell, col);
        const bool needsClip = cell.x < hr.x || cell.right() > hr.right() ||
                               (wantsFunnel && fr.x - dp(4) < cell.x) || (sorted && ar.x - dp(2) < cell.x);
        if (needsClip) {
            c.save();
            c.clipRect(cell);
        }
        // 图标永不隐藏：右端漏斗、漏斗左边的排序箭头位置定死。
        // 文字只画到图标左侧，不再"让不开就滑到图标底下"——图标那一条最后用表头底色盖一遍，
        // 这样窄列里也不会出现"字压在漏斗上"的糊字。
        const bool hasIcon = wantsFunnel || sorted;
        const int iconLeft = wantsFunnel ? fr.x : (sorted ? ar.x : cell.right() - padX);

        if (!sv.empty()) {
            const int hPad = std::min(padX, std::max(0, (w - dp(4)) / 2));
            // 表头一律左对齐：Model 的数字列可能给 AlignRight，那套只适用于表体
            const int right = hasIcon ? iconLeft - dp(kHeaderTextGap) : (cell.right() - hPad);
            const Rect tr(cell.x + hPad, cell.y, std::max(0, right - cell.x - hPad), cell.h);
            if (tr.w > 0) {
                // TextClip 兜住一切越界；宽度真不够才补省略号（放得下就整词显示，别没事加"…"）
                const int need = c.measureText(std::string(sv), -1, AlignLeft).w;
                const int flags = AlignLeft | AlignVCenter |
                                  (need > tr.w ? TextFlag::TextEllipsis : TextFlag(0)) | TextFlag::TextClip;
                c.drawText(tr, std::string(sv), s.headerText, flags);
            }
        }
        // 图标条铺一层表头底色再画图标：文字绝不会从图标缝里透出来。
        // 只在表头完全不透明时补这一层——派生过的表头再叠一次同色会把图标条压暗成一条。
        // 半透明表头靠文字矩形右边界 + TextClip 兜住，本来就画不到图标下面。
        if (hasIcon && headerFill.a >= 255) {
            const Rect iconBg(iconLeft - dp(2), cell.y, cell.right() - iconLeft + dp(2), cell.h);
            c.fillRect(iconBg, headerFill);
        }
        if (sorted) paintSortArrow(c, ar, sortAsc_, s.sortArrow);
        if (wantsFunnel) {
            const bool active = funnelActive(col);
            const bool hot = (col == headerHoverCol_);
            if (hot) {  // 悬停垫一层圆角底：图标本来就在表头底色上，单靠换色看不出来
                // 注意 adjusted 的 r/b 是"往里收"，要放大必须显式给 LTRB
                const int pad = dp(4);
                const Rect bg = Rect::fromLTRB(fr.left() - pad, fr.top() - pad, fr.right() + pad,
                                               fr.bottom() + pad);
                c.fillRoundRect(bg, 4, s.filterBgHover);
            }
            paintFunnel(c, fr, active ? s.filterIconActive : (hot ? s.filterIconHot : s.filterIcon), active,
                        s.filterGlyph);
        }
        if (needsClip) c.restore();
        x += w;
    }

    // 列分隔线（表头里也画，才跟表体的竖线接得上）
    for (int i = firstCol; i < lastCol; ++i) {
        const int gx = columnEdges_[i];
        c.drawLine(Point(gx, hr.y + dp(6)), Point(gx, hr.bottom() - dp(6)), s.headerDivider, stroke);
    }
    if (s.decor) {
        VisualState vs;
        vs.enabled = isEnabled();
        s.decor.call(c, hr, vs);
    }
    if (moveTarget_ >= 0) {
        const int from = visualColumnIndex(headerPressCol_);
        const int line = std::max(1, dp(2));
        c.fillRect(Rect(columnX(headerPressCol_), hr.bottom() - line, columnWidth(headerPressCol_), line), t.accent);
        if (from != moveTarget_) {
            const int edge = moveTarget_ < from ? columnX(columnOrder_[moveTarget_]) : columnEdges_[moveTarget_];
            const int left = std::clamp(edge - line / 2, hr.x, std::max(hr.x, hr.right() - line));
            c.fillRect(Rect(left, hr.y, line, hr.h), t.accent);
        }
    }
}

// 表头右端两枚图标的落点：漏斗在左、排序箭头在最右（用户定的顺序），
// 两者都"永不隐藏"，文字再往这块让位。
Rect TableView::funnelRect(const Rect& cell) const {
    const int side = dp(kFunnelIcon);
    // 箭头占最右一列；漏斗贴在它左边一个间隙
    const int arrowLeft = cell.right() - dp(kHeaderIconRight) - dp(kSortArrowW);
    const int slotRight = arrowLeft - dp(kIconGap);
    const int slotLeft = slotRight - dp(kFunnelW);
    return Rect(slotLeft + (dp(kFunnelW) - side) / 2, cell.y + (cell.h - side) / 2, side, side);
}

Rect TableView::sortRect(const Rect& cell, int col) const {
    (void)col;
    const int side = dp(kSortArrowIcon);
    const int slotRight = cell.right() - dp(kHeaderIconRight);
    return Rect(slotRight - dp(kSortArrowW) + (dp(kSortArrowW) - side) / 2,
                cell.y + (cell.h - side) / 2, side, side);
}

int TableView::filterIconAt(int localX) const {
    if (!filterEnabled_ || headerHeight() <= 0 || !model_) return -1;
    const int contentX = localX + scrollX();
    const int col = columnIndexAt(contentX);
    // 窄列图标可能贴住左边界。和绘制一样限制在本列内，给分隔线留出拖动区。
    if (col < 0 || columnEdgeAt(localX) >= 0) return -1;
    const Rect f = funnelRect(Rect(columnX(col), scrollY(), columnWidth(col), headerHeight()));
    const int pad = dp(1);
    return contentX >= f.x - pad && contentX <= f.right() + pad ? col : -1;
}

void TableView::setFilterEnabled(bool on) {
    if (filterEnabled_ == on) return;
    filterEnabled_ = on;
    update();
}

void TableView::setColumnFiltered(int col, bool on) {
    if (col < 0) return;
    if (static_cast<int>(columnFiltered_.size()) <= col) columnFiltered_.resize(static_cast<std::size_t>(col) + 1, false);
    if (columnFiltered_[static_cast<std::size_t>(col)] == on) return;
    columnFiltered_[static_cast<std::size_t>(col)] = on;
    update();
}

bool TableView::columnFiltered(int col) const {
    return col >= 0 && col < static_cast<int>(columnFiltered_.size()) &&
           columnFiltered_[static_cast<std::size_t>(col)];
}

// 漏斗高亮：调用方手工置的标记，或者 Model 自己就说"这一列在筛"。
// 两条路都留着 —— 外部可以不 setColumnFiltered 就让漏斗亮起来（代理模型直接答）。
bool TableView::funnelActive(int col) const {
    if (columnFiltered(col)) return true;
    if (auto* prov = dynamic_cast<FilterValueProvider*>(model_)) return !prov->columnFilter(col).empty();
    return false;
}

// ---- 值集合面板 ----

void TableView::openFilterPanel(int col) {
    if (!model_ || col < 0 || col >= columnCount()) return;
    auto* prov = dynamic_cast<FilterValueProvider*>(model_);
    if (!prov) return;                 // 没有筛选取值协议：只发信号，交给调用方
    Window* w = window();
    if (!w) return;

    closeFilterPanel();

    // 锚点 = 表头那一格的窗口坐标（面板贴在它下沿；下面放不下自动翻到上方）
    const int x = columnX(col) - scrollX();
    const int w0 = columnWidth(col);
    const Rect anchor = Rect(windowRect().x + x, windowRect().y, w0, headerHeight());

    const int maxH = std::max(dp(160), w->height() - dp(24));
    auto* p = new FilterPanel();
    filterPanel_ = p;
    p->open(col, std::string(model_->headerText(col)), prov->filterValues(col, filterCascade_),
            prov->columnFilter(col));

    p->onApply = [this, prov](int column, std::vector<std::string> values) {
        if (!prov || !model_) return;
        prov->applyColumnFilter(column, std::move(values));
        const bool active = !prov->columnFilter(column).empty();
        setColumnFiltered(column, active);
        // 不用再补发 changed：applyColumnFilter 内部重扫完已经发过了（漏发就是重复整表重排）
    };
    // 勾选全空：这列 0 行。空 values 是"清除筛选"，那条走上面的 onApply
    p->onApplyNone = [this, prov](int column) {
        if (!prov || !model_) return;
        prov->applyColumnNone(column);
        setColumnFiltered(column, true);   // 漏斗照样点亮：确实在筛（筛出 0 行）
    };
    p->onOnlyThis = [this, prov](int column, std::string value) {
        if (!prov) return;
        prov->applyColumnFilter(column, std::vector<std::string>{std::move(value)});
        setColumnFiltered(column, true);
    };
    p->onCancel = [this, prov](int column, std::vector<std::string> values) {
        if (!prov) return;
        prov->applyColumnFilter(column, std::move(values));
        setColumnFiltered(column, !prov->columnFilter(column).empty());
    };
    // 取消时快照本来就是"一个都不许"：还原成 0 行，而不是"清除筛选"
    p->onCancelNone = [this, prov](int column) {
        if (!prov) return;
        prov->applyColumnNone(column);
        setColumnFiltered(column, true);
    };
    p->onDismiss = [this] { closeFilterPanel(); };
    p->onClosed = [this] {
        // 点外部 / Esc 由窗口（或顶层弹窗）关掉面板，这里只负责复位指针（别再去 closeOverlay 一次）
        filterPanel_ = nullptr;
        filterPanelHost_ = nullptr;
    };

    if (w->usesTopLevelPopups()) {
        const Size want = p->wantedSize(w0, 0);
        const Rect ownerWr = windowRect();
        const Rect anchorLocal(anchor.x - ownerWr.x, anchor.y - ownerWr.y, anchor.w, anchor.h);
        PopupWindow* host = createTopLevelPanel(w, p, this, anchorLocal, want, Placement::Below, 2, 8, 0,
                                                true, true);
        if (!host) {
            filterPanel_ = nullptr;
            delete p;
            return;
        }
        filterPanelHost_ = host;
        host->dismissed.connect(p->guard(), [p]() { p->overlayClosing(); });
        host->show();
        update();
        return;
    }

    const Size want = p->wantedSize(w0, maxH);
    const PlacementResult pr = placeOverlay(anchor, want, Size(w->width(), w->height()), Placement::Below, dp(2));
    p->setGeometry(Rect(pr.pos.x, pr.pos.y, want.w, want.h));
    w->addOverlay(p, Window::OverlayPolicy::DismissOnOutsideClick);
    // 窗口内浮层模式：表格滚动/列宽变化时筛选面板跟着表头格走。
    const Rect anchorLocal(x, 0, w0, headerHeight());
    w->trackOverlayAnchor(p, this, anchorLocal, [this, w, w0, maxH](const Rect& ar) {
        if (!filterPanel_ || window() != w) return;
        const Size sz = filterPanel_->wantedSize(w0, maxH);
        const PlacementResult next = placeOverlay(ar, sz, Size(w->width(), w->height()), Placement::Below, dp(2));
        filterPanel_->setGeometry(Rect(next.pos.x, next.pos.y, sz.w, sz.h));
    });
    update();
}

void TableView::closeFilterPanel() {
    if (!filterPanel_) return;
    FilterPanel* p = filterPanel_;
    filterPanel_ = nullptr;
    if (filterPanelHost_) {
        PopupWindow* host = filterPanelHost_;
        filterPanelHost_ = nullptr;
        if (host->guard().alive()) host->dismiss();
    } else if (Window* w = window()) {
        w->closeOverlay(p);
    }
    update();
}

// ------------------------------------------------------------------ 事件

void TableView::onScrollChanged() {
    hover_ = -1;
    hoverCol_ = -1;
    hoverPartRow_ = hoverPartCol_ = -1;
    hoverPart01_ = 0.f;
    pressPart01_ = 0.f;
    // 大表懒量：滚到新的一段，顺手把这一段的行高量出来（只量视口附近，不是全表）
    if (lazyRows_ && model_ && !recomputingRows_) {
        recomputingRows_ = true;
        recomputeRowHeights();
        recomputingRows_ = false;
    }
    hoverPartId_ = 0;
}

void TableView::onViewportResized() {
    resizeSections();
    updateScrollBars();
}

int TableView::wheelStep() const { return std::max(1, rowH_ * 3); }
int TableView::lineStep() const { return std::max(1, rowH_); }

void TableView::setColumnsMovable(bool on) {
    columnsMovable_ = on;
    if (!on && headerPressCol_ >= 0) cancelHeaderDrag();
}

void TableView::clickHeader(int col) {
    headerClicked.emit(col);
    if (clickSort_) applyHeaderSort(col);
}

void TableView::cancelHeaderDrag() {
    if (resizeCol_ < 0 && headerPressCol_ < 0) return;
    resizeCol_ = headerPressCol_ = moveTarget_ = -1;
    setCursor(CursorShape::Arrow);
    updateHeaderBand();
}

void TableView::updateHeaderDrag(int localX) {
    const int dx = localX - headerStartX_;
    if (resizeCol_ >= 0) {
        // 缩窄时 scrollX 可能被夹回新的最大值，不能把这个变化再算成鼠标位移。
        if (columnUserResizable(resizeCol_)) applyDeviceWidth(resizeCol_, resizeStartW_ + dx);
        else cancelHeaderDrag();
        return;
    }
    if (headerPressCol_ < 0 || (moveTarget_ < 0 && std::abs(dx) < dp(5))) return;
    const int x = std::clamp(localX + scrollX(), 0, std::max(0, totalColumnWidth() - 1));
    const int target = visualIndexAt(x);
    if (target == moveTarget_) return;
    moveTarget_ = target;
    setCursor(CursorShape::SizeAll);
    updateHeaderBand();
}

void TableView::moveColumn(int from, int to) {
    if (from == to) return;
    const int col = columnOrder_[from];
    const CellRange before = selection();
    columnOrder_.erase(columnOrder_.begin() + from);
    columnOrder_.insert(columnOrder_.begin() + to, col);
    resizeSections();   // 末列铺满跟着显示顺序走
    recomputeRowHeights();
    positionEditor();
    setScrollOffset(scrollX(), scrollY());
    update();
    const CellRange after = selection();
    if (before.left != after.left || before.right != after.right)
        rangeChanged.emit(after.top, after.left, after.bottom, after.right);
    columnMoved.emit(col, from, to);
}

bool TableView::mousePressEvent(MouseEvent& e) {
    if (e.button() == MouseButton::Left) cancelHeaderDrag();
    if (ScrollView::mousePressEvent(e)) return true;  // 滚动条优先，别当成点行
    if (e.button() != MouseButton::Left || !model_) return false;
    const Point lp = e.pos();
    const int hh = headerHeight();

    // 点到别的格子 = 结束当前编辑（提交）。点在编辑框自己身上时事件不会走到这里
    if (isEditing() && (lp.y >= hh)) {
        const int r = rowAtLocal(lp.y);
        const int c = columnIndexAt(lp.x + scrollX());
        if (r != editRow_ || c != editCol_) commitEdit();
    }

    if (hh > 0 && lp.y < hh) {
        // 漏斗、分隔线各自独占命中区，剩下的标题区才判断点击或换序。
        const int funnel = filterIconAt(lp.x);
        if (funnel >= 0) {
            filterClicked.emit(funnel);
            // Model 支持筛选取值协议就顺手把面板弹出来（调用方不必自己接线）；
            // 不支持就只留上面那个信号，行为与老版本一致
            if (dynamic_cast<FilterValueProvider*>(model_)) openFilterPanel(funnel);
            e.accept();
            return true;
        }
        const int edge = columnEdgeAt(lp.x);
        if (edge >= 0) {
            resizeCol_ = edge;
            headerStartX_ = lp.x;
            resizeStartW_ = columnWidth(edge);
            setCursor(CursorShape::SizeWE);
            e.accept();
            return true;
        }
        const int col = columnIndexAt(lp.x + scrollX());
        if (col < 0) return false;
        if (columnsMovable_) {
            headerPressCol_ = col;
            headerStartX_ = lp.x;
        } else {
            clickHeader(col);
        }
        e.accept();
        return true;
    }

    const int row = rowAtLocal(lp.y);
    if (row < 0) return false;
    currentCol_ = columnIndexAt(lp.x + scrollX());
    if (findReplaceOpen()) updateRow(row);

    // 格内部件优先于"整行点击"：先问这一格有没有布局树，命中就记下按下的是哪个部件
    {
        const int c0 = currentCol_;
        if (c0 >= 0) {
            const Rect cell = cellRect(row, c0);
            CellLayout lay;
            if (buildCellLayout(row, c0, cell, lay)) {
                const int node = hitCellNode(lay, Point(lp.x + scrollX() - cell.x, lp.y + scrollY() - cell.y));
                if (node >= 0) {
                    setSelectedRow(row, false);
                    pressPartRow_ = lastPressPartRow_ = row;
                    pressPartCol_ = lastPressPartCol_ = c0;
                    pressPartId_ = lastPressPartId_ = lay.node(node).id;
                    hoverPartRow_ = lastHoverPartRow_ = row;
                    hoverPartCol_ = lastHoverPartCol_ = c0;
                    hoverPartId_ = lastHoverPartId_ = lay.node(node).id;
                    hoverPart01_ = pressPart01_ = 0.f;
                    detail::animateTo01(this, hoverPart01_, 1.f, style().hover);
                    detail::animateTo01(this, pressPart01_, 1.f, style().hover);
                    updateRow(row);
                    e.accept();
                    return true;
                }
            }
        }
    }

    pressed_ = row;
    if (selectionMode_ == SelectionMode::MultiRow) {
        // 修饰键语义对齐资源管理器 / TreeView::Extended：
        //   Ctrl    切换这一行（不动别人）
        //   Shift   锚点到这一行的一条（替换，不累加）
        //   裸按    只选这一行，并允许按住往下拖出一段
        const int mods = e.modifiers();
        if ((mods & ControlModifier) != 0) {
            toggleRowSelected(row);
            selAnchor_ = row;
            pressed_ = -1;   // Ctrl 点选不算一次"点击"（上层常把 rowClicked 当"打开"）
        } else if ((mods & ShiftModifier) != 0 && selAnchor_ >= 0) {
            extendRowSelectionTo(row);
            pressed_ = -1;
        } else {
            selAnchor_ = row;
            rowDragging_ = true;
            rowDragMoved_ = false;
            setRowSelection({row}, row, false);
        }
    } else if (selectionMode_ == SelectionMode::SingleRow) {
        setSelectedRow(row, false);
    } else if (selectionMode_ == SelectionMode::Range) {
        const int col = columnIndexAt(lp.x + scrollX());
        if (col < 0) return false;
        rangeDragging_ = true;
        setRangeFrom(row, col, row, col);
        setSelectedRow(row, false);   // 当前行跟着走，键盘还能接着用
    }
    e.accept();
    return true;
}

bool TableView::mouseReleaseEvent(MouseEvent& e) {
    if (resizeCol_ >= 0 || headerPressCol_ >= 0) {
        if (e.button() != MouseButton::Left) return false;
        // 最后一段移动可能被系统合并，松手时用最终坐标再算一次。
        updateHeaderDrag(e.pos().x);
        const int resize = resizeCol_;
        const int col = headerPressCol_;
        const int target = moveTarget_;
        cancelHeaderDrag();
        e.accept();
        if (resize >= 0) {
            if (columnWidth(resize) != resizeStartW_) columnResized.emit(resize, columnWidth(resize));
        } else if (target >= 0) {
            moveColumn(visualColumnIndex(col), target);
        } else if (col >= 0 && e.pos().y >= 0 && e.pos().y < headerHeight() &&
                   columnIndexAt(e.pos().x + scrollX()) == col) {
            clickHeader(col);
        }
        return true;
    }
    // 格内部件：按下与松开在同一部件上才算一次点击
    if (pressPartId_ != 0) {
        const int pr = pressPartRow_;
        const int pc = pressPartCol_;
        const std::uint16_t pid = pressPartId_;
        lastPressPartRow_ = pr;
        lastPressPartCol_ = pc;
        lastPressPartId_ = pid;
        pressPartRow_ = pressPartCol_ = -1;
        pressPartId_ = 0;
        detail::animate01(this, pressPart01_, false, style().hover);
        bool same = false;
        if (e.button() == MouseButton::Left) {
            const Point lp = e.pos();
            if (rowAtLocal(lp.y) == pr && columnIndexAt(lp.x + scrollX()) == pc) {
                const Rect cell = cellRect(pr, pc);
                CellLayout lay;
                if (buildCellLayout(pr, pc, cell, lay)) {
                    const int node =
                        hitCellNode(lay, Point(lp.x + scrollX() - cell.x, lp.y + scrollY() - cell.y));
                    same = node >= 0 && lay.node(node).id == pid;
                }
            }
        }
        updateRow(pr);
        if (same && !(model_ && model_->cellPartActivated(pr, pc, pid))) cellPartClicked.emit(pr, pc, pid);
        pressed_ = -1;
        e.accept();
        return true;
    }

    if (rowDragging_) {
        rowDragging_ = false;
        // 按下后没拖动过 = 一次普通的整行点击（上层常拿 rowClicked 当"打开"）
        const int clicked = pressed_;
        pressed_ = -1;
        if (!rowDragMoved_ && clicked >= 0 && rowAtLocal(e.pos().y) == clicked) rowClicked.emit(clicked);
        e.accept();
        return true;
    }
    if (rangeDragging_) {
        rangeDragging_ = false;
        e.accept();
        return true;
    }
    if (ScrollView::mouseReleaseEvent(e)) return true;
    const int pressed = pressed_;
    pressed_ = -1;
    if (pressed < 0 || e.button() != MouseButton::Left) return false;
    const Point lp = e.pos();
    const int row = rowAtLocal(lp.y);
    if (row == pressed) {
        rowClicked.emit(pressed);
        e.accept();
        return true;
    }
    return false;
}

bool TableView::mouseMoveEvent(MouseEvent& e) {
    if (resizeCol_ >= 0 || headerPressCol_ >= 0) {
        if (e.buttons() & LeftButton) updateHeaderDrag(e.pos().x);
        else cancelHeaderDrag();   // 窗口失去抓取，未收到松手事件
        e.accept();
        return true;
    }
    if (rowDragging_) {
        // 按住左键拖：从锚点拉出一段（替换，和 Shift 连选同义）
        const int row = rowAtLocalClamped(e.pos().y);
        if (row >= 0 && selAnchor_ >= 0 && row != selected_) {
            extendRowSelectionTo(row);
            rowDragMoved_ = true;
        }
        e.accept();
        return true;
    }
    if (rangeDragging_) {
        const int row = rowAtLocalClamped(e.pos().y);
        const int col = columnIndexAt(std::clamp(e.pos().x + scrollX(), 0, std::max(0, totalColumnWidth() - 1)));
        if (row >= 0 && col >= 0) setRangeFrom(anchorRow_, anchorCol_, row, col);
        e.accept();
        return true;
    }
    if (ScrollView::mouseMoveEvent(e)) return true;  // 拖条 / 悬停滚动条
    if (!model_) return false;

    const int hh = headerHeight();
    if (hh > 0 && e.pos().y < hh) {
        const int funnelCol = filterIconAt(e.pos().x);
        const bool onFunnel = funnelCol >= 0;
        setCursor(onFunnel ? CursorShape::Hand
                           : (columnEdgeAt(e.pos().x) >= 0 ? CursorShape::SizeWE : CursorShape::Arrow));
        // 漏斗悬停：只给那一枚图标垫底，表头其余部分不动
        setHeaderHoverCol(funnelCol);
        const int old = hover_;
        const int oldCol = hoverCol_;
        if (old >= 0) detail::animate01(this, hover01_, false, style().hover);
        hover_ = -1;
        hoverCol_ = -1;
        updateRow(old);
        if (oldCol >= 0) updateRow(old);
        clearPartHover();
        return true;
    }
    if (cursor() != CursorShape::Arrow && cursor() != CursorShape::Hand) setCursor(CursorShape::Arrow);
    if (headerHoverCol_ >= 0) {   // 离开表头：漏斗的悬停底要收回去
        setHeaderHoverCol(-1);
    }

    const int row = rowAtLocal(e.pos().y);
    const int col = row >= 0 ? columnIndexAt(e.pos().x + scrollX()) : -1;
    if (row != hover_ || col != hoverCol_) {
        const int old = hover_;
        if (row != hover_) {
            if (row >= 0) detail::fadeIn01(this, hover01_, style().hover);
            else detail::animate01(this, hover01_, false, style().hover);
        }
        hover_ = row;
        hoverCol_ = col;
        updateRow(old);
        updateRow(row);
    }

    // 部件悬停：只算当前这一格，行/列/节点都没变就不重画
    int pr = -1;
    int pc = -1;
    std::uint16_t pid = 0;
    if (row >= 0) {
        const int c0 = columnIndexAt(e.pos().x + scrollX());
        if (c0 >= 0) {
            const Rect cell = cellRect(row, c0);
            CellLayout lay;
            if (buildCellLayout(row, c0, cell, lay)) {
                const int node =
                    hitCellNode(lay, Point(e.pos().x + scrollX() - cell.x, e.pos().y + scrollY() - cell.y));
                if (node >= 0) {
                    pr = row;
                    pc = c0;
                    pid = lay.node(node).id;
                }
            }
        }
    }
    if (pr != hoverPartRow_ || pc != hoverPartCol_ || pid != hoverPartId_) {
        const int oldRow = hoverPartRow_;
        const int oldCol = hoverPartCol_;
        const int oldId = hoverPartId_;
        hoverPartRow_ = pr;
        hoverPartCol_ = pc;
        hoverPartId_ = pid;
        if (pr >= 0) {
            // 从旧节点切到新节点：新节点从 0 淡入；旧节点直接消失（不留脏 hover 底）
            lastHoverPartRow_ = pr;
            lastHoverPartCol_ = pc;
            lastHoverPartId_ = pid;
            if (pr != oldRow || pc != oldCol || pid != oldId) detail::fadeIn01(this, hoverPart01_, style().hover);
        } else {
            detail::animate01(this, hoverPart01_, false, style().hover);
        }
        if (oldRow >= 0) updateRow(oldRow);
        if (pr >= 0) updateRow(pr);
        setCursor(pr >= 0 ? CursorShape::Hand : CursorShape::Arrow);
    }
    return row >= 0;
}

void TableView::clearPartHover() {
    if (hoverPartRow_ < 0) return;
    const int r = hoverPartRow_;
    hoverPartRow_ = hoverPartCol_ = -1;
    hoverPartId_ = 0;
    updateRow(r);
    detail::animate01(this, hoverPart01_, false, style().hover);
}

void TableView::leaveEvent() {
    ScrollView::leaveEvent();
    if (headerHoverCol_ >= 0) {
        setHeaderHoverCol(-1);
    }
    const int old = hover_;
    hover_ = -1;
    hoverCol_ = -1;
    updateRow(old);
    clearPartHover();
    if (resizeCol_ < 0 && moveTarget_ < 0 && cursor() != CursorShape::Arrow) setCursor(CursorShape::Arrow);
}

// ------------------------------------------------------------------ 换行 / 编辑

void TableView::setCellWrap(bool on) {
    if (wrap_ == on) return;
    wrap_ = on;
    if (editor_) editor_->setWrap(on);   // 正在编辑时切开关，编辑框当场跟着换行/不换行
    recomputeRowHeights();
    updateScrollBars();
    setScrollOffset(scrollX(), scrollY());
    update();
}

void TableView::setAutoRowHeight(bool on) {
    if (autoRowHeight_ == on) return;
    autoRowHeight_ = on;
    recomputeRowHeights();
    positionEditor();
    setScrollOffset(scrollX(), scrollY());
    updateScrollBars();
    update();
}

void TableView::setAutoRowHeightLimit(int rows) {
    autoRowHeightLimit_ = std::max(0, rows);
    recomputeRowHeights();
    updateScrollBars();
    setScrollOffset(scrollX(), scrollY());
    update();
}

// 按"每格折行后要几行"算每行高度，存成前缀和。
// 行数超过 autoRowHeightLimit_ 时走懒量：只量视口附近这一段，其余行先按固定行高，
// 滚到哪儿量到哪儿。1M 行全量量文字要几十秒，拖列宽时更不可能每帧全表重算。
void TableView::recomputeRowHeights() {
    if (!autoRowHeight_ || !wrap_ || !model_) {
        rowTops_.clear();
        lazyRows_ = false;
        rowHeights_.clear();
        rowMeasured_.clear();
        lazyWidths_.clear();
        return;
    }
    const int rows = model_->rowCount();
    const int cols = model_->columnCount();
    if (rows <= 0 || cols <= 0) {
        rowTops_.clear();
        lazyRows_ = false;
        rowHeights_.clear();
        rowMeasured_.clear();
        lazyWidths_.clear();
        return;
    }

    const float sc = scaleFactor() > 0.f ? scaleFactor() : 1.f;
    const FontSpec spec{theme().fontFamily, theme().fontNormal, false, false};
    const int padX = dp(kCellPadX);
    const int minH = std::max(1, rowH_);
    const int maxH = std::max(minH, dp(240));

    auto measureRow = [&](int r) {
        int h = minH;
        for (int c = 0; c < cols; ++c) {
            const std::string_view sv = model_->cellText(r, c);
            const int avail = columnWidth(c) - padX * 2;
            if (sv.empty() || avail <= 0) continue;
            const Size sz = measureTextStandalone(std::string(sv), spec, sc, avail, TextWordWrap);
            const int cellH = std::min(maxH, std::max(minH, sz.h + dp(6)));
            h = std::max(h, cellH);
        }
        return h;
    };

    if (rows <= autoRowHeightLimit_) {
        lazyRows_ = false;
        rowHeights_.clear();
        rowMeasured_.clear();
        lazyWidths_.clear();
        rowTops_.clear();
        rowTops_.reserve(static_cast<std::size_t>(rows) + 1);
        rowTops_.push_back(0);
        for (int r = 0; r < rows; ++r) rowTops_.push_back(rowTops_.back() + measureRow(r));
        return;
    }

    // ---- 大表：懒量 ----
    lazyRows_ = true;

    // 先按"当前前缀和"定出视口是哪几行；这一步必须在 reset 清空前做。
    // 否则拖列宽时 reset 把 rowTops_ 清掉，band 退回从第 0 行开始量，
    // 用户正看着的那一段没量过 → 行高要等滚动一下补量才生效。
    int first = 0;
    int last = std::min(rows - 1, static_cast<int>(bodyHeight() / std::max(1, rowH_)) + 10);
    if (rowTops_.size() == static_cast<std::size_t>(rows) + 1) {
        const int f = rowIndexAt(scrollY());
        const int l = rowIndexAt(scrollY() + headerHeight() + bodyHeight() - 1);
        first = f >= 0 ? f : 0;
        last = l >= 0 ? l : rows - 1;
    } else {
        // 还没有前缀和：按固定行高估个位置（拖列宽时 reset 后就是这种情形，
        // 用 scrollY 估算，别总是量第 0 行）
        first = std::max(0, (scrollY() - headerHeight()) / std::max(1, rowH_) - 2);
        last = std::min(rows - 1, first + static_cast<int>(bodyHeight() / std::max(1, rowH_)) + 12);
    }

    const bool rowsChanged = static_cast<int>(rowHeights_.size()) != rows;
    const bool widthChanged = lazyWidths_ != widths_;
    if (rowsChanged) {
        rowHeights_.assign(static_cast<std::size_t>(rows), minH);
        rowMeasured_.assign(static_cast<std::size_t>(rows), 0);
    } else if (widthChanged) {
        // 列宽变了：旧高度全部作废，但**保留旧值当估算**，别一股脑压回 minH ——
        // 否则拖列宽时表体整体高度突变，视觉上会跳一下。视口这段马上重量覆盖。
        std::fill(rowMeasured_.begin(), rowMeasured_.end(), 0);
    }
    lazyWidths_ = widths_;
    const bool reset = rowsChanged || widthChanged;
    if (reset) rowTops_.clear();

    // 多量几屏：滚动一小段不用立刻重算，行高的"变高"也不会一跳一跳
    first = std::max(0, first - 40);
    last = std::min(rows - 1, last + 80);

    bool changed = reset || rowTops_.size() != static_cast<std::size_t>(rows) + 1;
    for (int r = first; r <= last; ++r) {
        if (!rowMeasured_[static_cast<std::size_t>(r)]) {
            const int h = measureRow(r);
            rowHeights_[static_cast<std::size_t>(r)] = h;
            rowMeasured_[static_cast<std::size_t>(r)] = 1;
            changed = true;
        }
    }
    if (!changed) return;

    rowTops_.resize(static_cast<std::size_t>(rows) + 1);
    rowTops_[0] = 0;
    for (int r = 0; r < rows; ++r)
        rowTops_[static_cast<std::size_t>(r) + 1] =
            rowTops_[static_cast<std::size_t>(r)] + std::max(1, rowHeights_[static_cast<std::size_t>(r)]);
}

void TableView::setColumnAlignment(int col, int flags) {
    if (col < 0) return;
    if (static_cast<int>(columnAlign_.size()) <= col)
        columnAlign_.resize(static_cast<std::size_t>(col) + 1, -1);
    columnAlign_[static_cast<std::size_t>(col)] = flags;
    update();
}

int TableView::columnAlignment(int col) const {
    if (col < 0 || col >= static_cast<int>(columnAlign_.size())) return -1;
    return columnAlign_[static_cast<std::size_t>(col)];
}

void TableView::clearColumnAlignments() {
    if (columnAlign_.empty()) return;
    columnAlign_.clear();
    update();
}

void TableView::setEditable(bool on) {    if (editable_ == on) return;
    editable_ = on;
    if (!editable_) cancelEdit();
}

int TableView::activeColumnForEdit() const {
    if (selectionMode_ == SelectionMode::Range && activeCol_ >= 0) return activeCol_;
    if (anchorCol_ >= 0) return anchorCol_;
    return std::max(0, firstVisibleColumn());
}

bool TableView::beginEdit(int row, int col) {
    if (!editable_ || !model_) return false;
    if (row < 0 || row >= model_->rowCount() || col < 0 || col >= columnCount()) return false;
    // 有格内部件的格子不进入编辑：那格里摆的是勾选框/按钮/徽标，双击应该是"点部件"，
    // 而不是盖一个输入框上去（盖上去之后部件既看不见也点不到）。
    {
        CellLayout lay;
        if (buildCellLayout(row, col, cellRect(row, col), lay)) return false;
    }
    if (isEditing()) {
        if (editRow_ == row && editCol_ == col) return true;
        commitEdit();
    }

    // 先滚到该行，再定位编辑框：顺序反了会按旧滚动量摆错位置
    currentCol_ = col;
    setSelectedRow(row, true);

    if (!editor_) {
        auto* ed = new CellEditor(this);
        ed->onEscape = [this] { cancelEdit(); };
        ed->returnPressed.connect([this] { commitEdit(); });
        ed->setInnerPadding(kCellPadX);   // 左右都缩进，跟单元格文字同一条左边线
        ed->setCornerRadius(0);           // 直角：盖在格子上时圆角会跟网格线打架
        editor_ = ed;
    }
    editor_->setWrap(wrap_);   // 单元格换行，编辑框也得换行，否则两行文字塌成一行
    editRow_ = row;
    editCol_ = col;
    editor_->setText(std::string(model_->cellText(row, col)));
    // 模型可指定编辑框矩形（名称格从图标右侧开始）和左右内边距
    const int innerPad = model_->cellEditInnerPadding(row, col);
    editor_->setInnerPadding(innerPad >= 0 ? innerPad : kCellPadX);
    editor_->setLeftInset(0);
    editor_->setReadOnlySuffix(model_->cellTextReadOnlySuffix(row, col));
    editor_->clearUndoHistory();   // 编辑框复用：别把上一格的撤销栈带进来
    editor_->selectAll();
    editor_->setVisible(true);
    positionEditor();
    if (window()) editor_->setFocus();
    editStarted.emit(row, col);
    update();
    return true;
}

void TableView::positionEditor() {
    if (!editor_ || editRow_ < 0) return;
    // 内容坐标：ScrollView 的 childOffset 会把子控件按滚动量平移，这里不用自己减。
    // 编辑框默认盖住格子；模型可返回自定义矩形（名称格保留图标、从图标右侧开始）。
    const Rect cr = cellRect(editRow_, editCol_);
    editor_->setGeometry(model_ ? model_->cellEditRect(editRow_, editCol_, cr) : cr);
}

void TableView::destroyEditor() {
    if (!editor_) return;
    LineEdit* e = editor_;
    editor_ = nullptr;
    releaseChild(e);   // 先摘所有权再 delete，别让控件树里留个野指针
    delete e;
}

void TableView::commitEdit() {
    if (!isEditing()) {
        destroyEditor();
        return;
    }
    const int row = editRow_;
    const int col = editCol_;
    const std::string text = editor_ ? editor_->text() : std::string();
    const std::string old(model_ ? model_->cellText(row, col) : std::string_view{});
    editRow_ = editCol_ = -1;
    destroyEditor();
    if (model_ && text != old && model_->setCellText(row, col, text)) editCommitted.emit(row, col, text);
    update();
}

void TableView::cancelEdit() {
    if (!isEditing() && !editor_) return;
    editRow_ = editCol_ = -1;
    destroyEditor();
    update();
}

bool TableView::mouseDoubleClickEvent(MouseEvent& e) {
    if (!model_ || e.button() != MouseButton::Left) return false;

    // 表头列边界双击 = 自动适配列宽（Excel / Qt 的既有习惯）。
    // 归在双击里处理而不是按下：按下的第一下已经进了拖列宽，双击的第二下才是"适配"。
    const int hh = headerHeight();
    if (hh > 0 && e.pos().y < hh) {
        // 双击漏斗 = 打开两次的语义不合适，按一次点击处理就返回
        const int funnel = filterIconAt(e.pos().x);
        if (funnel >= 0) {
            filterClicked.emit(funnel);
            e.accept();
            return true;
        }
        const int edge = columnEdgeAt(e.pos().x);
        if (edge < 0) return false;
        cancelHeaderDrag();
        setCursor(CursorShape::Arrow);
        autoFitColumn(edge);
        e.accept();
        return true;
    }

    if (!editable_) return false;
    const int row = rowAtLocal(e.pos().y);
    const int col = columnIndexAt(e.pos().x + scrollX());
    if (row < 0 || col < 0) return false;
    if (!beginEdit(row, col)) return false;
    // 双击是"把光标放在点到的那个字之间"，不是全选 —— 全选只留给 F2 / 回车进来的编辑。
    // 这里把这一次按下转给编辑框，让它自己的 byteAtX 算落点（别在外面重写一份换算）。
    if (editor_) {
        const Rect cr = cellRect(row, col);   // 内容坐标
        MouseEvent ev(MousePress, Point(e.pos().x + scrollX() - cr.x, e.pos().y + scrollY() - cr.y),
                      e.globalPos(), MouseButton::Left, 1, 0, e.modifiers());
        editor_->mousePressEvent(ev);
    }
    e.accept();
    return true;
}

// 编辑态的编辑框是唯一一个"真控件"，命中测试必须能落到它身上。
// ScrollView 默认的 hitTestContent 返回 nullptr（那是给虚拟列表用的），
// 不覆写的话点编辑框会落到 TableView 上：TableView 接管点击 → 编辑框失焦 →
// 光标不闪、选区还停在"全高亮"，看起来就像编辑框坏了。
Widget* TableView::hitTestContent(const Point& contentPos) const {
    if (editor_ && editor_->isVisible() && editor_->geometry().contains(contentPos)) return editor_;
    return nullptr;
}

// 表头固定在视口顶部，编辑框和滚动条只能在表体接收事件。
Widget* TableView::childAt(const Point& localPos) const {
    if (localPos.y >= 0 && localPos.y < headerHeight()) return nullptr;
    return ScrollView::childAt(localPos);
}

bool TableView::keyPressEvent(KeyEvent& e) {
    if (findReplaceEnabled_ && handleFindKey(e)) return true;
    if (e.key() == Key_Escape && headerPressCol_ >= 0) {
        cancelHeaderDrag();
        e.accept();
        return true;
    }
    const int rows = model_ ? model_->rowCount() : 0;
    if (rows <= 0) return ScrollView::keyPressEvent(e);

    // Esc：编辑框把 Esc 漏上来时当作取消（编辑中焦点在编辑框，正常走不到这里）
    if (e.key() == Key_Escape && isEditing()) {
        cancelEdit();
        e.accept();
        return true;
    }
    // F2 / 回车：编辑当前格；框选模式下就是活动格
    if (editable_ && (e.key() == Key_F2 || e.key() == Key_Return)) {
        const int r = activeRow_ >= 0 ? activeRow_ : selected_;
        if (r >= 0 && beginEdit(r, activeColumnForEdit())) {
            e.accept();
            return true;
        }
    }

    // 整行多选：Ctrl+A 全选、空格切换当前行、Shift+方向键扩展、裸方向键"只选这一行"
    if (selectionMode_ == SelectionMode::MultiRow) {
        const int mods = e.modifiers();
        const bool ctrl = (mods & ControlModifier) != 0;
        const bool shift = (mods & ShiftModifier) != 0;
        // 0x41 = VK_A（Key 枚举没收录字母键，键值就是 VK 码）
        if (ctrl && e.key() == 0x41) {
            selectAll();
            e.accept();
            return true;
        }
        if (e.key() == Key_Space) {
            if (selected_ >= 0) toggleRowSelected(selected_);
            e.accept();
            return true;
        }
        const int base = selected_ >= 0 ? selected_ : firstVisibleRow();
        int target = base;
        switch (e.key()) {
        case Key_Up:       target = selected_ < 0 ? base : std::max(0, base - 1); break;
        case Key_Down:     target = selected_ < 0 ? base : std::min(rows - 1, base + 1); break;
        case Key_PageUp:   target = std::max(0, base - visibleRowCount()); break;
        case Key_PageDown: target = std::min(rows - 1, base + visibleRowCount()); break;
        case Key_Home:     target = 0; break;
        case Key_End:      target = rows - 1; break;
        default:           return ScrollView::keyPressEvent(e);
        }
        if (shift && selAnchor_ >= 0) {
            extendRowSelectionTo(target);
            ensureRowVisible(target);
        } else {
            selAnchor_ = target;
            setRowSelection({target}, target, true);
        }
        e.accept();
        return true;
    }

    // 框选模式：方向键移动活动格，按住 Shift 从锚点拉出一片
    if (selectionMode_ == SelectionMode::Range) {
        int r = activeRow_ >= 0 ? activeRow_ : firstVisibleRow();
        int c2 = visualColumnIndex(activeCol_ >= 0 ? activeCol_ : firstVisibleColumn());
        const int cols = columnCount();
        switch (e.key()) {
        case Key_Up:    r -= 1; break;
        case Key_Down:  r += 1; break;
        case Key_Left:  c2 -= 1; break;
        case Key_Right: c2 += 1; break;
        case Key_Home:  r = 0; break;
        case Key_End:   r = rows - 1; break;
        case Key_PageUp:   r -= visibleRowCount(); break;
        case Key_PageDown: r += visibleRowCount(); break;
        default: break;
        }
        const int key = e.key();
        const bool nav = (key == Key_Up || key == Key_Down || key == Key_Left || key == Key_Right ||
                          key == Key_Home || key == Key_End || key == Key_PageUp || key == Key_PageDown);
        if (nav) {
            r = std::clamp(r, 0, rows - 1);
            c2 = logicalColumnIndex(std::clamp(c2, 0, std::max(0, cols - 1)));
            const bool extend = (e.modifiers() & ShiftModifier) != 0;
            if (extend && anchorRow_ >= 0) setRangeFrom(anchorRow_, anchorCol_, r, c2);
            else setRangeFrom(r, c2, r, c2);
            setSelectedRow(r, true);
            e.accept();
            return true;
        }
        if (e.key() != Key_Return && e.key() != Key_Space) return ScrollView::keyPressEvent(e);
        e.accept();
        return true;
    }

    const int base = selected_ >= 0 ? selected_ : firstVisibleRow();
    int target = base;  // 还没有选择时，上下键都先落到视口第一行（与 Qt 一致）
    switch (e.key()) {
    case Key_Up:
        target = selected_ < 0 ? base : std::max(0, base - 1);
        break;
    case Key_Down:
        target = selected_ < 0 ? base : std::min(rows - 1, base + 1);
        break;
    case Key_PageUp:
        target = std::max(0, base - visibleRowCount());
        break;
    case Key_PageDown:
        target = std::min(rows - 1, base + visibleRowCount());
        break;
    case Key_Home:
        target = 0;
        break;
    case Key_End:
        target = rows - 1;
        break;
    default:
        return ScrollView::keyPressEvent(e);  // 其余（滚轮/翻页）交给基类
    }
    setSelectedRow(target, true);
    e.accept();
    return true;
}

} // namespace nui





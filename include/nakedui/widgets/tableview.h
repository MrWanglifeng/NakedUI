// NakedUI - 表格视图（虚拟化：只画视口里的那几行，一格一个控件都不建）
//
// 与 VirtualList 的分工不是"能不能复用"，而是两者对"一行"的定义相反：
//   VirtualList —— 行是控件：造池、绑数据、回收位置，行里有按钮/进度条才好用
//   TableView   —— 行是数据：一帧只问 Model 要可见那几格的文字，画完就扔
// 硬把 TableView 做成"每格一个委托控件"，5 万行 × 6 列就是 30 万个控件，
// 光构造就够卡住；所以这里干脆不建控件，选择/悬停全是几个整数。
//
// 已经定死的三条（见 docs/DEVELOPMENT.md §5.1，不要重新论证）：
//   1. 数据模型独立成层：只认 TableModel，换数据源不改这里一行
//   2. 默认固定行高：行 i 的位置 = i * rowH，可见区间 O(1)
//   3. 单元格不建控件：默认委托直接画，进编辑态才建那一个控件（第 5 步）
#pragma once
#include "nakedui/anim/hover.h"

#include "nakedui/model/table_model.h"
#include "nakedui/core/undo.h"
#include "celleditor.h"
#include "tablequery.h"
#include "scrollview.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace nui {

class CommandRegistry;
class LineEdit;
class FilterPanel;
class PopupWindow;

class TableView : public ScrollView, private EventFilter {
public:
    enum class SelectionMode {
        None,
        SingleRow,   // 整行一条
        Range,       // 框选：一个矩形，按格判断
        // 整行多选（语义对齐 TreeView::Extended）：
        //   Ctrl 点选切换、Shift 连选、Ctrl+A 全选、空白起拖拉一段、方向键移动当前行、
        //   Shift+方向键扩展。selected_ 仍是"当前行"（键盘锚点 / 编辑目标 / 焦点框），
        //   多选集另存一份升序行号表，与虚拟化无关（1M 行也只是几个整数）。
        MultiRow,
    };

    // 选中矩形（闭区间），left/right 为显示列序号。top/left 为 -1 表示没选
    struct CellRange {
        int top = -1;
        int left = -1;
        int bottom = -1;
        int right = -1;
        bool valid() const { return top >= 0 && left >= 0 && bottom >= top && right >= left; }
    };

    struct CellPosition {
        int row = -1, column = -1;
        bool valid() const { return row >= 0 && column >= 0; }
        bool operator==(const CellPosition&) const = default;
    };
    struct CellFormat {
        std::optional<Color> background, foreground;
    };
    using ConditionalFormat = std::function<CellFormat(int, int, std::string_view)>;
    // 只在绘制可见主格时调用。回调不得改动视图或模型。
    void setConditionalFormat(ConditionalFormat format);

    // 合并是视图状态，不清空被覆盖的值。CellRange 使用显示列，其余接口使用模型列。
    enum class MergeError { None, InvalidRange, Overlap, FrozenBoundary, SplitColumns, SplitRows,
                            ActiveEditor, NoStableRecords, SourceChanged };
    bool mergeCells(CellRange range);
    bool unmergeCell(int row, int col);
    void clearMerges();
    int mergeCount() const { return static_cast<int>(merges_.size()); }
    CellRange mergedRange(int row, int col) const;
    CellPosition masterCell(int row, int col) const;
    CellPosition cellAt(Point local) const;
    std::string_view cellText(int row, int col) const;
    MergeError lastMergeError() const { return mergeError_; }
    Signal<MergeError> mergeRejected;

    explicit TableView(Widget* parent = nullptr);
    ~TableView() override;

    // 不持有模型，只观察它的 changed / cellChanged。传 nullptr 断开旧模型
    void setModel(TableModel* m);
    TableModel* model() const { return model_; }

    // ---- 度量 ----
    // 逻辑像素进、设备像素出：dp 换算与 Widget::dp 同一口径，
    // 换显示器（DPI 变了）时 notifyStyleChanged 会重算，不是每帧算
    void setRowHeight(int logicalPx);
    int rowHeight() const { return rowH_; }        // 设备像素

    void setColumnWidths(std::vector<int> logicalWidths);
    void setColumnWidth(int col, int logicalPx);
    int columnWidth(int col) const;                // 设备像素
    int totalColumnWidth() const;
    int columnCount() const;                       // 来自 Model

    // ---- 行底与网格（对齐 QTableView 的同名 API / TreeView 的同一套视觉）----
    // 斑马行：奇数行铺一层比 surface 略亮的底（与 TreeView 完全同一算式）。
    // 网格线：1px，颜色取 theme.border，只画到表格实际宽度为止。
    void setAlternatingRowColors(bool on);
    bool alternatingRowColors() const { return alternatingRows_; }
    void setGridLines(bool horizontal, bool vertical);
    bool gridLinesHorizontal() const { return horizontalGrid_; }
    bool gridLinesVertical() const { return verticalGrid_; }

    // ---- 列宽模式（对齐 QHeaderView::ResizeMode）----
    //   Interactive       用户可拖列边界，尺寸持久（默认，Qt 默认也是它）
    //   Fixed             用户不能拖，只有代码能改
    //   Stretch           自动吃掉剩余空间；用户和代码都改不了（Qt 语义）
    //   ResizeToContents  按内容算最优宽度，受 resizeContentsPrecision 限制
    enum class ResizeMode : std::uint8_t { Interactive, Fixed, Stretch, ResizeToContents };

    void setResizeMode(ResizeMode m);                    // 改"默认模式"（对没单独设过的列生效）
    ResizeMode defaultResizeMode() const { return defaultMode_; }
    void setColumnResizeMode(int col, ResizeMode m);
    ResizeMode columnResizeMode(int col) const;

    // 末列铺满（QHeaderView::stretchLastSection，默认 false）：
    // 打开后末列连同它自己的模式一起被覆盖，永远吃满右边剩下的空间
    void setStretchLastSection(bool on);
    bool stretchLastSection() const { return stretchLast_; }

    // 段宽上下限（Qt 口径）。max 传 -1 = 不设上限；Stretch 段不吃上限（和 Qt 一致）
    void setMinimumSectionSize(int logicalPx);
    int minimumSectionSize() const { return minColumnLogical_; }
    void setMaximumSectionSize(int logicalPx);
    int maximumSectionSize() const { return maxColumnLogical_; }

    // ResizeToContents / 双击适配 量多少行：-1 = 全部，0 = 只看可见区，n = 前 n 行（默认 200）
    void setResizeContentsPrecision(int n);
    int resizeContentsPrecision() const { return resizePrecision_; }

    // 按模式把列宽整体重算一遍（视口宽变、模式变、内容变都可以调；幂等）
    void resizeSections();

    // ---- 兼容层：v1.32 的三档"横向占满"映射到上面的 Qt 模式 ----
    //   None         全部 Interactive，不铺末列
    //   LastColumn   全部 Interactive + stretchLastSection
    //   Proportional 全部 Stretch（等分剩余空间 = Qt 的 Stretch 语义）
    enum class ColumnStretch : std::uint8_t { None, LastColumn, Proportional };
    void setColumnStretch(ColumnStretch mode);
    ColumnStretch columnStretch() const;

    // 兼容旧接口：true = 末列铺满，false = 不铺满
    void setStretchLastColumn(bool on);
    bool stretchLastColumn() const { return stretchLast_; }

    // 这一列"按内容该多宽"（设备像素）：表头 + 可见那 200 行量一遍，有上下限。
    // 表头列边界双击走的就是它；也留给调用方做"全部列自动适配"。
    int autoFitWidth(int col) const;
    void autoFitColumn(int col);

    // ---- 表头 ----
    // 默认跟随数据：Model 有任何一列表头文字就显示。显式调过 setHeaderVisible 之后不再自动判断
    void setHeaderVisible(bool on);
    bool headerVisible() const { return headerVisible_; }
    void setHeaderHeight(int logicalPx);
    int headerHeight() const;                      // 生效高度（设备像素，隐藏时为 0）

    // 拖动标题调整显示顺序，默认关闭。关闭保留当前顺序，换模型或列数变化时重置。
    // 除 CellRange / rangeChanged 的矩形边界外，列参数、命中和信号仍用模型列号。
    void setColumnsMovable(bool on);
    bool columnsMovable() const { return columnsMovable_; }
    int logicalColumnIndex(int visualIndex) const;   // 显示序号 -> 模型列号，越界返回 -1
    int visualColumnIndex(int col) const;            // 模型列号 -> 显示序号，越界返回 -1
    // 显示序号只计可见列。列号始终指模型列。
    int visibleColumnCount() const { return static_cast<int>(columnOrder_.size()); }
    void setColumnHidden(int col, bool hidden);
    bool isColumnHidden(int col) const;
    void setHeaderMenuEnabled(bool on) { headerMenuEnabled_ = on; }
    bool headerMenuEnabled() const { return headerMenuEnabled_; }
    void setContextCommands(CommandRegistry* registry, std::vector<int> commandIds);
    void showAllColumns();
    void resetColumnLayout();
    void setFrozenColumnCount(int count);
    int frozenColumnCount() const { return frozenColumns_; }
    int frozenWidth() const;
    std::string saveState() const;
    bool restoreState(const std::string& state);
    // 调整显示顺序，不受用户拖动开关限制。
    bool moveColumn(int fromVisual, int toVisual);

    // ---- 外观（L5）----
    void setStyle(const TableViewStyle& s);
    void clearStyle();
    bool hasStyle() const { return hasStyle_; }

    // 族级公共段（ItemViewStyle）：本控件设的优先，否则用窗口级（Window::itemViewStyle）作备用；
    // 两者都没设时完全不叠加，使用上面的 resolve 默认值。
    void setItemViewStyle(const ItemViewStyle& s) { itemView_ = s; hasItemView_ = true; update(); }
    void clearItemViewStyle() { hasItemView_ = false; update(); }
    bool hasItemViewStyle() const { return hasItemView_; }
    const ItemViewStyle& itemViewStyle() const;
    const TableViewStyle& style() const;

    // 排序指示只负责画一个三角。
    // 点表头默认会"点一下排序"：Model 实现了 SortableTableModel 就由 View 切换方向并调用它；
    // 没实现就只发 headerClicked，顺序由调用方自己换。
    void setSortIndicator(int col, bool ascending);
    void clearSortIndicator();
    int sortColumn() const { return sortCol_; }
    bool sortAscending() const { return sortAsc_; }

    // 点表头是否自动排序（默认开）。关掉后行为回到"只发 headerClicked"。
    void setClickSortEnabled(bool on);
    bool clickSortEnabled() const { return clickSort_; }
    void setMultiSortEnabled(bool on) { multiSort_ = on; }
    bool multiSortEnabled() const { return multiSort_; }
    const std::vector<TableSortKey>& sortKeys() const { return sortKeys_; }
    bool sortByColumns(std::vector<TableSortKey> keys);
    // 自定义比较器（可空 = SmartComparator：能当数字按数值，否则按文本）。
    // 只在 Model 实现 SortableTableModel 时生效，View 把它原样传给 Model。
    void setSortComparator(std::shared_ptr<const CellComparator> cmp);

    // ---- 表头筛选按钮（漏斗）----
    // 打开后每列表头右端画一个漏斗，点击发 filterClicked，由调用方弹面板/接 Model。
    // 默认关闭：关着的时候表头与老版本逐像素一致，不会把回归测试搞红。
    void setFilterEnabled(bool on);
    bool filterEnabled() const { return filterEnabled_; }
    // 打开筛选面板时，候选值是否随"其它列的筛选"联动缩小（PipeUI 的级联语义）。
    // 默认开。关掉 = 永远列这一列的全量值（值索引常驻，零扫描、最快）。
    void setFilterCascadeEnabled(bool on) { filterCascade_ = on; }
    bool filterCascadeEnabled() const { return filterCascade_; }
    // 这一列当前是否有筛选生效（决定漏斗是灰的还是强调色）。由调用方同步。
    void setColumnFiltered(int col, bool on);
    bool columnFiltered(int col) const;

    // 点漏斗弹出的值集合面板。
    // Model 实现了 FilterValueProvider 就直接用（TableView 自己弹 FilterPanel）；
    // 没实现就只发 filterClicked，由调用方自己处理。
    // anchor 是表头那一格的窗口坐标矩形，面板贴在它下沿、下方放不下就翻到上方。
    void openFilterPanel(int col);
    void closeFilterPanel();
    bool filterPanelOpen() const { return filterPanel_ != nullptr; }

    // ---- 选择 ----
    void setSelectionMode(SelectionMode m);
    SelectionMode selectionMode() const { return selectionMode_; }
    void selectRow(int row);                       // 不滚；row < 0 清空
    int selectedRow() const { return selected_; }
    void selectRange(const CellRange& r);          // Range 模式用
    CellRange selection() const;
    bool isCellSelected(int row, int col) const;   // 委托据此画自己那格

    // ---- 整行多选（SelectionMode::MultiRow）----
    // 多选集是"整行"的集合，没有格概念（对齐资源管理器的文件列表）。
    // 一次操作只发一次 selectionChanged；rowSelected 只在当前行真的变了时发。
    void selectRows(const std::vector<int>& rows);       // 整份替换（越界项丢弃，当前行取最后一个）
    std::vector<int> selectedRows() const { return selRows_; }   // 升序、去重
    int selectedRowCount() const { return static_cast<int>(selRows_.size()); }
    bool isRowSelected(int row) const;                   // 其余模式等价 row == selectedRow()
    void selectAll();                                    // MultiRow 全选；其余模式选第一行
    void clearSelection();                               // 清空（当前行也置 -1）

    // ---- 自动换行 ----
    // 开了之后一格里按列宽折行；auto_row_height 打开时行高按内容实时算
    // （列宽变化、换模型都会重算），关掉时行高固定，超出部分裁掉。
    void setCellWrap(bool on);
    bool cellWrap() const { return wrap_; }

    // 自动行高：按每格折行后的最大行数算这一行的高度。
    // 行数超过 maxAutoRows（默认 5000）时自动退化成固定行高，避免上百万行算不动。
    void setAutoRowHeight(bool on);
    bool autoRowHeight() const { return autoRowHeight_; }
    void setAutoRowHeightLimit(int rows);
    int autoRowHeightLimit() const { return autoRowHeightLimit_; }
    int rowHeightAt(int row) const;          // 设备像素

    // 列宽下限（逻辑像素）：setColumnWidth / 拖列宽 / 自动适配都不会低于它
    void setMinimumColumnWidth(int logicalPx);
    int minimumColumnWidth() const { return minColumnLogical_; }

    // ---- 列级对齐覆盖 ----
    // flags 取 AlignLeft / AlignHCenter / AlignRight / TextJustify 加 AlignVCenter。
    // 设过之后这一列优先用它，Model::cellAlign 只作为没设时的默认值；
    // 传 -1 取消覆盖，回到 Model 的说法。表头文字始终左对齐，不受这里影响。
    void setColumnAlignment(int col, int flags);
    int columnAlignment(int col) const;      // 没设过返回 -1
    void clearColumnAlignments();

    // ---- 单元格编辑（第 5 步）----
    // 编辑态才建 1 个 LineEdit，顶在那一格上；退出编辑就删掉，常驻子控件回到 0。
    // 进入：双击 / F2 / beginEdit()。提交：Enter、点到别处、开始编辑另一格。取消：Esc。
    void setEditable(bool on);
    bool isEditable() const { return editable_; }
    // 默认关闭。只有提供稳定且唯一的 recordId 和 columnId 的模型可回放。
    void setUndoEnabled(bool on);
    bool undoEnabled() const { return undoEnabled_; }
    UndoStack& undoStack() { return history_; }
    UndoResult undo();
    UndoResult redo();
    enum class PasteError { None, Disabled, NoTarget, ClipboardUnavailable, InvalidText, SourceChanged, MergeConflict };
    struct PasteResult {
        int written = 0;   // 实际改变的单元格
        int skipped = 0;   // 未改变、只读、超出目标区域
        int failed = 0;    // 模型拒绝或无法可靠定位
        PasteError error = PasteError::None;
        bool ok() const { return error == PasteError::None && failed == 0; }
    };
    void setClipboardEnabled(bool on) { clipboardEnabled_ = on; }
    bool clipboardEnabled() const { return clipboardEnabled_; }
    std::string selectionText() const;
    bool copySelection() const;
    PasteResult pasteText(const std::string& text);
    PasteResult pasteFromClipboard();
    Signal<PasteResult> pasteFinished;
    using EditorProvider = std::function<CellEditorFactory(int row, int col)>;
    void setColumnEditor(int col, CellEditorFactory factory);
    void setCellEditorProvider(EditorProvider provider) { editorProvider_ = std::move(provider); }
    Widget* activeEditor() const { return editor_; }
    const std::string& editError() const { return editError_; }
    bool tryCommitEdit();
    bool beginEdit(int row, int col);
    void commitEdit();
    void cancelEdit();
    bool isEditing() const { return editRow_ >= 0; }
    int editRow() const { return editRow_; }
    int editColumn() const { return editCol_; }

    // ---- 查找 / 替换 ----
    // 默认关闭用户入口（Ctrl+F / F3 及非模态窗口）。下方的程序化查找、替换接口独立可用。
    void setFindReplaceEnabled(bool on);
    bool findReplaceEnabled() const { return findReplaceEnabled_; }
    void openFindReplace();
    void closeFindReplace();
    bool findReplaceOpen() const;
    Window* findReplaceWindow() const { return findWindow_.get(); }

    // 行号一律是 View 看到的行号（套了筛选代理就是筛完之后的号）。
    struct FindSpec {
        std::string text;
        int column = -1;         // -1 = 所有列
        bool matchCase = false;
        bool wholeWord = false;
        bool backwards = false;
        bool wholeCell = false;  // 窗口的“全字匹配”：内容必须整格相等
    };
    int findNext(const FindSpec& spec, int fromRow);
    // 异步入口在 UI 线程调用。同一视图只接受最新请求，取消和过期请求不发 queryFinished。
    // 无法提供安全快照或参数无效时返回空句柄，保留同步 API。
    TableQuery findNextAsync(const FindSpec& spec, int fromRow);
    TableQuery applyFilterAsync(TableFilter filter);
    void cancelQuery();
    bool queryPending() const { return static_cast<bool>(query_); }
    void setAsyncQueriesEnabled(bool enabled); // 开启后查找窗口和筛选弹层优先使用快照
    bool asyncQueriesEnabled() const { return asyncQueries_; }
    Signal<const TableQueryResult&> queryFinished;   // 命中行号（会自动滚动并选中该格），-1 = 没找到
    bool replaceAt(int row, int col, const std::string& find, const std::string& with, bool matchCase);
    // 返回替换了几格；limit > 0 时替换到上限就停（1000 万行的表别让它跑到底）
    int replaceAll(const std::string& find, const std::string& with, bool matchCase, int column = -1,
                   int limit = 0);

    // ---- 几何：全部是内容坐标（y 从内容顶部算，不含滚动量）----
    Rect rowRect(int row) const;
    Rect cellRect(int row, int col) const;
    int rowIndexAt(int contentY) const;            // 越界返回 -1
    int columnIndexAt(int contentX) const;         // 越界返回 -1
    int firstVisibleRow() const;                   // 含只露半截的第一行
    int lastVisibleRow() const;                    // 含只露半截的最后一行
    int firstVisibleColumn() const;
    int lastVisibleColumn() const;                 // 含只露半截的最后一列

    Size contentSize() const override;

    // ---- 诊断：验收"常驻控件 0"就是看这些 ----
    int paintedRows() const { return paintedRows_; }        // 上一帧真画了几行
    int paintedCells() const { return paintedCells_; }      // 上一帧真画了几格（虚拟化的护栏）
    int layoutNodes() const { return layoutNodes_; }        // 上一帧建了几个部件节点（同上）
    int liveChildren() const;                               // 常驻子控件数，恒 0
    int modelResets() const { return resets_; }             // 收到几次整表失效
    int repaintedCells() const { return repaintedCells_; }  // 收到几次单格失效
    int repaintedRanges() const { return repaintedRanges_; }  // 收到几次区间失效（一条信号一次）

    Signal<int> rowSelected;      // 选择落到某一行（键盘/点击都发）
    Signal<int> rowClicked;       // 左键按下与松开在同一行
    Signal<> selectionChanged;    // 多选集变了（拖选整段只发一次）
    Signal<int> headerClicked;    // 点表头某一列（排序请 Model 自己换顺序后发 changed）
    Signal<int, SortOrder> sortChanged;   // 点表头完成了一次排序（列号 / 新方向）
    Signal<int, int> columnResized;   // (列号, 新宽度/设备像素)，拖完松手才发
    Signal<int, int, int> columnMoved;   // (模型列号, 原显示序号, 新显示序号)
    Signal<int, int, int, int> rangeChanged;   // (top, left, bottom, right)
    Signal<int, int> editStarted;
    Signal<int, int, const std::string&> editRejected;    // (行, 列)
    Signal<int, int, const std::string&> editCommitted;   // (行, 列, 新文本)
    Signal<int> filterClicked;       // 点了某列表头的漏斗（列号）
    // 格内部件被点中（行, 列, 部件 id）。Model 的 cellPartActivated 返回 true 时不发。
    Signal<int, int, std::uint16_t> cellPartClicked;

protected:
    void paintContent(Canvas& c, const Rect& view) override;
    int scrollBarTopInset() const override;
    void onScrollChanged() override;
    void onViewportResized() override;
    int wheelStep() const override;
    int lineStep() const override;
    void notifyStyleChanged() override;
    void resizeEvent(const Size& oldSize) override;

    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    bool mouseDoubleClickEvent(MouseEvent& e) override;
    bool focusGlow(FocusGlowSpec& out) const override;
    int shadowExtent() const override { return dp(10); }
    // 编辑态的 LineEdit 是 ScrollView 里唯一的真子控件，命中要能落到它身上
    Widget* hitTestContent(const Point& contentPos) const override;
    // 固定表头独占命中，滚到表头下方的编辑框不能截走拖动
    Widget* childAt(const Point& localPos) const override;
    void leaveEvent() override;
    void mouseCaptureLostEvent() override;
    // 与实际定时器共用的单步操作，允许宿主用确定时钟验证拖动。
    void advanceRangeScroll();
    bool keyPressEvent(KeyEvent& e) override;

private:
    void syncMetrics();
    void syncHeaderAuto();
    void updateScrollBars();
    int bodyHeight() const;             // 视口减表头，至少 1
    int rowTop(int row) const;          // 内容 y：表头高度 + row*rowH
    void paintRow(Canvas& c, int row, const Rect& rowRect, int firstCol, int lastCol);
    void paintDataCell(Canvas& c, int row, int col, const Rect& cell, const CellState& state,
                       const TableViewStyle& style);
    void paintMergedCells(Canvas& c, const Rect& clip, int firstCol, int lastCol);
    void paintHeader(Canvas& c, const Rect& headerRect, int firstCol, int lastCol);
    void setSelectedRow(int row, bool ensureScroll);
    // 多选集统一入口：排好序、去重、夹边界，脏整表（虚拟化只重画可见行）后发信号
    void setRowSelection(std::vector<int> rows, int current, bool ensureScroll);
    void toggleRowSelected(int row);
    void extendRowSelectionTo(int row);     // 从 selAnchor_ 拉/收到 row（替换，不累加）
    void ensureRowVisible(int row);
    void updateRow(int row);
    void setRangeFrom(int anchorRow, int anchorCol, int activeRow, int activeCol);
    void onModelChanged();
    void onModelCellChanged(int row, int col);
    // 区间变化：只脏"可见窗口 ∩ 区间"，一整段（例如一页缩略图）一次算完
    void onModelDataChanged(int firstRow, int lastRow, int firstCol, int lastCol);
    int visibleRowCount() const;
    // 表头里命中列边界则返回列号（用于拖列宽），否则 -1
    int columnEdgeAt(int localX) const;
    int visualIndexAt(int contentX) const;
    int lastVisibleVisualIndex() const;
    int columnX(int col) const;
    void cancelHeaderDrag();
    void updateHeaderDrag(int localX);
    void openColumnMenu(Point local);
    void applyColumnLayout();
    int columnOffset(int visual) const;
    int firstScrollableColumn() const;
    Rect columnClip(int col) const;
    void ensureColumnVisible(int col);
    void clickHeader(int col, int modifiers);
    void applyDeviceWidth(int col, int deviceWidth);
    int rowAtLocal(int localY) const;          // 局部 y -> 行号（含表头偏移），越界 -1
    int rowAtLocalClamped(int localY) const;   // 拖框选时越界就夹到首/末可见行

    void positionEditor();       // 编辑框贴在格子上（内容坐标，滚动由 childOffset 负责）
    void destroyEditor();
    int activeColumnForEdit() const;

    class FindWindow;
    bool handleFindKey(KeyEvent& e);
    int findFrom(const FindSpec& spec, int row, int visual);
    void showFindHit(int row, int col);
    TableQuery findFromAsync(const FindSpec& spec, int row, int visual);
    struct QueryWork;
    TableQuery startQuery(std::shared_ptr<QueryWork> work);
    void finishQuery(QueryWork& work);
    bool filterColumnAsync(int column, const std::vector<std::string>& values, bool none);
    TableQuery query_;
    std::uint64_t querySequence_ = 0;
    Connection queryWindowClosing_;
    bool asyncQueries_ = false;
    int replaceMatches(const FindSpec& spec, const std::string& with, int row, int limit);
    bool findReplaceEnabled_ = false;
    std::unique_ptr<Window> findWindow_;
    int currentCol_ = -1;   // 整行选择模式也保留点击的模型列，供查找窗口定位

    // ---- 表头右端的两枚图标（漏斗 + 排序箭头）：位置定死，永不因列窄而隐藏 ----
    Rect funnelRect(const Rect& headerCell) const;    // 单元格坐标
    Rect sortRect(const Rect& headerCell, int col) const;
    int filterIconAt(int localX) const;               // 命中的列号，-1 = 没点到漏斗
    bool funnelActive(int col) const;                 // 漏斗是否画成"已筛选"色

    // ---- 单元格部件 ----
    bool buildCellLayout(int row, int col, const Rect& cell, CellLayout& out) const;
    int hitCellNode(const CellLayout& lay, const Point& inCell) const;
    void paintCellLayout(Canvas& c, const CellLayout& lay, const Rect& cell, int row, int col);
    void paintCellNode(Canvas& c, const CellLayout& lay, int index, const Rect& cell, int row, int col);
    void clearPartHover();
    void updateHeaderBand();   // 只脏表头那一条（漏斗悬停用）
    void setHeaderHoverCol(int col);

    // 列宽：按模式重算 widths_（Qt 的 resizeSections）。storedWidth 是"这一列存着的宽度"
    int storedWidth(int col) const;
    bool columnUserResizable(int col) const;   // Interactive 且不被末列铺满覆盖
    void recomputeRowHeights();

    struct Merge {
        CellRange range;
        std::vector<int> columns;
        std::vector<std::string> columnIds;
        std::vector<std::uint64_t> records;
    };
    ConditionalFormat format_;
    std::vector<Merge> merges_;
    std::vector<Connection> mergeChecks_;
    Guard mergeSource_;
    MergeError mergeError_ = MergeError::None;
    const Merge* mergeAt(int row, int col) const;
    std::vector<CellRange> visibleMerges() const;
    CellRange expandRange(CellRange range) const;
    bool rejectMerge(MergeError error);
    bool acceptColumnLayout(const std::vector<int>& order, const std::vector<bool>& hidden, int frozen);
    bool acceptRowOrder(const TableModel::RowLocator& locate);
    bool acceptFilterEdit(std::uint64_t id, int col, std::string_view text);
    void watchMerges();
    void refreshMerges(bool rowsChanged = true);

    friend class TableOperation;
    void syncHistorySource();
    Guard historySource_;
    Connection modelClosing_;
    UndoStack history_;
    bool undoEnabled_ = false;
    TableModel* model_ = nullptr;
    bool eventFilter(Widget& target, Event& event) override;
    void bindEditor(Widget* editor);
    bool ownsEditorFocus(const Widget* child) const;
    Widget* editor_ = nullptr;
    Connection editorFocus_;
    CellEditorFactory factory_;
    std::unordered_map<int, CellEditorFactory> columnEditors_;
    EditorProvider editorProvider_;
    std::string editError_;
    std::string editOriginal_;   // 只在编辑态存在
    FilterPanel* filterPanel_ = nullptr;   // 只在面板打开时存在（窗口浮层，不占子控件位）
    PopupWindow* filterPanelHost_ = nullptr;  // 顶层弹窗形态下的宿主窗口
    int editRow_ = -1;
    int editCol_ = -1;
    bool editable_ = false;
    bool clipboardEnabled_ = false;
    bool handleClipboardKey(KeyEvent& e);
    PasteResult pasteParsed(const std::string& text);
    std::uint64_t modelRevision_ = 0;
    bool wrap_ = false;
    std::vector<int> columnAlign_;   // 列级对齐覆盖，-1/缺省 = 用 Model 的 cellAlign

    // 逻辑值是源，设备像素只是缓存：DPI 一变重算，不用把调用方设的宽度挨个回溯
    int rowHeightLogical_ = 26;
    int defaultColumnLogical_ = 120;
    int minColumnLogical_ = 24;   // 列宽下限（逻辑像素）
    std::vector<float> columnLogical_;   // 拖动 1 个设备像素可能不足 1 个逻辑像素
    std::vector<int> widths_;   // 设备像素，长度 = columnCount
    std::vector<int> fullOrder_;     // 包括隐藏列。重新显示时保留原来的位置。
    std::vector<bool> hidden_;
    std::vector<int> columnOrder_;   // 仅含可见列，供绘制、命中和选区共用。
    int frozenColumns_ = 0;
    bool headerMenuEnabled_ = false;
    CommandRegistry* contextCommands_ = nullptr;
    Guard contextCommandsLife_;
    std::vector<int> contextIds_;
    std::vector<int> visualIndices_;   // 模型列号 -> 显示序号
    std::vector<int> columnEdges_;     // 按显示顺序累加的右边界（内容坐标）
    int rowH_ = 26;             // 设备像素

    // 自动行高：rowTops_ 是前缀和（长度 = 行数 + 1，设备像素），空 = 走固定行高。
    // 行数 > autoRowHeightLimit_ 时走懒量：只量视口附近这一段，其余先按固定行高，
    // 滚到哪儿量到哪儿。1M 行全量量文字要几十秒，拖列宽时更不可能每帧全算。
    bool autoRowHeight_ = false;
    int autoRowHeightLimit_ = 5000;
    std::vector<int> rowTops_;
    bool lazyRows_ = false;              // 懒量模式：rowTops_ 由 rowHeights_ 累加而来
    bool recomputingRows_ = false;       // 防重入：滚动回调里补量时别再触发一轮
    std::vector<int> rowHeights_;        // 懒量模式：逐行高度（设备像素）
    std::vector<char> rowMeasured_;      // 懒量模式：该行在当前列宽下量过
    std::vector<int> lazyWidths_;        // 懒量模式：这批高度对应的列宽，变了整体作废

    bool headerVisible_ = false;
    bool headerExplicit_ = false;      // 调用方明确设过，就不再按 Model 自动判断
    int headerHeightLogical_ = 30;
    int headerH_ = 30;                 // 设备像素（配置值）

    int sortCol_ = -1;
    bool sortAsc_ = true;
    bool clickSort_ = true;                              // 点表头自动排序
    std::shared_ptr<const CellComparator> sortCmp_;      // 空 = SmartComparator
    bool applyHeaderSort(int col, bool append);
    int sortPriority(int col) const;
    bool multiSort_ = false;
    std::vector<TableSortKey> sortKeys_;                       // 点表头时切换方向并交给 Model

    SelectionMode selectionMode_ = SelectionMode::SingleRow;
    bool alternatingRows_ = false;
    TableViewStyle style_;
    mutable TableViewStyle cached_;
    bool hasStyle_ = false;
    ItemViewStyle itemView_;
    bool hasItemView_ = false;
    // 网格默认开（对齐 QTableView 的 showGrid 默认值，也保持本控件原有观感：
    // 之前是无条件画的，加开关时默认值不能把线去掉）
    bool horizontalGrid_ = true;
    bool verticalGrid_ = true;
    int selected_ = -1;
    int hover_ = -1;
    detail::ItemHover<std::pair<int, int>> cellHover_;
    int hoverCol_ = -1;      // 悬停高亮只落在这一格（不再整行铺色）
    int headerHoverCol_ = -1;  // 表头漏斗的悬停列：只给那枚图标垫一层底
    int lastHeaderHoverCol_ = -1;
    float headerHover01_ = 0.f;
    int pressed_ = -1;

    // 框选：锚点（按下那格）与活动角（拖到那格），矩形由两者规范化得到
    int anchorRow_ = -1, anchorCol_ = -1;
    int activeRow_ = -1, activeCol_ = -1;
    bool rangeDragging_ = false;
    Point dragPoint_;
    int dragTimer_ = 0;
    void cancelRangeDrag();
    void updateRangeDrag();
    Point dragVelocity() const;
    void scheduleRangeScroll();

    // 整行多选：升序行号表 + Shift 连选/拖选的锚点 + "按住左键拖一段"标志。
    // 只存整数，和一张表有几百万行无关。
    std::vector<int> selRows_;
    int selAnchor_ = -1;
    bool rowDragging_ = false;
    bool rowDragMoved_ = false;   // 这次按下有没有真拖出一段（决定松手算不算 rowClicked）

    // 拖列宽（Qt 语义）：只改被拖的那一列，右边的列跟着平移，总宽会变（超了出横条）
    int resizeCol_ = -1;
    int resizeStartW_ = 0;
    int headerStartX_ = 0;         // 局部坐标，缩窄时滚动范围可能跟着变
    bool columnsMovable_ = false;
    int headerPressCol_ = -1;      // 标题按下，尚未确定是点击还是拖动
    int moveTarget_ = -1;          // 达到拖动阈值后记录目标显示序号

    int paintedRows_ = 0;
    int paintedCells_ = 0;
    int layoutNodes_ = 0;
    int resets_ = 0;
    int repaintedCells_ = 0;
    int repaintedRanges_ = 0;

    bool filterEnabled_ = false;
    bool filterCascade_ = true;
    std::vector<bool> columnFiltered_;   // 每列漏斗是否为"已筛选"态

    // 列宽模式（QHeaderView 口径）：每列一份，缺省用 defaultMode_
    ResizeMode defaultMode_ = ResizeMode::Interactive;
    std::vector<std::uint8_t> colModes_;
    bool stretchLast_ = false;        // 末列铺满（覆盖末列自己的模式）
    int maxColumnLogical_ = -1;       // 段宽上限（逻辑像素），-1 = 不设
    int resizePrecision_ = 200;       // ResizeToContents 量多少行

    // 部件悬停/按下：只记一格一节点的 id（不是每格一份状态，虚拟化不破）
    int hoverPartRow_ = -1;
    int hoverPartCol_ = -1;
    int hoverPartId_ = 0;
    int pressPartRow_ = -1;
    int pressPartCol_ = -1;
    int pressPartId_ = 0;
    // 移出/松开后保留最后一个部件坐标，让 hover/按下的淡出动画还有对象可画。
    int lastHoverPartRow_ = -1;
    int lastHoverPartCol_ = -1;
    int lastHoverPartId_ = 0;
    int lastPressPartRow_ = -1;
    int lastPressPartCol_ = -1;
    int lastPressPartId_ = 0;
    float hoverPart01_ = 0.f;
    float pressPart01_ = 0.f;
    std::unordered_map<std::uint64_t, float> checkAnim01_;   // 勾选淡入淡出（按 行/列/节点 id）

    int changedConn_ = 0;
    int cellConn_ = 0;
    int dataConn_ = 0;
    int rowsInsertedConn_ = 0;
    int rowsRemovedConn_ = 0;
};

} // namespace nui

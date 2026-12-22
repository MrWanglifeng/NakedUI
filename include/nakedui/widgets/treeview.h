// NakedUI - 树视图。模型负责结构、单元格内容与勾选，展开和选择归视图。
// 第 0 列绘制树结构，宽度为 0 的列分配剩余空间。
// 默认固定行高，按除法定位；启用可变行高后用前缀和与二分。
// 单元格默认自绘，编辑器和可见区内的真控件共用坐标、裁剪和命中宿主。
#pragma once

#include "nakedui/data/json.h"
#include "nakedui/core/undo.h"
#include "nakedui/model/tree_proxy_model.h"
#include "nakedui/model/vector_tree_model.h"
#include "scrollview.h"
#include "nakedui/anim/hover.h"

#include <chrono>
#include <map>
#include <memory>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace nui {

class LineEdit;

class TreeView : public ScrollView {
public:
    enum class CheckMode { None, Checkbox, TriState };
    enum class CheckState { Unchecked, Checked, Partial };
    enum class SelectionMode { Single, Multi, Extended };
    using CellDecorator = std::function<void(Canvas&, const Rect&, int id)>;
    using CellWidgetFactory = std::function<Widget*(int id, int col)>;
    // 返回 true 表示实例可复用，并已重绑到新数据。
    using CellWidgetBinder = std::function<bool(Widget&, int id, int col)>;
    using RowHeightProvider = std::function<int(int id)>;   // 逻辑像素，<= 0 用默认高度
    using DropValidator = std::function<bool(int id, int parentId, int index)>;

    explicit TreeView(Widget* parent = nullptr);
    ~TreeView() override;

    // 传 nullptr 回到内置模型。外部模型仍由调用方所有。
    void setModel(TreeModel* model);
    TreeModel* model() const { return ordered_.sourceModel(); }
    const TreeModel& viewModel() const { return ordered_; }
    int modelRevision() const { return modelRevision_; }
    void setAccessibleName(std::string name) { accessibleName_ = std::move(name); }
    const std::string& accessibleName() const { return accessibleName_; }
    Signal<> structureChanged;
    VectorTreeModel* defaultModel() const { return owned_.get(); }
    bool usingDefaultModel() const { return model() == owned_.get(); }

    int addNode(int parentId, const std::string& text);
    int insertNode(int parentId, int index, const std::string& text);
    bool removeNode(int id);
    void clear();
    int nodeCount() const;
    bool contains(int id) const;
    int parentOf(int id) const;
    int childCount(int id) const;
    int childIdAt(int id, int index) const;
    int depthOf(int id) const;

    void setText(int id, const std::string& text, int col = 0);
    std::string text(int id, int col = 0) const;
    void setIcon(int id, IconId icon);
    IconId icon(int id) const;
    void setData(int id, const std::string& data);
    std::string data(int id) const;
    void setDim(int id, bool dim);
    bool isDim(int id) const;

    void setColumnWidth(int col, int logicalPx);
    int columnWidth(int col) const;                          // 设备像素，0 表示弹性列
    int columnCount() const;
    void resizeColumnToContents(int col);
    void setColumnResizeEnabled(bool on) { columnResizeEnabled_ = on; }
    void setHeaderVisible(bool on);
    bool headerVisible() const { return headerVisible_; }
    void setHeaderHeight(int logicalPx);
    int headerHeight() const;                               // 设备像素，表头隐藏时为 0
    void setColumnTitle(int col, std::string title);
    std::string_view columnTitle(int col) const;
    void setColumnHidden(int col, bool hidden);
    bool isColumnHidden(int col) const { return hiddenColumns_.contains(col); }
    void setSortingEnabled(bool on);
    int sortColumn() const { return ordered_.sortColumn(); }
    bool sortAscending() const { return ordered_.ascending(); }
    void sortByColumn(int col, bool ascending = true);      // -1 恢复模型顺序
    void setCellDecorator(int col, CellDecorator decorator);
    Signal<int, int> cellClicked;                           // (id, 列)，箭头与勾选框单独处理
    Signal<int, int> cellDoubleClicked;
    Signal<int, int, Point> contextMenuRequested;           // 空白处 id=0；坐标为屏幕坐标
    void setDefaultContextMenuEnabled(bool on) { defaultContextMenuEnabled_ = on; }

    void setExpanded(int id, bool on);
    bool isExpanded(int id) const;
    void setAllExpanded(bool on);                           // 批量展开已加载的节点
    Signal<int, bool> expandedChanged;

    void setCheckMode(CheckMode mode);
    CheckMode checkMode() const { return checkMode_; }
    void setCheckState(int id, CheckState state);
    CheckState checkState(int id) const;
    bool isChecked(int id) const { return checkState(id) == CheckState::Checked; }
    Signal<int, bool> checkChanged;

    int currentId() const { return current_; }
    void setCurrentId(int id);                              // 单选档同步选择，多选档只移动焦点
    void setSelectionMode(SelectionMode mode);
    SelectionMode selectionMode() const { return selectionMode_; }
    std::vector<int> selectedIds() const;
    bool isSelected(int id) const { return selected_.contains(id); }
    // Allow a second view of the same model to share the Ctrl/Shift anchor.
    void selectWithModifiers(int id, int modifiers) { selectRow(rowOfId(id), modifiers, true); }
    void setSelectedIds(const std::vector<int>& ids);
    void setIdSelected(int id, bool on);
    void setRubberBandSelectionEnabled(bool on);
    Signal<int> currentChanged;
    Signal<> selectionChanged;
    Signal<int> activated;                                  // 双击叶节点 / 回车
    Signal<int> nodeDoubleClicked;

    void setRowHeight(int logicalPx);
    int rowHeight() const;                                  // 默认行高，设备像素
    void setRowHeightProvider(RowHeightProvider provider);
    void invalidateRowHeights();
    void setIndent(int logicalPx);
    int indent() const;
    void setEmptyText(const std::string& text);
    void setAlternatingRowColors(bool on);
    void setRootDecorationLines(bool on);
    void setGridLines(bool horizontal, bool vertical);

    // ---- 外观（L5）----
    void setStyle(const TreeViewStyle& s);
    void clearStyle();
    bool hasStyle() const { return hasStyle_; }

    // 族级公共段（ItemViewStyle）：本控件设的优先，否则用窗口级（Window::itemViewStyle）作备用；
    // 两者都没设时完全不叠加，使用上面的 resolve 默认值。
    void setItemViewStyle(const ItemViewStyle& s) { itemView_ = s; hasItemView_ = true; update(); }
    void clearItemViewStyle() { hasItemView_ = false; update(); }
    bool hasItemViewStyle() const { return hasItemView_; }
    const ItemViewStyle& itemViewStyle() const;
    const TreeViewStyle& style() const;

    int visibleRowCount() const { return static_cast<int>(rows_.size()); }
    int rowOfId(int id) const;
    int idAtRow(int row) const;
    Rect rowRect(int id) const;                             // 以下两个矩形均使用内容坐标
    Rect cellRect(int id, int col) const;
    Rect cellLabelRect(int id, int col) const;  // 内容坐标，去掉展开箭头、勾选框和图标后的文字区
    int idAt(const Point& localPos) const;
    void scrollToId(int id);

    void setEditable(bool on);
    bool isEditable() const { return editable_; }
    bool editItem(int id, int col = 0);
    bool commitEdit();
    void cancelEdit();
    Signal<int, int, const std::string&> editCommitted;
    // 工厂返回堆上新实例或 nullptr。传 binder 时跨行复用，否则只构造当前可见格。
    void setCellWidgetFactory(CellWidgetFactory factory, CellWidgetBinder binder = {});
    Widget* cellWidget(int id, int col) const;
    void setCellWidget(int id, int col, std::unique_ptr<Widget> widget);
    void removeCellWidget(int id, int col);

    void setDragDropEnabled(bool on);
    void setDropValidator(DropValidator validator);
    void setUndoEnabled(bool on);
    bool undoEnabled() const { return undoEnabled_; }
    UndoStack& undoStack() { return history_; }
    bool moveNode(int id, int parentId, int index);          // 目标下标见 TreeModel::moveNode
    Signal<int, int, int> nodeMoved;

    struct State {
        std::vector<int> collapsed;
        std::vector<int> openedLazy;
        std::vector<int> columnWidths;                      // 逻辑像素
        std::vector<int> hiddenColumns;
        std::vector<int> selected;
        int current = 0;
        Point scroll;                                       // 设备像素
        JsonValue toJson() const;
        static std::optional<State> fromJson(const JsonValue& json);
    };
    State saveState() const;
    void restoreState(const State& state);

    Size sizeHint() const override;
    Size contentSize() const override;
    void paint(Canvas& c) override;
    void paintContent(Canvas& c, const Rect& view) override;
    bool mousePressEvent(MouseEvent& e) override;
    bool mouseDoubleClickEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    void observePointerMove(const Point& localPos) override;
    void leaveEvent() override;
    void focusOutEvent() override;
    bool keyPressEvent(KeyEvent& e) override;
    bool charInputEvent(KeyEvent& e) override;
    void notifyStyleChanged() override;
    bool focusGlow(FocusGlowSpec& out) const override;
    int shadowExtent() const override { return dp(10); }

protected:
    // 图标与文字分开绘制，行内编辑时始终保留图标。
    virtual void paintCellIcon(Canvas& c, const Rect& bounds, int id, int col, IconId icon, Color fg);
    int contentTopInset() const override { return headerHeight(); }
    Widget* hitTestContent(const Point& contentPos) const override;
    void onScrollChanged() override;
    void onViewportResized() override;

private:
    struct Row {
        int id;
        int depth;
        int heightLogical;
    };
    struct ViewAnchor {
        int id = 0;
        int row = -1;
        int offset = 0;
        bool currentWasOnscreen = false;
    };
    struct RowGeom {
        Rect row;
        int depth = 0;
        Rect chevron;
        Rect check;
        int labelX = 0;
        std::vector<Rect> cells;
    };
    struct DropTarget {
        int parent = 0;
        int index = 0;
        int row = -1;
        bool onRow = false;
        bool after = false;
    };
    using CellKey = std::pair<int, int>;

    void rebuild();
    void appendChildren(int parent, int depth, std::vector<Row>& into) const;
    void appendBranch(int id, int depth, std::vector<Row>& into) const;
    void replaceRows(int first, int end, const std::vector<Row>& replacement);
    void reindexRows(int first);
    int subtreeEnd(int row) const;
    int insertionRow(int parentRow, int previousSibling) const;
    ViewAnchor viewAnchor() const;
    void restoreAnchor(const ViewAnchor& anchor);
    void finishStructure(const ViewAnchor& anchor, bool prune);
    int visibleAncestor(int id) const;
    void refreshLayout();
    int logicalHeightFor(int id) const;
    void updateRowTops(int first);
    int rowTop(int row) const;
    int rowHeightAt(int row) const;
    std::pair<int, int> visibleRows(const Rect& view) const;
    int rowAtContentY(int y) const;
    Rect contentViewport() const;
    Point toContent(const Point& local) const { return local - childOffset(); }
    std::vector<int> columnWidths() const;
    int columnAtX(int x, const std::vector<int>& widths) const;
    int columnBoundaryAt(const Point& local) const;
    RowGeom geomOfRow(int row, const std::vector<int>& widths, int viewWidth) const;
    Rect labelRect(const RowGeom& geom, int id, int col) const;
    FontSpec defaultFont() const;
    void paintTreeColumn(Canvas& c, const RowGeom& geom, int id, bool selected);
    void paintCell(Canvas& c, const RowGeom& geom, int id, int col, bool selected, bool hovered, const FontSpec& font);
    void paintDragIndicator(Canvas& c, int width);
    void scrollRowIntoView(int row);
    void setSelection(int current, std::set<int> ids, bool scroll);
    void selectRow(int row, int modifiers, bool click);
    void moveCurrent(int delta, int modifiers);
    void toggleCheck(int id);
    void onStructureChanged();
    void onChildInserted(int parent, int index);
    void onChildRemoved(int parent, int index);
    void onNodeChanged(int id);
    bool isOpen(int id) const;
    void reflowBranch(int id);

    bool headerContains(const Point& local) const;
    void openColumnMenu(const Point& local);
    void openDefaultContextMenu(int id, int col, const Point& local);
    void updatePointer(const Point& local);
    Rect partGlowRect(int id, int kind) const;
    void clearCellToolTip();
    bool handleTypeAhead(std::string_view text);
    void expandSiblings(int id);
    bool childConsumesAt(const Point& local) const;
    bool canDrop(int id, int parent, int index) const;
    std::optional<DropTarget> dropTargetAt(const Point& local, int id) const;
    void updateDrag(const Point& local);
    void resetDrag();
    void beginRubberBand(const Point& local, bool additive);
    void updateRubberBand(const Point& local);

    void layoutCellWidgets();
    void pruneCellWidgets();
    void clearFactoryWidgets();
    void refreshCellWidgets(int id);
    void recycleWidget(CellKey key, std::unique_ptr<Widget> widget);
    std::unique_ptr<Widget> acquireWidget(CellKey key);
    void closeEditor(bool restoreFocus);

    std::unique_ptr<VectorTreeModel> owned_;
    SortTreeModel ordered_;
    TreeModel* const model_ = &ordered_;                    // 包含排序的视图投影
    int modelRevision_ = 0;
    TreeModel* historyRoot_ = nullptr;
    UndoStack history_;
    bool undoEnabled_ = false;
    std::string accessibleName_ = "树视图";
    std::vector<Row> rows_;
    std::unordered_map<int, int> rowIndex_;
    std::vector<int> rowTops_;                              // 有 provider 才建立，含末尾边界
    std::unordered_set<int> collapsed_;
    std::unordered_set<int> openedLazy_;
    RowHeightProvider rowHeightProvider_;
    std::set<int> selected_;
    int current_ = 0;
    int currentColumn_ = 0;
    int selectionAnchor_ = 0;
    int hoverRow_ = -1;
    detail::ItemHover<int> rowHover_;
    // 行内绘制部件（不是实体 Widget）：勾选淡入淡出 + 展开箭头旋转
    std::unordered_map<int, float> checkAnim01_;
    std::unordered_map<int, float> chevronAnim01_;
    // 结构与选择立即生效，折叠时仅保留视口内子行的绘制几何。
    struct Branch {
        int id = 0, parent = 0, top = 0, height = 0, extent = 0, tail = 0;
        bool opening = false;
        std::vector<std::pair<int, RowGeom>> children;
    } branch_;
    float reveal_ = 0;
    // 分支动画还没画出过第一帧：这期间到达的滚动/布局抖动只重锚，不掐动画。
    // 首次点击折叠时焦点、hover、滚动条可见性会在同一帧里各引发一次布局，
    // 原来这一下会把刚起步的 180ms 动画当场取消，表现就是「第一次点没有动画」。
    bool branchPainted_ = false;
    // 结构变了：无条件停 tween、丢几何（切换节点、增删行、重建、改行高）。
    void resetBranch();
    // 声明结构的路径：第一帧内降级为重锚，其余同 resetBranch。
    void cancelBranch();
    // 滚动/视口变了：只按新视口重算可见高度，动画照走。
    void reanchorBranch();
    Branch branchSnapshot(int id, bool opening) const;
    // 状态改变前先把旧值播种进绘制缓存，避免「首次画到就是新状态」导致箭头/勾选瞬跳。
    void seedPaintCaches(int id);
    int revealedHeight() const;
    Point treePoint(Point local) const;
    // 行内可点部件（1=展开箭头，2=勾选框）的悬停/按下光晕状态
    int hoverPartId_ = 0;
    int hoverPartKind_ = 0;
    int lastHoverPartId_ = 0;
    int lastHoverPartKind_ = 0;
    int pressPartId_ = 0;
    int pressPartKind_ = 0;
    int lastPressPartId_ = 0;
    int lastPressPartKind_ = 0;
    float hoverPart01_ = 0.f;
    float pressPart01_ = 0.f;
    std::string cellToolTip_;
    std::string staticToolTip_;
    std::string typeAhead_;
    std::chrono::steady_clock::time_point lastTyped_;
    CheckMode checkMode_ = CheckMode::None;
    SelectionMode selectionMode_ = SelectionMode::Single;
    int rowLogical_ = 24;
    int indentLogical_ = 16;
    int headerLogical_ = 28;
    std::string emptyText_ = "（空）";
    std::vector<int> colWidthLogical_;
    std::vector<std::string> columnTitles_;
    std::set<int> hiddenColumns_;
    std::map<int, CellDecorator> decorators_;
    bool headerVisible_ = false;
    bool sortingEnabled_ = true;
    bool columnResizeEnabled_ = true;
    bool alternatingRows_ = false;
    bool rootLines_ = false;
    bool horizontalGrid_ = false;
    bool verticalGrid_ = false;
    bool defaultContextMenuEnabled_ = false;
    int resizedColumn_ = -1;
    int resizeStartX_ = 0;
    int resizeStartWidth_ = 0;
    int headerPressColumn_ = -1;
    TreeViewStyle style_;
    mutable TreeViewStyle cached_;
    bool hasStyle_ = false;
    ItemViewStyle itemView_;
    bool hasItemView_ = false;

    bool editable_ = false;
    CellKey editing_{};
    std::unique_ptr<LineEdit> editor_;
    CellWidgetFactory widgetFactory_;
    CellWidgetBinder widgetBinder_;
    std::map<CellKey, std::unique_ptr<Widget>> explicitWidgets_;
    std::map<CellKey, std::unique_ptr<Widget>> factoryWidgets_;
    std::set<CellKey> factoryExclusions_;
    std::map<int, std::vector<std::unique_ptr<Widget>>> widgetPool_;
    bool layingOutWidgets_ = false;

    bool dragDropEnabled_ = false;
    DropValidator dropValidator_;
    int dragId_ = 0;
    bool draggingNode_ = false;
    Point dragStart_;
    std::optional<DropTarget> dropTarget_;
    bool rubberBandEnabled_ = false;
    bool rubberBandActive_ = false;
    Point rubberStart_;
    Rect rubberRect_;
    std::set<int> rubberBaseSelection_;
};

}   // namespace nui

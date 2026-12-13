// NakedUI - 树视图
//
// 与 TableView 的分工不是"能不能复用"，而是数据形状不同：
//   TableView —— 二维数据（行 × 列），行是扁平的，靠列对齐
//   TreeView  —— 层级数据（父 → 子），一行一个节点，靠缩进表达深度
//
// 这一版起和 TableView 一样把数据拆出去：TreeView 只认 TreeModel（见 tree_model.h），
// 结构 / 文字 / 勾选都在 Model 里；视图只管摊平、几何、绘制与交互。
// 想临时搭一棵树又不想写 Model，用内置的 VectorTreeModel（默认就有一个）。
//
// 固定的几条（别重新论证）：
//   1. 固定行高：第 i 行的位置 = i * rowH，可见区间与命中都是 O(1)
//   2. 一行不建控件：展开箭头、勾选框、图标、各列文字全在 paintContent 里画
//   3. 展开状态归视图（同一模型可以两棵树，一棵全展一棵全收），勾选归 Model
//   4. 第 0 列是树列（缩进 / 箭头 / 勾选 / 图标），其余列只画文字；宽度 0 = 吃剩余
#pragma once

#include "../tree_model.h"
#include "../vector_tree_model.h"
#include "scrollview.h"

#include <memory>
#include <string>
#include <vector>

namespace nui {

class VectorTreeModel;

class TreeView : public ScrollView {
public:
    enum class CheckMode { None, Checkbox, TriState };
    enum class CheckState { Unchecked, Checked, Partial };

    explicit TreeView(Widget* parent = nullptr);

    // ---- 数据 ----
    // 传 nullptr 回到内置 VectorTreeModel（内容清空）。外部模型的生命周期由调用方管
    void setModel(TreeModel* m);
    TreeModel* model() const { return model_; }
    VectorTreeModel* defaultModel() const { return owned_.get(); }
    // 下面的便捷接口只在用内置模型时有效；外部模型时返回 0 / 空
    bool usingDefaultModel() const { return external_ == nullptr; }

    // ---- 结构（内置模型） ----
    int addNode(int parentId, const std::string& text);   // parentId = 0 表示加到根
    int insertNode(int parentId, int index, const std::string& text);
    bool removeNode(int id);                              // 连同子树
    void clear();
    int nodeCount() const;
    bool contains(int id) const;

    int parentOf(int id) const;             // 0 = 根
    int childCount(int id) const;           // id = 0 时数根节点
    int childIdAt(int id, int index) const;
    int depthOf(int id) const;              // 根节点 0

    void setText(int id, const std::string& text, int col = 0);
    std::string text(int id, int col = 0) const;
    void setIcon(int id, IconId icon);
    IconId icon(int id) const;
    void setData(int id, const std::string& data);   // 调用方挂自己的东西（页 id / 组 id）
    std::string data(int id) const;
    void setDim(int id, bool dim);                   // 次要项：文字灰掉，勾选状态不动
    bool isDim(int id) const;

    // ---- 列 ----
    // 逻辑像素宽；0 = 吃剩余宽度（默认第 0 列）。列数来自 Model::columnCount()
    void setColumnWidth(int col, int logicalPx);
    int columnWidth(int col) const;
    int columnCount() const;
    Signal<int, int> cellClicked;         // (id, 列号)：非树列的单击，比如"尺寸"那列
    Signal<int, int> cellDoubleClicked;

    // ---- 展开 ----
    void setExpanded(int id, bool on);
    bool isExpanded(int id) const;
    void setAllExpanded(bool on);
    Signal<int, bool> expandedChanged;               // (id, 现在是否展开)

    // ---- 勾选 ----
    void setCheckMode(CheckMode m);                  // 内置模型时才算"策略"
    CheckMode checkMode() const { return checkMode_; }
    void setCheckState(int id, CheckState st);
    CheckState checkState(int id) const;
    bool isChecked(int id) const { return checkState(id) == CheckState::Checked; }
    Signal<int, bool> checkChanged;                  // (id, 是否变成全选)

    // ---- 选择 ----
    int currentId() const { return current_; }
    void setCurrentId(int id);                       // 0 = 清掉选中
    Signal<int> currentChanged;
    Signal<int> activated;                           // 双击 / 回车 / 点已选中的行
    Signal<int> nodeDoubleClicked;                   // 双击树列：行内改名之类的入口

    // ---- 度量 ----
    void setRowHeight(int logicalPx);
    int rowHeight() const;                           // 设备像素
    void setIndent(int logicalPx);
    int indent() const;                              // 设备像素
    void setEmptyText(const std::string& text);

    // ---- 查询 ----
    int visibleRowCount() const { return static_cast<int>(rows_.size()); }
    int rowOfId(int id) const;                       // -1 = 当前不可见（被折叠）
    int idAtRow(int row) const;
    Rect rowRect(int id) const;                      // 行在内容坐标里的矩形（行内编辑定位用）

    Size sizeHint() const override;
    Size contentSize() const override;

    void paintContent(Canvas& c, const Rect& view) override;
    bool mousePressEvent(MouseEvent& e) override;
    bool mouseDoubleClickEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    void leaveEvent() override;
    bool keyPressEvent(KeyEvent& e) override;

private:
    // 一行里各个热区的几何（内容坐标）
    struct RowGeom {
        Rect row;
        int depth = 0;
        Rect chevron;   // 有子节点才有意义
        Rect check;     // 可勾选才有意义
        int textX = 0;
        std::vector<Rect> cells;   // 每列的矩形
    };

    void rebuild();                       // 重新摊平可见行
    RowGeom geomOfRow(int row, const Rect& contentView) const;
    int rowAtContentY(int y) const;
    int columnAtX(int x, const Rect& contentView) const;
    std::vector<int> columnWidths(const Rect& contentView) const;
    void scrollRowIntoView(int row);
    void moveCurrent(int delta);
    void onStructureChanged();
    void onNodeChanged(int id);

    std::unique_ptr<VectorTreeModel> owned_;   // 没设外部模型时用它
    TreeModel* external_ = nullptr;
    TreeModel* model_ = nullptr;
    int changedConn_ = 0;
    int nodeConn_ = 0;
    int checkConn_ = 0;

    std::vector<int> rows_;      // 可见节点 id，按显示顺序
    std::vector<int> depths_;    // 与 rows_ 平行
    std::vector<int> collapsed_; // 收起的节点（默认展开）
    int current_ = 0;
    int hoverRow_ = -1;
    CheckMode checkMode_ = CheckMode::None;
    int rowLogical_ = 24;
    int indentLogical_ = 16;
    std::string emptyText_ = "（空）";
    std::vector<int> colWidthLogical_;   // 0 = 吃剩余
};

}   // namespace nui
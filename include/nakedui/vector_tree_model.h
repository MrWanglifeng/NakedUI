// NakedUI - 内置的内存树模型
//
// 把"节点长在一个人肉树上"包成 TreeModel：写法和 QStandardItemModel 一个定位，
// 是"树就在我手里、临时搭一棵"时的默认实现，不是唯一实现。
#pragma once

#include "tree_model.h"

#include <map>
#include <string>
#include <vector>

namespace nui {

class VectorTreeModel : public TreeModel {
public:
    VectorTreeModel() = default;

    // ---- 结构变更 ----
    // parentId 不存在时返回 0，不留孤儿；index 越界（含 -1）追加到末尾
    int addNode(int parentId, std::string text);
    int insertNode(int parentId, int index, std::string text);
    bool removeNode(int id);   // 连同整棵子树
    bool canMoveNode(int id, int parentId, int index) const override;
    bool moveNode(int id, int parentId, int index) override;
    void clear();

    // ---- TreeModel ----
    int rootCount() const override { return static_cast<int>(roots_.size()); }
    int childCount(int parentId) const override;
    int childAt(int parentId, int index) const override;
    int parentOf(int id) const override;
    int indexOf(int id) const override;

    int columnCount() const override { return columns_; }
    std::string_view cellText(int id, int col) const override;
    int columnAlign(int col) const override;
    IconId nodeIcon(int id) const override;
    IconId cellIcon(int id, int col) const override;
    std::optional<Color> cellForeground(int id, int col) const override;
    std::optional<Color> cellBackground(int id, int col) const override;
    std::optional<FontSpec> cellFont(int id, int col) const override;
    bool nodeDim(int id) const override;

    bool checkable(int id) const override;
    bool checked(int id) const override;
    bool indeterminate(int id) const override;
    void setChecked(int id, bool on) override;

    // ---- 写接口：真的变了才发 nodeChanged ----
    void setText(int id, std::string text, int col = 0);
    void setIcon(int id, IconId icon);
    void setData(int id, std::string data);      // 调用方挂自己的东西（页 id / 组 id）
    std::string data(int id) const;
    void setDim(int id, bool dim);
    void setCheckable(int id, bool on);
    void setAllCheckable(bool on);   // 一次性给所有节点开/关勾选框（"这棵树支持勾选"）

    // 0 = 未选、1 = 全选、2 = 半选。写半选只对三态聚合的父节点有意义
    void setCheckState(int id, int state);
    int checkState(int id) const;

    // 三态聚合：打开后父节点的状态由子节点汇总，勾父也向下级联。
    // 默认关（每个节点各管各的），对齐 Qt 的 Checkbox 语义。
    void setCheckAggregation(bool on);

    // ---- 列 ----
    void setColumnCount(int n);
    void setColumnAlign(int col, int align);
    struct CellStyle {
        std::optional<IconId> icon;
        std::optional<Color> foreground;
        std::optional<Color> background;
        std::optional<FontSpec> font;
    };
    void setCellStyle(int id, int col, CellStyle style);

    // ---- 查询 ----
    int nodeCount() const { return static_cast<int>(nodes_.size()); }
    bool contains(int id) const override;
    int depthOf(int id) const;

private:
    struct Node {
        int id = 0;
        int parent = 0;
        std::vector<int> children;
        std::vector<std::string> cells;
        std::string data;
        IconId icon = IconId::None;
        bool dim = false;
        bool checkable = false;
        int check = 0;   // 0 未选 / 1 全选 / 2 半选
    };

    Node* find(int id);
    const Node* find(int id) const;
    const CellStyle* cellStyle(int id, int col) const;
    void applyDown(int id, int state);
    void refreshParents(int fromId);
    int computeState(const Node& n) const;

    std::map<int, Node> nodes_;
    std::map<std::pair<int, int>, CellStyle> styles_;
    std::vector<int> roots_;
    int nextId_ = 1;
    int columns_ = 1;
    std::vector<int> aligns_;
    bool aggregate_ = false;
};

}   // namespace nui

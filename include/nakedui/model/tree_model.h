// NakedUI - 树数据层（抽象 Model）
//
// 和 TableModel 分工一样：这一层不认识控件、不认识窗口，只回答
// "这个节点有几个孩子、这一列是什么文字、勾没勾"。
// TreeView 只依赖这个抽象接口，所以树可以来自内存（VectorTreeModel）、
// 文件系统、属性表，换数据源不动一行渲染代码。
//
// 几条固定口径（别重新论证）：
//   1. 节点用 int 标识，0 = "根这个位置"，不是节点；Model 负责发号，整棵树生命周期内不变
//   2. 列号从 0 开始，第 0 列是树列（缩进 / 箭头 / 勾选框 / 图标都在这一列）
//   3. 展开状态不归 Model：那是视图状态（同一个模型可以开两个树、一个展开一个全收）
//   4. 勾选状态归 Model：它不是"视图记性"，而是数据的一部分（"这一项在不在功能区上"）
#pragma once

#include "nakedui/graphics/canvas.h"
#include "nakedui/graphics/icon.h"
#include "nakedui/core/signal.h"

#include <optional>
#include <string>
#include <string_view>

namespace nui {

class TreeModel {
public:
    virtual ~TreeModel() { destroying.emit(); }

    TreeModel(const TreeModel&) = delete;
    TreeModel& operator=(const TreeModel&) = delete;

    // ---- 结构：parentId = 0 表示根这一层 ----
    virtual int rootCount() const = 0;
    virtual int childCount(int parentId) const = 0;
    virtual int childAt(int parentId, int index) const = 0;
    virtual int parentOf(int id) const = 0;
    virtual int indexOf(int id) const = 0;   // 在父节点里的下标；-1 = 这棵树里没有
    virtual bool contains(int id) const { return id != 0 && indexOf(id) >= 0; }
    // 代理可暂时隐藏节点。视图用此接口区分隐藏与真正删除。
    virtual bool retainsId(int id) const { return contains(id); }
    virtual bool hasChildren(int id) const { return isLazy(id) || childCount(id) > 0; }
    virtual bool isLazy(int) const { return false; }
    // 只在用户展开时调用。数据可同步或稍后发布，发布后发结构通知。
    virtual void fetchChildren(int) {}
    virtual bool wantsExpanded(int) const { return false; }

    // index 是摘下被移动节点后，目标同级列表中的插入位置。
    virtual bool canMoveNode(int, int, int) const { return false; }
    virtual bool moveNode(int, int, int) { return false; }

    // ---- 每行的内容 ----
    virtual int columnCount() const { return 1; }

    // 返回 view 而非 string：几万行每帧各拷一次就是几万次堆分配。
    // 生命周期规则同 TableModel：只保证下一次改数据之前有效，View 不许缓存。
    virtual std::string_view cellText(int id, int col) const {
        (void)id;
        (void)col;
        return {};
    }
    virtual int columnAlign(int col) const {
        (void)col;
        return AlignLeft | AlignVCenter;
    }
    virtual IconId nodeIcon(int id) const {
        (void)id;
        return IconId::None;
    }
    virtual IconId cellIcon(int id, int col) const { return col == 0 ? nodeIcon(id) : IconId::None; }
    virtual std::optional<Color> cellForeground(int, int) const { return {}; }
    virtual std::optional<Color> cellBackground(int, int) const { return {}; }
    virtual std::optional<FontSpec> cellFont(int, int) const { return {}; }
    // 次要项：文字画成禁用色，勾选 / 选中状态都不动
    virtual bool nodeDim(int id) const {
        (void)id;
        return false;
    }

    // ---- 勾选 ----
    // 可勾不可勾由 Model 按节点说：目录树里"分类"行不该有勾选框，"命令"行才有。
    // 三态（父由子汇总）也是 Model 的策略，不是 View 的开关。
    virtual bool checkable(int id) const {
        (void)id;
        return false;
    }
    virtual bool checked(int id) const {
        (void)id;
        return false;
    }
    virtual bool indeterminate(int id) const {
        (void)id;
        return false;
    }
    virtual void setChecked(int id, bool on) {
        (void)id;
        (void)on;
    }

    // ---- 通知 ----
    Signal<> changed;              // 批量变化 / 换序 / 列数变了：View 重建摊平表
    // 二者在改完数据后发出。插入用新下标，移除用旧下标，整棵子树算一次。
    // 一次结构变化发细粒度通知或 changed。
    Signal<int, int> nodeInserted;
    Signal<int, int> nodeRemoved;
    Signal<int> nodeChanged;       // 单个节点变了（文字 / 图标 / 灰显 / 勾选）：只脏一行
    Signal<int, bool> checkChanged;   // (id, 现在是否全选)；三态下的半选也走 nodeChanged
    Signal<> destroying;          // 仅摘除引用，此时禁止访问派生模型的数据

protected:
    TreeModel() = default;
};

}   // namespace nui

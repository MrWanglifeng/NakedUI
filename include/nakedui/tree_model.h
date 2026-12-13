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

#include "canvas.h"
#include "icon.h"
#include "signal.h"

#include <string>
#include <string_view>

namespace nui {

class TreeModel {
public:
    virtual ~TreeModel() = default;

    TreeModel(const TreeModel&) = delete;
    TreeModel& operator=(const TreeModel&) = delete;

    // ---- 结构：parentId = 0 表示根这一层 ----
    virtual int rootCount() const = 0;
    virtual int childCount(int parentId) const = 0;
    virtual int childAt(int parentId, int index) const = 0;
    virtual int parentOf(int id) const = 0;
    virtual int indexOf(int id) const = 0;   // 在父节点里的下标；-1 = 这棵树里没有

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
    Signal<> changed;              // 结构变了（增删 / 换序 / 列数变了）：View 重建摊平表
    Signal<int> nodeChanged;       // 单个节点变了（文字 / 图标 / 灰显 / 勾选）：只脏一行
    Signal<int, bool> checkChanged;   // (id, 现在是否全选)；三态下的半选也走 nodeChanged

protected:
    TreeModel() = default;
};

}   // namespace nui
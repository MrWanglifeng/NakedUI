// NakedUI - DockContainer（停靠树）
//
// 容器只干一件事：维护一棵"分割器 + 区域"的树，并提供
//   - 落点判定（容器外圈 / 区域十字 / 页签插入）
//   - 按方位插入新区域（容器贴边新建 / 在参照区域旁边切一刀 / 并成页签）
//   - 摘出与插回（浮窗、自动隐藏借它把区域从树上借走再还回来）
//   - 布局的保存与恢复
//
// 树规则与 PipeUI 的 DockContainerWidget 对齐：
//   - 根永远是一个 Splitter；只有一块区域时根只有 1 个子项（不额外套壳）。
//   - 同向的父分割器里"插到参照区域前/后"，异向才包一层新分割器。
//   - 摘区域只摘不塌陷：父分割器剩一个子项也留着，停回时按原位插回、
//     比例还像原来那样；只有"空壳"（0 个子项）才往上收掉。
#pragma once

#include "nakedui/widgets/docktypes.h"
#include "nakedui/core/widget.h"

#include <string>
#include <vector>

namespace nui {

class DockArea;
class DockWidget;
class DockManager;
class Splitter;

class DockContainer : public Widget {
public:
    explicit DockContainer(DockManager* manager, Widget* parent = nullptr);
    ~DockContainer() override;

    DockManager* manager() const { return manager_; }

    DockArea* rootArea() const;             // 根分割器里的唯一区域（没有则 nullptr）
    std::vector<DockArea*> areas() const;   // 先序遍历整棵树，只收可见的叶子
    bool isEmpty() const { return areas().empty(); }
    DockArea* firstArea() const;
    DockArea* areaAt(const Point& containerPos) const;

    // 往容器里放一个面板。ref 为空时并到第一块区域（没有区域就新建一块）。
    DockArea* addDockWidget(DockSide side, DockWidget* dock, DockArea* ref = nullptr);
    DockArea* addDockAreaAtEdge(DockSide side, DockWidget* dock);
    // 造一块"还没进树"的区域（浮出 / 自动隐藏用），已把 dock 放进去
    DockArea* makeArea(DockWidget* dock);
    void removeArea(DockArea* area);

    // 落点判定：containerPos 是容器坐标。excludeArea 通常是被拖的那块区域自己。
    // hoverArea 回填"指针压在哪块区域上"（十字的宿主，可能为 null）。
    bool dropTargetAt(const Point& pos, DockDropTarget* target, DockArea** hoverArea, DockArea* excludeArea,
                      DockSides allowed) const;
    // 把落点真正落地：dock 从 sourceArea 摘走，按 target 插进去。
    void applyDrop(const DockDropTarget& target, DockWidget* dock, DockArea* sourceArea);
    void applyAreaDrop(const DockDropTarget& target, DockArea* area);
    bool containsSplitter(const Splitter* splitter) const;
    void setSplitterGripVisible(bool visible);

    // 拖放预览：在容器上画十字五格 + 目标格高亮（由 DockManager 的浮层调用）
    void paintDropPreview(class Canvas& c, const DockDropTarget& target, DockArea* hoverArea, bool wholeArea,
                          DockSides allowed) const;

    DockAreaPlacement detachArea(DockArea* area);
    void reattachArea(DockArea* area, const DockAreaPlacement& placement);

    // 树内定位：nodePath 给出从根到该节点父分割器的下标串（根是 ""，"0/1" 表示
    // root->child0->child1）；splitterAt 反向解析。浮窗"原位"就靠这一对记住/找回。
    std::string nodePath(const Widget* node) const;
    Splitter* splitterAt(const std::string& path) const;
    // 结构变化后把根分割器铺满自己，并保证只有一块区域时它占满整块
    void relayoutTree();

    // ---- 持久化 ----
    // JSON 文本，先序写入：area / split 两种节点，字段语义与 PipeUI 的
    // saveLayout()/restoreLayout() 一一对应（area.current + docks 列表、
    // split.orientation + children + sizes）。
    //   {"type":"area","current":0,"docks":[{"id":"props","title":"属性"}]}
    //   {"type":"split","orientation":"h","sizes":[310,520],"children":[...]}
    std::string saveLayout() const;
    bool restoreLayout(const std::string& data);

    // 需要重建时给管理器留的钩子：新建出来的区域要不要登记
    Signal<DockArea*> areaCreated;

    Size sizeHint() const override;
    void resizeEvent(const Size& oldSize) override;
    void paint(Canvas& c) override;

private:
    void collectAreas(const Widget* node, std::vector<DockArea*>& out) const;
    void scheduleDelete(Widget* w);
    DockArea* createArea();
    void placeAreaAtEdge(DockSide side, DockArea* area);
    void placeAreaNear(DockSide side, DockArea* ref, DockArea* area);
    void splitHalf(Splitter* splitter, Widget* ref, Widget* fresh);
    void collapseSplitter(Splitter* splitter);

    DockManager* manager_ = nullptr;
    Splitter* root_ = nullptr;
    bool splitterGripVisible_ = true;
};

}  // namespace nui

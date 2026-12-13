#include "nakedui/widgets/dockcontainer.h"

#include "nakedui/canvas.h"
#include "nakedui/visual.h"
#include "nakedui/widgets/dockarea.h"
#include "nakedui/widgets/dockmanager.h"
#include "nakedui/widgets/dockwidget.h"
#include "nakedui/widgets/splitter.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// 布局快照用 JSON：本库自带的极简实现（src/core/json.h，约 400 行，零依赖）。
#include "core/json.h"

namespace nui {

namespace {


Splitter::Orientation toOrientation(DockSide side) {
    return isHorizontalSide(side) ? Splitter::Orientation::Horizontal : Splitter::Orientation::Vertical;
}

}  // namespace

namespace {
// 停靠区之间的分隔条不画底色块，只留中间三颗握把点：两侧都是有色面板，
// 中间再压一条灰条会把分栏切成"三条边"，PipeUI 那边也是只画握把。
Splitter* makeSplitter(Splitter::Orientation o, Widget* parent, bool grip) {
    auto* sp = new Splitter(o, parent);
    sp->setHandleBackgroundVisible(false);
    sp->setGripVisible(grip);
    return sp;
}
}  // namespace

DockContainer::DockContainer(DockManager* manager, Widget* parent) : Widget(parent), manager_(manager) {
    root_ = makeSplitter(Splitter::Orientation::Horizontal, this, splitterGripVisible_);
    addChild(root_);
    setCursor(CursorShape::Arrow);
}

DockContainer::~DockContainer() = default;

DockArea* DockContainer::createArea() {
    auto* area = new DockArea(manager_, this, root_);
    // 区域空了就收掉：这是"关掉最后一个面板 / 把最后一块拖走"的统一出口
    area->becameEmpty.connect([this](DockArea* empty) {
        if (manager_) manager_->releaseAreaIfEmpty(empty);
        else removeArea(empty);
    });
    areaCreated.emit(area);
    return area;
}

DockArea* DockContainer::makeArea(DockWidget* dock) {
    auto* area = new DockArea(manager_, this, this);
    area->becameEmpty.connect([this](DockArea* empty) {
        if (manager_) manager_->releaseAreaIfEmpty(empty);
        else removeArea(empty);
    });
    areaCreated.emit(area);
    if (dock) area->addDockWidget(dock);
    return area;
}

DockArea* DockContainer::rootArea() const {
    if (!root_ || root_->count() != 1) return nullptr;
    return dynamic_cast<DockArea*>(root_->widgetAt(0));
}

void DockContainer::collectAreas(const Widget* node, std::vector<DockArea*>& out) const {
    if (!node) return;
    if (auto* area = const_cast<DockArea*>(dynamic_cast<const DockArea*>(node))) {
        out.push_back(area);
        return;
    }
    const Splitter* sp = dynamic_cast<const Splitter*>(node);
    if (!sp) return;
    for (int i = 0; i < sp->count(); ++i) collectAreas(sp->widgetAt(i), out);
}

std::vector<DockArea*> DockContainer::areas() const {
    std::vector<DockArea*> out;
    collectAreas(root_, out);
    // 隐藏的区域（正在浮出 / 自动隐藏）不算容器里的区域
    out.erase(std::remove_if(out.begin(), out.end(), [](DockArea* a) { return !a || !a->isVisible(); }), out.end());
    return out;
}

DockArea* DockContainer::firstArea() const {
    const std::vector<DockArea*> list = areas();
    return list.empty() ? nullptr : list.front();
}

DockArea* DockContainer::areaAt(const Point& pos) const {
    for (DockArea* a : areas()) {
        if (a->rectInContainer().contains(pos)) return a;
    }
    return nullptr;
}

DockArea* DockContainer::addDockWidget(DockSide side, DockWidget* dock, DockArea* ref) {
    if (!dock) return nullptr;
    if (side == DockSide::None) side = DockSide::Center;

    if (!ref) ref = firstArea();

    if (!ref) {
        DockArea* area = createArea();
        area->addDockWidget(dock);
        root_->setOrientation(Splitter::Orientation::Horizontal);
        root_->addWidget(area);
        relayoutTree();
        return area;
    }

    if (side == DockSide::Center) {
        // 工作区例外：钉在中央的那块不收普通面板（并进去会藏进被隐藏的标题带，
        // 拖出来又拖不走，等于把面板弄丢）。只挡"并页签"，在它旁边切一刀仍然允许。
        if (manager_ && manager_->isCentralArea(ref)) return nullptr;
        ref->addDockWidget(dock);
        ref->setCurrentIndex(ref->indexOf(dock));
        return ref;
    }

    DockArea* area = createArea();
    area->addDockWidget(dock);
    placeAreaNear(side, ref, area);
    relayoutTree();
    return area;
}

DockArea* DockContainer::addDockAreaAtEdge(DockSide side, DockWidget* dock) {
    if (!dock) return nullptr;
    DockArea* area = createArea();
    area->addDockWidget(dock);
    placeAreaAtEdge(side, area);
    relayoutTree();
    return area;
}

void DockContainer::placeAreaAtEdge(DockSide side, DockArea* area) {
    if (!area) return;
    if (side == DockSide::None || side == DockSide::Center) side = DockSide::Right;

    const Splitter::Orientation orientation = toOrientation(side);
    const bool before = isLeadingSide(side);

    // 容器里只有一块区域（或者还空着）：改根朝向，新区域自然占满整条边
    if (!firstArea() || root_->count() <= 1) {
        root_->setOrientation(orientation);
        if (before) root_->insertWidget(0, area);
        else root_->addWidget(area);
        area->setVisible(true);
        if (root_->count() == 2) {
            const int extent = std::max(80, orientation == Splitter::Orientation::Horizontal ? width() : height());
            const int third = std::max(60, extent / 3);
            if (before) root_->setSizes({third, std::max(1, extent - third)});
            else root_->setSizes({std::max(1, extent - third), third});
        }
        return;
    }

    // 根有多个子项：把整棵子树包进一个新分割器，再让新区域占满整条边
    std::vector<Widget*> children;
    const std::vector<int> innerSizes = root_->sizes();
    const Splitter::Orientation innerOrientation = root_->orientation();
    while (root_->count() > 0) {
        Widget* child = root_->widgetAt(0);
        root_->removeWidget(child);
        children.push_back(child);
    }

    auto* nested = makeSplitter(innerOrientation, root_, splitterGripVisible_);
    root_->addWidget(nested);  // 先挂上，后面还会重排
    for (Widget* child : children) nested->addWidget(child);
    if (static_cast<int>(innerSizes.size()) == nested->count()) nested->setSizes(innerSizes);

    root_->setOrientation(orientation);
    // 刚才为了拿到子项先把 nested 挂进了 root_，这里按最终顺序重排
    root_->removeWidget(nested);
    if (before) {
        root_->addWidget(area);
        root_->addWidget(nested);
    } else {
        root_->addWidget(nested);
        root_->addWidget(area);
    }
    area->setVisible(true);

    const int extent = std::max(80, orientation == Splitter::Orientation::Horizontal ? width() : height());
    const int third = std::max(60, extent / 3);
    if (before) root_->setSizes({third, std::max(1, extent - third)});
    else root_->setSizes({std::max(1, extent - third), third});
}

void DockContainer::placeAreaNear(DockSide side, DockArea* ref, DockArea* area) {
    if (!ref || !area) return;

    const Splitter::Orientation orientation = toOrientation(side);
    const bool before = isLeadingSide(side);

    Splitter* parentSplitter = dynamic_cast<Splitter*>(ref->parent());
    if (!parentSplitter) parentSplitter = root_;

    // 参照区域是父分割器唯一子项：直接改朝向再插入
    if (parentSplitter->count() <= 1) {
        parentSplitter->setOrientation(orientation);
        const int index = parentSplitter->count() == 0 ? 0 : (before ? 0 : 1);
        parentSplitter->insertWidget(index, area);
        area->setVisible(true);
        splitHalf(parentSplitter, ref, area);
        return;
    }

    // 同向：直接插到参照区域前/后，参照区域让出一半
    if (parentSplitter->orientation() == orientation) {
        const int index = parentSplitter->indexOf(ref);
        const int insertion = before ? index : index + 1;
        auto sizes = parentSplitter->sizes();
        parentSplitter->insertWidget(insertion, area);
        area->setVisible(true);
        if (index >= 0 && index < static_cast<int>(sizes.size()) && sizes[index] > 1) {
            const int half = sizes[index] / 2;
            sizes[index] -= half;
            sizes.insert(sizes.begin() + insertion, half);
            parentSplitter->setSizes(std::move(sizes));
        } else {
            splitHalf(parentSplitter, ref, area);
        }
        return;
    }

    // 方向不一致：把参照区域包进一个新的分割器
    const int index = parentSplitter->indexOf(ref);
    const auto outerSizes = parentSplitter->sizes();
    parentSplitter->removeWidget(ref);

    auto* nested = makeSplitter(orientation, parentSplitter, splitterGripVisible_);
    if (before) {
        nested->addWidget(area);
        nested->addWidget(ref);
    } else {
        nested->addWidget(ref);
        nested->addWidget(area);
    }
    parentSplitter->insertWidget(index, nested);
    parentSplitter->setSizes(outerSizes);
    ref->setVisible(true);
    area->setVisible(true);
    nested->setSizes({1, 1});
}

void DockContainer::splitHalf(Splitter* splitter, Widget* ref, Widget* fresh) {
    if (!splitter) return;
    const int n = splitter->count();
    if (n <= 1) return;
    std::vector<int> sizes = splitter->sizes();
    if (static_cast<int>(sizes.size()) != n) {
        splitter->setSizes(std::vector<int>(static_cast<size_t>(n), 1));
        return;
    }
    const int a = splitter->indexOf(ref);
    const int b = splitter->indexOf(fresh);
    if (a < 0 || b < 0) {
        splitter->setSizes(std::vector<int>(static_cast<size_t>(n), 1));
        return;
    }
    const int sum = sizes[static_cast<size_t>(a)] + sizes[static_cast<size_t>(b)];
    sizes[static_cast<size_t>(a)] = sum / 2;
    sizes[static_cast<size_t>(b)] = sum - sum / 2;
    splitter->setSizes(sizes);
}

void DockContainer::removeArea(DockArea* area) {
    if (!area) return;
    // 浮窗 / 自动隐藏里的区域已经不在容器树上了，生死归管理器
    if (manager_ && manager_->isManagedOutsideContainer(area)) return;

    Splitter* parent = dynamic_cast<Splitter*>(area->parent());
    if (parent) {
        auto sizes = parent->sizes();
        const int index = parent->indexOf(area);
        parent->removeWidget(area);
        if (index >= 0 && index < static_cast<int>(sizes.size())) {
            sizes.erase(sizes.begin() + index);
            parent->setSizes(std::move(sizes));
        }
    }
    area->setVisible(false);
    area->setParent(nullptr);
    if (manager_) manager_->scheduleDelete(area);
    collapseSplitter(parent);
    relayoutTree();
}

void DockContainer::collapseSplitter(Splitter* splitter) {
    while (splitter && splitter != root_ && splitter->count() == 0) {
        auto* parent = dynamic_cast<Splitter*>(splitter->parent());
        if (parent) parent->removeWidget(splitter);
        scheduleDelete(splitter);
        splitter = parent;
    }
}

bool DockContainer::containsSplitter(const Splitter* splitter) const {
    if (!splitter) return false;
    auto visit = [&](auto&& self, const Splitter* node) -> bool {
        if (node == splitter) return true;
        for (Widget* child : node->children()) {
            if (auto* nested = dynamic_cast<Splitter*>(child); nested && self(self, nested)) return true;
        }
        return false;
    };
    return root_ && visit(visit, root_);
}

void DockContainer::setSplitterGripVisible(bool visible) {
    splitterGripVisible_ = visible;
    auto visit = [&](auto&& self, Splitter* node) -> void {
        node->setGripVisible(visible);
        for (Widget* child : node->children()) {
            if (auto* nested = dynamic_cast<Splitter*>(child)) self(self, nested);
        }
    };
    if (root_) visit(visit, root_);
}

DockAreaPlacement DockContainer::detachArea(DockArea* area) {
    DockAreaPlacement placement;
    if (!area) return placement;

    Splitter* parent = dynamic_cast<Splitter*>(area->parent());
    if (!parent) parent = root_;

    if (parent) {
        placement.splitter = parent;
        placement.index = parent->indexOf(area);
        placement.sizes = parent->sizes();
        parent->removeWidget(area);
        if (placement.index >= 0 && placement.index < static_cast<int>(placement.sizes.size())) {
            auto remaining = placement.sizes;
            remaining.erase(remaining.begin() + placement.index);
            parent->setSizes(std::move(remaining));
        }
    }
    area->setVisible(false);
    area->setParent(nullptr);

    // 只"摘"不塌陷：空壳（0 子项）才往上收
    Splitter* splitter = parent;
    while (splitter && splitter != root_ && splitter->count() == 0) {
        Splitter* upper = dynamic_cast<Splitter*>(splitter->parent());
        if (upper) upper->removeWidget(splitter);
        splitter->setParent(nullptr);
        if (manager_) manager_->scheduleDelete(splitter);
        splitter = upper;
    }
    relayoutTree();
    return placement;
}

void DockContainer::reattachArea(DockArea* area, const DockAreaPlacement& placement) {
    if (!area) return;

    if (placement.valid() && containsSplitter(placement.splitter)) {
        Splitter* splitter = placement.splitter;
        const int index = std::clamp(placement.index, 0, splitter->count());
        splitter->insertWidget(index, area);
        if (static_cast<int>(placement.sizes.size()) == splitter->count()) splitter->setSizes(placement.sizes);
        area->setVisible(true);
        relayoutTree();
        return;
    }

    root_->addWidget(area);
    area->setVisible(true);
    relayoutTree();
}

// 从根往下走的下标串。节点不在树里（浮着 / 已摘）返回空串 —— 根自己也是空串，
// 所以调用方要配合"这个节点确实在树里"来判断。
std::string DockContainer::nodePath(const Widget* node) const {
    if (!root_ || !node || node == root_) return std::string();
    std::vector<int> idx;
    const Widget* w = node;
    while (w && w != root_) {
        auto* sp = dynamic_cast<const Splitter*>(w->parent());
        if (!sp) return std::string();
        idx.push_back(sp->indexOf(w));
        w = sp;
    }
    if (w != root_) return std::string();
    std::string out;
    for (auto it = idx.rbegin(); it != idx.rend(); ++it) {
        if (!out.empty()) out.push_back('/');
        out += std::to_string(*it);
    }
    return out;
}

Splitter* DockContainer::splitterAt(const std::string& path) const {
    Splitter* cur = root_;
    if (!cur || path.empty()) return cur;
    size_t i = 0;
    while (cur && i < path.size()) {
        const size_t j = path.find('/', i);
        const std::string tok = path.substr(i, j == std::string::npos ? std::string::npos : j - i);
        const int k = std::atoi(tok.c_str());
        auto* sp = dynamic_cast<Splitter*>(cur->widgetAt(k));
        if (!sp) return nullptr;
        cur = sp;
        if (j == std::string::npos) break;
        i = j + 1;
    }
    return cur;
}

void DockContainer::relayoutTree() {
    if (!root_) return;
    root_->setGeometry(rect());
    root_->updateGeometry();
    root_->update();
    update();
}

Size DockContainer::sizeHint() const { return Size(dp(600), dp(400)); }

void DockContainer::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    if (root_) root_->setGeometry(rect());
}

// 空容器（所有面板都关了 / 被浮出去 / 被自动隐藏）时给一行提示。
// PipeUI 那边什么都没有，只剩一块死白；这里补个"能干什么"的说明，
// 顺带给拖放一个可见的落点（拖到这块上就是"放到中间"）。
void DockContainer::paint(Canvas& c) {
    if (!areas().empty()) return;
    const Theme& t = theme();
    c.fillRect(rect(), t.surface);
    FontSpec f;
    f.family = t.fontFamily;
    f.pointSize = t.fontNormal;
    c.setFont(f);
    c.drawText(Rect(0, 0, width(), height()), "把面板拖到这里，或从「视图」菜单重新打开",
               t.textDisabled, AlignHCenter | AlignVCenter | TextEllipsis);
}

// ---------------------------------------------------------------- 落点判定

bool DockContainer::dropTargetAt(const Point& pos, DockDropTarget* target, DockArea** hoverArea,
                                 DockArea* excludeArea, DockSides allowed) const {
    if (hoverArea) *hoverArea = nullptr;
    if (target) *target = DockDropTarget{};
    if (!target) return false;
    if (!rect().contains(pos)) return false;

    const std::vector<DockArea*> all = areas();

    DockArea* under = nullptr;
    for (DockArea* candidate : all) {
        if (!candidate) continue;
        // 源区域也要参与"指针在哪块区域上"的判定：拖自己那枚页签时，页签条上的
        // 插入光标与"并进这一组"都要照常出现（PipeUI 也是这么做的）。
        // 真正要挡的是"在自己这块区域的一侧切一刀"——那一步单独判 excludeArea。
        if (candidate->rectInContainer().contains(pos)) {
            under = candidate;
            break;
        }
    }
    const bool underIsCentral = under && manager_ && manager_->isCentralArea(under);
    if (hoverArea) *hoverArea = underIsCentral ? nullptr : under;

    const Rect host = rect();
    const DockCells outer = dockContainerCrossCells(host, dockDropMetric(dp(16), host));
    const DockSide outerSide = dockCellHit(outer, pos, allowed);

    Rect tabBarRect;
    if (!underIsCentral && under && under->titleBar()) {
        const Rect tbr = under->titleBar()->geometry();
        const Rect areaRect = under->rectInContainer();
        tabBarRect = Rect(areaRect.x + tbr.x, areaRect.y + tbr.y, tbr.w, tbr.h);
    }

    // ① 压在某枚页签上：插到它前/后
    if (!underIsCentral && !tabBarRect.isEmpty() && tabBarRect.contains(pos) &&
        dockSideAllowed(DockSide::Center, allowed)) {
        const Point local(pos.x - tabBarRect.x, pos.y - tabBarRect.y);
        const int index = under->titleBar()->tabAt(local);
        if (index >= 0) {
            const Rect tab = under->titleBar()->tabRect(index);
            const bool after = local.x >= tab.x + tab.w / 2;
            target->area = under;
            target->side = DockSide::Center;
            target->cell = tabBarRect;
            target->tabIndex = after ? index + 1 : index;
            return true;
        }
    }

    // ② 容器四边：贴着容器边新建一块
    if (outerSide != DockSide::None) {
        if (outerSide == DockSide::Center) {
            DockArea* only = nullptr;
            int visible = 0;
            for (DockArea* candidate : all) {
                ++visible;
                only = candidate;
            }
            if (visible == 1 && !(manager_ && manager_->isCentralArea(only)) && only != excludeArea) {
                target->area = only;
                target->side = DockSide::Center;
                target->cell = outer.forSide(DockSide::Center);
                return true;
            }
        } else {
            target->area = nullptr;
            target->side = outerSide;
            target->cell = outer.forSide(outerSide);
            return true;
        }
    }

    // ③ 区域十字：压中某一格就在这块区域的对应一侧切一刀。
    //    "在自己这块区域上一侧切一刀"没有意义（那等于原地不动），所以源区域跳过；
    //    但页签上的插入光标（上面 ①）对源区域照常有效 —— 那是组内调页序。
    if (under && !underIsCentral && under != excludeArea) {
        const Rect areaRect = under->rectInContainer();
        const DockCells cells = dockAreaCrossCells(areaRect, dockDropMetric(dp(16), areaRect));
        const DockSide side = dockCellHit(cells, pos, allowed);
        if (side != DockSide::None) {
            target->area = under;
            target->side = side;
            target->cell = cells.forSide(side);
            return true;
        }
    }

    // ④ 页签条空白处：并进这一组
    if (!underIsCentral && under && !tabBarRect.isEmpty() && tabBarRect.contains(pos) &&
        dockSideAllowed(DockSide::Center, allowed)) {
        target->area = under;
        target->side = DockSide::Center;
        target->cell = tabBarRect;
        return true;
    }

    return false;
}

void DockContainer::applyDrop(const DockDropTarget& target, DockWidget* dock, DockArea* source) {
    if (!dock || !target.valid()) return;

    if (target.side == DockSide::Center) {
        DockArea* dst = target.area;
        if (!dst) return;
        if (dst == source) {
            // 同组内调整页序
            const int from = source->indexOf(dock);
            if (from < 0 || target.tabIndex < 0) return;
            int to = target.tabIndex;
            if (to > from) --to;
            to = std::clamp(to, 0, source->count() - 1);
            if (to == from) return;
            source->removeDockWidget(dock, false);
            source->addDockWidget(dock, to);
            source->setCurrentIndex(source->indexOf(dock));
            return;
        }
        if (source) source->removeDockWidget(dock, false);
        dst->addDockWidget(dock, target.tabIndex);
        dst->setCurrentIndex(dst->indexOf(dock));
        return;
    }

    DockArea* ref = target.area;
    // "把唯一一块面板切到它自己旁边"没有意义：那本来就是它现在的位置
    if (ref && ref == source && source->count() == 1) return;

    if (source) source->removeDockWidget(dock, false);

    if (!ref) {
        addDockAreaAtEdge(target.side, dock);
        return;
    }
    // ref 可能已经被上面那步连带销毁（ref == source 且只剩它一块）—— 已提前挡掉
    addDockWidget(target.side, dock, ref);
}

void DockContainer::applyAreaDrop(const DockDropTarget& target, DockArea* area) {
    if (!target.valid() || !area || area == target.area) return;
    if (target.side == DockSide::Center && target.area) {
        DockArea* destination = target.area;
        const auto pages = area->docks();
        DockWidget* active = area->currentDock();
        int index = target.tabIndex < 0 ? destination->count() : target.tabIndex;
        area->takeDockWidgets();
        for (DockWidget* dock : pages) destination->addDockWidget(dock, index++);
        destination->setCurrentIndex(destination->indexOf(active));
        scheduleDelete(area);
    } else if (target.area) {
        placeAreaNear(target.side, target.area, area);
    } else {
        placeAreaAtEdge(target.side, area);
    }
    relayoutTree();
}

// ---------------------------------------------------------------- 预览

// 落点指示器的字形（照搬 PipeUI 的 DropIndicator：实心三角 / 十字 / 叠页签）。
// 这些都只是"几块多边形"，用 PathData 现搭一个填实，比在 Canvas 上拼线宽稳。
namespace {

void fillTriangle(Canvas& c, const PointF& a, const PointF& b, const PointF& d, const Color& col) {
    auto p = std::make_shared<PathData>();
    p->beginContour();
    p->addPoint(a.x, a.y);
    p->addPoint(b.x, b.y);
    p->addPoint(d.x, d.y);
    p->computeBounds(0);
    c.fillPath(p, Point(0, 0), col);
}

Color withAlpha(const Color& c, float a) {
    Color out = c;
    out.a = static_cast<uint8_t>(std::clamp(a, 0.f, 1.f) * 255.f + 0.5f);
    return out;
}

// 边上的三角：贴该边内缩 2px，len=clamp(thick*0.44,6,64)、halfW=clamp(len*0.60,4,40)
void drawEdgeArrow(Canvas& c, const Rect& r, const Color& color, DockSide side) {
    const float thick = static_cast<float>(std::min(r.w, r.h));
    const float len = std::clamp(thick * 0.44f, 6.f, 64.f);
    const float halfW = std::clamp(len * 0.60f, 4.f, 40.f);
    const float cx = static_cast<float>(r.x) + static_cast<float>(r.w) * 0.5f;
    const float cy = static_cast<float>(r.y) + static_cast<float>(r.h) * 0.5f;
    const float l = static_cast<float>(r.x);
    const float t = static_cast<float>(r.y);
    const float rt = static_cast<float>(r.x + r.w);
    const float bt = static_cast<float>(r.y + r.h);
    const Color solid = withAlpha(color, 0.45f);
    switch (side) {
    case DockSide::Left:
        fillTriangle(c, {l + 2, cy}, {l + 2 + len, cy - halfW}, {l + 2 + len, cy + halfW}, solid);
        break;
    case DockSide::Right:
        fillTriangle(c, {rt - 2, cy}, {rt - 2 - len, cy - halfW}, {rt - 2 - len, cy + halfW}, solid);
        break;
    case DockSide::Top:
        fillTriangle(c, {cx, t + 2}, {cx - halfW, t + 2 + len}, {cx + halfW, t + 2 + len}, solid);
        break;
    case DockSide::Bottom:
        fillTriangle(c, {cx, bt - 2}, {cx - halfW, bt - 2 - len}, {cx + halfW, bt - 2 - len}, solid);
        break;
    default:
        break;
    }
}

// 中央格：中心小方框 + 朝四外的四个三角（"并进这一组"的语义）
void drawCenterCross(const Widget* w, Canvas& c, const Rect& r, const Color& color) {
    const float shortSide = static_cast<float>(std::min(r.w, r.h));
    const float half = std::clamp(shortSide * 0.20f, 5.f, 80.f);
    const float len = std::clamp(shortSide * 0.24f, 5.f, 52.f);
    const float cx = static_cast<float>(r.x) + static_cast<float>(r.w) * 0.5f;
    const float cy = static_cast<float>(r.y) + static_cast<float>(r.h) * 0.5f;
    const int side2 = static_cast<int>(half * 2.f);
    const Rect core(static_cast<int>(cx - half), static_cast<int>(cy - half), std::max(1, side2), std::max(1, side2));

    c.fillRoundRect(core, w->dp(3), withAlpha(color, 0.16f));
    c.strokeRoundRect(core, w->dp(3), withAlpha(color, 0.40f), 1);

    const Color solid = withAlpha(color, 0.45f);
    fillTriangle(c, {cx, cy - half}, {cx - len, cy - half - len}, {cx + len, cy - half - len}, solid);
    fillTriangle(c, {cx, cy + half}, {cx - len, cy + half + len}, {cx + len, cy + half + len}, solid);
    fillTriangle(c, {cx - half, cy}, {cx - half - len, cy - len}, {cx - half - len, cy + len}, solid);
    fillTriangle(c, {cx + half, cy}, {cx + half + len, cy - len}, {cx + half + len, cy + len}, solid);
}

// 整组拖动落在中央：两层叠起来的页签 + 三条横线
void drawStackedPages(const Widget* host, Canvas& c, const Rect& r, const Color& color) {
    const float shortSide = static_cast<float>(std::min(r.w, r.h));
    const float w = std::clamp(shortSide * 0.46f, 16.f, 44.f);
    const float h = w * 0.76f;
    const float offset = std::max(3.f, w * 0.18f);
    const float cx = static_cast<float>(r.x) + static_cast<float>(r.w) * 0.5f;
    const float cy = static_cast<float>(r.y) + static_cast<float>(r.h) * 0.5f;
    const int iw = std::max(1, static_cast<int>(w + 0.5f));
    const int ih = std::max(1, static_cast<int>(h + 0.5f));
    const int off = static_cast<int>(offset + 0.5f);

    const Rect back(static_cast<int>(cx - w * 0.5f) + off, static_cast<int>(cy - h * 0.5f) - off, iw, ih);
    c.strokeRoundRect(back, host->dp(3), withAlpha(color, 0.35f), 1);
    const Rect front(static_cast<int>(cx - w * 0.5f), static_cast<int>(cy - h * 0.5f), iw, ih);
    c.strokeRoundRect(front, host->dp(3), withAlpha(color, 0.55f), 2);
    const int pad = std::max(1, static_cast<int>(w * 0.14f + 0.5f));
    for (int i = 1; i <= 3; ++i) {
        const int y = front.y + ih * i / 4;
        c.drawLine(Point(front.x + pad, y), Point(front.x + iw - pad, y), withAlpha(color, 0.40f), 1);
    }
}

}  // namespace

void DockContainer::paintDropPreview(Canvas& c, const DockDropTarget& target, DockArea* hoverArea, bool wholeArea,
                                     DockSides allowed) const {
    const Theme& t = theme();
    const Rect host = rect();
    const int metric = dockDropMetric(dp(16), host);
    const DockCells outer = dockContainerCrossCells(host, metric);
    const bool hasTarget = target.valid();

    // 一个落点格：没命中时是那一格本身，命中后直接"长大"成即将占用的那块
    // （区域级切 1/2、容器级切 1/3）。底色/描边/字形三档浓度照 PipeUI。
    auto paintCell = [&](const Rect& cell, DockSide side, bool lit, bool centerCell, const Rect& hostRect,
                         bool containerLevel, bool expand) {
        if (cell.isEmpty() || hostRect.isEmpty()) return;
        Rect box = cell;
        if (lit && expand) {
            const Rect occ = dockOccupancyRect(hostRect, side, containerLevel);
            if (!occ.isEmpty()) box = occ;
        }
        const Rect r(box.x + 1, box.y + 1, std::max(1, box.w - 2), std::max(1, box.h - 2));
        const Color base = lit ? t.accent : t.textSecondary;
        c.fillRoundRect(r, dp(4), withAlpha(base, lit ? 0.24f : 0.12f));
        c.strokeRoundRect(r, dp(4), withAlpha(base, lit ? 0.95f : 0.50f), lit ? 2 : 1);
        // 字形按"格子本身"的尺寸画，不按长大后的占用块：命中中央格时 box 会变成整块区域，
        // 拿它当字号基准会画出四个盖住半个面板的巨箭头（PipeUI 的字形尺寸只跟 metric 走）。
        const Color glyph = withAlpha(base, lit ? 0.90f : 0.52f);
        const Rect glyphRect = cell;
        if (centerCell) {
            if (wholeArea) drawStackedPages(this, c, glyphRect, glyph);
            else drawCenterCross(this, c, glyphRect, glyph);
        } else {
            drawEdgeArrow(c, glyphRect, glyph, side);
        }
    };

    const bool containerLevel = hasTarget && target.area == nullptr;

    // ① 容器四条约常驻：不放行的边不画（"禁止某一侧停靠"在视觉上的落点）。
    //    与 PipeUI 一样，指针只在区域内部时这四条约也是灰的，不铺满也不闪。
    for (DockSide s : {DockSide::Left, DockSide::Right, DockSide::Top, DockSide::Bottom}) {
        if (!dockSideAllowed(s, allowed)) continue;
        paintCell(outer.forSide(s), s, containerLevel && s == target.side, false, host, true, containerLevel);
    }
    if (containerLevel) return;

    DockArea* hostArea = (hasTarget && target.area) ? target.area : hoverArea;
    if (!hostArea) return;
    const Rect areaRect = hostArea->rectInContainer();
    const DockCells cells = dockAreaCrossCells(areaRect, dockDropMetric(dp(16), areaRect));

    // ② 落在页签上：只画一条 2px 插入光标（盖在最上层），不再铺十字。
    //    注意只在"真的压在页签条上、且算出了插入位"时才走这支：区域中央那格
    //    也是 Center 落点，但 tabIndex 为 -1，那种情况要交给下面的十字去点亮中央格。
    if (hasTarget && target.side == DockSide::Center && target.tabIndex >= 0) {
        DockTitleBar* tb = hostArea->titleBar();
        const int tabCount = hostArea->count();
        if (!tb || target.tabIndex < 0 || tabCount <= 0) return;
        const Rect tbr = tb->geometry();
        const Rect first = tb->tabRect(0);
        const Rect last = tb->tabRect(tabCount - 1);
        int xLocal = last.x + last.w;
        if (target.tabIndex < tabCount) xLocal = tb->tabRect(target.tabIndex).x;
        const int lo = first.x + 1;
        const int hi = last.x + last.w - 1;
        if (hi <= lo) return;
        const int x = areaRect.x + tbr.x + std::clamp(xLocal, lo, hi);
        const int y0 = areaRect.y + tbr.y + dp(2);
        const int y1 = areaRect.y + tbr.y + tbr.h - dp(2);
        c.drawLine(Point(x, y0), Point(x, y1), withAlpha(t.accent, 0.90f), std::max(2, dp(2)));
        return;
    }

    // ③ 指针所在区域的十字：四边格 + 中央格（命中格会长成占用块）
    for (DockSide s : {DockSide::Left, DockSide::Right, DockSide::Top, DockSide::Bottom}) {
        if (!dockSideAllowed(s, allowed)) continue;
        paintCell(cells.forSide(s), s, hasTarget && s == target.side, false, areaRect, false, true);
    }
    if (dockSideAllowed(DockSide::Center, allowed)) {
        paintCell(cells.center, DockSide::Center, hasTarget && target.side == DockSide::Center, true, areaRect, false,
                  true);
    }
}

// ---------------------------------------------------------------- 持久化（JSON）
//
// 快照用 JSON 写，节点只有两种，字段名直接对齐 PipeUI 的 saveLayout 语义：
//   {"type":"area","current":0,"docks":[{"id":"props","title":"属性"}]}
//   {"type":"split","orientation":"h","sizes":[310,520],"children":[ ... ]}
// 对外接口仍然是 std::string（JSON 文本），公共头不出现任何第三方类型。

std::string DockContainer::saveLayout() const {
    std::function<json(const Widget*)> save = [&](const Widget* node) -> json {
        if (!node) return nullptr;
        if (const auto* area = dynamic_cast<const DockArea*>(node)) {
            json docks = json::array();
            for (DockWidget* d : area->docks()) {
                if (!d) continue;
                json dj;
                dj["id"] = d->id().empty() ? d->title() : d->id();
                dj["title"] = d->title();
                docks.push_back(std::move(dj));
            }
            json j;
            j["type"] = "area";
            j["current"] = area->currentIndex();
            j["docks"] = std::move(docks);
            return j;
        }
        if (const auto* sp = dynamic_cast<const Splitter*>(node)) {
            json kids = json::array();
            for (int i = 0; i < sp->count(); ++i) {
                json k = save(sp->widgetAt(i));
                if (!k.isNull()) kids.push_back(std::move(k));
            }
            if (kids.empty() && node != root_) return nullptr;
            json sizes = json::array();
            for (int v : sp->sizes()) sizes.push_back(v);
            json j;
            j["type"] = "split";
            j["orientation"] = sp->orientation() == Splitter::Orientation::Horizontal ? "h" : "v";
            j["sizes"] = std::move(sizes);
            j["children"] = std::move(kids);
            return j;
        }
        return nullptr;
    };

    const json root = save(root_);
    if (root.isNull()) return std::string();
    return root.dump();
}
void DockContainer::scheduleDelete(Widget* w) {
    if (!w) return;
    if (manager_) {
        manager_->scheduleDelete(w);
        return;
    }
    w->setVisible(false);
    // 没有管理器时没人收尸：挂到容器上，随容器一起销毁（不泄漏，也不早删）
    w->setParent(this);
}

bool DockContainer::restoreLayout(const std::string& data) {
    if (data.empty()) return false;
    const json j = json::parse(data, false);
    if (j.isDiscarded() || !j.isObject()) return false;
    const std::string rootType = j["type"].get<std::string>();
    if (rootType != "area" && rootType != "split") return false;

    // 1) 先把面板从旧区域里摘出来（对象、内容都不动），再整棵树销毁
    const std::vector<DockArea*> old = areas();
    for (DockArea* a : old) a->takeDockWidgets();

    if (root_) {
        root_->setVisible(false);
        root_->setParent(nullptr);
        scheduleDelete(root_);
        root_ = nullptr;
    }
    root_ = makeSplitter(Splitter::Orientation::Horizontal, this, splitterGripVisible_);
    addChild(root_);

    // 2) 按 JSON 递归重建
    std::function<Widget*(const json&)> build = [&](const json& node) -> Widget* {
        if (!node.isObject()) return nullptr;
        const std::string type = node["type"].get<std::string>();
        if (type == "area") {
            DockArea* area = createArea();
            int active = 0;
            int position = 0;
            const int savedIndex = node["current"].get<int>();
            for (const json& entry : node["docks"]) {
                if (DockWidget* dock = manager_ ? manager_->dockWidget(entry["id"].asString()) : nullptr) {
                    if (position <= savedIndex) active = area->count();
                    area->addDockWidget(dock);
                }
                ++position;
            }
            if (area->count() == 0) {
                area->setParent(nullptr);
                scheduleDelete(area);
                return nullptr;
            }
            area->setCurrentIndex(active);
            return area;
        }
        if (type == "split") {
            const bool vertical = node.contains("orientation") && node["orientation"].get<std::string>() == "v";
            auto* sp = makeSplitter(
                vertical ? Splitter::Orientation::Vertical : Splitter::Orientation::Horizontal, this, splitterGripVisible_);
            std::vector<int> sizes;
            const auto& children = node["children"];
            const auto& savedSizes = node["sizes"];
            for (size_t i = 0; i < children.size(); ++i) {
                if (Widget* child = build(children[i])) {
                    sp->addWidget(child);
                    if (savedSizes[i].isNumber()) sizes.push_back(savedSizes[i].get<int>());
                }
            }
            if (static_cast<int>(sizes.size()) == sp->count() && sp->count() > 0) sp->setSizes(sizes);
            if (sp->count() == 0) {
                sp->setParent(nullptr);
                scheduleDelete(sp);
                return nullptr;
            }
            return sp;
        }
        return nullptr;
    };

    Widget* built = build(j);
    if (!built) {
        relayoutTree();
        return true;
    }

    if (auto* sp = dynamic_cast<Splitter*>(built)) {
        root_->setParent(nullptr);
        scheduleDelete(root_);
        root_ = sp;
        root_->setParent(this);
    } else {
        root_->addWidget(built);
    }

    // 3) 没进布局的面板（id 变了、保存后新增的）统一收起
    if (manager_) {
        for (DockWidget* d : manager_->dockWidgets()) {
            if (d && !d->area()) d->setVisible(false);
        }
    }

    relayoutTree();
    return true;
}
}  // namespace nui


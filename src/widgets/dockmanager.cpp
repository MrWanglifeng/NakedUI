#include "nakedui/widgets/dockmanager.h"

#include "nakedui/application.h"
#include "nakedui/canvas.h"
#include "nakedui/visual.h"
#include "nakedui/widgets/dockarea.h"
#include "nakedui/widgets/dockautohide.h"
#include "nakedui/widgets/dockcontainer.h"
#include "nakedui/widgets/dockwidget.h"
#include "nakedui/widgets/menu.h"
#include "nakedui/widgets/splitter.h"
#include "nakedui/window.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>

// 布局快照用 JSON（本库自带的极简实现：src/core/json.h）。
// 只在本文件与 dockcontainer.cpp 里出现，公共头不带任何第三方类型。
#include "core/json.h"
#include "platform/platform.h"

namespace nui {

namespace {


constexpr int kBarExtent = 28;

// 落点预览：铺满容器，画十字五格（不接收输入）
class DockDropPreview : public Widget {
public:
    DockDropPreview(DockManager* manager, const DockDropTarget& target, DockArea* hover, bool wholeArea,
                    DockSides allowed)
        : Widget(nullptr), manager_(manager), target_(target), hover_(hover), whole_(wholeArea), allowed_(allowed) {
        setCursor(CursorShape::Arrow);
    }
    void paint(Canvas& c) override {
        if (manager_ && manager_->container()) {
            manager_->container()->paintDropPreview(c, target_, hover_, whole_, allowed_);
        }
    }
    // 落点每帧都在变：预览层必须能被喂新状态（早先只在创建时拿一次，
    // 结果整层永远按"没有落点"画，实际什么都没显示）。
    void setState(const DockDropTarget& target, DockArea* hover, bool wholeArea) {
        target_ = target;
        hover_ = hover;
        whole_ = wholeArea;
        update();
    }

private:
    DockManager* manager_ = nullptr;
    DockDropTarget target_;
    DockArea* hover_ = nullptr;
    bool whole_ = false;
    DockSides allowed_ = DockSidesAll;
};

// 浮窗：无边框，子控件（DockArea）铺满客户区
class DockFloatWindow : public Window {
public:
    DockFloatWindow() { setFrameless(true); }

    void resizeEvent(const Size& oldSize) override {
        Window::resizeEvent(oldSize);
        for (Widget* k : children()) {
            if (k) k->setGeometry(rect());
        }
    }
};

std::string modeName(DockManager::ViewMode m) {
    switch (m) {
    case DockManager::ViewMode::Floating:
        return "floating";
    case DockManager::ViewMode::AutoHidden:
        return "autohidden";
    default:
        return "docked";
    }
}

const char* sideName(DockSide s) {
    switch (s) {
    case DockSide::Left:
        return "left";
    case DockSide::Top:
        return "top";
    case DockSide::Bottom:
        return "bottom";
    default:
        return "right";
    }
}

// 持久化主键：空 id 退回标题（和 PipeUI 一致）
std::string dockId(const DockWidget* d) {
    if (!d) return std::string();
    return d->id().empty() ? d->title() : d->id();
}

}  // namespace

DockManager::DockManager(Widget* parent) : Widget(parent) {
    setCursor(CursorShape::Arrow);
    container_ = new DockContainer(this, this);
    addChild(container_);

    for (DockSide s : {DockSide::Left, DockSide::Right, DockSide::Top, DockSide::Bottom}) {
        auto* bar = new DockAutoHideBar(this, s, this);
        addChild(bar);
        bar->activated.connect([this](DockWidget* d) {
            if (!d) return;
            // 再点一次同一块：收起
            if (flyout_ && flyout_->dock() == d) {
                closeAutoHideFlyout();
                return;
            }
            openAutoHideFlyout(d);
        });
        bars_.push_back(bar);
    }
}

DockManager::~DockManager() = default;

// ---------------------------------------------------------------- 面板

DockWidget* DockManager::addDockWidget(DockSide side, DockWidget* dock, DockArea* ref) {
    if (!dock) return nullptr;
    if (std::find(docks_.begin(), docks_.end(), dock) == docks_.end()) docks_.push_back(dock);

    if (dock->parent() != this && !dock->parent()) addChild(dock);

    DockArea* area = container_->addDockWidget(side, dock, ref);
    modes_[dock] = ViewMode::Docked;
    dock->setVisible(true);
    if (area) dock->setGeometry(area->contentRect());
    layoutBars();
    update();
    return dock;
}

void DockManager::removeDockWidget(DockWidget* dock, bool destroy) {
    if (!dock) return;

    // 浮出：先把浮窗收掉
    if (ViewMode m = viewMode(dock); m == ViewMode::Floating) {
        DockArea* area = dock->area();
        if (area) {
            if (auto it = floatWindows_.find(area); it != floatWindows_.end()) {
                Window* w = it->second;
                floatWindows_.erase(it);
                if (w) {
                    w->hide();
                    scheduleDelete(w);
                }
            }
        }
    } else if (m == ViewMode::AutoHidden) {
        for (DockAutoHideBar* bar : bars_) bar->removeDock(dock);
    }

    if (DockArea* area = dock->area()) area->removeDockWidget(dock, destroy);
    dock->setVisible(false);
    modes_.erase(dock);

    if (destroy) {
        docks_.erase(std::remove(docks_.begin(), docks_.end(), dock), docks_.end());
        scheduleDelete(dock);
    }
    layoutBars();
    update();
}

void DockManager::restoreDockWidget(DockWidget* dock) {
    if (!dock) return;
    if (std::find(docks_.begin(), docks_.end(), dock) == docks_.end()) docks_.push_back(dock);
    dock->setVisible(true);
    modes_[dock] = ViewMode::Docked;

    if (!dock->area()) {
        // 原位还在就按原位插回去，否则并到第一块区域 / 新建一块
        if (auto it = placements_.find(dock); it != placements_.end() && it->second.valid()) {
            container_->addDockWidget(DockSide::Center, dock, nullptr);
            placements_.erase(it);
        } else {
            container_->addDockWidget(DockSide::Center, dock, nullptr);
        }
    }
    layoutBars();
    update();
}

DockWidget* DockManager::dockWidget(const std::string& id) const {
    if (id.empty()) return nullptr;
    for (DockWidget* d : docks_) {
        if (d && (d->id() == id || (d->id().empty() && d->title() == id))) return d;
    }
    return nullptr;
}

DockWidget* DockManager::dockWidgetByTitle(const std::string& title) const {
    for (DockWidget* d : docks_) {
        if (d && d->title() == title) return d;
    }
    return nullptr;
}

DockArea* DockManager::dockAreaAt(const Point& globalPos) const {
    if (!container_) return nullptr;
    const Point local = container_->mapFromGlobal(globalPos);
    return container_->areaAt(local);
}

// ---------------------------------------------------------------- 中央区

void DockManager::setCentralWidget(Widget* w) {
    if (!container_) {
        central_ = w;
        return;
    }
    if (!w) {
        // 摘掉工作区：把中央面板改回普通面板（它的位置、大小都留着）
        if (DockWidget* d = dockWidget(DockManager::CentralDockId)) {
            d->setFeatures(DockFeature::Closable | DockFeature::Movable | DockFeature::Floatable |
                           DockFeature::AutoHideable);
        }
        central_ = nullptr;
        return;
    }

    central_ = w;

    // 中央工作区是**一枚普通 DockWidget**，只是 id 固定、能力位被钉住：
    // 这样布局快照、区域重建、页签顺序全都天然覆盖到它，不需要额外通路。
    DockWidget* dock = dockWidget(DockManager::CentralDockId);
    if (!dock) {
        dock = new DockWidget(DockManager::CentralDockId, "工作区");
        dock->setFeatures(static_cast<DockFeatures>(DockFeature::Closable));   // 只能关，不能拖、不能浮、不能收
        if (DockArea* area = container_->firstArea()) {
            area->addDockWidget(dock);
            area->setCurrentIndex(area->indexOf(dock));
        } else {
            container_->addDockWidget(DockSide::Center, dock, nullptr);
        }
        if (std::find(docks_.begin(), docks_.end(), dock) == docks_.end()) docks_.push_back(dock);
        modes_[dock] = ViewMode::Docked;
        dock->setVisible(true);
    }
    if (dock->content() != w) dock->setContent(w);
    applyCentralState();
    layoutBars();
    update();
}

// 中央块的"钉住"全在这一处下发：
//   1) 能力位只留 Closable —— 拖不起来、双击不浮出、也收不进侧边条；
//   2) 标题带上的浮动 / 自动隐藏键随能力位一起消失（PipeUI 的做法）；
//   3) 内容区本来就是贴满的（DockArea::contentRect 不含内边距），这里不用额外处理。
void DockManager::applyCentralState() {
    if (!central_) return;
    DockWidget* dock = dockWidget(DockManager::CentralDockId);
    if (!dock) return;
    dock->setFeatures(static_cast<DockFeatures>(DockFeature::Closable));
    dock->setAllowedSides(DockSidesAll);
    dock->update();
    if (DockArea* area = dock->area()) area->update();
}

bool DockManager::isCentralArea(const DockArea* area) const {
    if (!area || !central_) return false;
    for (DockWidget* d : area->docks()) {
        if (d && d->content() == central_) return true;
    }
    return false;
}

// ---------------------------------------------------------------- 视图模式

DockManager::ViewMode DockManager::viewMode(const DockWidget* dock) const {
    if (!dock) return ViewMode::Docked;
    const auto it = modes_.find(const_cast<DockWidget*>(dock));
    return it == modes_.end() ? ViewMode::Docked : it->second;
}

bool DockManager::isFloating(const DockWidget* dock) const { return viewMode(dock) == ViewMode::Floating; }

bool DockManager::isAutoHidden(const DockWidget* dock) const { return viewMode(dock) == ViewMode::AutoHidden; }

bool DockManager::isManagedOutsideContainer(const DockArea* area) const {
    if (!area) return false;
    if (!area->isVisible()) return true;
    return area->window() != window();
}

void DockManager::setViewMode(DockWidget* dock, ViewMode mode) {
    if (!dock) return;
    const ViewMode cur = viewMode(dock);
    if (cur == mode) return;
    if (mode == ViewMode::Floating) setDockWidgetFloating(dock, true);
    else if (mode == ViewMode::AutoHidden) setDockWidgetAutoHidden(dock, true);
    else {
        if (cur == ViewMode::Floating) setDockWidgetFloating(dock, false);
        else if (cur == ViewMode::AutoHidden) setDockWidgetAutoHidden(dock, false);
    }
}

// 把面板单独拆成一块区域（同组还有别的面板时，浮出的只是它自己）
DockArea* DockManager::takeAreaFor(DockWidget* dock) {
    DockArea* area = dock->area();
    if (!area) return nullptr;
    if (area->count() == 1) return area;

    DockArea* solo = container_->makeArea(nullptr);
    solo->addDockWidget(dock);   // addDockWidget 会把它从原区域摘掉
    return solo;
}

void DockManager::setDockWidgetFloating(DockWidget* dock, bool on) {
    if (!dock) return;
    // 中央工作区钉在中间：不许浮出（PipeUI 在 floatDockArea 里挡的是同一条）
    if (on && isCentralArea(dock->area())) return;
    if (on) {
        if (viewMode(dock) == ViewMode::Floating) return;
        if (viewMode(dock) == ViewMode::AutoHidden) setDockWidgetAutoHidden(dock, false);

        // 记下参照区域在原分割器里的位置：多页签场景下 solo 是新建的、根本没入树，
        // 直接 detach 只能拿到 index=-1，停回时会被夹到最前。先把它临时插到参照区域后面再摘。
        DockArea* refArea = dock->area();
        auto* refParent = refArea ? dynamic_cast<Splitter*>(refArea->parent()) : nullptr;
        const int refIndex = refParent ? refParent->indexOf(refArea) : -1;

        DockArea* solo = takeAreaFor(dock);
        if (!solo) return;
        if (refParent && solo != refArea) {
            refParent->insertWidget(std::clamp(refIndex + 1, 0, refParent->count()), solo);
            solo->setVisible(true);
        }
        DockAreaPlacement placement = container_->detachArea(solo);
        placements_[dock] = placement;
        // 记下"它原来在哪一格"：路径以父分割器为锚，重启后还能找回同一格
        FloatOrigin origin;
        if (refParent) {
            origin.path = container_->nodePath(refParent);
            const int at = refParent->indexOf(solo);
            origin.index = at >= 0 ? at : (refIndex >= 0 ? refIndex + 1 : -1);
            origin.sizes = refParent->sizes();
        }
        floatOrigin_[solo] = origin;

        const Point cursor = window() ? window()->mapFromGlobal(Point(0, 0)) : Point(0, 0);
        (void)cursor;
        // 浮窗落在松手的地方（拖出窗外的场景）；用菜单/按钮浮出时还是老样子，
        // 落在主窗口左上再偏一点，避免完全盖住原位置。
        Point floatPos(120, 80);
        if (hasFloatDropPos_) {
            // 拖拽脱出：位置已经算成"光标 - 抓取点"，即窗口左上角，不再偏移
            floatPos = floatDropExact_ ? floatDropPos_
                                       : Point(floatDropPos_.x - dp(60), floatDropPos_.y - dp(16));
            hasFloatDropPos_ = false;
            floatDropExact_ = false;
        } else if (Window* host = window()) {
            const Rect hr = host->geometry();
            floatPos = Point(hr.x + dp(120), hr.y + dp(80));
        }
        floatArea(solo, floatPos);
        modes_[dock] = ViewMode::Floating;
        layoutBars();
        update();
        return;
    }

    // 停回来
    DockArea* area = dock->area();
    if (!area) return;
    if (auto it = floatWindows_.find(area); it != floatWindows_.end()) {
        Window* w = it->second;
        floatWindows_.erase(it);
        area->setParent(container_);
        if (w) {
            w->hide();
            scheduleDelete(w);
        }
    }
    DockAreaPlacement placement;
    if (auto it = placements_.find(dock); it != placements_.end()) placement = it->second;
    container_->reattachArea(area, placement);
    placements_.erase(dock);
    modes_[dock] = ViewMode::Docked;
    dock->setVisible(true);
    layoutBars();
    update();
}

void DockManager::setDockWidgetAutoHidden(DockWidget* dock, bool on) {
    setDockWidgetAutoHidden(dock, on, DockSide::None);
}

void DockManager::setDockWidgetAutoHidden(DockWidget* dock, bool on, DockSide side) {
    if (!dock) return;
    if (on) {
        // 中央工作区不收（PipeUI：toggleAutoHideDockArea 里挡的就是这一条）
        if (isCentralArea(dock->area())) return;
        if (viewMode(dock) == ViewMode::AutoHidden) return;
        if (viewMode(dock) == ViewMode::Floating) setDockWidgetFloating(dock, false);

        // 恢复布局时面板还没进树：先给它造一块壳，收进侧栏之后再谈收回原位
        DockArea* area = dock->area();
        if (!area) {
            area = container_->makeArea(dock);
            if (!area) return;
        } else if (area->count() > 1) {
            // 同组还有别的面板：只收走这一块，剩下的留在原区域里
            if (DockArea* solo = takeAreaFor(dock)) area = solo;
        }

        if (side == DockSide::None) {
            // 按区域在容器里的位置判断收进哪条边
            const Rect ar = area->rectInContainer();
            const Rect cr = container_->rect();
            side = DockSide::Right;
            const int dl = ar.x - cr.x;
            const int dr = cr.x + cr.w - (ar.x + ar.w);
            const int dt = ar.y - cr.y;
            const int db = cr.y + cr.h - (ar.y + ar.h);
            const int m = std::min(std::min(dl, dr), std::min(dt, db));
            if (m == dl) side = DockSide::Left;
            else if (m == dr) side = DockSide::Right;
            else if (m == dt) side = DockSide::Top;
            else side = DockSide::Bottom;
        }

        // 原位先记下来：收回时按它插回（区域这块由容器负责）
        if (area->parent() == container_) placements_[dock] = container_->detachArea(area);
        else area->setParent(nullptr);
        area->setVisible(false);

        dock->setVisible(false);
        // 区域只剩这一块时直接回收（侧栏里不需要空壳）
        if (area->count() <= 1) {
            area->takeDockWidgets();
            scheduleDelete(area);
        }

        DockAutoHideBar* bar = nullptr;
        for (DockAutoHideBar* b : bars_) {
            if (b->side() == side) bar = b;
        }
        if (bar) bar->addDock(dock);
        modes_[dock] = ViewMode::AutoHidden;
        homeSide_[dock] = side;
        hiddenOrder_[dock] = std::to_string(hiddenOrder_.size());
        layoutBars();
        update();
        return;
    }

    // 取消自动隐藏：停回容器（优先用记下的原位）
    for (DockAutoHideBar* b : bars_) b->removeDock(dock);
    if (flyout_ && flyout_->dock() == dock) closeAutoHideFlyout();
    modes_[dock] = ViewMode::Docked;
    dock->setVisible(true);
    DockAreaPlacement placement;
    if (auto it = placements_.find(dock); it != placements_.end()) placement = it->second;
    if (placement.valid() && placement.splitter) {
        DockArea* area = container_->makeArea(dock);
        container_->reattachArea(area, placement);
    } else if (auto it = homeSide_.find(dock); it != homeSide_.end() && it->second != DockSide::None) {
        // 没有原位（恢复布局后常见）：回到它原来在的那条边，比一律塞到右边更接近用户记忆
        container_->addDockWidget(it->second, dock, nullptr);
    } else {
        container_->addDockWidget(DockSide::Right, dock, nullptr);
    }
    placements_.erase(dock);
    layoutBars();
    update();
}
void DockManager::floatArea(DockArea* area, const Point& globalTopLeft) {
    if (!area) return;
    auto* w = new DockFloatWindow();
    w->setTitle(area->currentDock() ? area->currentDock()->title() : std::string("浮动面板"));
    area->setParent(w);
    const Size hint = area->sizeHint();
    int ww = std::max(dp(320), hint.w);
    int wh = std::max(dp(240), hint.h);
    if (hasPendingFloatSize_) {
        // 拖拽起手：尺寸沿用面板当前大小，避免"先跳一下再跟手"
        ww = std::max(dp(180), pendingFloatSize_.w);
        wh = std::max(dp(120), pendingFloatSize_.h);
        hasPendingFloatSize_ = false;
    }
    w->setGeometry(Rect(globalTopLeft.x, globalTopLeft.y, ww, wh));
    area->setGeometry(Rect(0, 0, ww, wh));
    // detachArea 为了防"幽灵绘制"把区域藏了；换宿主后必须重新露出来，否则浮窗里只有背景
    area->setVisible(true);
    // 用户按 Alt+F4 / 系统关闭：先把自己的区域停回主容器，再让窗口走销毁流程。
    // 这条路代替了原来"每帧 animate 里轮询 isShown()"的做法（轮询仍在，只当兜底）。
    w->aboutToClose.connect([this, area]() { dockAreaBack(area); });
    w->show();
    floatWindows_[area] = w;
}

void DockManager::dockAreaBack(DockArea* area) {
    if (!area) return;
    area->setParent(container_);
    // 停回原位：优先用浮出时抓的 placement（同一会话内指针还有效），
    // 其次用树路径（快照恢复出来的浮窗走这条），最后才退到"并到根分割器末尾"。
    DockAreaPlacement placement;
    for (DockWidget* d : area->docks()) {
        auto it = placements_.find(d);
        if (it != placements_.end() && it->second.valid()) {
            placement = it->second;
            placements_.erase(it);
            break;
        }
    }
    if (!placement.valid()) {
        auto fit = floatOrigin_.find(area);
        if (fit != floatOrigin_.end() && container_) {
            Splitter* sp = container_->splitterAt(fit->second.path);
            if (sp) {
                placement.splitter = sp;
                placement.index = fit->second.index;
                placement.sizes = fit->second.sizes;
            }
        }
    }
    floatOrigin_.erase(area);
    container_->reattachArea(area, placement);
    for (auto it = floatWindows_.begin(); it != floatWindows_.end();) {
        if (it->first == area) it = floatWindows_.erase(it);
        else ++it;
    }
}

// 按"一组页签"整体浮出（恢复快照用；单面板也走它）。
// 与 setDockWidgetFloating 的差别只有一个：一组面板落在同一个浮窗里，
// 而且坐标/当前页直接按快照给，不再用"主窗左上再偏 120,80"那套默认值。
void DockManager::floatGroup(const std::vector<DockWidget*>& group, const Rect& globalRect, int active) {
    if (!container_ || group.empty()) return;

    DockArea* area = container_->makeArea(group.front());
    if (!area) return;
    for (size_t i = 1; i < group.size(); ++i) {
        if (group[i]) area->addDockWidget(group[i]);
    }
    area->setCurrentIndex(active);

    for (DockWidget* d : group) {
        if (!d) continue;
        modes_[d] = ViewMode::Floating;
        d->setVisible(true);
    }

    floatArea(area, Point(globalRect.x, globalRect.y));
    if (Window* win = floatWindows_[area]) {
        win->setGeometry(globalRect);
        area->setGeometry(Rect(0, 0, globalRect.w, globalRect.h));
    }
    // 快照里带回来的原位（restoreState 已写进 placements_）：转成树路径存一份，
    // 这样"恢复快照 → 关掉浮窗"也能停回原来那一格，而不是掉到根末尾。
    auto pit = placements_.find(group.front());
    if (pit != placements_.end() && pit->second.valid()) {
        FloatOrigin o;
        o.path = container_->nodePath(pit->second.splitter);
        o.index = pit->second.index;
        o.sizes = pit->second.sizes;
        floatOrigin_[area] = o;
    }
}

// ---------------------------------------------------------------- 自动隐藏弹出

void DockManager::openAutoHideFlyout(DockWidget* dock) {
    if (!dock) return;
    closeAutoHideFlyout();

    DockSide side = DockSide::Left;
    for (DockAutoHideBar* b : bars_) {
        if (b->hasDock(dock)) side = b->side();
    }
    auto* fly = new DockFlyout(this, side, dock);
    DockAutoHideBar* bar = nullptr;
    for (DockAutoHideBar* b : bars_) {
        if (b->side() == side) bar = b;
    }
    const Rect barRect = bar ? bar->geometry() : Rect(0, 0, dp(kBarExtent), height());
    fly->open(rect(), barRect);
    if (Window* w = window()) {
        w->addOverlay(fly, Window::OverlayPolicy::DismissOnOutsideClick);
    }
    flyout_ = fly;
    dock->setVisible(true);
}

void DockManager::closeAutoHideFlyout() {
    if (!flyout_) return;
    DockFlyout* fly = flyout_;
    flyout_ = nullptr;
    fly->close();
    if (DockWidget* d = fly->dock()) {
        if (viewMode(d) == ViewMode::AutoHidden) d->setVisible(false);
    }
}

// ---------------------------------------------------------------- 布局

void DockManager::layoutBars() {
    Rect r = rect();
    int left = 0, right = 0, top = 0, bottom = 0;
    bool anyLeft = false, anyRight = false, anyTop = false, anyBottom = false;
    for (DockAutoHideBar* b : bars_) {
        if (!b) continue;
        const bool on = b->isVisible();
        switch (b->side()) {
        case DockSide::Left:
            anyLeft = on;
            break;
        case DockSide::Right:
            anyRight = on;
            break;
        case DockSide::Top:
            anyTop = on;
            break;
        default:
            anyBottom = on;
            break;
        }
    }
    if (anyLeft) left = dp(kBarExtent);
    if (anyRight) right = dp(kBarExtent);
    if (anyTop) top = dp(kBarExtent);
    if (anyBottom) bottom = dp(kBarExtent);

    if (container_) {
        container_->setGeometry(Rect(r.x + left, r.y + top, std::max(0, r.w - left - right),
                                     std::max(0, r.h - top - bottom)));
    }
    for (DockAutoHideBar* b : bars_) {
        if (!b) continue;
        const int e = b->extent();
        switch (b->side()) {
        case DockSide::Left:
            b->setGeometry(Rect(r.x, r.y + top, e, std::max(0, r.h - top - bottom)));
            break;
        case DockSide::Right:
            b->setGeometry(Rect(r.x + r.w - e, r.y + top, e, std::max(0, r.h - top - bottom)));
            break;
        case DockSide::Top:
            b->setGeometry(Rect(r.x + left, r.y, std::max(0, r.w - left - right), e));
            break;
        default:
            b->setGeometry(Rect(r.x + left, r.y + r.h - e, std::max(0, r.w - left - right), e));
            break;
        }
    }
}

Size DockManager::sizeHint() const { return Size(dp(800), dp(520)); }

void DockManager::paint(Canvas& c) { c.fillRect(rect(), theme().windowBackground); }

void DockManager::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    layoutBars();
}

void DockManager::scheduleDelete(Widget* w) {
    if (!w) return;
    pendingDelete_.push_back(w);
    setAnimated(true);
}

bool DockManager::animate(double dtMs) {
    (void)dtMs;
    bool busy = false;

    // 浮窗被用户关掉（Alt+F4 / 系统菜单）：把区域停回容器，别让面板跟着窗口一起消失
    for (auto it = floatWindows_.begin(); it != floatWindows_.end();) {
        Window* w = it->second;
        DockArea* area = it->first;
        if (!w || !w->isShown()) {
            it = floatWindows_.erase(it);
            if (area) {
                area->setParent(container_);
                container_->reattachArea(area, DockAreaPlacement{});
                for (DockWidget* d : area->docks()) {
                    if (d) modes_[d] = ViewMode::Docked;
                }
            }
            if (w) pendingDelete_.push_back(w);
            busy = true;
            continue;
        }
        ++it;
    }

    if (!pendingDelete_.empty()) {
        std::vector<Widget*> doomed;
        doomed.swap(pendingDelete_);
        for (Widget* w : doomed) delete w;
        busy = true;
    }

    if (!busy) setAnimated(false);
    return busy;
}

// ---------------------------------------------------------------- 拖拽

bool DockManager::beginDockDrag(DockWidget* dock, const Point& globalPos) {
    if (!dock || !container_) return false;
    if (!dock->hasFeature(DockFeature::Movable)) return false;
    // 工作区那一组里的任何页签都不许拖走（PipeUI startDockDrag 的同一条守卫）
    if (isCentralArea(dock->area())) return false;
    // 已经在独立浮窗里的面板不参与"停靠拖拽"：那趟拖拽只会画落点框、窗口原地不动，
    // 用户会以为拖不动。它该被当成窗口移动 —— 由标题带交给系统去搬
    // （PipeUI startDockDrag 里 `if (_floating.contains(dock)) return false;` 那条）。
    DockArea* area = dock->area();
    if (!area) return false;
    Window* host = window();
    if (!host) return false;
    if (area->window() && area->window() != container_->window()) return false;

    cancelDockDrag();

    dragging_ = dock;
    dragSourceArea_ = area;
    dragOriginArea_ = area;
    dragOriginIndex_ = area->indexOf(dock);
    dragStartGlobal_ = globalPos;
    dragHost_ = host;
    // 起手**不脱窗**：PipeUI 的 updateDockDrag 先看"指针还在不在源页签带上"，
    // 在带上只做页签重排提示，离开才 detachToFloatingWindow。
    dragWindow_ = nullptr;
    dragArea_ = nullptr;
    dragOwnsWindow_ = false;
    dragWindowHidden_ = false;
    dragPollTicks_ = 0;
    dragAnchor_ = Point(dp(80), dp(24));   // PipeUI 的 _dragWindowAnchor 初值 (80,24)

    // 落点预览挂主窗，跟着指针显隐
    preview_ = new DockDropPreview(this, DockDropTarget{}, nullptr, false, dock->allowedSides());
    const Point c0 = host->mapFromGlobal(container_->mapToGlobal(Point(0, 0)));
    preview_->setGeometry(Rect(c0.x, c0.y, container_->width(), container_->height()));
    host->addOverlay(preview_, Window::OverlayPolicy::InputTransparent);
    preview_->setVisible(false);

    updateDockDrag(globalPos);
    return true;
}

// 已经在独立浮窗里的面板：拖页签带 = 拖着整扇浮窗走（PipeUI 的「拖标题带」）。
// 走的是同一套拖拽状态，只把 dragWindow_ 指到那扇现成的窗、dragAnchor_ 按按下点算，
// 于是 update/refresh/end 三支全部复用；松手压在主容器上就停回去（PipeUI commitFloatingDrop）。
bool DockManager::beginFloatingWindowMove(DockWidget* dock, const Point& globalPos) {
    if (!dock || !container_) return false;
    DockArea* area = dock->area();
    if (!area) return false;
    auto it = floatWindows_.find(area);
    if (it == floatWindows_.end() || !it->second) return false;
    Window* host = window();
    if (!host) return false;
    cancelDockDrag();

    dragging_ = dock;
    dragSourceArea_ = nullptr;      // 源区域不参与"页签重排"，它整块都在跟着走
    dragOriginArea_ = nullptr;
    dragOriginIndex_ = -1;
    dragStartGlobal_ = globalPos;
    dragHost_ = host;
    dragWindow_ = it->second;
    dragArea_ = area;
    dragOwnsWindow_ = false;
    dragFromFloat_ = true;
    dragWindowHidden_ = false;
    dragPollTicks_ = 0;
    // 光标在窗口里的位置原样当抓取点：按下那一刻窗口不动，不会窜
    const Rect g = dragWindow_->geometry();
    dragAnchor_ = Point(std::max(dp(8), globalPos.x - g.x), std::max(dp(8), globalPos.y - g.y));

    preview_ = new DockDropPreview(this, DockDropTarget{}, nullptr, false, dock->allowedSides());
    const Point c0 = host->mapFromGlobal(container_->mapToGlobal(Point(0, 0)));
    preview_->setGeometry(Rect(c0.x, c0.y, container_->width(), container_->height()));
    host->addOverlay(preview_, Window::OverlayPolicy::InputTransparent);
    preview_->setVisible(false);

    // 浮窗本身压在指针底下，鼠标消息不会回到这里：跟手与松手都靠轮询
    startDragPolling();
    updateDockDrag(globalPos);
    return true;
}

// ------------------------------------------------------------------ 起手带
// 指针是否还压在"源区域"的页签带上。只有还在带上才允许"不脱窗"，
// 一旦离开就立刻脱出（PipeUI isOverSourceTitleBar 的同一套判定）。
bool DockManager::isOverSourceTitleBar(const Point& globalPos) const {
    if (!dragging_ || !dragSourceArea_ || !container_) return false;
    DockArea* area = dragSourceArea_;
    if (!area->titleBar()) return false;
    // 区域已经搬到别的窗口里去了（比如刚脱出），按本地坐标算毫无意义
    if (area->window() != container_->window()) return false;
    const Rect tbr = area->titleBar()->geometry();
    const Rect areaRect = area->rectInContainer();
    const Rect barRect(areaRect.x + tbr.x, areaRect.y + tbr.y, tbr.w, tbr.h);
    return barRect.contains(container_->mapFromGlobal(globalPos));
}

void DockManager::updateDockDrag(const Point& globalPos) {
    if (!dragging_) return;
    if (!dragHost_ && !window()) return;

    // ① 已经脱出成真窗口：整扇窗跟着光标走（抓取点压在标题带上，和 PipeUI moveDragWindowTo 一致）
    if (dragWindow_) {
        const Rect g = dragWindow_->geometry();
        const Point target(globalPos.x - dragAnchor_.x, globalPos.y - dragAnchor_.y);
        if (g.x != target.x || g.y != target.y) {
            dragWindow_->setGeometry(Rect(target.x, target.y, g.w, g.h));
        }
        refreshDragTarget(globalPos);
        return;
    }

    // ② 还在起手那条页签带上：只做页签重排/同组落点提示，先不脱出
    if (isOverSourceTitleBar(globalPos)) {
        refreshDragTarget(globalPos);
        return;
    }

    // ③ 离开页签带 = 立刻脱成真浮窗，再算落点
    detachDragWindow(globalPos);
    refreshDragTarget(globalPos);
}

// 脱成真浮窗：走既有 setDockWidgetFloating（记 placements_ / floatOrigin_ / 建窗 / 注册），
// 位置给光标、尺寸保持原样，免得"起手先弹到别处再跟过来"。
void DockManager::detachDragWindow(const Point& globalPos) {
    if (!dragging_ || dragWindow_) return;
    DockArea* area = dragging_->area();
    if (!area) return;

    const Size keep(std::max(dp(220), area->width()), std::max(dp(160), area->height()));
    // 抓取点必须落在标题带上：从页签正中间抓起来时 x 可能超出窗宽，夹一夹
    // （PipeUI detachToFloatingWindow 里同一段 clamp）
    dragAnchor_.x = std::clamp(dragAnchor_.x, dp(16), std::max(dp(16), keep.w - dp(48)));
    dragAnchor_.y = std::clamp(dragAnchor_.y, dp(6), dp(28));

    floatDropPos_ = Point(globalPos.x - dragAnchor_.x, globalPos.y - dragAnchor_.y);
    hasFloatDropPos_ = true;
    floatDropExact_ = true;
    pendingFloatSize_ = keep;
    hasPendingFloatSize_ = true;
    setDockWidgetFloating(dragging_, true);

    auto it = floatWindows_.find(dragging_->area());
    if (it == floatWindows_.end() || !it->second) {
        // 建窗失败：这一趟当没发生
        cleanupDrag();
        return;
    }
    dragArea_ = dragging_->area();
    dragWindow_ = it->second;
    dragOwnsWindow_ = true;
    dragWindowHidden_ = false;
    // 拖拽期间不抢激活：点它不激活，鼠标捕获还留在主窗；松手留在原处时再摘掉
    dragWindow_->setNoActivate(true);
    dragWindow_->setGeometry(Rect(globalPos.x - dragAnchor_.x, globalPos.y - dragAnchor_.y,
                                  dragWindow_->width(), dragWindow_->height()));

    // 源区域可能就是这块区域的最后一枚页签，摘掉后它的标题带连控件一起没了，
    // 后面的 mouse move/release 就收不到 —— 立刻切到轮询（PipeUI 同一处理）。
    startDragPolling();
}

void DockManager::startDragPolling() {
    dragPollTicks_ = 0;
    dragPollTimer_.startRepeating(16, [this] { pollDragCursor(); });
}

void DockManager::stopDragPolling() {
    dragPollTimer_.stop();
}

void DockManager::pollDragCursor() {
    if (!dragging_ || !dragWindow_) {
        stopDragPolling();
        return;
    }
    ++dragPollTicks_;
    int x = 0;
    int y = 0;
    detail::platformCursorPos(&x, &y);
    const Point cursor(x, y);
    if (detail::platformLeftButtonDown()) {
        updateDockDrag(cursor);
        return;
    }
    // 刚建窗的头两帧系统状态可能还没稳定，别急着当"松手"
    if (dragPollTicks_ <= 2) return;
    endDockDrag(cursor);
}

void DockManager::refreshDragTarget(const Point& globalPos) {
    Window* w = dragHost_ ? dragHost_ : window();
    if (!w) return;

    const Point local = container_->mapFromGlobal(globalPos);
    const DockSides allowed = dragging_ ? dragging_->allowedSides() : DockSidesAll;
    DockDropTarget target;
    DockArea* hover = nullptr;
    bool ok = container_->rect().contains(local) &&
              container_->dropTargetAt(local, &target, &hover, dragSourceArea_, allowed);

    // ---- 跨 HWND：指针跑到别的顶层窗口上 ----
    // 只认两种落点：主容器（浮窗 → 主窗）与某个浮窗（主窗 → 浮窗 / 浮窗 → 浮窗）。
    // 那种情况下本窗口画不了预览（预览是主窗的浮层），按 PipeUI 的做法只留跟手物，
    // 松手时才真正合并。
    crossFloatArea_ = nullptr;
    crossToMain_ = false;
    if (!ok) {
        Window* under = detail::platformWindowAtPointBesides(
            globalPos.x, globalPos.y, dragWindow_ ? dragWindow_->nativeHandle() : nullptr);
        if (under == dragWindow_) under = nullptr;
        Window* mainWin = container_->window();
        if (under && under == mainWin && w != mainWin) {
            // 从浮窗拖回主窗：在容器坐标系里照常算落点。
            // 主容器可能是空的（面板全浮出去了）——那也是合法落点（"放回来"），
            // 只是没有区域可算十字，target 留空，松手时并到根上。
            const Point p = container_->mapFromGlobal(globalPos);
            if (container_->rect().contains(p)) {
                crossToMain_ = true;
                if (container_->dropTargetAt(p, &target, &hover, dragSourceArea_, allowed)) {
                    ok = true;
                    target_ = target;
                    hoverArea_ = hover;
                }
            }
        } else if (under && under != mainWin) {
            for (auto& kv : floatWindows_) {
                if (kv.second != under) continue;
                DockArea* fa = kv.first;
                if (!fa || fa == dragSourceArea_) break;
                const Point p = fa->mapFromGlobal(globalPos);
                if (!fa->rect().contains(p)) break;
                crossFloatArea_ = fa;   // 并进这个浮窗（作为它的一页）
                break;
            }
        }
    }

    hoverArea_ = hover;
    target_ = target;

    // 跟手真窗与落点指示怎么共存：PipeUI 的指示器是独立置顶窗，压在跟手浮窗上面
    // 也看得见；本库的预览是主窗内的浮层，真窗一盖就全瞎了。口径：
    //   · 指针压在某块停靠区上（那儿要画十字/箭头）→ 把跟手窗收起来，只留指示；
    //   · 指针在中央区（PipeUI 那儿本来就不摆十字）或容器空当 → 窗照旧跟手、不透明；
    //   · 出了主容器（桌面 / 别的浮窗）→ 它就是那扇正常浮动窗口。
    const bool inContainer = container_->rect().contains(local);
    const bool showPreview = inContainer && !crossToMain_ && !crossFloatArea_;
    const bool hideForPreview = (ok || hover != nullptr) || crossToMain_ || crossFloatArea_ != nullptr;
    if (dragWindow_) {
        if (hideForPreview && !dragWindowHidden_) {
            dragWindow_->hide();
            dragWindowHidden_ = true;
        } else if (!hideForPreview && dragWindowHidden_) {
            dragWindow_->show();
            dragWindow_->setOpacity(1.f);
            dragWindowHidden_ = false;
        }
    }

    if (preview_) {
        // 与 PipeUI 一样：指针在容器里就把十字摆出来（没命中任何格子时各格是灰的），
        // 命中某一格那一格才变主色并"长大"成占用块；中央区自身不参与（它不接页签）。
        auto* layer = static_cast<DockDropPreview*>(preview_);
        if (showPreview) {
            layer->setState(target_, hover, false);
            if (!preview_->isVisible()) preview_->setVisible(true);
            preview_->update();
        } else if (preview_->isVisible()) {
            preview_->setVisible(false);
        }
    }
}

void DockManager::endDockDrag(const Point& globalPos) {
    if (!dragging_) return;
    DockWidget* dock = dragging_;
    // 先记下要处理的窗口/区域：cleanupDrag 只清拖拽状态，不销毁它们
    Window* win = dragWindow_;
    DockArea* source = dragArea_ ? dragArea_ : dragSourceArea_;
    const bool owns = dragOwnsWindow_;
    const bool fromFloat = dragFromFloat_;
    const Point releasePos = globalPos;

    // 以松手位置重算一次落点（PipeUI finishDockDrag 同样的做法）
    updateDockDrag(releasePos);
    const DockDropTarget target = target_;
    const bool stillTarget = target.valid();
    const bool toMain = crossToMain_;
    DockArea* toFloat = crossFloatArea_;
    const Point local = container_ ? container_->mapFromGlobal(releasePos) : Point(0, 0);
    const bool inContainer = container_ && container_->rect().contains(local);

    cleanupDrag();

    if (toFloat && toFloat != source) {
        // 并进那个浮窗：从原区域摘下来，作为目标浮窗的一页，并激活它
        // （拖的时候这块本身就在浮窗里：先回主容器再摘，免得两个浮窗共用同一个区域）
        if (fromFloat) setDockWidgetFloating(dock, false);
        DockArea* from = fromFloat ? dock->area() : source;
        if (from) from->removeDockWidget(dock);
        toFloat->addDockWidget(dock);
        toFloat->setCurrentIndex(toFloat->indexOf(dock));
        modes_[dock] = ViewMode::Floating;
        dock->setVisible(true);
        if (Window* fw = toFloat->window()) fw->show();
        // 原区域空了就要收掉（主树里的交给容器，浮窗自己的就关窗）
        if (from && from != toFloat) releaseAreaIfEmpty(from);
    } else if (toMain || stillTarget) {
        // 停回主容器：跟手窗是本次拖出来的就先按记录的原位停回来（窗随之关掉），
        // 再按落点摆到最终位置。
        DockArea* back = source;
        if (owns || fromFloat) {
            setDockWidgetFloating(dock, false);
            back = dock->area();
        }
        if (stillTarget) container_->applyDrop(target, dock, back);
        else container_->addDockWidget(DockSide::Center, dock);
        if (back && back->docks().empty()) releaseAreaIfEmpty(back);
    } else if (win) {
        // 没有落点：它就是浮动窗口，留在松手的地方；去掉"不激活"让它能正常交互
        win->setNoActivate(false);
        if (!win->isVisible()) win->show();
        modes_[dock] = ViewMode::Floating;
    } else {
        // 压根没脱出（指针一直压在页签带上，或者一离开窗口就松手）：
        // 松手在主窗里＝什么都不做（页序已经按落点摆好），松手在窗外＝就地浮出。
        if (!inContainer) {
            dragAnchor_.x = std::clamp(dragAnchor_.x, dp(16), std::max(dp(16), dp(220) - dp(48)));
            dragAnchor_.y = std::clamp(dragAnchor_.y, dp(6), dp(28));
            floatDropPos_ = Point(releasePos.x - dragAnchor_.x, releasePos.y - dragAnchor_.y);
            hasFloatDropPos_ = true;
            floatDropExact_ = true;
            setDockWidgetFloating(dock, true);
            modes_[dock] = ViewMode::Floating;
        }
    }
    layoutBars();
    update();
}

// 源区域空了：在树里的交给容器拆；是浮窗的就把窗口关掉（aboutToClose 会把它停回来，
// 但这里区域已经空，停回来也是空区域，所以直接销毁窗口并把区域摘掉）。
void DockManager::releaseAreaIfEmpty(DockArea* area) {
    if (!area || !area->docks().empty()) return;
    if (!container_) return;
    bool inTree = false;
    for (Widget* p = area->parent(); p; p = p->parent()) {
        if (p == container_) {
            inTree = true;
            break;
        }
    }
    if (inTree) {
        container_->removeArea(area);
        return;
    }
    for (auto it = floatWindows_.begin(); it != floatWindows_.end(); ++it) {
        if (it->first != area) continue;
        Window* w = it->second;
        floatWindows_.erase(it);
        area->setParent(nullptr);
        area->setVisible(false);
        floatOrigin_.erase(area);
        if (w) {
            w->aboutToClose = Signal<>();   // 断开回调，避免再走一遍"停回主容器"
            w->close();
            scheduleDelete(w);
        }
        return;
    }
}

void DockManager::cancelDockDrag() {
    DockWidget* dock = dragging_;
    const bool owns = dragOwnsWindow_;
    DockArea* originArea = dragOriginArea_;
    const int originIndex = dragOriginIndex_;
    cleanupDrag();
    // 本次拖出来的窗：取消就按原位停回去（PipeUI cancelDockDrag 同一套收尾）
    if (owns && dock && viewMode(dock) == ViewMode::Floating) setDockWidgetFloating(dock, false);
    if (owns && dock && originArea) {
        // setDockWidgetFloating(false) 已放回原区域时只需补页序，否则先摘再插
        DockArea* from = dock->area();
        if (from && from != originArea) from->removeDockWidget(dock, false);
        if (dock->area() != originArea) originArea->addDockWidget(dock, std::max(0, originIndex));
    }
}

void DockManager::cleanupDrag() {
    stopDragPolling();
    // 藏起来的跟手窗：这里只恢复不透明度，露不露面交给 endDockDrag 的分支决定
    if (dragWindow_ && dragWindowHidden_) dragWindow_->setOpacity(1.f);
    if (Window* w = window()) {
        if (preview_ && w->hasOverlay(preview_)) w->closeOverlay(preview_);
    }
    preview_ = nullptr;
    dragging_ = nullptr;
    dragSourceArea_ = nullptr;
    dragHost_ = nullptr;
    crossFloatArea_ = nullptr;
    crossToMain_ = false;
    hoverArea_ = nullptr;
    target_ = DockDropTarget{};
    dragArmed_ = false;
    // 跟手窗不在这里销毁：拖完之后它可能已经是一扇正式浮窗了。
    dragWindow_ = nullptr;
    dragArea_ = nullptr;
    dragGrab_ = Point(0, 0);
    dragOwnsWindow_ = false;
    dragFromFloat_ = false;
    dragWindowHidden_ = false;
    dragOriginArea_ = nullptr;
    dragOriginIndex_ = -1;
    dragPollTicks_ = 0;
}

// ---------------------------------------------------------------- 持久化

// 布局快照 = 一段 JSON（version 2）。
//   {
//     "format": "nakedui.dock", "version": 2,
//     "central": "__central__",              // 有工作区时写它的 id
//     "tree":   { ...DockContainer::saveLayout... },
//     "docks":  [ {"id":"props","title":"属性","mode":"docked|floating|autohidden",
//                  "side":"left|right|top|bottom"} ],
//     "floating":[ {"docks":["a","b"],"active":1,"rect":[x,y,w,h]} ],
//     "autoHide":{ "left":["project"], "right":["props"], "top":[], "bottom":[] }
//   }
// 相比 V1 的定长文本，这里多存了三样东西：浮窗的坐标与页签顺序、
// 自动隐藏面板各在哪条边（以及条内顺序）、中央工作区是哪一块。
std::string DockManager::saveState() const {
    json j;
    j["format"] = "nakedui.dock";
    j["version"] = 2;
    if (central_) j["central"] = DockManager::CentralDockId;

    if (container_) {
        const std::string tree = container_->saveLayout();
        if (!tree.empty()) j["tree"] = json::parse(tree, false);
    }

    json list = json::array();
    for (DockWidget* d : docks_) {
        if (!d) continue;
        json e;
        e["id"] = dockId(d);
        e["title"] = d->title();
        e["mode"] = modeName(viewMode(d));
        if (isAutoHidden(d)) {
            for (DockAutoHideBar* b : bars_) {
                if (b && b->hasDock(d)) {
                    e["side"] = sideName(b->side());
                    break;
                }
            }
        }
        list.push_back(std::move(e));
    }
    j["docks"] = std::move(list);

    json floats = json::array();
    for (const auto& kv : floatWindows_) {
        DockArea* area = kv.first;
        Window* win = kv.second;
        if (!area || !win) continue;
        json ids = json::array();
        for (DockWidget* d : area->docks()) ids.push_back(dockId(d));
        if (ids.empty()) continue;
        json f;
        f["docks"] = std::move(ids);
        f["active"] = area->currentIndex();
        const Rect r = win->geometry();
        f["rect"] = json::array({r.x, r.y, r.w, r.h});
        // 原位：浮窗关掉后停回哪一格。路径以父分割器为锚，重启后树可能重建，
        // 所以再存一份 index 与比例，最后 restoreState 找不到路径就退到根末尾。
        auto oit = floatOrigin_.find(area);
        if (oit != floatOrigin_.end()) {
            f["origin"] = oit->second.path;
            f["originIndex"] = oit->second.index;
            json sizes = json::array();
            for (int s : oit->second.sizes) sizes.push_back(s);
            f["originSizes"] = std::move(sizes);
        }
        floats.push_back(std::move(f));
    }
    j["floating"] = std::move(floats);

    json bars = json::object();
    for (DockAutoHideBar* b : bars_) {
        if (!b) continue;
        json arr = json::array();
        for (DockWidget* d : b->docks()) arr.push_back(dockId(d));
        bars[sideName(b->side())] = std::move(arr);
    }
    j["autoHide"] = std::move(bars);

    return j.dump(2);
}

bool DockManager::restoreState(const std::string& data) {
    if (!container_ || data.empty()) return false;
    const json j = json::parse(data, false);
    if (j.isDiscarded() || !j.isObject()) return false;
    if (j["format"].get<std::string>() != "nakedui.dock") return false;
    if (j["version"].get<int>() < 2) return false;

    // 0) 先把浮窗与自动隐藏全部停回容器 —— 树必须是"全停靠"状态才谈得上重建。
    //    顺序很重要：恢复布局会先把所有面板从旧区域里摘出来，如果这时还有浮窗
    //    握着面板，重建完它们就再也找不到家了。
    const std::vector<DockWidget*> all = docks_;
    for (DockWidget* d : all) {
        if (!d) continue;
        if (viewMode(d) == ViewMode::Floating) setDockWidgetFloating(d, false);
        else if (viewMode(d) == ViewMode::AutoHidden) setDockWidgetAutoHidden(d, false);
    }
    placements_.clear();
    homeSide_.clear();
    hiddenOrder_.clear();

    // 1) 停靠树
    if (j.contains("tree") && j["tree"].isObject()) {
        if (!container_->restoreLayout(j["tree"].dump())) return false;
    }

    // 2) 中央工作区：重建出来的区域可能是新的，能力位要重新下发一遍
    if (central_) applyCentralState();

    // 3) 自动隐藏（按快照里记的那条边）
    auto applyAutoHide = [&](const char* sideKey, DockSide side) {
        if (!j.contains("autoHide") || !j["autoHide"].isObject()) return;
        const json& bars = j["autoHide"];
        if (!bars.contains(sideKey) || !bars[sideKey].isArray()) return;
        for (const json& idv : bars[sideKey]) {
            if (!idv.isString()) continue;
            if (DockWidget* d = dockWidget(idv.get<std::string>())) setDockWidgetAutoHidden(d, true, side);
        }
    };
    const DockSide sides[] = {DockSide::Left, DockSide::Top, DockSide::Right, DockSide::Bottom};
    for (DockSide side : sides) applyAutoHide(sideName(side), side);

    // 4) 浮窗（含同组页签、当前页、坐标）
    if (j.contains("floating") && j["floating"].isArray()) {
        for (const json& f : j["floating"]) {
            if (!f.isObject()) continue;
            std::vector<DockWidget*> group;
            if (f.contains("docks") && f["docks"].isArray()) {
                for (const json& idv : f["docks"]) {
                    if (!idv.isString()) continue;
                    if (DockWidget* d = dockWidget(idv.get<std::string>())) group.push_back(d);
                }
            }
            if (group.empty()) continue;

            Rect r(dp(120), dp(80), dp(420), dp(300));
            if (f.contains("rect") && f["rect"].isArray() && f["rect"].size() == 4) {
                const json& a = f["rect"];
                if (a[0].isNumber() && a[1].isNumber() && a[2].isNumber() &&
                    a[3].isNumber()) {
                    r = Rect(a[0].get<int>(), a[1].get<int>(), a[2].get<int>(), a[3].get<int>());
                }
            }
            floatGroup(group, r, (f.contains("active") ? f["active"].get<int>() : 0));

            // 原位：把这组面板停回去的那一格记下来。路径失效（树结构变了）就留空，
            // 关浮窗时退化成"并到根分割器末尾"。
            if (!f.contains("origin") || !f["origin"].isString()) continue;
            const std::string path = f["origin"].get<std::string>();
            Splitter* sp = container_->splitterAt(path);
            if (!sp) continue;
            DockAreaPlacement placement;
            placement.splitter = sp;
            placement.index = f.contains("originIndex") ? f["originIndex"].get<int>() : sp->count();
            if (f.contains("originSizes") && f["originSizes"].isArray()) {
                for (const json& s : f["originSizes"]) {
                    if (s.isNumber()) placement.sizes.push_back(s.get<int>());
                }
            }
            for (DockWidget* d : group) placements_[d] = placement;
        }
    }

    layoutBars();
    update();
    return true;
}
void DockManager::addPerspective(const std::string& name) { perspectives_[name] = saveState(); }

bool DockManager::restorePerspective(const std::string& name) {
    const auto it = perspectives_.find(name);
    if (it == perspectives_.end()) return false;
    return restoreState(it->second);
}

std::vector<std::string> DockManager::perspectives() const {
    std::vector<std::string> out;
    out.reserve(perspectives_.size());
    for (const auto& kv : perspectives_) out.push_back(kv.first);
    return out;
}

void DockManager::removePerspective(const std::string& name) { perspectives_.erase(name); }

// 存盘/读盘：只做一次 fopen，没有后台写、没有定时写（与 PipeDraw 的日志口径一致）。
bool DockManager::saveStateToFile(const std::string& path) const {
    if (path.empty()) return false;
    const std::string data = saveState();
    if (data.empty()) return false;
    FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "wb") != 0 || !f) return false;
    const size_t n = fwrite(data.data(), 1, data.size(), f);
    fclose(f);
    return n == data.size();
}

bool DockManager::loadStateFromFile(const std::string& path) {
    if (path.empty()) return false;
    FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "rb") != 0 || !f) return false;
    std::string data;
    char buf[4096];
    size_t n = 0;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) data.append(buf, n);
    fclose(f);
    if (data.empty()) return false;
    return restoreState(data);
}

// 清空布局：所有面板停回容器、摘下来隐藏，再留一块空区域。
// 面板对象不销毁（调用方自己管生命周期），"新建窗口/重置视图"走这条路。
// 中央工作区保留：它不是"可关掉的面板"，清布局不该把视口一起抹掉。
void DockManager::clearLayout() {
    if (!container_) return;
    for (DockWidget* d : docks_) {
        if (!d || d == central_) continue;
        if (viewMode(d) == ViewMode::Floating) setDockWidgetFloating(d, false);
        else if (viewMode(d) == ViewMode::AutoHidden) setDockWidgetAutoHidden(d, false);
    }
    for (DockWidget* d : docks_) {
        if (!d || d == central_) continue;
        if (DockArea* area = d->area()) {
            area->removeDockWidget(d);
        }
        d->setVisible(false);
        d->setArea(nullptr);
        modes_[d] = ViewMode::Docked;
    }
    for (DockArea* a : container_->areas()) {
        if (isCentralArea(a)) continue;
        container_->removeArea(a);
    }
    placements_.clear();
    floatOrigin_.clear();
    homeSide_.clear();
    hiddenOrder_.clear();
    layoutBars();
    update();
}

// ---------------------------------------------------------------- 菜单 / 键盘

void DockManager::showDockContextMenu(DockWidget* dock, const Point& globalPos) {
    if (!dock) return;
    std::vector<MenuItem> items;
    auto add = [&items](const std::string& label, int id) {
        MenuItem it;
        it.label = label;
        it.id = id;
        items.push_back(it);
    };
    auto addSeparator = [&items] {
        MenuItem it;
        it.separator = true;
        items.push_back(it);
    };
    add("浮动", 1);
    add("自动隐藏", 2);
    addSeparator();
    add("关闭", 3);
    add("关闭其他", 4);
    add("关闭全部", 5);

    const Point local = mapFromGlobal(globalPos);
    Menu* menu = Menu::popupAt(this, Rect(local.x, local.y, 1, 1), items);
    if (!menu) return;
    auto* alive = menu;
    menu->triggered.connect([this, dock, alive](int id) {
        (void)alive;
        switch (id) {
        case 1:
            setDockWidgetFloating(dock, !isFloating(dock));
            break;
        case 2:
            setDockWidgetAutoHidden(dock, !isAutoHidden(dock));
            break;
        case 3:
            dock->close();
            break;
        case 4: {
            DockArea* area = dock->area();
            if (!area) break;
            const std::vector<DockWidget*> others = area->docks();
            for (DockWidget* d : others) {
                if (d && d != dock) d->close();
            }
            break;
        }
        case 5: {
            const std::vector<DockWidget*> all = docks_;
            for (DockWidget* d : all) {
                if (d) d->close();
            }
            break;
        }
        default:
            break;
        }
    });
}

bool DockManager::focusNextArea(int delta) {
    if (!container_) return false;
    const std::vector<DockArea*> list = container_->areas();
    if (list.size() < 2) return false;
    int cur = -1;
    Widget* focus = window() ? window()->focusWidget() : nullptr;
    for (size_t i = 0; i < list.size() && focus; ++i) {
        for (Widget* p = focus; p; p = p->parent()) {
            if (p == list[i]) {
                cur = static_cast<int>(i);
                break;
            }
        }
        if (cur >= 0) break;
    }
    const int n = static_cast<int>(list.size());
    const int next = ((cur < 0 ? 0 : cur) + delta + n) % n;
    if (DockTitleBar* tb = list[static_cast<size_t>(next)]->titleBar()) tb->setFocus();
    return true;
}

bool DockManager::focusNextDock(int delta) {
    // PipeUI 的 Ctrl+Tab 走的是"面板级"轮换：不分区域，按 docks_ 顺序在所有
    // 可见面板间跳，浮窗里的、自动隐藏弹出来的也算，跳过去把它那一页激活。
    if (docks_.empty()) return false;

    int count = 0;
    for (DockWidget* d : docks_) {
        if (d && d->isVisible()) ++count;
    }
    if (count < 2) return false;

    Widget* focus = window() ? window()->focusWidget() : nullptr;
    int cur = -1;
    for (size_t i = 0; i < docks_.size(); ++i) {
        DockWidget* d = docks_[i];
        if (!d) continue;
        for (Widget* p = focus; p; p = p->parent()) {
            if (p == d || p == (d->area() ? static_cast<Widget*>(d->area()) : nullptr)) {
                cur = static_cast<int>(i);
                break;
            }
        }
        if (cur >= 0) break;
    }

    const int n = static_cast<int>(docks_.size());
    const int step = delta >= 0 ? 1 : -1;
    int idx = cur;
    for (int guard = 0; guard < n; ++guard) {
        idx = (idx + step + n) % n;   // cur<0 时第一次就落到 delta>0 的第 0 个 / delta<0 的最后一个
        DockWidget* d = docks_[static_cast<size_t>(idx)];
        if (!d || !d->isVisible()) continue;

        if (isFloating(d)) {
            if (Window* win = d->window()) win->show();
        } else if (isAutoHidden(d)) {
            openAutoHideFlyout(d);
        }
        if (DockArea* area = d->area()) {
            const int at = area->indexOf(d);
            if (at >= 0) area->setCurrentIndex(at);
            if (isAutoHidden(d)) return true;   // 弹层自己吃焦点，不要抢
            area->titleBar()->setFocus();
        } else {
            continue;
        }
        return true;
    }
    return false;
}

bool DockManager::keyPressEvent(KeyEvent& e) {
    if (e.key() == 0x75) {  // VK_F6
        return focusNextArea((e.modifiers() & ShiftModifier) ? -1 : 1);
    }
    // Ctrl+Tab / Ctrl+Shift+Tab：与 PipeUI 的 QShortcut 同一语义（面板间轮换）
    if (e.key() == Key_Tab && (e.modifiers() & ControlModifier)) {
        e.accept();
        return focusNextDock((e.modifiers() & ShiftModifier) ? -1 : 1);
    }
    if (e.key() == Key_Escape && dragging_) {
        cancelDockDrag();
        e.accept();
        return true;
    }
    return false;
}

}  // namespace nui

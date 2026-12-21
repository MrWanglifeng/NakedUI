// NakedUI - DockManager（停靠系统总控）
//
// 它同时是"窗口里的停靠宿主"和"所有停靠状态的所有者"：
//   - 持有 DockContainer（停靠树）、四条自动隐藏侧栏、所有浮出窗口；
//   - 管拖拽（起手 / 跟手 / 落点 / 收手）与落点预览浮层；
//   - 管视图模式（Docked / Floating / AutoHidden）的切换与回收；
//   - 管布局快照（saveState / restoreState）与命名视角（perspective）。
//
// 与 PipeUI 的 DockManager 一一对应的动作：
//   addDockWidget / removeDockWidget / setDockWidgetFloating / setDockWidgetAutoHidden /
//   isDockAreaFloating / isDockAreaAutoHidden / saveState / restoreState /
//   addPerspective / restorePerspective / setCentralWidget。
//
// 浮出用的是本库自己的无边框 Window：内容还是同一块 DockArea，不复制，
// 所以面板状态（滚动位置、选中项）在浮出/停回之间不会丢 —— 和 PipeUI 一致。
#pragma once

#include "nakedui/core/timer.h"
#include "nakedui/theme/style.h"
#include "nakedui/widgets/docktypes.h"
#include "nakedui/core/widget.h"

#include <map>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace nui {

class DockArea;
class DockContainer;
class DockWidget;
class DockAutoHideBar;


class DockFlyout;
class Window;
class DockDropPreview;

class DockManager : public Widget {
public:
    enum class ViewMode {
        Docked,
        Floating,
        AutoHidden,
    };

    explicit DockManager(Widget* parent = nullptr);
    ~DockManager() override;

    // 中央工作区那枚 DockWidget 的固定 id：布局快照里按它找回工作区那一格，
    // 外面也可以 dockWidget(CentralDockId) 拿到它（改标题、换图标之类）。
    static constexpr const char* CentralDockId = "__central__";

    DockContainer* container() const { return container_; }

    // ---- 外观（L5）----
    // 整套停靠体系（框架/标题带/页签/按钮/落点预览/自动隐藏滑轨/浮出/浮窗标题）
    // 共用这一份 Style：子部件都通过 detail::dockStyleOf() 取，换肤只改这一处。
    void setStyle(const DockStyle& s);
    void clearStyle();
    bool hasStyle() const { return hasStyle_; }
    const DockStyle& dockStyle() const;

    // ---- 面板 ----
    DockWidget* addDockWidget(DockSide side, DockWidget* dock, DockArea* ref = nullptr);
    void removeDockWidget(DockWidget* dock, bool destroy = false);
    // 重开一个已关闭的面板：回到它原来那块区域；没有就并到第一块
    void restoreDockWidget(DockWidget* dock);

    const std::vector<DockWidget*>& dockWidgets() const { return docks_; }
    DockWidget* dockWidget(const std::string& id) const;
    DockWidget* dockWidgetByTitle(const std::string& title) const;
    DockArea* dockAreaAt(const Point& globalPos) const;

    // ---- 中央工作区 ----
    // 中央块钉住：别的面板不能并进来，它自己也不能被拖走（PipeUI 的 centralDockArea）
    void setCentralWidget(Widget* w);
    void setCentralDockWidget(DockWidget* dock);
    Widget* centralWidget() const { return central_; }
    bool isCentralArea(const DockArea* area) const;
    // 工作区里那套"自己的停靠世界"：给一块独立的 DockManager 当工作区内容，
    // 工作区内部就能像 Dock 一样并页签 / 劈分 / 调页序，而和外层树枝完全隔离
    // （两套树、两套浮窗、两套拖拽状态，外面拖不进来、里面也停不出去）。
    // 管理器本身仍由调用方持有；存盘 / 透视会连带它一起存（快照里多一段 "workspace"）。
    void setWorkspaceManager(DockManager* mgr);
    DockManager* workspaceManager() const { return workspace_; }
    // 工作区内部页签采用精简样式：不铺状态底色/不画边框，只保留底部色条。
    // 普通 Dock 页签仍沿用完整状态样式。
    bool isWorkspaceTabBarStyle() const { return workspaceTabBar_; }

    // ---- 视图模式 ----
    ViewMode viewMode(const DockWidget* dock) const;
    void setViewMode(DockWidget* dock, ViewMode mode);
    void setDockWidgetFloating(DockWidget* dock, bool on);
    void setDockWidgetAutoHidden(DockWidget* dock, bool on);
    // 收进指定那条边（side == DockSide::None 时按区域在容器里的位置判断）。
    // 恢复布局时必须给 side：那一刻面板还没进树，按位置算只会全落到左边。
    void setDockWidgetAutoHidden(DockWidget* dock, bool on, DockSide side);
    bool isFloating(const DockWidget* dock) const;
    bool isAutoHidden(const DockWidget* dock) const;
    bool isManagedOutsideContainer(const DockArea* area) const;
    bool canFloatArea(const DockArea* area) const;
    bool canAutoHideArea(const DockArea* area) const;
    void floatDockArea(DockArea* area);
    void redockDockArea(DockArea* area);
    // 浮窗标题栏的"最小化"：临时把这扇窗降格成普通顶层窗口（有任务栏按钮）再最小化，
    // 从任务栏点回来时自动恢复成顶部工具浮窗。win 可以是浮窗或它里面的控件所在窗口。
    void minimizeFloatWindow(Window* win);
    void closeFloatingArea(DockArea* area);
    void setDockAreaAutoHide(DockArea* area, DockSide side = DockSide::None);
    void restoreAutoHideDockArea(DockArea* area);
    bool isDockAreaAutoHidden(const DockArea* area) const;

    using TitleBarButtonFactory = std::function<std::vector<Widget*>(DockArea*)>;
    void setTitleBarButtonFactory(TitleBarButtonFactory factory);
    void setSplitterGripVisible(bool visible);
    void setAreaSplittingEnabled(bool enabled) { areaSplitting_ = enabled; }
    void setKeyboardNavigationEnabled(bool enabled) { keyboardNavigation_ = enabled; }
    void setAutoHideLabelMode(DockAutoHideLabelMode mode);
    void setAutoHideTabOrientation(DockAutoHideTabOrientation orientation);
    void setAutoHideTabMode(DockAutoHideTabMode mode);
    void setAutoHideFlyoutResizable(bool enabled);
    bool isDockAreaFloating(const DockArea* area) const;
    DockAutoHideLabelMode autoHideLabelMode() const { return labelMode_; }
    DockAutoHideTabOrientation autoHideTabOrientation() const { return tabOrientation_; }
    DockAutoHideTabMode autoHideTabMode() const { return tabMode_; }
    bool autoHideFlyoutResizable() const { return flyoutResizable_; }
    bool areaSplittingEnabled() const { return areaSplitting_; }
    bool keyboardNavigationEnabled() const { return keyboardNavigation_; }

    // ---- 拖拽 ----
    // 拖多页组的页签时，在源页签带内预览重排，离开后仅浮出当前面板。
    // 浮窗只剩一个面板时，拖它的页签即可移动现有窗口。
    bool beginDockDrag(DockWidget* dock, const Point& globalPos);
    bool beginAreaDrag(DockArea* area, const Point& globalPos);
    // 浮窗被拖着走：窗口跟着光标，每帧在主窗口里试落点；松手压到主容器上就停回去。
    bool beginFloatingWindowMove(DockWidget* dock, const Point& globalPos);
    void updateDockDrag(const Point& globalPos);
    void endDockDrag(const Point& globalPos);
    void cancelDockDrag();
    bool isDragging() const { return dragging_ != nullptr; }

    // ---- 持久化 ----
    std::string saveState() const;
    bool restoreState(const std::string& data);
    // 落盘（UTF-8 JSON）。写盘是用户显式动作，不做任何后台/定时写。
    // UTF-8 路径。显式覆盖 v2/v3 时同目录保留 .v2.bak / .v3.bak。
    // 已有不同备份或读到损坏/未来格式时返回 false，目标不变。
    bool saveStateToFile(const std::string& path) const;
    bool loadStateFromFile(const std::string& path);
    // 清空所有面板与树（恢复出厂布局前用；面板对象不销毁，只摘下来隐藏）
    void clearLayout();
    void addPerspective(const std::string& name);
    bool restorePerspective(const std::string& name);
    std::vector<std::string> perspectives() const;
    void removePerspective(const std::string& name);
    std::string savePerspectives() const;
    bool restorePerspectives(const std::string& data);

    // ---- 右键菜单 / 键盘 ----
    void showDockContextMenu(DockWidget* dock, const Point& globalPos);
    // F6 式轮换：在所有可见区域之间跳焦点
    bool focusNextArea(int delta);
    // Ctrl+Tab 式轮换：在所有面板之间跳（跨区域、含浮窗），并激活它那一页
    bool focusNextDock(int delta);

    // 延迟删除：事件处理中途不能 delete（控件自己的栈还在），统一在帧末收
    void scheduleDelete(Widget* w);

    // 自动隐藏面板的弹出层（同一时刻只有一个）
    void openAutoHideFlyout(DockWidget* dock);
    void closeAutoHideFlyout();
    void resizeAutoHideFlyout(int extent);

    // ---- Widget ----
    Size sizeHint() const override;
    void paint(Canvas& c) override;
    void resizeEvent(const Size& oldSize) override;
    bool animate(double dtMs) override;
    bool keyPressEvent(KeyEvent& e) override;
    // 换主题 / 换 DPI 后自动隐藏条、浮层的厚度都是 dp 派生量，得按新样式重排一遍
    void notifyStyleChanged() override;

private:
    friend class DockContainer;
    friend class DockFlyout;
    friend class DockTitleBar;
    bool beginDockTabDrag(DockWidget* dock, const Point& globalPos, int activeBeforePress);
    void layoutBars();
    void installWindowHooks();
    void focusDock(DockWidget* dock);
    DockArea* takeAreaFor(DockWidget* dock);   // 把面板"就地"变成一块独立区域（必要时）
    void floatArea(DockArea* area, const Point& globalTopLeft, bool grouped);
    void showFloatWindow(Window* window, DockArea* primary, const Rect& frame);
    Size floatingSize(const DockArea* area, bool whole) const;
    // 恢复浮窗时按"一组页签"整体浮出（单面板也走它，只是 group 只有一个）
    void floatGroup(const std::vector<DockWidget*>& group, const Rect& globalRect, int active, bool grouped);
    // 中央块的能力位与能力按钮统一在这儿下发（换区域、恢复布局之后都要再走一遍）
    void applyCentralState();
    void dockAreaBack(DockArea* area);
    void refreshAutoHideBars();
    void positionFlyout();
    void checkAutoHideCollapse();
    DockSide nearestSide(DockArea* area) const;
    DockAutoHideBar* barForSide(DockSide side) const;
    void cleanupDrag();
    void releaseAreaIfEmpty(DockArea* area);   // 拖空之后收掉源区域（树里拆 / 浮窗关掉）
    // 浮窗的页签带规矩随"窗内分成几格"变化，结构一变就要重算（applyDrop / 收空区域之后）
    void syncFloatTabs(DockContainer* container);
    void syncAllFloatTabs();   // 拖拽结束后把所有浮窗的页签带状态拉正一遍
    void pollTaskbarFloats();  // 最小化进任务栏的浮窗被点回来之后，把工具窗身位装回去

    // 拖拽的三个动作，与 PipeUI 一一对应
    void refreshDragTarget(const Point& globalPos);   // 算落点 + 画指示（refreshDropTarget）
    void refreshDragTargetImpl(const Point& globalPos);
    // 页签占位拖动：把"被拖那一页"在源页签条上让出的空槽刷成当前落点
    void updateTabPlaceholders();
    void raiseDragGhost();                            // 把跟手窗提到指示层之上（TOPMOST 同级按 z 序叠）
    void detachDragWindow(const Point& globalPos);    // 脱成真浮窗（detachToFloatingWindow）
    bool isOverSourceTitleBar(const Point& globalPos) const;
    void startDragPolling();
    void stopDragPolling();
    void pollDragCursor();

    // 浮出前它所在的那一格（重启后靠它把面板停回原位）
    struct FloatOrigin {
        Splitter* splitter = nullptr;
        std::string path;        // 父分割器在树里的下标路径，根为 ""
        int index = -1;          // 插回父分割器的位置
        std::vector<int> sizes;  // 父分割器的分配比例
    };
    FloatOrigin detachWithOrigin(DockArea* area);
    DockAreaPlacement resolveOrigin(const FloatOrigin& origin) const;
    // 把一块区域从浮窗里摘出来。keepOrigin 非空时把它的"原位"交给调用方（回停靠点用），
    // 否则挪给浮窗里剩下的那块继续当主区域，免得丢掉回到原分割位置的能力。
    void releaseFloatWindow(DockArea* area, FloatOrigin* keepOrigin = nullptr);
    struct HiddenGroup {
        DockArea* area;
        DockSide side;
        int extent;
        FloatOrigin origin;
    };

    DockContainer* container_ = nullptr;
    DockStyle style_;
    mutable DockStyle cachedStyle_;
    bool hasStyle_ = false;
    Widget* central_ = nullptr;
    DockWidget* centralDock_ = nullptr;
    DockManager* workspace_ = nullptr;
    bool workspaceTabBar_ = false;   // 工作区里那套内层停靠世界（可空）
    DockFeatures centralFeatures_ = 0;
    std::vector<DockWidget*> docks_;
    std::vector<DockAutoHideBar*> bars_;
    std::vector<Widget*> pendingDelete_;

    std::map<DockWidget*, ViewMode> modes_;
    std::map<DockArea*, Window*> floatWindows_;
    std::map<DockArea*, FloatOrigin> floatOrigin_;   // 浮出前的原位（树路径 + 索引 + 比例）
    std::vector<HiddenGroup> hiddenGroups_;
    Timer autoHideTimer_;
    DockArea* expandedArea_ = nullptr;
    DockAutoHideLabelMode labelMode_ = DockAutoHideLabelMode::IconAndText;
    DockAutoHideTabOrientation tabOrientation_ = DockAutoHideTabOrientation::FollowSide;
    DockAutoHideTabMode tabMode_ = DockAutoHideTabMode::DockTabs;
    bool flyoutResizable_ = true;
    bool areaSplitting_ = true;
    bool keyboardNavigation_ = true;
    TitleBarButtonFactory buttonFactory_;
    std::shared_ptr<int> lifetime_ = std::make_shared<int>(0);
    Window* closeHookHost_ = nullptr;

    std::map<std::string, std::string> perspectives_;

    // 拖拽状态
    DockWidget* dragging_ = nullptr;
    DockArea* dragSourceArea_ = nullptr;
    // 拖拽跟手的是"真浮窗"（PipeUI detachToFloatingWindow 那套）：
    // 起手就把这块区域脱成一扇普通顶层窗口，内容、外框、圆角、阴影全是真的，
    // 松手有落点就停回去，没落点就留在原地当浮动面板。
    Window* dragWindow_ = nullptr;
    DockArea* dragArea_ = nullptr;     // dragWindow_ 里装的那块区域
    bool dragOwnsWindow_ = false;      // 这扇窗是不是本次拖拽新建的
    bool dragFromFloat_ = false;       // 这趟移动的是已有浮窗，Esc 时恢复它的位置
    bool dragWholeArea_ = false;
    int dragOriginActive_ = -1;
    Rect dragWindowOriginal_;
    bool dragWindowMaximized_ = false;
    DockSide dragAutoHideSide_ = DockSide::None;
    DockArea* dragAutoHideTarget_ = nullptr;
    int dragAutoHideIndex_ = -1;
    Rect dragSnap_;
    bool dragSnapMaximize_ = false;
    // PipeUI 的 16ms 轮询：脱成真窗之后鼠标消息未必还落在主窗（新窗压在指针底下、
    // 捕获也可能丢），只靠 mouseMove 会出现"拖着拖着不跟手"。轮询光标 + 左键状态，
    // 跟手和"松手"都从轮询里来，跟手就一定不会断。
    Timer dragPollTimer_;
    int dragPollTicks_ = 0;
    // 有浮窗被最小化进任务栏时跑：看到它不再是 iconic（用户从任务栏点回来了），
    // 就把 TOOLWINDOW + TOPMOST 加回去。iconic 状态下收不到帧，只能靠定时器。
    Timer taskbarPollTimer_;
    // 脱出后的抓取点（光标相对浮窗左上角），起手时按 PipeUI 的 (80,24) 定，脱出时夹进标题带
    Point dragAnchor_ = Point(80, 24);
    DockArea* dragOriginArea_ = nullptr;   // Esc 取消要放回的地方
    int dragOriginIndex_ = -1;
    std::unique_ptr<DockDropPreview> preview_;
    DockArea* hoverArea_ = nullptr;
    DockDropTarget target_;
    DockContainer* dropContainer_ = nullptr;   // 落点所在的容器（主树，或某扇浮窗自己的树）
    // 跨 HWND：拖拽可能落在另一个顶层窗口上（浮窗 ←→ 主窗）
    Window* dragHost_ = nullptr;         // 起手时的宿主窗口（ghost 画在这里）
    // 拖到容器外松手时的落点（屏幕坐标）：浮窗就落在手松开的地方，
    // 而不是永远弹回"主窗左上偏 120,80"那个固定位置。
    Point floatDropPos_;
    bool hasFloatDropPos_ = false;
    // 拖拽起手时的"按原尺寸浮出"：浮窗尺寸保持被拖面板的当前大小，
    // 否则会先弹成 sizeHint 再跟手，看着是跳一下。
    Size pendingFloatSize_;
    bool hasPendingFloatSize_ = false;
    DockFlyout* flyout_ = nullptr;
};

}  // namespace nui

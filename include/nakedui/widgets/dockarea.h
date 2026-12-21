// NakedUI - DockArea（一组页签 + 标题带）
//
// 一个 DockArea 就是"一条标题带 + 一块内容区"，里面可以有多个 DockWidget 当页签。
// 标题带永远显示 —— 只有一块面板的区域照样有标题带（关/浮/收的入口不能因为
// "只剩一个面板"就消失），这一点和 PipeUI 的 DockAreaWidget 一致。
//
// 标题带上的按键自绘，不用子控件：页签宽度要随文本算、要能被拖着走、
// 还要在拖动时整条带当"拖拽手柄"，做成按钮子控件反而更绕。
#pragma once
#include "nakedui/anim/hover.h"

#include "nakedui/widgets/docktypes.h"
#include "nakedui/core/widget.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace nui {

class DockWidget;
class DockContainer;
class DockManager;
namespace detail { class PageSlide; }

// 标题带右侧的按钮。顺序与语义完全照 PipeUI 的 DockAreaTitleBar：
//   停靠区：页签条 → 图钉(自动隐藏) → 浮动 → 关闭
//   浮窗组：页签条 → 图钉 → 关闭当前页，停回主窗由窗体标题栏处理
// 早先这里还有一枚"≡ 菜单"键（右键菜单入口），PipeUI 的 dock 里没有这枚键，
// 已去掉；右键菜单改挂在页签上（右键点页签弹同一份菜单）。
enum class DockTitleButton {
    None,
    Dock,       // 从自动隐藏区域停靠回主容器
    AutoHide,   // 收进自动隐藏侧栏（图钉）
    Float,      // 浮出成独立窗口
    Close,
};

// 标题带：页签条 + 右侧按键。
class DockTitleBar : public Widget {
public:
    explicit DockTitleBar(DockArea* area);

    DockArea* area() const { return area_; }

    int tabAt(const Point& p) const;      // -1 = 不在任何页签上
    Rect tabRect(int index) const;
    Rect tabStripRect() const;
    int tabInsertionIndex(const Point& p) const;
    void paintTabInsertion(Canvas& c, int index) const;
    // 占位拖动：拖起的那枚页签在条上让出一个空槽，其余页签回流绕开它，
    // 空槽画成一块浅色占位；落点由 paintTabInsertion 在槽边画一条分割线。
    //   dragged = 被拖页签在 docks() 里的下标；insert = 落点（0..count，原下标口径）
    void setDragState(int dragged, int insert);
    void clearDragState();
    bool hasDragState() const { return dragTab_ >= 0; }
    // 活动页签切换：从旧页签几何滑到新页签（DockArea::setCurrentIndex 调用）
    void beginTabSwitch(const Rect& from);
    Rect buttonRect(DockTitleButton b) const;
    DockTitleButton buttonAt(const Point& p) const;

    // 页签放不下时，页签条两端出现 « / » 两个滚动位（与 PipeUI 的 PipeTabBar 滚动键同语义：
    // 页签保持最小可读宽度，靠滚动看全部，不再把每枚压成一条缝）。
    bool scrollNeeded() const;
    Rect scrollRect(bool rightSide) const;
    void scrollBy(int delta);
    bool scrollAnimating() const { return scroll01_ < 0.999f; }
    void ensureTabVisible(int index);
    void setCustomButtons(std::vector<Widget*> buttons);
    void resizeEvent(const Size& oldSize) override;

    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    void paint(Canvas& c) override;

    bool mousePressEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool mouseDoubleClickEvent(MouseEvent& e) override;
    void leaveEvent() override;
    bool focusGlow(FocusGlowSpec& out) const override;
    int shadowExtent() const override { return dp(10); }

    // 键盘：左右键切页签，Ctrl+W 关当前页，回车把焦点交给内容
    bool keyPressEvent(KeyEvent& e) override;
    bool acceptsFocus() const override { return true; }

private:
    // 标题带这一帧的页签排布：rects 与 docks 同下标，看不见的给空矩形
    struct TabLayout {
        std::vector<Rect> rects;     // 与 docks() 同下标；看不见的给空矩形
        std::vector<int> order;      // 条上从左到右的实际顺序（-1 = 拖动让出的空槽）
        bool overflow = false;
        int first = 0;               // order[] 里的可视起点
        int last = -1;               // order[] 里的可视终点
    };
    TabLayout layoutTabs() const;
    TabLayout layoutTabsForScroll(int scrollIndex) const;
    void startScrollTo(int next);
    void resetScrollAnimation();
    std::vector<int> naturalTabWidths() const;
    bool canScrollRight() const;
    bool workspaceTabStyle() const;
    Rect tabCloseRect(int index) const;
    int tabCloseAt(const Point& p) const;

    DockArea* area_ = nullptr;
    int hoverTab_ = -1;
    int hoverTabClose_ = -1;   // 工作区页签上的关闭键悬停下标
    detail::ItemHover<int> tabFade_;
    detail::ItemHover<int> buttonFade_, arrowFade_, closeFade_;
    DockTitleButton hoverButton_ = DockTitleButton::None;
    int scroll_ = 0;        // 第一个可见页签
    int hoverArrow_ = 0;    // -1 左箭头 / +1 右箭头 / 0 无
    std::vector<Rect> scrollFromRects_;  // 翻页动画起点（旧可视页签几何，按 docks 下标）
    float scroll01_ = 1.f;  // 0 -> 1：翻页时页签条从旧排布滑到新排布
    int scrollShiftPx_ = 0; // 翻页动画起始位移（pixels）：向右翻页为正，向左翻页为负
    bool dragging_ = false;
    bool dragToManager_ = false;   // 已经交给管理器接管（跟手浮窗 / 落点预览）
    bool dragArea_ = false;
    int activeBeforePress_ = -1;
    int dragTab_ = -1;      // 占位拖动：被拖页签的下标
    int dragInsert_ = -1;   // 占位拖动：落点下标
    std::vector<Widget*> customButtons_;
    Point dragStart_;
    Rect activeFrom_;        // 活动页签切换动画的起点几何
    float activeAnim_ = 1.f; // 0 -> 1：活动页签底板从旧位置滑到当前位置
    std::vector<Rect> reflowFrom_; // 拖动让位动画的起点几何（与 docks 同下标）
    float reflow01_ = 1.f;         // 0 -> 1：其余页签滑到让位后的新位置
};

// 一组页签的容器。
class DockArea : public Widget {
public:
    DockArea(DockManager* manager, DockContainer* container, Widget* parent = nullptr);
    ~DockArea() override;

    DockManager* manager() const { return manager_; }
    DockContainer* container() const { return container_; }
    // 区域换宿主容器（浮窗现在自己有 DockContainer，区域在"主树 ↔ 浮窗树"之间搬家）
    void setContainer(DockContainer* c) { container_ = c; }

    void addDockWidget(DockWidget* dock, int index = -1);
    void removeDockWidget(DockWidget* dock, bool destroy = false);
    // 全部摘下来（恢复布局前清壳用），不销毁
    void takeDockWidgets();

    const std::vector<DockWidget*>& docks() const { return docks_; }
    int count() const { return static_cast<int>(docks_.size()); }
    DockWidget* dockAt(int index) const;
    int indexOf(const DockWidget* w) const;

    DockWidget* currentDock() const;
    int currentIndex() const { return current_; }
    void setCurrentIndex(int index);

    DockTitleBar* titleBar() const { return titleBar_; }
    void setTitleBarVisible(bool visible);
    // 单页时自动收页签带（浮窗用：一页就是一个普通窗体，多页才需要标签）。
    // 开上之后页数变化由区域自己重算，不需要外部再挨个盯 tabsChanged。
    void setTitleBarAutoHide(bool on);
    bool titleBarAutoHide() const { return titleBarAutoHide_; }
    // 标题带上的关闭键：nullopt = 跟着当前页的能力位走（默认，PipeUI 的老规矩），
    // true/false = 这一块区域自己说了算（工作区的文档页签就靠它默认常显）。
    void setCloseButtonVisible(std::optional<bool> on);
    std::optional<bool> closeButtonVisible() const { return closeButton_; }
    void setContentMargin(int margin);
    Rect contentRect() const;

    // 区域在容器坐标系里的矩形（跨分割器用）
    Rect rectInContainer() const;

    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    void paint(Canvas& c) override;
    void paintTreeCulled(Canvas& c, const Rect& cull) override;
    void resizeEvent(const Size& oldSize) override;
    bool keyPressEvent(KeyEvent& e) override;

    // 区域空了（最后一个面板被摘走）
    Signal<DockArea*> becameEmpty;
    Signal<> currentChanged;
    // 页签数量变化（增、删、整组摘下）。浮窗靠它决定"还剩一页时收起页签带"。
    Signal<> tabsChanged;

private:
    friend class DockManager;
    friend class DockTitleBar;
    void setWindowContent(bool on);
    Rect frameContentsRect() const;
    void layoutTitleBar();
    void layoutDocks();
    void refreshTitleBarAuto();

    DockManager* manager_ = nullptr;
    DockContainer* container_ = nullptr;
    DockTitleBar* titleBar_ = nullptr;
    std::vector<DockWidget*> docks_;
    int current_ = -1;
    int contentMargin_ = 6;
    bool windowContent_ = false;
    bool titleBarAutoHide_ = false;
    std::optional<bool> closeButton_;
    std::unique_ptr<detail::PageSlide> pageSlide_;
    void slidePageRect(float t, int direction, int distance, const Guard& oldG, const Guard& newG,
                       bool done);
};

}  // namespace nui

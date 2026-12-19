// NakedUI - 自动隐藏：侧边条 + 弹出面板
//
// 收进侧边条的面板不在容器树上（不占布局），只在对应那条边留一枚竖排小标签。
// 点标签 → 弹出面板（浮层，压在容器上，不改变布局）；鼠标移出 / Esc / 再点一次
// → 收回。这是 PipeUI 里 AutoHideDockContainer 的行为，只是这里用浮层做，
// 而不是另建一个顶层窗口 —— 单窗口应用里没必要多一个 HWND。
#pragma once

#include "nakedui/widgets/docktypes.h"
#include "nakedui/core/widget.h"

#include <string>
#include <vector>

namespace nui {

class DockManager;
class DockArea;
class DockWidget;

class DockAutoHideBar : public Widget {
public:
    DockAutoHideBar(DockManager* manager, DockSide side, Widget* parent = nullptr);

    DockSide side() const { return side_; }
    void addDock(DockWidget* dock);
    void removeDock(DockWidget* dock);
    bool hasDock(const DockWidget* dock) const;
    const std::vector<DockWidget*>& docks() const { return docks_; }

    // 条宽（左右）或条高（上下）
    int extent() const;

    Rect tabRect(int index) const;
    int tabAt(const Point& p) const;
    int cellCount() const { return static_cast<int>(cells_.size()); }
    DockArea* areaAt(int cell) const;
    void setAreas(std::vector<DockArea*> areas, DockAutoHideTabMode mode,
                  DockAutoHideLabelMode label, DockAutoHideTabOrientation orientation);
    void setDropMarker(int cell, bool insertion);

    // 当前展开的那一格的标签保持"选中"底色。面板不再压住收边条以后，这一格要是
    // 不标出来，面板开着的时候整条看着像没人选 —— PipeUI 里它一直是高亮的。
    void setActiveDock(DockWidget* dock);
    DockWidget* activeDock() const { return active_; }

    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    void paint(Canvas& c) override;
    bool mousePressEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    bool mouseDoubleClickEvent(MouseEvent& e) override;
    void leaveEvent() override;
    bool focusGlow(FocusGlowSpec& out) const override;
    int shadowExtent() const override { return dp(10); }

    // 点标签：请求管理器弹出
    Signal<DockWidget*> activated;

private:
    DockManager* manager_ = nullptr;
    DockSide side_ = DockSide::Left;
    std::vector<DockWidget*> docks_;
    std::vector<DockWidget*> cells_;
    DockAutoHideLabelMode labelMode_ = DockAutoHideLabelMode::IconAndText;
    DockAutoHideTabOrientation orientation_ = DockAutoHideTabOrientation::FollowSide;
    bool rotated() const;
    int cellExtent(int index) const;
    int hover_ = -1;
    int lastHover_ = -1;
    float hover01_ = 0.f;
    int dropCell_ = -1;
    bool insertMarker_ = false;
    DockWidget* active_ = nullptr;
};

// 自动隐藏面板的弹出层：同一个 DockWidget 临时搬进来显示。
class DockFlyout : public Widget {
public:
    DockFlyout(DockManager* manager, DockSide side, DockWidget* dock);
    DockFlyout(DockManager* manager, DockSide side, DockArea* area, bool single);
    ~DockFlyout() override;
    void position(const Rect& container, int extent);
    // 入场要不要滑动动画。默认开；收边条那条（管理器自己开）关掉：落点在容器区，
    // 从窗口外滑进来必然横穿收边条，横穿那几帧会让竖条看起来闪一下。
    void setEnterAnimation(bool enabled) { enterAnimated_ = enabled; }
    bool enterAnimation() const { return enterAnimated_; }
    void setResizable(bool enabled) { resizable_ = enabled; }
    bool isResizing() const { return resizing_; }
    void detachArea();

    DockWidget* dock() const;
    DockSide side() const { return side_; }

    void open(const Rect& clientRect, const Rect& barRect);
    void close();

    void paint(Canvas& c) override;
    void resizeEvent(const Size& oldSize) override;
    bool mousePressEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool keyPressEvent(KeyEvent& e) override;
    bool animate(double dtMs) override;
    bool acceptsFocus() const override { return true; }

private:
    DockManager* manager_ = nullptr;
    DockSide side_ = DockSide::Left;
    Rect resizeGrip() const;
    bool vertical() const;
    Rect frameFor(float progress) const;
    DockArea* area_ = nullptr;
    DockWidget* directDock_ = nullptr;
    bool single_ = true;
    bool titleWasVisible_ = true;
    bool resizable_ = true;
    bool resizing_ = false;
    bool animatedIn_ = false;
    bool enterAnimated_ = true;
    float progress_ = 0.f;
    Point resizeStart_;
    int startExtent_ = 0;
    Rect target_;
};

}  // namespace nui
// NakedUI - 自动隐藏：侧边条 + 弹出面板
//
// 收进侧边条的面板不在容器树上（不占布局），只在对应那条边留一枚竖排小标签。
// 点标签 → 弹出面板（浮层，压在容器上，不改变布局）；鼠标移出 / Esc / 再点一次
// → 收回。这是 PipeUI 里 AutoHideDockContainer 的行为，只是这里用浮层做，
// 而不是另建一个顶层窗口 —— 单窗口应用里没必要多一个 HWND。
#pragma once

#include "nakedui/widgets/docktypes.h"
#include "nakedui/widget.h"

#include <string>
#include <vector>

namespace nui {

class DockManager;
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

    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    void paint(Canvas& c) override;
    bool mousePressEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    void leaveEvent() override;

    // 点标签：请求管理器弹出
    Signal<DockWidget*> activated;

private:
    DockManager* manager_ = nullptr;
    DockSide side_ = DockSide::Left;
    std::vector<DockWidget*> docks_;
    int hover_ = -1;
};

// 自动隐藏面板的弹出层：同一个 DockWidget 临时搬进来显示。
class DockFlyout : public Widget {
public:
    DockFlyout(DockManager* manager, DockSide side, DockWidget* dock);
    ~DockFlyout() override;

    DockWidget* dock() const { return dock_; }
    DockSide side() const { return side_; }

    void open(const Rect& clientRect, const Rect& barRect);
    void close();

    void paint(Canvas& c) override;
    void resizeEvent(const Size& oldSize) override;
    bool mousePressEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    bool keyPressEvent(KeyEvent& e) override;
    bool animate(double dtMs) override;
    bool acceptsFocus() const override { return true; }

private:
    DockManager* manager_ = nullptr;
    DockSide side_ = DockSide::Left;
    DockWidget* dock_ = nullptr;
    float enter01_ = 0.f;
    bool closing_ = false;
};

}  // namespace nui
// NakedUI - 独立顶层弹出窗口
//
// 与窗口内浮层链（Window::addOverlay）并存：PopupWindow 是一扇真正独立的
// WS_POPUP 顶层窗，有自己的 HWND 与逐像素透明分层表面，可以越出 owner 主窗
// 边界显示（贴屏时按所在显示器工作区翻转/夹紧）。
#pragma once

#include "nakedui/core/placement.h"
#include "nakedui/core/window.h"

namespace nui {

class PopupWindow : public Window {
public:
    // content 所有权归本窗口（作为子控件，随弹窗一起销毁）。
    // activate=false 给输入型下拉等不能抢焦点的场景用。
    explicit PopupWindow(Window* owner, Widget* content = nullptr, bool activate = true, bool shadow = true,
                         bool backdropBlur = true);
    ~PopupWindow() override;

    // owner 主窗口（弹窗家族根窗口）
    Window* ownerWindow() const { return ownerRoot_; }
    PopupWindow* parentPopup() const { return parentPopup_; }
    void setParentPopup(PopupWindow* parent);
    // 显示并播放与窗口内浮层一致的打开缩放动画（0.90 → 1）。
    void show();

    Widget* content() const { return content_; }
    void refitContent() { lastTrackedAnchorGlobal_ = Rect(); refreshPopupAnchor(); }
    void setContent(Widget* content);

    // 卡片（不含透明阴影留白）在弹窗客户区内的矩形（物理像素）
    Rect cardRect() const { return popupCardRect(); }

    // anchorGlobal：锚点在虚拟桌面上的物理像素矩形；cardSize 为物理像素。
    // gapDp/marginDp 是逻辑 dp；maxHeightDp > 0 时把卡片高度限制在该逻辑高度内（由内容自己滚动）。
    void placeAnchored(const Rect& anchorGlobal, const Size& cardSize, Placement pref = Placement::Auto,
                       int gapDp = 4, int marginDp = 8, int maxHeightDp = 0);
    void placeAnchored(const Rect& anchorGlobal, Placement pref = Placement::Auto, int gapDp = 4,
                       int marginDp = 8, int maxHeightDp = 0);

    // 让弹窗跟随锚点控件：anchorLocal 为锚点矩形在 anchor 局部坐标中的位置。
    // 当锚点所在的滚动区域滚动（或位置变化）时，由 owner 窗口通知并按同一套
    // placeAnchored 规则重新贴合。带 cardSize 的重载用于内容尺寸由调用方锁定的场景。
    void followAnchorWidget(Widget* anchor, const Rect& anchorLocal, Placement pref = Placement::Auto,
                            int gapDp = 4, int marginDp = 8, int maxHeightDp = 0);
    void followAnchorWidget(Widget* anchor, const Rect& anchorLocal, const Size& cardSize,
                            Placement pref = Placement::Auto, int gapDp = 4, int marginDp = 8,
                            int maxHeightDp = 0);

    // 关闭弹窗：隐藏、通知 dismissed、从 owner 弹窗栈摘除，并在本轮事件结束后释放自身。
    void dismiss();
    bool isDismissing() const { return dismissing_; }

    Signal<> dismissed;

protected:
    bool closeRequested() override;
    void refreshPopupAnchor() override;

private:
    void finishDismiss();
    void setTrackedAnchor(Widget* anchor, const Rect& anchorLocal, const Size* cardSize, Placement pref,
                          int gapDp, int marginDp, int maxHeightDp);

    Window* ownerRoot_ = nullptr;
    Guard ownerGuard_;
    PopupWindow* parentPopup_ = nullptr;
    Widget* content_ = nullptr;
    bool dismissing_ = false;

    Widget* trackedAnchor_ = nullptr;
    Guard trackedAnchorGuard_;
    Rect trackedAnchorLocal_;
    Size trackedCardSize_;
    bool trackedHasCardSize_ = false;
    Placement trackedPref_ = Placement::Auto;
    int trackedGapDp_ = 4;
    int trackedMarginDp_ = 8;
    int trackedMaxHeightDp_ = 0;
    Rect lastTrackedAnchorGlobal_;  // 空矩形 = 尚未定位
};

// 按统一口径创建并定位一个顶层弹出面板宿主（内容所有权转交宿主）。
// 调用方设置好回调后再调用 host->show()。anchor 为触发控件，anchorLocal 为其局部坐标中的锚点矩形。
PopupWindow* createTopLevelPanel(Window* owner, Widget* content, Widget* anchor, const Rect& anchorLocal,
                                 Placement pref = Placement::Auto, int gapDp = 4, int marginDp = 8,
                                 int maxHeightDp = 0, bool activate = true, bool backdropBlur = true);
// 内容尺寸由调用方锁定的版本（如 ComboBox 下拉、表格筛选面板）。
PopupWindow* createTopLevelPanel(Window* owner, Widget* content, Widget* anchor, const Rect& anchorLocal,
                                 const Size& cardSize, Placement pref = Placement::Auto, int gapDp = 4,
                                 int marginDp = 8, int maxHeightDp = 0, bool activate = true,
                                 bool backdropBlur = true);

} // namespace nui

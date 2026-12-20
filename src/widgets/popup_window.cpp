#include "nakedui/widgets/popup_window.h"

#include "nakedui/core/dispatch.h"
#include "nakedui/core/placement.h"
#include "platform/platform.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace nui {

PopupWindow::PopupWindow(Window* owner, Widget* content, bool activate, bool shadow, bool backdropBlur)
    : Window(std::string()) {
    configureAsPopup(owner, activate, shadow, backdropBlur, 8);
    ownerRoot_ = popupOwner();
    if (ownerRoot_) ownerGuard_ = ownerRoot_->guard();
    if (content) setContent(content);
    setResizable(false);
    setMaximizable(false);
    setTitleBarDoubleClickEnabled(false);
}

PopupWindow::~PopupWindow() {
    if (ownerRoot_ && ownerGuard_.alive()) ownerRoot_->unregisterPopupWindow(this);
    ownerRoot_ = nullptr;
}

void PopupWindow::setParentPopup(PopupWindow* parent) {
    parentPopup_ = parent;
    setPopupParentWindow(parent);
}

void PopupWindow::setContent(Widget* content) {
    content_ = content;
    setPopupContent(content);
    if (content) {
        const int radius = std::max(0, content->overlayCornerRadius());
        if (radius > 0) setPopupRadiusDp(radius);
    }
}

void PopupWindow::placeAnchored(const Rect& anchorGlobal, const Size& cardSize, Placement pref, int gapDp,
                                int marginDp, int maxHeightDp) {
    const float s = scaleFactor();
    auto px = [s](int logical) { return static_cast<int>(std::lround(logical * s)); };

    const int cx = anchorGlobal.x + anchorGlobal.w / 2;
    const int cy = anchorGlobal.y + anchorGlobal.h / 2;
    const int screenIndex = detail::platformScreenIndexAtPoint(cx, cy);
    Rect work = detail::platformScreenWorkRect(screenIndex);
    if (work.isEmpty()) work = detail::platformScreenRect(screenIndex);
    if (work.isEmpty()) work = Rect(0, 0, std::max(cardSize.w, 1), std::max(cardSize.h, 1));

    const int gap = px(gapDp);
    const int margin = px(marginDp);
    Size card = cardSize;
    // 先按工作区夹宽高，再按 maxHeightDp 截高（超出的内容交给控件自己滚动）。
    const int availW = std::max(1, work.w - margin * 2);
    const int availH = std::max(1, work.h - margin * 2);
    if (card.w > availW) card.w = availW;
    if (maxHeightDp > 0) {
        const int cap = std::max(px(40), std::min(px(maxHeightDp), availH));
        if (card.h > cap) card.h = cap;
    }
    if (card.h > availH) card.h = availH;
    card.w = std::max(1, card.w);
    card.h = std::max(1, card.h);

    // 卡片窗口与内容严格同尺寸；投影由后端伴生分层窗按 popupShadowPadding()
    // 向外扩展绘制，不再把 pad 塞进弹窗几何里（否则窗口/命中区会比内容大一圈）。
    setPopupPadding(0);
    if (content_) content_->setGeometry(Rect(0, 0, card.w, card.h));

    const Rect anchorLocal(anchorGlobal.x - work.x, anchorGlobal.y - work.y, anchorGlobal.w, anchorGlobal.h);
    const PlacementResult pr = placeOverlay(anchorLocal, card, Size(work.w, work.h), pref, gap, margin);
    const Point cardGlobal(work.x + pr.pos.x, work.y + pr.pos.y);
    Window::setGeometry(Rect(cardGlobal.x, cardGlobal.y, card.w, card.h));

    // 打开动画围绕"卡片上离锚点最近的那条边"展开，和窗口内浮层从触发点长出来一致。
    Point origin(card.w / 2, card.h / 2);
    const int acx = anchorLocal.x + anchorLocal.w / 2;
    const int acy = anchorLocal.y + anchorLocal.h / 2;
    if (pr.pos.y >= anchorLocal.y + anchorLocal.h) {
        origin = Point(std::clamp(acx - pr.pos.x, 0, card.w), 0);
    } else if (pr.pos.y + card.h <= anchorLocal.y) {
        origin = Point(std::clamp(acx - pr.pos.x, 0, card.w), card.h);
    } else if (pr.pos.x >= anchorLocal.x + anchorLocal.w) {
        origin = Point(0, std::clamp(acy - pr.pos.y, 0, card.h));
    } else if (pr.pos.x + card.w <= anchorLocal.x) {
        origin = Point(card.w, std::clamp(acy - pr.pos.y, 0, card.h));
    }
    setPopupRevealOrigin(origin);
}

void PopupWindow::placeAnchored(const Rect& anchorGlobal, Placement pref, int gapDp, int marginDp, int maxHeightDp) {
    if (!content_) return;
    // 先按锚点所在显示器对齐 DPI，再向内容要 sizeHint：跨不同缩放副屏时内容不会按主屏 scale 算歪。
    const int cx = anchorGlobal.x + anchorGlobal.w / 2;
    const int cy = anchorGlobal.y + anchorGlobal.h / 2;
    const int screenIndex = detail::platformScreenIndexAtPoint(cx, cy);
    const float targetScale = detail::platformScreenScale(screenIndex);
    if (targetScale > 0.f) setPopupScaleFactor(targetScale);
    placeAnchored(anchorGlobal, content_->sizeHint(), pref, gapDp, marginDp, maxHeightDp);
}

void PopupWindow::setTrackedAnchor(Widget* anchor, const Rect& anchorLocal, const Size* cardSize, Placement pref,
                                   int gapDp, int marginDp, int maxHeightDp) {
    trackedAnchor_ = anchor;
    trackedAnchorGuard_ = anchor ? anchor->guard() : Guard();
    trackedAnchorLocal_ = anchorLocal;
    trackedHasCardSize_ = cardSize != nullptr;
    if (cardSize) trackedCardSize_ = *cardSize;
    trackedPref_ = pref;
    trackedGapDp_ = gapDp;
    trackedMarginDp_ = marginDp;
    trackedMaxHeightDp_ = maxHeightDp;
    lastTrackedAnchorGlobal_ = Rect();
    refreshPopupAnchor();
}

void PopupWindow::followAnchorWidget(Widget* anchor, const Rect& anchorLocal, Placement pref, int gapDp,
                                     int marginDp, int maxHeightDp) {
    setTrackedAnchor(anchor, anchorLocal, nullptr, pref, gapDp, marginDp, maxHeightDp);
}

void PopupWindow::followAnchorWidget(Widget* anchor, const Rect& anchorLocal, const Size& cardSize, Placement pref,
                                     int gapDp, int marginDp, int maxHeightDp) {
    setTrackedAnchor(anchor, anchorLocal, &cardSize, pref, gapDp, marginDp, maxHeightDp);
}

void PopupWindow::refreshPopupAnchor() {
    if (!trackedAnchor_) return;
    if (!trackedAnchorGuard_.alive()) {
        trackedAnchor_ = nullptr;
        lastTrackedAnchorGlobal_ = Rect();
        if (!dismissing_) dismiss();
        return;
    }
    const Point tl = trackedAnchor_->mapToGlobal(Point(trackedAnchorLocal_.x, trackedAnchorLocal_.y));
    const Rect anchorGlobal(tl.x, tl.y, std::max(1, trackedAnchorLocal_.w), std::max(1, trackedAnchorLocal_.h));
    if (!lastTrackedAnchorGlobal_.isEmpty() && anchorGlobal == lastTrackedAnchorGlobal_) return;
    lastTrackedAnchorGlobal_ = anchorGlobal;
    if (trackedHasCardSize_) {
        placeAnchored(anchorGlobal, trackedCardSize_, trackedPref_, trackedGapDp_, trackedMarginDp_,
                      trackedMaxHeightDp_);
    } else {
        placeAnchored(anchorGlobal, trackedPref_, trackedGapDp_, trackedMarginDp_, trackedMaxHeightDp_);
    }
}

void PopupWindow::show() {
    startPopupReveal();
    Window::show();
}

void PopupWindow::dismiss() {
    if (dismissing_) return;
    dismissing_ = true;
    trackedAnchor_ = nullptr;
    trackedAnchorGuard_ = Guard();
    lastTrackedAnchorGlobal_ = Rect();
    // 一进入关闭动画就放行 owner 点击：不再等动画播放完才恢复按钮响应。
    setPopupBlocksOwnerInput(false);

    // 先关子级（级联子菜单）再关自己。
    if (ownerRoot_ && ownerGuard_.alive()) {
        std::vector<Window*> children;
        for (Window* p : ownerRoot_->popupWindows()) {
            if (p && p != this && p->popupParentWindow() == this) children.push_back(p);
        }
        for (auto it = children.rbegin(); it != children.rend(); ++it) {
            if (*it) (*it)->frameClose();
        }
    }

    // 关闭动画：卡片与阴影从 1 缩到 0.90（与打开动画反向），结束后再隐藏、摘除、销毁。
    const Guard life = guard();
    startPopupHide([this, life]() {
        if (!life.alive()) return;
        finishDismiss();
    });
}

void PopupWindow::finishDismiss() {
    hide();

    if (ownerRoot_ && ownerGuard_.alive()) {
        ownerRoot_->unregisterPopupWindow(this);
        const bool parentAlive = parentPopup_ && parentPopup_->guard().alive() && parentPopup_->isShown();
        Window* refocus = parentAlive ? static_cast<Window*>(parentPopup_) : ownerRoot_;
        if (refocus && refocus->isShown()) refocus->raiseToFront();
    }
    dismissed.emit();
    // 可能在点击/按键派发过程中被触发：延后到本轮事件结束再释放，避免回调栈 UAF。
    post([this]() { delete this; });
}

namespace {
PopupWindow* makeTopLevelPanelHost(Window* owner, Widget* content, Widget* anchor, bool activate,
                                   bool backdropBlur) {
    if (!owner || !content || !anchor) return nullptr;
    auto* host = new PopupWindow(owner->popupFamilyRoot(), nullptr, activate, true, backdropBlur);
    host->setContent(content);
    // 弹出面板的派生透明度判定：触发部件自身或祖先处于透明子树时，弹层内容一并派生；
    // 普通不透明区域弹出的菜单/下拉仍按原样绘制，不受影响。
    if (anchor && anchor->inDerivedSurfaceOpacityTree()) content->setDerivedSurfaceOpacity(true);
    return host;
}
} // namespace

PopupWindow* createTopLevelPanel(Window* owner, Widget* content, Widget* anchor, const Rect& anchorLocal,
                                 Placement pref, int gapDp, int marginDp, int maxHeightDp, bool activate,
                                 bool backdropBlur) {
    PopupWindow* host = makeTopLevelPanelHost(owner, content, anchor, activate, backdropBlur);
    if (!host) return nullptr;
    host->followAnchorWidget(anchor, anchorLocal, pref, gapDp, marginDp, maxHeightDp);
    return host;
}

PopupWindow* createTopLevelPanel(Window* owner, Widget* content, Widget* anchor, const Rect& anchorLocal,
                                 const Size& cardSize, Placement pref, int gapDp, int marginDp, int maxHeightDp,
                                 bool activate, bool backdropBlur) {
    PopupWindow* host = makeTopLevelPanelHost(owner, content, anchor, activate, backdropBlur);
    if (!host) return nullptr;
    host->followAnchorWidget(anchor, anchorLocal, cardSize, pref, gapDp, marginDp, maxHeightDp);
    return host;
}

bool PopupWindow::closeRequested() {
    dismiss();
    return false;
}

} // namespace nui
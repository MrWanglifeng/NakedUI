#include "nakedui/core/window.h"
#include "touch_state.h"

#include "nakedui/anim/anim.h"
#include "nakedui/core/application.h"
#include "nakedui/core/color_util.h"
#include "nakedui/core/engine.h"
#include "nakedui/core/layout.h"
#include "nakedui/core/placement.h"
#include "nakedui/core/tooltip.h"
#include "nakedui/graphics/stroke.h"
#include "platform/platform.h"
#include "platform/platform_window.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace nui {

namespace {
// w 是不是 root 本身或它的后代（浮层可能带子控件，关的时候要一并清引用）
bool isSelfOrDescendant(const Widget* w, const Widget* root) {
    for (const Widget* it = w; it; it = it->parent()) {
        if (it == root) return true;
    }
    return false;
}

// 弹出面板的默认投影（逻辑 dp）：两层叠出类似系统窗口的细软阴影——
// 一圈大模糊环境影 + 一圈贴近边缘的小模糊键影，比单层重阴影更细腻。
// 环境影刻意放得大而淡（24dp 模糊、0 收缩），让面板像"浮"起来；
// 键影只负责压住贴着桌面的那条接触线，模糊小、透明度低。
constexpr int kPopupShadowBlur = 24;
constexpr int kPopupShadowDy = 8;
constexpr int kPopupShadowSpread = 0;
constexpr int kPopupKeyBlur = 6;
constexpr int kPopupKeyDy = 2;
// 透明度随模糊半径加大而调低：模糊越大能量越散，同等 alpha 会显得发灰。
constexpr int kPopupShadowAlpha = 34;
constexpr int kPopupKeyAlpha = 40;

// 与 raster/shadow.cpp 的 shadowPadFor 同口径：3 * round(blur) + 1，再加偏移量。
int popupShadowExtentFor(int blurPx, int dyPx) {
    if (blurPx <= 0) return 0;
    int r = static_cast<int>(static_cast<float>(blurPx) + 0.5f);
    if (r < 1) r = 1;
    return 3 * r + 1 + dyPx + 1;
}
} // namespace

Window::Window(const std::string& title) : title_(title) {
    isWindow_ = true;
    visible_ = false;
    geo_ = Rect(0, 0, 900, 600);
    impl_.reset(detail::createWindowImpl(this));
    if (impl_) {
        impl_->setTitle(title_);
        scale_ = static_cast<float>(impl_->scaleFactor());
    }
    Application::instance().registerWindow(this);
}

Window::~Window() {
    // 独立弹窗归 owner 统一管理；owner 析构时逐个销毁之前先摘掉列表，防止析构里反写悬空。
    if (!popupWindows_.empty()) {
        std::vector<Window*> copy;
        copy.swap(popupWindows_);
        // 后进先删：级联子菜单一定晚于父菜单注册，先删子再删父不会留下悬空的 parentPopup。
        for (auto it = copy.rbegin(); it != copy.rend(); ++it) delete *it;
    }
    if (modalChild_) {
        Window* child = std::exchange(modalChild_, nullptr);
        child->modalOwner_ = nullptr;
        delete child;
    }
    detachModalOwner();
    Application::instance().unregisterWindow(this);
    if (toolTipTimer_) {
        Application::instance().stopTimer(toolTipTimer_);
        toolTipTimer_ = 0;
    }
    tooltip_ = nullptr;
    toolTipAnchor_ = nullptr;
    for (Widget* o : closingOverlays_) {
        if (!o) continue;
        releaseTransient(o);
        delete o;
    }
    closingOverlays_.clear();
    for (Widget* o : overlayWidgets_) {
        releaseTransient(o);
        delete o;
    }
    overlayWidgets_.clear();
    overlayPolicies_.clear();
    // 浮层中的焦点控件已经销毁，释放 Widget 子树前断开窗口身份，
    // 避免基类析构时回访已销毁的窗口成员、把自己当作仍有成员的 Window。
    isWindow_ = false;
    impl_.reset();
}

// ---------------------------------------------------------------- 独立顶层弹窗

void Window::registerPopupWindow(Window* popup) {
    if (!popup) return;
    if (std::find(popupWindows_.begin(), popupWindows_.end(), popup) == popupWindows_.end())
        popupWindows_.push_back(popup);
}

void Window::unregisterPopupWindow(Window* popup) {
    popupWindows_.erase(std::remove(popupWindows_.begin(), popupWindows_.end(), popup), popupWindows_.end());
}

Window* Window::popupFamilyRoot() const {
    if (!popupMode_) return const_cast<Window*>(this);
    const Window* p = popupOwner_;
    while (p && p->popupMode_ && p->popupOwner_) p = p->popupOwner_;
    return const_cast<Window*>(p ? p : this);
}

int Window::popupShadowPadding() const {
    if (!popupShadow_) return 0;
    const int blur = std::max(1, dp(kPopupShadowBlur));
    const int dy = dp(kPopupShadowDy);
    const int keyBlur = std::max(1, dp(kPopupKeyBlur));
    const int keyDy = dp(kPopupKeyDy);
    return std::max(popupShadowExtentFor(blur, dy), popupShadowExtentFor(keyBlur, keyDy)) + dp(2);
}

void Window::configureAsPopup(Window* owner, bool activate, bool shadow, bool backdropBlur, int radiusDp) {
    if (owner && owner->isPopup()) owner = owner->popupFamilyRoot();
    popupMode_ = true;
    popupOwner_ = owner;
    popupActivate_ = activate;
    popupShadow_ = shadow;
    popupBackdrop_ = backdropBlur;
    popupRadiusDp_ = std::max(0, radiusDp);
    frameless_ = true;
    resizable_ = false;
    maximizable_ = false;
    titleBarDoubleClick_ = false;
    // 弹窗永远铺满整个窗口矩形：没有系统非客户区。
    frameBorder_ = detail::WindowFrameBorder::None;
    if (impl_) {
        impl_->configurePopup(owner && owner->impl_ ? owner->impl_.get() : nullptr, activate);
        if (backdropBlur) impl_->setBackdropBlur(true, 28.f, 0.60f);
    }
    // 弹窗刚创建时 HWND 还停在默认位置（通常是主屏），必须先把缩放口径对齐 owner
    // 所在显示器，否则 owner 在另一块不同 DPI 的屏上时内容/定位会按错误的 scale 计算。
    if (owner && owner->scaleFactor() > 0.f) frameDpiChanged(owner->scaleFactor(), Rect());
    if (owner) owner->registerPopupWindow(this);
    syncPopupShadowLayer();
}

void Window::setPopupScaleFactor(float scale) {
    if (!popupMode_ || scale <= 0.f) return;
    if (std::fabs(scale - static_cast<float>(scale_)) < 1e-3f) return;
    if (impl_) impl_->setScaleFactor(scale);
    frameDpiChanged(scale, Rect());
}

void Window::setPopupRadiusDp(int radiusDp) {
    popupRadiusDp_ = radiusDp;
    syncPopupShadowLayer();
}

void Window::setPopupShadowEnabled(bool on) {
    popupShadow_ = on;
    syncPopupShadowLayer();
}

void Window::beginThemeFade() {
    // 只有真在屏上、且动效没被关掉时才播；否则保持 0（= 不蒙），行为与加这个功能之前一致。
    const int ms = theme().motionEnterMs > 0 ? theme().motionEnterMs : 180;
    anim::stopTransition(this, &themeFade01_);
    themeFade01_ = 0.f;
    if (ms <= 0 || !isShown() || !anim::allowsMotion(this)) return;
    // 线性推进即可：蒙皮 alpha 用的是三角波，缓动叠上去会让"到底色"那一瞬间对不准 50%。
    anim::tween(&themeFade01_, 0.f, 1.f, ms)->attach(this)->start();
    invalidateAll();
}

void Window::syncPopupShadowLayer() {
    if (!impl_ || !popupMode_) return;
    impl_->configurePopupShadow(popupShadow_, popupShadowPadding(), popupRadiusDp_);
}

namespace detail {

// 浮层/弹窗的进出场时长。原先直接吃 theme().motionEnterMs(180)/motionExitMs(140)，
// 大面板上"由小变大 + 上浮 8dp"在 180ms 内一闪而过，看不出位移过程。
// 这里给浮层单独定档（进场 300 / 退场 220），并且**取与主题值的较大者**：
// 主题想更慢仍然生效，想更快不会把浮层拖回"看不清"的区间。
int overlayOpenMs(int themeMs) { return std::max(kOverlayOpenMs, themeMs); }
int overlayCloseMs(int themeMs) { return std::max(kOverlayCloseMs, themeMs); }

RevealTransform revealTransform(float reveal, int sizeDp, const Rect& card, const Point& origin) {
    RevealTransform out;
    const float r = std::clamp(reveal, 0.f, 1.f);
    // 起始档：尺寸越大越接近 1（判据见 window.h：边缘位移 ≤ 25dp）。
    const float from = sizeDp < 260 ? 0.90f : (sizeDp <= 420 ? 0.94f : 0.97f);
    out.scale = from + (1.f - from) * r;
    const float len = static_cast<float>(kRevealLiftDp) * (1.f - r);
    if (len <= 0.001f) return out;
    // 方向：从出场原点指向卡片中心 —— 面板看起来是从锚点那块"长出来、往外走一步"。
    const float cx = static_cast<float>(card.x) + static_cast<float>(card.w) * 0.5f;
    const float cy = static_cast<float>(card.y) + static_cast<float>(card.h) * 0.5f;
    float dx = cx - static_cast<float>(origin.x);
    float dy = cy - static_cast<float>(origin.y);
    const float dist = std::sqrt(dx * dx + dy * dy);
    if (dist < 0.001f) {
        // 原点正好在中心（居中弹出）：统一向上浮，视觉上仍是"冒出"。
        out.liftY = -len;
        return out;
    }
    out.liftX = dx / dist * len;
    out.liftY = dy / dist * len;
    return out;
}

}  // namespace detail

void Window::startPopupReveal() {
    if (!popupMode_) return;
    popupReveal_ = 1.f;
    if (!anim::allowsMotion(this)) return;
    const int ms = detail::overlayOpenMs(theme().motionEnterMs);
    anim::stopTransition(this, &popupReveal_);
    popupReveal_ = 0.f;
    anim::tween(&popupReveal_, 0.f, 1.f, ms, ease::outCubic())->attach(this)->start();
}

void Window::startPopupHide(std::function<void()> onFinished) {
    if (!popupMode_) {
        if (onFinished) onFinished();
        return;
    }
    const int ms = detail::overlayCloseMs(theme().motionExitMs);
    if (!anim::allowsMotion(this) || !isShown() || popupReveal_ <= 0.001f || ms <= 0) {
        popupReveal_ = 0.f;
        if (onFinished) onFinished();
        return;
    }
    const float from = std::clamp(popupReveal_, 0.f, 1.f);
    anim::stopTransition(this, &popupReveal_);
    anim::tween(&popupReveal_, from, 0.f, ms, theme().motionExit)
        ->attach(this)
        ->onFinished(std::move(onFinished))
        ->start();
}

void Window::setPopupContent(Widget* content) {
    if (popupContent_ == content) return;
    popupContent_ = content;
    if (content) content->setParent(this);
}

void Window::dismissAllPopups() {
    if (popupWindows_.empty()) return;
    std::vector<Window*> copy = popupWindows_;
    // 从最上层（后添加的子菜单）往下关，父菜单关闭时子菜单已经收掉。
    for (auto it = copy.rbegin(); it != copy.rend(); ++it) {
        Window* p = *it;
        if (!p) continue;
        if (std::find(popupWindows_.begin(), popupWindows_.end(), p) == popupWindows_.end()) continue;
        p->frameClose();   // 弹窗的 closeRequested 会转成 PopupWindow::dismiss()
    }
}

void Window::trackOverlayAnchor(Widget* overlay, Widget* anchor, const Rect& anchorLocal,
                                std::function<void(const Rect&)> reposition) {
    if (!overlay || !anchor || !hasOverlay(overlay)) return;
    untrackOverlayAnchor(overlay);
    OverlayAnchorTracking t;
    t.overlay = overlay;
    t.overlayGuard = overlay->guard();
    t.anchor = anchor;
    t.anchorGuard = anchor->guard();
    t.anchorLocal = anchorLocal;
    t.reposition = std::move(reposition);
    const Rect ar = anchor->windowRect();
    t.lastWindowRect = Rect(ar.x + anchorLocal.x, ar.y + anchorLocal.y, anchorLocal.w, anchorLocal.h);
    overlayAnchors_.push_back(std::move(t));
}

void Window::untrackOverlayAnchor(Widget* overlay) {
    if (!overlay) return;
    overlayAnchors_.erase(std::remove_if(overlayAnchors_.begin(), overlayAnchors_.end(),
                                         [overlay](const OverlayAnchorTracking& t) {
                                             return t.overlay == overlay;
                                         }),
                          overlayAnchors_.end());
}

void Window::refreshTrackedPopups(Widget* resized) {
    // 1) 窗口内浮层：按锚点控件当前的窗口矩形重新定位。
    if (!overlayAnchors_.empty()) {
        std::vector<Widget*> toClose;
        for (size_t i = 0; i < overlayAnchors_.size();) {
            OverlayAnchorTracking& t = overlayAnchors_[i];
            if (!t.overlayGuard.alive() || !hasOverlay(t.overlay)) {
                overlayAnchors_.erase(overlayAnchors_.begin() + static_cast<long>(i));
                continue;
            }
            if (!t.anchorGuard.alive()) {
                toClose.push_back(t.overlay);
                overlayAnchors_.erase(overlayAnchors_.begin() + static_cast<long>(i));
                continue;
            }
            const Rect ar = t.anchor->windowRect();
            const Rect cur(ar.x + t.anchorLocal.x, ar.y + t.anchorLocal.y, t.anchorLocal.w, t.anchorLocal.h);
            if (cur != t.lastWindowRect || resized == t.overlay) {
                t.lastWindowRect = cur;
                if (t.reposition) t.reposition(cur);
            }
            ++i;
        }
        for (Widget* ov : toClose) {
            if (ov && hasOverlay(ov)) closeOverlay(ov);
        }
    }

    // 2) 独立顶层弹窗：每个宿主自己跟踪锚点控件并重新贴合。
    if (popupWindows_.empty()) return;
    std::vector<Window*> copy = popupWindows_;
    for (Window* p : copy) {
        if (!p) continue;
        if (std::find(popupWindows_.begin(), popupWindows_.end(), p) == popupWindows_.end()) continue;
        p->refreshPopupAnchor();
    }
}

Rect Window::popupCardRect() const {
    // 卡片铺满整个弹窗：内容尺寸 == 弹窗窗口尺寸，外投影由独立伴生层承担。
    return Rect(0, 0, width(), height());
}

void Window::framePaintPopupShadow(Canvas& canvas, const Size& clientSize) const {
    if (!popupMode_ || !popupShadow_ || !canvas.caps().shadow) return;
    const int pad = popupShadowPadding();
    if (pad <= 0) return;
    const Rect card(pad, pad, std::max(0, clientSize.w - pad * 2), std::max(0, clientSize.h - pad * 2));
    if (card.isEmpty()) return;
    const int radius = std::max(0, popupRadiusDp_);
    const float reveal = std::clamp(popupReveal_, 0.f, 1.f);
    const bool animating = reveal < 0.999f;
    if (animating) {
        // 与卡片层同一口径（分级缩放 + 上浮，见 detail::revealTransform），阴影跟着面板一起由小变大。
        const int sizeDp = static_cast<int>(static_cast<float>(std::max(card.w, card.h)) /
                                            std::max(0.01f, scaleFactor()));
        const detail::RevealTransform rt = detail::revealTransform(reveal, sizeDp, card, popupRevealOrigin_);
        const float ox = static_cast<float>(pad + popupRevealOrigin_.x);
        const float oy = static_cast<float>(pad + popupRevealOrigin_.y);
        const float sc = std::max(0.01f, scaleFactor());
        canvas.save();
        canvas.beginOpacity(reveal);   // 影子也跟着淡入，否则面板还没显形，底下一块深影先出现
        canvas.translate(ox + rt.liftX * sc, oy + rt.liftY * sc);
        canvas.scale(rt.scale, rt.scale);
        canvas.translate(-ox, -oy);
    }
    Canvas::ShadowSpec ambient;
    ambient.dx = 0.f;
    ambient.dy = static_cast<float>(dp(kPopupShadowDy));
    ambient.blur = static_cast<float>(dp(kPopupShadowBlur));
    ambient.spread = static_cast<float>(dp(kPopupShadowSpread));
    ambient.color = Color(0, 0, 0, kPopupShadowAlpha);
    canvas.drawShadow(card, radius, ambient);
    Canvas::ShadowSpec key;
    key.dx = 0.f;
    key.dy = static_cast<float>(dp(kPopupKeyDy));
    key.blur = static_cast<float>(dp(kPopupKeyBlur));
    key.spread = 0.f;
    key.color = Color(0, 0, 0, kPopupKeyAlpha);
    canvas.drawShadow(card, radius, key);
    if (animating) {
        canvas.endOpacity();
        canvas.restore();
    }
}

void Window::paintPopupSurface(Canvas& canvas, const Size& clientSize) {
    const Rect full(0, 0, clientSize.w, clientSize.h);
    const Rect card = popupCardRect();
    const int radius = std::max(0, popupRadiusDp_);
    canvas.save();
    canvas.clipRect(full);

    // 打开动画：与窗口内浮层同口径（分级缩放 + 上浮 + 整块淡入，见 detail::revealTransform），
    // 卡片/毛玻璃/内容一起动，伴生投影层用同一变换同步。
    const float reveal = std::clamp(popupReveal_, 0.f, 1.f);
    const bool animating = reveal < 0.999f;
    if (animating) {
        const float sc = std::max(0.01f, scaleFactor());
        const int sizeDp = static_cast<int>(static_cast<float>(std::max(card.w, card.h)) / sc);
        const detail::RevealTransform rt =
            detail::revealTransform(reveal, sizeDp, card, popupRevealOrigin_);
        canvas.beginOpacity(reveal);
        canvas.translate(static_cast<float>(popupRevealOrigin_.x) + rt.liftX * sc,
                         static_cast<float>(popupRevealOrigin_.y) + rt.liftY * sc);
        canvas.scale(rt.scale, rt.scale);
        canvas.translate(-popupRevealOrigin_.x, -popupRevealOrigin_.y);
    }
    // 外投影不在这张画布上画：它由独立的伴生层绘制在卡片后面，
    // 这样弹窗自身尺寸与内容/卡片严格一致，不再带一圈透明留白。

    if (popupBackdrop_) {
        const auto clipCard = [&]() {
            if (radius > 0) canvas.clipRoundRect(card, radius);
            else canvas.clipRect(card);
        };
        bool drew = false;
        // 内容声明派生透明度的弹层（例如透明手风琴窄轨弹窗）：沿用主窗 Acrylic 着色强度
        // 压低背景压暗层，避免弹层面板比主窗明显更黑、像一块不透明黑卡。
        float derivedK = 1.f;
        bool derivedBackdrop = false;
        if (popupContent_ && (popupContent_->derivedSurfaceOpacity() ||
                              popupContent_->inDerivedSurfaceOpacityTree() ||
                              (popupOwner_ && popupOwner_->surfaceDerivationEnabled()))) {
            for (Window* o = popupOwner_; o;) {
                if (!o->surfaceDerivationEnabled()) break;
                if (o->surfaceDeriveOpacity() >= 0.f) {
                    derivedK = std::clamp(o->surfaceDeriveOpacity(), 0.f, 1.f);
                    derivedBackdrop = true;
                    break;
                }
                if (o->acrylicBackdropActive()) {
                    derivedK = std::clamp(o->acrylicBackdropOpacity(), 0.f, 1.f);
                    derivedBackdrop = true;
                    break;
                }
                Window* next = o->popupOwner();
                if (!next || next == o) break;
                o = next;
            }
        }
        const int derivedTintAlpha =
            std::clamp(static_cast<int>(0.32f * derivedK * 255.f + 0.5f), 0, 255);
        if (impl_) {
            if (ImageRef img = impl_->backdropImage()) {
                const Rect scr = impl_->backdropScreenRect();
                const Point org = impl_->screenPosition();
                if (scr.w > 0 && scr.h > 0) {
                    canvas.save();
                    clipCard();
                    const Rect dst(scr.x - org.x, scr.y - org.y, scr.w, scr.h);
                    canvas.drawImage(img, Rect(0, 0, img->width, img->height), dst, 1.f, ImageQuality::Bilinear);
                    const int tint = derivedBackdrop
                                         ? derivedTintAlpha
                                         : std::clamp(static_cast<int>((0.60f + 0.18f) * 255.f + 0.5f), 0, 255);
                    canvas.fillRect(card, Color(10, 12, 16, tint));
                    canvas.restore();
                    drew = true;
                }
            }
        }
        if (!drew) {
            canvas.save();
            clipCard();
            canvas.fillRect(card, Color(10, 12, 16, derivedBackdrop ? derivedTintAlpha : 0xD0));
            canvas.restore();
        }
    }

    if (popupContent_) {
        canvas.save();
        if (radius > 0) canvas.clipRoundRect(card, radius);
        else canvas.clipRect(card);
        canvas.translate(card.x, card.y);
        popupContent_->paintTree(canvas);
        popupContent_->paintOwnGlow(canvas);
        canvas.restore();
    }
    if (animating) canvas.endOpacity();
    canvas.restore();
}

void Window::setDialogOwner(Window& owner) {
    if (impl_ && owner.impl_) impl_->setModalOwner(owner.impl_.get());
}

void Window::attachModalOwner(Window& owner) {
    modalOwner_ = &owner;
    owner.modalChild_ = this;
    owner.hideToolTip();
    owner.clearHover();
    owner.setMouseGrab(nullptr);
    if (impl_ && owner.impl_) {
        setDialogOwner(owner);
        owner.impl_->setInputEnabled(false);
    }
    owner.overlaysChanged.emit();
}

void Window::detachModalOwner() {
    Window* owner = std::exchange(modalOwner_, nullptr);
    if (!owner) return;
    owner->modalChild_ = nullptr;
    if (impl_) impl_->setModalOwner(nullptr);
    if (owner->impl_) owner->impl_->setInputEnabled(true);
    if (owner->isShown()) owner->raiseToFront();
    owner->overlaysChanged.emit();
}

void Window::setTitle(const std::string& title) {
    title_ = title;
    if (impl_) impl_->setTitle(title_);
}

void Window::setIcon(const ImageRef& icon) {
    icon_ = icon;
    if (impl_) impl_->setIcon(icon_);
}

void Window::show() {
    if (!impl_) return;
    shown_ = true;
    visible_ = true;
    layoutDirty_ = true;
    impl_->show();
    // 与 setFrameless 同理：样式在第一次上屏时会被系统重算，抬头窗的标志要重申一遍。
    if (headsUpAlpha_ >= 0.f) impl_->setHeadsUp(headsUpAlpha_);
    if (noActivate_) impl_->setNoActivate(true);
    update();
    if (popupMode_ && popupContent_) popupContent_->setFocus();
}

void Window::raiseToFront() {
    if (modalChild_) {
        modalChild_->raiseToFront();
        return;
    }
    if (!impl_) return;
    if (!shown_) show();
    detail::platformRaiseWindow(impl_->nativeHandle());
}

void Window::hide() {
    if (!impl_) return;
    hideToolTip();
    clearHover();
    // 先标记为不可见：主窗隐藏时收起弹窗，弹窗关闭逻辑不要反过来把正在隐藏的 owner 再抬起来。
    shown_ = false;
    visible_ = false;
    if (!popupMode_) dismissAllPopups();
    impl_->hide();
}

void Window::setVisible(bool on) {
    if (on) {
        show();
    } else {
        hide();
    }
}

void Window::close() {
    if (modalChild_) {
        modalChild_->raiseToFront();
        return;
    }
    if (closing_) return;
    closing_ = true;
    if (!closeRequested()) {
        closing_ = false;
        return;
    }
    aboutToClose.emit();   // 浮窗在这里把区域停回主容器（信号里还能安全改父子关系）
    hide();
    if (impl_ && impl_->quitOnLastWindowClosed() && !Application::instance().hasVisibleWindow())
        Application::instance().quit();
}

void Window::resize(int w, int h) {
    if (impl_) {
        impl_->setClientSize(Size(w, h));
    } else {
        Widget::resize(w, h);
    }
}

// ---------------------------------------------------------------- 无边框
// 客户区铺满整个窗口，系统标题栏由自绘的 TitleBar 顶替；
// 缩放、吸附、最大化过渡仍由系统完成（见平台层的 WM_NCCALCSIZE / WM_NCHITTEST）。

void Window::setFrameless(bool on) {
    frameless_ = on;
    if (impl_) impl_->setFrameless(on);
}

void Window::setFrameBorderVisible(bool visible) {
    setFrameBorder(visible ? detail::WindowFrameBorder::Client : detail::WindowFrameBorder::None);
}

void Window::setFrameBorder(detail::WindowFrameBorder border) {
    if (frameBorder_ == border) return;
    frameBorder_ = border;
    if (impl_) impl_->setFrameBorder(border);
    update();
}

void Window::setHeadsUp(float alpha) {
    headsUpAlpha_ = alpha;
    if (impl_) impl_->setHeadsUp(alpha);
}

void Window::setNoActivate(bool on) {
    noActivate_ = on;
    if (impl_) impl_->setNoActivate(on);
}

void Window::setOpacity(float alpha) {
    if (!std::isfinite(alpha)) return;
    opacity_ = alpha < 0.f ? 0.f : (alpha > 1.f ? 1.f : alpha);
    if (impl_) impl_->setOpacity(opacity_);
}

void Window::startDrag() {
    if (impl_) impl_->startSystemMove();
}

void Window::toggleMaximize() {
    if (!resizable_ || !maximizable_) return;
    if (impl_) impl_->toggleMaximize();
}

void Window::setResizable(bool on) {
    resizable_ = on;
    if (impl_) impl_->setResizable(on);
}

void Window::setMaximizable(bool on) {
    maximizable_ = on;
    if (impl_) impl_->setMaximizable(on);
}

void Window::setTitleBarDoubleClickEnabled(bool on) {
    titleBarDoubleClick_ = on;
    if (impl_) impl_->setTitleBarDoubleClickEnabled(on);
}

void Window::setAcrylicBackdrop(bool on, float opacity) {
    if (!std::isfinite(opacity)) return;
    acrylicBackdrop_ = on;
    acrylicOpacity_ = std::clamp(opacity, 0.25f, 1.f);
    if (impl_) impl_->setAcrylicBackdrop(on, opacity);
    invalidateAll();
    if (shown_ && impl_) impl_->invalidate();
}

bool Window::acrylicBackdropActive() const {
    return acrylicBackdrop_ && impl_ && impl_->nativeAcrylicActive();
}

Color Window::acrylicTint(const Color& base, float factor) const {
    if (!acrylicBackdropActive()) return base;
    const float k = std::clamp(acrylicOpacity_ * std::clamp(factor, 0.f, 1.5f), 0.f, 1.f);
    const int a = std::clamp(static_cast<int>(static_cast<float>(base.a) * k + 0.5f), 0, 255);
    return Color(base.r, base.g, base.b, static_cast<uint8_t>(a));
}

void Window::setSurfaceDerivationEnabled(bool on) {
    if (surfaceDerivation_ == on) return;
    surfaceDerivation_ = on;
    // 整窗表面都会跟着变：弹层与伴生投影层也必须重画，否则会残留上一帧的实色底。
    invalidateAll();
    for (Window* p : popupWindows_) {
        if (p) p->invalidateAll();
    }
    if (shown_ && impl_) impl_->invalidate();
}

void Window::setSurfaceDeriveOpacity(float k) {
    const float v = std::isfinite(k) ? k : -1.f;
    const float clamped = v < 0.f ? -1.f : std::clamp(v, 0.25f, 1.f);
    if (surfaceDeriveOverride_ == clamped) return;
    surfaceDeriveOverride_ = clamped;
    invalidateAll();
    for (Window* p : popupWindows_) {
        if (p) p->invalidateAll();
    }
    if (shown_ && impl_) impl_->invalidate();
}

void Window::setBackdropBlur(bool on, float radiusDp, float tintOpacity) {
    if (!std::isfinite(radiusDp) || !std::isfinite(tintOpacity)) return;
    radiusDp = std::clamp(radiusDp, 0.f, 160.f);
    tintOpacity = std::clamp(tintOpacity, 0.f, 1.f);
    if (backdropBlur_ == on && backdropRadiusDp_ == radiusDp && backdropTint_ == tintOpacity) return;
    backdropBlur_ = on;
    backdropRadiusDp_ = radiusDp;
    backdropTint_ = tintOpacity;
    if (impl_) impl_->setBackdropBlur(on, radiusDp, tintOpacity);
    invalidateAll();
}

bool Window::isMaximized() const { return impl_ && impl_->isMaximized(); }

int Window::cornerRadius() const {
    if (popupMode_ || !impl_) return 0;
    return impl_->windowCornerRadius();
}

void Window::minimize() {
    if (impl_) impl_->minimize();
}

void Window::setCaptionButtonRects(const Rect& minimize, const Rect& maximize, const Rect& close) {
    if (impl_) impl_->setCaptionButtonRects(minimize, maximize, close);
}

bool Window::captionButtonsBySystem() const {
    return impl_ && impl_->systemHandlesCaptionButtons();
}

void Window::setCaptionBarRect(const Rect& bar) {
    if (impl_) impl_->setCaptionBarRect(bar);
}

void Window::setCaptionInteractiveRects(const std::vector<Rect>& rects) {
    if (impl_) impl_->setCaptionInteractiveRects(rects);
}

void Window::setGeometry(const Rect& r) {
    if (impl_) {
        impl_->setFrame(r);
    } else {
        Widget::setGeometry(r);
    }
}

void Window::centerOnScreen() {
    if (impl_) impl_->centerOnScreen();
}

Rect Window::frameGeometry() const { return impl_ ? impl_->frameGeometry() : geometry(); }

Point Window::screenOrigin() const { return impl_ ? impl_->screenPosition() : Point(0, 0); }

void* Window::nativeHandle() const { return impl_ ? impl_->nativeHandle() : nullptr; }

float Window::scaleFactor() const { return scale_; }

void Window::requestRepaint(const Rect& clientRect) {
    if (!impl_) return;
    dirty_.mark(clientRect);
    impl_->invalidateRect(clientRect);  // 精确失效，别让系统把整窗都塞进 ps.rcPaint
}

// ------------------------------------------------------------- 脏区帧协议

void Window::markDirtyClientRect(const Rect& r) { dirty_.mark(r); }

void Window::invalidateAll() {
    dirty_.clear();
    framePendingFull_ = true;
    if (impl_) impl_->invalidate();
}

bool Window::beginFrame(const Size& clientSize) {
    dirty_.configure(clientSize.w, clientSize.h, engineConfig().tileSize);
    // 没有显式脏区却收到重画请求（系统要求重画：露窗、还原、首次绘制）→ 整窗
    frameFull_ = framePendingFull_ || !paintedOnce_ || dirty_.empty();
    framePendingFull_ = false;
    if (frameFull_) dirty_.markAll();
    dirty_.collect(frameDirty_);
    return frameFull_;
}

void Window::endFrame() {
    // 只清掉本帧真正画过的 tile：绘制过程中新冒出来的脏区（如布局触发的 update）
    // 必须留到下一帧，否则会永久丢失
    for (const Rect& r : frameDirty_) dirty_.unmark(r);
    frameDirty_.clear();
    paintedOnce_ = true;
}

// ------------------------------------------------------------- 浮层样式

void Window::setOverlayStyle(const OverlayStyle& s) {
    overlayStyleData_ = s;
    hasOverlayStyle_ = true;
    overlayCacheDirty_ = true;
    update();
}

void Window::setItemViewStyle(const ItemViewStyle& s) {
    itemViewStyleData_ = s;
    hasItemViewStyle_ = true;
    update();
}

void Window::clearItemViewStyle() {
    hasItemViewStyle_ = false;
    itemViewCacheDirty_ = true;
    update();
}

const ItemViewStyle& Window::itemViewStyle() const {
    if (hasItemViewStyle_) return itemViewStyleData_;
    if (itemViewCacheDirty_) {
        itemViewCached_ = resolveItemView(theme());
        itemViewCacheDirty_ = false;
    }
    return itemViewCached_;
}
void Window::clearOverlayStyle() {
    hasOverlayStyle_ = false;
    overlayCacheDirty_ = true;
    update();
}

const OverlayStyle& Window::overlayStyle() const {
    if (hasOverlayStyle_) return overlayStyleData_;
    if (overlayCacheDirty_) {
        overlayCached_ = resolveOverlay(theme());
        overlayCacheDirty_ = false;
    }
    return overlayCached_;
}

void Window::notifyStyleChanged() {
    overlayCacheDirty_ = true;
    Widget::notifyStyleChanged();
}

// ------------------------------------------------------------- 浮层链

void Window::addOverlay(Widget* overlay, OverlayPolicy policy) {
    if (!overlay || overlay == this) return;
    if (hasOverlay(overlay)) return;
    adoptTransient(overlay);
    overlayWidgets_.push_back(overlay);
    overlayPolicies_.push_back(policy);
    // 默认投影只给真正的弹出面板（点外部关闭的菜单/下拉/选择器）。
    // 模态对话框自带卡片投影，输入透明提示（Toast/Tooltip）不需要。
    if (policy == OverlayPolicy::DismissOnOutsideClick) {
        overlay->setOverlayShadowPad(popupShadowExtentFor(dp(kPopupShadowBlur), dp(kPopupShadowDy)));
    } else {
        overlay->setOverlayShadowPad(0);
    }
    if (policy == OverlayPolicy::Modal) {
        // 记下"弹出之前焦点在哪"：关掉对话框要还回去。
        modalFocusHistory_.emplace_back(overlay, focus_);
        setMouseGrab(nullptr);
        // 已经挂在链上的"压模态"浮层（Toast）要重新抬到最上面，
        // 否则对话框一开就把它们盖住了 —— 它们是提示，不是内容。
        std::vector<Widget*> above;
        std::vector<OverlayPolicy> abovePolicies;
        for (size_t i = 0; i < overlayWidgets_.size();) {
            Widget* o = overlayWidgets_[i];
            if (o != overlay && o && o->overlayAboveModal()) {
                above.push_back(o);
                abovePolicies.push_back(overlayPolicies_[i]);
                overlayWidgets_.erase(overlayWidgets_.begin() + static_cast<long>(i));
                overlayPolicies_.erase(overlayPolicies_.begin() + static_cast<long>(i));
                continue;
            }
            ++i;
        }
        for (size_t i = 0; i < above.size(); ++i) {
            overlayWidgets_.push_back(above[i]);
            overlayPolicies_.push_back(abovePolicies[i]);
        }
    }
    if (policy != OverlayPolicy::InputTransparent) {
        // 浮层拿走焦点，否则键盘事件会继续打到主树
        if (overlay->acceptsFocus()) overlay->setFocus();
    }
    // 脏区含阴影外扩：只标控件矩形的话，外投影那一圈不会被重画
    Rect dirty = overlay->geometry();
    const int se = overlay->paintedShadowExtent();
    if (se > 0) dirty = dirty.adjusted(-se, -se, -se, -se);
    // 默认弹出动画：从触发点（鼠标点击处；键盘触发退化为浮层中心）由小变大。
    // 模态对话框自带淡入且尺寸大，不套缩放；输入透明提示（Toast/Tooltip）也不动。
    overlay->setOverlayReveal(1.f);
    if (policy != OverlayPolicy::Modal && policy != OverlayPolicy::InputTransparent &&
        overlay->overlayAnimatesOpen() && anim::allowsMotion(overlay)) {
        Point origin = lastPointer_;
        const Rect client(0, 0, width(), height());
        if (!client.contains(origin) || (origin.x == 0 && origin.y == 0)) {
            origin = Point(overlay->geometry().x + overlay->geometry().w / 2,
                           overlay->geometry().y + overlay->geometry().h / 2);
        }
        overlay->setOverlayOrigin(origin);
        const int ms = detail::overlayOpenMs(theme().motionEnterMs);
        overlay->setOverlayReveal(0.f);
        anim::tween(&overlay->overlayRevealRef(), 0.f, 1.f, ms, ease::outCubic())->attach(overlay)->start();
    }
    requestRepaint(dirty);
    overlaysChanged.emit();
}

void Window::removeOverlay(Widget* overlay) {
    if (!overlay) return;
    for (size_t i = 0; i < overlayWidgets_.size(); ++i) {
        if (overlayWidgets_[i] != overlay) continue;
        untrackOverlayAnchor(overlay);
        const bool modal = overlayPolicies_[i] == OverlayPolicy::Modal;
        const bool wasTopModal = modal && static_cast<int>(i) == topModalIndex();
        overlayWidgets_.erase(overlayWidgets_.begin() + static_cast<long>(i));
        overlayPolicies_.erase(overlayPolicies_.begin() + static_cast<long>(i));
        if (modal) restoreModalFocus(overlay, wasTopModal);
        pendingDelete_.erase(std::remove(pendingDelete_.begin(), pendingDelete_.end(), overlay), pendingDelete_.end());
        releaseTransient(overlay);
        Rect dirty = overlay->geometry();
        const int se = overlay->paintedShadowExtent();
        if (se > 0) dirty = dirty.adjusted(-se, -se, -se, -se);
        requestRepaint(dirty);
        overlaysChanged.emit();
        return;
    }
}

void Window::raiseOverlay(Widget* overlay) {
    if (!overlay) return;
    for (size_t i = 0; i < overlayWidgets_.size(); ++i) {
        if (overlayWidgets_[i] != overlay) continue;
        if (i + 1 == overlayWidgets_.size()) return;  // 已经在最上面
        Widget* w = overlayWidgets_[i];
        OverlayPolicy pol = overlayPolicies_[i];
        overlayWidgets_.erase(overlayWidgets_.begin() + static_cast<long>(i));
        overlayPolicies_.erase(overlayPolicies_.begin() + static_cast<long>(i));
        overlayWidgets_.push_back(w);
        overlayPolicies_.push_back(pol);
        Rect dirty = w->geometry();
        const int se = w->paintedShadowExtent();
        if (se > 0) dirty = dirty.adjusted(-se, -se, -se, -se);
        requestRepaint(dirty);
        return;
    }
}

void Window::closeOverlay(Widget* overlay) {
    if (!overlay || !hasOverlay(overlay)) return;
    if (std::find(closingOverlays_.begin(), closingOverlays_.end(), overlay) != closingOverlays_.end()) return;
    // 给浮层一个收尾机会：把焦点还回去、级联关掉它自己开的子浮层
    overlay->overlayClosing();
    if (!hasOverlay(overlay)) return;  // 收尾过程里可能已经把自己关了
    // 关之前先记下它占的客户区：关掉以后这块要重画主树内容
    const Rect vacated = overlay->geometry();
    // 关掉后这块要重画主树；阴影覆盖到的外圈同样要还原
    Rect vacatedDirty = vacated;
    {
        const int se = overlay->paintedShadowExtent();
        if (se > 0) vacatedDirty = vacatedDirty.adjusted(-se, -se, -se, -se);
    }

    OverlayPolicy pol = OverlayPolicy::DismissOnOutsideClick;
    untrackOverlayAnchor(overlay);
    for (size_t i = 0; i < overlayWidgets_.size(); ++i) {
        if (overlayWidgets_[i] != overlay) continue;
        pol = overlayPolicies_[i];
        const bool wasTopModal = pol == OverlayPolicy::Modal && static_cast<int>(i) == topModalIndex();
        overlayWidgets_.erase(overlayWidgets_.begin() + static_cast<long>(i));
        overlayPolicies_.erase(overlayPolicies_.begin() + static_cast<long>(i));
        if (pol == OverlayPolicy::Modal) restoreModalFocus(overlay, wasTopModal);
        break;
    }
    if (isSelfOrDescendant(hover_, overlay)) hover_ = nullptr;
    if (isSelfOrDescendant(focus_, overlay)) { focus_ = nullptr; ++focusGeneration_; }
    if (isSelfOrDescendant(mouseGrab_, overlay)) mouseGrab_ = nullptr;
    if (tooltip_ == overlay) tooltip_ = nullptr;
    if (isSelfOrDescendant(toolTipAnchor_, overlay)) toolTipAnchor_ = nullptr;

    overlay->overlayClosed();
    // 关闭动画：面板从 1 缩到 0.90（与打开动画同口径，反向播放）。
    // 浮层已从交互链摘除，但控件留到动画结束再释放，期间由 paintOverlays 按 closingOverlays_ 继续画。
    const bool animateClose = pol != OverlayPolicy::Modal && pol != OverlayPolicy::InputTransparent &&
                              overlay->overlayAnimatesOpen() && anim::allowsMotion(overlay) &&
                              overlay->overlayReveal() > 0.001f && theme().motionExitMs > 0;
    if (animateClose) {
        const float from = std::clamp(overlay->overlayReveal(), 0.f, 1.f);
        const int ms = std::max(1, detail::overlayCloseMs(theme().motionExitMs));
        closingOverlays_.push_back(overlay);
        const Guard life = guard();
        anim::stopTransition(overlay, &overlay->overlayRevealRef());
        anim::tween(&overlay->overlayRevealRef(), from, 0.f, ms, theme().motionExit)
            ->attach(overlay)
            ->onFinished([this, overlay, life]() {
                if (!life.alive()) return;
                auto it = std::find(closingOverlays_.begin(), closingOverlays_.end(), overlay);
                if (it == closingOverlays_.end()) return;
                closingOverlays_.erase(it);
                Rect d = overlay->geometry();
                const int se = overlay->paintedShadowExtent();
                if (se > 0) d = d.adjusted(-se, -se, -se, -se);
                releaseTransient(overlay);
                delete overlay;
                requestRepaint(d);
            })
            ->start();
    } else if (eventDispatchDepth_) {
        // 事件分发中途不能直接 delete：控件自己的处理函数可能还在栈上
        pendingDelete_.push_back(overlay);
    } else {
        releaseTransient(overlay);
        delete overlay;
    }
    requestRepaint(vacatedDirty);
    overlaysChanged.emit();
}

void Window::restoreModalFocus(Widget* overlay, bool wasTopModal) {
    const auto record = std::find_if(modalFocusHistory_.begin(), modalFocusHistory_.end(),
                                    [overlay](const auto& item) { return item.first == overlay; });
    Widget* back = record == modalFocusHistory_.end() ? nullptr : record->second;
    if (record != modalFocusHistory_.end()) modalFocusHistory_.erase(record);
    for (auto& item : modalFocusHistory_) {
        if (isSelfOrDescendant(item.second, overlay)) item.second = back;
    }
    if (!wasTopModal) return;
    const int current = topModalIndex();
    Widget* modal = current >= 0 ? overlayWidgets_[static_cast<size_t>(current)] : nullptr;
    if (back && back->isVisible() && back->isEnabled() && (!modal || isSelfOrDescendant(back, modal))) {
        setFocusWidget(back);
    } else {
        setFocusWidget(modal);
    }
}

bool Window::dismissTopOverlay() {
    for (size_t i = overlayWidgets_.size(); i-- > 0;) {
        if (overlayPolicies_[i] == OverlayPolicy::DismissOnOutsideClick) {
            closeOverlay(overlayWidgets_[i]);
            return true;
        }
    }
    return false;
}

void Window::dismissAllOverlays() {
    // 从最上层往下逐层关：子菜单先关、父菜单后关，每一层都能在自己的
    // overlayClosing() 里收尾（比如把焦点还给打开它的控件）。
    // 只关 DismissOnOutsideClick 的，Tooltip / Sticky / Modal 浮层不受影响。
    // 有模态时只关它之上的那些：模态把底下的一切都挡住了，Esc 不该顺手关掉被挡的菜单。
    const int floor = topModalIndex();
    for (size_t guard = 0; guard < 16; ++guard) {
        bool closed = false;
        for (size_t i = overlayWidgets_.size(); i-- > 0;) {
            if (floor >= 0 && static_cast<int>(i) < floor) break;
            if (overlayPolicies_[i] == OverlayPolicy::DismissOnOutsideClick) {
                closeOverlay(overlayWidgets_[i]);
                closed = true;
                break;
            }
        }
        if (!closed) break;
    }
}

Widget* Window::topOverlay() const {
    return overlayWidgets_.empty() ? nullptr : overlayWidgets_.back();
}

bool Window::hasOverlay(const Widget* w) const {
    return std::find(overlayWidgets_.begin(), overlayWidgets_.end(), w) != overlayWidgets_.end();
}

Window::OverlayPolicy Window::overlayPolicy(const Widget* w) const {
    for (size_t i = 0; i < overlayWidgets_.size(); ++i) {
        if (overlayWidgets_[i] == w) return overlayPolicies_[i];
    }
    return OverlayPolicy::Sticky;
}

Widget* Window::overlayAt(const Point& windowPos) const {
    const int modal = topModalIndex();
    for (size_t i = overlayWidgets_.size(); i-- > 0;) {
        // 模态之下的一切（含主控件树）都不接收输入：直接从模态那层开始往上找。
        if (modal >= 0 && static_cast<int>(i) < modal) break;
        Widget* o = overlayWidgets_[i];
        if (!o || !o->isVisible()) continue;
        const Rect& g = o->geometry();
        if (!g.contains(windowPos)) continue;
        const Point local(windowPos.x - g.x, windowPos.y - g.y);
        // InputTransparent 默认整层穿透（Tooltip / Toast 空白区）；控件可以按局部区域
        // 声明可命中（Toast 卡片 / 关闭按钮），让点击落在卡片上而不是穿透到下面。
        if (overlayPolicies_[i] == OverlayPolicy::InputTransparent && !o->overlayPointerHit(local)) continue;
        Widget* hit = o->childAt(local);
        return hit ? hit : o;
    }
    return nullptr;
}

int Window::topModalIndex() const {
    for (size_t i = overlayWidgets_.size(); i-- > 0;) {
        if (overlayPolicies_[i] == OverlayPolicy::Modal) return static_cast<int>(i);
    }
    return -1;
}

void Window::collectFocusables(Widget* w, std::vector<Widget*>& out) const {
    if (!w || !w->isVisible() || !w->isEnabled()) return;
    if (w->acceptsFocus()) out.push_back(w);
    for (Widget* k : w->children()) collectFocusables(k, out);
}

std::vector<Widget*> Window::focusChain() const {
    std::vector<Widget*> out;
    const int modal = topModalIndex();
    if (modal >= 0) {
        // 模态把焦点锁在自己里面：对话框里的按钮/输入框循环 Tab，出不去。
        collectFocusables(overlayWidgets_[modal], out);
        return out;
    }
    collectFocusables(const_cast<Window*>(this), out);
    // 非模态浮层（菜单、下拉、弹出面板）自己管 Tab，不进主链。
    return out;
}

bool Window::focusNext(bool forward) { return focusNextWithin(this, forward); }

bool Window::focusNextWithin(Widget* root, bool forward) {
    std::vector<Widget*> chain;
    const int modal = topModalIndex();
    if (root == this && modal >= 0) {
        collectFocusables(overlayWidgets_[modal], chain);
    } else {
        collectFocusables(root, chain);
    }
    if (chain.empty()) return false;
    int current = -1;
    for (size_t i = 0; i < chain.size(); ++i) {
        if (chain[i] == focus_) {
            current = static_cast<int>(i);
            break;
        }
    }
    int next = 0;
    if (current < 0) {
        next = forward ? 0 : static_cast<int>(chain.size()) - 1;
    } else {
        const int n = static_cast<int>(chain.size());
        next = (current + (forward ? 1 : -1) + n) % n;
    }
    Widget* target = chain[static_cast<size_t>(next)];
    // 键盘走出来的焦点要画焦点环，鼠标点出来的不画。
    target->setFocusVisible(true);
    target->setFocus();
    return true;
}

void Window::flushPendingOverlayDeletes() {
    if (eventDispatchDepth_ || pendingDelete_.empty()) return;
    std::vector<Widget*> doomed;
    doomed.swap(pendingDelete_);
    for (Widget* o : doomed) {
        // 控件可能在自己的鼠标按下里就把自己关了（菜单点项即选就是这条路）。
        // 那次派发的末尾还会把 accepted 写回 mouseGrab_，于是抓取指向一张待删菜单，
        // 抬起事件进来时对着已释放对象调虚函数 —— 进程直接退出。删之前先摘干净。
        if (isSelfOrDescendant(mouseGrab_, o)) mouseGrab_ = nullptr;
        releaseTransient(o);
        delete o;
    }
}

void Window::paintOverlays(Canvas& canvas) {
    // 正在播关闭动画的浮层画在最底层（它们已经从浮层链摘除，新弹出的面板应该压在其上）。
    std::vector<Widget*> paintOrder;
    paintOrder.reserve(closingOverlays_.size() + overlayWidgets_.size());
    for (Widget* o : closingOverlays_)
        if (o && o->isVisible()) paintOrder.push_back(o);
    for (Widget* o : overlayWidgets_)
        if (o && o->isVisible()) paintOrder.push_back(o);
    for (Widget* o : paintOrder) {
        if (!o || !o->isVisible()) continue;
        const Rect r = o->geometry();
        // overlayCornerRadius 与 Canvas 圆角同为逻辑 dp，统一交给 Canvas 换算一次。
        int overlayRadius = std::max(0, o->overlayCornerRadius());
        // 兜底：声称走模糊底的浮层如果没给圆角，按默认面板圆角（8dp）裁，
        // 不能退回直角整块铺底——否则圆角面板外会露出四个方形黑角。
        if (overlayRadius <= 0 && o->usesBackdropBlur()) overlayRadius = 8;
        const float reveal = std::clamp(o->overlayReveal(), 0.f, 1.f);
        const bool animating = reveal < 0.999f;
        canvas.save();
        if (animating) {
            const Point org = o->overlayOrigin();
            const float sc = std::max(0.01f, scaleFactor());
            // 几何是设备像素，分级阈值用逻辑 dp：先折算回 dp 再选档。
            const int sizeDp = static_cast<int>(static_cast<float>(std::max(r.w, r.h)) / sc);
            const detail::RevealTransform rt = detail::revealTransform(reveal, sizeDp, r, org);
            canvas.beginOpacity(reveal);
            canvas.translate(static_cast<float>(org.x) + rt.liftX * sc,
                             static_cast<float>(org.y) + rt.liftY * sc);
            canvas.scale(rt.scale, rt.scale);
            canvas.translate(-org.x, -org.y);
        }
        // 弹出面板默认投影：在浮层底板下面先铺两层柔和外阴影（随打开缩放一起动），
        // 不依赖各控件自己声明/绘制，所有通过 addOverlay 弹出的面板自动生效。
        if (o->overlayShadowPad() > 0 && canvas.caps().shadow) {
            const int sr = overlayRadius > 0 ? overlayRadius : 6;
            Canvas::ShadowSpec ambient;
            ambient.dx = 0.f;
            ambient.dy = static_cast<float>(dp(kPopupShadowDy));
            ambient.blur = static_cast<float>(dp(kPopupShadowBlur));
            ambient.spread = static_cast<float>(dp(kPopupShadowSpread));
            ambient.color = Color(0, 0, 0, kPopupShadowAlpha);
            canvas.drawShadow(r, sr, ambient);
            Canvas::ShadowSpec key;
            key.dx = 0.f;
            key.dy = static_cast<float>(dp(kPopupKeyDy));
            key.blur = static_cast<float>(dp(kPopupKeyBlur));
            key.spread = 0.f;
            key.color = Color(0, 0, 0, kPopupKeyAlpha);
            canvas.drawShadow(r, sr, key);
        }
        canvas.save();
        // 下拉面板 / 菜单 / 右键弹出层：先把窗口的模糊底图裁到浮层矩形里铺一层，
        // 再压深色蒙版，浮层自己的半透明 popupSurface 叠在上面 —— 看起来就是一块
        // 毛玻璃面板，而不是直接透出底下密密麻麻的文字。
        // 浮层圆角面板必须连模糊底图和蒙版一起圆角裁剪，否则圆角外侧会露出方形直角。
        if (o->usesBackdropBlur()) {
            const auto clipOverlay = [&]() {
                if (overlayRadius > 0) canvas.clipRoundRect(r, overlayRadius);
                else canvas.clipRect(r);
            };
            bool drew = false;
            if (backdropBlur_ && impl_) {
                if (ImageRef img = impl_->backdropImage()) {
                    const Rect scr = impl_->backdropScreenRect();
                    const Point org = impl_->screenPosition();
                    if (scr.w > 0 && scr.h > 0) {
                        canvas.save();
                        clipOverlay();
                        const Rect dst(scr.x - org.x, scr.y - org.y, scr.w, scr.h);
                        canvas.drawImage(img, Rect(0, 0, img->width, img->height), dst, 1.f,
                                         ImageQuality::Bilinear);
                        const int tint = std::clamp(static_cast<int>((backdropTint_ + 0.18f) * 255.f + 0.5f), 0, 255);
                        canvas.fillRect(r, Color(10, 12, 16, tint));
                        canvas.restore();
                        drew = true;
                    }
                }
            }
            if (!drew) {
                // 非毛玻璃窗口（没有底图可采样）：至少压一层深色底，别让底下的内容透上来
                canvas.save();
                clipOverlay();
                canvas.fillRect(r, Color(10, 12, 16, 0xD0));
                canvas.restore();
            }
        }
        canvas.translate(r.x, r.y);
        // 裁剪框要按浮层自己声明的阴影外扩量放大，否则外投影被整圈裁掉，
        // 只剩圆角缺口处的多层叠加 —— 那就是角上的黑三角。
        // 浮层只在自己的矩形内绘制：越界内容既没有脏区保障，也不该出现。
        // 圆角浮层再用圆角掩膜裁一次整棵内容树，避免圆角外出现直角边缘。
        if (overlayRadius > 0) canvas.clipRoundRect(o->rect(), overlayRadius);
        else canvas.clipRect(o->rect());
        o->paintTree(canvas);
        o->paintOwnGlow(canvas);
        canvas.restore();
        if (animating) canvas.endOpacity();   // 与出场的 beginOpacity 成对，必须在最外层 restore 之前
        canvas.restore();
    }
}

// 以前这里有个 tickTree(w, dtMs)：每帧深度遍历整棵控件树去找 isAnimated 的节点。
// 那是 O(可见树全量) 的开销，跟"有几个控件在动"无关——Ribbon/Dock 这种上千节点的
// 界面里，每帧都要白扫一遍。现在改成扫 Widget::animatedWidgets() 登记表。

bool Window::frameTick(double dtMs) {
    if (!impl_ || !shown_ || closing_ || impl_->isMinimized()) return false;
    // 只推进"登记过动画态"的控件，不再每帧深度遍历整棵树。
    // 登记表是全局的（一个进程里可能有多窗口/浮层窗口），所以按 window() 过滤。
    // animate() 内部可能 setAnimated(false) 或删控件，因此先取快照。
    bool active = false;
    if (Widget::animatedCount() > 0) {
        std::vector<std::pair<Widget*, Guard>> snapshot;
        snapshot.reserve(Widget::animatedWidgets().size());
        for (Widget* w : Widget::animatedWidgets()) snapshot.emplace_back(w, w->guard());
        for (const auto& [w, life] : snapshot) {
            if (!life.alive() || !w->isAnimated()) continue;
            if (w->window() != this) continue;
            if (w->animate(dtMs)) active = true;
        }
    }
    // 不在帧末尾无条件 invalidate：谁动了谁自己 update()，脏区才准
    return active;
}

// 关闭动画时的收尾：给几拍大 dt 让结构性动画（侧栏宽度、停靠吸附、对话框淡入）
// 自己走完。只拍几下而不是无限循环，是因为这些实现里有分阶段状态机，
// 也可能按 dt 做积分；上限防止某一步把值推飞。
void Window::finishAnimations() {
    if (!impl_ || shown_ == false) return;
    if (Widget::animatedCount() <= 0) return;
    for (int i = 0; i < 6; ++i) {
        if (!frameTick(1000.0)) break;
    }
}

// ------------------------------------------------------------- 后端回调

void Window::framePaint(Canvas& canvas, const Size& clientSize) {
    if (popupMode_) {
        // 弹窗内的浮层（例如菜单快捷按钮的原生 tooltip）也必须画出来；
        // 以前这里提前 return，导致独立顶层弹窗里的 tooltip 永远不会显示。
        canvas.save();
        canvas.clipRect(Rect(0, 0, clientSize.w, clientSize.h));
        paintPopupSurface(canvas, clientSize);
        paintOverlays(canvas);
        canvas.restore();
        return;
    }
    const Rect full(0, 0, clientSize.w, clientSize.h);
    const Color edge = theme().windowFrame;
    const bool acrylic = acrylicBackdropActive();

    // 背景：原生 Acrylic 只铺一层低 alpha 着色，让 DWM 材质从透明像素透出；
    // 其余窗口仍用不透明主题底色。
    canvas.save();
    canvas.clipRect(full);
    canvas.fillRect(full, acrylic ? acrylicTint(theme().windowBackground, 0.32f) : theme().windowBackground);
    bool drewBackdrop = false;
    if (!acrylic && backdropBlur_ && impl_) {
        if (ImageRef img = impl_->backdropImage()) {
            // 按屏幕坐标对齐缓存。窗口刚移出缓存范围时先显示主题底色。
            const Rect scr = impl_->backdropScreenRect();
            const Point org = impl_->screenPosition();
            if (scr.w > 0 && scr.h > 0) {
                const Rect dst(scr.x - org.x, scr.y - org.y, scr.w, scr.h);
                canvas.drawImage(img, Rect(0, 0, img->width, img->height), dst, 1.f, ImageQuality::Bilinear);
                drewBackdrop = true;
            }
        }
    }
    if (drewBackdrop) {
        const int a = std::clamp(static_cast<int>(backdropTint_ * 255.f + 0.5f), 0, 255);
        canvas.fillRect(full, Color(10, 12, 16, a));
    }
    canvas.restore();

    // 主树 + 浮层
    // 浮层（对话框/Toast/Tooltip 这些 overlay 控件）不挂在控件树里、由窗口直接画，
    // 所以窗口级派生强度要在这里给一次基线：透明窗体下浮层卡片同样按着色强度派生。
    canvas.save();
    if (surfaceDerivation_ && acrylic) {
        const float k = std::clamp(acrylicOpacity_, 0.f, 1.f);
        if (k < 0.999f) canvas.setSurfaceFillOpacity(k);
    }
    paintTree(canvas);
    paintOverlays(canvas);
    canvas.restore();

    // 主题切换的"穿过底色"淡入：0–90ms 蒙到当前主题底色、90–180ms 再撤掉。
    // 膜色每帧现取 theme().windowBackground —— 换主题那一刻它已经是新色，
    // 所以 50% 处整窗是一片纯新底色，深↔浅切换不会出现半新半旧的杂色。
    if (themeFade01_ > 0.f && themeFade01_ < 0.999f) {
        const float p = std::clamp(themeFade01_, 0.f, 1.f);
        const float wave = p < 0.5f ? p * 2.f : (1.f - p) * 2.f;
        const int a = std::clamp(static_cast<int>(wave * 255.f + 0.5f), 0, 255);
        if (a > 0) {
            // Acrylic 窗口用着色后的底色，免得整窗闪成一块死黑。
            const Color veil = acrylic ? acrylicTint(theme().windowBackground, 0.32f)
                                       : theme().windowBackground;
            canvas.save();
            canvas.clipRect(full);
            canvas.fillRect(full, withAlpha(veil, a));
            canvas.restore();
        }
    }

    // 窗口描边。这一段必须自己 save/clip：控件树里的 clipRoundRect 会改当前裁剪区
    // （靠调用方 restore 收回），树画完之后 clip 已经不一定是整窗，直接在树后面画
    // 会被裁进某个控件、整圈看不见。
    //
    // 两点决定了这条线的画法：
    // 1) 画布坐标只有平移、没有缩放，所以"1"就是 1 个物理像素 —— 跨任何 DPI 都不变粗。
    // 2) DWM 的可见边框被 clamp 到 1 个逻辑像素，永远盖在客户区最外圈（且涂的是窗口底色），
    //    所以自绘的线必须往里让出这段距离，否则会被它整条盖掉。
    //    让出的量 = 1 个逻辑像素的物理尺寸：125% 是 1px，150%/200% 是 2px。
    // 最大化时窗口贴死屏幕边，再画就多余了。
    if (frameBorder_ == detail::WindowFrameBorder::Native && (!impl_ || !impl_->hasNativeFrameBorder()) &&
        !isMaximized()) {
        canvas.strokeRect(full, edge, 1);
    }
    if (frameBorder_ == detail::WindowFrameBorder::Client && !isMaximized() && clientSize.w > 4 && clientSize.h > 4) {
        // 系统原生边框已生效（Win11 DWMWA_BORDER_COLOR）：它贴着窗口最外圈画，颜色也已
        // 同步成 windowFrame，不再自己内缩一圈，否则会在边缘内侧多出一条双线。
        if (impl_ && impl_->hasNativeFrameBorder()) return;
        const int w = clientSize.w;
        const int h = clientSize.h;
        // 老系统回退：贴窗口最外圈画 1 物理像素圆角描边（strokeRoundRect 是内描边，
        // Rect(0,0,w,h) 正好落在 [0,1) 像素上，不再向内缩进留出一圈底色像素）。
        const int radius = std::min(8, std::min(w, h) / 4);
        canvas.save();
        canvas.clipRect(full);
        canvas.strokeRoundRect(Rect(0, 0, w, h), radius, edge, 1);
        canvas.restore();
    }
}

void Window::frameResize(const Size& clientSize) {
    if (clientSize.w <= 0 || clientSize.h <= 0) return;
    Widget::setGeometry(Rect(0, 0, clientSize.w, clientSize.h));
    if (popupMode_) {
        if (popupContent_) {
            popupContent_->setGeometry(Rect(0, 0, clientSize.w, clientSize.h));
        }
        return;
    }
    for (size_t i = 0; i < overlayWidgets_.size(); ++i) {
        if (overlayPolicies_[i] == OverlayPolicy::Modal) overlayWidgets_[i]->setGeometry(rect());
    }
}

namespace {

// 计算控件相对窗口客户区的原点
Point offsetWithinWindow(const Widget* w, const Widget* root) {
    Point o(0, 0);
    for (const Widget* it = w; it && it != root; it = it->parent()) {
        o.x += it->geometry().x;
        o.y += it->geometry().y;
        if (const Widget* par = it->parent()) {
            const Point off = par->childOffset();  // 滚动视图：事件坐标要跟着内容一起平移
            // childOffset 就是画子控件时用的那个平移量（见 paintTreeCulled），
            // 所以这里要"加上"它；以前写成相减，滚动后子控件的事件坐标会翻倍偏移
            o.x += off.x;
            o.y += off.y;
        }
    }
    return o;
}

} // namespace

Widget* Window::dispatchMouseTo(Widget* target, const Point& windowPos, MouseAction action, MouseButton button,
                                int buttons, int wheelDelta, int modifiers) {
    std::vector<Widget*> chain;
    for (Widget* w = target; w && w != this; w = w->parent()) chain.push_back(w);

    for (Widget* w : chain) {
        const Point off = offsetWithinWindow(w, this);
        MouseEvent e(action, Point(windowPos.x - off.x, windowPos.y - off.y), mapToGlobal(windowPos), button, buttons,
                     wheelDelta, modifiers);
        // 统一走 sendEvent：过滤器先跑，再按 EventType 落到对应虚函数。返回值仍是老的
        // "有人认领了吗"，冒泡行为不变。
        const bool handled = w->sendEvent(e);
        if (handled || e.isAccepted()) return w;
    }
    return nullptr;
}

void Window::updateHover(const Point& windowPos) {
    Widget* target = overlayAt(windowPos);
    if (!target) target = childAt(windowPos);
    if (target == hover_) return;
    if (hover_) hover_->leaveEvent();
    hover_ = target;
    if (hover_) hover_->enterEvent();
    // 气泡：如果还在同一个锚点内部走动（比如从按钮移到它的子标签），别重排，
    // 否则鼠标扫过子控件时气泡会反复闪。
    if (tooltip_ && toolTipAnchor_ && hover_ && isSelfOrDescendant(hover_, toolTipAnchor_)) return;
    scheduleToolTip();
}

void Window::refreshHover(bool force) {
    if (force && hover_) {
        // 强制版：先把这个控件的悬停结束掉，再让它重新 enter。
        // 虚拟列表回收行控件时，命中还是同一个控件但内容已经换成别的行了。
        Widget* h = hover_;
        hover_ = nullptr;
        h->leaveEvent();
    }
    updateHover(lastPointer_);
}

void Window::clearHover() {
    if (hover_) {
        hover_->leaveEvent();
        hover_ = nullptr;
    }
    hideToolTip();
}

void Window::hideToolTip() {
    if (toolTipTimer_) {
        Application::instance().stopTimer(toolTipTimer_);
        toolTipTimer_ = 0;
    }
    toolTipAnchor_ = nullptr;
    if (tooltip_) {
        Widget* t = tooltip_;
        tooltip_ = nullptr;  // 先清指针，closeOverlay 里不会再动它
        closeOverlay(t);
    }
}

int Window::addPressListener(std::function<void(const Point&)> fn) {
    if (!fn) return 0;
    const int token = nextPressToken_++;
    pressListeners_.emplace_back(token, std::move(fn));
    return token;
}

void Window::removePressListener(int token) {
    if (token == 0) return;
    pressListeners_.erase(std::remove_if(pressListeners_.begin(), pressListeners_.end(),
                                         [token](const std::pair<int, std::function<void(const Point&)>>& e) {
                                             return e.first == token;
                                         }),
                          pressListeners_.end());
}

void Window::notifyPress(const Point& pos) {
    if (pressListeners_.empty()) return;
    // 拷一份再遍历：回调里可能注销自己（KeyTip 收起时正是这么干的）
    const auto list = pressListeners_;
    for (const auto& e : list) {
        if (e.second) e.second(pos);
    }
}

int Window::addKeyListener(std::function<bool(int, int)> fn) {
    if (!fn) return 0;
    const int token = nextKeyToken_++;
    keyListeners_.emplace_back(token, std::move(fn));
    return token;
}

void Window::removeKeyListener(int token) {
    if (token == 0) return;
    keyListeners_.erase(std::remove_if(keyListeners_.begin(), keyListeners_.end(),
                                       [token](const std::pair<int, std::function<bool(int, int)>>& e) {
                                           return e.first == token;
                                       }),
                        keyListeners_.end());
}
void Window::refreshToolTip() { scheduleToolTip(); }

void Window::scheduleToolTip() {
    hideToolTip();
    if (!shown_ || geo_.isEmpty()) return;

    // 沿父链找最近的提示文字：子控件自己的优先，其次继承祖先的
    Widget* src = nullptr;
    for (Widget* w = hover_; w && w != this; w = w->parent()) {
        if (!w->toolTip().empty()) {
            src = w;
            break;
        }
    }
    if (!src) return;

    toolTipAnchor_ = src;
    toolTipTimer_ = Application::instance().startTimer(toolTipDelayMs_, [this]() { onToolTipTimer(); });
}

void Window::onToolTipTimer() {
    // 一次性语义：先注销计时器再干活（定时器回调里允许停止自己）
    if (toolTipTimer_) {
        Application::instance().stopTimer(toolTipTimer_);
        toolTipTimer_ = 0;
    }
    if (!toolTipAnchor_ || !hover_) return;
    if (!isSelfOrDescendant(hover_, toolTipAnchor_)) return;
    showToolTip();
}

void Window::showToolTip() {
    if (tooltip_ || !toolTipAnchor_) return;
    const std::string text = toolTipAnchor_->toolTip();
    if (text.empty()) return;

    const float s = scaleFactor();
    const Size sz = Tooltip::measure(text, s);
    const int gapX = static_cast<int>(12 * s + 0.5f);
    const int gapY = static_cast<int>(18 * s + 0.5f);
    const Rect anchor(lastPointer_.x + gapX - 2, lastPointer_.y + gapY - 2, 4, 4);
    const PlacementResult pr =
        placeOverlay(anchor, sz, Size(geo_.w, geo_.h), Placement::Auto, 2, static_cast<int>(4 * s + 0.5f));

    auto* tip = new Tooltip(text, nullptr);
    tip->setGeometry(Rect(pr.pos.x, pr.pos.y, sz.w, sz.h));
    tooltip_ = tip;  // InputTransparent：只显示，不吃鼠标
    addOverlay(tip, OverlayPolicy::InputTransparent);
}

void Window::framePointer(PointerAction action, const Point& pos, MouseButton button, int buttons, int wheelDelta,
                          int modifiers) {
    if (modalChild_) return;
    lastPointer_ = pos;
    // 独立顶层弹窗打开时，落在 owner 主窗上的第一次按下用于关闭弹窗并吞掉，
    // 不触发下面的按钮（与窗口内 DismissOnOutsideClick 浮层行为一致）。
    // 只统计“当前可见且仍拦截输入”的弹窗：Toast/Notification 不拦截，
    // 已进入关闭动画的弹窗立即放行，避免退场期间连续吞点击造成按钮要等一会儿才响应。
    if (!popupMode_ && action == PointerAction::Press) {
        bool blockingPopup = false;
        for (Window* p : popupWindows_) {
            if (p && p->popupBlocksOwnerInput()) {
                blockingPopup = true;
                break;
            }
        }
        if (blockingPopup) {
            // 这一下用于关闭弹窗，不进入主树派发；顺手清掉可能残留的抓取，
            // 免得下一次点击被转给旧控件。
            setMouseGrab(nullptr);
            dismissAllPopups();
            return;
        }
    }
    // 弹窗外圈透明阴影/留白被抓到时，同样按点外部处理。
    if (popupMode_ && action == PointerAction::Press && !popupCardRect().contains(pos)) {
        frameClose();
        return;
    }
    MouseAction ma = MouseMove;
    switch (action) {
    case PointerAction::Press:
        ma = MousePress;
        break;
    case PointerAction::Release:
        ma = MouseRelease;
        break;
    case PointerAction::Move:
        ma = MouseMove;
        break;
    case PointerAction::DoubleClick:
        ma = MouseDoubleClick;
        break;
    case PointerAction::Wheel:
        ma = MouseWheel;
        break;
    }

    // 模态浮层之外：一律吞掉。点不到被遮住的控件，也不该点亮它们的悬停态。
    // 点遮罩时退出输入状态并收起弹层，不能把焦点交给被遮住的窗口。
    if (hasModalOverlay() && overlayAt(pos) == nullptr) {
        if (ma == MousePress) {
            ++eventDispatchDepth_;
            hideToolTip();
            dismissAllOverlays();
            if (int modal = topModalIndex(); modal >= 0) setFocusWidget(overlayWidgets_[modal]);
            --eventDispatchDepth_;
            flushPendingOverlayDeletes();
        }
        mouseGrab_ = nullptr;
        return;
    }

    if (ma == MousePress) {
        hideToolTip();      // 按下即收起气泡，别让它挂在拖动过程里
        notifyPress(pos);   // 全局按下通知：KeyTip 这类临时态靠它被"点别处"收掉
    }
    if (ma == MouseMove && !mouseGrab_) updateHover(pos);
    // 移动旁听：沿"窗口→目标"链每个祖先都过一遍，让滚边条边缘带这类"压在内容上的
    // 命中区"能拿到光标位置（它们自己会判断该不该显形）
    if (ma == MouseMove && !mouseGrab_ && overlayAt(pos) == nullptr) {
        Widget* probe = childAt(pos);
        for (Widget* w = probe; w && w != this; w = w->parent()) {
            const Point o = offsetWithinWindow(w, this);
            w->observePointerMove(Point(pos.x - o.x, pos.y - o.y));
        }
    }

    // 主树和模态层使用相同的焦点规则。控件按下时主动聚焦的编辑器或
    // 新弹出的菜单优先；空白区域交还给所在的对话框或清空主窗口焦点。
    auto focusAfterPress = [this](Widget* accepted, Widget* previous, Widget* previousOverlay) {
        if (topOverlay() != previousOverlay || (focus_ && focus_ != previous)) return;
        Widget* f = accepted;
        while (f && f != this && !f->acceptsFocus()) f = f->parent();
        // 落点是"当前焦点所在作用域里的某个不接管焦点的子控件"时不动焦点：复合控件里那些
        // 只触发动作的小部件（SpinBox 的上下箭头、输入框旁的装饰件）按下不是为了换输入目标。
        // 此前一律把焦点搬到最近的可聚焦祖先（比如表格），编辑器当场被判失焦、提交并销毁，
        // 表现为"点一下箭头就退出编辑"。与 Qt 一致：不接管焦点的部件不搬焦点。
        // 界限要卡准：只有"按到的是一颗子控件、不是容器空白"才跳过；点容器空白（工具栏空地、
        // 对话框背景）仍然照常接管焦点，否则输入框在该失焦时反而赖着不放。
        if (f && accepted && accepted != f && focus_ && isSelfOrDescendant(focus_, f)) return;
        if (!f || f == this || !f->isEnabled() || !f->isVisible()) {
            const int modal = topModalIndex();
            f = modal >= 0 ? overlayWidgets_[modal] : nullptr;
        }
        if (f) f->setFocusVisible(false);
        setFocusWidget(f);
    };

    // 浮层优先：挡住主树，点外部则关闭
    if (!overlayWidgets_.empty()) {
        Widget* ov = overlayAt(pos);
        const int modal = topModalIndex();
        if (ma == MousePress && modal >= 0 && ov && isSelfOrDescendant(ov, overlayWidgets_[modal]) &&
            overlayPolicy(topOverlay()) == OverlayPolicy::DismissOnOutsideClick) {
            // 点回对话框也属于点击菜单外部，收起后重新命中，避免使用已关闭的控件。
            ++eventDispatchDepth_;
            dismissAllOverlays();
            --eventDispatchDepth_;
            flushPendingOverlayDeletes();
            ov = overlayAt(pos);
        }
        if (ov) {
            ++eventDispatchDepth_;
            Widget* previous = focus_;
            Widget* previousOverlay = topOverlay();
            Widget* accepted = dispatchMouseTo(mouseGrab_ ? mouseGrab_ : ov, pos, ma, button, buttons, wheelDelta,
                                               modifiers);
            // 同主路径：浮层里的双击没人要时退化成按下，否则连点的第二下会丢
            if (ma == MouseDoubleClick && !accepted) {
                ma = MousePress;
                accepted = dispatchMouseTo(mouseGrab_ ? mouseGrab_ : ov, pos, ma, button, buttons, wheelDelta,
                                           modifiers);
            }
            if (ma == MousePress) {
                setMouseGrab(accepted);
                focusAfterPress(accepted, previous, previousOverlay);
            } else if (ma == MouseRelease) {
                mouseGrab_ = nullptr;
            }
            --eventDispatchDepth_;
            flushPendingOverlayDeletes();
            return;
        }
        if (ma == MousePress) {
            // 只有真正挡输入的浮层才吞掉外部按下（菜单点外部关闭且不再触发底下控件）；
            // 纯 InputTransparent 浮层（Tooltip / Toast 空白区）不该让主界面点不动。
            bool hasBlocking = false;
            for (size_t i = overlayWidgets_.size(); i-- > 0;) {
                if (modal >= 0 && static_cast<int>(i) < modal) break;
                Widget* o = overlayWidgets_[i];
                if (o && o->isVisible() && overlayPolicies_[i] != OverlayPolicy::InputTransparent) {
                    hasBlocking = true;
                    break;
                }
            }
            if (hasBlocking) {
                // 关闭主窗口的菜单时只转移焦点，避免同时触发底下的按钮。
                ++eventDispatchDepth_;
                dismissAllOverlays();
                if (overlayWidgets_.empty()) focusAfterPress(childAt(pos), focus_, nullptr);
                --eventDispatchDepth_;
                flushPendingOverlayDeletes();
                return;
            }
        }
    }

    Widget* target = mouseGrab_ ? mouseGrab_ : childAt(pos);
    if (!target) target = this;

    ++eventDispatchDepth_;
    Widget* previous = focus_;
    Widget* previousOverlay = topOverlay();
    Widget* accepted = dispatchMouseTo(target, pos, ma, button, buttons, wheelDelta, modifiers);

    // 双击没人要 → 退化成按下。
    // Windows 会把"双击时间内的第二次按下"直接发成 WM_LBUTTONDBLCLK 而不是 WM_LBUTTONDOWN，
    // 于是控件只收到 DBLCLK + UP：不处理双击的控件（按钮就是）这一下既没 press 也没 click，
    // 表现为"连点十次只记六次"。Qt 在 QWidget 不接受 DblClick 时也是这么兜的。
    if (ma == MouseDoubleClick && !accepted) {
        ma = MousePress;
        accepted = dispatchMouseTo(target, pos, ma, button, buttons, wheelDelta, modifiers);
    }

    if (ma == MousePress) {
        setMouseGrab(accepted);
        focusAfterPress(accepted, previous, previousOverlay);
    } else if (ma == MouseRelease) {
        mouseGrab_ = nullptr;
    }
    --eventDispatchDepth_;
    flushPendingOverlayDeletes();
}

// 文件拖入：命中控件 → 逐层向父控件冒泡，第一个 accept 的吃掉。
// 为什么不走 dispatchMouseTo：那条路会顺手改 hover / 焦点 / 抓取，而"松手放下文件"
// 不该改变任何输入状态（尤其不能把焦点从正在编辑的输入框里抢走）。
bool Window::dropFiles(const std::vector<std::string>& files, const Point& clientPos) {
    if (modalChild_) return false;
    if (files.empty()) return false;
    if (hasModalOverlay()) return false;   // 模态期间不接新文档

    // 放下之后这次拖放就结束了。平台的 DragLeave 会在其后到，target 已清就没有重复通知。
    dropTarget_ = nullptr;

    Widget* target = childAt(clientPos);
    if (!target) target = this;

    ++eventDispatchDepth_;
    bool accepted = false;
    for (Widget* w = target; w != nullptr; w = (w == this ? nullptr : w->parent())) {
        const Point origin = (w == this) ? Point(0, 0) : offsetWithinWindow(w, this);
        DropEvent ev(files, Point(clientPos.x - origin.x, clientPos.y - origin.y), 0);
        if (w->sendEvent(ev) || ev.isAccepted()) {
            accepted = true;
            break;
        }
    }
    --eventDispatchDepth_;
    flushPendingOverlayDeletes();
    return accepted;
}

// 给当前拖放目标补一个 Leave。没目标时什么都不做 —— 它必须是幂等的，
// 因为平台可能连发两次 Leave（指针滑出控件 + 滑出窗口）。
void Window::leaveDropTarget() {
    Widget* target = dropTarget_;
    dropTarget_ = nullptr;
    if (!target) return;

    ++eventDispatchDepth_;
    DropEvent ev({}, Point(0, 0), 0, DropPhase::Leave);
    target->sendEvent(ev);
    --eventDispatchDepth_;
    flushPendingOverlayDeletes();
}

unsigned Window::dragEnter(const std::vector<std::string>& files, const Point& clientPos,
                           int modifiers, unsigned allowedEffects) {
    // 任何一轮新的 Enter 都意味着上一轮的悬停目标作废了。
    // 为什么不在这里发 Leave：OLE 保证 Enter/Leave 配对，补发反而会让控件收到两次 Leave。
    dropTarget_ = nullptr;
    if (files.empty() || modalChild_ || hasModalOverlay()) return DropEffectNone;

    Widget* target = childAt(clientPos);
    if (!target) target = this;

    ++eventDispatchDepth_;
    unsigned effect = DropEffectNone;
    for (Widget* w = target; w != nullptr; w = (w == this ? nullptr : w->parent())) {
        const Point origin = (w == this) ? Point(0, 0) : offsetWithinWindow(w, this);
        DropEvent ev(files, Point(clientPos.x - origin.x, clientPos.y - origin.y), modifiers,
                     DropPhase::Enter, allowedEffects);
        if (w->sendEvent(ev) || ev.isAccepted()) {
            dropTarget_ = w;
            // 控件没显式设 effect 时默认 Copy：绝大多数"拖进来打开"就是复制语义
            effect = (ev.dropEffect() != DropEffectNone) ? ev.dropEffect() : DropEffectCopy;
            effect &= allowedEffects;
            break;
        }
    }
    --eventDispatchDepth_;
    flushPendingOverlayDeletes();
    return effect;
}

unsigned Window::dragOver(const std::vector<std::string>& files, const Point& clientPos,
                          int modifiers, unsigned allowedEffects) {
    if (files.empty() || modalChild_ || hasModalOverlay()) return DropEffectNone;

    Widget* target = childAt(clientPos);
    if (!target) target = this;

    // 指针滑到了另一个控件上：旧目标收 Leave，新目标重新走一遍 Enter。
    // 少了这一步，高亮会一直停在上一个控件上，直到松手才发现不对。
    if (target != dropTarget_) {
        leaveDropTarget();
        return dragEnter(files, clientPos, modifiers, allowedEffects);
    }
    if (!dropTarget_) return DropEffectNone;

    const Point origin = (dropTarget_ == this) ? Point(0, 0) : offsetWithinWindow(dropTarget_, this);
    DropEvent ev(files, Point(clientPos.x - origin.x, clientPos.y - origin.y), modifiers,
                 DropPhase::Over, allowedEffects);

    ++eventDispatchDepth_;
    dropTarget_->sendEvent(ev);
    --eventDispatchDepth_;
    flushPendingOverlayDeletes();

    unsigned effect = (ev.dropEffect() != DropEffectNone) ? ev.dropEffect() : DropEffectCopy;
    return effect & allowedEffects;
}

void Window::dragLeave() {
    leaveDropTarget();
}

bool Window::startFileDrag(const std::vector<std::string>& utf8Paths, unsigned allowedEffects,
                           unsigned* resultEffect) {
    if (resultEffect) *resultEffect = 0;
    if (utf8Paths.empty() || !impl_) return false;
    return impl_->startFileDrag(utf8Paths, allowedEffects, resultEffect);
}

void Window::framePointerLeave() {
    clearHover();
}

void Window::frameKeyPress(int key, int modifiers) {
    const auto windowLife = guard();
    if (modalChild_ || !keyboardActive_ || (focus_ && focus_->isComposing())) return;
    auto& shortcuts = Application::instance().shortcuts();
    const Shortcut stroke{key, modifiers};
    // 编辑中的剪贴板和文本历史始终由输入框处理，防止写到表格或其他文档。
    if (focus_ && focus_->isTextInput() && (modifiers & ControlModifier) &&
        (key == 'C' || key == 'X' || key == 'V' || key == 'Z' || key == 'Y' || key == 'A')) {
        KeyEvent event(key, modifiers, {});
        ++eventDispatchDepth_;
        focus_->sendEvent(event);
        if (windowLife.expired()) return;
        --eventDispatchDepth_;
        flushPendingOverlayDeletes();
        return;
    }
    if (shortcuts.dispatch(*this, ShortcutScope::Focus, stroke) ||
        shortcuts.dispatch(*this, ShortcutScope::Popup, stroke)) return;
    // 0) 前置按键监听先跑：功能区的 Alt 属于窗口级快捷键，不管焦点在哪都该生效。
    //    只消费自己认得的那几个键，别的原样往下发。
    if (!keyListeners_.empty()) {
        // 监听器也会关闭浮层。与焦点控件一致，等整次按键分派返回后再释放它。
        ++eventDispatchDepth_;
        bool consumed = false;
        const auto list = keyListeners_;
        for (const auto& ent : list) {
            if (ent.second && ent.second(key, modifiers)) { consumed = true; break; }
            if (windowLife.expired()) return;
        }
        if (windowLife.expired()) return;
        --eventDispatchDepth_;
        flushPendingOverlayDeletes();
        if (consumed || windowLife.expired()) return;
    }

    // VK_ESCAPE：浮层的通用关闭键（整条链一起关，子菜单不会残留）
    if (key == Key_Escape && !overlayWidgets_.empty()) {
        const auto count = overlayWidgets_.size();
        ++eventDispatchDepth_;
        dismissAllOverlays();
        --eventDispatchDepth_;
        flushPendingOverlayDeletes();
        // Esc 关闭菜单时不能再传给其下的对话框。
        if (overlayWidgets_.size() < count) return;
    }

    KeyEvent e(key, modifiers, std::string());
    ++eventDispatchDepth_;

    // 模态浮层把焦点锁在自己里面：万一焦点还停在主树上（对话框刚弹出来、或
    // 谁调了 setFocusWidget(nullptr)），先把它拽回来，别让键盘打到被遮住的控件。
    if (const int modal = topModalIndex(); modal >= 0) {
        Widget* box = overlayWidgets_[modal];
        bool inside = false;
        // 菜单和下拉面板是窗口的独立浮层，允许它们在模态层上接收按键。
        for (size_t i = static_cast<size_t>(modal); i < overlayWidgets_.size(); ++i) {
            if (overlayPolicies_[i] != OverlayPolicy::InputTransparent &&
                isSelfOrDescendant(focus_, overlayWidgets_[i])) {
                inside = true;
                break;
            }
        }
        if (!inside && box) {
            if (box->acceptsFocus()) box->setFocus();
            else focusNext(true);
        }
    }

    Widget* f = focus_ ? focus_ : this;
    bool handled = false;
    // 焦点控件不要的键，沿祖先链往上冒：对话框里焦点落在某个按钮上时，Esc 仍然
    // 该被对话框接住（否则"按 Esc 关对话框"只在焦点恰好在对话框自己身上时有效）。
    for (Widget* p = f; p && p != this;) {
        const auto life = p->guard();
        if (p->sendEvent(e) || life.expired()) {
            handled = true;
            break;
        }
        p = p->parent();
    }
    if (windowLife.expired()) return;
    if (!handled && focus_ && sendEvent(e)) handled = true;
    if (windowLife.expired()) return;
    if (!handled && !hasModalOverlay()) {
        handled = shortcuts.dispatch(*this, ShortcutScope::Window, stroke) ||
                  shortcuts.dispatch(*this, ShortcutScope::Application, stroke);
    }
    if (windowLife.expired()) return;

    // Tab / Shift+Tab：控件自己不要（编辑框要 Tab 就自己 return true），走焦点链。
    // 这一条是"这个库还没有 Tab 导航"的那个缺口 —— 从 v1.41 起补上了。
    if (!handled && key == Key_Tab) {
        handled = focusNext((modifiers & ShiftModifier) == 0);
    }

    --eventDispatchDepth_;
    flushPendingOverlayDeletes();
    (void)handled;
}

void Window::frameCharInput(const std::string& text) {
    if (modalChild_) return;
    if (text.empty()) return;
    KeyEvent e(0, 0, text, EventType::CharInput);
    Widget* f = focus_ ? focus_ : this;
    if (f) f->sendEvent(e);
}

void Window::frameComposition(const std::string& preedit, bool commit, int cursorUtf16) {
    if (modalChild_) return;
    Widget* f = focus_ ? focus_ : this;
    if (!f) return;
    f->compositionEvent(preedit, commit);
    if (cursorUtf16 >= 0) f->compositionCursorEvent(cursorUtf16);
}

Rect Window::imeCaretRect() const {
    if (!focus_) return Rect();
    return focus_->inputMethodRect();
}

void Window::frameClose() { close(); }

void Window::frameDpiChanged(float scale, const Rect& suggested) {
    if (scale <= 0.f) return;
    if (std::fabs(scale - scale_) < 0.001f) return;
    const float oldScale = scale_;
    scale_ = scale;
    layoutDirty_ = true;
    if (popupMode_) syncPopupShadowLayer();

    // 先通知、再失效：自绘位图的控件要趁自己的缓存还完整的时候把它丢掉，
    // 否则它会在 invalidateAll 之后的下一帧里拿旧 DPR 的位图重新贴上去。
    DpiChangeEvent ev(oldScale, scale, suggested);
    broadcastEvent(ev);
    dpiChanged.emit(oldScale, scale);

    // DPI 变了等于换了一套物理度量。只标脏是不够的：
    // 控件按旧 scale 算出的 sizeHint、样式缓存里的 dp 派生量、以及按旧 scale
    // 栅格化的图层，都会保留下来，结果就是"一部分元素按新 DPI、一部分还是旧尺寸"。
    // 走一遍和换主题相同的失效链，再整窗重画。
    notifyStyleChanged();
    for (Widget* o : overlays()) {
        if (o) o->notifyStyleChanged();
    }
    invalidateAll();
}

void Window::simulateDpiChange(float scale, const Rect& suggested) {
    // 只走"缩放比变了"这条链路：真机上 WM_DPICHANGED 还会带一块建议矩形让窗口跟着
    // 换尺寸，但**自检时不要自己改窗口大小** —— 单屏机器上把窗口撑到超出屏幕，
    // Windows 会按它所在那块屏的真实 DPI 再回一条 WM_DPICHANGED，把刚设的
    // 缩放比改回去，抓出来的图就成了"窗口变大、字没变大"的假象。
    // 真机路径本来就有系统给的 suggested（平台层 SetWindowPos），不受影响。
    frameDpiChanged(scale, suggested);
}

void Window::broadcastEventTo(Widget* w, Event& e) {
    if (!w) return;
    w->sendEvent(e);   // 认不认领都不影响继续往下传：这是通知，不是可冒泡的输入
    // children() 是活数组：控件的槽里可能删控件（例如"DPI 变了关掉缩略图栏"），
    // 先拷一份再遍历，避免迭代器失效。
    const std::vector<Widget*> kids = w->children();
    for (Widget* c : kids) broadcastEventTo(c, e);
}

void Window::broadcastEvent(Event& e) {
    broadcastEventTo(this, e);
    const std::vector<Widget*> ov = overlays();
    for (Widget* o : ov) broadcastEventTo(o, e);
}

void Window::frameScreenChanged(int screenIndex, const Rect& screenRect, float scale,
                                const Rect& windowRect) {
    ScreenChangeEvent ev(screenIndex, screenRect, scale, windowRect);
    broadcastEvent(ev);
    screenChanged.emit(screenIndex, screenRect, scale);
    // 换屏但 DPI 不变时，界面尺寸不用重算（逻辑像素没变），只重画一遍即可；
    // DPI 变了的那条路会另发 WM_DPICHANGED，由 frameDpiChanged 负责全量失效。
    if (std::fabs(scale - scale_) < 0.001f) invalidateAll();
}

CursorShape Window::frameCursorAt(const Point& pos) {
    if (Widget* ov = overlayAt(pos)) return ov->cursor();
    Widget* t = childAt(pos);
    return t ? t->cursor() : cursor_;
}

void Window::setFocusWidget(Widget* w) {
    if (focus_ == w) return;
    Widget* old = focus_;
    const auto life = guard();
    const Guard oldLife = old ? old->guard() : Guard{};
    focus_ = w;
    ++focusGeneration_;
    focusChanging.emit(w);
    if (life.expired()) return;
    if (oldLife.alive() && focus_ != old) old->focusOutEvent();
    if (life.alive() && focus_ && focus_ == w) focus_->focusInEvent();
}

void Window::forgetWidget(const Widget* w) {
    if (!w) return;
    // 只在"确实指向它"时才动，避免打断别的控件的悬停/焦点状态。
    // 这里不调任何事件：调用点在某控件析构里，让被杀控件再收一次 focusOut 只会再踩一次雷。
    if (isSelfOrDescendant(focus_, w)) { focus_ = nullptr; ++focusGeneration_; }
    if (isSelfOrDescendant(mouseGrab_, w)) mouseGrab_ = nullptr;
    if (isSelfOrDescendant(hover_, w)) hover_ = nullptr;
    if (isSelfOrDescendant(toolTipAnchor_, w)) {
        toolTipAnchor_ = nullptr;
        if (tooltip_ && tooltip_ != w) closeOverlay(tooltip_);
    }
    if (tooltip_ == w) tooltip_ = nullptr;
    for (auto& item : modalFocusHistory_) {
        if (isSelfOrDescendant(item.second, w)) item.second = nullptr;
    }
}

} // namespace nui

#include "nakedui/core/window.h"

#include "nakedui/core/application.h"
#include "nakedui/core/engine.h"
#include "nakedui/core/layout.h"
#include "nakedui/core/placement.h"
#include "nakedui/core/tooltip.h"
#include "platform/platform.h"
#include "platform/platform_window.h"

#include <algorithm>
#include <cmath>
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
    Application::instance().unregisterWindow(this);
    if (toolTipTimer_) {
        Application::instance().stopTimer(toolTipTimer_);
        toolTipTimer_ = 0;
    }
    tooltip_ = nullptr;
    toolTipAnchor_ = nullptr;
    for (Widget* o : overlayWidgets_) {
        releaseTransient(o);
        delete o;
    }
    overlayWidgets_.clear();
    overlayPolicies_.clear();
    impl_.reset();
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
}

void Window::raiseToFront() {
    if (!impl_) return;
    if (!shown_) show();
    detail::platformRaiseWindow(impl_->nativeHandle());
}

void Window::hide() {
    if (!impl_) return;
    hideToolTip();
    clearHover();
    shown_ = false;
    visible_ = false;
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
    if (closing_) return;
    closing_ = true;
    if (!closeRequested()) {
        closing_ = false;
        return;
    }
    aboutToClose.emit();   // 浮窗在这里把区域停回主容器（信号里还能安全改父子关系）
    hide();
    if (!Application::instance().hasVisibleWindow()) Application::instance().quit();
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
    if (impl_) impl_->setAcrylicBackdrop(on, opacity);
}

void Window::setBackdropBlur(bool on, float radiusDp, float tintOpacity) {
    backdropBlur_ = on;
    backdropTint_ = tintOpacity;
    if (impl_) impl_->setBackdropBlur(on, radiusDp, tintOpacity);
}

bool Window::isMaximized() const { return impl_ && impl_->isMaximized(); }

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
    if (policy == OverlayPolicy::Modal) {
        // 记下"弹出之前焦点在哪"：关掉对话框要还回去。
        modalPrevFocus_ = focus_;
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
    const int se = overlay->shadowExtent();
    if (se > 0) dirty = dirty.adjusted(-se, -se, -se, -se);
    requestRepaint(dirty);
}

void Window::removeOverlay(Widget* overlay) {
    if (!overlay) return;
    for (size_t i = 0; i < overlayWidgets_.size(); ++i) {
        if (overlayWidgets_[i] != overlay) continue;
        overlayWidgets_.erase(overlayWidgets_.begin() + static_cast<long>(i));
        overlayPolicies_.erase(overlayPolicies_.begin() + static_cast<long>(i));
        pendingDelete_.erase(std::remove(pendingDelete_.begin(), pendingDelete_.end(), overlay), pendingDelete_.end());
        releaseTransient(overlay);
        requestRepaint(overlay->geometry());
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
        requestRepaint(overlay->geometry());
        return;
    }
}

void Window::closeOverlay(Widget* overlay) {
    if (!overlay || !hasOverlay(overlay)) return;
    // 给浮层一个收尾机会：把焦点还回去、级联关掉它自己开的子浮层
    overlay->overlayClosing();
    if (!hasOverlay(overlay)) return;  // 收尾过程里可能已经把自己关了
    // 关之前先记下它占的客户区：关掉以后这块要重画主树内容
    const Rect vacated = overlay->geometry();
    // 关掉后这块要重画主树；阴影覆盖到的外圈同样要还原
    Rect vacatedDirty = vacated;
    {
        const int se = overlay->shadowExtent();
        if (se > 0) vacatedDirty = vacatedDirty.adjusted(-se, -se, -se, -se);
    }

    for (size_t i = 0; i < overlayWidgets_.size(); ++i) {
        if (overlayWidgets_[i] != overlay) continue;
        const OverlayPolicy pol = overlayPolicies_[i];
        overlayWidgets_.erase(overlayWidgets_.begin() + static_cast<long>(i));
        overlayPolicies_.erase(overlayPolicies_.begin() + static_cast<long>(i));
        if (pol == OverlayPolicy::Modal) {
            // 模态关掉：焦点还给弹出它之前的那个控件（对话框 = "回到我刚才按的按钮"）。
            Widget* back = modalPrevFocus_;
            modalPrevFocus_ = nullptr;
            if (back) setFocusWidget(back);
        }
        break;
    }
    if (isSelfOrDescendant(hover_, overlay)) hover_ = nullptr;
    if (isSelfOrDescendant(focus_, overlay)) focus_ = nullptr;
    if (isSelfOrDescendant(mouseGrab_, overlay)) mouseGrab_ = nullptr;
    if (tooltip_ == overlay) tooltip_ = nullptr;
    if (isSelfOrDescendant(toolTipAnchor_, overlay)) toolTipAnchor_ = nullptr;

    // 事件分发中途不能直接 delete：控件自己的处理函数可能还在栈上
    if (inEventDispatch_) {
        pendingDelete_.push_back(overlay);
    } else {
        releaseTransient(overlay);
        delete overlay;
    }
    requestRepaint(vacatedDirty);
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
        if (overlayPolicies_[i] == OverlayPolicy::InputTransparent) continue;
        const Rect& g = o->geometry();
        if (!g.contains(windowPos)) continue;
        Widget* hit = o->childAt(Point(windowPos.x - g.x, windowPos.y - g.y));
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
    if (pendingDelete_.empty()) return;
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
    for (Widget* o : overlayWidgets_) {
        if (!o || !o->isVisible()) continue;
        const Rect r = o->geometry();
        const int overlayRadius = std::max(0, o->overlayCornerRadius());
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
        const std::vector<Widget*> snapshot = Widget::animatedWidgets();
        for (Widget* w : snapshot) {
            // 快照里的指针只在"本帧开始时仍存活"这一点上有保证；
            // animate() 里删掉的控件会在自己的析构里摘表，但当前快照还指着它，
            // 所以只走"仍在本窗口树上"的那批：window() 对已摘链的控件返回 nullptr。
            if (!w || !w->isAnimated()) continue;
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
    const Rect full(0, 0, clientSize.w, clientSize.h);
    const Color edge = theme().windowFrame;

    // 背景
    canvas.save();
    canvas.clipRect(full);
    bool drewBackdrop = false;
    if (backdropBlur_ && impl_) {
        if (ImageRef img = impl_->backdropImage()) {
            // 底图是整屏模糊图：按屏幕坐标把它对齐到当前窗口位置（窗口移动时自然跟手）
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
    } else {
        canvas.fillRect(full, theme().windowBackground);
    }
    canvas.restore();

    // 主树 + 浮层
    canvas.save();
    paintTree(canvas);
    paintOverlays(canvas);
    canvas.restore();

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
    lastPointer_ = pos;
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
    // 唯一例外是松手 —— 抓取要清掉，否则模态弹出来时按着的那一下会把抓取留给它。
    if (hasModalOverlay() && overlayAt(pos) == nullptr) {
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

    // 浮层优先：挡住主树，点外部则关闭
    if (!overlayWidgets_.empty()) {
        Widget* ov = overlayAt(pos);
        if (ov) {
            inEventDispatch_ = true;
            Widget* accepted = dispatchMouseTo(mouseGrab_ ? mouseGrab_ : ov, pos, ma, button, buttons, wheelDelta,
                                               modifiers);
            // 同主路径：浮层里的双击没人要时退化成按下，否则连点的第二下会丢
            if (ma == MouseDoubleClick && !accepted) {
                ma = MousePress;
                accepted = dispatchMouseTo(mouseGrab_ ? mouseGrab_ : ov, pos, ma, button, buttons, wheelDelta,
                                           modifiers);
            }
            if (ma == MousePress && accepted) {
                mouseGrab_ = accepted;
            } else if (ma == MouseRelease) {
                mouseGrab_ = nullptr;
            }
            inEventDispatch_ = false;
            flushPendingOverlayDeletes();
            return;
        }
        if (ma == MousePress && !overlayWidgets_.empty()) {
            // 点击落在浮层外：整条浮层链（含级联子菜单）一起关，本次点击不再下传
            // （避免"点一下既关菜单又点到被菜单挡住的东西"）
            dismissAllOverlays();
            flushPendingOverlayDeletes();
            return;
        }
    }

    Widget* target = mouseGrab_ ? mouseGrab_ : childAt(pos);
    if (!target) target = this;

    inEventDispatch_ = true;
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
        mouseGrab_ = accepted;
        Widget* f = accepted;
        while (f && f != this && !f->acceptsFocus()) f = f->parent();
        if (focus_ && hasOverlay(focus_)) {
            // 浮层在这次按下里把焦点抢走了（点按钮弹出带输入框的面板）：不能再抢回去，
            // 否则面板里的输入框永远收不到键盘 —— 表现就是"搜索框点不动、打不进字"。
        } else if (f && f != this && f->acceptsFocus()) {
            // 鼠标点出来的焦点不画焦点环（focus-visible）：键盘用户才需要那圈提示，
            // 鼠标用户刚点过自己就知道焦点在哪，多一圈边框只是噪音。
            f->setFocusVisible(false);
            f->setFocus();
        } else {
            // 点在空白/非交互区：焦点要还回去。否则输入框的光标会一直在闪，
            // 用户以为还在编辑，敲键盘却打进上一个控件。
            setFocusWidget(nullptr);
        }
    } else if (ma == MouseRelease) {
        mouseGrab_ = nullptr;
    }
    inEventDispatch_ = false;
    flushPendingOverlayDeletes();
}

// 文件拖入：命中控件 → 逐层向父控件冒泡，第一个 accept 的吃掉。
// 为什么不走 dispatchMouseTo：那条路会顺手改 hover / 焦点 / 抓取，而"松手放下文件"
// 不该改变任何输入状态（尤其不能把焦点从正在编辑的输入框里抢走）。
bool Window::dropFiles(const std::vector<std::string>& files, const Point& clientPos) {
    if (files.empty()) return false;
    if (hasModalOverlay()) return false;   // 模态期间不接新文档

    // 放下之后这次拖放就结束了。平台的 DragLeave 会在其后到，target 已清就没有重复通知。
    dropTarget_ = nullptr;

    Widget* target = childAt(clientPos);
    if (!target) target = this;

    inEventDispatch_ = true;
    bool accepted = false;
    for (Widget* w = target; w != nullptr; w = (w == this ? nullptr : w->parent())) {
        const Point origin = (w == this) ? Point(0, 0) : offsetWithinWindow(w, this);
        DropEvent ev(files, Point(clientPos.x - origin.x, clientPos.y - origin.y), 0);
        if (w->sendEvent(ev) || ev.isAccepted()) {
            accepted = true;
            break;
        }
    }
    inEventDispatch_ = false;
    flushPendingOverlayDeletes();
    return accepted;
}

// 给当前拖放目标补一个 Leave。没目标时什么都不做 —— 它必须是幂等的，
// 因为平台可能连发两次 Leave（指针滑出控件 + 滑出窗口）。
void Window::leaveDropTarget() {
    Widget* target = dropTarget_;
    dropTarget_ = nullptr;
    if (!target) return;

    inEventDispatch_ = true;
    DropEvent ev({}, Point(0, 0), 0, DropPhase::Leave);
    target->sendEvent(ev);
    inEventDispatch_ = false;
    flushPendingOverlayDeletes();
}

unsigned Window::dragEnter(const std::vector<std::string>& files, const Point& clientPos,
                           int modifiers, unsigned allowedEffects) {
    // 任何一轮新的 Enter 都意味着上一轮的悬停目标作废了。
    // 为什么不在这里发 Leave：OLE 保证 Enter/Leave 配对，补发反而会让控件收到两次 Leave。
    dropTarget_ = nullptr;
    if (files.empty() || hasModalOverlay()) return DropEffectNone;

    Widget* target = childAt(clientPos);
    if (!target) target = this;

    inEventDispatch_ = true;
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
    inEventDispatch_ = false;
    flushPendingOverlayDeletes();
    return effect;
}

unsigned Window::dragOver(const std::vector<std::string>& files, const Point& clientPos,
                          int modifiers, unsigned allowedEffects) {
    if (files.empty() || hasModalOverlay()) return DropEffectNone;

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

    inEventDispatch_ = true;
    dropTarget_->sendEvent(ev);
    inEventDispatch_ = false;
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
    // 0) 前置按键监听先跑：功能区的 Alt 属于窗口级快捷键，不管焦点在哪都该生效。
    //    只消费自己认得的那几个键，别的原样往下发。
    if (!keyListeners_.empty()) {
        const auto list = keyListeners_;
        for (const auto& ent : list) {
            if (ent.second && ent.second(key, modifiers)) return;
        }
    }

    // VK_ESCAPE：浮层的通用关闭键（整条链一起关，子菜单不会残留）
    if (key == 27 && !overlayWidgets_.empty()) {
        inEventDispatch_ = true;
        dismissAllOverlays();
        inEventDispatch_ = false;
        flushPendingOverlayDeletes();
        if (overlayWidgets_.empty()) return;
    }

    KeyEvent e(key, modifiers, std::string());
    inEventDispatch_ = true;

    // 模态浮层把焦点锁在自己里面：万一焦点还停在主树上（对话框刚弹出来、或
    // 谁调了 setFocusWidget(nullptr)），先把它拽回来，别让键盘打到被遮住的控件。
    if (const int modal = topModalIndex(); modal >= 0) {
        Widget* box = overlayWidgets_[modal];
        bool inside = false;
        for (Widget* p = focus_; p; p = p->parent()) {
            if (p == box) {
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
    for (Widget* p = f; p && p != this && !handled; p = p->parent()) {
        if (p->sendEvent(e)) handled = true;
    }
    if (!handled && focus_ && sendEvent(e)) handled = true;

    // Tab / Shift+Tab：控件自己不要（编辑框要 Tab 就自己 return true），走焦点链。
    // 这一条是"这个库还没有 Tab 导航"的那个缺口 —— 从 v1.41 起补上了。
    if (!handled && key == Key_Tab) {
        handled = focusNext((modifiers & ShiftModifier) == 0);
    }

    inEventDispatch_ = false;
    flushPendingOverlayDeletes();
    (void)handled;
}

void Window::frameCharInput(const std::string& text) {
    if (text.empty()) return;
    KeyEvent e(0, 0, text, EventType::CharInput);
    Widget* f = focus_ ? focus_ : this;
    if (f) f->sendEvent(e);
}

void Window::frameComposition(const std::string& preedit, bool commit, int cursorUtf16) {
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
    focus_ = w;
    if (old) old->focusOutEvent();
    if (focus_) focus_->focusInEvent();
}

void Window::forgetWidget(const Widget* w) {
    if (!w) return;
    // 只在"确实指向它"时才动，避免打断别的控件的悬停/焦点状态。
    // 这里不调任何事件：调用点在某控件析构里，让被杀控件再收一次 focusOut 只会再踩一次雷。
    if (isSelfOrDescendant(focus_, w)) focus_ = nullptr;
    if (isSelfOrDescendant(mouseGrab_, w)) mouseGrab_ = nullptr;
    if (isSelfOrDescendant(hover_, w)) hover_ = nullptr;
    if (isSelfOrDescendant(toolTipAnchor_, w)) {
        toolTipAnchor_ = nullptr;
        if (tooltip_ && tooltip_ != w) closeOverlay(tooltip_);
    }
    if (tooltip_ == w) tooltip_ = nullptr;
    if (modalPrevFocus_ && isSelfOrDescendant(modalPrevFocus_, w)) modalPrevFocus_ = nullptr;
}

} // namespace nui

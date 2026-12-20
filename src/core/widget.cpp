#include "nakedui/core/widget.h"

#include "nakedui/anim/anim.h"
#include "nakedui/core/application.h"
#include "nakedui/core/layout.h"
#include "nakedui/core/window.h"
#include "nakedui/graphics/stroke.h"
#include "nakedui/theme/theme.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace nui {
namespace {

// hover/pressed 光晕与底色一体绘制：在控件（含内部行/页签这类子区域光晕）画完之后，
// 按同一 rect/圆角挖掉轮廓内部，只在轮廓外侧铺柔光。
// 光晕只落在底色轮廓之外，轮廓内一个像素都不叠，因此不会二次染色，
// 也不会因为以前向外让 1px 而在圆角边留下明显空隙。
void paintWidgetGlow(Canvas& c, Widget* w) {
    if (!w || !w->isVisible() || !w->isEnabled()) return;
    const Theme& theme = w->theme();
    if (!theme.glowEnabled || !c.caps().shadow) return;
    Widget::FocusGlowSpec spec;
    if (!w->focusGlow(spec) || spec.strength <= 0.001f || spec.rect.isEmpty()) return;
    const int baseA = std::clamp(static_cast<int>(spec.color.a), 0, 255);
    const int a = std::clamp(static_cast<int>(std::lround(static_cast<float>(baseA) * spec.strength * 0.90f)), 0, 255);
    if (a <= 0) return;

    const int radius = std::max(0, spec.radius);
    const int pad = w->dp(12);
    const Rect outer = w->rect().adjusted(-pad, -pad, -pad, -pad);
    PathData outside;
    outside.beginContour();
    outside.addPoint(static_cast<float>(outer.x), static_cast<float>(outer.y));
    outside.addPoint(static_cast<float>(outer.right()), static_cast<float>(outer.y));
    outside.addPoint(static_cast<float>(outer.right()), static_cast<float>(outer.bottom()));
    outside.addPoint(static_cast<float>(outer.x), static_cast<float>(outer.bottom()));
    // 精确挖掉 hover 底色轮廓本身：光晕只留在外侧，不往半透明底色里染色。
    // Path 坐标和 Canvas 矩形一样已经是设备像素，圆角按画布 DPI 换算到设备像素，
    // 才能和 fillRoundRect / drawShadow 的圆角完全重合（否则高 DPI 下洞比底色小一圈）。
    fillRoundRectPath(spec.rect, static_cast<float>(c.dp(radius)), outside);
    outside.computeBounds(1);

    c.save();
    c.setFillRule(FillRule::EvenOdd);
    c.clipPath(PathRef(new PathData(outside)), Point(0, 0));
    Canvas::ShadowSpec glow;
    glow.dx = 0.f;
    glow.dy = 0.f;
    glow.blur = static_cast<float>(c.dp(3));  // ShadowSpec::blur 是设备像素：3dp * 当前 DPI
    glow.spread = 0.f;
    glow.color = spec.color.withAlpha(a);
    c.drawShadow(spec.rect, radius, glow);
    c.restore();
}

} // namespace

Widget::Widget() = default;

Widget::Widget(Widget* parent) {
    if (parent) parent->addChild(this);
}

int Widget::s_animatedCount = 0;
std::vector<Widget*> Widget::s_animWidgets;

const std::vector<Widget*>& Widget::animatedWidgets() { return s_animWidgets; }

Widget::~Widget() {
    destroyed.emit();
    // 动画可能正指着这个控件的字段：先摘干净，否则下一帧 tick 就是悬空写
    anim::cancelFor(this);
    // 带动画态析构的要把全局计数还回去（浮层/对话框常常没人调 setAnimated(false)）
    if (animated_) {
        animated_ = false;
        --s_animatedCount;
        // 登记表里的裸指针必须摘掉，否则下一帧 tick 就是悬空写
        auto& v = s_animWidgets;
        for (size_t i = 0; i < v.size(); ++i) {
            if (v[i] == this) {
                v[i] = v.back();
                v.pop_back();
                break;
            }
        }
    }
    // 窗口里的焦点/鼠标抓取/悬停都是裸指针，控件一删必须先摘掉。
    // 表格编辑框就是"有焦点 + 有鼠标抓取"的短命子控件：不摘，下一次鼠标移动
    // 或按键会直接派发到已释放内存（表现为双击编辑后点一下就闪退）。
    // 放在 releaseChild 之前做：这一步之后 window() 就找不到窗口了。
    if (Window* w = window()) w->forgetWidget(this);
    if (parent_) parent_->releaseChild(this);
    for (Widget* c : children_) {
        c->parent_ = nullptr;
        delete c;
    }
    children_.clear();
}

// ------------------------------------------------------------------ 控件树

void Widget::addChild(Widget* child) {
    if (!child || child == this) return;
    if (child->parent_ == this) return;
    child->setParent(this);
}

void Widget::releaseChild(Widget* child) {
    auto it = std::find(children_.begin(), children_.end(), child);
    if (it == children_.end()) return;
    // 摘链之前先把窗口里指向它的裸指针清掉：之后 child->window() 就找不到窗口了。
    // destroyEditor 是"先 releaseChild 再 delete"，只靠 ~Widget 兜不住
    // （那时 parent_ 已是 nullptr），窗口的 focus_ 会留下悬空指针。
    if (child) {
        if (Window* w = child->window()) w->forgetWidget(child);
    }
    children_.erase(it);
    if (child) child->parent_ = nullptr;
    layoutDirty_ = true;
    update();
}

void Widget::setParent(Widget* parent) {
    if (parent_ == parent) return;
    if (parent_) parent_->releaseChild(this);
    parent_ = parent;
    if (parent_) {
        parent_->children_.push_back(this);
        parent_->layoutDirty_ = true;
        parent_->update();
    }
}

Widget* Widget::childAt(const Point& localPos) const {
    const Point off = childOffset();
    for (auto it = children_.rbegin(); it != children_.rend(); ++it) {
        Widget* c = *it;
        if (!c->visible_) continue;
        if (!childrenClip_.isEmpty() && !childrenClip_.contains(localPos)) continue;
        const Rect g = c->geo_.translated(off);
        if (!g.contains(localPos)) continue;
        const Point childLocal(localPos.x - g.x, localPos.y - g.y);
        if (Widget* deep = c->childAt(childLocal)) return deep;
        return c;
    }
    return nullptr;
}

void Widget::setChildrenClip(const Rect& r) {
    if (childrenClip_ == r) return;
    childrenClip_ = r;
    update();
}

Window* Widget::window() const {
    const Widget* w = this;
    while (w) {
        if (w->isWindow_) return static_cast<Window*>(const_cast<Widget*>(w));
        w = w->parent_;
    }
    return nullptr;
}

// -------------------------------------------------------------------- 几何

void Widget::setGeometry(const Rect& r) {
    const bool sizeChanged = (r.w != geo_.w || r.h != geo_.h);
    const bool posChanged = (r.x != geo_.x || r.y != geo_.y);
    if (!sizeChanged && !posChanged) return;

    const Size oldSize(geo_.w, geo_.h);
    // 老位置也要标脏：脏区是按"控件现在的矩形"算的，只标新矩形的话，
    // 移动过的控件会在原来的位置留下一串残影（拖动 ghost 时那道拖影就是这么来的）。
    // 必须在改 geo_ 之前取，改完 windowRect() 就是新位置了。
    const Rect oldWindowRect = windowRect();
    geo_ = r;

    if (sizeChanged) {
        if (layout_) {
            layoutDirty_ = false;
            layout_->apply(rect());
        }
        resizeEvent(oldSize);
        update();
    } else {
        update();
    }

    if (Window* win = window()) {
        // 阴影画在控件矩形外面，脏区照样要含它（和 update() 里同一套口径）
        Rect vac = oldWindowRect;
        const int e = paintOverflowExtent();
        if (e > 0) vac = vac.adjusted(-e, -e, -e, -e);
        win->requestRepaint(vac);
    }
}

void Widget::move(int x, int y) { setGeometry(Rect(x, y, geo_.w, geo_.h)); }

void Widget::resize(int w, int h) { setGeometry(Rect(geo_.x, geo_.y, w, h)); }

Point Widget::mapToGlobal(const Point& local) const {
    Point r = local;
    const Widget* w = this;
    const Widget* root = this;
    while (w) {
        r.x += w->geo_.x;
        r.y += w->geo_.y;
        if (const Widget* par = w->parent_) {
            const Point off = par->childOffset();  // 滚动位移只影响"显示在哪"
            // childOffset 是给画布用的位移量（滚动时为负），所以这里是加不是减：
            // 窗口坐标 = 各级 geo 之和 + 各级父控件的 childOffset。
            // 写成减号会让滚过的控件偏出 2×滚动量（菜单/气泡会飘到别处）。
            r.x += off.x;
            r.y += off.y;
        }
        root = w;
        w = w->parent_;
    }
    if (root && root->isWindow_) {
        const Point origin = static_cast<const Window*>(root)->screenOrigin();
        r.x += origin.x;
        r.y += origin.y;
    }
    return r;
}

Point Widget::mapFromGlobal(const Point& global) const {
    return global - mapToGlobal(Point(0, 0));
}

Rect Widget::globalRect() const {
    const Point tl = mapToGlobal(Point(0, 0));
    return Rect(tl.x, tl.y, geo_.w, geo_.h);
}

// -------------------------------------------------------------------- 状态

void Widget::setVisible(bool on) {
    if (visible_ == on) return;
    visible_ = on;
    if (!on && hasFocus()) {
        if (Window* w = window()) w->setFocusWidget(nullptr);
    }
    update();
}

bool Widget::isEnabled() const { return enabled_ && (!parent_ || parent_->isEnabled()); }

void Widget::setEnabled(bool on) {
    if (enabled_ == on) return;
    enabled_ = on;
    update();
}

bool Widget::hasFocus() const {
    const Window* w = window();
    return w && w->focusWidget() == this;
}

void Widget::setFocus() {
    Window* w = window();
    if (!w) return;
    if (!isEnabled() || !visible_) return;
    w->setFocusWidget(this);
}

// -------------------------------------------------------------------- 尺寸

Size Widget::sizeHint() const {
    if (layout_) return layout_->sizeHint();
    return Size(0, 0);
}

Size Widget::minimumSizeHint() const {
    if (layout_) return layout_->minimumSize();
    return Size(0, 0);
}

Size Widget::minimumSize() const {
    if (hasExplicitMin_) return explicitMin_;
    return minimumSizeHint();
}

Size Widget::preferredSize() const {
    if (hasFixed_) return fixed_;
    const Size h = sizeHint();
    const Size m = minimumSize();
    return Size(std::max(h.w, m.w), std::max(h.h, m.h));
}

void Widget::setMinimumSize(const Size& s) {
    hasExplicitMin_ = true;
    explicitMin_ = s;
    // 这一笔是按"当前缩放比"换算出来的设备像素：记下来，换屏后才知道该按几比几折。
    pxScale_ = scaleFactor();
    updateGeometry();
    update();
}

void Widget::setFixedSize(const Size& s) {
    hasExplicitMin_ = true;
    explicitMin_ = s;
    // 定死的尺寸同时是"布局要量到的期望尺寸"：只往最小尺寸里塞，
    // 容器的 sizeHint 仍然按内容算（例如一行"标签 + 输入框"要 292 宽），
    // 于是 110 宽的行容器被撑到 292 —— 这就是"设了 setFixedSize 却没效果"。
    hasFixed_ = true;
    fixed_ = s;
    pxScale_ = scaleFactor();   // 同上：这批设备像素是按当前比例算的
    setGeometry(Rect(geo_.x, geo_.y, s.w, s.h));
    updateGeometry();
}

void Widget::updateGeometry() {
    // 期望尺寸变了：沿父链一路标脏。只标直接父级不够——中间几层可能是"没有布局的
    // 纯容器"（例如 WorkArea 里的包一层壳），真正排布的是更上面的布局；漏标就会
    // 出现"侧栏拖宽了，可停靠宿主不动"这种不动症。
    for (Widget* p = parent_; p; p = p->parent_) {
        p->layoutDirty_ = true;
        if (p->layout_) p->update();
    }
}

void Widget::adjustSize() {
    const Size s = sizeHint().expandedTo(minimumSize());
    resize(std::max(1, s.w), std::max(1, s.h));
}

// -------------------------------------------------------------------- 绘制

int Widget::paintGlowPadding() const {
    return theme().glowEnabled ? dp(12) : 0;
}

void Widget::paintOwnGlow(Canvas& c) {
    paintWidgetGlow(c, this);
}

int Widget::paintOverflowExtent() const {
    return std::max(paintedShadowExtent(), paintGlowPadding());
}

void Widget::update() {
    if (Window* w = window()) {
        // 脏区要含浮层阴影的外扩部分：阴影画在控件矩形**外面**，
        // 只标自身矩形的话那一圈永远轮不到重画（菜单的阴影就是因此整圈不出现，
        // 只有偶尔整窗重绘时才在角落露出一点，看着像"黑三角"）。
        Rect wr = windowRect();
        const int e = paintOverflowExtent();
        // adjusted(l,t,r,b) 的右/下是“从右/下边往里收”，要外扩就四个方向都给负值。
        if (e > 0) wr = wr.adjusted(-e, -e, -e, -e);
        w->requestRepaint(wr);
    }
}

void Widget::update(const Rect& r) {
    if (r.isEmpty()) return;
    if (Window* w = window()) {
        const Rect wr = windowRect();
        w->requestRepaint(Rect(wr.x + r.x, wr.y + r.y, r.w, r.h));
    }
}

Rect Widget::windowRect() const {
    Point p(0, 0);
    for (const Widget* it = this; it; it = it->parent_) {
        p.x += it->geo_.x;
        p.y += it->geo_.y;
        if (const Widget* par = it->parent_) {
            const Point off = par->childOffset();
            p.x += off.x;
            p.y += off.y;
        }
    }
    return Rect(p.x, p.y, geo_.w, geo_.h);
}

void Widget::adoptTransient(Widget* child) {
    if (!child || child == this) return;
    child->parent_ = this;
}

void Widget::releaseTransient(Widget* child) {
    if (!child) return;
    if (child->parent_ == this) child->parent_ = nullptr;
}

int Widget::animatedCount() { return s_animatedCount; }

bool Widget::motionEnabled() const {
    const Application& app = Application::instance();
    if (!app.animationsEnabled() || app.reducedMotion()) return false;
    for (const Widget* widget = this; widget; widget = widget->parent()) {
        if (!widget->motionEnabled_) return false;
    }
    return true;
}

void Widget::setAnimated(bool on) {
    if (animated_ == on) return;
    animated_ = on;
    if (on) {
        ++s_animatedCount;
        s_animWidgets.push_back(this);
    } else {
        --s_animatedCount;
        auto& v = s_animWidgets;
        for (size_t i = 0; i < v.size(); ++i) {
            if (v[i] == this) {
                v[i] = v.back();
                v.pop_back();
                break;
            }
        }
    }
    // 切到动画态时立刻催一帧，避免要等下一次输入才动起来
    if (on) update();
}

void Widget::paintTree(Canvas& c) { paintTreeCulled(c, Rect()); }

namespace {
// 图层 id 全局唯一：渲染器按 id 认缓存，两个控件撞 id 会互相踩
int nextLayerId() {
    static std::atomic<int> counter{1};
    return counter.fetch_add(1, std::memory_order_relaxed);
}
} // namespace

void Widget::setLayered(bool on) {
    if (layered_ == on) return;
    layered_ = on;
    if (on && layerId_ == 0) layerId_ = nextLayerId();
    update();
}

void Widget::setDerivedSurfaceOpacity(bool on) {
    if (derivedSurfaceOpacity_ == on) return;
    derivedSurfaceOpacity_ = on;
    update();
    for (Widget* child : children_) child->update();
}

bool Widget::inDerivedSurfaceOpacityTree() const {
    for (const Widget* w = this; w; w = w->parent_) {
        if (w->derivedSurfaceOpacity_) return true;
    }
    return false;
}

void Widget::setOpacity(float a) {
    const float v = a < 0.f ? 0.f : (a > 1.f ? 1.f : a);
    if (opacity_ == v) return;
    opacity_ = v;
    update();
    // 子树也被这段组透明包着，它们的像素同样变了
    for (Widget* child : children_) child->update();
}

void Widget::setDecorPaint(const VisualPaint& p) {
    if (decor_ == p) return;
    decor_ = p;
    update();
}

void Widget::setClipRadius(int r) {
    const int v = r < 0 ? 0 : r;
    if (clipRadius_ == v) return;
    clipRadius_ = v;
    update();
}

// -------------------------------------------------------------------- 样式

const Theme& Widget::theme() const {
    for (const Widget* it = this; it; it = it->parent_) {
        if (it->themeOverride_) return *it->themeOverride_;
    }
    return Application::instance().theme();
}

void Widget::setThemeOverride(const Theme& t) {
    themeOverride_ = std::make_unique<Theme>(t);
    notifyStyleChanged();
    update();
}

void Widget::clearThemeOverride() {
    if (!themeOverride_) return;
    themeOverride_.reset();
    notifyStyleChanged();
    update();
}

void Widget::notifyStyleChanged() {
    // 先看缩放比是不是换了（换屏 / 换 DPI）：换了就把"按旧比例算出来的设备像素量"
    // 整体按比例重算一遍，再往下通知。
    // 为什么必须有这一步：dp() 是现算的（跟着窗口比例走），但 setFixedSize /
    // setMinimumSize 存的是**当时的设备像素**、Layout 存的外边距与间距也是。换屏之后
    // 前者不跟着变，就出现"一行固定 132dp 的容器在 200% 屏上还是 165px（= 132×1.25）"，
    // 组宽算窄了、文字按新比例画，于是被裁、整体变小、右边空一大片。
    // 比对的基准是 pxScale_（setFixedSize / setMinimumSize 落值那一刻记下的比例），
    // 不是"上一次通知时见到的比例" —— 后者在"控件还没被通知过就先换屏"时会被初始化成
    // 新比例，这一次换屏整个漏掉；等再换回来时又按新比例折一次，越折越小、回不去。
    const float sc = scaleFactor();
    if (pxScale_ <= 0.f) {
        pxScale_ = sc;
    } else if (std::fabs(sc - pxScale_) > 0.001f) {
        rebaseForScale(sc / pxScale_);
        pxScale_ = sc;
    }

    for (Widget* c : children_) c->notifyStyleChanged();
    // 主题换了，字号、内边距、最小高度都可能变 —— 只 update() 会让控件保持旧尺寸，
    // 视觉上就是"换主题后尺寸不跟着换"。这里让父布局失效，下一帧按新 sizeHint 重排。
    // 自己那一份 dirty 不在这里标：带 Layout 的控件由各自的重排入口负责，手写布局的
    // 控件靠覆盖 notifyStyleChanged 里的 relayout() 收拾 —— 全局硬标一份会在
    // "正在遍历子控件"的途中触发重排（重排里可能增删子控件），把遍历器写坏。
    updateGeometry();
    update();
}

// 缩放比变了：固定 / 最小尺寸、布局的外边距与间距都按比例重算。
// 只乘比例、不重算逻辑值，是为了让"调用方传进来的就是设备像素"的既有口径不破。
void Widget::rebaseForScale(float factor) {
    if (factor <= 0.f || std::fabs(factor - 1.f) < 0.001f) return;
    const auto scaleSize = [factor](Size s) {
        return Size(std::max(0, static_cast<int>(std::lround(s.w * factor))),
                    std::max(0, static_cast<int>(std::lround(s.h * factor))));
    };
    if (hasFixed_) {
        fixed_ = scaleSize(fixed_);
        explicitMin_ = fixed_;
        setGeometry(Rect(geo_.x, geo_.y, fixed_.w, fixed_.h));
        layoutDirty_ = true;
        if (layout_) layout_->apply(rect());
        update();
    } else if (hasExplicitMin_) {
        explicitMin_ = scaleSize(explicitMin_);
        layoutDirty_ = true;
    }
    if (layout_) layout_->rebaseForScale(factor);
}

// ---------------------------------------------------------------- 事件入口
//
// 顺序与 Qt 一致：eventFilter（可多个，任意一个返回 true 就吃下）→ event() → 具体虚函数。
// 过滤器是"在别人之前看一眼"的唯一手段：换屏/DPI 这类系统通知、以及"拖文件进窗口
// 全场高亮"这种跨控件逻辑，都必须跑在所有控件自己的处理之前。

bool Widget::sendEvent(Event& e) {
    for (EventFilter* f : filters_) {
        if (f && f->eventFilter(*this, e)) {
            e.setFiltered();
            return true;
        }
    }
    const bool handled = event(e);
    return handled || e.isAccepted();
}

bool Widget::filteredBy(Event& e) {
    for (Widget* w = this; w; w = w->parent()) {
        for (EventFilter* f : w->filters_) {
            if (f && f->eventFilter(*w, e)) {
                e.setFiltered();
                return true;
            }
        }
    }
    return false;
}

bool Widget::event(Event& e) {
    switch (e.type()) {
    case EventType::MousePress:
        return mousePressEvent(static_cast<MouseEvent&>(e));
    case EventType::MouseRelease:
        return mouseReleaseEvent(static_cast<MouseEvent&>(e));
    case EventType::MouseMove:
        return mouseMoveEvent(static_cast<MouseEvent&>(e));
    case EventType::MouseDoubleClick:
        return mouseDoubleClickEvent(static_cast<MouseEvent&>(e));
    case EventType::Wheel:
        return wheelEvent(static_cast<MouseEvent&>(e));
    case EventType::KeyPress:
        return keyPressEvent(static_cast<KeyEvent&>(e));
    case EventType::KeyRelease:
        return keyReleaseEvent(static_cast<KeyEvent&>(e));
    case EventType::CharInput:
        return charInputEvent(static_cast<KeyEvent&>(e));
    case EventType::Drop: {
        // 四个阶段共用一个事件类型，在这里按 phase 分流到各自的虚函数。
        // 不这么做的话，平台层就得为了拖放再造三个事件类型，业务侧也要多写三套解析。
        DropEvent& drop = static_cast<DropEvent&>(e);
        switch (drop.phase()) {
        case DropPhase::Enter: return dragEnterEvent(drop);
        case DropPhase::Over: return dragOverEvent(drop);
        case DropPhase::Leave:
            dragLeaveEvent(drop);
            return false;
        case DropPhase::Drop: return dropEvent(drop);
        }
        return false;
    }
    case EventType::Resize: {
        const auto& r = static_cast<ResizeEvent&>(e);
        resizeEvent(r.oldSize());
        return false;
    }
    case EventType::FocusIn:
        focusInEvent();
        return false;
    case EventType::FocusOut:
        focusOutEvent();
        return false;
    case EventType::ScreenChange:
        screenChangeEvent(static_cast<ScreenChangeEvent&>(e));
        return true;
    case EventType::DpiChange:
        dpiChangeEvent(static_cast<DpiChangeEvent&>(e));
        return true;
    case EventType::Show:
    case EventType::Hide:
    case EventType::Close:
    case EventType::None:
    case EventType::User:
        break;
    }
    return false;
}

void Widget::installEventFilter(EventFilter* f) {
    if (!f) return;
    for (EventFilter* it : filters_) {
        if (it == f) return;   // 重复装同一枚：Qt 允许，但真没必要，这里直接忽略
    }
    filters_.push_back(f);
}

void Widget::removeEventFilter(EventFilter* f) {
    for (auto it = filters_.begin(); it != filters_.end(); ++it) {
        if (*it == f) {
            filters_.erase(it);
            return;
        }
    }
}

void Widget::beginAnimating() {
    if (animCount_++ == 0) {
        // 动画期间内容每帧都变，图层缓存只会白付一次 blit 带宽（v0.8 基准量化过）
        update();
    }
}

void Widget::endAnimating() {
    if (animCount_ <= 0) return;
    if (--animCount_ == 0) update();
}

void Widget::paintTreeCulled(Canvas& c, const Rect& cull) {
    if (!visible_) return;
    if (!cull.isEmpty() && rect().intersected(cull).isEmpty()) return;  // 整棵子树不可见

    if (layoutDirty_) {
        layoutDirty_ = false;
        if (layout_) layout_->apply(rect());
    }

    // 组透明 / 圆角裁剪：两者都是"作用在整棵子树上的视觉效果"，所以在真正干活之前
    // 统一包一层，内部的两条绘制路径（图层 / 普通）不用各写一遍。
    const bool wrapOpacity = opacity_ < 0.999f;
    const bool wrapClip = clipRadius_ > 0;
    if (wrapClip) c.clipRoundRect(rect(), clipRadius_);
    if (wrapOpacity) c.beginOpacity(opacity_);

    // 派生表面透明度：在整棵子树绘制期间把画布的表面填充 alpha 切到窗口 Acrylic 着色强度；
    // 离开作用域（含图层提前 return）必须恢复，不能漏给兄弟控件。
    // 判定顺序：
    //   · 透明窗体（原生 Acrylic 生效）整窗自动派生，不需要每个控件单独声明；
    //   · 控件自己 setDerivedSurfaceOpacity(true) 也照样生效（普通窗体上由宿主给半透明底色）；
    //   · 窗口总开关关掉时一律不派生，整窗按实色绘制；
    //   · 非 Acrylic 窗口没有材质强度可用，k=1，派生等于无操作。
    const float prevSurfaceOpacity = c.surfaceFillOpacity();
    {
        const Window* host = window();
        float k = 1.f;
        bool derive = derivedSurfaceOpacity_;
        for (int depth = 0; host && depth < 8; ++depth) {
            // 总开关关掉：整窗一律实色，连控件自己的声明也不生效。
            if (!host->surfaceDerivationEnabled()) break;
            // 普通窗体显式给过强度：按它派生（没有 Acrylic 也能出半透明表面）。
            if (host->surfaceDeriveOpacity() >= 0.f) {
                derive = true;
                k = std::clamp(host->surfaceDeriveOpacity(), 0.f, 1.f);
                break;
            }
            if (host->acrylicBackdropActive()) {
                derive = true;
                k = std::clamp(host->acrylicBackdropOpacity(), 0.f, 1.f);
                break;
            }
            Window* owner = host->isPopup() ? host->popupOwner() : nullptr;
            if (!owner || owner == host) break;
            host = owner;
        }
        if (!derive) k = 1.f;
        if (k < 0.999f) c.setSurfaceFillOpacity(k);
    }
    struct SurfaceOpacityGuard {
        Canvas& canvas;
        float prev;
        ~SurfaceOpacityGuard() { canvas.setSurfaceFillOpacity(prev); }
    } surfaceGuard{c, prevSurfaceOpacity};

    // 图层缓存：只有"整块都可见"才值得缓存——被裁掉一半时缓存的内容永远不完整，
    // 每次滚动都得重建，反而更慢。半露的控件老老实实走普通路径。
    // 另外：带组透明的控件不进图层——离屏结果本身就带 alpha，缓存后每帧再乘一次会双重衰减。
    if (layered_ && !wrapOpacity && !isAnimating() && (cull.isEmpty() || cull.contains(rect()))) {
        if (layerId_ == 0) layerId_ = nextLayerId();
        const int layerPad = paintOverflowExtent();
        const Rect layerRect = layerPad > 0 ? rect().adjusted(-layerPad, -layerPad, -layerPad, -layerPad) : rect();
        if (c.beginLayer(layerId_, layerRect)) {
            paint(c);
            const Point off = childOffset();
            const bool clipKids = !childrenClip_.isEmpty();
            for (Widget* child : children_) {
                if (!child->visible_) continue;
                const int extend = child->paintOverflowExtent();
                const Rect childGeo = child->geo_.translated(off);
                const Rect childPaintGeo = extend > 0
                    ? childGeo.adjusted(-extend, -extend, -extend, -extend) : childGeo;
                if (clipKids && childPaintGeo.intersected(childrenClip_).isEmpty()) continue;
                c.save();
                if (clipKids) c.clipRect(childrenClip_);
                c.translate(child->geo_.x + off.x, child->geo_.y + off.y);
                c.clipRect(extend > 0 ? child->rect().adjusted(-extend, -extend, -extend, -extend) : child->rect());
                child->paintTreeCulled(c, Rect());  // 层内不裁：整层本来就全在视口里
                paintWidgetGlow(c, child);
                c.restore();
            }
            // 装饰层在子控件之上，且必须画进图层里（否则图层重建时装饰会消失）
            if (decor_) {
                VisualState st;
                st.enabled = isEnabled();
                st.focused = hasFocus();
                decor_.call(c, rect(), st);
            }
            c.endLayer();
            if (wrapOpacity) c.endOpacity();
            return;
        }
        // 画布不支持图层（比如将来某个后端）：落回下面的普通路径
    }

    paint(c);

    const Point off = childOffset();
    const bool clipKids = !childrenClip_.isEmpty();
    for (Widget* child : children_) {
        if (!child->visible_) continue;
        if (clipKids && child->geo_.translated(off).intersected(childrenClip_).isEmpty()) continue;
        // 视口外：连指令都不录，这是滚动视图最省的一刀。
        // 子控件若声明了外扩绘制（阴影/焦点光晕），判断也要按外扩后的矩形来。
        const int childExtent = child->paintOverflowExtent();
        const Rect childPaintGeo = childExtent > 0
                                       ? child->geo_.translated(off).adjusted(-childExtent, -childExtent,
                                                                              -childExtent, -childExtent)
                                       : child->geo_.translated(off);
        if (!cull.isEmpty() && childPaintGeo.intersected(cull).isEmpty()) continue;
        // cull 是"本控件坐标系"里的可见区，下传前必须换算到子控件坐标系，
        // 否则子控件会拿自己的本地 rect 跟父坐标系的 cull 比（滚动过一屏后全判不可见）
        Rect childCull;
        if (!cull.isEmpty()) {
            childCull = cull.translated(-(child->geo_.x + off.x), -(child->geo_.y + off.y));
        }
        c.save();
        if (clipKids) c.clipRect(childrenClip_);
        c.translate(child->geo_.x + off.x, child->geo_.y + off.y);
        // 声明了外扩绘制量（shadowExtent / hover 光晕）的子控件：
        // 裁剪框跟着外扩，否则光晕/投影会被切在控件矩形边上。
        const int extend = child->paintOverflowExtent();
        c.clipRect(extend > 0 ? child->rect().adjusted(-extend, -extend, -extend, -extend) : child->rect());
        child->paintTreeCulled(c, childCull);
        paintWidgetGlow(c, child);
        c.restore();
    }

    if (decor_) {
        VisualState st;
        st.enabled = isEnabled();
        st.focused = hasFocus();
        decor_.call(c, rect(), st);
    }

    if (wrapOpacity) c.endOpacity();
}

// -------------------------------------------------------------------- 布局

void Widget::setLayout(std::unique_ptr<Layout> layout) {
    layout_ = std::move(layout);
    if (layout_) layout_->setOwner(this);
    layoutDirty_ = true;
    if (layout_) layout_->apply(rect());
    update();
}

void Widget::relayout() {
    layoutDirty_ = false;
    if (layout_) layout_->apply(rect());
    update();
}

float Widget::scaleFactor() const {
    if (const Window* w = window()) return w->scaleFactor();
    return static_cast<float>(Application::instance().scaleFactor());
}

int Widget::dp(int v) const {
    const float f = static_cast<float>(v) * scaleFactor();
    return static_cast<int>(f < 0 ? f - 0.5f : f + 0.5f);
}

} // namespace nui

#include "nakedui/widgets/scrollview.h"

#include "nakedui/anim/anim.h"
#include "nakedui/anim/easing.h"
#include "nakedui/core/application.h"
#include "nakedui/core/layout.h"
#include "nakedui/core/window.h"

#include <algorithm>
#include <cmath>

namespace nui {

namespace {
int dpOf(const Widget& w, int v) {
    const float s = w.scaleFactor();
    const int r = static_cast<int>(std::lround(static_cast<float>(v) * s));
    return r < 1 ? 1 : r;
}
int clampI(int v, int lo, int hi) {
    if (hi < lo) return lo;
    return v < lo ? lo : (v > hi ? hi : v);
}
} // namespace

ScrollView::ScrollView(Widget* parent) : Widget(parent) {
    setCursor(CursorShape::Arrow);
    setMinimumSize(Size(dpOf(*this, 80), dpOf(*this, 60)));
    v_.setHost(this);
    h_.setHost(this);
    v_.setThickness(barIdleLogical_, barShownLogical_);
    h_.setThickness(barIdleLogical_, barShownLogical_);
    v_.setHitThickness(barHitLogical_);
    h_.setHitThickness(barHitLogical_);
    // 默认浮层模式：滚动条不占视口，内部条子必须同步为 overlay 状态。
    v_.setOverlay(placement_ == BarPlacement::Overlay);
    h_.setOverlay(placement_ == BarPlacement::Overlay);
    // 条子自己算出"该滚到哪"，容器只负责把它变成滚动偏移（夹范围、通知派生类）。
    // 值没变就不往下走：setScrollOffsetInternal 会把当前值回写进条子，条子再发一次
    // valueChanged 就会把"惯性滑行"当成用户拖条而当场停掉（滑一帧就停的死循环）。
    v_.valueChanged.connect([this](int value) {
        if (value == scrollY_) return;
        setScrollOffset(scrollX_, value);
    });
    h_.valueChanged.connect([this](int value) {
        if (value == scrollX_) return;
        setScrollOffset(value, scrollY_);
    });
}

int ScrollView::barMargin() const { return dpOf(*this, 3); }

int ScrollView::barIdleThickness() const { return v_.idleThickness(); }
int ScrollView::barThickness() const { return v_.thickness(); }
int ScrollView::barReserveThickness() const { return v_.reserveThickness(); }
float ScrollView::barReveal() const { return std::max(v_.reveal(), h_.reveal()); }

void ScrollView::setBarThickness(int idleLogicalPx, int shownLogicalPx) {
    const int idle = std::max(2, idleLogicalPx);
    const int shown = std::max(idle, shownLogicalPx);
    if (idle == barIdleLogical_ && shown == barShownLogical_) return;
    barIdleLogical_ = idle;
    barShownLogical_ = shown;
    v_.setThickness(idle, shown);
    h_.setThickness(idle, shown);
    onViewportResized();
    update();
}

void ScrollView::setBarHitThickness(int logicalPx) {
    const int v = std::max(1, logicalPx);
    if (v == barHitLogical_) return;
    barHitLogical_ = v;
    v_.setHitThickness(v);
    h_.setHitThickness(v);
    layoutBars();
    update();
}

bool ScrollView::barNeeded(bool vertical) const {
    const BarPolicy p = vertical ? policyV_ : policyH_;
    if (p == BarPolicy::AlwaysOff) return false;
    if (p == BarPolicy::AlwaysOn) return true;
    // 用"没扣条"的整幅判：内容比这个控件本身还大，就必须有条
    const Size cs = contentSize();
    const int top = contentTopInset();
    const int bodyHeight = height() - top;
    if (top > 0 && placement_ == BarPlacement::Reserved) {
        // 固定表头压缩了内容区。预留竖条后才溢出的列也要能横向滚到。
        const int reserve = barReserveThickness() + barMargin();
        bool v = policyV_ == BarPolicy::AlwaysOn || (policyV_ == BarPolicy::AsNeeded && cs.h > bodyHeight);
        const bool h = policyH_ == BarPolicy::AlwaysOn ||
                       (policyH_ == BarPolicy::AsNeeded && cs.w > width() - (v ? reserve : 0));
        v = v || (policyV_ == BarPolicy::AsNeeded && cs.h > bodyHeight - (h ? reserve : 0));
        return vertical ? v : h;
    }
    const int extent = vertical ? bodyHeight : width();
    const int content = vertical ? cs.h : cs.w;
    return content > extent;
}

Rect ScrollView::viewport() const {
    int w = width();
    const int top = contentTopInset();
    int h = height() - top;
    //   Reserved：把条子那条边让出去，条子永远在控件内、压在内容外，窗口再小也挤不掉它
    //   Overlay ：不预留，条子浮在最外一圈内容上
    // 判"要不要让"要问 contentSize()，而 TableView/ScrollArea 的 contentSize() 又会问视口宽度：
    // 这里用 vpDepth_ 挡一层，重入时按"没有条"作答，一次收敛，不会无限递归。
    if (placement_ == BarPlacement::Reserved && vpDepth_ == 0) {
        ++vpDepth_;
        const bool nv = barNeeded(true);
        const bool nh = barNeeded(false);
        --vpDepth_;
        if (nv) w -= barReserveThickness() + barMargin();
        if (nh) h -= barReserveThickness() + barMargin();
    }
    return Rect(0, top, std::max(1, w), std::max(1, h));
}

bool ScrollView::barZoneContains(const Point& localPos) const {
    ScrollView* self = const_cast<ScrollView*>(this);
    self->layoutBars();  // 命中不能靠上一帧的几何
    return hitBarZone(localPos);
}

int ScrollView::maximumScrollY() const { return std::max(0, contentSize().h - viewport().h); }

int ScrollView::maximumScrollX() const { return std::max(0, contentSize().w - viewport().w); }

void ScrollView::setVerticalScrollBarPolicy(BarPolicy p) {
    if (policyV_ == p) return;
    policyV_ = p;
    v_.setPolicy(p);
    onViewportResized();
    setScrollOffset(scrollX_, scrollY_);
    update();
}

void ScrollView::setHorizontalScrollBarPolicy(BarPolicy p) {
    if (policyH_ == p) return;
    policyH_ = p;
    h_.setPolicy(p);
    onViewportResized();
    setScrollOffset(scrollX_, scrollY_);
    update();
}

void ScrollView::setScrollBarPolicy(BarPolicy p) {
    setVerticalScrollBarPolicy(p);
    setHorizontalScrollBarPolicy(p);
}

void ScrollView::setVerticalScrollBar(bool on) {
    setVerticalScrollBarPolicy(on ? BarPolicy::AlwaysOn : BarPolicy::AlwaysOff);
}

void ScrollView::setHorizontalScrollBar(bool on) {
    setHorizontalScrollBarPolicy(on ? BarPolicy::AlwaysOn : BarPolicy::AlwaysOff);
}

void ScrollView::setBarPlacement(BarPlacement p) {
    if (placement_ == p) return;
    placement_ = p;
    const bool overlay = p == BarPlacement::Overlay;
    v_.setOverlay(overlay);   // 两种摆放的静止态都是"细/隐藏"，显形由悬停驱动
    h_.setOverlay(overlay);
    barHover_ = false;
    onViewportResized();
    setScrollOffset(scrollX_, scrollY_);
    update();
}

void ScrollView::setScrollBarOverlay(bool on) {
    setBarPlacement(on ? BarPlacement::Overlay : BarPlacement::Reserved);
}

void ScrollView::setScrollOffset(int x, int y) {
    // 任何"明确要去哪"的入口（拖条、ensureVisible、键盘、代码）都先停滑：
    // 手指已经把滑块按住了，底下的滑行还在动，就是两份输入抢同一个偏移。
    stopGlide();
    setScrollOffsetInternal(x, y);
}

void ScrollView::setScrollOffsetInternal(int x, int y) {
    const Size extent = contentSize();
    const Rect vp = viewport();
    const int nx = clampI(x, 0, std::max(0, extent.w - vp.w));
    const int ny = clampI(y, 0, std::max(0, extent.h - vp.h));
    if (nx == scrollX_ && ny == scrollY_) return;
    scrollX_ = nx;
    scrollY_ = ny;
    // 重新排版到下次绘制之间，条子可能还记着上一帧的范围。
    // 先更新范围，避免 setValue 按旧上限夹值后通过 valueChanged 把视口拉回去。
    v_.setRange(extent.h, vp.h);
    h_.setRange(extent.w, vp.w);
    v_.setValue(scrollY_);
    h_.setValue(scrollX_);
    onScrollChanged();  // 虚拟列表在这里重绑可见行（必须在绘制前完成）
    update();
    // 光标没动，但内容挪了：hover / 气泡必须按新位置重算。
    // 强制版：被重绑的行换了数据，同一个控件也要重新 enter 一次，否则高亮会粘住。
    if (Window* w = window()) {
        w->refreshHover(true);
        // 顶层弹出面板独立于主窗，滚动只改画布平移、不移动弹窗窗口：
        // 让所有跟随锚点控件的弹窗按新的锚点屏幕位置重新贴合。
        // 先刷新当前窗口内的 overlay 浮层；若当前身处顶层弹窗内，再刷新主窗顶层弹窗家族。
        w->refreshTrackedPopups();
        if (Window* root = w->popupFamilyRoot(); root && root != w) root->refreshTrackedPopups();
    }
    scrolled.emit(scrollX_, scrollY_);
}

void ScrollView::scrollBy(int dx, int dy) { setScrollOffset(scrollX_ + dx, scrollY_ + dy); }

// ------------------------------------------------------------------ 滚动惯性

namespace {
// 滑行时长：160ms 是"跟手但不飘"的区间。真机上一格滚轮 60dp，160ms 走完
// 观感接近 Windows 11 的列表；再长就开始拖泥带水。
constexpr int kGlideMs = 160;
} // namespace

void ScrollView::stopGlide() {
    if (!gliding_) return;
    gliding_ = false;
    anim::stopTransition(this, &glide01_);
}

void ScrollView::startGlide(int targetX, int targetY) {
    glideToX_ = targetX;
    glideToY_ = targetY;
    if (glideToX_ == scrollX_ && glideToY_ == scrollY_) {
        stopGlide();
        return;
    }
    glideFromX_ = scrollX_;
    glideFromY_ = scrollY_;
    gliding_ = true;
    glide01_ = 0.f;
    anim::stopTransition(this, &glide01_);
    // 进度线性推进，缓动在 stepGlide 里取：这样"打断后重新起一段"不会出现
    // ease 套 ease 的起步迟滞（第二段一开始就得有速度感）。
    anim::tween(&glide01_, 0.f, 1.f, kGlideMs)
        ->attach(this)
        ->onFinished([this] {
            if (!gliding_) return;
            gliding_ = false;
            setScrollOffsetInternal(glideToX_, glideToY_);   // 收尾精确落点
        })
        ->start();
}

void ScrollView::stepGlide() {
    if (!gliding_) return;
    const float t = std::clamp(glide01_, 0.f, 1.f);
    const float e = ease::outCubic()(t);
    // gliding_ 的收尾交给 tween 的 onFinished：那里会精确落到目标值，
    // 不靠"进度到 1 时的浮点结果"，否则最后一像素可能差一格。
    setScrollOffsetInternal(anim::lerp(glideFromX_, glideToX_, e), anim::lerp(glideFromY_, glideToY_, e));
}


void ScrollView::ensureVisible(const Rect& contentRect) {
    if (contentRect.isEmpty()) return;
    const Rect vp = viewport();
    // 目标比视口还大：对齐上边，别为了"露出底边"把上边推出去
    const int visibleH = std::min(contentRect.h, vp.h);
    int y = scrollY_;
    if (contentRect.y < y + dpOf(*this, 4)) {
        y = contentRect.y - dpOf(*this, 4);
    } else if (contentRect.y + visibleH > y + vp.h - dpOf(*this, 4)) {
        y = contentRect.y + visibleH - vp.h + dpOf(*this, 4);
    }
    const int visibleW = std::min(contentRect.w, vp.w);
    int x = scrollX_;
    if (contentRect.x < x) {
        x = contentRect.x;
    } else if (contentRect.x + visibleW > x + vp.w) {
        x = contentRect.x + visibleW - vp.w;
    }
    setScrollOffset(x, y);
}

// ------------------------------------------------------------------ 绘制

void ScrollView::layoutBars() {
    const Size cs = contentSize();
    const Rect vp = viewport();
    const int res = barReserveThickness();  // 预留格子（Reserved 占用、Overlay 也用它算轨道宽）
    const int bw = barThickness();          // 实际画出来的粗细：静止细、悬停加宽
    const int m = barMargin();
    // 判定带：至少 barHitWidth()（整条边缘的通吃带），至少把画出来的条包住，
    // 再往外留一点，让光标稍微过冲也能压住
    const int zoneW = std::max({v_.hitThickness(), bw + dpOf(*this, 6), dpOf(*this, 12)});

    // 竖条：是否出现完全由策略 + 内容高度决定，不看内容宽度 —— 内容再宽也挤不掉它
    v_.setVisible(barNeeded(true));
    v_.setRange(cs.h, vp.h);
    // 表头等固定区不归滚动条占：从它下边框开始排
    const int barTop = vp.y + scrollBarTopInset();
    v_.layout(Rect(width() - res - m, barTop + m, res, std::max(1, height() - barTop - m * 2)),
              Rect(width() - zoneW, barTop, zoneW, std::max(1, height() - barTop)));

    // 横条右端要让开竖条：预留模式空出 res + margin，浮层只空出 bw
    const int vReserve = v_.visible ? res + (placement_ == BarPlacement::Reserved ? m : dpOf(*this, 2)) : 0;
    h_.setVisible(barNeeded(false));
    h_.setRange(cs.w, vp.w);
    h_.layout(Rect(m, height() - res - m, std::max(1, width() - m * 2 - vReserve), res),
              Rect(0, height() - zoneW, width(), zoneW));

    v_.setValue(scrollY_);
    h_.setValue(scrollX_);
}

bool ScrollView::hitBarZone(const Point& p) const {
    if (v_.hitZone(p)) return true;
    if (h_.hitZone(p)) return true;
    return false;
}

// 显形由"光标是否压在边缘带 / 是否正在拖条"驱动，两种摆放共用一个进度：
//   浮层   0 = 完全隐藏（静止一条都不画）、1 = 显形
//   预留   0 = 细（4dp）、1 = 悬停加宽（9dp）—— 轨道格子恒在，只是画得细
// 两条必须一起动（点竖条时横条也加宽，和旧行为一致），所以由容器统一推 hover。
void ScrollView::syncBarReveal() {
    const bool want = barHover_ || v_.dragging() || h_.dragging();
    v_.setHover(want);   // setHover 只在变化时推进动画；不可见时内部会收回静止态
    h_.setHover(want);
}

void ScrollView::setStyle(const ScrollViewStyle& s) {
    style_ = s;
    hasStyle_ = true;
    update();
}

void ScrollView::clearStyle() {
    hasStyle_ = false;
    update();
}

const ScrollViewStyle& ScrollView::style() const {
    if (hasStyle_) return style_;
    cached_ = resolveScrollView(theme());
    return cached_;
}

void ScrollView::setScrollBarStyle(const ScrollBarStyle& s) {
    v_.setStyle(s);
    h_.setStyle(s);
    update();
}

void ScrollView::clearScrollBarStyle() {
    v_.clearStyle();
    h_.clearStyle();
    update();
}

void ScrollView::paint(Canvas& c) {
    // 视口底色：内容通常自己铺满，这里只是兜底，避免滚动时露出窗口背景
    const ScrollViewStyle& s = style();
    if (s.shape) {
        VisualState vs;
        vs.enabled = isEnabled();
        s.shape.call(c, rect(), vs);
    } else if (s.background.a > 0) {
        // 只有视口兜底表面底色参与派生透明度。
        c.fillRect(rect(), c.deriveSurfaceFill(s.background));
    }
}

void ScrollView::paintChildrenInView(Canvas& c, const Rect& view, int* paintedCount) {
    int painted = 0;
    for (Widget* child : children_) {
        if (!child->isVisible()) continue;
        const Rect g = child->geometry();
        if (g.intersected(view).isEmpty()) continue;  // 视口外：一条指令都不录
        ++painted;
        // cull 是内容坐标系里的可见区，下传前换算到子控件坐标系
        const Rect childCull = view.translated(-g.x, -g.y);
        c.save();
        c.translate(g.x, g.y);
        c.clipRect(child->rect());
        child->paintTreeCulled(c, childCull);
        c.restore();
    }
    if (paintedCount) *paintedCount = painted;
}

void ScrollView::paintTree(Canvas& c) { paintTreeCulled(c, Rect()); }

void ScrollView::paintTreeCulled(Canvas& c, const Rect& cull) {
    if (!isVisible()) return;
    if (!cull.isEmpty() && rect().intersected(cull).isEmpty()) return;

    // 惯性滑行在"这一帧要画之前"落地：本帧的内容、滚动条、hover 都按新偏移走，
    // 不会出现"内容先动、条子下一帧才跟上"的错拍。
    stepGlide();

    if (layoutDirty_) {
        layoutDirty_ = false;
        if (layout_) layout_->apply(rect());
    }

    paint(c);

    Rect view = viewport();
    if (!cull.isEmpty()) view = view.intersected(cull);
    if (view.isEmpty()) return;

    c.save();
    c.clipRect(view);
    const Point offset = childOffset();
    c.translate(offset.x, offset.y);
    paintContent(c, view.translated(-offset.x, -offset.y));
    c.restore();

    layoutBars();
    syncBarReveal();   // 布局完才知道边缘带在哪，显形动画在这里推进
    v_.paint(c, theme());
    h_.paint(c, theme());

    // 皮肤装饰层：画在内容与两条滚动条之后（边缘遮罩/内阴影属于"压在内容上面"的图层）
    const ScrollViewStyle& s = style();
    if (s.decor) {
        VisualState vs;
        vs.enabled = isEnabled();
        s.decor.call(c, rect(), vs);
    }
}

// ------------------------------------------------------------------ 事件

bool ScrollView::wheelEvent(MouseEvent& e) {
    const int delta = e.wheelDelta();
    if (delta == 0) return false;
    const bool shiftX = (e.modifiers() & ShiftModifier) && maximumScrollX() > 0;
    const float stepPx = static_cast<float>(shiftX ? wheelStep() * 2 : wheelStep());
    wheelAccumPx_ -= static_cast<float>(delta) / 120.f * stepPx;
    int px = static_cast<int>(wheelAccumPx_);
    if (px != 0) {
        wheelAccumPx_ -= static_cast<float>(px);
        // 惯性打开：只改"目的地"，位置由滑行逐帧逼近；
        // 关闭（默认）：与历史行为逐字节一致，一拨就到。
        if (Application::instance().scrollInertia() && anim::allowsMotion(this)) {
            int tx = gliding_ ? glideToX_ : scrollX_;
            int ty = gliding_ ? glideToY_ : scrollY_;
            if (shiftX) tx = clampI(tx + px, 0, maximumScrollX());
            else ty = clampI(ty + px, 0, maximumScrollY());
            startGlide(tx, ty);
        } else if (shiftX) {
            scrollBy(px, 0);
        } else {
            scrollBy(0, px);
        }
    }
    e.accept();
    return true;
}

bool ScrollView::mousePressEvent(MouseEvent& e) {
    if (e.button() != MouseButton::Left) return false;
    const Point p = e.pos();
    layoutBars();   // 按当前粗细/策略把 track/thumb 摆好，事件命中不能靠上一帧的几何
    const bool used = v_.press(p) || h_.press(p);
    if (!used) return false;
    syncBarReveal();
    update();
    e.accept();
    return true;
}

bool ScrollView::mouseMoveEvent(MouseEvent& e) {
    const Point p = e.pos();
    if (!v_.dragging() && !h_.dragging()) {
        // 浮层条平时是隐藏的：光标进边缘带才显形。判定带比细滑块宽，
        // 4dp 的条子直接拿去命中基本点不中
        layoutBars();
        const bool over = hitBarZone(p);
        if (over != barHover_) {
            barHover_ = over;
            syncBarReveal();
        }
        return false;
    }
    v_.move(p);
    h_.move(p);
    e.accept();
    return true;
}

bool ScrollView::mouseReleaseEvent(MouseEvent& e) {
    if (!v_.dragging() && !h_.dragging()) return false;
    v_.release();
    h_.release();
    syncBarReveal();   // 松手后光标可能已经不在条带上 → 回到隐藏态
    update();
    e.accept();
    return true;
}

bool ScrollView::keyPressEvent(KeyEvent& e) {
    const int page = std::max(1, viewport().h - dpOf(*this, 40));
    switch (e.key()) {
    case Key_Up:
        scrollBy(0, -lineStep());
        break;
    case Key_Down:
        scrollBy(0, lineStep());
        break;
    case Key_PageUp:
        scrollBy(0, -page);
        break;
    case Key_PageDown:
        scrollBy(0, page);
        break;
    case Key_Home:
        setScrollOffset(scrollX_, 0);
        break;
    case Key_End:
        setScrollOffset(scrollX_, maximumScrollY());
        break;
    case Key_Left:
        if (maximumScrollX() > 0) {
            scrollBy(-lineStep() * 2, 0);
            break;
        }
        return false;
    case Key_Right:
        if (maximumScrollX() > 0) {
            scrollBy(lineStep() * 2, 0);
            break;
        }
        return false;
    default:
        return false;
    }
    e.accept();
    return true;
}

void ScrollView::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    onViewportResized();
    setScrollOffset(scrollX_, scrollY_);  // 变小后要夹回范围
    update();
}

void ScrollView::enterEvent() { update(); }

Widget* ScrollView::childAt(const Point& localPos) const {
    // 条子显形后，它的边缘带就是一个真实命中区（压在内容之上，和 Qt 里
    // 滚动条是独立子控件一样）：先给它，再给内容。静止隐藏时不抢，别让
    // 靠近边缘的格内容点不动。
    if (barZoneSteals(localPos)) return const_cast<ScrollView*>(this);
    if (!viewport().contains(localPos)) return nullptr;  // 滚动条 / 视口外：不给内容
    return hitTestContent(localPos - childOffset());
}

bool ScrollView::barZoneSteals(const Point& localPos) const {
    ScrollView* self = const_cast<ScrollView*>(this);
    self->layoutBars();  // 命中不能靠上一帧的几何
    // 浮层静止隐藏时不抢点击；但光标已经压在带上（barHover_）就算接管 ——
    // 不等 130ms 显形动画跑完，否则"移过去立刻按下"会被内容吃掉，非常难捕捉
    if (placement_ == BarPlacement::Overlay && barReveal() <= 0.35f && !barHover_) return false;
    return hitBarZone(localPos);
}

void ScrollView::observePointerMove(const Point& localPos) {
    // 不依赖鼠标事件派发：格内容（按钮、勾选、徽标）会先把移动事件吃掉，
    // 靠这条旁听通道才能保证"光标压到边缘带就显形"。
    layoutBars();
    const bool over = hitBarZone(localPos);
    if (over == barHover_) return;
    barHover_ = over;
    syncBarReveal();
    update();
}

void ScrollView::leaveEvent() {
    const bool was = barHover_;
    barHover_ = false;
    if (was) syncBarReveal();
    update();
}

} // namespace nui

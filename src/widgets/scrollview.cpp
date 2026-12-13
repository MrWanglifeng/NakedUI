#include "nakedui/widgets/scrollview.h"

#include "nakedui/anim.h"
#include "nakedui/easing.h"
#include "nakedui/layout.h"
#include "nakedui/window.h"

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
}

int ScrollView::barIdleWidth() const { return dpOf(*this, barIdleLogical_); }
int ScrollView::barWidth() const { return dpOf(*this, barShownLogical_); }
int ScrollView::barMargin() const { return dpOf(*this, 3); }
// 捕捉带：画得细（4\~9dp）但抓得住。条子本身再窄，命中也按这条带来算，
// 否则 4dp 的细条要精确压在它身上才能碰到，实际根本点不中。
int ScrollView::barHitWidth() const { return dpOf(*this, std::max(barHitLogical_, barShownLogical_)); }
int ScrollView::minThumbLength() const { return dpOf(*this, 26); }

int ScrollView::barThickness() const {
    // 两种摆放都"静止细、悬停/拖动加宽"：Reserved 只在绘制上插值，
    // 预留格子（barReserveThickness）恒为 shown，这样视口宽度不会随 hover 抖动。
    const float t = reveal_ < 0.f ? 0.f : (reveal_ > 1.f ? 1.f : reveal_);
    return std::max(1, anim::lerp(barIdleWidth(), barWidth(), t));
}

int ScrollView::barReserveThickness() const { return barWidth(); }

void ScrollView::setBarThickness(int idleLogicalPx, int shownLogicalPx) {
    const int idle = std::max(2, idleLogicalPx);
    const int shown = std::max(idle, shownLogicalPx);
    if (idle == barIdleLogical_ && shown == barShownLogical_) return;
    barIdleLogical_ = idle;
    barShownLogical_ = shown;
    onViewportResized();
    update();
}

void ScrollView::setBarHitThickness(int logicalPx) {
    const int v = std::max(1, logicalPx);
    if (v == barHitLogical_) return;
    barHitLogical_ = v;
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

int ScrollView::maximumScrollY() const { return std::max(0, contentSize().h - viewport().h); }

int ScrollView::maximumScrollX() const { return std::max(0, contentSize().w - viewport().w); }

void ScrollView::setVerticalScrollBarPolicy(BarPolicy p) {
    if (policyV_ == p) return;
    policyV_ = p;
    onViewportResized();
    setScrollOffset(scrollX_, scrollY_);
    update();
}

void ScrollView::setHorizontalScrollBarPolicy(BarPolicy p) {
    if (policyH_ == p) return;
    policyH_ = p;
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
    reveal_ = 0.f;   // 两种摆放的静止态都是"细/隐藏"，显形由悬停驱动
    revealWanted_ = false;
    onViewportResized();
    setScrollOffset(scrollX_, scrollY_);
    update();
}

void ScrollView::setScrollBarOverlay(bool on) {
    setBarPlacement(on ? BarPlacement::Overlay : BarPlacement::Reserved);
}

void ScrollView::setScrollOffset(int x, int y) {
    const int nx = clampI(x, 0, maximumScrollX());
    const int ny = clampI(y, 0, maximumScrollY());
    if (nx == scrollX_ && ny == scrollY_) return;
    scrollX_ = nx;
    scrollY_ = ny;
    onScrollChanged();  // 虚拟列表在这里重绑可见行（必须在绘制前完成）
    update();
    // 光标没动，但内容挪了：hover / 气泡必须按新位置重算。
    // 强制版：被重绑的行换了数据，同一个控件也要重新 enter 一次，否则高亮会粘住。
    if (Window* w = window()) w->refreshHover(true);
    scrolled.emit(scrollX_, scrollY_);
}

void ScrollView::scrollBy(int dx, int dy) { setScrollOffset(scrollX_ + dx, scrollY_ + dy); }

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
    const int zoneW = std::max({barHitWidth(), bw + dpOf(*this, 6), dpOf(*this, 12)});

    // 竖条：是否出现完全由策略 + 内容高度决定，不看内容宽度 —— 内容再宽也挤不掉它
    v_.visible = barNeeded(true);
    v_.scrollable = maximumScrollY() > 0;
    v_.track = Rect(width() - res - m, vp.y + m, res, std::max(1, height() - vp.y - m * 2));
    v_.thumb = Rect();
    v_.zone = Rect(width() - zoneW, vp.y, zoneW, height() - vp.y);
    if (v_.visible) {
        const int trackH = v_.track.h;
        int thumbH = static_cast<int>(static_cast<double>(trackH) * vp.h / std::max(1, cs.h));
        thumbH = std::min(trackH, std::max(minThumbLength(), thumbH));
        const int maxY = maximumScrollY();
        const int pos = maxY > 0 ? static_cast<int>(static_cast<double>(trackH - thumbH) * scrollY_ / maxY) : 0;
        // 细滑块在预留格子里居中：加宽时向两侧长，不带着内容一起挪
        const int px = v_.track.x + (res - bw) / 2;
        v_.thumb = Rect(px, v_.track.y + pos, bw, thumbH);
    }

    // 横条右端要让开竖条：预留模式空出 res + margin，浮层只空出 bw
    const int vReserve = v_.visible ? res + (placement_ == BarPlacement::Reserved ? m : dpOf(*this, 2)) : 0;
    h_.visible = barNeeded(false);
    h_.scrollable = maximumScrollX() > 0;
    h_.track = Rect(m, height() - res - m, std::max(1, width() - m * 2 - vReserve), res);
    h_.thumb = Rect();
    h_.zone = Rect(0, height() - zoneW, width(), zoneW);
    if (h_.visible) {
        const int trackW = h_.track.w;
        int thumbW = static_cast<int>(static_cast<double>(trackW) * vp.w / std::max(1, cs.w));
        thumbW = std::min(trackW, std::max(minThumbLength(), thumbW));
        const int maxX = maximumScrollX();
        const int pos = maxX > 0 ? static_cast<int>(static_cast<double>(trackW - thumbW) * scrollX_ / maxX) : 0;
        const int py = h_.track.y + (res - bw) / 2;
        h_.thumb = Rect(h_.track.x + pos, py, thumbW, bw);
    }
}

bool ScrollView::hitBarZone(const Point& p) const {
    if (v_.visible && v_.zone.contains(p)) return true;
    if (h_.visible && h_.zone.contains(p)) return true;
    return false;
}

// 显形由"光标是否压在边缘带 / 是否正在拖条"驱动，两种摆放共用一个 reveal_：
//   浮层   reveal 0 = 完全隐藏（静止一条都不画）、1 = 显形
//   预留   reveal 0 = 细（4dp）、1 = 悬停加宽（9dp）—— 轨道格子恒在，只是画得细
void ScrollView::syncBarReveal() {
    const bool want = barHover_ || draggingV_ || draggingH_;
    if (placement_ != BarPlacement::Overlay && !(v_.visible || h_.visible)) {
        // 没条子可显形：直接收回到静止态，别留着动画在跑
        if (reveal_ != 0.f) {
            anim::cancelFor(this);
            reveal_ = 0.f;
        }
        revealWanted_ = false;
        return;
    }
    if (want == revealWanted_) return;
    revealWanted_ = want;
    anim::tween(&reveal_, reveal_, want ? 1.f : 0.f, 130, ease::outCubic())->attach(this)->start();
}

namespace {
void paintBar(Canvas& c, const Rect& track, const Rect& thumb, bool active, bool overlay, float reveal,
              const Theme& t) {
    if (thumb.isEmpty()) return;
    const float k = reveal < 0.f ? 0.f : (reveal > 1.f ? 1.f : reveal);
    // 浮层静止态：一点不画（"平时可以隐藏"），只有显形进度起来了才出现
    if (overlay && k <= 0.02f) return;
    const int radius = std::max(1, std::min(thumb.w, thumb.h) / 2);
    // 轨道：两种摆放都随显形淡入（预留模式静止时那条格子就是纯背景，看不见，也不显得空）
    const int trackA = static_cast<int>((active ? 150 : 90) * k);
    // 滑块：浮层完全按显形淡入；预留模式平时也看得见（只是细），悬停再抬亮度
    int thumbA = overlay ? static_cast<int>((active ? 215 : 150) * k)
                         : static_cast<int>(120 + (active ? 95 : 35) * k);
    if (thumbA > 255) thumbA = 255;
    if (trackA > 0) c.fillRoundRect(track, radius, t.track.withAlpha(trackA));
    c.fillRoundRect(thumb, radius, t.textSecondary.withAlpha(thumbA));
}
} // namespace

void ScrollView::paint(Canvas& c) {
    // 视口底色：内容通常自己铺满，这里只是兜底，避免滚动时露出窗口背景
    c.fillRect(rect(), theme().surface);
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
    const bool active = barHover_ || draggingV_ || draggingH_;
    if (v_.visible) paintBar(c, v_.track, v_.thumb, active, scrollBarOverlay(), reveal_, theme());
    if (h_.visible) paintBar(c, h_.track, h_.thumb, active, scrollBarOverlay(), reveal_, theme());
}

// ------------------------------------------------------------------ 事件

bool ScrollView::wheelEvent(MouseEvent& e) {
    const int notches = e.wheelDelta() / 120;
    if (notches == 0) return false;
    if ((e.modifiers() & ShiftModifier) && maximumScrollX() > 0) {
        scrollBy(-notches * wheelStep() * 2, 0);
    } else {
        scrollBy(0, -notches * wheelStep());
    }
    e.accept();
    return true;
}

bool ScrollView::mousePressEvent(MouseEvent& e) {
    if (e.button() != MouseButton::Left) return false;
    const Point p = e.pos();
    layoutBars();   // 按当前粗细/策略把 track/thumb 摆好，事件命中不能靠上一帧的几何

    // 浮层条还在隐藏态（光标刚压上来、动画没起来）时不吃点击；
    // 但光标已经停在边缘带上（barHover_）就照吃 —— 捕捉靠的是这条带，不是动画
    const bool live = placement_ != BarPlacement::Overlay || reveal_ > 0.35f || barHover_;
    if (!live) return false;

    // 滑块的抓取区按整条判定带算，只保留上下（左右）的 thumb 范围：
    // 4dp 的细条本身只有几个像素宽，硬拿 thumb 矩形去命中基本抓不住
    const int slack = dpOf(*this, 2);
    const bool onThumbV = v_.visible && v_.thumb.h > 0 &&
                          p.y >= v_.thumb.y - slack && p.y <= v_.thumb.y + v_.thumb.h + slack;
    const bool onThumbH = h_.visible && h_.thumb.w > 0 &&
                          p.x >= h_.thumb.x - slack && p.x <= h_.thumb.x + h_.thumb.w + slack;

    if (onThumbV && v_.zone.contains(p)) {
        draggingV_ = true;
        dragGrab_ = p.y - v_.thumb.y;
        syncBarReveal();
        update();
        e.accept();
        return true;
    }
    if (v_.visible && v_.zone.contains(p)) {
        const int page = std::max(1, viewport().h - dpOf(*this, 40));
        scrollBy(0, p.y < v_.thumb.y ? -page : page);
        e.accept();
        return true;
    }
    if (onThumbH && h_.zone.contains(p)) {
        draggingH_ = true;
        dragGrab_ = p.x - h_.thumb.x;
        syncBarReveal();
        update();
        e.accept();
        return true;
    }
    if (h_.visible && h_.zone.contains(p)) {
        const int page = std::max(1, viewport().w - dpOf(*this, 40));
        scrollBy(p.x < h_.thumb.x ? -page : page, 0);
        e.accept();
        return true;
    }
    return false;
}

bool ScrollView::mouseMoveEvent(MouseEvent& e) {
    const Point p = e.pos();
    if (!draggingV_ && !draggingH_) {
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

    if (draggingV_ && v_.visible) {
        const int trackH = v_.track.h;
        const int span = std::max(1, trackH - v_.thumb.h);
        const int rel = clampI(p.y - dragGrab_ - v_.track.y, 0, span);
        const int maxY = maximumScrollY();
        setScrollOffset(scrollX_, static_cast<int>(static_cast<double>(rel) * maxY / span));
    }
    if (draggingH_ && h_.visible) {
        const int trackW = h_.track.w;
        const int span = std::max(1, trackW - h_.thumb.w);
        const int rel = clampI(p.x - dragGrab_ - h_.track.x, 0, span);
        const int maxX = maximumScrollX();
        setScrollOffset(static_cast<int>(static_cast<double>(rel) * maxX / span), scrollY_);
    }
    e.accept();
    return true;
}

bool ScrollView::mouseReleaseEvent(MouseEvent& e) {
    if (!draggingV_ && !draggingH_) return false;
    draggingV_ = false;
    draggingH_ = false;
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

void ScrollView::enterEvent() {
    hovered_ = true;
    update();
}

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
    if (placement_ == BarPlacement::Overlay && reveal_ <= 0.35f && !barHover_) return false;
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
    hovered_ = false;
    const bool was = barHover_;
    barHover_ = false;
    if (was) syncBarReveal();
    update();
}

} // namespace nui

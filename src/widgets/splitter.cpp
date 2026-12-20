#include "nakedui/widgets/splitter.h"

#include "nakedui/core/window.h"
#include "nakedui/core/visual.h"
#include "motion_util.h"

#include <algorithm>
#include <numeric>

namespace nui {

Splitter::Splitter(Orientation o, Widget* parent) : Widget(parent), orientation_(o) {}

void Splitter::setOrientation(Orientation o) {
    if (orientation_ == o) return;
    orientation_ = o;
    relayout(true);
    updateGeometry();
    update();
}

void Splitter::addWidget(Widget* w) {
    if (!w) return;
    if (w->parent() != this) w->setParent(this);
    panes_.push_back(w);
    sizes_.clear();  // 成员变了：按均分重来（Qt 也是新加的一格拿平均份额）
    relayout(false);
    update();
}

void Splitter::insertWidget(int index, Widget* w) {
    if (!w) return;
    if (w->parent() != this) w->setParent(this);
    index = std::clamp(index, 0, count());
    panes_.insert(panes_.begin() + index, w);
    // 成员变了：整张尺寸表按均分重来（调用方要精确比例就紧跟着 setSizes）
    sizes_.clear();
    weights_.clear();
    relayout(false);
    update();
}

void Splitter::removeWidget(Widget* w) {
    for (size_t i = 0; i < panes_.size(); ++i) {
        if (panes_[i] != w) continue;
        panes_.erase(panes_.begin() + static_cast<long>(i));
        if (w->parent() == this) w->setParent(nullptr);
        sizes_.clear();
        weights_.clear();
        relayout(false);
        update();
        return;
    }
}

int Splitter::indexOf(const Widget* w) const {
    for (size_t i = 0; i < panes_.size(); ++i) {
        if (panes_[i] == w) return static_cast<int>(i);
    }
    return -1;
}

Widget* Splitter::widgetAt(int index) const {
    if (index < 0 || index >= count()) return nullptr;
    return panes_[size_t(index)];
}

void Splitter::setHandleWidth(int logicalPx) {
    const int v = std::max(1, logicalPx);
    if (v == handleLogical_) return;
    handleLogical_ = v;
    relayout(false);
    updateGeometry();
    update();
}

int Splitter::axisLength() const {
    return orientation_ == Orientation::Horizontal ? width() : height();
}

int Splitter::paneMin(int index) const {
    if (collapsible_) return 0;
    Widget* w = panes_[size_t(index)];
    const Size m = w->minimumSize();
    return std::max(0, orientation_ == Orientation::Horizontal ? m.w : m.h);
}

std::vector<int> Splitter::sizes() const { return sizes_; }

void Splitter::setSizes(std::vector<int> s) {
    const int n = count();
    if (n == 0) return;
    s.resize(size_t(n), 0);
    const int total = std::accumulate(s.begin(), s.end(), 0);
    weights_.assign(size_t(n), 0.0);
    if (total > 0) {
        for (int i = 0; i < n; ++i) weights_[size_t(i)] = static_cast<double>(s[size_t(i)]) / total;
    }
    relayout(false);
    update();
}

void Splitter::normalize() {
    const int n = count();
    if (n == 0) {
        sizes_.clear();
        weights_.clear();
        return;
    }
    if (static_cast<int>(weights_.size()) != n) {
        // 成员变了：均分（Qt 里新加的一格也拿平均份额）
        weights_.assign(size_t(n), 1.0 / n);
        sizes_.assign(size_t(n), 0);
    }
}

void Splitter::relayout(bool rescale) {
    (void)rescale;
    const int n = count();
    if (n == 0) return;
    normalize();

    const int hw = dp(handleLogical_);
    const int avail = std::max(0, axisLength() - hw * (n - 1));

    // 尺寸按"份额"算，而不是拿上一次的像素反复乘比例：窗口来回缩放不会攒误差
    sizes_.assign(size_t(n), 0);
    double acc = 0.0;
    int placed = 0;
    for (int i = 0; i < n; ++i) {
        acc += weights_[size_t(i)];
        const int edge = (i == n - 1) ? avail : static_cast<int>(static_cast<double>(avail) * acc + 0.5);
        sizes_[size_t(i)] = std::max(0, edge - placed);
        placed = edge;
    }

    int pos = 0;
    for (int i = 0; i < n; ++i) {
        const int len = sizes_[size_t(i)];
        Widget* w = panes_[size_t(i)];
        if (orientation_ == Orientation::Horizontal) {
            w->setGeometry(Rect(pos, 0, len, height()));
        } else {
            w->setGeometry(Rect(0, pos, width(), len));
        }
        pos += len + hw;
    }
}

void Splitter::applySizes(const std::vector<int>& s) {
    const int n = count();
    const int total = std::accumulate(s.begin(), s.end(), 0);
    if (total > 0) {
        for (int i = 0; i < n; ++i) weights_[size_t(i)] = static_cast<double>(s[size_t(i)]) / total;
    }
    relayout(false);
}

Rect Splitter::handleRect(int index) const {
    if (index < 0 || index >= count() - 1) return Rect();
    if (!widgetAt(index)->isVisible() || !widgetAt(index + 1)->isVisible()) return Rect();
    const int hw = dp(handleLogical_);
    int pos = 0;
    for (int i = 0; i <= index; ++i) pos += sizes_[size_t(i)];
    pos += hw * index;
    if (orientation_ == Orientation::Horizontal) {
        return Rect(pos, 0, hw, height());
    }
    return Rect(0, pos, width(), hw);
}

int Splitter::handleAt(const Point& p) const {
    for (int i = 0; i < count() - 1; ++i) {
        Rect r = handleRect(i);
        if (r.isEmpty()) continue;
        if (orientation_ == Orientation::Horizontal) r = r.adjusted(-dp(1), 0, dp(1), 0);
        else r = r.adjusted(0, -dp(1), 0, dp(1));
        if (r.contains(p)) return i;
    }
    return -1;
}

Size Splitter::sizeHint() const {
    int w = 0;
    int h = 0;
    for (Widget* p : panes_) {
        const Size s = p->sizeHint();
        if (orientation_ == Orientation::Horizontal) {
            w += s.w;
            h = std::max(h, s.h);
        } else {
            h += s.h;
            w = std::max(w, s.w);
        }
    }
    const int hw = dp(handleLogical_) * std::max(0, count() - 1);
    if (orientation_ == Orientation::Horizontal) return Size(w + hw, h);
    return Size(w, h + hw);
}

Size Splitter::minimumSizeHint() const {
    int w = 0;
    int h = 0;
    for (int i = 0; i < count(); ++i) {
        const Size m = panes_[size_t(i)]->minimumSize();
        if (orientation_ == Orientation::Horizontal) {
            w += m.w;
            h = std::max(h, m.h);
        } else {
            h += m.h;
            w = std::max(w, m.w);
        }
    }
    const int hw = dp(handleLogical_) * std::max(0, count() - 1);
    if (orientation_ == Orientation::Horizontal) return Size(w + hw, h);
    return Size(w, h + hw);
}

void Splitter::setStyle(const SplitterStyle& s) {
    style_ = s;
    hasStyle_ = true;
    // 厚度在布局期就要用（relayout/sizeHint 都读 handleLogical_），所以设 style 时同步一次；
    // 之后宿主仍可调 setHandleWidth 覆盖。
    if (s.handleLogical > 0) handleLogical_ = s.handleLogical;
    updateGeometry();
    update();
}

void Splitter::clearStyle() {
    hasStyle_ = false;
    updateGeometry();
    update();
}

const SplitterStyle& Splitter::style() const {
    if (hasStyle_) return style_;
    cached_ = resolveSplitter(theme());
    // 宿主用老 API 调过的两个开关仍然要生效
    cached_.showGrip = cached_.showGrip && gripVisible_;
    if (!handleBg_) cached_.handleIdle = Color(0, 0, 0, 0);
    return cached_;
}

void Splitter::paint(Canvas& c) {
    const SplitterStyle& s = style();
    for (int i = 0; i < count() - 1; ++i) {
        const Rect r = handleRect(i);
        if (r.isEmpty()) continue;
        const bool hot = (i == hoverHandle_ || i == dragHandle_);
        if (s.shape) {
            VisualState vs;
            vs.enabled = isEnabled();
            vs.hovered = hot;
            vs.hover01 = hot ? hover01_ : 0.f;
            s.shape.call(c, r, vs);
        } else if (handleBg_) {
            const Color leftBg = i < count() ? panes_[size_t(i)]->backgroundColor() : Color();
            const Color rightBg = i + 1 < count() ? panes_[size_t(i + 1)]->backgroundColor() : Color();
            const bool hasPaneBg = leftBg.a > 0 || rightBg.a > 0;
            if (hasPaneBg) {
                // 两侧分别取自相邻面板底色：左右/上下分栏都在把手处按中线切开，
                // 面板颜色在视觉上直接接到把手边缘，不再出现一条异色灰条。
                // 面板报的是表面令牌（实色），要和面板自己 paint 时一样走派生，
                // 否则透明窗体下两侧面板是半透明、把手却是同令牌的实色，会露出一条实色竖条。
                const Color l = c.deriveSurfaceFill(leftBg.a > 0 ? leftBg : s.handleIdle);
                const Color rgt = c.deriveSurfaceFill(rightBg.a > 0 ? rightBg : s.handleIdle);
                if (orientation_ == Orientation::Horizontal) {
                    const int mid = r.x + r.w / 2;
                    if (mid > r.x) c.fillRect(Rect(r.x, r.y, mid - r.x, r.h), l);
                    if (r.right() > mid) c.fillRect(Rect(mid, r.y, r.right() - mid, r.h), rgt);
                } else {
                    const int mid = r.y + r.h / 2;
                    if (mid > r.y) c.fillRect(Rect(r.x, r.y, r.w, mid - r.y), l);
                    if (r.bottom() > mid) c.fillRect(Rect(r.x, mid, r.w, r.bottom() - mid), rgt);
                }
            } else {
                const Color bg = detail::mix01(s.handleIdle, s.handleHover, hot ? hover01_ : 0.f);
                if (bg.a > 0) c.fillRect(r, bg);
            }
        }
        if (s.showGrip) {
            // 抓握点：横分隔条排成一行点，竖分隔条排成一列点
            const int dot = dp(std::max(1, s.dotSize));
            const int gap = dp(std::max(1, s.dotGap));
            const int n = std::max(1, std::min(5, s.dotCount));
            const float ht = hot ? hover01_ : 0.f;
            const Color col = detail::mix01(s.gripIdle, s.gripHover, ht);
            // 中心用 2 倍坐标算：把手宽/高为奇数时真实中心落在半像素上，
            // 画出来的点、胶囊、拉线按把手同奇偶对齐宽度，才不会被整除截断整体偏半个像素。
            const int c2x = 2 * r.x + r.w;
            const int c2y = 2 * r.y + r.h;
            const int first = -((n - 1) / 2);
            auto sameParity = [](int v, int ref) { return ((v ^ ref) & 1) != 0 ? v + 1 : v; };
            const int dotX = sameParity(dot, r.w);
            const int dotY = sameParity(dot, r.h);
            // 抓握胶囊：三点包围盒按 pad 外扩，宽高与把手同奇偶，居中不偏
            const int dotsH = (n - 1) * gap + dotY;
            const int padX = std::max(0, dp(std::max(0, s.gripCapPadX)));
            const int padY = std::max(0, dp(std::max(0, s.gripCapPadY)));
            const int capWAligned = sameParity(std::max(dotX, dotX + padX * 2), r.w);
            const int capHAligned = std::min(r.h, sameParity(std::min(r.h, dotsH + padY * 2), r.h));
            const Rect cap((c2x - capWAligned) / 2, (c2y - capHAligned) / 2, capWAligned, capHAligned);
            const int capR = std::min(capWAligned, capHAligned) / 2;
            // 拉线贯穿把手整段，胶囊底色随后把中段盖住，线从胶囊两端接入
            if (s.gripRailLogical > 0) {
                const int rail = std::max(1, dp(std::max(1, s.gripRailLogical)));
                if (orientation_ == Orientation::Horizontal) {
                    const int railX = sameParity(rail, r.w);
                    c.fillRect(Rect((c2x - railX) / 2, r.y, railX, r.h), col);
                } else {
                    const int railY = sameParity(rail, r.h);
                    c.fillRect(Rect(r.x, (c2y - railY) / 2, r.w, railY), col);
                }
            }
            // 胶囊：只有显式配了胶囊色、或窗口开了透明（Acrylic）材质时才填底色；
            // 普通窗体默认保持透明，只露三颗抓握点。hover 时底色向主题强调色过渡。
            Color capFill = s.gripCapFill;
            Color capBorder = s.gripCapBorder;
            if (capFill.a == 0 && capBorder.a == 0) {
                const Window* win = window();
                if (win && win->acrylicBackdropActive()) {
                    const Color idle = c.deriveSurfaceFill(theme().surfaceAlt);
                    const Color accent = s.gripHover.withAlpha(std::max<int>(idle.a, 130));
                    capFill = detail::mix01(idle, accent, ht);
                }
            }
            if (capFill.a > 0 || capBorder.a > 0) {
                if (capBorder.a > 0) {
                    const Color border = detail::mix01(capBorder, s.gripHover, ht);
                    c.fillRoundRect(cap, capR, border);
                    const int t = std::max(1, dp(1));
                    const Rect inner = cap.adjusted(t, t, t, t);
                    if (inner.w > 0 && inner.h > 0) {
                        const Color innerFill = detail::mix01(capFill, s.gripHover.withAlpha(capFill.a), ht);
                        c.fillRoundRect(inner, std::max(0, capR - t), innerFill);
                    }
                } else {
                    c.fillRoundRect(cap, capR, capFill);
                }
            }
            for (int k = 0; k < n; ++k) {
                const int off = (first + k) * gap;
                if (orientation_ == Orientation::Horizontal) {
                    c.fillRoundRect(Rect((c2x - dotX) / 2, (c2y - dotY) / 2 + off, dotX, dotY),
                                    std::min(dotX, dotY), col);
                } else {
                    c.fillRoundRect(Rect((c2x - dotX) / 2 + off, (c2y - dotY) / 2, dotX, dotY),
                                    std::min(dotX, dotY), col);
                }
            }
        }
        if (s.decor) {
            VisualState vs;
            vs.enabled = isEnabled();
            vs.hovered = hot;
            vs.hover01 = hot ? hover01_ : 0.f;
            s.decor.call(c, r, vs);
        }
    }
}

bool Splitter::mousePressEvent(MouseEvent& e) {
    if (!isEnabled() || e.button() != MouseButton::Left) return false;
    const int h = handleAt(e.pos());
    if (h < 0) return false;
    e.accept();
    dragHandle_ = h;
    detail::fadeIn01(this, hover01_, style().hover);
    dragStart_ = orientation_ == Orientation::Horizontal ? e.pos().x : e.pos().y;
    dragBase_ = sizes_;
    update();
    return true;
}

bool Splitter::mouseMoveEvent(MouseEvent& e) {
    if (dragHandle_ < 0) {
        const int h = handleAt(e.pos());
        if (h != hoverHandle_) {
            hoverHandle_ = h;
            if (h >= 0) detail::fadeIn01(this, hover01_, style().hover);
            else detail::animate01(this, hover01_, false, style().hover);
            setCursor(h >= 0 ? (orientation_ == Orientation::Horizontal ? CursorShape::SizeWE
                                                                       : CursorShape::SizeNS)
                             : CursorShape::Arrow);
            update();
        }
        return false;
    }

    const int now = orientation_ == Orientation::Horizontal ? e.pos().x : e.pos().y;
    int want = (now - dragStart_) + dragBase_[size_t(dragHandle_)];
    const int total = dragBase_[size_t(dragHandle_)] + dragBase_[size_t(dragHandle_ + 1)];
    const int minA = paneMin(dragHandle_);
    const int minB = paneMin(dragHandle_ + 1);
    // 两个相邻格的"总长"不变：拉一格就是把长度从隔壁挪过来
    int lo = minA;
    int hi = total - minB;
    if (hi < lo) {  // 两格最小宽加起来已经超过总长：退化成均分，别产生负数
        lo = hi = total / 2;
    }
    want = std::clamp(want, lo, hi);

    std::vector<int> next = dragBase_;
    next[size_t(dragHandle_)] = want;
    next[size_t(dragHandle_ + 1)] = total - want;
    applySizes(next);
    update();
    e.accept();
    return true;
}

bool Splitter::mouseReleaseEvent(MouseEvent& e) {
    if (dragHandle_ < 0) return false;
    e.accept();
    const int idx = dragHandle_;
    dragHandle_ = -1;
    dragBase_.clear();
    // 拖动期间不更新 hoverHandle_；松手后按松手位置重新判定，
    // 否则松在把手外面时高亮会一直留在那根把手上。
    const int h = handleAt(e.pos());
    if (h != hoverHandle_) {
        hoverHandle_ = h;
        if (h >= 0) detail::fadeIn01(this, hover01_, style().hover);
        else detail::animate01(this, hover01_, false, style().hover);
        setCursor(h >= 0 ? (orientation_ == Orientation::Horizontal ? CursorShape::SizeWE
                                                                   : CursorShape::SizeNS)
                         : CursorShape::Arrow);
    }
    update();
    splitterMoved.emit(idx);
    return true;
}

void Splitter::leaveEvent() {
    // 拖动中不移入：抓着把手拖到面板上时高亮本来就该留着
    if (dragHandle_ >= 0 || hoverHandle_ < 0) return;
    hoverHandle_ = -1;
    detail::animate01(this, hover01_, false, style().hover);
    setCursor(CursorShape::Arrow);
    update();
}

void Splitter::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    relayout(true);
}

}  // namespace nui

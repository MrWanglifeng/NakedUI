#include "nakedui/widgets/splitter.h"

#include "nakedui/core/visual.h"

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

void Splitter::paint(Canvas& c) {
    const Theme& t = theme();
    for (int i = 0; i < count() - 1; ++i) {
        const Rect r = handleRect(i);
        if (r.isEmpty()) continue;
        const bool hot = (i == hoverHandle_ || i == dragHandle_);
        if (handleBg_) c.fillRect(r, hot ? t.controlHover : t.surfaceAlt);
        if (!gripVisible_) continue;
        // 三颗小点：横分隔条画成一行点，竖分隔条画成一列点
        const int dot = dp(3);
        const Color col = hot ? t.textSecondary : t.textDisabled;
        if (orientation_ == Orientation::Horizontal) {
            const int cx = r.x + r.w / 2;
            const int cy = r.y + r.h / 2;
            for (int k = -1; k <= 1; ++k) {
                c.fillRoundRect(Rect(cx - dot / 2, cy + k * dp(6) - dot / 2, dot, dot), dot, col);
            }
        } else {
            const int cx = r.x + r.w / 2;
            const int cy = r.y + r.h / 2;
            for (int k = -1; k <= 1; ++k) {
                c.fillRoundRect(Rect(cx + k * dp(6) - dot / 2, cy - dot / 2, dot, dot), dot, col);
            }
        }
    }
}

bool Splitter::mousePressEvent(MouseEvent& e) {
    if (!isEnabled() || e.button() != MouseButton::Left) return false;
    const int h = handleAt(e.pos());
    if (h < 0) return false;
    e.accept();
    dragHandle_ = h;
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
    update();
    splitterMoved.emit(idx);
    return true;
}

void Splitter::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    relayout(true);
}

}  // namespace nui

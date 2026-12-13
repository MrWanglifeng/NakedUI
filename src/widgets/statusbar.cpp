#include "nakedui/widgets/statusbar.h"

#include "nakedui/canvas.h"
#include "nakedui/font.h"

#include <algorithm>
#include <utility>

namespace nui {

StatusBar::StatusBar(Widget* parent) : Widget(parent) { setCursor(CursorShape::Arrow); }

void StatusBar::addWidget(Widget* w, int) {
    if (!w) return;
    if (w->parent() != this) w->setParent(this);
    left_.push_back(w);
    relayoutSlots();
}

void StatusBar::addPermanentWidget(Widget* w, int) {
    if (!w) return;
    if (w->parent() != this) w->setParent(this);
    right_.push_back(w);
    relayoutSlots();
}

void StatusBar::removeWidget(Widget* w) {
    if (!w) return;
    auto it = std::find(left_.begin(), left_.end(), w);
    if (it != left_.end()) {
        left_.erase(it);
        w->setVisible(false);
        relayoutSlots();
        return;
    }
    it = std::find(right_.begin(), right_.end(), w);
    if (it != right_.end()) {
        right_.erase(it);
        w->setVisible(false);
        relayoutSlots();
    }
}

void StatusBar::showMessage(std::string text) {
    if (message_ == text) return;
    message_ = std::move(text);
    for (Widget* w : left_) w->setVisible(message_.empty());
    relayoutSlots();
    update();
}

void StatusBar::clearMessage() { showMessage(std::string()); }

Widget* StatusBar::leftSlot(int index) const {
    if (index < 0 || index >= static_cast<int>(left_.size())) return nullptr;
    return left_[static_cast<size_t>(index)];
}

Widget* StatusBar::rightSlot(int index) const {
    if (index < 0 || index >= static_cast<int>(right_.size())) return nullptr;
    return right_[static_cast<size_t>(index)];
}

void StatusBar::ensureStyle() const {
    if (!styleDirty_) return;
    style_ = resolveStatusBar(theme());
    styleDirty_ = false;
}

const StatusBarStyle& StatusBar::style() const {
    ensureStyle();
    return style_;
}

void StatusBar::setStyle(const StatusBarStyle& s) {
    style_ = s;
    styleDirty_ = false;
    hasStyle_ = true;
    relayoutSlots();
    update();
}

void StatusBar::clearStyle() {
    if (!hasStyle_) return;
    hasStyle_ = false;
    styleDirty_ = true;
    relayoutSlots();
    update();
}

void StatusBar::notifyStyleChanged() {
    if (!hasStyle_) styleDirty_ = true;
    relayoutSlots();
    update();
}

int StatusBar::fontPt() const { return fontSize_ > 0 ? fontSize_ : style().fontPt; }

void StatusBar::setFontSize(int pointSize) {
    if (pointSize == fontSize_) return;
    fontSize_ = std::max(0, pointSize);
    update();
}

Rect StatusBar::messageRect() const {
    const int pad = dp(style().padX);
    const int right = right_.empty() ? width() - pad : rightStart_ - dp(style().gap);
    return Rect(pad, 0, std::max(0, right - pad), height());
}

void StatusBar::relayoutSlots() {
    const int pad = dp(style().padX);
    const int gap = dp(style().gap);
    const int h = height();

    // 右侧从右往左排
    int cursor = width() - pad;
    for (int i = static_cast<int>(right_.size()) - 1; i >= 0; --i) {
        Widget* w = right_[static_cast<size_t>(i)];
        const Size sh = w->sizeHint();
        const int ww = std::max(0, std::min(sh.w, std::max(0, width() - pad * 2)));
        const int hh = std::max(0, std::min(sh.h, h));
        cursor -= ww;
        const Rect r(cursor, (h - hh) / 2, ww, hh);
        if (w->geometry() != r) w->setGeometry(r);
        cursor -= gap;
    }
    rightStart_ = std::max(pad, cursor + (right_.empty() ? 0 : gap));

    // 左侧从左往右排（消息非空时整组隐藏，几何照摆 —— clearMessage 后立刻有位）
    int x = pad;
    const bool leftVisible = message_.empty();
    for (Widget* w : left_) {
        const Size sh = w->sizeHint();
        const int ww = std::max(0, std::min(sh.w, std::max(0, width() - pad * 2)));
        const int hh = std::max(0, std::min(sh.h, h));
        const Rect r(x, (h - hh) / 2, ww, hh);
        if (w->geometry() != r) w->setGeometry(r);
        w->setVisible(leftVisible);
        x += ww + gap;
    }
    update();
}

void StatusBar::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    relayoutSlots();
}

Size StatusBar::sizeHint() const {
    const int pad = dp(style().padX);
    const int gap = dp(style().gap);
    int w = dp(160) + pad * 2;
    for (size_t i = 0; i < right_.size(); ++i) w += right_[i]->sizeHint().w + (i ? gap : 0);
    return Size(w, std::max(dp(style().height), dp(18)));
}

Size StatusBar::minimumSizeHint() const {
    const int pad = dp(style().padX);
    const int gap = dp(style().gap);
    int w = dp(80) + pad * 2;
    for (size_t i = 0; i < right_.size(); ++i) w += right_[i]->minimumSize().w + (i ? gap : 0);
    return Size(w, std::max(dp(style().height), dp(18)));
}

void StatusBar::paint(Canvas& c) {
    ensureStyle();
    const Rect r = rect();
    if (r.isEmpty()) return;

    VisualState st;
    st.enabled = isEnabled();
    st.focused = hasFocus();

    if (style().shape) {
        style().shape.call(c, r, st);
    } else {
        c.fillRect(r, style().background);
        if (style().border.a > 0 && style().borderWidth > 0) {
            const int bw = std::max(1, dp(style().borderWidth));
            c.fillRect(Rect(r.x, r.y, r.w, bw), style().border);
        }
    }

    if (message_.empty()) return;
    const Rect mr = messageRect();
    if (mr.isEmpty()) return;

    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = fontPt();
    c.setFont(f);
    c.drawText(mr, message_, isEnabled() ? style().text : style().textDisabled,
               AlignLeft | AlignVCenter | TextEllipsis);
}

} // namespace nui

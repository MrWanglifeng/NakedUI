// NakedUI - "标签 + 控件"一行小组合（见头文件注释）
#include "nakedui/widgets/chiprow.h"

#include "nakedui/theme/theme.h"
#include "nakedui/widgets/label.h"

#include <algorithm>

namespace nui {

ChipRow::ChipRow(int padLeftDp, int gapDp, int padRightDp, Widget* parent)
    : Widget(parent), padLeftDp_(padLeftDp), gapDp_(gapDp), padRightDp_(padRightDp) {
    setFocusVisible(false);
}

Label* ChipRow::addLabel(const std::string& text, bool muted) {
    if (!label_) label_ = new Label(text, this);
    else label_->setText(text);
    label_->setMuted(muted);
    label_->setAlignment(AlignLeft | AlignVCenter);
    layoutChildren();
    updateGeometry();
    update();
    return label_;
}

void ChipRow::addWidget(Widget* w) {
    if (!w) return;
    if (w->parent() != this) addChild(w);
    extras_.push_back(w);
    layoutChildren();
    updateGeometry();
    update();
}

void ChipRow::setGap(int dp) {
    gapDp_ = std::max(0, dp);
    layoutChildren();
    updateGeometry();
}
void ChipRow::setPadLeft(int dp) {
    padLeftDp_ = std::max(0, dp);
    layoutChildren();
    updateGeometry();
}
void ChipRow::setPadRight(int dp) {
    padRightDp_ = std::max(0, dp);
    layoutChildren();
    updateGeometry();
}

Size ChipRow::sizeHint() const {
    int w = dp(padLeftDp_) + dp(padRightDp_);
    int h = 0;
    int n = 0;
    if (label_ && !label_->text().empty()) {
        w += label_->sizeHint().w;
        h = std::max(h, label_->sizeHint().h);
        ++n;
    }
    for (Widget* e : extras_) {
        if (!e || !e->isVisible()) continue;
        w += e->sizeHint().w;
        h = std::max(h, e->sizeHint().h);
        ++n;
    }
    if (n > 1) w += dp(gapDp_) * (n - 1);
    return Size(w, h > 0 ? h : dp(22));
}

Size ChipRow::minimumSizeHint() const { return sizeHint(); }

void ChipRow::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    layoutChildren();
}

void ChipRow::layoutChildren() {
    const int h = height();
    if (h <= 0) return;
    int x = dp(padLeftDp_);
    const int gap = dp(gapDp_);

    if (label_ && !label_->text().empty()) {
        const int lw = std::min(label_->sizeHint().w, std::max(0, width() - x));
        const int lh = std::min(label_->sizeHint().h, h);
        label_->setGeometry(Rect(x, (h - lh) / 2, lw, lh));
        x += lw + gap;
    }
    for (Widget* e : extras_) {
        if (!e || !e->isVisible()) continue;
        const int avail = std::max(0, width() - x - dp(padRightDp_));
        const int ew = std::min(e->sizeHint().w, avail);
        const int eh = std::min(e->sizeHint().h, h);
        e->setGeometry(Rect(x, (h - eh) / 2, ew, eh));
        x += ew + gap;
    }
}

} // namespace nui
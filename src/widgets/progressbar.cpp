#include "nakedui/widgets/progressbar.h"
#include "nakedui/core/visual.h"
#include "nakedui/anim/anim.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace nui {

ProgressBar::ProgressBar(Widget* parent) : Widget(parent) {}

void ProgressBar::setRange(int minimum, int maximum) {
    if (maximum < minimum) std::swap(minimum, maximum);
    if (min_ == minimum && max_ == maximum) return;
    min_ = minimum;
    max_ = maximum;
    value_ = std::clamp(value_, min_, max_);
    shown01_ = progress();
    update();
}

void ProgressBar::setValue(int value) {
    const int v = std::clamp(value, min_, max_);
    if (v == value_) return;
    value_ = v;
    const float target = progress();
    const Motion m = style().value;
    if (!anim::allowsMotion(this) || m.ms <= 0) {
        shown01_ = target;
    } else {
        anim::transition(this, shown01_, target, m.ms, m.ease);
    }
    update();  // 确定态下值参与绘制，脏就够；不确定态本来就不看值
}

float ProgressBar::progress() const {
    if (max_ <= min_) return 0.f;
    return static_cast<float>(value_ - min_) / static_cast<float>(max_ - min_);
}

void ProgressBar::setIndeterminate(bool on) {
    if (indeterminate_ == on) return;
    indeterminate_ = on;
    phase_ = 0.f;
    // 动画帧只在不确定态开着：确定态下这个控件必须是"零成本"的，
    // 否则一屏十个进度条会把窗口钉在每帧重绘上
    setAnimated(on);
    update();
}

void ProgressBar::setTextVisible(bool on) {
    if (textVisible_ == on) return;
    textVisible_ = on;
    updateGeometry();
    update();
}

void ProgressBar::setText(const std::string& text) {
    if (textOverride_ == text) return;
    textOverride_ = text;
    updateGeometry();
    update();
}

void ProgressBar::setFontSize(int pointSize) {
    fontSize_ = pointSize;
    updateGeometry();
    update();
}

void ProgressBar::setStyle(const ProgressStyle& s) {
    style_ = s;
    hasStyle_ = true;
    styleDirty_ = false;
    updateGeometry();
    update();
}

void ProgressBar::clearStyle() {
    if (!hasStyle_) return;
    hasStyle_ = false;
    styleDirty_ = true;
    updateGeometry();
    update();
}

const ProgressStyle& ProgressBar::style() const {
    ensureStyle();
    return style_;
}

void ProgressBar::ensureStyle() const {
    if (!styleDirty_) return;
    styleDirty_ = false;
    if (!hasStyle_) style_ = resolveProgress(theme());
}

void ProgressBar::notifyStyleChanged() {
    styleDirty_ = true;
    Widget::notifyStyleChanged();  // 顺带 updateGeometry + update
}

// ------------------------------------------------------------------ 几何

Size ProgressBar::sizeHint() const {
    const ProgressStyle& s = style();
    int h = dp(std::max(1, s.thickness));
    int w = dp(180);
    if (textVisible_) {
        FontSpec f;
        f.family = theme().fontFamily;
        f.pointSize = fontSize_ > 0 ? fontSize_ : s.fontPt;
        // 与 textRect 同一口径：按"最宽那一档"预留，不按当前值量。
        // 按当前值量的话，进度从 9% 走到 10% 会让整条布局重新排一次（宽度来回抖）。
        const Size m = measureTextStandalone(textOverride_.empty() ? std::string("100%") : textOverride_, f,
                                             scaleFactor());
        w += dp(std::max(0, s.textGap)) + m.w + dp(2);
        h = std::max(h, m.h);
    }
    return Size(w, h);
}

Size ProgressBar::minimumSizeHint() const {
    const ProgressStyle& s = style();
    const int h = std::max(dp(std::max(1, s.thickness)), textVisible_ ? dp(16) : 0);
    return Size(textVisible_ ? dp(80) : dp(40), h);
}

Rect ProgressBar::barRect() const {
    const ProgressStyle& s = style();
    const Rect r = rect();
    const int th = std::max(1, dp(std::max(1, s.thickness)));
    const int y = r.y + (r.h - th) / 2;
    if (!textVisible_) return Rect(r.x, y, r.w, th);
    const Rect tr = textRect();
    const int gap = dp(std::max(0, s.textGap));
    const int w = std::max(0, tr.x - gap - r.x);
    return Rect(r.x, y, w, th);
}

Rect ProgressBar::textRect() const {
    const Rect r = rect();
    if (!textVisible_) return Rect();
    const ProgressStyle& s = style();
    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = fontSize_ > 0 ? fontSize_ : s.fontPt;
    // 文字区按"最宽的那一档"预留（100%），否则值从 9% 跳到 10% 时条会缩一截
    const Size m = measureTextStandalone(textOverride_.empty() ? std::string("100%") : textOverride_, f,
                                         scaleFactor());
    const int w = std::min(r.w, m.w + dp(2));
    return Rect(r.right() - w, r.y, w, r.h);
}

std::string ProgressBar::displayText() const {
    if (!textOverride_.empty()) return textOverride_;
    // 百分比取整：进度条上的小数没有信息量，还会让宽度来回抖
    char buf[32];
    std::snprintf(buf, sizeof buf, "%d%%", static_cast<int>(std::lround(progress() * 100.f)));
    return std::string(buf);
}

// ------------------------------------------------------------------ 绘制

void ProgressBar::paint(Canvas& c) {
    const ProgressStyle& s = style();
    const Rect bar = barRect();
    if (bar.isEmpty()) return;

    VisualState st;
    st.enabled = isEnabled();
    st.focused = false;  // 输出型控件不参与焦点，焦点环一律不画

    paintProgressVisual(c, bar, theme(), s, st, shown01_, indeterminate_, phase_, displayText(),
                        textRect(), fontSize_);
}

bool ProgressBar::animate(double dtMs) {
    if (!indeterminate_) return false;  // setIndeterminate(false) 已经把 setAnimated 关掉了
    const int ms = std::max(1, style().indeterminateMs);
    phase_ += static_cast<float>(dtMs) / static_cast<float>(ms);
    phase_ -= std::floor(phase_);
    update();
    return true;
}

}  // namespace nui
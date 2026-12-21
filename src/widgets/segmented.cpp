#include "nakedui/widgets/segmented.h"

#include "nakedui/graphics/canvas.h"
#include "nakedui/core/visual.h"
#include "nakedui/anim/anim.h"
#include "nakedui/core/window.h"
#include "nakedui/graphics/font.h"
#include "motion_util.h"

#include <algorithm>
#include <utility>

namespace nui {

SegmentedControl::SegmentedControl(Widget* parent) : Widget(parent) { setCursor(CursorShape::Arrow); }

int SegmentedControl::addItem(std::string text) {
    items_.push_back(std::move(text));
    if (current_ < 0 && !items_.empty()) current_ = 0;  // 第一段默认选中
    updateGeometry();
    update();
    return static_cast<int>(items_.size()) - 1;
}

int SegmentedControl::insertItem(int index, std::string text) {
    if (index < 0 || index > static_cast<int>(items_.size())) return -1;
    items_.insert(items_.begin() + index, std::move(text));
    if (current_ >= index) ++current_;
    if (current_ < 0 && !items_.empty()) current_ = 0;
    updateGeometry();
    update();
    return index;
}

void SegmentedControl::clearItems() {
    if (items_.empty()) return;
    items_.clear();
    current_ = -1;
    hovered_ = -1;
    pressed_ = -1;
    updateGeometry();
    update();
}

std::string SegmentedControl::itemText(int index) const {
    if (index < 0 || index >= static_cast<int>(items_.size())) return std::string();
    return items_[static_cast<size_t>(index)];
}

void SegmentedControl::setItemText(int index, std::string text) {
    if (index < 0 || index >= static_cast<int>(items_.size())) return;
    if (items_[static_cast<size_t>(index)] == text) return;
    items_[static_cast<size_t>(index)] = std::move(text);
    updateGeometry();
    update();
}

void SegmentedControl::setCurrentIndex(int index) {
    if (index < -1 || index >= static_cast<int>(items_.size())) return;
    if (index == current_) return;
    const Rect oldThumb = thumbRect();
    current_ = index;
    const Rect newThumb = segmentRect(index);
    if (window() && isVisible() && !oldThumb.isEmpty() && !newThumb.isEmpty() && anim::allowsMotion(this)) {
        anim::stopTransition(this, &thumbProgress_);
        thumbFrom_ = oldThumb;
        thumbTo_ = newThumb;
        thumbProgress_ = 0.f;
        const Motion m = style().thumbMotion;
        anim::tween(&thumbProgress_, 0.f, 1.f, m.ms, m.ease)->attach(this)->start();
    } else {
        anim::stopTransition(this, &thumbProgress_);
        thumbProgress_ = 1.f;
    }
    update();
    currentChanged.emit(current_);
}

void SegmentedControl::setFontSize(int pointSize) {
    if (pointSize == fontSize_) return;
    fontSize_ = std::max(0, pointSize);
    updateGeometry();
    update();
}

void SegmentedControl::ensureStyle() const {
    if (!styleDirty_) return;
    style_ = resolveSegmented(theme());
    styleDirty_ = false;
}

const SegmentedStyle& SegmentedControl::style() const {
    ensureStyle();
    return style_;
}

void SegmentedControl::setStyle(const SegmentedStyle& s) {
    style_ = s;
    styleDirty_ = false;
    hasStyle_ = true;
    updateGeometry();
    update();
}

void SegmentedControl::clearStyle() {
    if (!hasStyle_) return;
    hasStyle_ = false;
    styleDirty_ = true;
    updateGeometry();
    update();
}

void SegmentedControl::notifyStyleChanged() {
    if (!hasStyle_) styleDirty_ = true;
    updateGeometry();
    update();
}

int SegmentedControl::fontPt() const { return fontSize_ > 0 ? fontSize_ : style().fontPt; }
int SegmentedControl::trackPadPx() const { return std::max(0, dp(style().padding)); }
int SegmentedControl::segmentGapPx() const { return std::max(0, dp(style().gap)); }
// 返回逻辑 dp：Canvas 的 fillRoundRect / strokeRoundRect 会在内部按 DPI 换算一次。
// 选中滑块、hover 底片和焦点环/光晕必须用同一个逻辑圆角，否则高 DPI 下选中态会比 hover 更圆。
int SegmentedControl::radiusPx() const { return std::max(0, style().radius); }
int SegmentedControl::thumbRadiusPx() const { return std::max(0, style().thumbRadius); }

Rect SegmentedControl::trackRect() const {
    const Rect r = rect();
    if (r.isEmpty()) return Rect();
    return r;
}

Rect SegmentedControl::segmentRect(int index) const {
    const int n = static_cast<int>(items_.size());
    if (index < 0 || index >= n) return Rect();
    const Rect r = rect();
    const int pad = trackPadPx();
    const int x0 = r.x + pad;
    const int w = std::max(0, r.w - pad * 2);
    const int h = std::max(0, r.h - pad * 2);
    // 相邻段之间保留 gap（默认 6dp）：先扣掉所有间隙，再把剩余宽度均分给各段，
    // 除不尽的余数落到最前几段，整条永远不越界。
    const int gap = n > 1 ? std::min(segmentGapPx(), w / (n - 1)) : 0;
    const int usable = std::max(0, w - gap * (n - 1));
    const int base = usable / n;
    const int rem = usable % n;
    const int left = x0 + index * (base + gap) + std::min(index, rem);
    const int segW = base + (index < rem ? 1 : 0);
    return Rect(left, r.y + pad, segW, h);
}

int SegmentedControl::segmentAt(const Point& local) const {
    const int n = static_cast<int>(items_.size());
    for (int i = 0; i < n; ++i) {
        if (segmentRect(i).contains(local)) return i;
    }
    return -1;
}

Rect SegmentedControl::thumbRect() const {
    if (thumbProgress_ < 0.999f && !thumbFrom_.isEmpty() && !thumbTo_.isEmpty()) {
        const float t = std::clamp(thumbProgress_, 0.f, 1.f);
        const auto lerp = [t](int a, int b) { return a + static_cast<int>(static_cast<float>(b - a) * t + 0.5f); };
        return Rect(lerp(thumbFrom_.x, thumbTo_.x), lerp(thumbFrom_.y, thumbTo_.y),
                    lerp(thumbFrom_.w, thumbTo_.w), lerp(thumbFrom_.h, thumbTo_.h));
    }
    return segmentRect(current_);
}

int SegmentedControl::naturalWidthPx(int index) const {
    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = fontPt();
    const int tw = measureTextStandalone(itemText(index), f, scaleFactor()).w;
    return tw + dp(style().padX) * 2;
}

Size SegmentedControl::sizeHint() const {
    const int n = static_cast<int>(items_.size());
    const int pad = trackPadPx();
    const int gap = n > 1 ? segmentGapPx() * (n - 1) : 0;
    int w = pad * 2 + gap;
    for (int i = 0; i < n; ++i) w += std::max(naturalWidthPx(i), dp(48));
    if (n == 0) w = std::max(w, dp(120));
    return Size(w, std::max(dp(style().height), dp(20)));
}

Size SegmentedControl::minimumSizeHint() const {
    const int n = std::max(1, static_cast<int>(items_.size()));
    const int pad = trackPadPx();
    const int gap = n > 1 ? segmentGapPx() * (n - 1) : 0;
    return Size(pad * 2 + gap + n * dp(40), std::max(dp(style().height), dp(20)));
}

void SegmentedControl::paint(Canvas& c) {
    ensureStyle();
    const Rect r = trackRect();
    if (r.isEmpty()) return;

    VisualState st;
    st.enabled = isEnabled();
    st.focused = hasFocus();

    const int bw = std::max(1, dp(style().borderWidth));

    // 轨道
    c.fillRoundRect(r, radiusPx(), isEnabled() ? style().track : style().trackDisabled);

    // 未选中段的悬停 / 按下底
    const int n = static_cast<int>(items_.size());
    for (int i = 0; i < n; ++i) {
        if (i == current_ || !isEnabled()) continue;
        const Rect sr = segmentRect(i);
        const SurfaceGeometry g = makeSurfaceGeometry(sr, style().thumbRadius, 0, false, c.scaleFactor());
        if (pressed_ == i) {
            c.fillRoundRect(g.fill, g.fillRadius, style().bgPressed);
        } else if (lastHovered_ == i && hover01_ > 0) {
            const Color& hb = style().bgHover;
            c.fillRoundRect(g.fill, g.fillRadius,
                            detail::mix01(Color(hb.r, hb.g, hb.b, 0), hb, hover01_));
        }
    }

    // 选中滑块
    const Rect tr = thumbRect();
    if (!tr.isEmpty()) {
        c.fillRoundRect(tr, thumbRadiusPx(), style().thumb);
        if (style().thumbBorder.a > 0) {
            c.strokeRoundRect(Rect(tr.x, tr.y, std::max(0, tr.w - bw), std::max(0, tr.h - bw)),
                              thumbRadiusPx(), style().thumbBorder, bw);
        }
        if (style().decor) style().decor.call(c, tr, st);
    }

    // 轨道描边压在滑块之上，免得滑块盖住边框
    if (style().trackBorder.a > 0) {
        c.strokeRoundRect(Rect(r.x, r.y, std::max(0, r.w - bw), std::max(0, r.h - bw)), radiusPx(),
                          style().trackBorder, bw);
    }

    // 段文字
    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = fontPt();
    c.setFont(f);
    const int textPad = dp(style().padX);
    for (int i = 0; i < n; ++i) {
        const Rect sr = segmentRect(i);
        if (sr.isEmpty()) continue;
        Color color = style().text;
        if (!isEnabled()) {
            color = style().textDisabled;
        } else if (i == current_) {
            color = style().textSelected;
        } else if (lastHovered_ == i && hover01_ > 0) {
            color = detail::mix01(color, style().textHover, hover01_);
        }
        const Rect textRect(sr.x + textPad, sr.y, std::max(0, sr.w - textPad * 2), sr.h);
        c.drawText(textRect, items_[static_cast<size_t>(i)], color,
                   AlignHCenter | AlignVCenter | TextEllipsis);
    }

    // 键盘焦点：套在选中滑块外一圈，画整条会让人以为"整条都有焦点"
    if (hasFocus() && focusVisible() && !tr.isEmpty()) {
        const int ring = std::max(1, dp(2));
        c.strokeRoundRect(Rect(tr.x, tr.y, std::max(0, tr.w - ring), std::max(0, tr.h - ring)),
                          thumbRadiusPx(), style().focusRing, ring);
    }
}

bool SegmentedControl::mousePressEvent(MouseEvent& e) {
    if (!isEnabled()) return false;
    if (e.button() != MouseButton::Left) return false;
    const int idx = segmentAt(e.pos());
    if (idx < 0) return false;
    pressed_ = idx;
    setFocus();
    setFocusVisible(false);
    update();
    e.accept();
    return true;
}

bool SegmentedControl::mouseReleaseEvent(MouseEvent& e) {
    if (pressed_ < 0) return false;
    const int was = pressed_;
    pressed_ = -1;
    const int idx = segmentAt(e.pos());
    if (idx == was) {
        setCurrentIndex(idx);
        update();
        e.accept();
        return true;
    }
    update();
    return false;
}

bool SegmentedControl::mouseMoveEvent(MouseEvent& e) {
    if (!isEnabled()) return false;
    const int idx = segmentAt(e.pos());
    if (idx != hovered_) {
        hovered_ = idx;
        if (idx >= 0) {
            lastHovered_ = idx;
            detail::fadeIn01(this, hover01_, style().hover);
        } else {
            detail::animate01(this, hover01_, false, style().hover);
        }
        setCursor(idx >= 0 ? CursorShape::Hand : CursorShape::Arrow);
        update();
    }
    return false;
}

bool SegmentedControl::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled()) return false;
    const float strength = std::max(hover01_ * 0.45f, pressed_ >= 0 ? 0.85f : 0.f);
    if (strength <= 0.001f) return false;
    const Color glow = style().focusRing.a > 0 ? style().focusRing : theme().focusRing;
    if (glow.a <= 0) return false;
    int idx = pressed_ >= 0 ? pressed_ : (hovered_ >= 0 ? hovered_ : -1);
    if (idx < 0 && hover01_ > 0.001f) idx = lastHovered_;
    if (idx < 0) return false;
    const Rect target = segmentRect(idx);
    if (target.isEmpty()) return false;
    const SurfaceGeometry g =
        makeSurfaceGeometry(target, style().thumbRadius, 0, false, scaleFactor());
    out.rect = g.outer;
    out.radius = g.glowRadius;
    out.color = glow;
    out.strength = std::min(strength, 0.95f);
    return true;
}

void SegmentedControl::leaveEvent() {
    if (hovered_ < 0 && pressed_ < 0) return;
    hovered_ = -1;
    detail::animate01(this, hover01_, false, style().hover);
    pressed_ = -1;
    setCursor(CursorShape::Arrow);
    update();
}

bool SegmentedControl::keyPressEvent(KeyEvent& e) {
    if (!isEnabled()) return false;
    const int n = static_cast<int>(items_.size());
    if (n == 0) return false;
    const int cur = std::max(0, current_);
    switch (e.key()) {
        case Key_Left:
            setCurrentIndex(std::max(0, cur - 1));
            e.accept();
            return true;
        case Key_Right:
            setCurrentIndex(std::min(n - 1, cur + 1));
            e.accept();
            return true;
        case Key_Home:
            setCurrentIndex(0);
            e.accept();
            return true;
        case Key_End:
            setCurrentIndex(n - 1);
            e.accept();
            return true;
        default:
            return false;
    }
}

} // namespace nui

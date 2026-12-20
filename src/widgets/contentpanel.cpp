#include "nakedui/widgets/contentpanel.h"

#include <algorithm>
#include <memory>

namespace nui {

ContentPanel::ContentPanel(Widget* parent) : Widget(parent) {
    setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(dp(4)), 0)));
    applyShape();
}

void ContentPanel::addContentWidget(Widget* w, int stretch) {
    if (!w) return;
    layout()->addWidget(w, stretch);
}

void ContentPanel::ensureStyle() const {
    if (!styleDirty_) return;
    style_ = resolveContentPanel(theme());
    styleDirty_ = false;
}

int ContentPanel::effectivePadding() const {
    const int p = padding_ >= 0 ? padding_ : style().padding;
    return std::max(0, dp(p));
}

int ContentPanel::effectiveRadius() const {
    const int r = radius_ >= 0 ? radius_ : style().radius;
    return std::max(0, dp(r));
}

int ContentPanel::contentPadding() const {
    return padding_ >= 0 ? padding_ : style().padding;
}

void ContentPanel::setContentPadding(int dp) {
    if (dp == padding_) return;
    padding_ = dp;
    applyShape();
}

int ContentPanel::contentRadius() const { return effectiveRadius(); }

void ContentPanel::setContentRadius(int dp) {
    if (dp == radius_) return;
    radius_ = dp;
    applyShape();
}

void ContentPanel::setStyle(const ContentPanelStyle& s) {
    style_ = s;
    styleDirty_ = false;
    hasStyle_ = true;
    applyShape();
}

void ContentPanel::clearStyle() {
    if (!hasStyle_) return;
    hasStyle_ = false;
    styleDirty_ = true;
    applyShape();
}

const ContentPanelStyle& ContentPanel::style() const {
    ensureStyle();
    return style_;
}

void ContentPanel::notifyStyleChanged() {
    // 显式样式会盖掉主题解析：主题变了也不能把 setStyle 的字段冲掉
    if (!hasStyle_) styleDirty_ = true;
    applyShape();
}

void ContentPanel::applyShape() {
    const int pad = effectivePadding();
    const Margins want(pad, pad, pad, pad);
    const Margins& cur = layout()->margins();
    if (cur.left != want.left || cur.top != want.top || cur.right != want.right ||
        cur.bottom != want.bottom) {
        layout()->setMargins(want);
        relayout();
    }
    setClipRadius(effectiveRadius());
    update();
}

Size ContentPanel::sizeHint() const {
    // 布局的 sizeHint 已经把 contentPadding 算进去了，这里只补一个"没有内容也不至于塌成 0"的下限
    const Size s = Widget::sizeHint();
    return Size(std::max(s.w, dp(120)), std::max(s.h, dp(28)));
}

Size ContentPanel::minimumSizeHint() const {
    const Size s = Widget::minimumSizeHint();
    return Size(std::max(s.w, dp(80)), std::max(s.h, dp(24)));
}

void ContentPanel::paint(Canvas& c) {
    ensureStyle();
    const Rect r = rect();
    if (r.isEmpty()) return;

    VisualState st;
    st.enabled = isEnabled();
    st.focused = hasFocus();

    const int radius = effectiveRadius();
    if (style_.shape) {
        style_.shape.call(c, r, st);
        return;
    }

    // 只有面板表面底色参与派生透明度；边框保持原样。
    c.fillRoundRect(r, radius, c.deriveSurfaceFill(style_.background));
    if (style_.border.a > 0 && style_.borderWidth > 0) {
        const int bw = std::max(1, dp(style_.borderWidth));
        c.strokeRoundRect(Rect(r.x, r.y, std::max(0, r.w - bw), std::max(0, r.h - bw)), radius,
                          style_.border, bw);
    }
}

} // namespace nui

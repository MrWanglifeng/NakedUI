#include "nakedui/widgets/groupbox.h"

#include "nakedui/core/layout.h"
#include "nakedui/core/visual.h"

#include <algorithm>
#include <utility>

namespace nui {

GroupBox::GroupBox(Widget* parent) : Widget(parent) {
    setCursor(CursorShape::Arrow);
    // 内容间距用 8dp：分组里放表单时行与行之间要留气口，但别再比外框留白还大。
    setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(0), dp(8))));
    updateContentMargins();
}

GroupBox::GroupBox(std::string title, Widget* parent) : GroupBox(parent) {
    title_ = std::move(title);
    updateContentMargins();
}

void GroupBox::setLook(GroupBoxLook look) {
    if (look == look_) return;
    look_ = look;
    styleDirty_ = true;   // 两种外观的取色不同，必须重新解析
    cachedTitleH_ = 0;
    updateContentMargins();
    updateGeometry();
    update();
}

void GroupBox::setTitle(std::string text) {
    if (text == title_) return;
    title_ = std::move(text);
    // 标题不改标题带高度（带高按字体行高，不按文字），但会改最小宽度。
    updateGeometry();
    update();
    titleChanged.emit();
}

void GroupBox::setAccentVisible(bool on) {
    if (on == accentVisible_) return;
    accentVisible_ = on;
    update();
}

void GroupBox::setContentPadding(int padding) {
    const int v = std::max(-1, padding);
    if (v == contentPadding_) return;
    contentPadding_ = v;
    updateContentMargins();
    updateGeometry();
    update();
}

int GroupBox::contentPadding() const {
    return contentPadding_ >= 0 ? contentPadding_ : style().contentPad;
}

Rect GroupBox::contentRect() const {
    if (!layout()) return rect();
    const Margins m = layout()->margins();
    const Rect r = rect();
    return Rect(r.x + m.left, r.y + m.top, std::max(0, r.w - m.horizontal()),
                std::max(0, r.h - m.vertical()));
}

int GroupBox::contentRadius() const {
    // 内容内缩 pad 之后，能贴到卡片圆角的半径也要跟着缩，否则内外圆角会错位。
    return std::max(0, dp(style().radius) - contentPadPx());
}

Layout* GroupBox::contentLayout() const { return layout(); }

void GroupBox::addContentWidget(Widget* widget, int stretch) {
    if (widget && layout()) layout()->addWidget(widget, stretch);
}

void GroupBox::setStyle(const GroupBoxStyle& s) {
    style_ = s;
    hasStyle_ = true;
    styleDirty_ = false;
    cachedTitleH_ = 0;
    updateContentMargins();
    updateGeometry();
    update();
}

void GroupBox::setBandHeight(int dpHeight) {
    const int v = std::max(0, dpHeight);
    if (v == bandHeightDp_) return;
    bandHeightDp_ = v;
    updateContentMargins();
    updateGeometry();
    update();
}

const GroupBoxStyle& GroupBox::style() const {
    if (styleDirty_) {
        styleDirty_ = false;
        if (!hasStyle_) style_ = resolveGroupBox(theme(), look_);
    }
    return style_;
}

void GroupBox::notifyStyleChanged() {
    styleDirty_ = true;
    cachedTitleH_ = 0;
    updateContentMargins();
    Widget::notifyStyleChanged();
    update();
}

int GroupBox::titleRowHeight() const {
    const float sc = scaleFactor();
    if (cachedTitleH_ > 0 && sc == cachedScale_) return cachedTitleH_;

    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = style().fontPt;
    f.bold = style().titleBold;
    // 用固定样本量一行高：标题内容不影响行高，换来的是 paint/sizeHint 都能走缓存。
    cachedTitleH_ = std::max(1, measureTextStandalone("Ag", f, sc).h);
    cachedScale_ = sc;
    return cachedTitleH_;
}

int GroupBox::bandHeightPx() const {
    if (bandHeightDp_ > 0) return dp(bandHeightDp_);
    if (look_ == GroupBoxLook::Card) return titleRowHeight() + dp(style().bandPadY) * 2;
    return titleRowHeight();
}

int GroupBox::contentPadPx() const {
    return contentPadding_ >= 0 ? dp(contentPadding_) : dp(style().contentPad);
}

bool GroupBox::updateContentMargins() {
    if (!layout()) return false;
    const int pad = contentPadPx();
    // Card：内容从标题带下方留半个 pad 开始（带和内容同属一张卡，不需要再空一整格）。
    // Frame：标题占掉框内顶部，内容接在它下面；标题的位置钉在样式留白上，
    //        这样 setContentPadding(0) 是"内容铺满"，而不是把标题也顶到边框上。
    const int top = (look_ == GroupBoxLook::Card)
                        ? bandHeightPx() + pad / 2
                        : dp(style().contentPad) + titleRowHeight() + dp(style().titleGap);
    const Margins m(pad, top, pad, pad);
    const Margins cur = layout()->margins();
    const int spacing = dp(8);
    const bool changed = cur.left != m.left || cur.top != m.top || cur.right != m.right ||
                         cur.bottom != m.bottom || layout()->spacing() != spacing;
    if (changed) {
        layout()->setMargins(m);
        layout()->setSpacing(spacing);
    }
    return changed;
}

Size GroupBox::sizeHint() const {
    Size s = Widget::sizeHint();
    const GroupBoxStyle& st = style();
    int minW = dp(200);
    if (!title_.empty()) {
        FontSpec f;
        f.family = theme().fontFamily;
        f.pointSize = st.fontPt;
        f.bold = st.titleBold;
        int tw = measureTextStandalone(title_, f, scaleFactor()).w + dp(st.titlePadX) * 2;
        tw += titleLeadingRoomPx() + titleTrailingRoomPx();
        if (look_ == GroupBoxLook::Card && accentVisible_) {
            tw += dp(st.accentWidth) + dp(st.accentGap);
        }
        minW = std::max(minW, tw);
    }
    const int pad = contentPadPx();
    int minH = pad + dp(40);
    minH += (look_ == GroupBoxLook::Card) ? bandHeightPx()
                                          : dp(st.contentPad) + titleRowHeight() + dp(st.titleGap);
    return Size(std::max(s.w, minW), std::max(s.h, minH));
}

Size GroupBox::minimumSizeHint() const {
    Size s = Widget::minimumSizeHint();
    const int pad = contentPadPx();
    int minH = pad * 2 + bandHeightPx();
    if (look_ == GroupBoxLook::Frame) minH = pad * 2 + dp(style().contentPad) + titleRowHeight();
    return Size(std::max(s.w, dp(160)), std::max(s.h, minH));
}

void GroupBox::setGeometry(const Rect& r) {
    const bool sizeChanged = (r.w != rect().w || r.h != rect().h);
    const bool marginsChanged = updateContentMargins();
    Widget::setGeometry(r);
    // 尺寸没变时基类会提前返回、不重跑布局；但边距刚变过（换外观 / 换缩放），
    // 这一帧必须自己补一次，否则内容区要等下一次改尺寸才对齐。
    if (marginsChanged && !sizeChanged) relayout();
}

void GroupBox::paint(Canvas& c) {
    const Theme& t = theme();
    const GroupBoxStyle& s = style();
    const Rect r = rect();
    const bool card = (look_ == GroupBoxLook::Card);

    const int bandH = paintBandHeightPx();
    const int titleH = titleRowHeight();
    const int lead = titleLeadingRoomPx();
    Rect titleRect;
    if (card) {
        int left = r.x + dp(s.titlePadX) + lead;
        if (accentVisible_) left += dp(s.accentWidth) + dp(s.accentGap);
        const int right = r.right() - dp(s.titlePadX) - titleTrailingRoomPx();
        titleRect = Rect(left, r.y, std::max(0, right - left), bandH);
    } else {
        const int left = r.x + dp(s.titlePadX) + lead;
        const int right = r.right() - dp(s.titlePadX) - titleTrailingRoomPx();
        titleRect = Rect(left, r.y + dp(s.contentPad), std::max(0, right - left), titleH);
    }

    VisualState st;
    st.enabled = isEnabled();
    paintGroupBoxVisual(c, r, t, s, st, title_, look_, bandH, titleRect, accentVisible_,
                        std::min(headerHighlightHeightPx(), r.h), headerHighlight01(),
                        headerHighlightRadiusDp());
}

// ------------------------------------------------------------------ CardGroupBox

CardGroupBox::CardGroupBox(Widget* parent) : GroupBox(parent) { setLook(GroupBoxLook::Card); }

CardGroupBox::CardGroupBox(std::string title, Widget* parent) : GroupBox(std::move(title), parent) {
    setLook(GroupBoxLook::Card);
}

} // namespace nui


#include "nakedui/widgets/label.h"
#include "nakedui/core/visual.h"


namespace nui {

Label::Label(const std::string& text, Widget* parent) : Widget(parent), text_(text) {
    setCursor(CursorShape::Arrow);
}

void Label::setText(const std::string& text) {
    if (text_ == text) return;
    text_ = text;
    updateGeometry();  // 文字宽度变了，父布局要重排，否则会被裁
    update();
}

void Label::setFontSize(int pointSize) {
    fontSize_ = pointSize;
    updateGeometry();
    update();
}

void Label::setBold(bool bold) {
    if (bold_ == bold) return;
    bold_ = bold;
    updateGeometry();
    update();
}

void Label::setStyle(const LabelStyle& s) {
    style_ = s;
    hasStyle_ = true;
    styleDirty_ = false;
    updateGeometry();
    update();
}

void Label::setColor(const Color& c) {
    color_ = c;
    hasColor_ = true;
    update();
}

void Label::clearColor() {
    hasColor_ = false;
    update();
}

void Label::setWordWrap(bool on) {
    if (wrap_ == on) return;
    wrap_ = on;
    updateGeometry();   // 换行与否直接改高度，父布局得重排
    update();
}

void Label::setAlignment(int textFlags) {
    align_ = textFlags | AlignVCenter;
    update();
}

FontSpec Label::fontSpec() const {
    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = fontSize_ > 0 ? fontSize_ : style().fontPt;
    f.bold = bold_ || style().bold;
    return f;
}

Size Label::sizeHint() const {
    if (text_.empty()) return Size(0, 0);
    const float s = scaleFactor();
    const int maxWidth = wrap_ ? static_cast<int>(320 * s) : -1;
    const Size m = measureTextStandalone(text_, fontSpec(), s, maxWidth, wrap_ ? TextWordWrap : 0);
    return Size(m.w, m.h);
}

Size Label::minimumSizeHint() const {
    if (wrap_) {
        const Size hint = sizeHint();
        return Size(0, hint.h);
    }
    return sizeHint();
}

// 换行文本在给定宽度下要多高：布局竖向分配高度前先问这个，
// 否则 sizeHint() 是按 320dp 折算的，窄一格就少算一行，字就压到下一块上。
int Label::heightForWidth(int width) const {
    if (!wrap_ || text_.empty() || width <= 0) return -1;
    const float s = scaleFactor();
    const int pad = static_cast<int>(8 * s);   // paintLabelVisual 的左右内边距量级，留点余量
    const int usable = std::max(1, width - pad);
    const Size m = measureTextStandalone(text_, fontSpec(), s, usable, TextWordWrap);
    return m.h;
}

void Label::paint(Canvas& c) {
    if (text_.empty()) return;
    VisualState st;
    st.enabled = isEnabled();
    LabelStyle s = style();
    if (hasColor_) s.color = color_;
    paintLabelVisual(c, rect(), theme(), s, st, text_, align_, wrap_, fontSize_);
}

void Label::notifyStyleChanged() {
    styleDirty_ = true;
    Widget::notifyStyleChanged();
}

const LabelStyle& Label::style() const {
    if (styleDirty_) {
        styleDirty_ = false;
        style_ = hasStyle_ ? style_ : resolveLabel(theme(), bold_, muted_);
    }
    return style_;
}

void Label::setMuted(bool on) {
    if (muted_ == on) return;
    muted_ = on;
    styleDirty_ = true;
    update();
}

} // namespace nui

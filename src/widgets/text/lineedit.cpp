#include "nakedui/widgets/lineedit.h"
#include "nakedui/core/visual.h"

#include "nakedui/graphics/font.h"
#include "nakedui/core/color_util.h"
#include "nakedui/core/window.h"
#include "platform/platform.h"
#include "../motion_util.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace nui {

namespace {

// 取一个 UTF-8 码点的字节长度（非法字节按 1 处理，保证永远前进）
int utf8Len(unsigned char c) {
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    if ((c & 0xF8) == 0xF0) return 4;
    return 1;
}

// 掩码字符按原码点的字节数挑：掩码串因此与原文"逐码点同字节数"，
// 内部所有字节↔码点换算、排版、命中都不必为掩码单开一条路。
const char* maskFor(LineEdit::EchoMode mode, int byteLen) {
    // 1/2/3/4 字节：* / · / • / 空白音符头
    static const char* const kPassword[5] = {"*", "*", "\xC2\xB7", "\xE2\x80\xA2", "\xF0\x9D\x85\x99"};
    // 不显示内容时用同样字节数的空白占位：空格 / NBSP / 全角空格 / 空白音符头
    static const char* const kBlank[5] = {" ", " ", "\xC2\xA0", "\xE3\x80\x80", "\xF0\x9D\x85\x99"};
    const int k = byteLen < 1 ? 1 : (byteLen > 4 ? 4 : byteLen);
    return mode == LineEdit::EchoMode::NoEcho ? kBlank[k] : kPassword[k];
}

uint32_t decodeOne(const std::string& s, size_t i, int len) {
    const unsigned char* p = reinterpret_cast<const unsigned char*>(s.data() + i);
    switch (len) {
    case 1:
        return p[0];
    case 2:
        return static_cast<uint32_t>((p[0] & 0x1F) << 6) | (p[1] & 0x3F);
    case 3:
        return static_cast<uint32_t>((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
    default:
        return static_cast<uint32_t>((p[0] & 0x07) << 18) | ((p[1] & 0x3F) << 12) | ((p[2] & 0x3F) << 6) |
               (p[3] & 0x3F);
    }
}

size_t prevBoundary(const std::string& s, size_t i) {
    if (i == 0) return 0;
    --i;
    while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) --i;
    return i;
}

size_t nextBoundary(const std::string& s, size_t i) {
    if (i >= s.size()) return s.size();
    return std::min(s.size(), i + static_cast<size_t>(utf8Len(static_cast<unsigned char>(s[i]))));
}

bool isWordChar(uint32_t cp) {
    if (cp < 0x80) {
        return (cp >= '0' && cp <= '9') || (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z') || cp == '_';
    }
    return true;  // 非 ASCII 一律当词内字符：中文没有空格分词
}

} // namespace

LineEdit::LineEdit(Widget* parent) : Widget(parent) { setCursor(CursorShape::IBeam); }

LineEdit::~LineEdit() { stopBlink(); }

// ---------------------------------------------------------------- 文本与度量

void LineEdit::setText(const std::string& text) {
    if (text_ == text) return;
    pushUndoSnapshot(false);   // 程序化 setText 也算一个可撤销的编辑点
    text_ = text;
    caret_ = clampEditable(std::min(caret_, text_.size()));
    anchorByte_ = caret_;
    selBegin_ = selEnd_ = caret_;
    composition_.clear();
    compositionCursor_ = 0;
    metricsDirty_ = true;
    scrollX_ = 0;
    scrollY_ = 0;
    if (text_.empty()) {
        clearHover_ = false;
        anim::stopTransition(this, &clearLevel_);
        clearLevel_ = 0.f;
        setCursor(CursorShape::IBeam);
    }
    ensureCaretVisible();
    update();
    textChanged.emit(text_);
}

size_t LineEdit::editableStart() const {
    return std::min(readOnlyPrefix_, text_.size());
}

size_t LineEdit::editableEnd() const {
    const size_t start = editableStart();
    const size_t suffixStart = text_.size() > readOnlySuffix_ ? text_.size() - readOnlySuffix_ : 0;
    return std::max(start, suffixStart);
}

size_t LineEdit::clampEditable(size_t byte) const {
    return std::clamp(byte, editableStart(), editableEnd());
}

void LineEdit::setReadOnlyPrefix(size_t byteCount) {
    readOnlyPrefix_ = std::min(byteCount, text_.size());
    const size_t lo = editableStart();
    const size_t hi = editableEnd();
    caret_ = std::clamp(caret_, lo, hi);
    anchorByte_ = std::clamp(anchorByte_, lo, hi);
    selBegin_ = std::clamp(selBegin_, lo, hi);
    selEnd_ = std::clamp(selEnd_, lo, hi);
    if (selBegin_ > selEnd_) std::swap(selBegin_, selEnd_);
    ensureCaretVisible();
    update();
}

void LineEdit::setReadOnlySuffix(size_t byteCount) {
    readOnlySuffix_ = std::min(byteCount, text_.size());
    const size_t lo = editableStart();
    const size_t hi = editableEnd();
    caret_ = std::clamp(caret_, lo, hi);
    anchorByte_ = std::clamp(anchorByte_, lo, hi);
    selBegin_ = std::clamp(selBegin_, lo, hi);
    selEnd_ = std::clamp(selEnd_, lo, hi);
    if (selBegin_ > selEnd_) std::swap(selBegin_, selEnd_);
    ensureCaretVisible();
    update();
}

void LineEdit::setCaret(size_t byteIndex) {
    caret_ = clampEditable(byteIndex);
    anchorByte_ = caret_;
    selBegin_ = selEnd_ = caret_;
    ensureCaretVisible();
    resetBlink();
    update();
}

void LineEdit::selectAll() {
    selBegin_ = editableStart();
    selEnd_ = editableEnd();
    caret_ = selEnd_;
    anchorByte_ = selBegin_;
    ensureCaretVisible();
    update();
}

void LineEdit::clearSelection() {
    caret_ = clampEditable(caret_);
    selBegin_ = selEnd_ = caret_;
    anchorByte_ = caret_;
}

void LineEdit::selectRange(size_t from, size_t to) {
    selBegin_ = clampEditable(std::min(from, to));
    selEnd_ = clampEditable(std::max(from, to));
    caret_ = selEnd_;
    anchorByte_ = selBegin_;
    ensureCaretVisible();
    update();
}

std::string LineEdit::selectedText() const {
    if (selBegin_ == selEnd_) return std::string();
    return text_.substr(selBegin_, selEnd_ - selBegin_);
}

void LineEdit::measure(const std::string& s, Metrics& m) const {
    m.cpByte.clear();
    m.cpByte.push_back(0);
    size_t i = 0;
    while (i < s.size()) {
        const int len = utf8Len(static_cast<unsigned char>(s[i]));
        i = std::min(s.size(), i + static_cast<size_t>(len));
        m.cpByte.push_back(i);
    }

    FontSpec spec = editFontSpec();
    const Font font(spec, scaleFactor());
    if (!font.valid()) {
        m.layout = TextLayout();
        m.valid = false;
        return;
    }
    // 排版/换行/整形全交给内核：和渲染端 c.drawText 走的是同一个 layoutText，
    // 量的位置和画的位置不会再各算一套（以前按未整形推进量宽，连字/字距下光标会偏）。
    m.layout = layoutText(s, font, layoutMaxWidth(), wrap_);
    m.valid = true;
}

void LineEdit::refreshMetrics() const {
    if (!metricsDirty_) return;
    measure(displayText(), metrics_);
    metricsDirty_ = false;
}

FontSpec LineEdit::editFontSpec() const {
    FontSpec spec;
    spec.family = theme().fontFamily;
    spec.pointSize = fontSize_ > 0 ? fontSize_ : style().fontPt;
    return spec;
}

int LineEdit::layoutMaxWidth() const {
    if (!wrap_) return -1;
    return std::max(1, textArea().w);
}

size_t LineEdit::cpOfByte(size_t byte) const {
    refreshMetrics();
    const std::vector<size_t>& t = metrics_.cpByte;
    if (t.size() <= 1) return 0;
    const auto it = std::upper_bound(t.begin(), t.end(), byte);
    if (it == t.begin()) return 0;
    return static_cast<size_t>(it - t.begin() - 1);
}

size_t LineEdit::byteOfCp(size_t cp) const {
    refreshMetrics();
    const std::vector<size_t>& t = metrics_.cpByte;
    if (t.empty()) return 0;
    return t[std::min(cp, t.size() - 1)];
}

size_t LineEdit::displayCaretCp() const { return cpOfByte(displayCaret()); }

std::string LineEdit::displayText() const {
    std::string shown = text_;
    if (echo_ != EchoMode::Normal && !shown.empty()) {
        std::string masked;
        masked.reserve(shown.size());
        size_t i = 0;
        while (i < shown.size()) {
            const int len = std::max(1, utf8Len(static_cast<unsigned char>(shown[i])));
            const size_t end = std::min(shown.size(), i + static_cast<size_t>(len));
            const char* rep = maskFor(echo_, static_cast<int>(end - i));
            if (rep) masked.append(rep);
            i = end;
        }
        shown.swap(masked);
    }
    if (composition_.empty()) return shown;
    return shown.substr(0, selBegin_) + composition_ + shown.substr(selEnd_);
}

void LineEdit::setEchoMode(EchoMode m) {
    if (echo_ == m) return;
    echo_ = m;
    metricsDirty_ = true;
    ensureCaretVisible();
    update();
}

// 组合期插入符落在 preedit 内部（IMM32 的 GCS_CURSORPOS 可以指到串中间）
size_t LineEdit::displayCaret() const {
    return composition_.empty() ? caret_ : selBegin_ + nui::utf16ToUtf8Byte(composition_, compositionCursor_);
}

size_t LineEdit::caretUtf16() const {
    // 显示位置 = 插入符之前的正文 + preedit 内光标
    return nui::utf8ByteToUtf16(text_, composition_.empty() ? caret_ : selBegin_) + compositionCursor_;
}

void LineEdit::setCaretUtf16(size_t offset) {
    const size_t base = nui::utf8ByteToUtf16(text_, caret_);
    if (offset <= base) {
        // 落在正文里：正文插入符跟着走
        setCaret(nui::utf16ToUtf8Byte(text_, offset));
        return;
    }
    // 落在 preedit 里：只移动组合串内光标，正文插入符不动
    setCompositionCursor(offset - base);
}

void LineEdit::setCompositionCursor(size_t utf16Offset) {
    const size_t end = nui::utf16Length(composition_);
    const size_t pos = utf16Offset > end ? end : utf16Offset;
    if (pos == compositionCursor_) return;
    compositionCursor_ = pos;
    metricsDirty_ = true;
    ensureCaretVisible();
    update();
}

int LineEdit::xAtByte(size_t byte) const {
    const MaskDots dots = maskDots();
    if (dots.active) {
        const int cp = std::clamp(static_cast<int>(cpOfByte(byte)), 0, dots.count);
        return dots.origin + dots.pitch * cp;
    }
    refreshMetrics();
    return static_cast<int>(std::lround(nui::caretX(metrics_.layout, static_cast<int>(cpOfByte(byte)))));
}

int LineEdit::lineOf(size_t byte) const {
    refreshMetrics();
    const TextLayout& l = metrics_.layout;
    if (l.lines.empty()) return 0;
    const size_t cp = cpOfByte(byte);
    size_t idx = 0;
    for (size_t k = 0; k < l.lines.size(); ++k) {
        if (static_cast<size_t>(std::max(0, l.lines[k].start)) <= cp) idx = k;
    }
    return static_cast<int>(idx);
}

int LineEdit::lineCount() const {
    refreshMetrics();
    return std::max<int>(1, static_cast<int>(metrics_.layout.lines.size()));
}

size_t LineEdit::lineStartByte(int line) const {
    refreshMetrics();
    const TextLayout& l = metrics_.layout;
    if (line <= 0 || l.lines.empty()) return 0;
    const size_t idx = std::min(static_cast<size_t>(line), l.lines.size() - 1);
    return byteOfCp(static_cast<size_t>(std::max(0, l.lines[idx].start)));
}

size_t LineEdit::lineEndByte(int line) const {
    refreshMetrics();
    const TextLayout& l = metrics_.layout;
    if (l.lines.empty()) return 0;
    const int n = lineCount();
    if (line + 1 >= n) return displayText().size();
    return lineStartByte(line + 1);
}

int LineEdit::lineWidth(int line) const {
    refreshMetrics();
    const TextLayout& l = metrics_.layout;
    if (l.lines.empty()) return 0;
    const size_t idx = std::min(static_cast<size_t>(std::max(0, line)), l.lines.size() - 1);
    return l.lines[idx].width;
}

int LineEdit::textTop(const Rect& area) const {
    const int total = lineHeight() * lineCount();
    if (total >= area.h) return area.y;
    return area.y + (area.h - total) / 2;
}

// 鼠标的 y 是控件坐标，命中测试要的是"相对排版原点"的 y：先减首行顶部，再加纵向滚动
int LineEdit::contentY(int widgetY, const Rect& area) const {
    return widgetY - textTop(area) + (wrap_ ? scrollY_ : 0);
}

int LineEdit::lineIndexAtY(int contentY) const {
    const int lh = std::max(1, lineHeight());
    const int line = static_cast<int>(std::floor(static_cast<float>(contentY) / static_cast<float>(lh)));
    return std::clamp(line, 0, lineCount() - 1);
}

size_t LineEdit::byteAtPoint(int x, int y) const {
    refreshMetrics();
    if (!composition_.empty()) return caret_;   // 组合期间不允许鼠标改光标
    const TextLayout& l = metrics_.layout;
    if (!metrics_.valid || l.lines.empty()) return 0;
    const MaskDots dots = maskDots();
    if (dots.active) return byteAtX(x);
    const int cp = hitTestText(l, static_cast<float>(std::max(0, x)), static_cast<float>(std::max(0, y)));
    return std::min(byteOfCp(static_cast<size_t>(cp)), text_.size());
}

LineEdit::MaskDots LineEdit::maskDots() const {
    MaskDots dots;
    if (echo_ != EchoMode::Password || !composition_.empty()) return dots;
    refreshMetrics();
    const TextLayout& l = metrics_.layout;
    if (!metrics_.valid || l.lines.empty() || metrics_.cpByte.size() < 2) return dots;
    const int count = static_cast<int>(metrics_.cpByte.size()) - 1;
    if (count <= 0) return dots;
    const int lh = std::max(1, lineHeight());
    // 直径 ≈ 0.18 行高：比原来的 0.13 明显更粗，在 13~14px 字号下约 3px，看起来是"实心点"
    // 而不是像素噪点；上限不超过行高的一半，避免糊成一片。
    dots.diameter = std::min(std::max(dp(5), lh * 18 / 100), std::max(dp(5), lh / 2));
    dots.count = count;
    dots.origin = static_cast<int>(std::lround(nui::caretX(l, 0)));
    // 基线 = "一个掩码格的推进宽度"。掩码字符是 * / · / •，在多数西文字体里只有 0.3~0.4 em，
    // 点一大就挤在一起，所以中心间距取"格宽"和"点径 + 缝"的较大者。
    const double cell = (nui::caretX(l, count) - nui::caretX(l, 0)) / count;
    int pitch = std::max(static_cast<int>(std::lround(cell)), dots.diameter + dp(4));
    // 太窄的输入框里按可见宽度收敛，宁可点挨得近一点，也不能把后半串画到框外。
    const int room = textArea().w - dots.origin - dp(2);
    if (room > 0 && pitch * count > room) pitch = std::max(dots.diameter + dp(1), room / count);
    dots.pitch = std::max(1, pitch);
    dots.active = true;
    return dots;
}

int LineEdit::dotCenterX(const MaskDots& dots, int cp) const {
    return dots.origin + dots.pitch * cp + dots.pitch / 2;
}

int LineEdit::caretX() const {
    const MaskDots dots = maskDots();
    if (dots.active) {
        const int cp = std::clamp(static_cast<int>(displayCaretCp()), 0, dots.count);
        return dots.origin + dots.pitch * cp;
    }
    refreshMetrics();
    return static_cast<int>(std::lround(nui::caretX(metrics_.layout, static_cast<int>(displayCaretCp()))));
}

int LineEdit::measureWidth(const std::string& s) const {
    FontSpec spec = editFontSpec();
    const Font font(spec, scaleFactor());
    if (!font.valid() || s.empty()) return 0;
    const TextLayout l = layoutText(s, font, -1, false);
    return l.width;
}

int LineEdit::lineHeight() const {
    refreshMetrics();
    if (metrics_.layout.lineHeight > 0) return metrics_.layout.lineHeight;
    const Font f(editFontSpec(), scaleFactor());
    return f.valid() ? f.lineHeight() : dp(16);
}

size_t LineEdit::byteAtX(int px) const {
    refreshMetrics();
    if (!metrics_.valid || metrics_.layout.lines.empty()) return 0;
    if (!composition_.empty()) return caret_;
    const MaskDots dots = maskDots();
    if (dots.active) {
        // 圆点有自己的节拍：命中要按节拍反算，否则点击落在点上、光标却跑到点左边。
        const double rel = static_cast<double>(std::max(0, px) - dots.origin) / std::max(1, dots.pitch) - 0.5;
        int cp = static_cast<int>(std::floor(rel)) + 1;
        cp = std::clamp(cp, 0, dots.count);
        return std::min(byteOfCp(static_cast<size_t>(cp)), text_.size());
    }
    const int cp = hitTestText(metrics_.layout, static_cast<float>(std::max(0, px)), 0.f);
    return std::min(byteOfCp(static_cast<size_t>(cp)), text_.size());
}

int LineEdit::leftPadding() const {
    const int maxPad = std::max(0, (rect().w - dp(4)) / 2);
    // 左侧引导图标：在原有内边距之外再让出一枚图标 + 间距
    const int iconPad = leadingIcon_ != IconId::None ? 24 : 0;
    return std::min(dp(innerPadLogical_ + leftInsetLogical_ + iconPad), maxPad);
}

int LineEdit::rightPadding() const {
    const int maxPad = std::max(0, (rect().w - dp(4)) / 2);
    // 启用清空按钮时恒定让出一格（不管当前有没有文本），避免输入时文本区来回跳
    const int clearPad = clearButton_ ? 24 : 0;
    return std::min(dp(innerPadLogical_ + clearPad), maxPad);
}

bool LineEdit::clearButtonVisible() const {
    return clearButton_ && !text_.empty() && isEnabled() && !readOnly_;
}

Rect LineEdit::clearButtonRect() const {
    const int side = dp(18);
    const int marginR = dp(6);
    const Rect r = rect();
    return Rect(r.w - marginR - side, (r.h - side) / 2, side, side);
}

void LineEdit::setLeadingIcon(IconId icon) {
    if (leadingIcon_ == icon) return;
    leadingIcon_ = icon;
    metricsDirty_ = true;
    ensureCaretVisible();
    update();
}

void LineEdit::setClearButtonEnabled(bool on) {
    if (clearButton_ == on) return;
    clearButton_ = on;
    if (!on) {
        clearHover_ = false;
        anim::stopTransition(this, &clearLevel_);
        clearLevel_ = 0.f;
        setCursor(CursorShape::IBeam);
    }
    metricsDirty_ = true;
    ensureCaretVisible();
    update();
}

int LineEdit::innerPadding() const {
    // 换行/窄控件时别让内边距把文字区吃成 0：至少留 dp(4) 的书写宽度
    const int pad = std::min(dp(innerPadLogical_), std::max(0, (rect().w - dp(4)) / 2));
    return pad;
}

Rect LineEdit::textArea() const {
    const int lp = leftPadding();
    const int rp = rightPadding();
    return Rect(rect().x + lp, rect().y, std::max(0, rect().w - lp - rp), rect().h);
}

void LineEdit::setWrap(bool on) {
    if (wrap_ == on) return;
    wrap_ = on;
    scrollY_ = 0;
    metricsDirty_ = true;
    ensureCaretVisible();
    update();
}

void LineEdit::setInnerPadding(int logicalPx) {
    logicalPx = std::max(0, logicalPx);
    if (logicalPx == innerPadLogical_) return;
    innerPadLogical_ = logicalPx;
    metricsDirty_ = true;
    ensureCaretVisible();
    update();
}

void LineEdit::setLeftInset(int logicalPx) {
    logicalPx = std::max(0, logicalPx);
    if (logicalPx == leftInsetLogical_) return;
    leftInsetLogical_ = logicalPx;
    metricsDirty_ = true;
    ensureCaretVisible();
    update();
}

void LineEdit::setCornerRadius(int logicalPx) {
    if (logicalPx == radiusOverride_) return;
    radiusOverride_ = logicalPx;
    update();
}

void LineEdit::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    // 宽度变了，换行的断点全变了：度量作废重排
    metricsDirty_ = true;
    ensureCaretVisible();
    update();
}

void LineEdit::ensureCaretVisible() {
    const Rect area = textArea();
    if (area.w <= 0) return;

    refreshMetrics();
    const Rect cr = caretRect(metrics_.layout, static_cast<int>(displayCaretCp()));

    if (wrap_) {
        const int lh = std::max(1, lineHeight());
        const int total = lh * lineCount();
        if (total <= area.h) {
            scrollY_ = 0;   // 装得下就不滚，别留下上次的偏移
        } else {
            const int caretTop = cr.y;
            const int caretBottom = cr.y + std::max(1, cr.h);
            if (caretBottom - scrollY_ > area.h) scrollY_ = caretBottom - area.h;
            if (caretTop - scrollY_ < 0) scrollY_ = caretTop;
            if (scrollY_ < 0) scrollY_ = 0;
        }
    }

    const int cx = xAtByte(displayCaret());
    if (cx - scrollX_ > area.w - dp(2)) {
        scrollX_ = cx - area.w + dp(2);
    } else if (cx - scrollX_ < 0) {
        scrollX_ = cx;
    }
    if (scrollX_ < 0) scrollX_ = 0;
}

// ---------------------------------------------------------------- 光标闪烁

void LineEdit::startBlink() {
    stopBlink();
    blink_ = true;
    resetBlink();
}

void LineEdit::stopBlink() {
    if (blinkTimer_ != 0) {
        Application::instance().stopTimer(blinkTimer_);
        blinkTimer_ = 0;
    }
}

void LineEdit::resetBlink() {
    blink_ = true;
    if (blinkTimer_ != 0) {
        Application::instance().stopTimer(blinkTimer_);
        blinkTimer_ = 0;
    }
    if (!hasFocus()) return;
    blinkTimer_ = Application::instance().startTimer(530, [this]() { onBlinkTimer(); });
}

void LineEdit::onBlinkTimer() {
    blinkTimer_ = 0;
    blink_ = !blink_;
    update();
    if (hasFocus()) blinkTimer_ = Application::instance().startTimer(530, [this]() { onBlinkTimer(); });
}

// ---------------------------------------------------------------- 编辑

// 上下键：换到相邻视觉行的同一横向位置（单行模式下没有意义，直接不动）
void LineEdit::moveLine(int delta, bool extend) {
    if (!wrap_ || !composition_.empty()) return;
    refreshMetrics();
    const TextLayout& lay = metrics_.layout;
    if (lay.lines.empty()) return;

    const size_t caret = caret_;
    const int l = lineOf(caret);
    const int target = l + delta;
    if (target < 0) {
        moveCaret(0, extend);
        return;
    }
    if (target >= lineCount()) {
        moveCaret(text_.size(), extend);
        return;
    }
    // 目标行纵向取行中线，横向沿用当前行位置；落在哪个插入点由内核判定
    const int lh = std::max(1, lineHeight());
    const int x = xAtByte(caret);
    const int cp = hitTestText(lay, static_cast<float>(x), static_cast<float>((target + 0.5f) * lh));
    const size_t best = std::min(byteOfCp(static_cast<size_t>(cp)), text_.size());
    moveCaret(best, extend);
}

void LineEdit::replaceSelection(const std::string& s, bool mergeTyping) {
    const size_t start = editableStart();
    const size_t limit = editableEnd();
    size_t from = std::clamp(selBegin_, start, limit);
    size_t to = std::clamp(selEnd_, start, limit);
    if (from > to) std::swap(from, to);
    if (s.empty() && from == to) return;   // 空插入又没选区：不产生编辑，也不占一帧撤销
    pushUndoSnapshot(mergeTyping);
    if (from < to) {
        text_.erase(from, to - from);
        caret_ = from;
    } else {
        caret_ = std::clamp(caret_, start, limit);
    }
    text_.insert(caret_, s);
    caret_ += s.size();
    anchorByte_ = caret_;
    selBegin_ = selEnd_ = caret_;
    metricsDirty_ = true;
    ensureCaretVisible();
    resetBlink();
    update();
    textChanged.emit(text_);
}

void LineEdit::insertText(const std::string& s, bool mergeTyping) {
    if (readOnly_ || s.empty()) return;
    replaceSelection(s, mergeTyping);
}

// ---------------------------------------------------------------- 撤销 / 恢复

void LineEdit::pushUndoSnapshot(bool mergeTyping) {
    // 连续打字归一段：这一段第一次进来时压一帧，后面同段的输入不再压。
    if (mergeTyping && typingMerge_ && !undoStack_.empty()) return;
    undoStack_.push_back(EditSnapshot{text_, caret_, selBegin_, selEnd_});
    if (undoStack_.size() > kUndoLimit) undoStack_.erase(undoStack_.begin());
    redoStack_.clear();          // 产生新编辑，原来的重做链就失效了
    typingMerge_ = mergeTyping;
}

void LineEdit::restoreSnapshot(const EditSnapshot& s) {
    text_ = s.text;
    const size_t lo = editableStart();
    const size_t hi = editableEnd();
    caret_ = std::clamp(s.caret, lo, hi);
    selBegin_ = std::clamp(s.selBegin, lo, hi);
    selEnd_ = std::clamp(s.selEnd, lo, hi);
    if (selBegin_ > selEnd_) std::swap(selBegin_, selEnd_);
    anchorByte_ = caret_;
    composition_.clear();
    compositionCursor_ = 0;
    typingMerge_ = false;        // 撤销/重做之后必须断开"连续输入"段，否则下一次打字会被合并进去
    afterTextEdit();
}

void LineEdit::afterTextEdit() {
    metricsDirty_ = true;
    ensureCaretVisible();
    resetBlink();
    update();
    textChanged.emit(text_);
}

void LineEdit::undo() {
    if (undoStack_.empty()) return;
    redoStack_.push_back(EditSnapshot{text_, caret_, selBegin_, selEnd_});
    if (redoStack_.size() > kUndoLimit) redoStack_.erase(redoStack_.begin());
    const EditSnapshot s = std::move(undoStack_.back());
    undoStack_.pop_back();
    restoreSnapshot(s);
}

void LineEdit::redo() {
    if (redoStack_.empty()) return;
    undoStack_.push_back(EditSnapshot{text_, caret_, selBegin_, selEnd_});
    if (undoStack_.size() > kUndoLimit) undoStack_.erase(undoStack_.begin());
    const EditSnapshot s = std::move(redoStack_.back());
    redoStack_.pop_back();
    restoreSnapshot(s);
}

void LineEdit::clearUndoHistory() {
    undoStack_.clear();
    redoStack_.clear();
    typingMerge_ = false;
}

void LineEdit::deleteSelection() {
    if (!hasSelection()) return;
    const size_t start = editableStart();
    const size_t limit = editableEnd();
    const size_t from = std::clamp(selBegin_, start, limit);
    const size_t to = std::clamp(selEnd_, start, limit);
    if (from >= to) return;
    pushUndoSnapshot(false);
    text_.erase(from, to - from);
    caret_ = from;
    anchorByte_ = caret_;
    selBegin_ = selEnd_ = caret_;
    metricsDirty_ = true;
    ensureCaretVisible();
    update();
    textChanged.emit(text_);
}

void LineEdit::backspace() {
    if (readOnly_) return;
    if (hasSelection()) {
        deleteSelection();
        return;
    }
    caret_ = clampEditable(caret_);
    const size_t start = editableStart();
    if (caret_ <= start) return;
    pushUndoSnapshot(false);
    const size_t from = std::max(prevBoundary(text_, caret_), start);
    text_.erase(from, caret_ - from);
    caret_ = from;
    anchorByte_ = caret_;
    selBegin_ = selEnd_ = caret_;
    metricsDirty_ = true;
    ensureCaretVisible();
    resetBlink();
    update();
    textChanged.emit(text_);
}

void LineEdit::deleteForward() {
    if (readOnly_) return;
    if (hasSelection()) {
        deleteSelection();
        return;
    }
    const size_t limit = editableEnd();
    caret_ = clampEditable(caret_);
    if (caret_ >= limit) return;
    const size_t to = std::min(nextBoundary(text_, caret_), limit);
    if (to <= caret_) return;
    pushUndoSnapshot(false);
    text_.erase(caret_, to - caret_);
    metricsDirty_ = true;
    ensureCaretVisible();
    resetBlink();
    update();
    textChanged.emit(text_);
}

void LineEdit::moveCaret(size_t byteIndex, bool extend) {
    if (extend && selBegin_ == selEnd_) anchorByte_ = clampEditable(caret_);
    caret_ = clampEditable(byteIndex);
    if (extend) {
        const size_t anchor = clampEditable(anchorByte_);
        anchorByte_ = anchor;
        selBegin_ = std::min(anchor, caret_);
        selEnd_ = std::max(anchor, caret_);
    } else {
        anchorByte_ = caret_;
        selBegin_ = selEnd_ = caret_;
    }
    ensureCaretVisible();
    resetBlink();
    update();
}

void LineEdit::moveBy(int dir, bool extend, bool byWord) {
    const size_t start = editableStart();
    const size_t limit = editableEnd();
    size_t target = std::clamp(caret_, start, limit);
    if (byWord && dir < 0) {
        size_t i = target;
        while (i > start) {  // 先跳过左侧的非词字符
            const size_t p = prevBoundary(text_, i);
            if (isWordChar(decodeOne(text_, p, utf8Len(static_cast<unsigned char>(text_[p]))))) break;
            i = p;
        }
        while (i > start) {  // 再吃掉一整段词
            const size_t p = prevBoundary(text_, i);
            if (!isWordChar(decodeOne(text_, p, utf8Len(static_cast<unsigned char>(text_[p]))))) break;
            i = p;
        }
        target = std::max(i, start);
    } else if (byWord) {
        size_t i = target;
        while (i < limit) {
            if (isWordChar(decodeOne(text_, i, utf8Len(static_cast<unsigned char>(text_[i]))))) break;
            i = nextBoundary(text_, i);
        }
        while (i < limit) {
            if (!isWordChar(decodeOne(text_, i, utf8Len(static_cast<unsigned char>(text_[i]))))) break;
            i = nextBoundary(text_, i);
        }
        target = std::min(i, limit);
    } else {
        target = dir < 0 ? prevBoundary(text_, target) : nextBoundary(text_, target);
        target = std::clamp(target, start, limit);
    }
    moveCaret(target, extend);
}

// ---------------------------------------------------------------- 绘制

Size LineEdit::sizeHint() const { return Size(dp(160), dp(theme().controlHeight)); }

Size LineEdit::minimumSizeHint() const { return Size(dp(60), dp(theme().controlHeight)); }

void LineEdit::notifyStyleChanged() {
    styleDirty_ = true;
    Widget::notifyStyleChanged();
}

const LineEditStyle& LineEdit::style() const {
    if (styleDirty_) {
        styleDirty_ = false;
        if (!hasStyle_) style_ = resolveLineEdit(theme());
    }
    return style_;
}

void LineEdit::paint(Canvas& c) {
    const LineEditStyle& s = style();
    const Rect r = rect();
    // Canvas 圆角参数是逻辑 dp，与 focusGlow 的 out.radius 共用同一逻辑值。
    const int radius = std::max(0, radiusOverride_ >= 0 ? radiusOverride_ : s.radius);
    const bool focused = hasFocus();

    // 只有输入框表面底色参与派生透明度；边框、文字、选区、光标保持原样。
    c.fillRoundRect(r, radius, c.deriveSurfaceFill(s.bg));
    const float emphasis = isEnabled() ? std::max(focus01_, hover01_ * .36f) : 0.f;
    const Color borderCol = detail::mix01(s.border, s.borderFocus, emphasis);
    // Canvas 的整数 strokeRoundRect 是内描边：直接传 r 才能让四边都贴着实心底色外沿，
    // 左/上与右/下保持对称，边框外不会再露出 1px 白色底。
    c.strokeRoundRect(r, radius, borderCol, visualStroke(c, s.borderWidth));

    // 左侧引导图标（纯视觉，不拦截输入）
    if (leadingIcon_ != IconId::None) {
        const int side = std::max(1, std::min(dp(15), r.h - dp(6)));
        const int ix = std::max(dp(4), (leftPadding() - side) / 2);
        paintIcon(c, leadingIcon_, Point(ix, r.y + (r.h - side) / 2), side,
                  isEnabled() ? s.placeholder : detail::mix01(s.placeholder, s.bg, 0.5f));
    }
    // 右侧清空按钮：有文本时出现，悬停时手型 + 圆形浅底
    if (clearButtonVisible()) {
        const Rect cr = clearButtonRect();
        if (clearLevel_ > 0.f) {
            const auto bg = theme().controlHover;
            c.fillRoundRect(cr, 9, bg.withAlpha(int(bg.a * clearLevel_)));   // 圆形浅底（逻辑半径 9dp = 18dp 边长的一半）
        }
        const int closeSize = std::max(1, std::min(dp(11), cr.h - dp(6)));
        paintIcon(c, IconId::Close,
                  Point(cr.x + (cr.w - closeSize) / 2, cr.y + (cr.h - closeSize) / 2), closeSize,
                  detail::mix01(s.placeholder, s.text, clearLevel_));
    }

    c.setFont(editFontSpec());

    const Rect area = textArea();
    if (area.w <= 0) return;

    refreshMetrics();
    const TextLayout& lay = metrics_.layout;
    const int lh = std::max(1, lineHeight());
    const int top = textTop(area);
    const bool composing = !composition_.empty();

    c.save();
    c.clipRect(area);
    c.translate(-scrollX_, wrap_ ? -scrollY_ : 0);

    if (text_.empty() && !composing) {
        c.drawText(Rect(area.x, r.y, area.w, r.h), placeholder_, s.placeholder, AlignLeft | AlignVCenter);
    } else {
        // 选区：直接用排版的逐行矩形，跨行/Wrap 都成立（不再自己按字节表拼）
        const MaskDots dots = maskDots();
        if (hasSelection() && !composing) {
            const int cpB = static_cast<int>(cpOfByte(selBegin_));
            const int cpE = static_cast<int>(cpOfByte(selEnd_));
            if (dots.active) {
                // 圆点模式的选区按同一个节拍铺格子，宽度与点距一致，不会出现
                // "蓝色块比圆点窄一截"的错位；高度仍只认一个口径：行盒高度。
                const Rect cr = caretRect(lay, 0);
                const int h = std::max(1, cr.h > 0 ? cr.h : lh);
                for (int cp = cpB; cp < cpE && cp < dots.count; ++cp) {
                    const int x = dots.origin + dots.pitch * cp;
                    c.fillRect(Rect(area.x + x, top + cr.y, std::max(1, dots.pitch), h), s.selection);
                }
            } else {
                for (const Rect& sr : selectionRects(lay, cpB, cpE)) {
                    // 选区高度只认一个口径：行盒高度（= caretRect 返回的高度，也是 sr.h）。
                    // 不按控件高度铺，也不做上下内缩——单行、Wrap 多行、单元格内联编辑
                    // 因此与插入光标严格等高，多行之间也没有缝隙。
                    c.fillRect(Rect(area.x + sr.x, top + sr.y, std::max(1, sr.w), std::max(1, sr.h)), s.selection);
                }
            }
        }

        // 文本：一次交给渲染端排（同一个 layoutText，和上面的度量表口径完全一致）
        if (!lay.lines.empty()) {
            // 密码模式画实心圆点，而不是让字体去渲染 "*"：星号在多数字体里偏高、
            // 也不是圆的，观感很差。点径与点距来自 maskDots()，和光标、选区、命中同一口径。
            // 组合串（输入法）是明文插在掩码串中间的，此时回退到按掩码字符绘制。
            if (!dots.active) {
                int flags = AlignLeft | AlignTop;
                if (wrap_) flags |= TextWordWrap;
                const int drawH = std::max(lay.height, lh);
                c.drawText(Rect(area.x, top, area.w, drawH), displayText(), s.text, flags);
            } else {
                const Rect cr = caretRect(lay, 0);
                const int cy = top + cr.y + std::max(cr.h, lh) / 2;
                for (int cp = 0; cp < dots.count; ++cp) {
                    const int cx = area.x + dotCenterX(dots, cp);
                    c.fillEllipse(Rect(cx - dots.diameter / 2, cy - dots.diameter / 2, dots.diameter,
                                       dots.diameter), s.text);
                }
            }
        }

        // 输入法组合串：下划线只画在它自己那一行
        if (composing) {
            const int l = lineOf(selBegin_);
            const int x0 = xAtByte(selBegin_);
            const int x1 = xAtByte(selBegin_ + composition_.size());
            c.fillRect(Rect(area.x + x0, top + l * lh + lh - dp(3), std::max(1, x1 - x0), dp(1)),
                       s.borderFocus);
        }
    }

    // 插入光标：位置来自 caretRect（横排是竖线，高度 = 行高）。
    // 组合期间也画：光标可能被输入法放在候选串中间，用户要能看见它在哪。
    // 注意不能放在 text_ 非空的分支里：空文本走占位符分支，双击编辑空单元格时就看不到光标了。
    if (focused && (blink_ || composing)) {
        const Rect cr = caretRect(lay, static_cast<int>(displayCaretCp()));
        const int caretH = std::max(dp(10), cr.h > 0 ? cr.h : lh);
        // 横坐标认 xAtByte（圆点模式按节拍、正常模式按排版），与文本/选区/命中同源。
        c.fillRect(Rect(area.x + xAtByte(displayCaret()), top + cr.y, std::max(1, cr.w), caretH), s.caret);
    }
    c.restore();
}

// ---------------------------------------------------------------- 输入法

size_t LineEdit::textOffsetAt(Point point) {
    const Rect wr = windowRect(), area = textArea();
    return clampEditable(byteAtPoint(point.x - wr.x - area.x + scrollX_, contentY(point.y - wr.y, area)));
}

Rect LineEdit::textPositionRect(size_t byte) const {
    const Rect wr = windowRect(), area = textArea();
    refreshMetrics();
    const size_t clamped = clampEditable(byte);
    const Rect cr = caretRect(metrics_.layout, static_cast<int>(cpOfByte(clamped)));
    // 横坐标和绘制/光标同源（圆点模式按节拍），高度仍取行盒。
    return Rect(wr.x + area.x + xAtByte(clamped) - scrollX_, wr.y + textTop(area) + cr.y - (wrap_ ? scrollY_ : 0),
                std::max(1, dp(1)), std::max(dp(10), cr.h > 0 ? cr.h : lineHeight()));
}

Rect LineEdit::inputMethodRect() const {
    if (!hasFocus()) return Rect();
    const Rect wr = windowRect();
    const Rect area = textArea();
    refreshMetrics();
    const Rect cr = caretRect(metrics_.layout, static_cast<int>(displayCaretCp()));
    const int top = textTop(area);
    const int cx = area.x + cr.x - scrollX_;
    const int h = std::max(dp(10), cr.h > 0 ? cr.h : lineHeight());
    const int cy = top + cr.y - (wrap_ ? scrollY_ : 0);
    return Rect(wr.x + cx, wr.y + cy, std::max(1, cr.w > 0 ? cr.w : dp(1)), h);
}

void LineEdit::compositionEvent(const std::string& preedit, bool commit) {
    if (readOnly_) return;
    if (commit && !preedit.empty()) {
        composition_.clear();
        compositionCursor_ = 0;
        metricsDirty_ = true;
        replaceSelection(preedit, true);
        return;
    }
    if (composition_ == preedit) return;
    composition_ = preedit;
    // 新组合串默认光标在串尾；随后如果平台给了 GCS_CURSORPOS，会再纠正到串内位置
    compositionCursor_ = nui::utf16Length(composition_);
    metricsDirty_ = true;
    ensureCaretVisible();
    resetBlink();
    update();
}

void LineEdit::compositionCursorEvent(int utf16Offset) {
    if (readOnly_ || composition_.empty() || utf16Offset < 0) return;
    setCompositionCursor(static_cast<size_t>(utf16Offset));
}

void LineEdit::replaceSelectionFromPlatform(const std::string& text) {
    if (readOnly_) return;
    replaceSelection(text, false);
}

void LineEdit::setSelectionUtf16(size_t start, size_t end) {
    const size_t a = nui::utf16ToUtf8Byte(text_, start);
    const size_t b = nui::utf16ToUtf8Byte(text_, end);
    selectRange(a, b);
    if (a > b) {
        caret_ = selBegin_;
        anchorByte_ = selEnd_;
        ensureCaretVisible();
    }
}

// ---------------------------------------------------------------- 事件

bool LineEdit::mousePressEvent(MouseEvent& e) {
    if (e.button() != MouseButton::Left) return false;
    if (!rect().contains(e.pos())) return false;
    setFocus();
    // 点中清空按钮：清空文本（走 setText，textChanged 照常发），不移动光标/不起选区
    if (clearButtonVisible() && clearButtonRect().contains(e.pos())) {
        clearHover_ = false;
        anim::stopTransition(this, &clearLevel_);
        clearLevel_ = 0.f;
        setCursor(CursorShape::IBeam);
        setText("");
        e.accept();
        return true;
    }
    const Rect area = textArea();
    caret_ = clampEditable(byteAtPoint(e.pos().x - area.x + scrollX_, contentY(e.pos().y, area)));
    if ((e.modifiers() & ShiftModifier) != 0) {
        anchorByte_ = clampEditable(anchorByte_);
        selBegin_ = std::min(anchorByte_, caret_);
        selEnd_ = std::max(anchorByte_, caret_);
    } else {
        anchorByte_ = caret_;
        selBegin_ = selEnd_ = caret_;
    }
    dragging_ = true;
    if (window()) window()->setMouseGrab(this);
    ensureCaretVisible();
    resetBlink();
    update();
    e.accept();
    return true;
}

bool LineEdit::mouseReleaseEvent(MouseEvent& e) {
    if (!dragging_) return false;
    dragging_ = false;
    if (window() && window()->mouseGrab() == this) window()->setMouseGrab(nullptr);
    e.accept();
    return true;
}

bool LineEdit::mouseMoveEvent(MouseEvent& e) {
    // 悬停到清空按钮上换成手型光标并给按钮加浅底
    const bool over = clearButtonVisible() && clearButtonRect().contains(e.pos());
    if (over != clearHover_) {
        clearHover_ = over;
        detail::animate01(this, clearLevel_, over, style().focus);
        setCursor(over ? CursorShape::Hand : CursorShape::IBeam);
        update();
    }
    if (!dragging_) return false;
    const Rect area = textArea();
    const size_t at = clampEditable(byteAtPoint(e.pos().x - area.x + scrollX_, contentY(e.pos().y, area)));
    if (at != caret_) {
        caret_ = at;
        anchorByte_ = clampEditable(anchorByte_);
        selBegin_ = std::min(anchorByte_, caret_);
        selEnd_ = std::max(anchorByte_, caret_);
        ensureCaretVisible();
        resetBlink();
        update();
    }
    e.accept();
    return true;
}

bool LineEdit::mouseDoubleClickEvent(MouseEvent& e) {
    if (e.button() != MouseButton::Left) return false;
    const Rect area = textArea();
    const size_t start = editableStart();
    const size_t limit = editableEnd();
    const size_t at = clampEditable(byteAtPoint(e.pos().x - area.x + scrollX_, contentY(e.pos().y, area)));
    size_t a = at;
    size_t b = at;
    while (a > start) {
        const size_t p = prevBoundary(text_, a);
        if (!isWordChar(decodeOne(text_, p, utf8Len(static_cast<unsigned char>(text_[p]))))) break;
        a = p;
    }
    while (b < limit) {
        if (!isWordChar(decodeOne(text_, b, utf8Len(static_cast<unsigned char>(text_[b]))))) break;
        b = nextBoundary(text_, b);
    }
    b = std::min(b, limit);
    selBegin_ = a;
    selEnd_ = b;
    caret_ = b;
    anchorByte_ = a;
    update();
    e.accept();
    return true;
}

bool LineEdit::charInputEvent(KeyEvent& e) {
    if (readOnly_ || e.text().empty()) return false;
    for (char ch : e.text()) {  // 控制字符不当文本插入
        const unsigned char u = static_cast<unsigned char>(ch);
        if (u < 0x20 || u == 0x7F) return false;
    }
    insertText(e.text());
    e.accept();
    return true;
}

bool LineEdit::keyPressEvent(KeyEvent& e) {
    const bool shift = (e.modifiers() & ShiftModifier) != 0;
    const bool ctrl = (e.modifiers() & ControlModifier) != 0;

    switch (e.key()) {
    case Key_Left:
        moveBy(-1, shift, ctrl);
        e.accept();
        return true;
    case Key_Right:
        moveBy(1, shift, ctrl);
        e.accept();
        return true;
    case Key_Up:
        if (!wrap_) break;
        moveLine(-1, shift);
        e.accept();
        return true;
    case Key_Down:
        if (!wrap_) break;
        moveLine(1, shift);
        e.accept();
        return true;
    case Key_Home: {
        if (wrap_ && composition_.empty()) {
            moveCaret(lineStartByte(lineOf(caret_)), shift);   // 行首，不是全文首
        } else {
            moveCaret(0, shift);
        }
        e.accept();
        return true;
    }
    case Key_End: {
        if (wrap_ && composition_.empty()) {
            moveCaret(lineEndByte(lineOf(caret_)), shift);     // 行尾
        } else {
            moveCaret(text_.size(), shift);
        }
        e.accept();
        return true;
    }
    case Key_Backspace:
        backspace();
        e.accept();
        return true;
    case Key_Delete:
        deleteForward();
        e.accept();
        return true;
    case Key_Return:
        returnPressed.emit();
        e.accept();
        return true;
    default:
        break;
    }

    if (ctrl) {
        switch (e.key()) {
        case 'A':
            selectAll();
            e.accept();
            return true;
        case 'C':
            if (hasSelection()) detail::platformClipboardSetText(selectedText());
            e.accept();
            return true;
        case 'X':
            if (hasSelection() && !readOnly_) {
                detail::platformClipboardSetText(selectedText());
                deleteSelection();
            }
            e.accept();
            return true;
        case 'V':
            if (!readOnly_) insertText(detail::platformClipboardText(), false);  // 粘贴独立成一条，不并进打字段
            e.accept();
            return true;
        case 'Z':
            if (shift) redo(); else undo();
            e.accept();
            return true;
        case 'Y':
            redo();
            e.accept();
            return true;
        default:
            break;
        }
    }
    return false;
}

bool LineEdit::focusGlow(FocusGlowSpec& out) const {
    const float strength = std::max(focus01_, hover01_ * .36f);
    if (!isVisible() || !isEnabled() || strength <= 0.001f) return false;
    const LineEditStyle& s = style();
    if (s.borderFocus.a <= 0) return false;
    out.rect = rect();
    out.radius = radiusOverride_ >= 0 ? radiusOverride_ : s.radius;
    out.color = s.borderFocus;
    out.strength = strength;
    return true;
}

void LineEdit::enterEvent() {
    detail::animate01(this, hover01_, true, style().focus);
    update();
}

void LineEdit::leaveEvent() {
    if (clearHover_) {
        clearHover_ = false;
        detail::animate01(this, clearLevel_, false, style().focus);
        setCursor(CursorShape::IBeam);
    }
    detail::animate01(this, hover01_, false, style().focus);
    update();
}

void LineEdit::focusInEvent() {
    metricsDirty_ = true;
    detail::animate01(this, focus01_, true, style().focus);
    startBlink();
    update();
}

void LineEdit::focusOutEvent() {
    detail::animate01(this, focus01_, false, style().focus);
    stopBlink();
    blink_ = false;
    composition_.clear();
    compositionCursor_ = 0;
    metricsDirty_ = true;
    update();
}

} // namespace nui

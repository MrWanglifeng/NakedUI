#include "nakedui/widgets/plaintextedit.h"

#include "nakedui/core/color_util.h"
#include "nakedui/core/visual.h"

#include "../motion_util.h"
#include "platform/platform.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace nui {

namespace {

int utf8Len(unsigned char c) {
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    if ((c & 0xF8) == 0xF0) return 4;
    return 1;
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

// \r\n 与孤立 \r 一律归一成 \n：Win32 剪贴板里两种都有，混进来会让行模型对不上
std::string normalizeNewlines(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\r') {
            out.push_back('\n');
            if (i + 1 < s.size() && s[i + 1] == '\n') ++i;
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

// "" -> 一个空行；"a\n" -> ["a", ""]（尾部换行意味着末尾还有一个空行）
std::vector<std::string> splitLines(const std::string& s) {
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        const size_t nl = s.find('\n', start);
        if (nl == std::string::npos) {
            out.push_back(s.substr(start));
            break;
        }
        out.push_back(s.substr(start, nl - start));
        start = nl + 1;
    }
    if (out.empty()) out.emplace_back();
    return out;
}

int cpCount(const std::string& s, size_t from, size_t to) {
    int n = 0;
    size_t i = std::min(from, s.size());
    to = std::min(to, s.size());
    while (i < to) {
        i = nextBoundary(s, i);
        ++n;
    }
    return n;
}

} // namespace

PlainTextEdit::PlainTextEdit(Widget* parent) : Widget(parent) { setCursor(CursorShape::IBeam); }

PlainTextEdit::~PlainTextEdit() { stopBlink(); }

// ---------------------------------------------------------------- 文档基础

int PlainTextEdit::lineLen(int line) const {
    if (line < 0 || line >= totalLines()) return 0;
    return static_cast<int>(lines_[static_cast<size_t>(line)].size());
}

bool PlainTextEdit::validPos(const Pos& p) const {
    return p.line >= 0 && p.line < totalLines() && p.col >= 0 && p.col <= lineLen(p.line);
}

PlainTextEdit::Pos PlainTextEdit::normPos(Pos p) const {
    p.line = std::clamp(p.line, 0, std::max(0, lastLine()));
    p.col = std::clamp(p.col, 0, lineLen(p.line));
    return p;
}

int PlainTextEdit::cmpPos(const Pos& a, const Pos& b) {
    if (a.line != b.line) return a.line < b.line ? -1 : 1;
    if (a.col != b.col) return a.col < b.col ? -1 : 1;
    return 0;
}

PlainTextEdit::Pos PlainTextEdit::selBegin() const {
    return cmpPos(caret_, anchor_) <= 0 ? caret_ : anchor_;
}

PlainTextEdit::Pos PlainTextEdit::selEnd() const {
    return cmpPos(caret_, anchor_) <= 0 ? anchor_ : caret_;
}

int PlainTextEdit::byteOf(const Pos& p) const {
    const Pos q = normPos(p);
    return lineStart_[static_cast<size_t>(q.line)] + q.col;
}

int PlainTextEdit::byteLength() const {
    // lineStart_[n] 把最后一行的"虚拟换行"也算进去了，真实字节数比它少 1
    if (lineStart_.empty()) return 0;
    return std::max(0, lineStart_.back() - 1);
}

PlainTextEdit::Pos PlainTextEdit::posOfByte(int offset) const {
    const int total = byteLength();
    offset = std::clamp(offset, 0, total);
    const int n = totalLines();
    int lo = 0;
    int hi = n - 1;
    while (lo < hi) {
        const int mid = (lo + hi + 1) / 2;
        if (lineStart_[static_cast<size_t>(mid)] <= offset) {
            lo = mid;
        } else {
            hi = mid - 1;
        }
    }
    Pos p{lo, offset - lineStart_[static_cast<size_t>(lo)]};
    if (p.col > lineLen(lo)) p.col = lineLen(lo);
    // 落在码点中间就退到起点：对外位置永远在码点边界上
    const std::string& line = lines_[static_cast<size_t>(lo)];
    while (p.col > 0 && p.col < static_cast<int>(line.size()) &&
           (static_cast<unsigned char>(line[static_cast<size_t>(p.col)]) & 0xC0) == 0x80) {
        --p.col;
    }
    return p;
}

PlainTextEdit::Pos PlainTextEdit::endOf(const Pos& at, const std::string& text) const {
    Pos p = at;
    size_t start = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\n') {
            ++p.line;
            p.col = 0;
            start = i + 1;
        }
    }
    p.col += static_cast<int>(text.size() - start);
    return p;
}

void PlainTextEdit::rebuildOffsets(int fromLine) {
    const int n = totalLines();
    lineStart_.resize(static_cast<size_t>(n) + 1);
    lineStart_[0] = 0;
    for (int i = std::max(0, fromLine); i < n; ++i) {
        lineStart_[static_cast<size_t>(i) + 1] =
            lineStart_[static_cast<size_t>(i)] + static_cast<int>(lines_[static_cast<size_t>(i)].size()) + 1;
    }
}

void PlainTextEdit::afterEdit(int fromLine) {
    fromLine = std::clamp(fromLine, 0, std::max(0, lastLine()));
    rebuildOffsets(fromLine);
    const int n = totalLines();
    rows_.resize(static_cast<size_t>(n), -1);
    rowPrefix_.resize(static_cast<size_t>(n) + 1, 0);
    invalidateRowsFrom(fromLine);
}

void PlainTextEdit::invalidateRowsFrom(int line) {
    for (int i = std::max(0, line); i < totalLines(); ++i) rows_[static_cast<size_t>(i)] = -1;
    rowDirtyFrom_ = std::min(rowDirtyFrom_, std::max(0, line));
}

// 唯一的底层改写入口。撤销/重做只靠它做逆操作，边界逻辑只有这一份。
void PlainTextEdit::replaceRange(Pos a, Pos b, const std::string& text) {
    a = normPos(a);
    b = normPos(b);
    if (cmpPos(a, b) > 0) std::swap(a, b);
    if (cmpPos(a, b) == 0 && text.empty()) return;

    if (a.line == b.line) {
        lines_[static_cast<size_t>(a.line)].erase(static_cast<size_t>(a.col), static_cast<size_t>(b.col - a.col));
    } else {
        std::string& first = lines_[static_cast<size_t>(a.line)];
        first.erase(static_cast<size_t>(a.col));
        first += lines_[static_cast<size_t>(b.line)].substr(static_cast<size_t>(b.col));
        lines_.erase(lines_.begin() + a.line + 1, lines_.begin() + b.line + 1);
    }

    if (!text.empty()) {
        size_t start = 0;
        int line = a.line;
        int col = a.col;
        while (true) {
            const size_t nl = text.find('\n', start);
            const std::string seg =
                text.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
            std::string& cur = lines_[static_cast<size_t>(line)];
            cur.insert(static_cast<size_t>(col), seg);
            if (nl == std::string::npos) break;
            // 在当前行断开：断点之后的内容顺延成下一行
            const std::string tail = cur.substr(static_cast<size_t>(col + seg.size()));
            cur.erase(static_cast<size_t>(col + seg.size()));
            lines_.insert(lines_.begin() + line + 1, tail);
            ++line;
            col = 0;
            start = nl + 1;
        }
    }

    afterEdit(a.line);
}

// 选区里被吃掉的那段原文（撤销要用）。跨行时把中间行整段带上。
std::string PlainTextEdit::removedBetween(const std::vector<std::string>& lines, const Pos& b, const Pos& e) {
    if (b.line == e.line) {
        if (b.line < 0 || b.line >= static_cast<int>(lines.size())) return std::string();
        const std::string& l = lines[static_cast<size_t>(b.line)];
        return l.substr(static_cast<size_t>(b.col), static_cast<size_t>(std::max(0, e.col - b.col)));
    }
    std::string out;
    if (b.line >= 0 && b.line < static_cast<int>(lines.size()))
        out += lines[static_cast<size_t>(b.line)].substr(static_cast<size_t>(b.col));
    for (int i = b.line + 1; i < e.line; ++i) {
        out.push_back('\n');
        if (i >= 0 && i < static_cast<int>(lines.size())) out += lines[static_cast<size_t>(i)];
    }
    out.push_back('\n');
    if (e.line >= 0 && e.line < static_cast<int>(lines.size()))
        out += lines[static_cast<size_t>(e.line)].substr(0, static_cast<size_t>(e.col));
    return out;
}

// ---------------------------------------------------------------- 文本 API

std::string PlainTextEdit::plainText() const {
    size_t total = 0;
    for (const std::string& l : lines_) total += l.size() + 1;
    std::string out;
    out.reserve(total);
    for (size_t i = 0; i < lines_.size(); ++i) {
        if (i != 0) out.push_back('\n');
        out += lines_[i];
    }
    return out;
}

void PlainTextEdit::setPlainText(const std::string& text) {
    lines_ = splitLines(normalizeNewlines(text));
    lineStart_.assign(lines_.size() + 1, 0);
    rows_.assign(lines_.size(), -1);
    rowPrefix_.assign(lines_.size() + 1, 0);
    rowDirtyFrom_ = 0;
    rebuildOffsets(0);

    caret_ = Pos{0, 0};
    anchor_ = caret_;
    composition_.clear();
    compositionCursor_ = 0;
    scrollX_ = 0;
    scrollY_ = 0;
    widestSeen_ = 0;
    undo_.clear();
    redo_.clear();
    typingMerge_ = false;

    update();
    notifyCaretMoved();
    emitChanged();
}

void PlainTextEdit::insertPlainText(const std::string& text) {
    if (readOnly_ || text.empty()) return;
    replaceSelectionWith(normalizeNewlines(text), false);
}

void PlainTextEdit::appendPlainText(const std::string& text) {
    const std::string t = normalizeNewlines(text);
    if (t.empty()) return;
    const bool stick = cursorPosition() == byteLength();

    Pos at{lastLine(), lineLen(lastLine())};
    const std::string ins = lines_.back().empty() ? t : ("\n" + t);

    Edit ed;
    ed.at = at;
    ed.inserted = ins;
    ed.caretBefore = caret_;
    ed.anchorBefore = anchor_;

    replaceRange(at, at, ins);
    Pos after = normPos(endOf(at, ins));
    ed.caretAfter = after;
    ed.anchorAfter = after;
    ed.typing = false;

    if (stick) {
        caret_ = after;
        anchor_ = after;
    } else {
        caret_ = normPos(caret_);
        anchor_ = normPos(anchor_);
    }
    pushEdit(ed);

    if (stick) scrollToBottom();
    resetBlink();
    update();
    notifyCaretMoved();
    emitChanged();
}

void PlainTextEdit::clear() { setPlainText(std::string()); }

void PlainTextEdit::setMaxLength(int bytes) {
    maxLength_ = std::max(0, bytes);
    if (maxLength_ > 0 && byteLength() > maxLength_) {
        // 超出的部分直接砍掉，光标夹回到新末尾
        Pos p = posOfByte(maxLength_);
        Edit ed;
        ed.at = p;
        ed.removed = plainText().substr(static_cast<size_t>(maxLength_));
        ed.caretBefore = caret_;
        ed.anchorBefore = anchor_;
        replaceRange(p, Pos{lastLine(), lineLen(lastLine())}, std::string());
        ed.caretAfter = p;
        ed.anchorAfter = p;
        ed.typing = false;
        caret_ = anchor_ = p;
        pushEdit(ed);
        update();
        notifyCaretMoved();
        emitChanged();
    }
}

void PlainTextEdit::setReadOnly(bool on) {
    if (readOnly_ == on) return;
    readOnly_ = on;
    if (readOnly_) {
        composition_.clear();
        compositionCursor_ = 0;
    }
    update();
}

void PlainTextEdit::setWordWrap(bool on) {
    if (wrap_ == on) return;
    wrap_ = on;
    scrollX_ = 0;
    rowDirtyFrom_ = 0;
    invalidateRowsFrom(0);
    ensureCursorVisible();
    update();
}

void PlainTextEdit::setTabWidth(int spaces) {
    spaces = std::clamp(spaces, 1, 16);
    if (spaces == tabWidth_) return;
    tabWidth_ = spaces;
    update();
}

void PlainTextEdit::setLineNumbersVisible(bool on) {
    if (lineNumbers_ == on) return;
    lineNumbers_ = on;
    invalidateRowsFrom(0);   // 文本区宽度变了，软换行的断点重排
    ensureCursorVisible();
    update();
}

void PlainTextEdit::setPlaceholder(std::string s) {
    placeholder_ = std::move(s);
    update();
}

// ---------------------------------------------------------------- 光标 / 选区

int PlainTextEdit::cursorPosition() const { return byteOf(caret_); }

void PlainTextEdit::setCursorPosition(int byteOffset) {
    setCaretPos(posOfByte(byteOffset), false);
}

int PlainTextEdit::selectionStart() const { return byteOf(selBegin()); }
int PlainTextEdit::selectionEnd() const { return byteOf(selEnd()); }

void PlainTextEdit::replaceSelectionFromPlatform(const std::string& text) {
    if (readOnly_) return;
    replaceSelectionWith(normalizeNewlines(text), false);
}

void PlainTextEdit::setSelectionUtf16(size_t start, size_t end) {
    const std::string text = plainText();
    anchor_ = posOfByte(static_cast<int>(nui::utf16ToUtf8Byte(text, start)));
    setCaretPos(posOfByte(static_cast<int>(nui::utf16ToUtf8Byte(text, end))), true);
}
bool PlainTextEdit::hasSelection() const { return cmpPos(caret_, anchor_) != 0; }

std::string PlainTextEdit::selectedText() const {
    const Pos b = selBegin();
    const Pos e = selEnd();
    return removedBetween(lines_, b, e);
}

void PlainTextEdit::selectAll() {
    anchor_ = Pos{0, 0};
    caret_ = Pos{lastLine(), lineLen(lastLine())};
    breakTypingMerge();
    update();
    notifyCaretMoved();
}

void PlainTextEdit::clearSelection() {
    anchor_ = caret_;
    breakTypingMerge();
    update();
    notifyCaretMoved();
}

void PlainTextEdit::selectRange(int fromByte, int toByte) {
    const Pos a = posOfByte(std::min(fromByte, toByte));
    const Pos b = posOfByte(std::max(fromByte, toByte));
    anchor_ = a;
    caret_ = b;
    breakTypingMerge();
    ensureVisiblePos(caret_);
    resetBlink();
    update();
    notifyCaretMoved();
}

void PlainTextEdit::selectLine(int line) {
    line = std::clamp(line, 0, std::max(0, lastLine()));
    anchor_ = Pos{line, 0};
    caret_ = Pos{line, lineLen(line)};
    // 连行尾换行一起选：粘出去还是整行
    if (line + 1 < totalLines()) caret_ = Pos{line + 1, 0};
    breakTypingMerge();
    ensureVisiblePos(anchor_);
    resetBlink();
    update();
    notifyCaretMoved();
}

void PlainTextEdit::setCaretPos(Pos p, bool extendSelection) {
    p = normPos(p);
    if (extendSelection) {
        if (cmpPos(caret_, anchor_) == 0) anchor_ = caret_;
        caret_ = p;
    } else {
        caret_ = p;
        anchor_ = p;
    }
    breakTypingMerge();
    ensureVisiblePos(caret_);
    resetBlink();
    update();
    notifyCaretMoved();
}

// ---------------------------------------------------------------- 编辑

void PlainTextEdit::replaceSelectionWith(const std::string& text, bool typing) {
    if (readOnly_) return;
    const Pos b = selBegin();
    const Pos e = selEnd();
    if (cmpPos(b, e) == 0 && text.empty()) return;

    std::string ins = text;
    if (maxLength_ > 0) {
        const int removedBytes = byteOf(e) - byteOf(b);
        const int room = maxLength_ - (byteLength() - removedBytes);
        if (room <= 0) {
            ins.clear();
        } else if (static_cast<int>(ins.size()) > room) {
            int cut = room;
            while (cut > 0 && (static_cast<unsigned char>(ins[static_cast<size_t>(cut)]) & 0xC0) == 0x80) --cut;
            ins.resize(static_cast<size_t>(cut));
        }
        if (ins.empty() && cmpPos(b, e) == 0) return;
    }

    Edit ed;
    ed.at = b;
    ed.removed = removedBetween(lines_, b, e);
    ed.inserted = ins;
    ed.caretBefore = caret_;
    ed.anchorBefore = anchor_;
    ed.typing = typing;

    replaceRange(b, e, ins);
    const Pos after = normPos(endOf(b, ins));
    caret_ = after;
    anchor_ = after;
    ed.caretAfter = after;
    ed.anchorAfter = after;
    pushEdit(ed);

    ensureVisiblePos(caret_);
    resetBlink();
    update();
    notifyCaretMoved();
    emitChanged();
}

void PlainTextEdit::pushEdit(const Edit& e) {
    if (typingMerge_ && e.typing && !undo_.empty()) {
        Edit& last = undo_.back();
        if (last.typing) {
            // 连续打字：上一条的插入末尾正好是这一条的插入点
            if (last.removed.empty() && e.removed.empty() &&
                cmpPos(endOf(last.at, last.inserted), e.at) == 0) {
                last.inserted += e.inserted;
                last.caretAfter = e.caretAfter;
                last.anchorAfter = e.anchorAfter;
                redo_.clear();
                return;
            }
            // 连续退格：这一条把上一条的删除区往左接了一截
            if (last.inserted.empty() && !last.removed.empty() && e.inserted.empty() && !e.removed.empty() &&
                cmpPos(endOf(e.at, e.removed), last.at) == 0) {
                last.at = e.at;
                last.removed = e.removed + last.removed;
                last.caretBefore = e.caretBefore;
                last.anchorBefore = e.anchorBefore;
                last.caretAfter = e.caretAfter;
                last.anchorAfter = e.anchorAfter;
                redo_.clear();
                return;
            }
        }
    }
    undo_.push_back(e);
    if (undo_.size() > kUndoLimit) undo_.erase(undo_.begin());
    redo_.clear();
    typingMerge_ = e.typing;
}

void PlainTextEdit::insertText(const std::string& text, bool typing) {
    if (readOnly_ || text.empty()) return;
    std::string s = text;
    for (char& ch : s) {
        if (ch == '\r') ch = '\n';
    }
    replaceSelectionWith(s, typing);
}

void PlainTextEdit::backspace() {
    if (readOnly_) return;
    if (hasSelection()) {
        deleteSelection();
        return;
    }
    const Pos c = caret_;
    if (c.line == 0 && c.col == 0) return;
    Pos from;
    if (c.col > 0) {
        const std::string& line = lines_[static_cast<size_t>(c.line)];
        from = Pos{c.line, static_cast<int>(prevBoundary(line, static_cast<size_t>(c.col)))};
    } else {
        from = Pos{c.line - 1, lineLen(c.line - 1)};
    }

    Edit ed;
    ed.at = from;
    ed.removed = removedBetween(lines_, from, c);
    ed.caretBefore = caret_;
    ed.anchorBefore = anchor_;
    ed.typing = true;

    replaceRange(from, c, std::string());
    caret_ = normPos(from);
    anchor_ = caret_;
    ed.caretAfter = caret_;
    ed.anchorAfter = anchor_;
    pushEdit(ed);

    ensureVisiblePos(caret_);
    resetBlink();
    update();
    notifyCaretMoved();
    emitChanged();
}

void PlainTextEdit::deleteForward() {
    if (readOnly_) return;
    if (hasSelection()) {
        deleteSelection();
        return;
    }
    const Pos c = caret_;
    Pos to;
    if (c.col < lineLen(c.line)) {
        const std::string& line = lines_[static_cast<size_t>(c.line)];
        to = Pos{c.line, static_cast<int>(nextBoundary(line, static_cast<size_t>(c.col)))};
    } else if (c.line + 1 < totalLines()) {
        to = Pos{c.line + 1, 0};
    } else {
        return;
    }

    Edit ed;
    ed.at = c;
    ed.removed = removedBetween(lines_, c, to);
    ed.caretBefore = caret_;
    ed.anchorBefore = anchor_;
    ed.typing = true;

    replaceRange(c, to, std::string());
    caret_ = normPos(c);
    anchor_ = caret_;
    ed.caretAfter = caret_;
    ed.anchorAfter = anchor_;
    pushEdit(ed);

    ensureVisiblePos(caret_);
    resetBlink();
    update();
    notifyCaretMoved();
    emitChanged();
}

void PlainTextEdit::insertNewline() { replaceSelectionWith("\n", false); }

void PlainTextEdit::insertTab(bool shift) {
    if (readOnly_) return;
    if (shift) {
        // 反缩进：吃掉行首最多 tabWidth 个空格（只吃空格，不碰别的字符）
        const std::string& line = lines_[static_cast<size_t>(caret_.line)];
        int lead = 0;
        while (lead < static_cast<int>(line.size()) && line[static_cast<size_t>(lead)] == ' ') ++lead;
        if (lead <= 0) return;
        const int n = std::min(tabWidth_, lead);
        const int keep = std::max(0, caret_.col - n);
        const int lineNo = caret_.line;
        selectRange(byteOf(Pos{lineNo, 0}), byteOf(Pos{lineNo, n}));
        deleteSelection();
        setCaretPos(Pos{lineNo, keep}, false);
        return;
    }
    // 缩进：补到下一个制表位（按码点列数算，中文占一列）
    const int col = cpCount(lines_[static_cast<size_t>(caret_.line)], 0,
                            static_cast<size_t>(caret_.col));
    const int spaces = tabWidth_ - (col % tabWidth_);
    replaceSelectionWith(std::string(static_cast<size_t>(spaces), ' '), true);
}

void PlainTextEdit::deleteSelection() {
    if (readOnly_ || !hasSelection()) return;
    replaceSelectionWith(std::string(), false);
}

void PlainTextEdit::cut() {
    if (readOnly_ || !hasSelection()) return;
    detail::platformClipboardSetText(selectedText());
    deleteSelection();
}

void PlainTextEdit::copy() {
    if (!hasSelection()) return;
    detail::platformClipboardSetText(selectedText());
}

void PlainTextEdit::paste() {
    if (readOnly_) return;
    const std::string t = detail::platformClipboardText();
    if (t.empty()) return;
    replaceSelectionWith(normalizeNewlines(t), false);
}

// ---------------------------------------------------------------- 撤销 / 重做

void PlainTextEdit::undo() {
    if (undo_.empty()) return;
    Edit e = undo_.back();
    undo_.pop_back();

    replaceRange(e.at, endOf(e.at, e.inserted), e.removed);
    caret_ = normPos(e.caretBefore);
    anchor_ = normPos(e.anchorBefore);
    redo_.push_back(e);
    typingMerge_ = false;

    ensureVisiblePos(caret_, true);
    resetBlink();
    update();
    notifyCaretMoved();
    emitChanged();
}

void PlainTextEdit::redo() {
    if (redo_.empty()) return;
    Edit e = redo_.back();
    redo_.pop_back();

    replaceRange(e.at, endOf(e.at, e.removed), e.inserted);
    caret_ = normPos(e.caretAfter);
    anchor_ = normPos(e.anchorAfter);
    undo_.push_back(e);
    typingMerge_ = false;

    ensureVisiblePos(caret_, true);
    resetBlink();
    update();
    notifyCaretMoved();
    emitChanged();
}

void PlainTextEdit::clearUndoHistory() {
    undo_.clear();
    redo_.clear();
    typingMerge_ = false;
}

// ---------------------------------------------------------------- 排版与几何

FontSpec PlainTextEdit::editFontSpec() const {
    FontSpec spec;
    spec.family = theme().fontFamily;
    spec.pointSize = style().fontPt;
    return spec;
}

int PlainTextEdit::lineHeight() const {
    const Font f(editFontSpec(), scaleFactor());
    return f.valid() ? std::max(1, f.lineHeight()) : dp(16);
}

int PlainTextEdit::innerPadding() const { return dp(8); }

int PlainTextEdit::scrollBarThickness() const { return dp(9); }

int PlainTextEdit::gutterWidth() const {
    if (!lineNumbers_) return 0;
    int digits = 1;
    for (int n = totalLines(); n >= 10; n /= 10) ++digits;
    const Font f(editFontSpec(), scaleFactor());
    int digitW = dp(7);
    if (f.valid()) {
        const TextLayout l = layoutText("0", f, -1, false);
        if (l.width > 0) digitW = l.width;
    }
    return digits * digitW + dp(14);
}

int PlainTextEdit::totalRows() const {
    PlainTextEdit* self = const_cast<PlainTextEdit*>(this);
    self->ensureRowPrefix();
    return rowPrefix_.empty() ? 1 : rowPrefix_.back();
}

void PlainTextEdit::ensureRowPrefix() {
    const int n = totalLines();
    if (static_cast<int>(rowPrefix_.size()) != n + 1) rowPrefix_.resize(static_cast<size_t>(n) + 1, 0);
    if (rowDirtyFrom_ > n) return;
    int i = std::max(0, rowDirtyFrom_);
    if (i == 0) rowPrefix_[0] = 0;
    for (; i < n; ++i) {
        const int r = rows_[static_cast<size_t>(i)] >= 0 ? rows_[static_cast<size_t>(i)] : 1;
        rowPrefix_[static_cast<size_t>(i) + 1] = rowPrefix_[static_cast<size_t>(i)] + r;
    }
    rowDirtyFrom_ = n + 1;
}

int PlainTextEdit::rowBefore(int line) {
    ensureRowPrefix();
    line = std::clamp(line, 0, totalLines());
    return rowPrefix_[static_cast<size_t>(line)];
}

std::string PlainTextEdit::displayLine(int line) const {
    if (line < 0 || line >= totalLines()) return std::string();
    const std::string& src = lines_[static_cast<size_t>(line)];
    std::string out;
    out.reserve(src.size() + composition_.size());
    for (char ch : src) out.push_back(ch == '\t' ? ' ' : ch);
    if (!composition_.empty()) {
        const auto first = selBegin(), last = selEnd();
        if (line == first.line) {
            out.replace(first.col, first.line == last.line ? last.col-first.col : std::string::npos, composition_);
        } else if (line > first.line && line <= last.line) {
            out.erase(0, line == last.line ? last.col : std::string::npos);
        }
    }
    return out;
}

TextLayout PlainTextEdit::layoutLine(int line) const {
    const Font font(editFontSpec(), scaleFactor());
    if (!font.valid()) return TextLayout();
    const int maxW = wrap_ ? std::max(1, const_cast<PlainTextEdit*>(this)->areaRect().w) : -1;
    return layoutText(displayLine(line), font, maxW, wrap_);
}

int PlainTextEdit::wrapWidth() const {
    if (!wrap_) return -1;
    return std::max(1, const_cast<PlainTextEdit*>(this)->areaRect().w);
}

void PlainTextEdit::measureRows(int line) {
    if (line < 0 || line >= totalLines()) return;
    if (rows_[static_cast<size_t>(line)] >= 0) return;
    int n = 1;
    if (wrap_) {
        const TextLayout l = layoutLine(line);
        n = std::max<int>(1, static_cast<int>(l.lines.size()));
    }
    rows_[static_cast<size_t>(line)] = n;
    // 之前的估值就是 1 行；真量出来还是 1 行时不用重算前缀和
    if (n != 1) rowDirtyFrom_ = std::min(rowDirtyFrom_, line);
}

int PlainTextEdit::rowsOf(int line) {
    if (line < 0 || line >= totalLines()) return 1;
    if (rows_[static_cast<size_t>(line)] < 0) measureRows(line);
    return std::max(1, rows_[static_cast<size_t>(line)]);
}

Rect PlainTextEdit::areaRect() const {
    const Rect r = rect();
    const int pad = innerPadding();
    const int bar = scrollBarThickness();
    const int lh = lineHeight();
    const int totalH = PlainTextEdit::totalRows() * lh;

    int left = pad + gutterWidth();
    int right = r.w - pad;
    int top = pad;
    int bottom = r.h - pad;

    // 竖向条：内容比视口高就预留一格（软换行模式按估值先占着，避免"有没有条"来回抖）
    if (totalH > (r.h - pad * 2) - lh / 2) right -= bar;
    // 横向条：不换行且真出现过超宽的行才预留
    if (!wrap_ && widestSeen_ > (right - left)) bottom -= bar;

    if (right < left + dp(4)) right = left + dp(4);
    if (bottom < top + dp(4)) bottom = top + dp(4);
    return Rect::fromLTRB(left, top, right, bottom);
}

int PlainTextEdit::maxScrollY() {
    const Rect a = areaRect();
    return std::max(0, totalRows() * lineHeight() - a.h);
}

int PlainTextEdit::maxScrollX() {
    if (wrap_) return 0;
    const Rect a = areaRect();
    const int widest = std::max(widestSeen_, xAt(caret_.line, caret_.col) + dp(4));
    return std::max(0, widest - a.w);
}

void PlainTextEdit::noteWidest(int px) { widestSeen_ = std::max(widestSeen_, px); }

void PlainTextEdit::clampScroll() {
    scrollX_ = std::clamp(scrollX_, 0, maxScrollX());
    scrollY_ = std::clamp(scrollY_, 0, maxScrollY());
}

void PlainTextEdit::setScrollOffset(int x, int y) {
    scrollX_ = x;
    scrollY_ = y;
    clampScroll();
    update();
}

void PlainTextEdit::scrollToLine(int line) {
    line = std::clamp(line, 0, std::max(0, lastLine()));
    scrollY_ = rowBefore(line) * lineHeight();
    clampScroll();
    update();
}

void PlainTextEdit::scrollToBottom() {
    ensureRowPrefix();
    scrollY_ = maxScrollY();
    clampScroll();
    update();
}

int PlainTextEdit::firstVisibleLine() const {
    PlainTextEdit* self = const_cast<PlainTextEdit*>(this);
    const int row = self->scrollY_ / std::max(1, self->lineHeight());
    return self->lineOfRow(row);
}

int PlainTextEdit::visualLineCount() {
    // 小文档直接量准；十万行的量全篇就是排版全篇，正是这里要避免的，只能按估值走
    constexpr int kEagerLines = 2000;
    if (totalLines() <= kEagerLines) {
        for (int i = 0; i < totalLines(); ++i) measureRows(i);
    }
    return totalRows();
}

void PlainTextEdit::ensureCursorVisible() { ensureVisiblePos(caret_); }

void PlainTextEdit::ensureVisiblePos(const Pos& p, bool centerIfFar) {
    const Rect a = areaRect();
    const int lh = lineHeight();
    const bool preedit = !composition_.empty() && cmpPos(p, caret_) == 0;
    const int top = preedit ? caretContentY() : rowBefore(p.line) * lh + rowInLine(p.line, p.col) * lh;

    if (centerIfFar && (top < scrollY_ || top + lh > scrollY_ + a.h)) {
        scrollY_ = top - a.h / 2 + lh / 2;
    } else {
        if (top < scrollY_) scrollY_ = top;
        if (top + lh > scrollY_ + a.h) scrollY_ = top + lh - a.h;
    }
    if (wrap_) {
        scrollX_ = 0;
    } else {
        const int x = preedit ? caretX() : xAt(p.line, p.col);
        if (x < scrollX_) scrollX_ = x;
        if (x + dp(4) > scrollX_ + a.w) scrollX_ = x + dp(4) - a.w;
    }
    clampScroll();
}

int PlainTextEdit::rowAtContentY(int y) {
    const int lh = std::max(1, lineHeight());
    const int row = static_cast<int>(std::floor(static_cast<float>(std::max(0, y)) / static_cast<float>(lh)));
    return std::clamp(row, 0, std::max(0, totalRows() - 1));
}

int PlainTextEdit::lineOfRow(int row) {
    ensureRowPrefix();
    const int n = totalLines();
    int lo = 0;
    int hi = n;
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if (rowPrefix_[static_cast<size_t>(mid)] <= row) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return std::clamp(lo - 1, 0, std::max(0, n - 1));
}

int PlainTextEdit::rowInLine(int line, int col) {
    if (!wrap_) return 0;
    const TextLayout l = layoutLine(line);
    if (l.lines.empty()) return 0;
    const int cp = cpIndexAt(line, col);
    const int lh = std::max(1, l.lineHeight);
    const int row = static_cast<int>(std::floor(nui::caretY(l, cp) / static_cast<float>(lh)));
    return std::clamp(row, 0, static_cast<int>(l.lines.size()) - 1);
}

int PlainTextEdit::cpIndexAt(int line, int col) const {
    if (line < 0 || line >= totalLines()) return 0;
    const std::string& s = lines_[static_cast<size_t>(line)];
    return cpCount(s, 0, static_cast<size_t>(std::clamp(col, 0, static_cast<int>(s.size()))));
}

int PlainTextEdit::colAtCp(int line, int cp) const {
    if (line < 0 || line >= totalLines()) return 0;
    const std::string& s = lines_[static_cast<size_t>(line)];
    size_t i = 0;
    for (int k = 0; k < cp && i < s.size(); ++k) i = nextBoundary(s, i);
    return static_cast<int>(i);
}

int PlainTextEdit::xAt(int line, int col) {
    const TextLayout l = layoutLine(line);
    if (l.lines.empty()) return 0;
    return static_cast<int>(std::lround(nui::caretX(l, cpIndexAt(line, col))));
}

PlainTextEdit::Pos PlainTextEdit::posAt(int x, int y) {
    const int lh = std::max(1, lineHeight());
    const int row = rowAtContentY(y);
    const int line = lineOfRow(row);
    const int local = row - rowBefore(line);
    const TextLayout l = layoutLine(line);
    if (l.lines.empty()) return Pos{line, 0};
    const int cp = hitTestText(l, static_cast<float>(std::max(0, x)),
                               static_cast<float>(local * lh + lh / 2));
    return Pos{line, colAtCp(line, cp)};
}

int PlainTextEdit::displayCaretCp() const {
    if (composition_.empty()) return cpIndexAt(caret_.line, caret_.col);
    const auto start = selBegin();
    return cpIndexAt(start.line, start.col) + cpCount(composition_, 0,
            nui::utf16ToUtf8Byte(composition_, compositionCursor_));
}

int PlainTextEdit::caretX() const {
    const TextLayout l = layoutLine(composition_.empty() ? caret_.line : selBegin().line);
    if (l.lines.empty()) return 0;
    return static_cast<int>(std::lround(caretRect(l, displayCaretCp()).x));
}

int PlainTextEdit::caretContentY() {
    if (!composition_.empty()) {
        const int line = selBegin().line;
        const auto l = layoutLine(line);
        return rowBefore(line) * lineHeight() + caretRect(l, displayCaretCp()).y;
    }
    return rowBefore(caret_.line) * lineHeight() + rowInLine(caret_.line, caret_.col) * lineHeight();
}

// ---------------------------------------------------------------- 外观

Size PlainTextEdit::sizeHint() const { return Size(dp(360), dp(160)); }
Size PlainTextEdit::minimumSizeHint() const { return Size(dp(120), dp(60)); }

void PlainTextEdit::notifyStyleChanged() {
    styleDirty_ = true;
    rowDirtyFrom_ = 0;
    invalidateRowsFrom(0);   // 字号变了，断行会变
    Widget::notifyStyleChanged();
}

const LineEditStyle& PlainTextEdit::style() const {
    if (styleDirty_) {
        styleDirty_ = false;
        if (!hasStyle_) style_ = resolveLineEdit(theme());
    }
    return style_;
}

void PlainTextEdit::setStyle(const LineEditStyle& s) {
    style_ = s;
    hasStyle_ = true;
    styleDirty_ = false;
    rowDirtyFrom_ = 0;
    invalidateRowsFrom(0);
    ensureCursorVisible();
    update();
}

// ---------------------------------------------------------------- 光标闪烁

void PlainTextEdit::startBlink() {
    stopBlink();
    blink_ = true;
    resetBlink();
}

void PlainTextEdit::stopBlink() {
    if (blinkTimer_ != 0) {
        Application::instance().stopTimer(blinkTimer_);
        blinkTimer_ = 0;
    }
}

void PlainTextEdit::resetBlink() {
    blink_ = true;
    if (blinkTimer_ != 0) {
        Application::instance().stopTimer(blinkTimer_);
        blinkTimer_ = 0;
    }
    if (!hasFocus()) return;
    blinkTimer_ = Application::instance().startTimer(std::max(200, style().caretBlinkMs),
                                                     [this]() { onBlinkTimer(); });
}

void PlainTextEdit::onBlinkTimer() {
    blinkTimer_ = 0;
    blink_ = !blink_;
    update();
    if (hasFocus()) {
        blinkTimer_ = Application::instance().startTimer(std::max(200, style().caretBlinkMs),
                                                         [this]() { onBlinkTimer(); });
    }
}

void PlainTextEdit::notifyCaretMoved() {
    cursorPositionChanged.emit(cursorPosition());
    selectionChanged.emit();
}

void PlainTextEdit::emitChanged() {
    if (!textChanged.empty()) textChanged.emit(plainText());
}

// ---------------------------------------------------------------- 绘制

bool PlainTextEdit::focusGlow(FocusGlowSpec& out) const {
    const float strength = std::max(focus01_, hover01_ * .36f);
    if (!isVisible() || !isEnabled() || strength <= 0.001f) return false;
    const LineEditStyle& s = style();
    if (s.borderFocus.a <= 0) return false;
    out.rect = rect();
    out.radius = std::max(0, s.radius);
    out.color = s.borderFocus;
    out.strength = strength;
    return true;
}

void PlainTextEdit::paint(Canvas& c) {
    const LineEditStyle& s = style();
    const Rect r = rect();
    const int radius = std::max(0, s.radius);

    // 只有编辑区表面底色参与派生透明度；边框、行号栏文字、选区、光标保持原样。
    c.fillRoundRect(r, radius, c.deriveSurfaceFill(s.bg));
    const float emphasis = isEnabled() ? std::max(focus01_, hover01_ * .36f) : 0.f;
    // Canvas 的整数 strokeRoundRect 是内描边：直接传 r 才能让四边都贴着实心底色外沿，
    // 左/上与右/下保持对称，边框外不会再露出 1px 底色（与 LineEdit 保持一致）。
    c.strokeRoundRect(r, radius, detail::mix01(s.border, s.borderFocus, emphasis), visualStroke(c, s.borderWidth));

    const Rect area = areaRect();
    if (area.w <= 0 || area.h <= 0) return;

    layoutBars();

    // 行号栏底色：和正文区分开，但别抢眼
    if (lineNumbers_ && gutterWidth() > 0) {
        c.fillRect(Rect(innerPadding(), area.y, gutterWidth() - dp(4), area.h), s.gutterBg);
    }

    c.setFont(editFontSpec());
    paintText(c, area, s);
    if (lineNumbers_) paintGutter(c, area, s);
    paintBars(c);
}

void PlainTextEdit::paintText(Canvas& c, const Rect& area, const LineEditStyle& s) {
    const int lh = lineHeight();
    const bool composing = !composition_.empty();
    const bool sel = hasSelection() && !composing;
    const Pos sb = selBegin();
    const Pos se = selEnd();

    c.save();
    c.clipRect(area);
    c.translate(area.x - scrollX_, area.y - scrollY_);

    const int firstRow = scrollY_ / std::max(1, lh);
    int line = lineOfRow(firstRow);
    const int lastDocLine = lastLine();

    for (; line <= lastDocLine; ++line) {
        const int top = rowBefore(line) * lh;
        if (top >= scrollY_ + area.h + lh) break;

        const int rows = rowsOf(line);
        const int drawH = std::max(1, rows * lh);
        const std::string text = displayLine(line);

        // 选区（逐行矩形，来自排版内核；跨软换行也对）
        if (sel && line >= sb.line && line <= se.line) {
            const int c0 = (line == sb.line) ? sb.col : 0;
            const int c1 = (line == se.line) ? se.col : lineLen(line);
            if (c1 > c0) {
                const TextLayout l = layoutLine(line);
                const auto rects = selectionRects(l, cpIndexAt(line, c0), cpIndexAt(line, c1));
                for (const Rect& sr : rects) {
                    // 满行高铺：上下各留 2dp 会让相邻两行的高亮之间出现 4dp 的缝
                    c.fillRect(Rect(sr.x, top + sr.y, std::max(1, sr.w), sr.h), s.selection);
                }
            }
        }

        if (!text.empty()) {
            if (wrap_) {
                c.drawText(Rect(0, top, std::max(1, area.w), drawH), text, s.text,
                           AlignLeft | AlignTop | TextWordWrap);
            } else {
                // w=1 = 不限宽：长行靠外层裁剪，量宽用排版结果
                c.drawText(Rect(0, top, 1, std::max(1, lh)), text, s.text, AlignLeft | AlignTop);
            }
            noteWidest(layoutLine(line).width);
        }

        // 输入法组合串：只在自己那一行加下划线
        if (composing && line == sb.line) {
            const TextLayout l = layoutLine(line);
            if (!l.lines.empty()) {
                const int cp0 = cpIndexAt(line, sb.col);
                const int cp1 = cp0 + cpCount(composition_, 0, composition_.size());
                const float x0 = caretRect(l, cp0).x;
                const float x1 = caretRect(l, cp1).x;
                const int row = rowInLine(line, sb.col);
                c.fillRect(Rect(static_cast<int>(x0), top + row * lh + lh - dp(3),
                                std::max(1, static_cast<int>(x1 - x0)), dp(1)),
                           s.borderFocus);
            }
        }
    }

    // 占位文字：空文档且没有组合串时画在首行
    if (!composing && lines_.size() == 1 && lines_[0].empty() && !placeholder_.empty()) {
        c.drawText(Rect(0, 0, std::max(1, area.w), lh), placeholder_, s.placeholder,
                   AlignLeft | AlignTop | TextEllipsis);
    }

    // 插入光标（组合期间也画：输入法会把光标放在候选串中间）
    if (hasFocus() && (blink_ || composing)) {
        const TextLayout l = layoutLine(composing ? sb.line : caret_.line);
        if (!l.lines.empty()) {
            const Rect cr = caretRect(l, displayCaretCp());
            const int h = std::max(dp(10), cr.h > 0 ? cr.h : lh);
            c.fillRect(Rect(static_cast<int>(std::lround(cr.x)), caretContentY(), std::max(1, cr.w), h), s.caret);
        }
    }

    c.restore();
}

void PlainTextEdit::paintGutter(Canvas& c, const Rect& area, const LineEditStyle& s) {
    const int lh = lineHeight();
    const int gw = gutterWidth();
    if (gw <= 0) return;
    const Rect strip(innerPadding(), area.y, gw - dp(4), area.h);
    c.save();
    c.clipRect(strip);

    const Color numColor = s.gutterText;
    const int firstRow = scrollY_ / std::max(1, lh);
    int line = lineOfRow(firstRow);
    const int lastDocLine = lastLine();
    for (; line <= lastDocLine; ++line) {
        const int top = area.y + rowBefore(line) * lh - scrollY_;
        if (top >= area.bottom()) break;
        const std::string n = std::to_string(line + 1);
        c.drawText(Rect(strip.x, top, strip.w - dp(6), lh), n,
                   (line == caret_.line && hasFocus()) ? s.text : numColor, AlignRight | AlignTop);
    }
    c.restore();
}

void PlainTextEdit::layoutBars() {
    const Rect r = rect();
    const Rect a = areaRect();
    const int bar = scrollBarThickness();
    const int pad = innerPadding();
    const int totalH = totalRows() * lineHeight();
    const int maxY = maxScrollY();
    const int maxX = maxScrollX();

    vBar_ = Bar();
    vBar_.visible = totalH > a.h;
    vBar_.scrollable = maxY > 0;
    if (vBar_.visible) {
        vBar_.track = Rect(r.w - pad - bar + dp(3), a.y, std::max(dp(2), bar - dp(6)), a.h);
        vBar_.zone = Rect(r.w - pad - bar - dp(2), a.y, bar + dp(2), a.h);
        const int trackH = vBar_.track.h;
        int thumbH = static_cast<int>(static_cast<long long>(trackH) * a.h / std::max(1, totalH));
        thumbH = std::clamp(thumbH, dp(24), trackH);
        const int pos = maxY > 0 ? static_cast<int>(static_cast<long long>(trackH - thumbH) * scrollY_ / maxY) : 0;
        vBar_.thumb = Rect(vBar_.track.x, vBar_.track.y + pos, vBar_.track.w, thumbH);
    }

    hBar_ = Bar();
    hBar_.visible = !wrap_ && maxX > 0;
    hBar_.scrollable = maxX > 0;
    if (hBar_.visible) {
        hBar_.track = Rect(a.x, r.h - pad - bar + dp(3), a.w, std::max(dp(2), bar - dp(6)));
        hBar_.zone = Rect(a.x, r.h - pad - bar - dp(2), a.w, bar + dp(2));
        const int trackW = hBar_.track.w;
        const int contentW = std::max(widestSeen_, a.w);
        int thumbW = static_cast<int>(static_cast<long long>(trackW) * a.w / std::max(1, contentW));
        thumbW = std::clamp(thumbW, dp(24), trackW);
        const int pos = maxX > 0 ? static_cast<int>(static_cast<long long>(trackW - thumbW) * scrollX_ / maxX) : 0;
        hBar_.thumb = Rect(hBar_.track.x + pos, hBar_.track.y, thumbW, hBar_.track.h);
    }
}

void PlainTextEdit::paintBars(Canvas& c) {
    auto drawBar = [&c](const Bar& b, float active, const Theme& t) {
        if (!b.visible || b.thumb.isEmpty()) return;
        // 细滚动条是胶囊：物理半径 = 短边一半，再经统一函数换回逻辑圆角给画布。
        const int radiusPx = std::max(1, std::min(b.thumb.w, b.thumb.h) / 2);
        const int radius = std::max(1, visualLogicalRadiusForPx(radiusPx, c.scaleFactor()));
        c.fillRoundRect(b.track, radius, t.track.withAlpha(120));
        c.fillRoundRect(b.thumb, radius, t.textSecondary.withAlpha(int(150.f + 60.f * active)));
    };
    drawBar(vBar_, dragVBar_ ? 1.f : barHoverLevel_, theme());
    drawBar(hBar_, dragHBar_ ? 1.f : barHoverLevel_, theme());
}

bool PlainTextEdit::onBarPress(const Point& p) {
    layoutBars();
    if (vBar_.visible && vBar_.zone.contains(p)) {
        const int slack = dp(2);
        if (p.y >= vBar_.thumb.y - slack && p.y <= vBar_.thumb.bottom() + slack) {
            dragVBar_ = true;
            dragGrab_ = p.y - vBar_.thumb.y;
        } else {
            const int page = std::max(lineHeight(), areaRect().h - lineHeight() * 2);
            scrollY_ += (p.y < vBar_.thumb.y ? -page : page);
            clampScroll();
        }
        update();
        return true;
    }
    if (hBar_.visible && hBar_.zone.contains(p)) {
        const int slack = dp(2);
        if (p.x >= hBar_.thumb.x - slack && p.x <= hBar_.thumb.right() + slack) {
            dragHBar_ = true;
            dragGrab_ = p.x - hBar_.thumb.x;
        } else {
            const int page = std::max(dp(20), areaRect().w - dp(40));
            scrollX_ += (p.x < hBar_.thumb.x ? -page : page);
            clampScroll();
        }
        update();
        return true;
    }
    return false;
}

bool PlainTextEdit::onBarDrag(const Point& p) {
    if (dragVBar_ && vBar_.visible) {
        const int span = std::max(1, vBar_.track.h - vBar_.thumb.h);
        const int rel = std::clamp(p.y - dragGrab_ - vBar_.track.y, 0, span);
        scrollY_ = static_cast<int>(static_cast<long long>(rel) * maxScrollY() / span);
        update();
        return true;
    }
    if (dragHBar_ && hBar_.visible) {
        const int span = std::max(1, hBar_.track.w - hBar_.thumb.w);
        const int rel = std::clamp(p.x - dragGrab_ - hBar_.track.x, 0, span);
        scrollX_ = static_cast<int>(static_cast<long long>(rel) * maxScrollX() / span);
        update();
        return true;
    }
    return false;
}

int PlainTextEdit::textOffsetAt(Point point) {
    const Rect wr = windowRect(), a = areaRect();
    return byteOf(posAt(point.x - wr.x - a.x + scrollX_, point.y - wr.y - a.y + scrollY_));
}

Rect PlainTextEdit::textPositionRect(int byte) {
    const Pos pos = posOfByte(std::clamp(byte, 0, byteLength()));
    const Rect wr = windowRect(), a = areaRect();
    const auto layout = layoutLine(pos.line);
    const Rect cr = caretRect(layout, cpIndexAt(pos.line, pos.col));
    const int row = rowBefore(pos.line) + rowInLine(pos.line, pos.col);
    return Rect(wr.x + a.x + cr.x - scrollX_, wr.y + a.y + row * lineHeight() - scrollY_,
                std::max(1, dp(1)), lineHeight());
}

Rect PlainTextEdit::inputMethodRect() const {
    if (!hasFocus()) return Rect();
    PlainTextEdit* self = const_cast<PlainTextEdit*>(this);
    const Rect wr = windowRect();
    const Rect a = self->areaRect();
    const int lh = lineHeight();
    const int x = a.x + self->caretX() - scrollX_;
    const int y = a.y + self->caretContentY() - scrollY_;
    return Rect(wr.x + x, wr.y + y, std::max(1, dp(1)), lh);
}

void PlainTextEdit::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    // 宽度变了，软换行断点全变：视觉行缓存整片作废
    rowDirtyFrom_ = 0;
    invalidateRowsFrom(0);
    ensureCursorVisible();
    update();
}

} // namespace nui

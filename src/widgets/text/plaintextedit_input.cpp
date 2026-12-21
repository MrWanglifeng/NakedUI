// PlainTextEdit 的输入侧：鼠标、键盘、输入法、滚轮。
// 文档模型与排版在 plaintextedit.cpp；这里只负责把"用户动作"翻译成模型上的位置与编辑。
#include "nakedui/widgets/plaintextedit.h"

#include "nakedui/core/window.h"

#include "../motion_util.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace nui {

namespace {

int utf8Len(unsigned char c) {
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    if ((c & 0xF8) == 0xF0) return 4;
    return 1;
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
    return true;
}

double nowMs() {
    using clock = std::chrono::steady_clock;
    static const auto start = clock::now();
    return std::chrono::duration<double, std::milli>(clock::now() - start).count();
}

} // namespace

// ---------------------------------------------------------------- 鼠标

bool PlainTextEdit::mousePressEvent(MouseEvent& e) {
    if (e.button() != MouseButton::Left) return false;
    if (!rect().contains(e.pos())) return false;
    setFocus();
    breakTypingMerge();

    if (onBarPress(e.pos())) {
        if (Window* w = window()) w->setMouseGrab(this);
        e.accept();
        return true;
    }

    const Rect a = areaRect();
    const Point p = e.pos();

    // 行号栏：整行选中（和大多数编辑器一致）
    if (lineNumbers_ && p.x >= innerPadding() && p.x < a.x && p.y >= a.y && p.y < a.bottom()) {
        const int y = p.y - a.y + scrollY_;
        selectLine(lineOfRow(rowAtContentY(y)));
        dragging_ = true;
        dragByLine_ = true;
        if (Window* w = window()) w->setMouseGrab(this);
        e.accept();
        return true;
    }

    if (!a.contains(p)) return false;

    const Pos at = posAt(p.x - a.x + scrollX_, p.y - a.y + scrollY_);
    setCaretPos(at, (e.modifiers() & ShiftModifier) != 0);
    dragging_ = true;
    dragByLine_ = false;
    if (Window* w = window()) w->setMouseGrab(this);
    e.accept();
    return true;
}

bool PlainTextEdit::mouseReleaseEvent(MouseEvent& e) {
    if (!dragging_ && !dragVBar_ && !dragHBar_) return false;
    dragging_ = false;
    dragByLine_ = false;
    dragVBar_ = false;
    dragHBar_ = false;
    if (window() && window()->mouseGrab() == this) window()->setMouseGrab(nullptr);
    e.accept();
    return true;
}

bool PlainTextEdit::mouseMoveEvent(MouseEvent& e) {
    const Point p = e.pos();

    if (dragVBar_ || dragHBar_) {
        onBarDrag(p);
        e.accept();
        return true;
    }

    if (!dragging_) {
        // 光标压到滚动条边缘带：高亮一下（点外不影响命中，只影响视觉）
        layoutBars();
        const bool over = (vBar_.visible && vBar_.zone.contains(p)) || (hBar_.visible && hBar_.zone.contains(p));
        if (over != barHover_) {
            barHover_ = over;
            detail::animate01(this, barHoverLevel_, over, style().focus);
            update();
        }
        return false;
    }

    const Rect a = areaRect();
    if (dragByLine_) {
        const int y = std::clamp(p.y - a.y + scrollY_, 0, (totalRows() - 1) * lineHeight());
        const int line = lineOfRow(rowAtContentY(y));
        const Pos edge = (line >= anchor_.line) ? Pos{line + 1, 0} : Pos{line, lineLen(line)};
        setCaretPos(edge, true);
        e.accept();
        return true;
    }

    const Pos at = posAt(p.x - a.x + scrollX_, p.y - a.y + scrollY_);
    setCaretPos(at, true);
    e.accept();
    return true;
}

bool PlainTextEdit::mouseDoubleClickEvent(MouseEvent& e) {
    if (e.button() != MouseButton::Left) return false;
    if (!rect().contains(e.pos())) return false;
    const Rect a = areaRect();
    if (!a.contains(e.pos())) return false;

    const Point p = e.pos();
    const double t = nowMs();
    const bool same = std::abs(p.x - lastClickPos_.x) <= dp(3) && std::abs(p.y - lastClickPos_.y) <= dp(3);
    clickCount_ = (same && (t - lastClickMs_) < 600.0 && clickCount_ >= 2) ? 3 : 2;
    lastClickMs_ = t;
    lastClickPos_ = p;

    const Pos at = posAt(p.x - a.x + scrollX_, p.y - a.y + scrollY_);

    if (clickCount_ >= 3) {
        selectLine(at.line);
        dragByLine_ = true;
        dragging_ = true;
        if (Window* w = window()) w->setMouseGrab(this);
        e.accept();
        return true;
    }

    // 双击选词：中文没有空格分词，非 ASCII 一律算词内字符
    const std::string& line = lines_[static_cast<size_t>(at.line)];
    size_t b = static_cast<size_t>(at.col);
    size_t f = b;
    while (b > 0) {
        const size_t q = prevBoundary(line, b);
        if (!isWordChar(decodeOne(line, q, utf8Len(static_cast<unsigned char>(line[q]))))) break;
        b = q;
    }
    while (f < line.size()) {
        if (!isWordChar(decodeOne(line, f, utf8Len(static_cast<unsigned char>(line[f]))))) break;
        f = nextBoundary(line, f);
    }
    anchor_ = Pos{at.line, static_cast<int>(b)};
    caret_ = Pos{at.line, static_cast<int>(f)};
    ensureVisiblePos(caret_);
    resetBlink();
    update();
    notifyCaretMoved();
    e.accept();
    return true;
}

bool PlainTextEdit::wheelEvent(MouseEvent& e) {
    const int notches = e.wheelDelta() / 120;
    if (notches == 0) return false;
    if ((e.modifiers() & ShiftModifier) != 0 && !wrap_) {
        scrollX_ -= notches * dp(40);
    } else {
        scrollY_ -= notches * lineHeight() * 3;
    }
    clampScroll();
    update();
    e.accept();
    return true;
}

// ---------------------------------------------------------------- 键盘

void PlainTextEdit::moveCaretBy(int dir, bool extend, bool byWord) {
    const std::string& line = lines_[static_cast<size_t>(caret_.line)];
    size_t i = static_cast<size_t>(caret_.col);

    if (!byWord) {
        if (dir < 0) {
            if (i > 0) {
                setCaretPos(Pos{caret_.line, static_cast<int>(prevBoundary(line, i))}, extend);
            } else if (caret_.line > 0) {
                setCaretPos(Pos{caret_.line - 1, lineLen(caret_.line - 1)}, extend);
            }
        } else {
            if (i < line.size()) {
                setCaretPos(Pos{caret_.line, static_cast<int>(nextBoundary(line, i))}, extend);
            } else if (caret_.line + 1 < totalLines()) {
                setCaretPos(Pos{caret_.line + 1, 0}, extend);
            }
        }
        return;
    }

    if (dir < 0) {
        while (i > 0) {
            const size_t q = prevBoundary(line, i);
            if (isWordChar(decodeOne(line, q, utf8Len(static_cast<unsigned char>(line[q]))))) break;
            i = q;
        }
        while (i > 0) {
            const size_t q = prevBoundary(line, i);
            if (!isWordChar(decodeOne(line, q, utf8Len(static_cast<unsigned char>(line[q]))))) break;
            i = q;
        }
        if (i == static_cast<size_t>(caret_.col) && i > 0) i = prevBoundary(line, i);
        if (i == 0 && caret_.line > 0 && caret_.col == 0) {
            setCaretPos(Pos{caret_.line - 1, lineLen(caret_.line - 1)}, extend);
            return;
        }
    } else {
        while (i < line.size()) {
            if (isWordChar(decodeOne(line, i, utf8Len(static_cast<unsigned char>(line[i]))))) break;
            i = nextBoundary(line, i);
        }
        while (i < line.size()) {
            if (!isWordChar(decodeOne(line, i, utf8Len(static_cast<unsigned char>(line[i]))))) break;
            i = nextBoundary(line, i);
        }
        if (i == static_cast<size_t>(caret_.col) && i < line.size()) i = nextBoundary(line, i);
        if (i >= line.size() && caret_.col >= static_cast<int>(line.size()) && caret_.line + 1 < totalLines()) {
            setCaretPos(Pos{caret_.line + 1, 0}, extend);
            return;
        }
    }
    setCaretPos(Pos{caret_.line, static_cast<int>(i)}, extend);
}

void PlainTextEdit::moveVertical(int deltaRows, bool extend) {
    if (deltaRows == 0) return;
    const int lh = std::max(1, lineHeight());
    if (goalX_ < 0) goalX_ = xAt(caret_.line, caret_.col);

    const int row = rowBefore(caret_.line) + rowInLine(caret_.line, caret_.col);
    const int target = std::clamp(row + deltaRows, 0, std::max(0, totalRows() - 1));
    const int line = lineOfRow(target);
    const int local = target - rowBefore(line);
    const TextLayout l = layoutLine(line);
    const Pos at = l.lines.empty()
                       ? Pos{line, 0}
                       : Pos{line, colAtCp(line, hitTestText(l, static_cast<float>(goalX_),
                                                              static_cast<float>(local * lh + lh / 2)))};

    const int keepGoal = goalX_;
    setCaretPos(at, extend);
    goalX_ = keepGoal;   // 一次连续的上下移动里横向目标不变
}

void PlainTextEdit::movePage(int dir, bool extend) { moveVertical(dir * std::max(1, visibleRows() - 1), extend); }

void PlainTextEdit::moveToLineEdge(bool toEnd, bool extend, bool smartHome) {
    const std::string& line = lines_[static_cast<size_t>(caret_.line)];
    int col = toEnd ? static_cast<int>(line.size()) : 0;
    if (!toEnd && smartHome) {
        // 家键两段式：先到本行第一个非空白，再按一次才到第 0 列
        int first = 0;
        while (first < static_cast<int>(line.size()) && (line[static_cast<size_t>(first)] == ' ' ||
                                                        line[static_cast<size_t>(first)] == '\t')) {
            ++first;
        }
        if (caret_.col != first) col = first;
        else col = 0;
    }
    setCaretPos(Pos{caret_.line, col}, extend);
}

bool PlainTextEdit::keyPressEvent(KeyEvent& e) {
    const bool shift = (e.modifiers() & ShiftModifier) != 0;
    const bool ctrl = (e.modifiers() & ControlModifier) != 0;

    // Ctrl+Home / Ctrl+End：整篇首尾
    if (ctrl && (e.key() == Key_Home || e.key() == Key_End)) {
        const Pos at = (e.key() == Key_Home) ? Pos{0, 0} : Pos{lastLine(), lineLen(lastLine())};
        setCaretPos(at, shift);
        e.accept();
        return true;
    }

    // 不读只读状态也吃掉导航键：只读文档照样能移动光标、复制
    switch (e.key()) {
    case Key_Left:
        moveCaretBy(-1, shift, ctrl);
        goalX_ = -1;
        e.accept();
        return true;
    case Key_Right:
        moveCaretBy(1, shift, ctrl);
        goalX_ = -1;
        e.accept();
        return true;
    case Key_Up:
        moveVertical(-1, shift);
        e.accept();
        return true;
    case Key_Down:
        moveVertical(1, shift);
        e.accept();
        return true;
    case Key_Home:
        goalX_ = -1;
        moveToLineEdge(false, shift, true);
        e.accept();
        return true;
    case Key_End:
        goalX_ = -1;
        moveToLineEdge(true, shift, false);
        e.accept();
        return true;
    case Key_PageUp:
        goalX_ = -1;
        movePage(-1, shift);
        e.accept();
        return true;
    case Key_PageDown:
        goalX_ = -1;
        movePage(1, shift);
        e.accept();
        return true;
    case Key_Backspace:
        goalX_ = -1;
        backspace();
        e.accept();
        return true;
    case Key_Delete:
        goalX_ = -1;
        deleteForward();
        e.accept();
        return true;
    case Key_Return:
        goalX_ = -1;
        insertNewline();
        e.accept();
        return true;
    case Key_Tab:
        goalX_ = -1;
        insertTab(shift);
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
            copy();
            e.accept();
            return true;
        case 'X':
            cut();
            e.accept();
            return true;
        case 'V':
            paste();
            e.accept();
            return true;
        case 'Z':
            if (shift) redo();
            else undo();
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

bool PlainTextEdit::charInputEvent(KeyEvent& e) {
    if (readOnly_ || e.text().empty()) return false;
    for (char ch : e.text()) {
        const unsigned char u = static_cast<unsigned char>(ch);
        if (u < 0x20 || u == 0x7F) return false;   // 控制字符不当文本插入
    }
    insertText(e.text(), true);
    goalX_ = -1;
    e.accept();
    return true;
}

// ---------------------------------------------------------------- 输入法

void PlainTextEdit::compositionEvent(const std::string& preedit, bool commit) {
    if (readOnly_) return;
    if (commit && !preedit.empty()) {
        composition_.clear();
        compositionCursor_ = 0;
        replaceSelectionWith(preedit, true);
        return;
    }
    if (composition_ == preedit) return;
    composition_ = preedit;
    invalidateRowsFrom(selBegin().line);
    compositionCursor_ = nui::utf16Length(composition_);
    ensureVisiblePos(caret_);
    resetBlink();
    update();
}

void PlainTextEdit::compositionCursorEvent(int utf16Offset) {
    if (readOnly_ || composition_.empty() || utf16Offset < 0) return;
    const size_t end = nui::utf16Length(composition_);
    const size_t pos = std::min(end, static_cast<size_t>(utf16Offset));
    if (pos == compositionCursor_) return;
    compositionCursor_ = pos;
    ensureVisiblePos(caret_);
    update();
}

// ---------------------------------------------------------------- 焦点 / 悬停

void PlainTextEdit::focusInEvent() {
    detail::animate01(this, focus01_, true, style().focus);
    startBlink();
    update();
}

void PlainTextEdit::focusOutEvent() {
    detail::animate01(this, focus01_, false, style().focus);
    stopBlink();
    blink_ = false;
    if (!composition_.empty()) invalidateRowsFrom(selBegin().line);
    composition_.clear();
    compositionCursor_ = 0;
    breakTypingMerge();
    dragging_ = false;
    dragVBar_ = false;
    dragHBar_ = false;
    update();
}

void PlainTextEdit::enterEvent() {
    hovered_ = true;
    detail::animate01(this, hover01_, true, style().focus);
    update();
}

void PlainTextEdit::leaveEvent() {
    hovered_ = false;
    detail::animate01(this, hover01_, false, style().focus);
    barHover_ = false;
    detail::animate01(this, barHoverLevel_, false, style().focus);
    update();
}

} // namespace nui

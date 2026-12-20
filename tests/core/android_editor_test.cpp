#include "nakedui/core/window.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/plaintextedit.h"
#include <cstdio>

using namespace nui;
#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #test); return 1; } } while (0)

int main() {
    Window w;
    w.Widget::setVisible(true);
    auto* line = new LineEdit(&w);
    auto* plain = new PlainTextEdit(&w);
    line->setGeometry({16, 20, 260, 44});
    w.setFocusWidget(line);
    const auto old = w.focusGeneration();
    line->setText("A😀中B");
    // 前置图标占用的空间必须同时作用于 Android 手柄、输入法光标和触摸命中。
    const auto beforeIcon = line->textPositionRect(0);
    line->setLeadingIcon(IconId::Search);
    line->setClearButtonEnabled(true);
    const auto start = line->textPositionRect(0);
    CHECK(start.x > beforeIcon.x && line->inputMethodRect().x == start.x);
    CHECK(line->textOffsetAt({start.x, start.y + start.h / 2}) == 0);
    line->setSelectionUtf16(1, 3);
    CHECK(line->selectedText() == "😀");
    line->replaceSelectionFromPlatform("好");
    CHECK(line->text() == "A好中B");
    line->undo();
    CHECK(line->text() == "A😀中B");
    line->setReadOnly(true);
    line->setSelectionUtf16(1, 3);
    line->replaceSelectionFromPlatform("X");
    CHECK(line->text() == "A😀中B");
    line->setReadOnly(false);
    const Rect bounds = line->windowRect();
    const Point clear{bounds.right() - line->dp(15), bounds.y + bounds.h / 2};
    CHECK(w.frameTouch({TouchAction::Down, 1, clear}) == TouchResponse::Pending);
    w.frameTouchCancel();
    CHECK(line->text() == "A😀中B");
    w.frameComposition("zhong", false, 2);
    CHECK(line->compositionCursor() == 2);
    w.frameTouch({TouchAction::Down, 2, clear});
    CHECK(w.frameTouch({TouchAction::Up, 2, clear}) == TouchResponse::Editor);
    CHECK(line->text().empty() && line->compositionCursor() == 0 && w.focusWidget() == line);
    line->undo();
    CHECK(line->text() == "A😀中B");
    line->setText("pre-body-suf");
    line->setReadOnlyPrefix(4);
    line->setReadOnlySuffix(4);
    line->setSelectionUtf16(0, 99);
    line->replaceSelectionFromPlatform("X");
    CHECK(line->text() == "pre-X-suf");
    w.frameComposition("zhong", false, 2);
    CHECK(line->compositionCursor() == 2 && line->text() == "pre-X-suf");
    w.setFocusWidget(plain);
    CHECK(w.focusGeneration() != old && line->compositionCursor() == 0);
    w.setFocusWidget(line);
    CHECK(w.focusGeneration() != old);
    w.setFocusWidget(plain);
    plain->setPlainText("一😀\ntwo\n三");
    plain->setSelectionUtf16(1, 7);
    CHECK(plain->selectedText() == "😀\ntwo");
    plain->replaceSelectionFromPlatform("甲\r\n乙");
    CHECK(plain->plainText() == "一甲\n乙\n三");
    plain->undo();
    CHECK(plain->plainText() == "一😀\ntwo\n三");
    plain->setReadOnly(true);
    plain->setSelectionUtf16(0, 99);
    plain->replaceSelectionFromPlatform("X");
    CHECK(plain->plainText() == "一😀\ntwo\n三");
    const auto token = w.focusGeneration();
    delete plain;
    CHECK(w.focusGeneration() != token && w.focusWidget() == nullptr);
    std::puts("PASS editor ranges, leading icon, touch clear, composition, undo, guarded focus");
}

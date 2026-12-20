#include "nakedui/core/window.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/plaintextedit.h"
#include <cstdio>

using namespace nui;
#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #test); return 1; } } while (0)

int main() {
    Window w;
    auto* line = new LineEdit(&w);
    auto* plain = new PlainTextEdit(&w);
    w.setFocusWidget(line);
    const auto old = w.focusGeneration();
    line->setText("A😀中B");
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
    std::puts("PASS editor ranges, composition, undo, guarded focus");
}

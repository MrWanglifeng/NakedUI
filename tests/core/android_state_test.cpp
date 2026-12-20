#include "nakedui/core/view_state.h"
#include "nakedui/core/window.h"
#include "nakedui/widgets/checkbox.h"
#include "nakedui/widgets/slider.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/plaintextedit.h"
#include "nakedui/widgets/scrollarea.h"
#include "nakedui/widgets/virtuallist.h"
#include <cstdio>

using namespace nui;
#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #test); return 1; } } while (0)

int main() {
    Window root;
    auto* box = new CheckBox("x", &root);
    box->setStateId("box");
    box->setChecked(true);
    auto* sl = new Slider(&root);
    sl->setStateId("slider");
    sl->setValue(42);
    auto* line = new LineEdit(&root);
    line->setStateId("line");
    line->setText("前缀abc后缀");
    line->setReadOnlyPrefix(6);
    line->setReadOnlySuffix(6);
    line->setSelectionUtf16(2, 4);
    line->compositionEvent("preedit-only", false);
    auto* p = new PlainTextEdit(&root);
    p->setStateId("plain");
    p->setPlainText("one\ntwo");
    p->setSelectionUtf16(1, 6);
    auto* area = new ScrollArea(&root);
    area->setStateId("area");
    area->setGeometry({0,0,150,120});
    auto* content = new Widget();
    content->setMinimumSize({120,600});
    area->setContent(content);
    area->setScrollOffset(0, 78);
    CHECK(area->scrollY() == 78);
    auto* password = new LineEdit(&root);
    password->setStateId("password");
    password->setEchoMode(LineEdit::EchoMode::Password);
    password->setText("secret-only");
    for (int i=0; i<2; ++i) {
        auto* dup = new LineEdit(&root);
        dup->setStateId("dup");
        dup->setText("conflict-only");
    }
    auto* doc = new PlainTextEdit(&root);
    doc->setStateId("document");
    doc->setPlainText("oversize-only" + std::string(16384, 'x'));
    auto* anonymous = new LineEdit(&root);
    anonymous->setText("no-id-only");
    auto* list = new VirtualList(&root);
    list->setStateId("list");
    list->setItemCount(12);
    list->setCurrentIndex(10);
    auto saved = ViewState::save(root, "page", "first");
    CHECK(!saved.empty() && saved.size() <= 65536);
    for (auto key : {"secret-only","preedit-only","conflict-only","oversize-only","no-id-only"})
        CHECK(saved.find(key) == std::string::npos);
    box->setChecked(false);
    sl->setValue(7);
    line->setText("前缀def后缀");
    p->setPlainText("second");
    list->setItemCount(2);
    list->setCurrentIndex(1);
    area->setScrollOffset(0, 0);
    int callbacks = 0;
    sl->valueChanged.connect([&](int){ ++callbacks; });
    area->scrolled.connect([&](int, int){ ++callbacks; });
    ViewState state;
    CHECK(!state.restore(root, "page", "second", saved));
    CHECK(!state.restore(root, "other", "first", saved));
    CHECK(!state.restore(root, "page", "first", "{"));
    CHECK(!state.restore(root, "page", "first", R"({"version":2,"page":"page","view":"first","widgets":[]})"));
    CHECK(sl->value() == 7 && p->plainText() == "second");
    CHECK(state.restore(root, "page", "first", saved));
    CHECK(area->scrollY() == 0);
    state.restoreScroll(root);
    CHECK(area->scrollY() == 78 && sl->value() == 42 && box->isChecked());
    CHECK(line->text() == "前缀abc后缀" && line->selectedText() == "ab");
    CHECK(p->plainText() == "one\ntwo" && p->selectedText() == "ne\ntw");
    CHECK(list->currentIndex() == 1 && callbacks == 0);
    sl->setValue(9);
    CHECK(callbacks == 1);
    auto* collision = new Slider(&root);
    collision->setStateId("slider");
    collision->setValue(10);
    auto* wrongType = new CheckBox("wrong", &root);
    wrongType->setStateId("plain");
    p->setStateId("different");
    line->setText("别的abc后缀");
    CHECK(state.restore(root, "page", "first", saved));
    CHECK(sl->value() == 9 && collision->value() == 10 && !wrongType->isChecked());
    CHECK(line->text() == "别的abc后缀");
    std::puts("PASS state identity, stale document, bounds, password, callbacks, scroll");
}

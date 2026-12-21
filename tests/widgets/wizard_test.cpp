#include "nakedui/core/application.h"
#include "nakedui/core/language.h"
#include "nakedui/core/window.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/wizard.h"
#include <cstdio>

using namespace nui;
namespace {
int failures = 0;
#define CHECK(expr) do { if (!(expr)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #expr); } } while (0)
void exercise(Window& win, DialogPresentation presentation, bool cancel) {
    auto* wizard = new Wizard(&win, "新建管道");
    const auto life = wizard->guard();
    CHECK(!wizard->open() && !wizard->next() && !wizard->back());
    auto* name = new LineEdit();
    auto* metal = new LineEdit();
    auto* confirm = new LineEdit();
    int writes = 0, changes = 0, finished = 0;
    std::string delivered;
    CHECK(wizard->addPage("名称", name, [&] {
        CHECK(!wizard->next());
        return name->text().empty() ? "编号不能为空" : "";
    }) == 0);
    CHECK(wizard->addPage("重复", name) == -1);
    CHECK(wizard->addPage("材质", metal, [=] { return metal->text().empty() ? "请选择材质" : ""; }) == 1);
    CHECK(wizard->addPage("确认", confirm, [=] {
        return confirm->text() == name->text() ? "" : "两次编号不一致";
    }) == 2);
    wizard->committed.connect([&] {
        ++writes;
        delivered = name->text() + "/" + metal->text();
        CHECK(!wizard->next());
    });
    wizard->finished.connect([&](int result) {
        ++finished;
        CHECK(result == (cancel ? -1 : 1));
    });
    wizard->currentChanged.connect([&](int index) {
        ++changes;
        CHECK(wizard->currentIndex() == index && !wizard->next() && !wizard->back());
        for (int i = 0; i < 3; ++i) CHECK(wizard->page(i)->isVisible() == (i == index));
    });
    CHECK(wizard->open(presentation));
    CHECK(wizard->pageCount() == 3 && !wizard->page(3) && !wizard->back() && !wizard->open());
    CHECK(!wizard->next() && wizard->currentIndex() == 0 && wizard->errorText() == "编号不能为空");
    name->setText("P-100");
    name->setFocus();
    CHECK(wizard->next() && !name->hasFocus() && wizard->errorText().empty());
    CHECK(!wizard->next() && wizard->currentIndex() == 1 && !wizard->errorText().empty());
    metal->setText("不锈钢");
    CHECK(wizard->back() && name->text() == "P-100");
    name->setText("P-101");
    wizard->window()->frameKeyPress(Key_Return, 0);
    CHECK(wizard->currentIndex() == 1 && metal->text() == "不锈钢");
    wizard->buttonAt(2)->clicked.emit();
    CHECK(wizard->currentIndex() == 2 && changes == 4 && !writes);
    setLanguage("en_US");
    CHECK(wizard->buttonAt(2)->text() == "Finish");
    setLanguage("zh_CN");
    confirm->setText("P-100");
    CHECK(!wizard->next() && wizard->currentIndex() == 2 && !writes);
    confirm->setText("P-101");
    if (cancel) wizard->window()->frameKeyPress(Key_Escape, 0);
    else wizard->buttonAt(2)->clicked.emit();
    // 原生窗口会延迟关闭，空隙内的二次确认同样不得再次提交。
    if (life.alive()) {
        CHECK(!wizard->next());
        wizard->buttonAt(2)->clicked.emit();
        wizard->cancel();
    }
    for (int i = 0; i < 4; ++i) Application::instance().processEvents();
    CHECK(life.expired() && finished == 1);
    CHECK(cancel ? (writes == 0 && delivered.empty()) : (writes == 1 && delivered == "P-101/不锈钢"));
}
} // namespace
int main() {
    auto& app = Application::instance();
    if (!app.init()) return 2;
    app.setAnimationsEnabled(false);
    Window win;
    win.resize(700, 480);
    win.show();
    for (auto presentation : {DialogPresentation::Overlay, DialogPresentation::NativeWindow}) {
        exercise(win, presentation, false);
        exercise(win, presentation, true);
    }
    std::printf("wizard failures=%d\n", failures);
    return failures ? 1 : 0;
}

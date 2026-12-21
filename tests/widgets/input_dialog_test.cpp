#include "nakedui/core/application.h"
#include "nakedui/core/window.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/inputdialog.h"
#include "nakedui/widgets/lineedit.h"
#include <cstdio>

using namespace nui;
namespace {
int failures = 0;
#define CHECK(expr) do { if (!(expr)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #expr); } } while (0)

void run(Window& owner, bool native, int action) {
    auto* input = new InputDialog(&owner, "管道标记", "请输入管道编号", "原始");
    const auto life = input->guard();
    int accepted = 0, finished = 0, checks = 0, result = -3;
    std::string value = "原始";
    input->setValidator([&](const std::string& text) {
        ++checks;
        CHECK(!input->accept());
        return text.starts_with("P-") ? "" : "编号应以 P- 开头";
    });
    input->accepted.connect([&](std::string text) { ++accepted; value = std::move(text); });
    input->finished.connect([&](int code) { result = code; ++finished; });
    CHECK(!input->accept());
    input->open(native ? DialogPresentation::NativeWindow : DialogPresentation::Overlay);
    auto* window = input->window();
    CHECK(window && (native ? window != &owner : window == &owner));
    if (!window) return;
    CHECK(window->focusWidget() == input->editor());
    window->frameKeyPress(Key_Return, 0);
    CHECK(!life.expired() && checks == 1 && !input->errorText().empty());
    CHECK(value == "原始" && accepted == 0 && finished == 0);
    if (life.expired()) return;
    input->editor()->setText("P-101");
    CHECK(input->errorText().empty());
    input->setButtonEnabled(1, false);
    window->frameKeyPress(Key_Return, 0);
    CHECK(life.alive() && !finished && !accepted);
    if (life.expired()) return;
    input->setButtonEnabled(1, true);
    if (action == 0) window->frameKeyPress(Key_Return, 0);
    else if (action == 1) window->frameKeyPress(Key_Escape, 0);
    else if (action == 2) input->buttonAt(1)->clicked.emit();
    else input->buttonAt(0)->clicked.emit();
    if (life.alive()) CHECK(!input->accept());
    for (int i = 0; i < 4; ++i) Application::instance().processEvents();
    CHECK(finished == 1 && life.expired() && !owner.topOverlay());
    if (action % 2 == 0) CHECK(accepted == 1 && value == "P-101" && result == 1);
    else CHECK(!accepted && value == "原始" && result != 1);
}
} // namespace
int main() {
    auto& app = Application::instance();
    if (!app.init()) return 2;
    app.setAnimationsEnabled(false);
    {
        Window owner;
        owner.resize(680, 480);
        owner.show();
        for (int i = 0; i < 100; ++i) run(owner, false, i % 4);
        for (int i = 0; i < 4; ++i) run(owner, true, i);
    }
    int results = 0;
    for (bool native : {false, true}) {
        Guard life;
        {
            Window owner;
            owner.resize(640, 480);
            owner.show();
            auto* dialog = new InputDialog(&owner, "输入", "未确认");
            life = dialog->guard();
            dialog->accepted.connect([&](auto) { ++results; });
            dialog->open(native ? DialogPresentation::NativeWindow : DialogPresentation::Overlay);
        }
        app.processEvents();
        CHECK(life.expired() && results == 0);
    }
    std::printf("input dialog failures=%d\n", failures);
    return failures ? 1 : 0;
}

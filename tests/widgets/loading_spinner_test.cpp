#include "nakedui/core/application.h"
#include "nakedui/core/window.h"
#include "nakedui/widgets/loadingspinner.h"
#include <cstdio>

using namespace nui;
namespace {
int failures = 0;
#define CHECK(expr) do { if (!(expr)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #expr); } } while (0)
struct Counted : LoadingSpinner {
    Counted(Widget* parent, int& count) : LoadingSpinner(parent), count_(count) {}
    bool animate(double dt) override { ++count_; return LoadingSpinner::animate(dt); }
    int& count_;
};
} // namespace
int main() {
    auto& app = Application::instance();
    if (!app.init()) return 2;
    app.setAnimationsEnabled(true);
    app.setReducedMotion(false);
    int calls = 0;
    const int before = Widget::animatedCount();
    {
        Window host;
        host.resize(320, 240);
        auto* panel = new Widget(&host);
        panel->setGeometry(host.rect());
        host.show();
        for (int i = 0; i < 100; ++i) {
            auto* spinner = new Counted(panel, calls);
            spinner->resize(32, 32);
            const auto life = spinner->guard();
            spinner->start();
            spinner->start();
            CHECK(spinner->isAnimated() && Widget::animatedCount() == before + 1);
            const int initial = calls;
            host.frameTick(85);
            CHECK(calls == initial + 1);
            panel->setVisible(false);
            host.frameTick(85);
            CHECK(calls == initial + 1);
            panel->setVisible(true);
            spinner->setVisible(false);
            CHECK(!spinner->isAnimated() && Widget::animatedCount() == before);
            host.frameTick(85);
            CHECK(calls == initial + 1);
            spinner->setVisible(true);
            spinner->setEnabled(false);
            host.frameTick(85);
            CHECK(calls == initial + 1);
            spinner->setEnabled(true);
            app.setReducedMotion(true);
            host.frameTick(85);
            CHECK(calls == initial + 1);
            app.setReducedMotion(false);
            host.frameTick(85);
            CHECK(calls == initial + 2);
            spinner->stop();
            spinner->stop();
            CHECK(!spinner->isRunning());
            host.frameTick(85);
            CHECK(calls == initial + 2);
            spinner->start();
            delete spinner;
            host.frameTick(85);
            CHECK(life.expired() && calls == initial + 2 && Widget::animatedCount() == before);
        }
        (new Counted(panel, calls))->start();
    }
    CHECK(Widget::animatedCount() == before);
    std::printf("spinner calls=%d failures=%d\n", calls, failures);
    return failures ? 1 : 0;
}

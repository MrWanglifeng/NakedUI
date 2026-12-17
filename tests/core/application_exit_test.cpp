#include "nakedui/core/application.h"
#include "nakedui/core/dispatch.h"
#include <windows.h>
#include <cstdio>

int main() {
    auto& app = nui::Application::instance();
    if (!app.init()) return 1;

    // quit() from a posted task runs after the message queue was drained.
    // The last normal message must not become the process exit code.
    nui::post([&] { app.quit(); });
    if (!PostThreadMessageW(GetCurrentThreadId(), WM_APP + 3, 2720, 0)) return 2;
    const int ordinary = app.exec();

    // Either message pump can be the one that dequeues WM_QUIT.
    PostQuitMessage(37);
    app.processEvents();
    const int nested = app.exec();
    PostQuitMessage(29);
    const int direct = app.exec();
    app.quit();
    const int again = app.exec();
    std::printf("ordinary=%d nested=%d direct=%d again=%d\n", ordinary, nested, direct, again);
    return ordinary == 0 && nested == 37 && direct == 29 && again == 0 ? 0 : 3;
}

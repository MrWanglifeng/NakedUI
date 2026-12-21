#include "backend.h"
#include "platform/platform.h"
#include "nakedui/core/dispatch.h"
#include <android/log.h>
#include <algorithm>
#include <cstdio>
#include <map>
#include <utility>

namespace nui {
namespace {
struct Timer { int interval; std::function<void()> callback; };
std::map<int, Timer> timers;
int nextTimer = 0;
Rect screen;
float density = 1.f, refreshRate = 60.f;
std::string filesDir;
std::function<bool(double)> animationTick;
}

namespace android {
AndroidWindow::AndroidWindow(Window*) : scale(density) {}
void AndroidWindow::invalidate() {
    if (dirty) return;
    dirty = true;
    if (visible && attached) postFrame();
}
void configureScreen(int width, int height, float scale, float hz, std::string files) {
    screen = Rect(0, 0, width, height);
    density = scale > 0 ? scale : 1.f;
    refreshRate = hz > 0 ? hz : 60.f;
    filesDir = std::move(files);
}
bool tick(double dt) {
    return animationTick && animationTick(dt);
}
void runTimer(int id) {
    auto it = timers.find(id);
    if (it == timers.end()) return;
    // 回调可以注销自己、销毁窗口或另起计时器。
    auto fn = it->second.callback;
    fn();
    it = timers.find(id);
    if (it != timers.end()) scheduleTimer(id, it->second.interval);
}
}

namespace detail {
WindowImpl* createWindowImpl(Window* window) { return new android::AndroidWindow(window); }
bool platformInit() { return true; }
int platformExec() {
    __android_log_write(ANDROID_LOG_ERROR, "NakedUI", "Android owns the UI loop; do not call Application::exec()");
    return -1;
}
void platformQuit() {
    __android_log_write(ANDROID_LOG_INFO, "NakedUI", "Application exit is controlled by the Activity");
}
int platformStartTimer(int intervalMs, std::function<void()> fn) {
    if (!fn || !isUiThread()) return 0;
    const int interval = std::max(1, intervalMs);
    auto id = ++nextTimer;
    timers.emplace(id, Timer{interval, std::move(fn)});
    android::scheduleTimer(id, interval);
    return id;
}
void platformStopTimer(int id) { timers.erase(id); }
double platformRefreshRate() { return refreshRate; }
bool platformWaitForFrame() { return false; }
void platformSetAnimationTick(std::function<bool(double)> fn) { animationTick = std::move(fn); }
void platformWake() { android::wake(); }
void platformProcessEvents() { if (isUiThread()) dispatchDrain(); }
double platformScaleFactor() { return density; }
int platformScreenCount() { return 1; }
Rect platformScreenRect(int index) { return index == 0 ? screen : Rect(); }
Rect platformScreenWorkRect(int index) { return platformScreenRect(index); }
Rect platformScreenWorkRectAtPoint(int, int) { return screen; }
float platformScreenScale(int index) { return index == 0 ? density : 1.f; }
int platformScreenIndexAtPoint(int, int) { return 0; }
Window* platformWindowAtPoint(int, int) { return nullptr; }
Window* platformWindowAtPointBesides(int, int, void*) { return nullptr; }
void platformRaiseWindow(void*) {}
void platformCursorPos(int* x, int* y) { if (x) *x = 0; if (y) *y = 0; }
bool platformLeftButtonDown() { return false; }
bool platformPickScreenColor(int*, int*, int*) { return false; }
bool platformScreenColorAt(int, int, int*, int*, int*) { return false; }
std::string platformClipboardText() { return android::readClipboard(); }
// Java 侧 readClipboard 拿不到"剪贴板里是否真有文本"，只能按内容是否为空近似。
bool platformReadClipboardText(std::string& text) {
    text = android::readClipboard();
    return !text.empty();
}
// Java 侧 writeClipboard 是 void：这里只能表示"已提交给宿主"，写失败无法感知。
// owner 是 Windows 用来指定剪贴板属主窗口的，Android 没有对应概念。
bool platformClipboardSetText(const std::string& text, void* /*owner*/) {
    android::writeClipboard(text);
    return true;
}
std::vector<std::string> platformDriveRoots() {
    return filesDir.empty() ? std::vector<std::string>{} : std::vector<std::string>{filesDir};
}
bool platformRecyclePath(const std::string&) { return false; }
bool platformRenamePath(const std::string& from, const std::string& to) {
    return !from.empty() && !to.empty() && std::rename(from.c_str(), to.c_str()) == 0;
}
}
}

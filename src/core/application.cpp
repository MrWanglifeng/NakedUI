#include "nakedui/core/application.h"

#include "nakedui/anim/anim.h"
#include "nakedui/core/dispatch.h"
#include "nakedui/core/window.h"
#include "platform/platform.h"

#include <algorithm>
#include <vector>

namespace nui {

namespace {
std::vector<Window*>& windowRegistry() {
    static std::vector<Window*> registry;
    return registry;
}
} // namespace

Application& Application::instance() {
    static Application app;
    return app;
}

bool Application::init() {
    if (initialized_) return true;
    // UI 线程在这条语句上确定：Application::init() 必须在主线程调，之后不再变
    markUiThread();
    initialized_ = detail::platformInit();
    if (initialized_) {
        // 平台只负责「什么时候该出下一帧」，具体哪些控件在动由内核决定。
        // 三层动画统一在这里推进：tween 层（属性动画）→ 控件帧回调 → 浮层树。
        detail::platformSetAnimationTick([](double dtMs) {
            bool active = false;
            // 1) 全局 tween 队列：一次遍历推进所有属性动画，结束的自动摘除
            if (anim::tickAll(dtMs)) active = true;
            // 2) 各窗口的控件帧回调（随刷新率触发的自定义动画）
            for (Window* w : windowRegistry()) {
                if (w && w->frameTick(dtMs)) active = true;
            }
            return active;
        });
    }
    return initialized_;
}

void Application::setTheme(const Theme& t) {
    theme_ = t;
    for (Window* w : windowRegistry()) {
        if (!w) continue;
        w->notifyStyleChanged();                 // 主控件树：级联标脏
        for (Widget* o : w->overlays()) {
            if (o) o->notifyStyleChanged();      // 浮层不进 children_，要单独通知
        }
    }
}

void Application::setThemeDensity(Density d) {
    theme_.setDensity(d);
    for (Window* w : windowRegistry()) {
        if (!w) continue;
        w->notifyStyleChanged();
        for (Widget* o : w->overlays()) {
            if (o) o->notifyStyleChanged();
        }
    }
}

double Application::refreshRate() const { return detail::platformRefreshRate(); }

int Application::screenCount() const { return detail::platformScreenCount(); }

double Application::screenScale(int index) const {
    if (index < 0 || index >= detail::platformScreenCount()) return scaleFactor();
    return static_cast<double>(detail::platformScreenScale(index));
}

Rect Application::screenRect(int index) const { return detail::platformScreenRect(index); }

int Application::screenAt(const Point& globalPos) const {
    return detail::platformScreenIndexAtPoint(globalPos.x, globalPos.y);
}

int Application::exec() {
    if (!initialized_) init();
    const int code = detail::platformExec();
    // 队列里还可能躺着"退出前最后一次投递"；退出通知要排在它们后面，
    // 否则宿主在 aboutToQuit 里刚存好的状态会被后面的任务改回去。
    detail::dispatchDrain();
    aboutToQuit.emit();
    return code;
}

void Application::quit() { detail::platformQuit(); }

void Application::processEvents() {
    if (!initialized_) return;
    detail::platformProcessEvents();
}

void Application::setAppName(const std::string& name) { appName_ = name; }

int Application::startTimer(int intervalMs, std::function<void()> fn) {
    return detail::platformStartTimer(intervalMs, std::move(fn));
}

void Application::stopTimer(int id) { detail::platformStopTimer(id); }

double Application::scaleFactor() const { return detail::platformScaleFactor(); }

void Application::registerWindow(Window* w) {
    auto& reg = windowRegistry();
    if (std::find(reg.begin(), reg.end(), w) == reg.end()) reg.push_back(w);
}

void Application::unregisterWindow(Window* w) {
    auto& reg = windowRegistry();
    reg.erase(std::remove(reg.begin(), reg.end(), w), reg.end());
}

bool Application::hasVisibleWindow() const {
    for (Window* w : windowRegistry()) {
        if (w && w->isShown()) return true;
    }
    return false;
}

} // namespace nui
// NakedUI - 换屏 / 缩放变化通知验收
//
// 需要一个真窗口（换屏查询走平台层），所以这里建 Window 但不 show：
// 平台初始化在 Application::init()，建窗前调一次。
// 钉住的事：
//   1. 缩放变了 → 整棵树都收到 DpiChangeEvent，且信号带新旧值；
//   2. 换屏（DPI 不变）→ 整棵树收到 ScreenChangeEvent，信号带屏序号与矩形；
//   3. 浮层（overlay）也在通知范围内；
//   4. 控件的过滤器能在自己的 dpiChangeEvent 之前把通知截住。
#include "nakedui/core/application.h"
#include "nakedui/core/event.h"
#include "nakedui/core/widget.h"
#include "nakedui/core/window.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const char* what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what, detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

struct Log {
    std::vector<std::string> lines;
    void add(const std::string& s) { lines.push_back(s); }
    int count(const std::string& prefix) const {
        int n = 0;
        for (const auto& s : lines) {
            if (s.rfind(prefix, 0) == 0) ++n;
        }
        return n;
    }
    std::string join() const {
        std::string out;
        for (const auto& s : lines) {
            if (!out.empty()) out += "|";
            out += s;
        }
        return out;
    }
};

class Probe : public Widget {
public:
    explicit Probe(Log& log, const char* tag) : log_(log), tag_(tag) {}
    void dpiChangeEvent(DpiChangeEvent& e) override {
        log_.add(std::string(tag_) + ":dpi:" + std::to_string(e.oldScale()) + "->" +
                 std::to_string(e.newScale()));
    }
    void screenChangeEvent(ScreenChangeEvent& e) override {
        log_.add(std::string(tag_) + ":screen:" + std::to_string(e.index()) + ":" +
                 std::to_string(e.screenRect().w) + "x" + std::to_string(e.screenRect().h));
    }

private:
    Log& log_;
    const char* tag_;
};

class EatDpi : public EventFilter {
public:
    explicit EatDpi(Log& log) : log_(log) {}
    bool eventFilter(Widget&, Event& e) override {
        if (e.type() != EventType::DpiChange) return false;
        log_.add("filter:eat-dpi");
        return true;
    }

private:
    Log& log_;
};

class Container : public Widget {
public:
    explicit Container(Log& log) : log_(log) {}
    void dpiChangeEvent(DpiChangeEvent&) override { log_.add("container:dpi"); }

private:
    Log& log_;
};

} // namespace

int main() {
    Application::instance().init();

    std::printf("[1] 显示器查询\n");
    {
        const int n = Application::instance().screenCount();
        check(n >= 1, "至少一块屏", std::to_string(n));
        const Rect r = Application::instance().screenRect(0);
        check(r.w > 0 && r.h > 0, "主屏矩形有效", std::to_string(r.w) + "x" + std::to_string(r.h));
        const double s = Application::instance().screenScale(0);
        check(s > 0.5 && s <= 4.0, "主屏缩放合理", std::to_string(s));
        check(Application::instance().screenScale(99) == Application::instance().scaleFactor(),
              "越界序号回落到主屏缩放");
        check(Application::instance().screenRect(99).isEmpty(), "越界序号返回空矩形");
        check(Application::instance().screenAt(Point(1, 1)) == 0, "主屏左上角归到 0 号屏");
    }

    std::printf("\n[2] DPI 变化：整棵树收到事件\n");
    {
        Log log;
        Window win("screen_event_test");
        // 子控件用 new：Window 析构会按 children_ 释放，栈对象会先死一步（悬空指针）
        auto* root = new Container(log);
        auto* a = new Probe(log, "a");
        auto* b = new Probe(log, "b");
        win.addChild(root);
        root->addChild(a);
        root->addChild(b);

        int sigOld = 0, sigNew = 0;
        win.dpiChanged.connect([&sigOld, &sigNew](float o, float n) {
            sigOld = static_cast<int>(o * 100);
            sigNew = static_cast<int>(n * 100);
        });

        // 直接把窗口的 scale_ 拨到 1.0，再发 1.5 → 一定"真的变了"
        win.frameDpiChanged(1.f);
        log.lines.clear();
        win.frameDpiChanged(1.5f, Rect(0, 0, 800, 600));
        check(sigOld == 100 && sigNew == 150, "dpiChanged 信号带新旧缩放", log.join());
        check(log.count("container:dpi") == 1, "容器收到一次", log.join());
        check(log.count("a:dpi:1.000000->1.500000") == 1, "子控件 a 收到新值", log.join());
        check(log.count("b:dpi:1.000000->1.500000") == 1, "子控件 b 收到新值", log.join());
        check(win.scaleFactor() > 1.4f, "窗口缩放已更新");

        // 同一个值再来一次：不该重复通知
        log.lines.clear();
        win.frameDpiChanged(1.5f);
        check(log.lines.empty(), "同值不重发", log.join());
    }

    std::printf("\n[3] 换屏（DPI 可能不变）\n");
    {
        Log log;
        Window win("screen_change_test");
        win.frameDpiChanged(1.f);
        auto* root = new Container(log);
        auto* a = new Probe(log, "a");
        win.addChild(root);
        root->addChild(a);

        int idx = -1, w = 0;
        win.screenChanged.connect([&idx, &w](int i, const Rect& r, float) {
            idx = i;
            w = r.w;
        });
        win.frameScreenChanged(1, Rect(1920, 0, 2560, 1440), 1.f, Rect(0, 0, 800, 600));
        check(idx == 1 && w == 2560, "screenChanged 信号带序号与矩形",
              std::to_string(idx) + "/" + std::to_string(w));
        check(log.count("a:screen:1:2560x1440") == 1, "控件收到换屏事件", log.join());
        check(log.count("container:dpi") == 0, "换屏不冒充 DPI 变化", log.join());
    }

    std::printf("\n[4] 浮层也在通知范围内\n");
    {
        Log log;
        Window win("overlay_test");
        auto* ov = new Probe(log, "overlay");
        ov->setGeometry(Rect(10, 10, 100, 100));
        win.addOverlay(ov);
        win.frameDpiChanged(1.f);
        log.lines.clear();
        win.frameDpiChanged(2.f);
        check(log.count("overlay:dpi") == 1, "浮层收到 DPI 事件", log.join());
        win.removeOverlay(ov);
    }

    std::printf("\n[5] 过滤器可以截住通知\n");
    {
        Log log;
        Window win("filter_test");
        auto* p = new Probe(log, "p");
        EatDpi* eat = new EatDpi(log);   // 过滤器不归控件持有，跟着测试活到底
        p->installEventFilter(eat);
        win.addChild(p);
        win.frameDpiChanged(1.f);
        log.lines.clear();
        win.frameDpiChanged(1.25f);
        check(log.count("filter:eat-dpi") == 1, "过滤器先看到通知", log.join());
        check(log.count("p:dpi") == 0, "控件自己的虚函数没被调用", log.join());
    }

    std::printf("\n%s fails=%d\n", g_fails == 0 ? "OK" : "FAILED", g_fails);
    return g_fails == 0 ? 0 : 1;
}

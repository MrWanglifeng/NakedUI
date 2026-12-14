// NakedUI - 事件体系验收：Event 基类 / eventFilter / event() 分发 / 系统通知
//
// 不建窗口（无平台依赖）：Widget 与事件都由测试直接构造、直接 sendEvent。
// 钉住三件事：
//   1. 类型标签能把 MouseEvent/KeyEvent/DropEvent 归到同一个入口；
//   2. 过滤器先于控件自己的虚函数跑，吃掉之后虚函数**一次都不跑**；
//   3. 换屏 / DPI 变化这类系统通知能沿着已有的 event() 通路落到控件手上。
#include "nakedui/core/event.h"
#include "nakedui/core/widget.h"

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

// 记录"谁在什么时候被调用"，顺序也是断言的一部分
struct Recorder {
    std::vector<std::string> log;
    void add(const std::string& s) { log.push_back(s); }
    std::string join() const {
        std::string out;
        for (const auto& s : log) {
            if (!out.empty()) out += ",";
            out += s;
        }
        return out;
    }
};

class Probe : public Widget {
public:
    explicit Probe(Recorder& r) : rec_(r) {}
    bool mousePressEvent(MouseEvent& e) override {
        rec_.add("press");
        if (swallowPress_) e.accept();
        return returnPress_;
    }
    bool wheelEvent(MouseEvent& e) override {
        rec_.add("wheel:" + std::to_string(e.wheelDelta()));
        return returnWheel_;
    }
    bool keyPressEvent(KeyEvent& e) override {
        rec_.add("key:" + std::to_string(e.key()));
        return returnKey_;
    }
    bool charInputEvent(KeyEvent& e) override {
        rec_.add("char:" + e.text());
        return true;
    }
    bool dropEvent(DropEvent& e) override {
        rec_.add("drop:" + e.firstFile());
        return dropReturn_;
    }
    void resizeEvent(const Size& oldSize) override {
        rec_.add("resize:" + std::to_string(oldSize.w) + "x" + std::to_string(oldSize.h) + "->" +
                 std::to_string(geometry().w) + "x" + std::to_string(geometry().h));
    }
    void screenChangeEvent(ScreenChangeEvent& e) override {
        rec_.add("screen:" + std::to_string(e.index()) + "@" + std::to_string(e.scale()));
    }
    void dpiChangeEvent(DpiChangeEvent& e) override {
        rec_.add("dpi:" + std::to_string(e.oldScale()) + "->" + std::to_string(e.newScale()));
    }

    bool returnPress_ = false;
    bool returnWheel_ = false;
    bool returnKey_ = false;
    bool dropReturn_ = false;
    bool swallowPress_ = false;

private:
    Recorder& rec_;
};

class Filter : public EventFilter {
public:
    Filter(Recorder& r, const char* tag) : rec_(r), tag_(tag) {}
    bool eventFilter(Widget& w, Event& e) override {
        rec_.add(std::string("filter:") + tag_ + ":" + std::to_string(static_cast<int>(e.type())));
        ++seen;
        if (swallowType && e.type() == *swallowType) {
            rec_.add(std::string("filter:") + tag_ + ":eat");
            return true;
        }
        return false;
    }
    int seen = 0;
    const EventType* swallowType = nullptr;

private:
    Recorder& rec_;
    const char* tag_;
};

enum { TypeMousePress = static_cast<int>(EventType::MousePress), TypeWheel = static_cast<int>(EventType::Wheel) };

} // namespace

int main() {
    std::printf("[1] 类型标签\n");
    {
        MouseEvent m(MousePress, Point(1, 2), Point(3, 4), MouseButton::Left, LeftButton, 0, NoModifier);
        check(m.type() == EventType::MousePress, "MousePress 归到 MousePress");
        check(static_cast<int>(m.type()) == TypeMousePress, "类型值与常量一致");
        MouseEvent w(MouseWheel, Point(0, 0), Point(0, 0), MouseButton::None, NoButton, 120, NoModifier);
        check(w.type() == EventType::Wheel, "滚轮归到 Wheel");
        check(static_cast<int>(w.type()) == TypeWheel, "Wheel 类型值");
        KeyEvent k(Key_Return, NoModifier, std::string());
        check(k.type() == EventType::KeyPress, "按键默认 KeyPress");
        KeyEvent c(0, 0, std::string("你"), EventType::CharInput);
        check(c.type() == EventType::CharInput, "字符输入可标 CharInput");
        DropEvent d({std::string("a.pdf")}, Point(0, 0), 0);
        check(d.type() == EventType::Drop, "拖放归到 Drop");
        check(!d.isAccepted() && !d.isHandled(), "默认没人认领");
        d.accept();
        check(d.isHandled(), "accept 后算认领");
    }

    std::printf("\n[2] event() 按类型转发\n");
    {
        Recorder r;
        Probe p(r);
        MouseEvent m(MousePress, Point(0, 0), Point(0, 0), MouseButton::Left, LeftButton, 0, NoModifier);
        const bool handled = p.sendEvent(m);
        check(!handled, "虚函数 return false → sendEvent 也 false", r.join());
        check(r.join() == "press", "落到 mousePressEvent", r.join());

        Recorder r2;
        Probe p2(r2);
        p2.returnWheel_ = true;
        MouseEvent w(MouseWheel, Point(0, 0), Point(0, 0), MouseButton::None, NoButton, 240, NoModifier);
        check(p2.sendEvent(w), "虚函数 return true → sendEvent true");
        check(r2.join() == "wheel:240", "实参原样送达", r2.join());

        Recorder r3;
        Probe p3(r3);
        KeyEvent c(0, 0, std::string("ab"), EventType::CharInput);
        check(p3.sendEvent(c), "CharInput 走 charInputEvent");
        check(r3.join() == "char:ab", "字符文本保留", r3.join());

        Recorder r4;
        Probe p4(r4);
        DropEvent d({std::string("x.pdf")}, Point(9, 9), 0);
        p4.dropReturn_ = true;
        check(p4.sendEvent(d), "Drop 走 dropEvent");
        check(r4.join() == "drop:x.pdf", "文件名保留", r4.join());
    }

    std::printf("\n[3] 过滤器先跑，可整条吃掉\n");
    {
        Recorder r;
        Probe p(r);
        Filter f(r, "A");
        const EventType press = EventType::MousePress;
        f.swallowType = &press;
        p.installEventFilter(&f);
        MouseEvent m(MousePress, Point(0, 0), Point(0, 0), MouseButton::Left, LeftButton, 0, NoModifier);
        check(p.sendEvent(m), "过滤器吃掉 → sendEvent true");
        check(r.join() == "filter:A:1,filter:A:eat", "只有过滤器跑了（virtual 一次都没进）", r.join());
        check(p.hasEventFilter(), "过滤器挂在控件上");

        Recorder r2;
        Probe p2(r2);
        Filter g(r2, "B");
        p2.installEventFilter(&g);
        MouseEvent m2(MousePress, Point(0, 0), Point(0, 0), MouseButton::Left, LeftButton, 0, NoModifier);
        check(!p2.sendEvent(m2), "过滤器放行 → 看控件返回值");
        check(r2.join() == "filter:B:1,press", "过滤器在虚函数之前", r2.join());

        // 多个过滤器按安装顺序跑，第一个吃下的赢
        Recorder r3;
        Probe p3(r3);
        Filter f1(r3, "1");
        Filter f2(r3, "2");
        const EventType wheel = EventType::Wheel;
        f2.swallowType = &wheel;
        p3.installEventFilter(&f1);
        p3.installEventFilter(&f2);
        MouseEvent w(MouseWheel, Point(0, 0), Point(0, 0), MouseButton::None, NoButton, 120, NoModifier);
        check(p3.sendEvent(w), "第二个过滤器吃下滚轮");
        check(r3.join() == "filter:1:5,filter:2:5,filter:2:eat", "顺序 = 安装顺序", r3.join());

        // 卸掉过滤器后回到裸控件
        p3.removeEventFilter(&f1);
        p3.removeEventFilter(&f2);
        check(!p3.hasEventFilter(), "removeEventFilter 生效");
    }

    std::printf("\n[4] 系统通知：换屏 / DPI\n");
    {
        Recorder r;
        Probe p(r);
        ScreenChangeEvent s(1, Rect(1920, 0, 2560, 1440), 1.5f, Rect(100, 100, 800, 600));
        check(p.sendEvent(s), "换屏通知被认领");
        check(r.join() == "screen:1@1.500000", "屏幕序号与缩放送达", r.join());

        Recorder r2;
        Probe p2(r2);
        DpiChangeEvent d(1.f, 2.f, Rect(0, 0, 100, 50));
        check(p2.sendEvent(d), "DPI 通知被认领");
        check(r2.join() == "dpi:1.000000->2.000000", "新旧缩放送达", r2.join());

        // 过滤器能拦住系统通知：这就是"在控件前面先看一眼"的用处
        Recorder r3;
        Probe p3(r3);
        Filter f(r3, "win");
        const EventType dpi = EventType::DpiChange;
        f.swallowType = &dpi;
        p3.installEventFilter(&f);
        DpiChangeEvent d2(1.f, 1.25f, Rect());
        check(p3.sendEvent(d2), "过滤器吃掉 DPI 通知");
        check(r3.join() == "filter:win:17,filter:win:eat", "控件没收到（只有过滤器日志）", r3.join());
    }

    std::printf("\n[5] 结构事件：resize 走同一条通路\n");
    {
        Recorder r;
        Probe p(r);
        p.resize(120, 40);       // 走 setGeometry：自己会发一次 resizeEvent
        r.log.clear();
        ResizeEvent e(Size(64, 32), Size(120, 40));
        p.sendEvent(e);
        check(r.join() == "resize:64x32->120x40", "resizeEvent 收到旧尺寸与新尺寸", r.join());
    }

    std::printf("\n[6] filteredBy：沿父链预判\n");
    {
        Recorder r;
        Widget root;
        Probe child(r);
        root.addChild(&child);
        Filter f(r, "root");
        const EventType wheel = EventType::Wheel;
        f.swallowType = &wheel;
        root.installEventFilter(&f);
        MouseEvent w(MouseWheel, Point(0, 0), Point(0, 0), MouseButton::None, NoButton, 120, NoModifier);
        check(child.filteredBy(w), "子控件能沿父链找到会吃掉的过滤器");
        check(w.isFiltered(), "预判时事件被标记 filtered");
        MouseEvent m(MousePress, Point(0, 0), Point(0, 0), MouseButton::Left, LeftButton, 0, NoModifier);
        check(!child.filteredBy(m), "其它类型不被拦");
    }

    std::printf("\n%s fails=%d\n", g_fails == 0 ? "OK" : "FAILED", g_fails);
    return g_fails == 0 ? 0 : 1;
}

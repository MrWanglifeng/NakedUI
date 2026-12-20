// NakedUI - 滚动视口单测：滚动不改变几何、坐标换算、命中裁剪
// 期望输出末行 fails=0。
#include "nakedui/anim/anim.h"
#include "nakedui/core/event.h"
#include "nakedui/widgets/panel.h"
#include "nakedui/widgets/scrollarea.h"

#include <cstdio>
#include <memory>
#include <string>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const std::string& tag, const std::string& detail) {
    if (!ok) ++g_fails;
    std::printf("%s %-36s %s\n", ok ? "PASS" : "FAIL", tag.c_str(), detail.c_str());
}

void expectInt(const char* tag, int got, int want) {
    char buf[160];
    std::snprintf(buf, sizeof buf, "got=%d want=%d", got, want);
    check(got == want, tag, buf);
}

void expectRect(const char* tag, const Rect& got, const Rect& want) {
    char buf[200];
    std::snprintf(buf, sizeof buf, "got=(%d,%d,%d,%d) want=(%d,%d,%d,%d)", got.x, got.y, got.w, got.h, want.x,
                  want.y, want.w, want.h);
    check(got == want, tag, buf);
}

} // namespace

int main() {
    // 视口 200×150（竖直滚动条占位后宽度 190），内容 190×600 → 纵向可滚 450
    auto* scroll = new ScrollArea();
    scroll->setGeometry(Rect(0, 0, 200, 150));
    auto* content = new Panel();
    // 宽度比"视口减滚动条"还宽的话内容会横向溢出（这是 ScrollArea 的既有行为），
    // 这里给 150 让宽度交给视口决定，测的是纵向滚动
    content->setMinimumSize(Size(150, 600));
    scroll->setContent(content);
    // 内容里放一个子控件（托管给内容）
    auto* child = new Panel();
    child->setParent(content);
    child->setGeometry(Rect(10, 20, 30, 40));

    const Rect viewport = scroll->viewport();
    const Size contentSize = scroll->contentSize();
    std::printf("       viewport=(%d,%d,%d,%d) content=(%d,%d) maxScrollY=%d\n", viewport.x, viewport.y,
                viewport.w, viewport.h, contentSize.w, contentSize.h, scroll->maximumScrollY());

    std::printf("\n[1] 内容尺寸与最大滚动量\n");
    expectInt("viewport 高 = 视口高", viewport.h, 150);
    expectInt("内容高 = 600", contentSize.h, 600);
    expectInt("内容宽不小于视口", contentSize.w >= viewport.w ? 1 : 0, 1);
    expectInt("最大滚动量", scroll->maximumScrollY(), contentSize.h - viewport.h);
    expectInt("横向不可滚", scroll->maximumScrollX(), 0);

    std::printf("\n[2] 滚动不改几何\n");
    const Rect geoBefore = content->geometry();
    const Rect childBefore = child->geometry();
    scroll->setScrollOffset(0, 100);
    expectInt("scrollY", scroll->scrollY(), 100);
    expectRect("内容 geometry 未动", content->geometry(), geoBefore);
    expectRect("子控件 geometry 未动", child->geometry(), childBefore);
    expectInt("childOffset 取反", scroll->childOffset().y, -100);

    std::printf("\n[3] 坐标换算跟着滚动走\n");
    expectRect("滚动 100 后子控件窗口矩形", child->windowRect(), Rect(10, 20 - 100, 30, 40));
    const Point g = child->mapToGlobal(Point(0, 0));
    const Rect wr = child->windowRect();
    expectInt("mapToGlobal 与 windowRect 一致 x", g.x, wr.x);
    expectInt("mapToGlobal 与 windowRect 一致 y", g.y, wr.y);

    std::printf("\n[4] 滚动量夹紧\n");
    scroll->setScrollOffset(0, 99999);
    expectInt("超过上限被夹住", scroll->scrollY(), scroll->maximumScrollY());
    scroll->setScrollOffset(0, -50);
    expectInt("负数归零", scroll->scrollY(), 0);
    scroll->setScrollOffset(500, 0);
    expectInt("横向也不越界", scroll->scrollX(), 0);

    std::printf("\n[5] 视口外不参与命中测试\n");
    scroll->setScrollOffset(0, 0);
    // 子控件在内容坐标 y=20..60，视口 0..150：可见
    check(scroll->childAt(Point(15, 30)) == child, "视口内命中子控件", "child");
    scroll->setScrollOffset(0, 400);
    // 内容上移 400，子控件落到视口外（y = 20-400 = -380）
    check(scroll->childAt(Point(15, 30)) != child, "滚出视口后不再命中", "not child");
    check(scroll->childAt(Point(15, 500)) == nullptr, "视口以下的点落空", "nullptr");

    std::printf("\n[6] 内容比视口小\n");
    auto* small = new ScrollArea();
    small->setGeometry(Rect(0, 0, 300, 300));
    auto* tiny = new Panel();
    tiny->setMinimumSize(Size(50, 50));
    small->setContent(tiny);
    expectInt("不可滚动", small->maximumScrollY(), 0);
    small->setScrollOffset(0, 120);
    expectInt("滚不动就停在 0", small->scrollY(), 0);

    std::printf("\n[7] 滚动条策略与浮层显形\n");
    {
        auto s = std::make_unique<ScrollArea>();
        s->setGeometry(Rect(0, 0, 300, 200));
        auto* c = new Panel();
        c->setMinimumSize(Size(100, 800));   // 只能竖着滚
        s->setContent(c);

        // 默认：AsNeeded + 浮层（不占视口）；切到预留模式才扣条宽（9dp + 3dp）
        check(s->verticalBarShown(), "内容高于视口 → 竖条需要", "on");
        check(!s->horizontalBarShown(), "宽度没超 → 横条不要", "off");
        expectInt("默认浮层模式不占视口", s->viewport().w, 300);

        s->setScrollBarOverlay(false);
        expectInt("预留模式扣掉条宽", s->viewport().w, 300 - s->dp(9) - s->dp(3));

        s->setVerticalScrollBarPolicy(ScrollView::BarPolicy::AlwaysOff);
        check(!s->verticalBarShown(), "AlwaysOff 不再需要", "off");
        expectInt("AlwaysOff 不占边", s->viewport().w, 300);

        // 始终显示 = 装得下也占着那条边：窗口缩小/内容变宽时条子仍在窗口内
        s->setVerticalScrollBarPolicy(ScrollView::BarPolicy::AlwaysOn);
        check(s->verticalBarShown(), "AlwaysOn 一直在", "on");
        expectInt("AlwaysOn 也占边", s->viewport().w, 300 - s->dp(9) - s->dp(3));

        // 浮层：不占视口、静止 4dp 细且透明，悬停进边缘带才显形加宽到 9dp
        s->setScrollBarOverlay(true);
        expectInt("浮层不占视口", s->viewport().w, 300);
        expectInt("静止态 4dp", s->barThickness(), s->dp(4));
        check(s->barReveal() < 0.01f, "静止态完全隐藏", std::to_string(s->barReveal()));

        MouseEvent over(MouseAction::MouseMove, Point(297, 100), Point(0, 0), MouseButton::None, 0, 0, NoModifier);
        s->mouseMoveEvent(over);
        check(s->barHovered(), "压到右边缘带：命中", "on");
        anim::tickAll(200.0);
        check(s->barReveal() > 0.9f, "显形进度拉满", std::to_string(s->barReveal()));
        expectInt("悬停后加宽到 9dp", s->barThickness(), s->dp(9));

        MouseEvent away(MouseAction::MouseMove, Point(100, 100), Point(0, 0), MouseButton::None, 0, 0, NoModifier);
        s->mouseMoveEvent(away);
        anim::tickAll(200.0);
        check(!s->barHovered(), "离开边缘带", "off");
        expectInt("回到 4dp", s->barThickness(), s->dp(4));

        // 常驻预留也走同一套"平时细、悬停加宽"：只是粗细变，预留格子不动 → 视口不抖
        s->setScrollBarOverlay(false);
        anim::tickAll(200.0);
        expectInt("预留静止也是 4dp", s->barThickness(), s->dp(4));
        expectInt("预留格子恒为 9dp", s->barReserveThickness(), s->dp(9));
        expectInt("预留态视口不随悬停变", s->viewport().w, 300 - s->dp(9) - s->dp(3));
        s->observePointerMove(Point(297, 100));
        anim::tickAll(200.0);
        check(s->barHovered(), "旁听通道：压到边缘带也命中", "on");
        expectInt("预留悬停加宽到 9dp", s->barThickness(), s->dp(9));
        expectInt("加宽不改变视口", s->viewport().w, 300 - s->dp(9) - s->dp(3));

        // 显形后边缘带接管命中（像 Qt 里滚动条是独立子控件）；静止隐藏时不抢
        s->observePointerMove(Point(100, 100));
        anim::tickAll(200.0);
        s->setScrollBarOverlay(true);
        anim::tickAll(200.0);
        check(s->childAt(Point(297, 100)) != s.get(), "浮层静止隐藏时不抢命中", "pass through");
        s->observePointerMove(Point(297, 100));
        anim::tickAll(200.0);
        check(s->childAt(Point(297, 100)) == s.get(), "浮层显形后边缘带接管命中", "captured");

        // 捕捉带与绘制粗细解耦：条只画 4dp，命中却按 20dp 的整条边缘带算
        s->observePointerMove(Point(100, 100));
        anim::tickAll(300.0);
        expectInt("捕捉带默认 20dp", s->barHitThickness(), 20);
        expectInt("画出来的条仍是 4dp", s->barThickness(), s->dp(4));
        s->setScrollBarOverlay(false);
        anim::tickAll(200.0);
        check(s->childAt(Point(283, 100)) == s.get(), "距边 17dp 仍在捕捉带内", "captured");
        s->setBarHitThickness(8);
        check(s->childAt(Point(283, 100)) != s.get(), "调窄捕捉带后同一点落空", "pass through");
        s->setBarHitThickness(20);

        // 光标刚压上边缘带就按下（130ms 显形动画还没跑）：也必须接管，
        // 否则"移过去立刻点"会被内容吃掉 —— 这正是之前难捕捉的根因
        s->setScrollBarOverlay(true);
        s->setScrollOffset(0, 0);
        s->observePointerMove(Point(100, 100));
        anim::tickAll(300.0);
        s->observePointerMove(Point(295, 20));
        check(s->barReveal() < 0.2f, "显形动画尚未推进", std::to_string(s->barReveal()));
        MouseEvent down(MouseAction::MousePress, Point(295, 20), Point(0, 0), MouseButton::Left, 0, 0,
                        NoModifier);
        check(s->mousePressEvent(down), "隐藏态按在带上即接管", "accepted");
        MouseEvent drag(MouseAction::MouseMove, Point(295, 120), Point(0, 0), MouseButton::Left, 0, 0,
                        NoModifier);
        s->mouseMoveEvent(drag);
        check(s->scrollY() > 0, "接管后能直接拖条", std::to_string(s->scrollY()));
        MouseEvent up(MouseAction::MouseRelease, Point(295, 120), Point(0, 0), MouseButton::Left, 0, 0,
                      NoModifier);
        s->mouseReleaseEvent(up);
    }

    delete small;
    delete scroll;

    std::printf("\nfails=%d\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}
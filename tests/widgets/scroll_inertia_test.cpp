// NakedUI - 滚动惯性专项测试
// 目标：
//   1) 总开关默认关闭；关闭时滚轮行为与历史逐字节一致（一拨到位）；
//   2) 打开后：滚轮只改目的地，位置要等帧推进（anim::tickAll + paintTreeCulled）才动；
//   3) 连续两次反向滚轮：落点是第二次的目标，中途不越过 0；
//   4) 滑行中拖条 / ensureVisible / setScrollOffset：立即到位且滑行被取消；
//   5) 关闭开关或打开「减少动画」后拨轮：立即到位；
//   6) Shift + 滚轮走横向，同样受开关控制。
// 期望输出末行 fails=0。
#include "nakedui/anim/anim.h"
#include "nakedui/core/application.h"
#include "nakedui/core/event.h"
#include "nakedui/core/window.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/widgets/panel.h"
#include "nakedui/widgets/scrollarea.h"
#include "raster/display_list_canvas.h"

#include <cstdio>
#include <string>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const std::string& tag, const std::string& detail) {
    if (!ok) ++g_fails;
    std::printf("%s %-40s %s\n", ok ? "PASS" : "FAIL", tag.c_str(), detail.c_str());
}

void expectInt(const char* tag, int got, int want) {
    char buf[160];
    std::snprintf(buf, sizeof buf, "got=%d want=%d", got, want);
    check(got == want, tag, buf);
}

MouseEvent wheel(int delta, int modifiers = 0) {
    return MouseEvent(MouseWheel, Point(20, 20), Point(20, 20), MouseButton::None, 0, delta, modifiers);
}

// 拨一格滚轮（wheelEvent 要非 const 引用，这里给个具名对象）
void spin(ScrollArea& v, int delta, int modifiers = 0) {
    MouseEvent e = wheel(delta, modifiers);
    v.wheelEvent(e);
}

// 推进动画 + 画一帧（滑行是在绘制前落地的，所以必须真的画一帧）
void frame(ScrollArea& v, double dtMs) {
    anim::tickAll(dtMs);
    DisplayList cmds;
    DisplayListCanvas c(cmds, v.rect(), 1.0f);
    v.paintTree(c);
}

ScrollArea* makeScroll(Size viewport, Size content) {
    auto* scroll = new ScrollArea();
    scroll->setGeometry(Rect(0, 0, viewport.w, viewport.h));
    auto* panel = new Panel();
    panel->setMinimumSize(content);
    scroll->setContent(panel);
    return scroll;
}

} // namespace

int main() {
    Application::instance().init();

    std::printf("\n[1] 总开关默认关闭\n");
    check(Application::instance().scrollInertia() == false, "库默认不启用惯性", "");

    auto* v = makeScroll(Size(200, 150), Size(150, 600));
    const int maxY = v->maximumScrollY();
    const int step = v->scrollStep();

    std::printf("\n[2] 关闭时：一拨到位（守住旧行为）\n");
    v->setScrollOffset(0, 0);
    spin(*v, -120);
    expectInt("滚轮当帧就到目标", v->scrollY(), step);

    std::printf("\n[3] 打开后：滚轮只改目的地\n");
    Application::instance().setScrollInertia(true);
    v->setScrollOffset(0, 0);
    spin(*v, -120);
    expectInt("拨轮当帧位置不动", v->scrollY(), 0);
    frame(*v, 16.0);
    const int mid = v->scrollY();
    check(mid > 0 && mid < step, "一帧后处于 0 与目标之间", std::to_string(mid) + " in (0," + std::to_string(step) + ")");
    for (int i = 0; i < 14; ++i) frame(*v, 16.0);
    expectInt("滑行结束等于目标", v->scrollY(), step);

    std::printf("\n[4] 连续反向拨轮：落点是第二次的目标\n");
    v->setScrollOffset(0, 300);
    spin(*v, -120);   // 目标 300+step
    frame(*v, 16.0);
    const int afterFirst = v->scrollY();
    check(afterFirst > 300, "第一次拨轮先往前走", std::to_string(afterFirst));
    // 第二次反向：从当前位置重新起一段，目标是 300
    spin(*v, 120);
    int prev = v->scrollY();
    bool monotonic = true;
    for (int i = 0; i < 14; ++i) {
        frame(*v, 16.0);
        const int now = v->scrollY();
        if (now > prev) monotonic = false;
        prev = now;
    }
    check(monotonic, "反向滑行中不回跳", std::to_string(prev));
    expectInt("反向落点 = 第二次的目标", v->scrollY(), 300);

    std::printf("\n[5] 滑行被显式滚动打断\n");
    v->setScrollOffset(0, 0);
    spin(*v, -120);
    frame(*v, 16.0);
    v->scrollTo(0, 500);   // 拖条/键盘/代码走同一条路径：先停滑再到位
    const int afterJump = v->scrollY();
    check(afterJump == v->maximumScrollY(), "scrollTo 立即到位（夹到上限）", std::to_string(afterJump));
    frame(*v, 100.0);
    frame(*v, 100.0);
    expectInt("之后位置不再自己动", v->scrollY(), afterJump);

    std::printf("\n[6] 关闭开关 / 减少动画：立即到位\n");
    v->setScrollOffset(0, 0);
    Application::instance().setScrollInertia(false);
    spin(*v, -120);
    expectInt("关掉开关后立即到位", v->scrollY(), step);
    Application::instance().setScrollInertia(true);
    Application::instance().setReducedMotion(true);
    v->setScrollOffset(0, 0);
    spin(*v, -120);
    expectInt("减少动画时立即到位", v->scrollY(), step);
    Application::instance().setReducedMotion(false);

    std::printf("\n[7] Shift + 滚轮：横向同样受控\n");
    auto* h = makeScroll(Size(200, 150), Size(900, 100));
    const int hStep = h->scrollStep() * 2;
    h->setScrollOffset(0, 0);
    spin(*h, -120, ShiftModifier);
    expectInt("横向拨轮当帧不动", h->scrollX(), 0);
    frame(*h, 16.0);
    check(h->scrollX() > 0 && h->scrollX() < hStep, "横向一帧后在路上", std::to_string(h->scrollX()));
    for (int i = 0; i < 14; ++i) frame(*h, 16.0);
    expectInt("横向落点 = 两倍步长", h->scrollX(), hStep);
    // 夹紧：一路拨到底不会越过 maximumScrollX（末段滑行要再跑几帧才算落地）
    for (int i = 0; i < 200; ++i) {
        spin(*h, -120, ShiftModifier);
        frame(*h, 16.0);
    }
    for (int i = 0; i < 14; ++i) frame(*h, 16.0);
    expectInt("横向不越过上限", h->scrollX(), h->maximumScrollX());

    Application::instance().setScrollInertia(false);
    delete h;
    delete v;
    std::printf("\nscroll inertia fails=%d\n", g_fails);
    return g_fails ? 1 : 0;
}

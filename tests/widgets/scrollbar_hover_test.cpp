// NakedUI - 滚动条悬停显形验收
//
// 症状驱动：宿主把光标压到边缘带上，条子必须"自己变宽变亮"，离开必须收回。
// 这一套把"状态机"和"动画推进"分开验：
//   · 无 host：显形是瞬时跳变（没有动画可挂），直接比 reveal；
//   · 有 host：只调 tickAll 推帧，验证"130ms 后到 1、松手后回 0"，
//     这样无需真窗口也能证明 syncReveal 的目标与 tween 都在动。
#include "nakedui/anim/anim.h"
#include "nakedui/theme/theme.h"
#include "nakedui/widgets/scrollbar.h"
#include "nakedui/core/widget.h"

#include <cmath>
#include <cstdio>
#include <string>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const char* what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what, detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

std::string num(float v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.2f", static_cast<double>(v));
    return buf;
}

// 让所有 tween 跑完：分多步推，单次大步会被 kMaxFrameDeltaMs 截断
void settle(int steps = 40, double dt = 16.0) {
    for (int i = 0; i < steps; ++i) anim::tickAll(dt);
}

ScrollBar makeBar(int content, int page) {
    ScrollBar b(BarOrientation::Vertical);
    b.setRange(content, page);
    b.layout(Rect(100, 0, 9, page), Rect(90, 0, 25, page));
    b.setVisible(true);
    return b;
}

void testHoverWithoutHost() {
    ScrollBar b = makeBar(5000, 600);
    check(b.reveal() == 0.f, "初始静止：reveal=0");
    b.setHover(true);
    check(b.reveal() == 1.f, "无 host 时悬停立即显形", num(b.reveal()));
    b.setHover(false);
    check(b.reveal() == 0.f, "无 host 时离开立即收回", num(b.reveal()));
}

void testHoverWithHostAnimates() {
    Widget host;
    ScrollBar b = makeBar(5000, 600);
    b.setHost(&host);
    const int idle = b.idleThickness();
    const int shown = b.shownThickness();
    check(shown > idle, "显形比静止粗", std::to_string(idle) + " -> " + std::to_string(shown));

    b.setHover(true);
    // 刚设上还没推帧：应当还在静止态附近（这就是"要用动画而不是跳变"的证据）
    check(b.reveal() < 0.2f, "刚悬停时还没到 1（动画刚起步）", num(b.reveal()));
    settle();
    check(b.reveal() > 0.99f, "推帧 130ms 后到 1", num(b.reveal()));
    check(b.thickness() == shown, "悬停后绘制粗细 = 显形粗细",
          std::to_string(b.thickness()) + " / " + std::to_string(shown));

    b.setHover(false);
    settle();
    check(b.reveal() < 0.01f, "离开后回 0", num(b.reveal()));
    check(b.thickness() == idle, "离开后绘制粗细回静止", std::to_string(b.thickness()));
}

void testDragKeepsRevealedThenFallsBack() {
    Widget host;
    ScrollBar b = makeBar(5000, 600);
    b.setHost(&host);
    b.setHover(true);
    settle();
    // 抓滑块（点在 thumb 上）
    const Point grab(b.thumb.x + b.thumb.w / 2, b.thumb.y + 4);
    check(b.press(grab), "按下滑块被吃掉");
    check(b.dragging(), "进入拖动");
    b.move(Point(grab.x, grab.y + 100));
    check(b.value() > 0, "拖动改变 value", std::to_string(b.value()));
    b.release();
    settle();
    // 光标仍悬停在条上：拖动结束后应当保持显形（这是对的，不是 bug）
    check(b.reveal() > 0.9f, "松手但仍在条上：保持显形", num(b.reveal()));
    // 光标离开 → 才收回
    b.setHover(false);
    settle();
    check(b.reveal() < 0.01f, "移出条带后收回", num(b.reveal()));
}

void testVisualThumbFollowsReveal() {
    // 回归（真实症状）：悬停后滑块"看着没变宽"。
    // paint 曾直接读缓存的 thumb.w，而 thumb.w 只在 layout/setRange/setValue 时重算，
    // 于是 reveal 涨到 1 了画出来还是细条；等某次 setValue 恰好在高峰重算，
    // 粗宽度就被"焊死"在缓存里 —— 表现为"拖过一次之后永远粗"。
    Widget host;
    ScrollBar b = makeBar(5000, 600);
    b.setHost(&host);
    const int idle = b.idleThickness();
    const int shown = b.shownThickness();

    const Rect before = b.visualThumb();
    check(before.w == idle, "静止：绘制宽 = 静止粗细", std::to_string(before.w));

    b.setHover(true);
    settle();
    const Rect during = b.visualThumb();
    check(during.w == shown, "悬停：绘制宽 = 显形粗细", std::to_string(during.w));
    check(b.thumb.w == idle, "位置矩形的粗细仍是布局期定值（宽度不走缓存）",
          std::to_string(b.thumb.w));
    // 居中于预留格子：左右留白对称
    const int res = b.reserveThickness();
    const int left = during.x - b.track.x;
    const int right = b.track.x + res - (during.x + during.w);
    check(std::abs(left - right) <= 1, "加宽向两侧长（左右留白对称）",
          std::to_string(left) + " / " + std::to_string(right));

    b.setHover(false);
    settle();
    check(b.visualThumb().w == idle, "离开：绘制宽回静止", std::to_string(b.visualThumb().w));
    // 松手/翻页触发的 setValue 不许把粗宽度烤进缓存：这里再晃动一次 value 再看
    b.setValue(1200);
    settle();
    check(b.visualThumb().w == idle, "setValue 之后仍是静止粗细",
          std::to_string(b.visualThumb().w));
}

void testHitZone() {
    ScrollBar b = makeBar(5000, 600);
    b.setHost(nullptr);
    check(b.hitZone(Point(100, 300)), "带内命中");
    check(!b.hitZone(Point(50, 300)), "带外不命中");
    b.setVisible(false);
    check(!b.hitZone(Point(100, 300)), "不可见时不命中");
}

void testRevealDoesNotStickWithoutHover() {
    // 回归：曾经出现过"拖过之后一直宽着"。这里反复"悬停→拖动→松手→离开"，
    // 每一轮结束时 reveal 必须回到 0，否则纹理会一直停在加宽态。
    Widget host;
    ScrollBar b = makeBar(5000, 600);
    b.setHost(&host);
    for (int i = 0; i < 3; ++i) {
        b.setHover(true);
        settle();
        b.press(Point(b.thumb.x + 2, b.thumb.y + 2));
        b.move(Point(b.thumb.x + 2, b.thumb.y + 40));
        b.release();
        b.setHover(false);
        settle();
    }
    check(b.reveal() < 0.01f, "多轮悬停+拖动后仍能收回", num(b.reveal()));
    check(!b.dragging(), "没有残留拖动态");
}

} // namespace

int main() {
    testHoverWithoutHost();
    testHoverWithHostAnimates();
    testDragKeepsRevealedThenFallsBack();
    testVisualThumbFollowsReveal();
    testHitZone();
    testRevealDoesNotStickWithoutHover();
    std::printf("\n%s fails=%d\n", g_fails == 0 ? "ALL PASS" : "HAS FAILURES", g_fails);
    return g_fails == 0 ? 0 : 1;
}

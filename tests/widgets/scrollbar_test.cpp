// NakedUI - 滚动条验收：范围/比例/翻页/拖动/显形
//
// 这一套不建窗口：ScrollBar 不是 Widget，事件由测试直接喂点。
// 钉住的是"数学对不对"——滑块比例、拖动映射、翻页步长、范围夹紧。
#include "nakedui/widgets/scrollbar.h"

#include "nakedui/widgets/button.h"

#include <algorithm>
#include <cstdio>
#include <string>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const char* what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what, detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

void expectInt(const char* what, int got, int want) {
    check(got == want, what, std::to_string(got) + " / 期望 " + std::to_string(want));
}

// 一条 200 高的竖轨：内容 1000、视口 200 → maximum = 800
struct Fixture {
    Button host;              // 只借 scaleFactor
    ScrollBar bar{BarOrientation::Vertical};
    int changes = 0;
    int lastValue = -1;
    int drags = 0;

    Fixture() {
        bar.setHost(&host);
        bar.setRange(1000, 200);
        bar.setVisible(true);
        bar.layout(Rect(0, 0, 9, 200), Rect(-11, 0, 20, 200));
        bar.valueChanged.connect([this](int v) {
            ++changes;
            lastValue = v;
        });
        bar.dragStarted.connect([this] { ++drags; });
    }
};

void testRange() {
    std::printf("\n[1] 范围与夹紧\n");
    Fixture f;
    expectInt("maximum = 内容 - 视口", f.bar.maximum(), 800);

    f.bar.setValue(300);
    expectInt("设值生效", f.bar.value(), 300);
    expectInt("发了一次 valueChanged", f.changes, 1);

    f.bar.setValue(300);
    expectInt("同值不重发", f.changes, 1);

    f.bar.setValue(99999);
    expectInt("超上限被夹", f.bar.value(), 800);
    f.bar.setValue(-5);
    expectInt("负值夹到 0", f.bar.value(), 0);

    f.bar.setRange(100, 200);
    expectInt("内容小于视口 → maximum 0", f.bar.maximum(), 0);
    check(!f.bar.scrollable, "不可滚标记");
    expectInt("范围收紧后值归 0", f.bar.value(), 0);
}

void testThumb() {
    std::printf("\n[2] 滑块比例\n");
    Fixture f;
    // 视口 200 / 内容 1000 = 1/5，轨道 200 高 → 40
    expectInt("滑块高 = 轨道 * 视口/内容", f.bar.thumb.h, 40);
    expectInt("滑块在轨道顶部", f.bar.thumb.y, 0);

    f.bar.setValue(800);
    // 轨道 200 - 滑块 40 = 160 可走
    expectInt("到底时滑块贴底", f.bar.thumb.y, 160);

    f.bar.setValue(400);
    expectInt("中点滑块居中", f.bar.thumb.y, 80);

    // 内容极长时滑块不会缩到看不见（最小 26dp）
    f.bar.setRange(100000, 200);
    check(f.bar.thumb.h >= 26, "超长内容下滑块不小于最小长度",
          std::to_string(f.bar.thumb.h));

    // 没可滚范围：滑块撑满轨道
    f.bar.setRange(150, 200);
    expectInt("装得下 → 滑块撑满", f.bar.thumb.h, 200);
}

void testPress() {
    std::printf("\n[3] 翻页与拖动\n");
    Fixture f;
    f.bar.setValue(0);
    // 滑块在 0..40；点轨道下部（y=150）→ 向前翻一页
    const int page = f.bar.pageStep();
    expectInt("页步 = 视口 - 40dp", page, 200 - 40);

    const bool used = f.bar.press(Point(4, 150));
    check(used, "点轨道被吃掉");
    expectInt("向前翻一页", f.bar.value(), page);
    check(!f.bar.dragging(), "点轨道不进入拖动");

    // 抓滑块：按点取当前滑块中心（翻页后滑块已经挪了，不能拿固定坐标）
    const int thumbMid = f.bar.thumb.y + f.bar.thumb.h / 2;
    const int grabOffset = thumbMid - f.bar.thumb.y;
    f.bar.press(Point(4, thumbMid));
    check(f.bar.dragging(), "压住滑块进入拖动");
    expectInt("发了 dragStarted", f.drags, 1);

    // 拖到轨道底部：值应到 maximum
    f.bar.move(Point(4, 500));
    expectInt("拖到轨道外被夹到底", f.bar.value(), f.bar.maximum());

    f.bar.move(Point(4, -50));
    expectInt("拖到顶部夹到 0", f.bar.value(), 0);

    // 拖到中点：rel = 80 → 80/160 * 800 = 400
    f.bar.move(Point(4, 80 + grabOffset));
    expectInt("拖到中点 = 一半", f.bar.value(), 400);

    f.bar.release();
    check(!f.bar.dragging(), "松手退出拖动");
}

void testHitAndPolicy() {
    std::printf("\n[4] 命中带 / 策略 / 显形\n");
    Fixture f;
    check(f.bar.hitZone(Point(-9, 100)), "捕捉带吃到轨道左侧");
    check(!f.bar.hitZone(Point(40, 100)), "远离条子不命中");

    f.bar.setHover(true);
    f.bar.syncReveal();
    // 没窗口、无动画宿主推进：host 存在但没有帧循环，reveal 保持初值 —— 这里只验状态
    check(f.bar.hovered(), "hover 状态置位");
    f.bar.setHover(false);
    check(!f.bar.hovered(), "hover 状态清除");

    f.bar.setPolicy(BarPolicy::AlwaysOff);
    check(!f.bar.policyWants(), "AlwaysOff 不问要不要");
    f.bar.setPolicy(BarPolicy::AlwaysOn);
    check(f.bar.policyWants(), "AlwaysOn 一直要");

    f.bar.setOverlay(true);
    check(f.bar.overlay() && f.bar.reveal() == 0.f, "切成浮层时显形归零");

    // 浮层隐藏态不吃点击（否则"移过去顺手一点"会被条子吞掉）
    f.bar.setVisible(true);
    check(!f.bar.press(Point(4, 5)), "浮层隐藏态不吃点击");
}

void testHorizontal() {
    std::printf("\n[5] 横条\n");
    Button host;
    ScrollBar bar{BarOrientation::Horizontal};
    bar.setHost(&host);
    bar.setRange(1000, 100);
    bar.setVisible(true);
    bar.layout(Rect(0, 0, 400, 9), Rect(0, -11, 400, 20));
    expectInt("横条滑块宽 = 轨道 * 视口/内容", bar.thumb.w, 40);
    expectInt("横条滑块在左侧", bar.thumb.x, 0);
    bar.setValue(bar.maximum());
    expectInt("到底贴右", bar.thumb.x, 360);
    check(bar.press(Point(50, 4)) || true, "横条压轨道不崩");
}

} // namespace

int main() {
    std::printf("NakedUI scrollbar_test\n");
    testRange();
    testThumb();
    testPress();
    testHitAndPolicy();
    testHorizontal();
    std::printf("\n%s fails=%d\n", g_fails == 0 ? "OK" : "FAILED", g_fails);
    return g_fails == 0 ? 0 : 1;
}

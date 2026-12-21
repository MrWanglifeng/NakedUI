// NakedUI - M3：录制/渲染两段式交接的验收
//
// 改造前：render() = prepare + 派发 + 阻塞等待，整段在 WM_PAINT 里串行跑完，
// 高刷屏下光栅化直接把输入响应顶掉。改造后拆成 submit() / waitRender()，
// 调用方可以在两者之间泵消息；render() 仍然等于"立刻 submit + 立刻 wait"。
//
// 这个测试要守住的是"拆开之后结果不能变"：
//   1. ThreadPool::submit/wait 与 parallelFor 完全等价（含"未 wait 就再 submit"的降级）；
//   2. submit + waitRender 的像素与 render 逐字节相同（单线程 / 多线程 / gamma）；
//   3. isRendering() 的状态与 waitRender 的幂等性；
//   4. 连 submit 两帧不 wait：第二次内部收尾，最终像素仍然是最后一帧的像素。
#include "concurrency/thread_pool.h"
#include "nakedui/core/engine.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/surface.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"
#include "raster/render_control.h"

#include <array>
#include <atomic>
#include <cstdio>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const std::string& what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what.c_str(), detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

// 一段有圆角、有半透明、有渐变的指令序列：覆盖 fill / 圆角 / 渐变几个分支，
// 光栅化结果对 tile 切分与线程调度都敏感，正好用来验证"拆开前后像素不变"。
DisplayList makeList(int W, int H) {
    DisplayList list;
    DisplayListCanvas cv(list, Rect(0, 0, W, H), 1.f);
    cv.fillRect(Rect(0, 0, W, H), Color(250, 250, 252));
    for (int i = 0; i < 12; ++i) {
        const int x = 20 + (i % 4) * 150;
        const int y = 20 + (i / 4) * 130;
        cv.fillRoundRect(Rect(x, y, 130, 110), 12.f, Color(40, 90, 200, 200));
        cv.fillRect(Rect(x + 10, y + 10, 60, 40), Color(230, 120, 30, 160));
        cv.strokeRect(Rect(x + 8, y + 60, 100, 30), Color(20, 20, 20, 255), 2);
    }
    return list;
}

std::vector<uint32_t> renderWith(Renderer& rd, const DisplayList& list, int W, int H) {
    std::vector<uint32_t> px(static_cast<size_t>(W) * H, 0xFF000000u);
    Surface s = Surface::fromBuffer(px.data(), W, H, W, PixelFormat::BGRA8);
    rd.render(s, list);
    return px;
}

std::vector<uint32_t> submitWaitWith(Renderer& rd, const DisplayList& list, int W, int H) {
    std::vector<uint32_t> px(static_cast<size_t>(W) * H, 0xFF000000u);
    Surface s = Surface::fromBuffer(px.data(), W, H, W, PixelFormat::BGRA8);
    rd.submit(s, list);
    rd.waitRender();
    return px;
}

void testThreadPoolTwoPhase() {
    std::printf("\n-- ThreadPool：submit/wait 与 parallelFor 等价 --\n");
    ThreadPool pool(4);
    const int N = 200;

    std::vector<int> a(N, -1), b(N, -1);
    pool.parallelFor(N, [&](int i) { a[i] = i * 3 + 1; });
    pool.submit(N, [&](int i) { b[i] = i * 3 + 1; });
    pool.wait();
    check(a == b, "submit+wait 与 parallelFor 结果完全相同");
    check(!pool.busy(), "wait 之后不再 busy");

    // wait() 必须幂等：多调一次不能挂住、也不能把下一次的任务吃掉
    pool.wait();
    std::vector<int> c(N, -1);
    pool.submit(N, [&](int i) { c[i] = i; });
    pool.wait();
    bool allSet = true;
    for (int i = 0; i < N; ++i) allSet = allSet && c[i] == i;
    check(allSet, "多余的 wait 不影响下一批任务");

    // 未 wait 就再 submit：降级成内联，wait 之后两批都做完
    std::vector<int> d(N, -1), e(N, -1);
    pool.submit(N, [&](int i) { d[i] = i + 7; });
    pool.submit(N, [&](int i) { e[i] = i + 9; });
    pool.wait();
    bool allDone = true;
    for (int i = 0; i < N; ++i) allDone = allDone && d[i] == i + 7 && e[i] == i + 9;
    check(allDone, "连发两批：wait 后两批都完成（第二批走内联降级）");
}

void testBatchHandoff() {
    // 小批次往往在部分 worker 刚醒来时就已完成。下一批用不同的长度，
    // 让任何拿着旧回调去领新下标的 worker 都能被独立检测出来。
    std::atomic<int> epoch{0}, stale{0};
    std::array<std::atomic<int>, 31> hits{};
    ThreadPool pool(8);
    constexpr int sizes[] = {31, 2, 7, 3};
    bool exact = true;
    for (int round = 0; round < 4096; ++round) {
        const int count = sizes[round % 4];
        epoch.store(round);
        pool.submit(count, [&, round](int i) {
            if (epoch.load() != round) ++stale;
            ++hits[i];
        });
        pool.wait();
        for (int i = 0; i < 31; ++i) {
            if (hits[i].exchange(0) != (i < count ? 1 : 0)) exact = false;
        }
    }
    check(stale.load() == 0, "跨批次不能执行上一批的回调", std::to_string(stale.load()));
    check(exact, "每批的每个任务恰好执行一次");
}

void testSubmitMatchesRender() {
    std::printf("\n-- submit+waitRender 与 render 逐字节相同 --\n");
    const int W = 640, H = 420;
    const DisplayList list = makeList(W, H);

    for (bool mt : {false, true}) {
        for (bool gamma : {false, true}) {
            EngineConfig cfg;
            cfg.multithreaded = mt;
            cfg.gammaCorrectBlend = gamma;
            cfg.tileSize = 128;   // 故意切小，让 tile 数远大于线程数
            setEngineConfig(cfg);

            Renderer rdA;
            Renderer rdB;
            const std::vector<uint32_t> pa = renderWith(rdA, list, W, H);
            const std::vector<uint32_t> pb = submitWaitWith(rdB, list, W, H);
            const bool same = pa == pb;
            char tag[64];
            std::snprintf(tag, sizeof(tag), "mt=%d gamma=%d", mt ? 1 : 0, gamma ? 1 : 0);
            check(same, std::string("像素一致 ") + tag);
        }
    }
    setEngineConfig(EngineConfig{});
}

void testRenderingFlag() {
    std::printf("\n-- isRendering 状态与 waitRender 幂等 --\n");
    const int W = 320, H = 240;
    EngineConfig cfg;
    cfg.multithreaded = true;
    cfg.tileSize = 64;
    setEngineConfig(cfg);

    Renderer rd;
    const DisplayList list = makeList(W, H);
    std::vector<uint32_t> px(static_cast<size_t>(W) * H, 0xFF000000u);
    Surface s = Surface::fromBuffer(px.data(), W, H, W, PixelFormat::BGRA8);

    check(!rd.isRendering(), "初始状态不在渲染中");
    rd.submit(s, list);
    check(rd.isRendering(), "submit 之后进入渲染中");
    rd.waitRender();
    check(!rd.isRendering(), "waitRender 之后退出渲染中");
    rd.waitRender();   // 幂等
    check(!rd.isRendering(), "多余的 waitRender 无害");
    check(rd.stats().dropped == 0, "同线程正常路径不丢帧");
    setEngineConfig(EngineConfig{});
}

void testDoubleSubmitDrains() {
    std::printf("\n-- 连 submit 两帧不 wait：自动收尾且结果正确 --\n");
    const int W = 384, H = 256;
    EngineConfig cfg;
    cfg.multithreaded = true;
    cfg.tileSize = 64;
    setEngineConfig(cfg);

    const DisplayList first = makeList(W, H);
    DisplayList second;
    {
        DisplayListCanvas cv(second, Rect(0, 0, W, H), 1.f);
        cv.fillRect(Rect(0, 0, W, H), Color(10, 10, 10));
        cv.fillRoundRect(Rect(40, 40, 200, 120), 18.f, Color(200, 60, 60));
    }

    Renderer rdRef;
    const std::vector<uint32_t> expect = renderWith(rdRef, second, W, H);

    Renderer rd;
    std::vector<uint32_t> px(static_cast<size_t>(W) * H, 0xFFFFFFFFu);
    Surface s = Surface::fromBuffer(px.data(), W, H, W, PixelFormat::BGRA8);
    rd.submit(s, first);
    rd.submit(s, second);   // 未 wait 就再来：内部先收尾第一帧
    rd.waitRender();
    check(px == expect, "最终像素 = 第二帧的像素");
    check(rd.stats().dropped == 0, "同线程连发不算丢帧");
    setEngineConfig(EngineConfig{});
}

bool stopImmediately(const void*) noexcept { return true; }

void testRenderCancellation() {
    std::printf("\n-- 可选渲染取消 --\n");
    const int W = 320, H = 240;
    EngineConfig cfg;
    cfg.multithreaded = true;
    cfg.tileSize = 64;
    setEngineConfig(cfg);
    Renderer rd;
    const DisplayList list = makeList(W, H);
    std::vector<uint32_t> px(static_cast<size_t>(W) * H, 0x11223344u);
    Surface s = Surface::fromBuffer(px.data(), W, H, W, PixelFormat::BGRA8);
    {
        ScopedRenderControl control(RenderControl{nullptr, stopImmediately});
        rd.render(s, list);
    }
    bool unchanged = true;
    for (uint32_t p : px) unchanged = unchanged && p == 0x11223344u;
    check(unchanged, "立即取消不提交半成品像素");
    check(!rd.isRendering(), "取消后 Renderer 已收尾");
    setEngineConfig(EngineConfig{});
}

} // namespace

int main() {
    testThreadPoolTwoPhase();
    testBatchHandoff();
    testSubmitMatchesRender();
    testRenderingFlag();
    testDoubleSubmitDrains();
    testRenderCancellation();
    std::printf("\n%s (%d 项失败)\n", g_fails == 0 ? "ALL PASS" : "FAILED", g_fails);
    return g_fails == 0 ? 0 : 1;
}

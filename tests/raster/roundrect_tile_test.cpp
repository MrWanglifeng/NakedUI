// NakedUI - 圆角矩形"直边带 tile 走矩形快路"的逐位验收
//
// 渲染器分块光栅时，一块 tile 只要整块落在圆角矩形的直边带里（碰不到任何圆角），
// 覆盖率就恒为 255，可以直接走 fillRectFast / fillRectGradient，省掉"每 tile 每行
// 重扫一遍轮廓"（实测整屏圆角矩形 1 tile 0.23ms、40 tile 0.59ms）。
//
// 这条快路是**纯优化**，不能改变任何一个像素。验收方式：
//   A. 参考：Rasterizer 直接对整块表面做一次轮廓填充（永远走慢路，不经过 tile 判定）。
//   B. 实测：Renderer 渲染同一条 DisplayList（多 tile，内部走快路）。
// 两者必须逐字节相同。半径/尺寸/颜色/渐变/遮罩都扫一遍 —— 只要判定条件写松了
// （把"碰得到圆角"的 tile 也当成内部），边界上就会立刻差出像素。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/brush.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/surface.h"
#include "graphics/shapes.h"
#include "raster/display_list_canvas.h"
#include "raster/rasterizer.h"
#include "raster/renderer.h"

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

constexpr int kW = 700;   // 故意不用 256 的整数倍：边界 tile 全是残缺块
constexpr int kH = 520;

struct Diff {
    long px = 0;
    int maxDelta = 0;
    int at = -1;
};

Diff compare(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
    Diff d;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i] == b[i]) continue;
        if (d.px == 0) d.at = static_cast<int>(i);
        ++d.px;
        for (int s = 0; s < 32; s += 8) {
            const int da = std::abs(static_cast<int>((a[i] >> s) & 0xFFu) - static_cast<int>((b[i] >> s) & 0xFFu));
            if (da > d.maxDelta) d.maxDelta = da;
        }
    }
    return d;
}

std::string detailOf(const Diff& d) {
    if (d.px == 0) return "0 px differ";
    char buf[200];
    std::snprintf(buf, sizeof buf, "%ld px differ, max delta %d, first at (%d,%d) tile(%d,%d)", d.px, d.maxDelta,
                  d.at % kW, d.at / kW, (d.at % kW) % 256, (d.at / kW) % 256);
    return buf;
}

// 参考：整块表面一次轮廓填充（永远走慢路）
void refFill(std::vector<uint32_t>& px, const Rect& r, float radius, const Brush& g, const Color& c, bool useGrad,
             PixelFormat fmt, bool gamma) {
    Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, fmt);
    Rasterizer rz;
    const Contours cs = makeRoundRectContour(r, radius);
    if (useGrad) {
        rz.fillGradient(s, cs, r, g, fmt, gamma, nullptr);
    } else {
        rz.fill(s, cs, r, makeBrush(c, fmt, gamma), nullptr);
    }
}

// 实测：走渲染器（多 tile，内部命中快路）
void runFill(std::vector<uint32_t>& px, const Rect& r, float radius, const Brush& g, const Color& c, bool useGrad,
             bool multithreaded, bool gamma) {
    Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, PixelFormat::BGRA8);
    DisplayList list;
    DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
    if (useGrad) {
        cv.fillRoundRect(r, radius, g);
    } else {
        cv.fillRoundRect(r, radius, c);
    }
    EngineConfig cfg;
    cfg.multithreaded = multithreaded;
    cfg.gammaCorrectBlend = gamma;
    setEngineConfig(cfg);
    Renderer renderer;
    renderer.render(s, list);
}

void runCase(const char* name, const Rect& r, float radius, const Color& c, const Brush& g, bool useGrad, bool gamma) {
    std::vector<uint32_t> ref(static_cast<size_t>(kW) * kH, 0xFF000000u);
    std::vector<uint32_t> got = ref;
    refFill(ref, r, radius, g, c, useGrad, PixelFormat::BGRA8, gamma);
    runFill(got, r, radius, g, c, useGrad, false, gamma);
    const Diff d1 = compare(ref, got);
    check(d1.px == 0, name, detailOf(d1));
    // 注意：初始像素必须是同一张"空画布"，不能拿已经填好的 ref 当起点 ——
    // 半透明填充在已经填过的底上再叠一遍，边缘像素必然会差。
    std::vector<uint32_t> mt(static_cast<size_t>(kW) * kH, 0xFF000000u);
    runFill(mt, r, radius, g, c, useGrad, true, gamma);
    const Diff d2 = compare(ref, mt);
    check(d2.px == 0, std::string(name) + " (多线程)", detailOf(d2));
    // 多线程 vs 单线程：两条都是同一套 tile，理论上必须逐位相同。
    // 若这里差、而上面对参考不差，说明差异来自分块本身而不是线程。
    const Diff d3 = compare(got, mt);
    check(d3.px == 0, std::string(name) + " (多线程 vs 单线程)", detailOf(d3));
}

} // namespace

int main() {
    const Color solid = Color::fromHex(0xFF4C8DFF);
    const Color thin = Color(76, 141, 255, 128);
    const Brush grad =
        Brush::linear(PointF(0.f, 0.f), PointF(static_cast<float>(kW), static_cast<float>(kH)))
            .stop(0.f, Color::fromHex(0xFF303C56))
            .stop(1.f, Color::fromHex(0xFF101620));

    for (bool gamma : {false, true}) {
        const char* tag = gamma ? " [gamma]" : "";
        // [1] 铺满整屏：绝大多数 tile 落在直边带里，快路必须真的被走到
        runCase((std::string("[1] 铺满 圆角40 单色") + tag).c_str(), Rect(0, 0, kW, kH), 40.f, solid, grad, false, gamma);
        // [2] 半透明：over 分支与快路的 fillRowPremul 必须逐位一致
        runCase((std::string("[2] 铺满 圆角40 半透明") + tag).c_str(), Rect(0, 0, kW, kH), 40.f, thin, grad, false, gamma);
        // [3] 渐变：走 fillRectGradient 的行内核
        runCase((std::string("[3] 铺满 圆角40 对角渐变") + tag).c_str(), Rect(0, 0, kW, kH), 40.f, solid, grad, true, gamma);
        // [4] 半径 0：轮廓退化成矩形，全部 tile 都算内部
        runCase((std::string("[4] 铺满 圆角0") + tag).c_str(), Rect(0, 0, kW, kH), 0.f, solid, grad, false, gamma);
        // [5] 半径大于半高：makeRoundRectContour 会夹取，直边带为空，快路必须一次都不命中
        runCase((std::string("[5] 铺满 圆角400(夹取)") + tag).c_str(), Rect(0, 0, kW, kH), 400.f, solid, grad, false, gamma);
        // [6] 不贴边的小卡片：每块 tile 都碰得到圆角
        runCase((std::string("[6] 卡片 300x180 圆角12") + tag).c_str(), Rect(37, 51, 300, 180), 12.f, solid, grad, false, gamma);
        // [7] 骑在 tile 边界上的中等卡片：一部分 tile 内部、一部分碰边
        runCase((std::string("[7] 卡片 500x400 圆角24") + tag).c_str(), Rect(120, 60, 500, 400), 24.f, solid, grad, false, gamma);
        // [8] 负数半径（脏输入）
        runCase((std::string("[8] 铺满 圆角-5") + tag).c_str(), Rect(0, 0, kW, kH), -5.f, solid, grad, false, gamma);
    }

    std::printf(g_fails == 0 ? "\n全部通过\n" : "\n%d 段失败\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}

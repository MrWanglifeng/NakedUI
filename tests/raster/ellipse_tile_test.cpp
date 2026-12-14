// NakedUI - 椭圆"内接矩形 tile 走矩形快路"的逐位验收
//
// 铺满整屏的椭圆单线程 0.63ms（3.1x 单色），其中一大半是"每 tile 每行重扫一遍轮廓"：
// 同样像素量 1 tile 0.25ms、40 tile 0.63ms。一块 tile 只要整块落在椭圆内接矩形里
// （半宽/半高 = a/√2、b/√2，再各退 1.5 像素），覆盖率就恒 255，可以直接走 fillRectFast。
//
// 这条快路是**纯优化**，不能改变任何一个像素。验收方式：
//   A. 参考：Rasterizer 对整块表面做一次轮廓填充（永远走慢路，不经过 tile 判定）。
//   B. 实测：Renderer 渲染同一条 FillEllipse（多 tile，内部走快路）。
// 两者必须逐字节相同。内接矩形的角点正好压在椭圆边界上（那里覆盖率是 ~128 而不是
// 255），判据退得不够就会立刻在四个斜角上差出像素 —— 所以用例必须覆盖"细长椭圆"。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/brush.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/surface.h"
#include "graphics/shapes.h"
#include "raster/display_list_canvas.h"
#include "raster/rasterizer.h"
#include "raster/renderer.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const std::string& what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what.c_str(), detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

constexpr int kW = 700;  // 故意不是 256 的整数倍：边界 tile 全是残缺块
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
    std::snprintf(buf, sizeof buf, "%ld px differ, max delta %d, first at (%d,%d) in-tile(%d,%d)", d.px, d.maxDelta,
                  d.at % kW, d.at / kW, (d.at % kW) % 256, (d.at / kW) % 256);
    return buf;
}

// 参考：整块表面一次轮廓填充（永远走慢路）
void refFill(std::vector<uint32_t>& px, const Rect& r, const Brush& g, const Color& c, bool useGrad, bool gamma) {
    Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, PixelFormat::BGRA8);
    Rasterizer rz;
    const Contours cs = makeEllipseContour(r);
    if (useGrad) {
        rz.fillGradient(s, cs, r, g, PixelFormat::BGRA8, gamma, nullptr);
    } else {
        rz.fill(s, cs, r, makeBrush(c, PixelFormat::BGRA8, gamma), nullptr);
    }
}

// 实测：走渲染器（多 tile，内接矩形内的 tile 会走快路）
void runFill(std::vector<uint32_t>& px, const Rect& r, const Brush& g, const Color& c, bool useGrad, bool multithreaded,
             bool gamma) {
    Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, PixelFormat::BGRA8);
    DisplayList list;
    DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
    if (useGrad) {
        cv.fillEllipse(r, g);
    } else {
        cv.fillEllipse(r, c);
    }
    EngineConfig cfg;
    cfg.multithreaded = multithreaded;
    cfg.gammaCorrectBlend = gamma;
    setEngineConfig(cfg);
    Renderer renderer;
    renderer.render(s, list);
}

void runCase(const char* name, const Rect& r, const Color& c, const Brush& g, bool useGrad, bool gamma) {
    std::vector<uint32_t> ref(static_cast<size_t>(kW) * kH, 0xFF000000u);
    std::vector<uint32_t> got(static_cast<size_t>(kW) * kH, 0xFF000000u);
    refFill(ref, r, g, c, useGrad, gamma);
    runFill(got, r, g, c, useGrad, false, gamma);
    const Diff d1 = compare(ref, got);
    check(d1.px == 0, name, detailOf(d1));
    // A/B 两边必须各自从同一张空画布开始（半透明叠两遍会差）
    std::vector<uint32_t> mt(static_cast<size_t>(kW) * kH, 0xFF000000u);
    runFill(mt, r, g, c, useGrad, true, gamma);
    const Diff d2 = compare(ref, mt);
    check(d2.px == 0, std::string(name) + " (多线程)", detailOf(d2));
    const Diff d3 = compare(got, mt);
    check(d3.px == 0, std::string(name) + " (多线程 vs 单线程)", detailOf(d3));
}

} // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // 崩了也不至于把前面几十行缓冲丢掉
    const Color solid = Color::fromHex(0xFF356BA7);
    const Color thin = Color(0x35, 0x6B, 0xA7, 0x80);
    const Brush grad = Brush::linear(PointF(0.f, 0.f), PointF(static_cast<float>(kW), static_cast<float>(kH)))
                           .stop(0.f, Color::fromHex(0xFFF06030))
                           .stop(1.f, Color::fromHex(0xFF2080E0));
    const Brush none;

    for (bool gamma : {false, true}) {
        const char* tag = gamma ? " gamma" : "";
        // [1] 铺满：内接矩形覆盖约一半面积，快路必须真的被走到
        runCase((std::string("[1] 铺满 单色") + tag).c_str(), Rect(0, 0, kW, kH), solid, none, false, gamma);
        // [2] 半透明：快路的 fillRowPremul 与轮廓的 over 分支必须逐位一致
        runCase((std::string("[2] 铺满 半透明") + tag).c_str(), Rect(0, 0, kW, kH), thin, none, false, gamma);
        // [3] 渐变：走 fillRectGradient 的行内核
        runCase((std::string("[3] 铺满 对角渐变") + tag).c_str(), Rect(0, 0, kW, kH), solid, grad, true, gamma);
        // [4] 圆：a == b 时内接矩形的退让量最容易算错
        runCase((std::string("[4] 圆 400x400") + tag).c_str(), Rect(150, 60, 400, 400), solid, none, false, gamma);
        // [5] 细长椭圆：a/√2 与 b/√2 差一个量级，退让不足会在长轴两端差出像素
        runCase((std::string("[5] 细长 600x60") + tag).c_str(), Rect(40, 200, 600, 60), thin, none, false, gamma);
        // [6] 小圆：内接矩形退让后为空，快路一次都不该命中
        runCase((std::string("[6] 小圆 48x48") + tag).c_str(), Rect(300, 200, 48, 48), solid, none, false, gamma);
        // [7] 骑 tile 边界的中等椭圆
        runCase((std::string("[7] 椭圆 500x300 骑边界") + tag).c_str(), Rect(120, 90, 500, 300), solid, grad, true,
                gamma);
        // [8] 脏输入：零尺寸 / 负尺寸
        runCase((std::string("[8] 零尺寸") + tag).c_str(), Rect(100, 100, 0, 0), solid, none, false, gamma);
        runCase((std::string("[9] 负尺寸") + tag).c_str(), Rect(100, 100, -20, -20), solid, none, false, gamma);
    }

    std::printf("\n%s  (%d fails)\n", g_fails == 0 ? "ALL PASS" : "FAILED", g_fails);
    return g_fails == 0 ? 0 : 1;
}

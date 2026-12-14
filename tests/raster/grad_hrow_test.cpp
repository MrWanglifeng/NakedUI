// NakedUI - "横向渐变算一行、其余行 memcpy"的逐位验收
//
// 竖向渐变每行的 t 是常量，一整行同色，早就跟铺纯色一样快（1.0x）；
// 横向渐变每行逐像素都不同（2.7x），但**逐行完全相同** —— 算一行模板再 memcpy
// 就回到 1.0x。前提是 dy == 0 时 gradientT 与行中心 y 无关
// （(cy-oy)*0 恒为 ±0，加到分子上逐位不变）。
//
// 这条快路是**纯优化**，不能改变任何一个像素。验收方式：
//   A. 参考：同一条矩形的**轮廓**渐变填充（fillGradient）—— 它逐行各自算一次
//      gradRow，永远走"每行独立"的老路。
//   B. 实测：fillRectGradient —— 横向时走"第一行建模板 + 逐行 memcpy"。
// 两者必须逐字节相同。任何"y 其实会影响取值"的漏洞（比如 dy 极小但不为 0、
// 或者模板用了错的 cy）都会立刻差出像素。
//
// 注：gradRow 与标量逐位一致这件事已由 gradient_simd_test 覆盖，这里只验证
// "模板 == 每行独立算"这一层，无需再复刻一遍 LUT 构建。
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
constexpr int kH = 300;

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
    std::snprintf(buf, sizeof buf, "%ld px differ, max delta %d, first at (%d,%d)", d.px, d.maxDelta, d.at % kW,
                  d.at / kW);
    return buf;
}

// 参考：轮廓渐变填充（逐行各自算 gradRow / 标量，永远走老路）
void refFill(std::vector<uint32_t>& px, const Rect& r, const Brush& g, bool gamma) {
    Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, PixelFormat::BGRA8);
    Rasterizer rz;
    rz.fillGradient(s, makeRectContour(r), r, g, PixelFormat::BGRA8, gamma, nullptr);
}

// 实测：fillRectGradient（横向时走"模板 + memcpy"）
void runFill(std::vector<uint32_t>& px, const Rect& r, const Brush& g, bool gamma) {
    Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, PixelFormat::BGRA8);
    Rasterizer rz;
    rz.fillRectGradient(s, r, g, PixelFormat::BGRA8, gamma, nullptr);
}

// 渲染器口径（多 tile）：走 drawPrim → fillRectGradient，顺便验证分块下也一致
void runRenderer(std::vector<uint32_t>& px, const Rect& r, const Brush& g, bool gamma, bool mt) {
    Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, PixelFormat::BGRA8);
    DisplayList list;
    DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
    cv.fillRect(r, g);
    EngineConfig cfg;
    cfg.multithreaded = mt;
    cfg.gammaCorrectBlend = gamma;
    setEngineConfig(cfg);
    Renderer renderer;
    renderer.render(s, list);
}

void runCase(const char* name, const Rect& r, const Brush& g, bool gamma) {
    std::vector<uint32_t> ref(static_cast<size_t>(kW) * kH, 0xFF000000u);
    std::vector<uint32_t> got(static_cast<size_t>(kW) * kH, 0xFF000000u);
    refFill(ref, r, g, gamma);
    runFill(got, r, g, gamma);
    const Diff d1 = compare(ref, got);
    check(d1.px == 0, name, detailOf(d1));
    // 渲染器（多 tile）：每个 tile 都会重新建一次模板，边界 tile 的 d.left() 不同
    std::vector<uint32_t> mt(static_cast<size_t>(kW) * kH, 0xFF000000u);
    runRenderer(mt, r, g, gamma, true);
    const Diff d2 = compare(ref, mt);
    check(d2.px == 0, std::string(name) + " (渲染器 多线程)", detailOf(d2));
}

Brush hgrad(float x0, float x1) {
    return Brush::linear(PointF(x0, 200.f), PointF(x1, 200.f))
        .stop(0.f, Color::fromHex(0xFFF06030))
        .stop(1.f, Color::fromHex(0xFF2080E0));
}

} // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const Brush h2 = hgrad(0.f, static_cast<float>(kW));
    const Brush hRev = hgrad(static_cast<float>(kW), 0.f);
    const Brush hWide = hgrad(-200.f, static_cast<float>(kW) + 200.f);
    const Brush h3 = Brush::linear(PointF(0.f, 200.f), PointF(static_cast<float>(kW), 200.f))
                         .stop(0.f, Color::fromHex(0xFF103050))
                         .stop(0.35f, Color::fromHex(0xFF30C080))
                         .stop(1.f, Color::fromHex(0xFFF0E0A0));
    // 带 alpha 色标：LUT 不透明不成立 → 不走模板，但仍必须逐位一致
    const Brush hAlpha = Brush::linear(PointF(0.f, 200.f), PointF(static_cast<float>(kW), 200.f))
                             .stop(0.f, Color(0x20, 0x60, 0xA0, 0x80))
                             .stop(1.f, Color(0xE0, 0x80, 0x20, 0xFF));
    const Brush v = Brush::linear(PointF(350.f, 0.f), PointF(350.f, static_cast<float>(kH)))
                        .stop(0.f, Color::fromHex(0xFF203040))
                        .stop(1.f, Color::fromHex(0xFFE0C0A0));
    const Brush diag = Brush::linear(PointF(0.f, 0.f), PointF(static_cast<float>(kW), static_cast<float>(kH)))
                           .stop(0.f, Color::fromHex(0xFFF06030))
                           .stop(1.f, Color::fromHex(0xFF2080E0));
    const Brush radial = Brush::radial(PointF(350.f, 150.f), 300.f)
                             .stop(0.f, Color::fromHex(0xFFFFFFFF))
                             .stop(1.f, Color::fromHex(0xFF102030));

    for (bool gamma : {false, true}) {
        const char* tag = gamma ? " gamma" : "";
        const Rect full(0, 0, kW, kH);
        runCase((std::string("[1] 横向 2 停 铺满") + tag).c_str(), full, h2, gamma);
        runCase((std::string("[2] 横向 3 停 铺满") + tag).c_str(), full, h3, gamma);
        runCase((std::string("[3] 横向 反向") + tag).c_str(), full, hRev, gamma);
        // [4] 起止落在矩形外：模板里 t 会大面积夹到 0 / 255，最容易暴露夹取错位
        runCase((std::string("[4] 横向 起止在矩形外") + tag).c_str(), full, hWide, gamma);
        runCase((std::string("[5] 横向 半透明色标") + tag).c_str(), full, hAlpha, gamma);
        // [6] 非零原点 + 不贴边：d.left() != 0，模板的偏移最容易写错
        runCase((std::string("[6] 横向 矩形(137,61,400x180)") + tag).c_str(), Rect(137, 61, 400, 180), h2, gamma);
        // [7] 矩形伸出表面：d 被裁，模板宽度 != 矩形宽度
        runCase((std::string("[7] 横向 矩形伸出右/下边") + tag).c_str(), Rect(600, 250, 400, 200), h2, gamma);
        // [8] 一像素宽的窄条：memcpy 长度 1，边界条件最容易漏
        runCase((std::string("[8] 横向 1px 宽") + tag).c_str(), Rect(300, 100, 1, 120), h2, gamma);
        // [9][10][11] 回归：竖向 / 对角 / 径向都不能被横向分支影响
        runCase((std::string("[9] 竖向(回归)") + tag).c_str(), full, v, gamma);
        runCase((std::string("[10] 对角(回归)") + tag).c_str(), full, diag, gamma);
        runCase((std::string("[11] 径向(回归)") + tag).c_str(), full, radial, gamma);
    }

    std::printf("\n%s  (%d fails)\n", g_fails == 0 ? "ALL PASS" : "FAILED", g_fails);
    return g_fails == 0 ? 0 : 1;
}

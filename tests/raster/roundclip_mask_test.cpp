// NakedUI - "圆角遮罩在直边带 tile 内被摘掉"的逐位验收
//
// clipRoundRect + 填充 的旧口径是"每个像素都查一次覆盖率表"：1080p 单色铺满
// 0.21ms，换成同样一块圆角裁剪区就涨到 0.69ms（3.3x）。其中开销全在查表，
// 而整块落在直边带里的 tile 覆盖率恒为 255 —— 这些 tile 直接走无遮罩快路，
// 输出逐位不变。
//
// 这条快路是**纯优化**，不能改变任何一个像素。验收方式：
//   A. 参考：手工造一张圆角覆盖率表（makeRoundRectMask），交给 Rasterizer
//      对整块表面 fillRectFast / fillRectGradient —— 永远带遮罩，不经过 tile 判定。
//   B. 实测：Renderer 渲染 clipRoundRect + fillRect 的 DisplayList（多 tile，
//      内部绝大多数 tile 会摘掉遮罩）。
// 两者必须逐字节相同。判定条件写松一点点（把"碰得到圆角"的 tile 也摘掉遮罩），
// 边界上就会立刻差出像素 —— 所以卡片特意做成骑 tile 边界、且不全屏的尺寸。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/brush.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/surface.h"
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
    char buf[220];
    std::snprintf(buf, sizeof buf, "%ld px differ, max delta %d, first at (%d,%d) in-tile(%d,%d)", d.px, d.maxDelta,
                  d.at % kW, d.at / kW, (d.at % kW) % 256, (d.at / kW) % 256);
    return buf;
}

// 参考：整块表面一次铺，遮罩永远在（等价于"每个 tile 都老老实实查表"）
void refFill(std::vector<uint32_t>& px, const Rect& card, float radius, const Rect& r, const Brush& g,
             const Color& c, bool useGrad, bool gamma) {
    std::vector<uint8_t> bits;
    makeRoundRectMask(card.w, card.h, radius, bits);
    ClipMask cm;
    cm.bits[0] = bits.data();
    cm.stride[0] = card.w;
    cm.ox[0] = card.x;
    cm.oy[0] = card.y;
    cm.count = 1;
    Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, PixelFormat::BGRA8);
    Rasterizer rz;
    if (useGrad) {
        rz.fillRectGradient(s, r, g, PixelFormat::BGRA8, gamma, &cm);
    } else {
        rz.fillRectFast(s, r, makeBrush(c, PixelFormat::BGRA8, gamma), &cm);
    }
}

// 实测：走渲染器（多 tile，直边带内的 tile 会摘掉遮罩）
void runFill(std::vector<uint32_t>& px, const Rect& card, int radius, const Rect& r, const Brush& g,
             const Color& c, bool useGrad, bool multithreaded, bool gamma) {
    Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, PixelFormat::BGRA8);
    DisplayList list;
    DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
    cv.save();
    cv.clipRoundRect(card, radius);
    if (useGrad) {
        cv.fillRect(r, g);
    } else {
        cv.fillRect(r, c);
    }
    cv.restore();
    EngineConfig cfg;
    cfg.multithreaded = multithreaded;
    cfg.gammaCorrectBlend = gamma;
    setEngineConfig(cfg);
    Renderer renderer;
    renderer.render(s, list);
}

void runCase(const char* name, const Rect& card, int radius, const Rect& r, const Color& c, const Brush& g,
             bool useGrad, bool gamma) {
    std::vector<uint32_t> ref(static_cast<size_t>(kW) * kH, 0xFF000000u);
    std::vector<uint32_t> got(static_cast<size_t>(kW) * kH, 0xFF000000u);
    refFill(ref, card, static_cast<float>(radius), r, g, c, useGrad, gamma);
    runFill(got, card, radius, r, g, c, useGrad, false, gamma);
    const Diff d1 = compare(ref, got);
    check(d1.px == 0, name, detailOf(d1));
    // A/B 两边必须各自从同一张空画布开始：拿填好的 ref 当起点，半透明会叠两遍
    std::vector<uint32_t> mt(static_cast<size_t>(kW) * kH, 0xFF000000u);
    runFill(mt, card, radius, r, g, c, useGrad, true, gamma);
    const Diff d2 = compare(ref, mt);
    check(d2.px == 0, std::string(name) + " (多线程)", detailOf(d2));
    const Diff d3 = compare(got, mt);
    check(d3.px == 0, std::string(name) + " (多线程 vs 单线程)", detailOf(d3));
}

Brush linearGrad() {
    return Brush::linear(PointF(0.f, 0.f), PointF(static_cast<float>(kW), static_cast<float>(kH)))
        .stop(0.f, Color::fromHex(0xFFF06030))
        .stop(1.f, Color::fromHex(0xFF2080E0));
}

} // namespace

int main() {
    const Color solid = Color::fromHex(0xFF356BA7);
    const Color half = Color(0x35, 0x6B, 0xA7, 0x80);
    const Brush grad = linearGrad();

    const Rect full(0, 0, kW, kH);
    const Rect card(60, 40, 400, 300);   // 骑 tile 边界、不贴边：边界 tile 必须查表
    const Rect small(101, 83, 262, 181);
    const Brush none;

    for (int pass = 0; pass < 2; ++pass) {
        const bool gamma = pass == 1;
        const char* tag = gamma ? " gamma" : "";

        runCase((std::string("全屏卡片 r=40 单色") + tag).c_str(), full, 40, full, solid, none, false, gamma);
        runCase((std::string("全屏卡片 r=40 半透明") + tag).c_str(), full, 40, full, half, none, false, gamma);
        runCase((std::string("全屏卡片 r=40 渐变") + tag).c_str(), full, 40, full, solid, grad, true, gamma);
        runCase((std::string("卡片(60,40,400x300) r=24 单色") + tag).c_str(), card, 24, card, solid, none, false,
                gamma);
        runCase((std::string("卡片(60,40,400x300) r=24 半透明") + tag).c_str(), card, 24, card, half, none, false,
                gamma);
        runCase((std::string("卡片(60,40,400x300) r=24 渐变") + tag).c_str(), card, 24, card, solid, grad, true, gamma);
        runCase((std::string("小卡片(101,83,262x181) r=16 单色") + tag).c_str(), small, 16, small, solid, none, false,
                gamma);
        runCase((std::string("小卡片(101,83,262x181) r=16 渐变") + tag).c_str(), small, 16, small, solid, grad, true,
                gamma);
        runCase((std::string("r=0 退化成矩形") + tag).c_str(), card, 0, card, half, none, false, gamma);
        // r 远大于半高：四个圆角吃掉整块，一条直边带都不剩 —— 快路应当一次都不命中
        runCase((std::string("r=400 全圆角") + tag).c_str(), card, 400, card, solid, none, false, gamma);
        // 负数半径：makeRoundRectMask / 渲染器都按 0 处理
        runCase((std::string("r=-5") + tag).c_str(), card, -5, card, half, none, false, gamma);
        // 填充矩形比裁剪区小（常见：卡片内 padding 的内部块）
        runCase((std::string("内缩填充") + tag).c_str(), card, 24, Rect(90, 70, 340, 240), half, none, false, gamma);
    }

    std::printf("\n%s  (%d fails)\n", g_fails == 0 ? "ALL PASS" : "FAILED", g_fails);
    return g_fails == 0 ? 0 : 1;
}

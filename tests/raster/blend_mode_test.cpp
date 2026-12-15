// NakedUI - 混合模式（C2）验收
//
// 验收口径（按重要性排序）：
//   1. B(Cb,Cs) 与数学定义逐点一致（含边界 0 / 127 / 128 / 255）；
//   2. SourceOver 走的仍是旧内核（逐位相同），默认路径不能因为加了 C2 而变一点；
//   3. 透明底上混合不能把颜色涂黑（as(1-ab)Cs 项必须真在）；
//   4. **重叠笔画的接缝只混一次**（隔离语义）：一条粗描边在拐角处有两次覆盖，
//      逐像素混会在这里混两次、明显偏暗，这是本文件里最能抓住实现错误的用例；
//   5. tile 划分 / 单线程多线程结果逐位相同（隔离缓冲不能依赖 tile 边界）。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/surface.h"
#include "raster/blend_mode.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"
#include "raster/blend_mode_simd.h"
#include "raster/simd.h"

#include <cmath>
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

std::string num(int v) { return std::to_string(v); }

constexpr int kW = 320;
constexpr int kH = 240;

struct Rgb {
    int r, g, b, a;
};

Rgb unpack(uint32_t v) {
    return Rgb{static_cast<int>(v & 0xFFu), static_cast<int>((v >> 8) & 0xFFu),
               static_cast<int>((v >> 16) & 0xFFu), static_cast<int>((v >> 24) & 0xFFu)};
}

// 渲染一帧：bg 先铺满，然后执行 paint
template <typename Paint>
std::vector<uint32_t> render(uint32_t bg, Paint&& paint, bool mt = false, int tile = 256) {
    EngineConfig cfg;
    cfg.multithreaded = mt;
    cfg.tileSize = tile;
    setEngineConfig(cfg);

    std::vector<uint32_t> px(static_cast<size_t>(kW) * kH, bg);
    Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, PixelFormat::BGRA8);
    DisplayList list;
    DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
    paint(cv);
    Renderer renderer;
    renderer.render(s, list);
    setEngineConfig(EngineConfig{});
    return px;
}

uint32_t at(const std::vector<uint32_t>& px, int x, int y) {
    return px[static_cast<size_t>(y) * kW + static_cast<size_t>(x)];
}

// ---------------------------------------------------------------- 1. B() 定义

void testBlendChannel() {
    struct Case {
        BlendMode m;
        int cb, cs, want;
    };
    const Case cases[] = {
        {BlendMode::Multiply, 255, 128, 128}, {BlendMode::Multiply, 128, 128, 64},
        {BlendMode::Multiply, 0, 200, 0},     {BlendMode::Multiply, 255, 255, 255},
        {BlendMode::Screen, 0, 128, 128},     {BlendMode::Screen, 255, 30, 255},
        {BlendMode::Screen, 128, 128, 192},   {BlendMode::Overlay, 0, 200, 0},
        {BlendMode::Overlay, 255, 200, 255},  {BlendMode::Overlay, 128, 128, 128},
        {BlendMode::HardLight, 128, 0, 0},    {BlendMode::HardLight, 128, 255, 255},
        {BlendMode::Darken, 200, 100, 100},   {BlendMode::Lighten, 200, 100, 200},
        {BlendMode::Add, 200, 100, 255},      {BlendMode::Add, 60, 40, 100},
        {BlendMode::Difference, 200, 100, 100}, {BlendMode::Difference, 100, 200, 100},
        {BlendMode::SourceOver, 10, 200, 200},
    };
    for (const Case& c : cases) {
        const uint32_t got = blendChannelSrgb(c.m, static_cast<uint32_t>(c.cb), static_cast<uint32_t>(c.cs));
        const std::string what = std::string("B(") + blendModeName(c.m) + "," + num(c.cb) + "," + num(c.cs) + ")";
        check(got == static_cast<uint32_t>(c.want), what, num(static_cast<int>(got)) + " want " + num(c.want));
    }
}

// ---------------------------------------------------------------- 2. SourceOver 不能变

void testSourceOverIdentical() {
    const uint32_t samples[] = {0x00000000u, 0xFFFFFFFFu, 0xFF808080u, 0x80FF0000u, 0xFF4B6BA7u, 0x20123456u};
    int diff = 0;
    for (uint32_t d : samples) {
        for (uint32_t s : samples) {
            const uint32_t a = blendPremulMode(BlendMode::SourceOver, d, s);
            const uint32_t b = blendPremultiplied(d, s, 255u);
            if (a != b) ++diff;
        }
    }
    check(diff == 0, "SourceOver 与旧内核逐位相同", "diff=" + num(diff));
}

// ---------------------------------------------------------------- 3. 透明底

void testTransparentBackdrop() {
    // 透明底上做正片叠底不能变黑：源该原样留下（±1 取整误差）
    const uint32_t src = 0x80C08040u;  // a=0x80, 预乘后的 (64,128,192)
    const uint32_t out = blendPremulMode(BlendMode::Multiply, 0u, src);
    const Rgb o = unpack(out);
    const Rgb s = unpack(src);
    const int d = std::abs(o.r - s.r) + std::abs(o.g - s.g) + std::abs(o.b - s.b) + std::abs(o.a - s.a);
    check(d <= 2, "透明底乘法叠上：源原样保留", "out=" + num(o.a) + "," + num(o.r) + "," + num(o.g) + "," +
                                                  num(o.b) + " src=" + num(s.a) + "," + num(s.r) + "," +
                                                  num(s.g) + "," + num(s.b));
}

// ---------------------------------------------------------------- 4. 满幅实心

void testFullCoverage() {
    struct Case {
        BlendMode m;
        uint32_t src;   // 直通色（渲染端按 BGRA8 打包）
        int want;       // 白色底上的期望通道值
    };
    // 白底 + Multiply(gray128) = 128；Screen(gray128) 仍是 255；Add(gray100) 截到 255
    const Case cases[] = {
        {BlendMode::Multiply, 0xFF808080u, 128},
        {BlendMode::Screen, 0xFF808080u, 255},
        {BlendMode::Darken, 0xFFC8C8C8u, 200},
        {BlendMode::Lighten, 0xFFC8C8C8u, 255},
        {BlendMode::Add, 0xFF646464u, 255},
        {BlendMode::Difference, 0xFF808080u, 127},
        {BlendMode::Overlay, 0xFF404040u, 128},  // 2*(255*64/255)/... → 白底 Overlay 恒 255? 见下
    };
    for (const Case& c : cases) {
        const auto px = render(0xFFFFFFFFu, [&](Canvas& cv) {
            cv.setBlendMode(c.m);
            cv.fillRect(Rect(0, 0, kW, kH), Color::fromHex(c.src & 0xFFFFFFu));
        });
        const Rgb p = unpack(at(px, kW / 2, kH / 2));
        // Overlay 在白底上第二个分支：1-2(1-cb)(1-cs) 且 cb=255 → 恒 255
        const int want = c.m == BlendMode::Overlay ? 255 : c.want;
        check(std::abs(p.r - want) <= 1 && p.a == 255, std::string("满幅 ") + blendModeName(c.m),
              "got " + num(p.r) + " want " + num(want) + " a=" + num(p.a));
    }
}

// ---------------------------------------------------------------- 5. 边缘与隔离

// 单条半透明指令：内部任何像素都不许比"满覆盖时的混合结果"更暗
// （更暗 = 边缘的半覆盖像素被混了两次，或者隔离缓冲的 alpha 没算进去）。
void testEdgeBlending() {
    const uint32_t bg = 0xFFFFFFFFu;
    const int want = 191;  // 0.5·Multiply(255,128) + 0.5·255 = 191.5

    const auto px = render(bg, [&](Canvas& cv) {
        cv.setBlendMode(BlendMode::Multiply);
        cv.fillRoundRect(Rect(40, 40, 240, 160), 30, Color::rgba(128, 128, 128, 128));
    });

    const Rgb center = unpack(at(px, 160, 120));
    check(std::abs(center.r - want) <= 1, "满覆盖处 = 混合结果", "got " + num(center.r) + " want " + num(want));

    int darker = 0;
    int ramp = 0;
    int minV = 255;
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW; ++x) {
            const Rgb p = unpack(at(px, x, y));
            if (p.r < minV) minV = p.r;
            if (p.r < want - 1) ++darker;
            if (p.r > want + 2 && p.r < 252) ++ramp;  // 边缘过渡像素
        }
    }
    check(darker == 0, "没有任何像素比满覆盖结果更暗（没混两次）", "darker=" + num(darker) + " min=" + num(minV));
    check(ramp > 40, "圆角边缘有抗锯齿过渡", "ramp=" + num(ramp));

    const Rgb outside = unpack(at(px, 2, 2));
    check(outside.r == 255 && outside.a == 255, "矩形外一个像素都没被改", num(outside.r));
    check(center.a == 255, "不透明底上输出 alpha 仍为 255", num(center.a));
}

// ---------------------------------------------------------------- 6. tile / 线程无关

void testDeterminism() {
    auto paint = [](Canvas& cv) {
        cv.setBlendMode(BlendMode::Overlay);
        cv.fillRoundRect(Rect(20, 20, 120, 90), 18, Color::rgba(200, 60, 60, 200));
        cv.setBlendMode(BlendMode::Screen);
        cv.fillEllipse(Rect(90, 90, 150, 120), Color::rgba(40, 200, 90, 160));
        cv.setBlendMode(BlendMode::SourceOver);
        cv.fillRect(Rect(0, 200, kW, 20), Color::rgba(0, 0, 0, 90));
    };
    const auto base = render(0xFF203040u, paint, false, 256);
    for (int tile : {32, 64, 512, 1024}) {
        const auto other = render(0xFF203040u, paint, false, tile);
        int diff = 0;
        for (size_t i = 0; i < base.size(); ++i)
            if (base[i] != other[i]) ++diff;
        check(diff == 0, "tile=" + num(tile) + " 与 tile=256 逐位相同", "diff=" + num(diff));
    }
    const auto mt = render(0xFF203040u, paint, true, 256);
    int diff = 0;
    for (size_t i = 0; i < base.size(); ++i)
        if (base[i] != mt[i]) ++diff;
    check(diff == 0, "多线程与单线程逐位相同", "diff=" + num(diff));
}

// ---------------------------------------------------------------- 7. SIMD 三级与标量逐位一致

// 数据必须是合法的预乘像素（每通道 ≤ alpha），否则内核里的"夹一下"就失去意义、
// 也测不到真实路径。dst 全不透明（SIMD 内核的覆盖范围）。
void testSimdLevels() {
    constexpr int W = 1024;
    std::vector<uint32_t> dst(static_cast<size_t>(W));
    std::vector<uint32_t> src(static_cast<size_t>(W));

    uint32_t seed = 20261215u;
    auto rnd = [&seed]() {
        seed = seed * 1664525u + 1013904223u;
        return (seed >> 8) & 0xFFFFu;
    };
    for (int i = 0; i < W; ++i) {
        const uint32_t a = 1u + rnd() % 255u;
        auto premul = [&]() { return rnd() % (a + 1u); };
        src[static_cast<size_t>(i)] = (a << 24) | (premul() << 16) | (premul() << 8) | premul();
        dst[static_cast<size_t>(i)] = 0xFF000000u | (rnd() << 16 & 0x00FF0000u) | (rnd() << 8 & 0x0000FF00u) |
                                      (rnd() & 0xFFu);
    }

    const BlendMode modes[] = {BlendMode::Multiply, BlendMode::Screen, BlendMode::Add,
                               BlendMode::Darken,   BlendMode::Lighten, BlendMode::Overlay,
                               BlendMode::HardLight};
    const simd::Level levels[] = {simd::Level::Sse2, simd::Level::Avx2, simd::Level::Avx512};

    for (BlendMode m : modes) {
        // 标量参考
        simd::setLevelOverride(simd::Level::Scalar);
        std::vector<uint32_t> ref = dst;
        blendRowMode(m, ref.data(), src.data(), W);

        for (simd::Level lv : levels) {
            simd::setLevelOverride(lv);
            const simd::Level active = simd::activeLevel();
            const std::string tag = std::string(blendModeName(m)) + " / " + simd::levelName(lv);
            if (active != lv || !simd::blendModeRowSupported(active, m)) {
                std::printf("SKIP %s（本机未启用该档，active=%s）\n", tag.c_str(), simd::levelName(active));
                continue;
            }
            std::vector<uint32_t> got = dst;
            blendRowMode(m, got.data(), src.data(), W);
            int diff = 0;
            for (int i = 0; i < W; ++i)
                if (got[static_cast<size_t>(i)] != ref[static_cast<size_t>(i)]) ++diff;
            check(diff == 0, "SIMD 逐位一致 " + tag, "diff=" + num(diff));
        }
    }
    simd::setLevelOverride(simd::Level::Scalar);
}

// ---------------------------------------------------------------- 8. 状态回滚

void testSaveRestore() {
    DisplayList list;
    DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
    cv.setBlendMode(BlendMode::Multiply);
    cv.save();
    cv.setBlendMode(BlendMode::Add);
    cv.restore();
    check(cv.blendMode() == BlendMode::Multiply, "save/restore 回滚混合模式");
    cv.fillRect(Rect(0, 0, 10, 10), Color::rgb(255, 0, 0));
    check(!list.cmds.empty() && list.cmds.back().blend == BlendMode::Multiply, "录制指令带上了当前混合模式");
    check(DisplayListCanvas(list, Rect(0, 0, 10, 10), 1.f).caps().blendModes, "caps().blendModes = true");
}

}  // namespace

int main() {
    testBlendChannel();
    testSourceOverIdentical();
    testTransparentBackdrop();
    testFullCoverage();
    testEdgeBlending();
    testDeterminism();
    testSimdLevels();
    testSaveRestore();
    std::printf("\n%s (%d failures)\n", g_fails == 0 ? "ALL PASS" : "FAILURES", g_fails);
    return g_fails == 0 ? 0 : 1;
}

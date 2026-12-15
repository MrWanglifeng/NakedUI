// NakedUI - M6：覆盖率 × 裁剪遮罩合成（SIMD）的等价性验收
//
// 带 ClipMask 的覆盖率合成以前整段是标量，是圆角卡片、图层裁剪、带裁剪的字形/阴影的
// 公共路径（实测比无遮罩慢 8.5x~10.7x）。SIMD 版把"覆盖率 × 各层遮罩"先调制再复用
// 同一个混合内核，所以这里要守住三件事：
//   1. 调制必须**逐层截断** (a*m)/255，不能合并成一次乘法（差 1 就会让整块颜色偏）；
//   2. (p + 1 + (p>>8)) >> 8 必须在 p ∈ [0, 65025] 全域精确等于 p/255；
//   3. 分块（256 字节）与尾部余数不能漏像素，mask 行的 ox/oy 偏移必须应用正确。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/surface.h"
#include "raster/rasterizer.h"
#include "raster/simd.h"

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

uint32_t rngState = 0x12345678u;
uint32_t rnd() {
    rngState = rngState * 1664525u + 1013904223u;
    return rngState >> 8;
}

// 一个"预乘"的目标像素
uint32_t makeDst() {
    const uint32_t a = rnd() & 0xFFu;
    return (a << 24) | ((rnd() & 0xFFu) << 16) | ((rnd() & 0xFFu) << 8) | (rnd() & 0xFFu);
}

// 直接比对内核：一路强制标量、一路走当前档位
int compareLayers(int n, int layerCount, const char* tag) {
    std::vector<uint8_t> cov(n);
    std::vector<std::vector<uint8_t>> masks(static_cast<size_t>(layerCount), std::vector<uint8_t>(n));
    for (int i = 0; i < n; ++i) cov[i] = static_cast<uint8_t>(rnd());
    for (int m = 0; m < layerCount; ++m) {
        for (int i = 0; i < n; ++i) masks[static_cast<size_t>(m)][i] = static_cast<uint8_t>(rnd());
    }

    std::vector<uint32_t> a(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) a[i] = makeDst();
    std::vector<uint32_t> b = a;

    const uint8_t* ptrs[4] = {nullptr, nullptr, nullptr, nullptr};
    for (int m = 0; m < layerCount; ++m) ptrs[m] = masks[static_cast<size_t>(m)].data();

    const uint32_t brush = 0xB4285AC8u;   // 半透明预乘色

    simd::setLevelOverride(simd::Level::Scalar);
    simd::blendMaskRowLayered(a.data(), cov.data(), ptrs, layerCount, n, brush);
    simd::setLevelOverride(simd::cpuLevel());
    simd::blendMaskRowLayered(b.data(), cov.data(), ptrs, layerCount, n, brush);

    int diff = 0;
    for (int i = 0; i < n; ++i) diff += (a[i] != b[i]) ? 1 : 0;
    check(diff == 0, std::string("内核等价 ") + tag + " layers=" + std::to_string(layerCount),
          "n=" + std::to_string(n) + " diff=" + std::to_string(diff));
    return diff;
}

// +1 恒等式在全域成立
void testDiv255Identity() {
    std::printf("\n-- (p+1+(p>>8))>>8 == p/255 全域 --\n");
    int bad = 0;
    for (uint32_t x = 0; x <= 255; ++x) {
        for (uint32_t y = 0; y <= 255; ++y) {
            const uint32_t p = x * y;
            const uint32_t fast = (p + 1 + (p >> 8)) >> 8;
            if (fast != p / 255u) ++bad;
        }
    }
    check(bad == 0, "恒定式 65536 组全对", "bad=" + std::to_string(bad));
}

void testEdgeValues() {
    std::printf("\n-- 边界值：全 0 / 全 255 / 交替 --\n");
    const int n = 300;
    for (int layerCount = 1; layerCount <= 4; ++layerCount) {
        for (int mode = 0; mode < 4; ++mode) {
            std::vector<uint8_t> cov(n);
            std::vector<std::vector<uint8_t>> masks(static_cast<size_t>(layerCount), std::vector<uint8_t>(n));
            for (int i = 0; i < n; ++i) {
                switch (mode) {
                case 0: cov[i] = 255; break;
                case 1: cov[i] = 0; break;
                case 2: cov[i] = static_cast<uint8_t>(i & 1 ? 255 : 0); break;
                default: cov[i] = 1; break;
                }
            }
            for (int m = 0; m < layerCount; ++m) {
                for (int i = 0; i < n; ++i) {
                    masks[static_cast<size_t>(m)][i] =
                        (mode == 0) ? 255 : (mode == 1 ? 0 : static_cast<uint8_t>((i + m) & 1 ? 255 : 0));
                }
            }
            std::vector<uint32_t> a(static_cast<size_t>(n));
            for (int i = 0; i < n; ++i) a[i] = makeDst();
            std::vector<uint32_t> b = a;
            const uint8_t* ptrs[4] = {nullptr, nullptr, nullptr, nullptr};
            for (int m = 0; m < layerCount; ++m) ptrs[m] = masks[static_cast<size_t>(m)].data();
            simd::setLevelOverride(simd::Level::Scalar);
            simd::blendMaskRowLayered(a.data(), cov.data(), ptrs, layerCount, n, 0x80A03020u);
            simd::setLevelOverride(simd::cpuLevel());
            simd::blendMaskRowLayered(b.data(), cov.data(), ptrs, layerCount, n, 0x80A03020u);
            int diff = 0;
            for (int i = 0; i < n; ++i) diff += (a[i] != b[i]) ? 1 : 0;
            check(diff == 0, "边界 layer=" + std::to_string(layerCount) + " mode=" + std::to_string(mode),
                  "diff=" + std::to_string(diff));
        }
    }
}

// 走 Rasterizer::blitCoverage 的公共路径，带 ox/oy 偏移的 ClipMask
void testBlitCoverageE2E() {
    std::printf("\n-- blitCoverage 端到端（含 ox/oy 偏移）--\n");
    const int W = 320, H = 240;
    const int covW = 200, covH = 160;
    const int ox = 37, oy = 21;

    std::vector<uint8_t> cov(static_cast<size_t>(covW) * covH);
    for (auto& v : cov) v = static_cast<uint8_t>(rnd());

    std::vector<uint8_t> mask(static_cast<size_t>(W) * H);
    for (auto& v : mask) v = static_cast<uint8_t>(rnd());

    for (int layerCount = 1; layerCount <= 3; ++layerCount) {
        for (bool opaque : {true, false}) {
            std::vector<uint32_t> pa(static_cast<size_t>(W) * H, 0xFF203040u);
            std::vector<uint32_t> pb = pa;
            Surface sa = Surface::fromBuffer(pa.data(), W, H, W, PixelFormat::BGRA8);
            Surface sb = Surface::fromBuffer(pb.data(), W, H, W, PixelFormat::BGRA8);

            ClipMask cm;
            for (int k = 0; k < layerCount; ++k) {
                cm.bits[k] = mask.data();
                cm.stride[k] = W;
                cm.ox[k] = ox;   // 让 rowBase 的偏移必须被正确应用
                cm.oy[k] = oy;
            }
            cm.count = layerCount;

            const Color c(40, 90, 200, opaque ? 255 : 180);
            const RasterBrush br = makeBrush(c, PixelFormat::BGRA8, false);
            Rasterizer r;

            simd::setLevelOverride(simd::Level::Scalar);
            r.blitCoverage(sa, ox + 5, oy + 7, cov.data(), covW, covH, covW, br, &cm);
            simd::setLevelOverride(simd::cpuLevel());
            r.blitCoverage(sb, ox + 5, oy + 7, cov.data(), covW, covH, covW, br, &cm);

            int diff = 0;
            for (size_t i = 0; i < pa.size(); ++i) diff += (pa[i] != pb[i]) ? 1 : 0;
            check(diff == 0, "e2e layers=" + std::to_string(layerCount) + (opaque ? " opaque" : " alpha180"),
                  "diff=" + std::to_string(diff));
        }
    }
}

// fillRectFast 的多层遮罩合成：早期实现只乘了前 3 层，count==4 时第 4 层被静默漏掉
// （遮罩没乘满 ⇒ 画面偏亮，实测偏差可达 30+）。
//
// 基准选 blitCoverage 而不是通用 fill：fill 的快速路径走 ClipMask::mulCoverage 的
// **近似** /255（(a*b+0x80+(...))>>8，误差 < 1/255），而 fillRectFast / blitCoverage 走
// 精确 (a*b)/255。4 层累积下来两条路径本来就会差几个数位，拿它当基准只会测出既有差异。
// 这里两条都走精确路径，才能逐字节对拍。
void testFourLayerRectFast() {
    std::printf("\n-- fillRectFast 4 层遮罩与 blitCoverage 对拍 --\n");
    const int W = 128, H = 96;
    std::vector<uint8_t> cov(static_cast<size_t>(W) * H, 255);
    for (int mode = 0; mode < 3; ++mode) {
        std::vector<uint8_t> masks[4];
        for (int k = 0; k < 4; ++k) {
            masks[k].assign(static_cast<size_t>(W) * H, 0);
            for (auto& v : masks[k]) {
                switch (mode) {
                case 0: v = 255; break;                          // 全满：4 层乘完仍是 255
                case 1: v = static_cast<uint8_t>(rnd()); break;  // 随机
                default: v = static_cast<uint8_t>((k & 1) ? 200 : 180); break;
                }
            }
        }
        ClipMask cm;
        for (int k = 0; k < 4; ++k) {
            cm.bits[k] = masks[k].data();
            cm.stride[k] = W;
        }
        cm.count = 4;

        std::vector<uint32_t> pa(static_cast<size_t>(W) * H, 0xFF6A7A8Au);
        std::vector<uint32_t> pb = pa;
        Surface sa = Surface::fromBuffer(pa.data(), W, H, W, PixelFormat::BGRA8);
        Surface sb = Surface::fromBuffer(pb.data(), W, H, W, PixelFormat::BGRA8);
        const Rect r(0, 0, W, H);
        const RasterBrush br = makeBrush(Color(60, 140, 220, 255), PixelFormat::BGRA8, false);
        Rasterizer rz;

        rz.fillRectFast(sa, r, br, &cm);
        rz.blitCoverage(sb, 0, 0, cov.data(), W, H, W, br, &cm);

        int diff = 0, maxd = 0;
        for (size_t i = 0; i < pa.size(); ++i) {
            if (pa[i] == pb[i]) continue;
            ++diff;
            for (int sh = 0; sh < 32; sh += 8) {
                const int d = std::abs(static_cast<int>((pa[i] >> sh) & 255u) - static_cast<int>((pb[i] >> sh) & 255u));
                if (d > maxd) maxd = d;
            }
        }
        check(diff == 0, "4 层遮罩 fillRectFast == blitCoverage (mode " + std::to_string(mode) + ")",
              "diff=" + std::to_string(diff) + " maxd=" + std::to_string(maxd));
    }

    // 额外守住"第 4 层真的参与了"：3 层与 4 层在同一批遮罩下必须产生不同结果，
    // 否则修复只是删掉了漏乘而没接上第 4 层。
    {
        std::vector<uint8_t> masks[4];
        for (int k = 0; k < 4; ++k) {
            masks[k].assign(static_cast<size_t>(W) * H, 0);
            for (auto& v : masks[k]) v = static_cast<uint8_t>(128 + (k * 20));
        }
        ClipMask cm3;
        for (int k = 0; k < 3; ++k) {
            cm3.bits[k] = masks[k].data();
            cm3.stride[k] = W;
        }
        cm3.count = 3;
        ClipMask cm4 = cm3;
        cm4.bits[3] = masks[3].data();
        cm4.stride[3] = W;
        cm4.count = 4;

        std::vector<uint32_t> pa(static_cast<size_t>(W) * H, 0xFF000000u);
        std::vector<uint32_t> pb = pa;
        Surface sa = Surface::fromBuffer(pa.data(), W, H, W, PixelFormat::BGRA8);
        Surface sb = Surface::fromBuffer(pb.data(), W, H, W, PixelFormat::BGRA8);
        const RasterBrush br = makeBrush(Color(255, 255, 255, 255), PixelFormat::BGRA8, false);
        Rasterizer rz;
        rz.fillRectFast(sa, Rect(0, 0, W, H), br, &cm3);
        rz.fillRectFast(sb, Rect(0, 0, W, H), br, &cm4);
        int diff = 0;
        for (size_t i = 0; i < pa.size(); ++i) diff += (pa[i] != pb[i]) ? 1 : 0;
        check(diff == static_cast<int>(pa.size()), "第 4 层确实参与（4 层结果与 3 层全不同）",
              "diff=" + std::to_string(diff) + " total=" + std::to_string(pa.size()));
    }
}

// 渐变 + 多层遮罩：以前 count>1 直接退回逐像素标量，等于圆角卡片上的渐变吃不到 SIMD。
// 这里验证"多层先乘成一层"的结果与 Simd/Scalar 逐字节一致。
void testGradientMultiLayer() {
    std::printf("\n-- 渐变 + 多层遮罩：SIMD 与标量逐字节一致 --\n");
    const int W = 200, H = 160;
    std::vector<uint8_t> mA(static_cast<size_t>(W) * H), mB(static_cast<size_t>(W) * H);
    for (int i = 0; i < W * H; ++i) {
        mA[static_cast<size_t>(i)] = static_cast<uint8_t>(rnd());
        mB[static_cast<size_t>(i)] = static_cast<uint8_t>(rnd());
    }
    ClipMask cm;
    cm.bits[0] = mA.data();
    cm.stride[0] = W;
    cm.bits[1] = mB.data();
    cm.stride[1] = W;
    cm.count = 2;

    Brush g;
    g.kind = BrushKind::LinearGradient;
    g.from = PointF(0.f, 0.f);
    g.to = PointF(static_cast<float>(W), static_cast<float>(H));
    g.stop(0.f, Color(40, 90, 200, 255));
    g.stop(1.f, Color(220, 80, 60, 255));

    Brush ga = g;   // 半透明色标：走 over 分支
    ga = Brush::linear(PointF(0.f, 0.f), PointF(static_cast<float>(W), static_cast<float>(H)));
    ga.stop(0.f, Color(40, 90, 200, 170));
    ga.stop(1.f, Color(220, 80, 60, 170));

    const Rect r(0, 0, W, H);
    Contours cs;
    cs.push_back({PointF(0.f, 0.f), PointF(static_cast<float>(W), 0.f), PointF(static_cast<float>(W), static_cast<float>(H)),
                  PointF(0.f, static_cast<float>(H))});

    for (int variant = 0; variant < 2; ++variant) {
        const Brush& brush = variant == 0 ? g : ga;
        std::vector<uint32_t> pa(static_cast<size_t>(W) * H, 0xFF303840u);
        std::vector<uint32_t> pb = pa;
        Surface sa = Surface::fromBuffer(pa.data(), W, H, W, PixelFormat::BGRA8);
        Surface sb = Surface::fromBuffer(pb.data(), W, H, W, PixelFormat::BGRA8);
        Rasterizer rz;

        simd::setLevelOverride(simd::Level::Scalar);
        rz.fillGradient(sa, cs, r, brush, PixelFormat::BGRA8, false, &cm);
        simd::setLevelOverride(simd::cpuLevel());
        rz.fillGradient(sb, cs, r, brush, PixelFormat::BGRA8, false, &cm);

        int diff = 0;
        for (size_t i = 0; i < pa.size(); ++i) diff += (pa[i] != pb[i]) ? 1 : 0;
        check(diff == 0, std::string("渐变 2 层遮罩 ") + (variant == 0 ? "不透明" : "半透明"),
              "diff=" + std::to_string(diff));
    }
}

// 无遮罩路径不能被改坏：nullptr mask 数组应等价于 blendMaskRow
void testNoMaskFallback() {
    std::printf("\n-- 空 masks 退回普通路径 --\n");
    const int n = 500;
    std::vector<uint8_t> cov(n);
    for (auto& v : cov) v = static_cast<uint8_t>(rnd());
    std::vector<uint32_t> a(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) a[i] = makeDst();
    std::vector<uint32_t> b = a;
    const uint32_t brush = 0x60305070u;
    simd::blendMaskRow(a.data(), cov.data(), n, brush);
    simd::blendMaskRowLayered(b.data(), cov.data(), nullptr, 0, n, brush);
    int diff = 0;
    for (int i = 0; i < n; ++i) diff += (a[i] != b[i]) ? 1 : 0;
    check(diff == 0, "maskCount=0 与 blendMaskRow 逐字节相同", "diff=" + std::to_string(diff));
}

} // namespace

int main() {
    std::printf("SIMD 档位 = %s\n", simd::levelName(simd::activeLevel()));
    testDiv255Identity();
    std::printf("\n-- 随机数据：各层数 × 各种长度（跨 256 块 + 余数）--\n");
    for (int n : {1, 7, 8, 15, 16, 255, 256, 257, 511, 512, 1000}) {
        for (int layerCount = 1; layerCount <= 4; ++layerCount) compareLayers(n, layerCount, "");
    }
    testEdgeValues();
    testBlitCoverageE2E();
    testFourLayerRectFast();
    testGradientMultiLayer();
    testNoMaskFallback();
    std::printf("\n%s (%d 项失败)\n", g_fails == 0 ? "ALL PASS" : "FAILED", g_fails);
    return g_fails == 0 ? 0 : 1;
}
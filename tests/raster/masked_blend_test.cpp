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
    testNoMaskFallback();
    std::printf("\n%s (%d 项失败)\n", g_fails == 0 ? "ALL PASS" : "FAILED", g_fails);
    return g_fails == 0 ? 0 : 1;
}
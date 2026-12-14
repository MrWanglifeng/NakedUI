// NakedUI - SIMD 内核隔离测速
//
// nakedui_bench 测的是"整条渲染管线里某个场景"的耗时，混着光栅、裁剪、任务图；
// 想判断某一档内核本身值不值，必须把它们单独拎出来跑。这个程序只做这件事：
// 对同一块 1080p 缓冲，按 Scalar / SSE2 / AVX2 / AVX-512BW 逐档跑
// compositePremulRow（组透明合成）与 fillRowPremul（常量色覆盖），各取 7 次最好值。
//
// 用法：
//   nakedui_simd_bench            # 逐档全跑（本机不支持的档会自动跳过）
//   NAKEDUI_SIMD=sse2 nakedui_simd_bench   # 只跑不超过 sse2 的档
//
// 注意绝对值随 CPU / 负载变化，只用来看同一台机器上的档位比值。
#include "raster/simd.h"

#include <chrono>
#include <cstdio>
#include <vector>

using namespace nui;

namespace {

constexpr int kPixels = 1920 * 1080;
constexpr int kReps = 7;

template <typename Fn>
double bestMs(Fn&& fn) {
    double best = 1e9;
    for (int i = 0; i < kReps; ++i) {
        const auto t0 = std::chrono::steady_clock::now();
        fn();
        const auto t1 = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        if (ms < best) best = ms;
    }
    return best;
}

} // namespace

int main() {
    std::printf("NakedUI SIMD 内核测速   缓冲 %d px，每档 %d 次取最好值\n", kPixels, kReps);
    std::printf("CPU 最高档: %s\n\n", simd::levelName(simd::cpuLevel()));

    std::vector<uint32_t> dst(static_cast<size_t>(kPixels)), src(static_cast<size_t>(kPixels));
    for (int i = 0; i < kPixels; ++i) {
        dst[static_cast<size_t>(i)] = 0xFF203040u;  // 不透明底
        src[static_cast<size_t>(i)] = 0x80C0D0E0u;  // 半透明源
    }

    const simd::Level kLevels[] = {simd::Level::Scalar, simd::Level::Sse2, simd::Level::Avx2,
                                   simd::Level::Avx512};
    // 渐变行：LUT 用 alpha 阶梯（合法预乘），几何用一条对角线性 —— 每像素一次除法 + 查表
    std::vector<uint32_t> lut(256);
    for (int i = 0; i < 256; ++i) {
        const uint32_t a = static_cast<uint32_t>(i);
        lut[static_cast<size_t>(i)] = (a << 24) | (((a * 200u) / 255u) << 16) | (((a * 77u) / 255u) << 8) |
                                      ((a * 251u) / 255u);
    }
    simd::GradRow lin;
    lin.cy = 0.5f;
    lin.ox = 1.5f;
    lin.oy = -0.75f;
    lin.dx = 3.7f;
    lin.dy = -2.3f;
    lin.len2 = lin.dx * lin.dx + lin.dy * lin.dy;
    simd::GradRow rad = lin;
    rad.radial = true;
    rad.len2 = 900.f;

    std::printf("%-11s %14s %14s %12s %12s %10s\n", "档位", "composite", "fill", "grad线性", "grad径向", "实测档");
    for (simd::Level lv : kLevels) {
        if (static_cast<int>(lv) > static_cast<int>(simd::cpuLevel())) {
            std::printf("%-11s %14s\n", simd::levelName(lv), "跳过（本机不支持）");
            continue;
        }
        simd::setLevelOverride(lv);
        const double c = bestMs([&] { simd::compositePremulRow(dst.data(), src.data(), kPixels, 128u); });
        const double f = bestMs([&] { simd::fillRowPremul(dst.data(), kPixels, 0x80C0D0E0u); });
        const double gl = bestMs([&] { simd::gradRow(dst.data(), 0, kPixels, lin, lut.data(), false); });
        const double gr = bestMs([&] { simd::gradRow(dst.data(), 0, kPixels, rad, lut.data(), true); });
        std::printf("%-11s %10.3f ms %10.3f ms %8.3f ms %8.3f ms %10s\n", simd::levelName(lv), c, f, gl, gr,
                    simd::levelName(simd::activeLevel()));
    }
    // 还原成自动档，不影响同进程里别的东西
    simd::setLevelOverride(simd::cpuLevel());
    return 0;
}

// NakedUI 内核：重采样核（内部头，不属于公共 API）
//
// 为什么要单独一个头：轴对齐的 resampleImage 与各向异性的 resampleImageQuadAniso
// 必须用**同一个**核，否则同一个 ImageQuality 在两条路径上画出来的东西不一样，
// "斜着看"和"正着看"的颜色会对不上。
#pragma once

#include "nakedui/graphics/image.h"

#include <cmath>

namespace nui {
namespace resample {

// 核函数值。t 的单位是"抽头到中心的距离 / 该方向上的足迹宽度"，
// 所以同一个核在缩小方向上自动变宽（低通），在放大方向上不加宽。
inline float kernelValue(ImageQuality q, float t) {
    // 各向异性档用 Lanczos3 作核：椭圆足迹的形状由调用方给（见 aniso.cpp），
    // 这里只回答"沿某一个方向抽多远、每抽多远算多少权重"。
    if (q == ImageQuality::Anisotropic) q = ImageQuality::Lanczos3;
    const float at = std::fabs(t);
    switch (q) {
    case ImageQuality::Box:
        return at <= 0.5f ? 1.f : 0.f;
    case ImageQuality::CatmullRom:
        // a = -0.5 的 Mitchell-Netravali 三次核：无过冲、边缘干净
        if (at < 1.f) return (1.5f * at - 2.5f) * at * at + 1.f;
        if (at < 2.f) return ((-0.5f * at + 2.5f) * at - 4.f) * at + 2.f;
        return 0.f;
    case ImageQuality::Lanczos3:
    case ImageQuality::Anisotropic: {  // 上面已归一，这一支只为消除 -Wswitch
        if (at < 1e-6f) return 1.f;
        if (at >= 3.f) return 0.f;
        constexpr float kPi = 3.14159265358979323846f;
        const float pa = kPi * at;
        return (std::sin(pa) / pa) * (std::sin(pa / 3.f) / (pa / 3.f));
    }
    default:
        return 0.f;
    }
}

// 核支撑（抽头半径，以"该方向足迹宽度"为单位）。Anisotropic 同 Lanczos3。
inline float kernelSupport(ImageQuality q) {
    switch (q) {
    case ImageQuality::Box: return 0.5f;
    case ImageQuality::CatmullRom: return 2.f;
    case ImageQuality::Lanczos3:
    case ImageQuality::Anisotropic: return 3.f;
    default: return 0.f;
    }
}

} // namespace resample
} // namespace nui
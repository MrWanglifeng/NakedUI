// NakedUI 内核 - 混合模式行合成的 SIMD 内核（C2）
//
// 覆盖范围：**整行都不透明底**（窗口表面 alpha=255）的合成，即 UI 里 99% 的情况。
// 半透明底（离屏图层、组透明内部）走 blend_mode.cpp 的通用标量式子 ——
// 那种情况要先反预乘，向量化收益小、边界条件多，不值当。
//
// 逐位一致：本文件用的表达式与 blend_mode.cpp::channelOpaque **一字不差**，
// 只有 div255 是向量版：`(x * 0x8081) >> 23`，在 0..65025 上与 floor(x/255) 逐值相等
// （同一招已由组透明内核 blend_simd.cpp 穷举验证过）。所有中间量上界都核过 ≤ 65025
// 才敢用它，超出范围的分支（Difference）不在本内核里。
#pragma once

#include "nakedui/graphics/blend.h"
#include "raster/simd.h"

#include <cstdint>

namespace nui {
namespace simd {

// 该档位是否有混合内核（Scalar / 不支持的模式返回 false，调用方走标量）。
bool blendModeRowSupported(Level lv, BlendMode m);

// 一行合成（dst/src 均为预乘 BGRA8，要求整行 dst alpha == 255）。
// n 必须是该档位 lane 数的整数倍；返回 false 表示这个档位/模式没有内核。
bool blendModeRowLevel(Level lv, BlendMode m, uint32_t* dst, const uint32_t* src, int n);

// 档位对应的 lane 数（4 / 8 / 16），Scalar 返回 0。
int blendModeRowLanes(Level lv);

} // namespace simd
} // namespace nui

// NakedUI 内核 - 混合模式合成数学（C2）
#pragma once

#include "nakedui/graphics/blend.h"

#include <cstdint>

namespace nui {

// 逐通道可分离混合函数 B(Cb, Cs)，定义在 8 位编码值上（与 Photoshop / PDF 的常规实现一致）。
// 单独暴露：单元测试直接按数学定义对照，不必先跑一遍光栅化。
uint32_t blendChannelSrgb(BlendMode mode, uint32_t cb, uint32_t cs);

// 预乘 BGRA8：dst ← 源 src 按 mode 合成。两个参数都是预乘。
// 公式见 .cpp 顶部（W3C "source-over + separable blend" 的整数形式）。
// mode == SourceOver 时等价于 blendPremultiplied(dst, src, 255)。
uint32_t blendPremulMode(BlendMode mode, uint32_t dst, uint32_t src);

// 整行合成（dst/src 都是预乘 BGRA8，src.a 逐像素有效）。SourceOver 走现成的 over 内核。
void blendRowMode(BlendMode mode, uint32_t* dst, const uint32_t* src, int n);

} // namespace nui

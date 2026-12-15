#pragma once

#include "raster/blend_mode.h"

#include <cstdint>

namespace nui {

// 合成一条带 8 位覆盖率的预乘 BGRA8 源行。mask 可以为空，表示全覆盖。
void compositeMaskedRow(uint32_t* dst, const uint32_t* src, const uint8_t* mask,
                        int count, BlendMode mode);

// Interpolate old destination and blend(backdrop, source) by shape coverage.
// The source carries opacity separately from the shape. All pixels are premultiplied.
void compositeKnockoutRow(uint32_t* dst, const uint32_t* backdrop,
                          const uint32_t* src, const uint8_t* mask,
                          int count, BlendMode mode);

} // namespace nui

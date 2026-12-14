// NakedUI 内核：高质量位图重采样（内部头，不属于公共 API）
#pragma once

#include "nakedui/graphics/image.h"
#include "nakedui/graphics/surface.h"
#include "rasterizer.h"

namespace nui {

// 轴对齐目标的高质量缩放：核加权、两遍可分离、预乘空间累加、按 clamp-to-edge 取样。
// 只处理 Box / CatmullRom / Lanczos3 三档（Nearest/Bilinear 仍走 blitImage）；
// 源与目标同尺寸时直接转交 blitImage，保证逐位一致。
void resampleImage(Surface& dst, const ImageData& img, const Rect& srcIn, const Rect& dstIn, float alpha,
                   const ClipMask* cm, ImageQuality quality, bool gamma);

} // namespace nui

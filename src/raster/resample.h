// NakedUI 内核：高质量位图重采样（内部头，不属于公共 API）
#pragma once

#include "nakedui/graphics/image.h"
#include "nakedui/graphics/surface.h"
#include "rasterizer.h"

namespace nui {

// 轴对齐目标的高质量缩放：核加权、两遍可分离、预乘空间累加、按 clamp-to-edge 取样。
// 只处理 Box / CatmullRom / Lanczos3 三档（Nearest/Bilinear 仍走 blitImage）；
// 源与目标同尺寸时直接转交 blitImage，保证逐位一致。
//
// useMip（I1）：比例 < 1/2 且源矩形就是整张图时，先沿 mip 链降级到"剩余比例 ∈ [0.5,1)"，
// 再让核只加宽到 2 倍以内。不加 mip 的话缩 1/16 的 Lanczos3 要 96×96 个抽头/像素，
// 加了之后恒定 ≤ 13×13（Lanczos3 支撑 3 × 加宽 2）。质量上的差别是"两级 2×2 面积平均 +
// 轻低通"对比"一级超宽低通"，实测均值差 < 1 个灰阶，但代价差两个数量级。
//
// parallel（I3）：按目标行分带、交给引擎线程池并行。**行与行之间无依赖、无累加**，
// 所以分带结果与单线程逐位相同。只该在"调用方自己不在并行上下文里"时打开
// （渲染器已经在 tile 级并行，那里必须传 false，否则嵌套并行会把线程池压满）。
void resampleImage(Surface& dst, const ImageData& img, const Rect& srcIn, const Rect& dstIn, float alpha,
                   const ClipMask* cm, ImageQuality quality, bool gamma, bool useMip = true,
                   bool parallel = false);

} // namespace nui

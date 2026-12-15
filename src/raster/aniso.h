// NakedUI 内核：各向异性位图重采样（内部头，不属于公共 API）
#pragma once

#include "nakedui/graphics/image.h"
#include "nakedui/graphics/surface.h"
#include "nakedui/graphics/transform.h"
#include "rasterizer.h"

namespace nui {

// 任意仿射变换下的高质量采样（I2）。
//
// 为什么不能复用 resampleImage：那条路假设"目标像素在源空间里是一块**轴对齐**的方块"，
// 于是可以用两遍一维卷积精确表达。一旦带旋转/斜切，一个设备像素在源空间里是一块
// **斜的平行四边形**，两遍轴向卷积描述不了它 —— 只能退回到 blitImageQuad 的
// 4 邻点双线性，也就是"点抽样"。斜着缩小的表格线、图纸就是这样糊成一片的。
//
// 这里的做法是标准各向异性过滤：把足迹的 Jacobian 做 SVD 得到两个主方向与长度
// (σ0 ≥ σ1)，沿着**主轴**取 N = ceil(σ0/σ1) 个样本（受 maxAniso 限制），
// 每个样本只沿**次轴**做一维核加权。σ0 ≈ σ1 时 N 自动落到 1，退化成"一个样点 × 一维核"，
// 与轴对齐路径等价 —— 各向同性不是特例处理，而是这套公式的自然结果。
//
// useMip：与 resampleImage 同口径（比例 < 1/2 且源矩形是整张图时先降级）。
// 各向异性的收益与 mip 正交：mip 压掉"各向同性的那一半"低通量，剩下的椭圆比才交给 N 个样本。
void resampleImageQuadAniso(Surface& dst, const ImageData& img, const Rect& srcIn, const Rect& localDst,
                            const Mat2x3& xform, float alpha, const ClipMask* cm, bool gamma,
                            int maxAniso = 8, bool useMip = true);

// 足迹分解结果（测试要单独验它，所以暴露出来）
struct AnisoFootprint {
    float sigma0 = 1.f;   // 主轴长度（源像素 / 设备像素）
    float sigma1 = 1.f;   // 次轴长度，0 <= sigma1 <= sigma0
    float axis0x = 1.f;   // 主轴单位向量（源空间）
    float axis0y = 0.f;
    float axis1x = 0.f;   // 次轴单位向量
    float axis1y = 1.f;
};

// 由"设备→源的 Jacobian"算出足迹。jac 按行存：[0]=du/dx [1]=du/dy [2]=dv/dx [3]=dv/dy。
// 用 2×2 的闭式 SVD（JᵀJ 的特征分解），不迭代、不调库。
AnisoFootprint decomposeFootprint(float j00, float j01, float j10, float j11);

} // namespace nui
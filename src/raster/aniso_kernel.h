// NakedUI 内核：各向异性采样的行内核接口（内部头）
//
// 为什么把"格点表"和"像素循环"拆开：
//   一个设备像素要采的源位置 = 中心点(cu,cv) + 偏移量 × 主轴 + 偏移量 × 次轴。
//   其中 **偏移量与权重只跟变换和核有关，跟像素位置无关**（仿射变换的雅可比恒定），
//   所以整幅图元只算一次，逐像素只做"加 + 查 + 双线性 + 加权累加"。
//   这也让内核变成一条干净的一维循环，SIMD 版本只需替换这段循环体。
#pragma once

#include <cstdint>

#include "nakedui/graphics/surface.h"
#include "rasterizer.h"   // ClipMask / blendPremultiplied / blendPremulLinear

namespace nui {
namespace aniso_detail {

// 一行采样的全部参数。像素无关的部分由调用方预计算好。
struct RowArgs {
    const uint32_t* base = nullptr;
    int stride = 0;

    // 设备 → 本地（xform 的逆）
    float invA = 1.f, invC = 0.f, invE = 0.f;
    float invB = 0.f, invD = 1.f, invF = 0.f;
    // 本地 → 源（src/local 比例）
    float kx = 1.f, ky = 1.f;
    float localX = 0.f, localY = 0.f;
    float srcXf = 0.f, srcYf = 0.f;

    // 格点表：su = cu + offU[i]，sv = cv + offV[i]，权重 w[i]
    const float* offU = nullptr;
    const float* offV = nullptr;
    const float* w = nullptr;
    int total = 0;

    int uMinI = 0, uMaxI = 0, vMinI = 0, vMaxI = 0;

    uint32_t a8 = 255;
    // **裁剪覆盖率按行预取**：ClipMask::at() 每像素都要重算 (y-oy)*stride，
    // 且 count 是运行期循环 —— 放进逐像素热路是纯浪费。
    // nullptr = 无裁剪（绝大多数情况）；否则指向"已按行算好"的覆盖率数组，索引就是 x。
    const uint8_t* cmRow = nullptr;
    bool gamma = false;

    // 视锥剔除：中心点离源矩形超过 sig0+1 就整像素跳过
    float sig0 = 0.f;
    float uMin = 0.f, uMax = 0.f, vMin = 0.f, vMax = 0.f;
};

// 标量参考实现。**所有 SIMD 档都必须与它逐位一致**（它是"正确"的定义）。
void rowScalar(uint32_t* dst, int y, int x0, int x1, const RowArgs& a);

#if defined(__x86_64__) || defined(__i386__) || defined(_M_X64) || defined(_M_IX86)
// SSE2 内核：一个格点的 4 个通道（预乘 BGRA）打包成一个 __m128 并行乘加。
// AVX2 / AVX-512 档也调它 —— 详见 aniso_simd.cpp 里的说明（这个算法没有超过 4 的并行度）。
void rowSse2(uint32_t* dst, int y, int x0, int x1, const RowArgs& a);
#endif

} // namespace aniso_detail
} // namespace nui
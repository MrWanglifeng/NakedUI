// NakedUI - SIMD 分发（编译期一份源码 + 运行期三级回退）
//
// 设计约束（见 docs/CANVAS-GAP.md §10 总纲②）：
//   * 不做全工程 -march=native：内核按 TU 用 target 属性单独编译，只有被调用的那几个函数
//     会生成宽指令，其余代码仍是基线指令集。
//   * AVX-512 的启用必须**同时**满足 CPUID 与 XCR0 的 bit5/6/7，否则 zmm 上跑就是非法指令。
//   * 每一档都必须与标量参考**逐位一致**。近似只允许挂在 EngineConfig::fastApprox 后面。
//
// 运行期可用环境变量 NAKEDUI_SIMD=scalar|sse2|avx2|avx512 强制降档（压测/复现用）。
#pragma once

#include <cstdint>

#include "isa_caps.h"

// NUI_X86_SIMD 是历史名字，语义已升级为「x86 且编译器支持按函数打 target 属性」：
// 它同时是"要不要编宽指令实现"和"dispatch 里能不能调那些实现"的开关。
// 判断条件全部收在 isa_caps.h，别在这里重写架构判断。
#if defined(NUI_HAS_X86_SIMD)
#define NUI_X86_SIMD 1
#endif

namespace nui {
namespace simd {

enum class Level : int {
    Scalar = 0,  // 纯标量参考实现，任何平台都能跑，也是"逐位一致"的定义
    Sse2 = 1,    // x86-64 保底
    Avx2 = 2,    // 主力档
    Avx512 = 3,  // 顶档（AVX-512BW）
};

// 本机 CPU + OS 实际支持的档位（已考虑 XCR0）
Level cpuLevel();
// 当前生效档位（cpuLevel() 与 NAKEDUI_SIMD / setLevelOverride 的交集）
Level level();
void setLevelOverride(Level lv);
// 真正在跑的档位：level() 再经过开机自检降档之后的结果。
// 与 level() 分开暴露，是为了让测试能发现"请求了某档但自检失败悄悄退回标量"这种情况 ——
// 否则逐位比对全过，实际一行 SIMD 都没跑到（踩过一次）。
Level activeLevel();
const char* levelName(Level lv);

// 一行"组透明合成"：dst = over(dst, scalePremul(src, a))，全部预乘像素。
// 与 renderer.cpp 里 scalePremul + overPremultiplied 的标量实现逐位一致（gamma=false 分支）。
void compositePremulRow(uint32_t* dst, const uint32_t* src, int n, uint32_t a);

// 双线性缩放一行（无遮罩 / gamma off / 整体 alpha 满档）。
// 逐位等价于 rasterizer.cpp::blitImage 里的"中心采样 + 4 点插值 + over"标量循环：
//   sx16(k) = sx16Base + k * stepX；ix = sx16>>16；fx = (sx16>>8)&0xFF；
//   ix<srcX0 时夹到 srcX0 且 fx=0；ix>xMaxSrc 时夹到 xMaxSrc；ix1 = min(ix+1, xMaxSrc)。
// 调用方负责保证整行的 sx16 不溢出 int32。
void bilinearRowPremul(uint32_t* dst, const uint32_t* row0, const uint32_t* row1, int32_t sx16Base, int32_t stepX,
                       int srcX0, int xMaxSrc, uint32_t fy, int n);

// 一行"常量预乘色覆盖"：dst = overPremultiplied(dst, srgb)。
// 半透明纯色填充（高亮底、蒙层、禁用态、圆角卡片）全靠它，逐位等价于
// surface.h::overPremultiplied，含 sa==0 / sa==255 两个边界。
void fillRowPremul(uint32_t* dst, int n, uint32_t srgb);

// 渐变行的参数。t 的算法逐位复刻 rasterizer.cpp::gradientT：
//   线性：t = ((x - ox) * dx + (cy - oy) * dy) / len2
//   径向：t = sqrt((x - ox)^2 + (cy - oy)^2) / len2      （len2 这一格传 radius，调用方已处理 <=0）
// 角度渐变（atan2 + fmod）不复刻，调用方自己走标量。
struct GradRow {
    bool radial = false;
    float cy = 0.f;    // 行中心 y + 0.5
    float ox = 0.f;    // 线性：from.x；径向：center.x
    float oy = 0.f;    // 线性：from.y；径向：center.y
    float dx = 0.f;    // 线性：to.x - from.x
    float dy = 0.f;    // 线性：to.y - from.y
    float len2 = 1.f;  // 线性：dx*dx + dy*dy；径向：radius
};

// 渐变一行：x ∈ [x0, x0+n)，逐像素算 t → lutIndex → 查 256 项 LUT。
// over=false：dst = lut[i]（LUT 全不透明且无遮罩时的直写路径）
// over=true ：dst = overPremultiplied(dst, lut[i])（半透明色标 / 覆盖率为 255 的段）
// 与 gradRowScalar 逐位一致（含 lutIndex 的 [0,255] 夹取）。
// 只有 AVX2 / AVX-512 两档有内核：SSE2 没有 gather，实测比标量还慢，落在标量。
void gradRow(uint32_t* dst, int x0, int n, const GradRow& p, const uint32_t* lut, bool over);

// 在覆盖率行 m[0..n) 里从 pos 起找下一个"整段 255"的区间 [s, e)，找不到返回 false。
// 遮罩行里 255 是绝大多数（圆角遮罩内部全 255），把行切成"整段走 SIMD + 零散逐像素"。
bool mask255Run(const uint8_t* m, int n, int& pos, int& s, int& e);

// 一行"覆盖率遮罩 × 常量预乘色"的合成：dst[i] = blendPremultiplied(dst[i], srgb, cov[i])。
// 逐位等价于 rasterizer.cpp::blitCoverage 的标量循环（gamma=false 分支）。
// 阴影软边、字形贴图、圆角遮罩填充都落在这一条上 —— 它是"每像素 7 次 /255"的热点。
// 只有 AVX2 / AVX-512 有内核；SSE2 没有 pmulld（32 位 lane 乘不出来），留在标量。
void blendMaskRow(uint32_t* dst, const uint8_t* cov, int n, uint32_t srgb);

// 一行"覆盖率 × 裁剪遮罩（1~4 层）× 常量预乘色"的合成。
//
// 为什么单独开一条：带 ClipMask 的覆盖率合成以前整段是标量，而它是圆角卡片、
// 图层裁剪、带裁剪的字形贴图/阴影软边的公共路径 —— 实测比无遮罩慢 8.5x（1 层）
// 到 10.7x（2 层），是 M6 里收益最大的一块。
//
// 逐位等价于 rasterizer.cpp::blitCoverage 的
//   a = cov[i]; for each layer: a = a * m[i] / 255u;   （**逐层截断**，不可合并成一次乘法）
//   dst[i] = blendPremultiplied(dst[i], srgb, a);
// 每层的 /255 用恒等式 (p + 1 + (p>>8)) >> 8（p = a*m ≤ 65025 时精确等于整除）。
//
// masks 是各层"已在行首对齐"的指针（调用方用 ClipMask::rowBase(y, layer) 再加 x），
// 允许其中某项为 nullptr（视为该层满档 255）。maskCount ∈ [1, 4]。
void blendMaskRowLayered(uint32_t* dst, const uint8_t* cov, const uint8_t* const* masks, int maskCount, int n,
                         uint32_t srgb);

// 一行"预乘源 over 目标"：dst[i] = blendPremultiplied(dst[i], src[i], cov[i])。
//
// 源色逐像素不同（图层像素、图像像素），所以不能复用常量色的内核。
// mask == nullptr 表示覆盖率恒为 255（等价于 overPremultiplied）。
//
// 这是图层缓存每帧的必经路径：blitPremul / blitPremulMasked 以前是纯标量，
// 640x480 的图层实测 0.99 / 2.45 ns/px，一张界面五到十层就是 1~3 ms。
//
// 逐位等价于 surface.h::blendPremultiplied 的**两条分支**（sa==255 与 sa!=255）：
// 两者在数学上差一次截断，不能合并成一条式子，SIMD 里按 lane 选出对应结果。
void blendSrcRow(uint32_t* dst, const uint32_t* src, const uint8_t* mask, int n);

} // namespace simd
} // namespace nui

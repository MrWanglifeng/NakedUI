// NakedUI 内核 - 混合模式行合成的 SIMD 内核（C2）
//
// 覆盖范围：**整行都不透明底**（窗口表面 alpha=255）的合成，即 UI 里 99% 的情况。
// 半透明底（离屏图层、组透明内部）走 blend_mode.cpp 的通用标量式子 ——
// 那种情况要先反预乘，向量化收益小、边界条件多，不值当。
//
// 三档 ISA 的实现放在 blend_mode_simd_body.inc 里，每档整段用
// #pragma GCC target 编一次：向量类型不跨"不同 ISA 的函数边界"，
// 既不会触发 -Wpsabi 的 ABI 隐患，也不污染全局编译选项。
#include "raster/blend_mode_simd.h"

#include "raster/blend_mode.h"

#include <cstring>

#include "raster/isa_caps.h"

namespace nui {
namespace simd {

// 下面这段靠 #pragma GCC target 分段编宽指令，MSVC 没有对应手段（x64 连 __asm__ 都没有），
// 所以门禁和别的 SIMD TU 一样看 NUI_HAS_X86_SIMD（架构 + 按函数打 target 的能力），
// 不再只看"是不是 x86"。
#if defined(NUI_HAS_X86_SIMD)

#define NUI_BLEND_CAT2(a, b) a##b
#define NUI_BLEND_CAT(a, b) NUI_BLEND_CAT2(a, b)

#pragma GCC push_options
#pragma GCC target("sse2")
namespace impl_sse2 {
#define NUI_BLEND_LANES 4
#define NUI_BLEND_SUFFIX Sse2
#include "raster/blend_mode_simd_body.inc"
#undef NUI_BLEND_LANES
#undef NUI_BLEND_SUFFIX
}  // namespace impl_sse2
#pragma GCC pop_options

#pragma GCC push_options
#pragma GCC target("avx2")
namespace impl_avx2 {
#define NUI_BLEND_LANES 8
#define NUI_BLEND_SUFFIX Avx2
#include "raster/blend_mode_simd_body.inc"
#undef NUI_BLEND_LANES
#undef NUI_BLEND_SUFFIX
}  // namespace impl_avx2
#pragma GCC pop_options

#pragma GCC push_options
#pragma GCC target("avx512f")
namespace impl_avx512 {
#define NUI_BLEND_LANES 16
#define NUI_BLEND_SUFFIX Avx512
#include "raster/blend_mode_simd_body.inc"
#undef NUI_BLEND_LANES
#undef NUI_BLEND_SUFFIX
}  // namespace impl_avx512
#pragma GCC pop_options

int blendModeRowLanes(Level lv) {
    switch (lv) {
        case Level::Sse2: return 4;
        case Level::Avx2: return 8;
        case Level::Avx512: return 16;
        case Level::Scalar: break;
    }
    return 0;
}

bool blendModeRowSupported(Level lv, BlendMode m) {
    if (blendModeRowLanes(lv) == 0) return false;
    switch (m) {
        case BlendMode::Multiply:
        case BlendMode::Screen:
        case BlendMode::Add:
        case BlendMode::Darken:
        case BlendMode::Lighten:
        case BlendMode::Overlay:
        case BlendMode::HardLight: return true;
        case BlendMode::SourceOver:
        case BlendMode::Difference: break;
        default: return false; // New PDF modes use the reference kernel.
    }
    return false;
}

bool blendModeRowLevel(Level lv, BlendMode m, uint32_t* dst, const uint32_t* src, int n) {
    if (!blendModeRowSupported(lv, m)) return false;
    const int lanes = blendModeRowLanes(lv);
    if (n < lanes || (n % lanes) != 0) return false;
    switch (lv) {
        case Level::Sse2: impl_sse2::blendModeRowSse2(m, dst, src, n); return true;
        case Level::Avx2: impl_avx2::blendModeRowAvx2(m, dst, src, n); return true;
        case Level::Avx512: impl_avx512::blendModeRowAvx512(m, dst, src, n); return true;
        case Level::Scalar: break;
    }
    return false;
}

#else  // 非 x86，或编译器没有按函数打 target 的能力：只有标量

int blendModeRowLanes(Level) { return 0; }
bool blendModeRowSupported(Level, BlendMode) { return false; }
bool blendModeRowLevel(Level, BlendMode, uint32_t*, const uint32_t*, int) { return false; }

#endif

} // namespace simd
} // namespace nui

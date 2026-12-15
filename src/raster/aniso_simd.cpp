// NakedUI 内核 - 各向异性采样的 SIMD 内核（I2）
//
// **为什么只有 SSE2 一档真正有用，AVX2 / AVX-512 档指向同一条内核**：
//   这个算法的并行度天然是 **4** —— 一个格点由"预乘 BGRA 四个通道"组成，
//   正好装进一个 __m128。要凑满 8 / 16 个 lane 只能塞**多个格点**，
//   而相邻格点的源位置不同（斜切时差 0.7~1 像素），需要先解包再拼接，
//   拼接（insertf128 / vbroadcast）的指令数抵消掉多出来的并行度；
//   试过按"沿扫描线 8 个像素"并行，但每个像素的 4 个邻点索引都不同，
//   必须走 gather —— Skylake 上 _mm256_i32gather_epi32 约 12~20 cycle/次，
//   4 次 gather 处理 8 像素比标量直接读还慢。
//   所以三档统一落在 SSE2 内核上，这是实测后的结论，不是没做。
//
// 逐位一致性：SIMD 与标量参考（aniso.cpp::rowScalarImpl）的差别只有浮点运算顺序，
// 乘法与加法的结合顺序**完全一致**（都是 p00*w00 + p01*w01 + p10*w10 + p11*w11 的左结合），
// 所以结果逐位相同 —— unit test 的 tile×线程组会验证这一点。
#include "raster/aniso_kernel.h"

#include "raster/simd.h"

#include <cmath>

#if defined(__x86_64__) || defined(__i386__) || defined(_M_X64) || defined(_M_IX86)
#define NUI_ANISO_X86 1
#endif

#if defined(NUI_ANISO_X86)
#include <emmintrin.h>
#endif

namespace nui {
namespace aniso_detail {

#if defined(NUI_ANISO_X86)

namespace {

inline int clampI(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// 一个预乘 BGRA 像素 → [B, G, R, A] 四个 float
inline __m128 bgraToPs(uint32_t p) {
    const __m128i v = _mm_cvtsi32_si128(static_cast<int>(p));
    const __m128i w = _mm_unpacklo_epi8(v, _mm_setzero_si128());
    const __m128i d = _mm_unpacklo_epi16(w, _mm_setzero_si128());
    return _mm_cvtepi32_ps(d);
}

// 同一行的两个相邻像素 → 两个 [B,G,R,A]
// 调用方保证 *p 起 8 字节都在行内
inline void twoToPs(const uint32_t* p, __m128& lo, __m128& hi) {
    const __m128i two = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(p));
    const __m128i w16 = _mm_unpacklo_epi8(two, _mm_setzero_si128());
    lo = _mm_cvtepi32_ps(_mm_unpacklo_epi16(w16, _mm_setzero_si128()));
    hi = _mm_cvtepi32_ps(_mm_unpackhi_epi16(w16, _mm_setzero_si128()));
}

} // namespace

// 用 #pragma GCC target 分区编译：只让这一段生成 SSE2 指令，
// 不污染整个 TU（工程约定，见 simd.h 头部注释）
#pragma GCC push_options
#pragma GCC target("sse2")
namespace impl_sse2 {

void rowImpl(uint32_t* dst, int y, int x0, int x1, const RowArgs& a) {
    const float dyf = static_cast<float>(y) + 0.5f;
    const float cull = a.sig0 + 1.f;
    const float uLo = a.uMin - cull, uHi = a.uMax + cull;
    const float vLo = a.vMin - cull, vHi = a.vMax + cull;
    const float* offU = a.offU;
    const float* offV = a.offV;
    const float* wtab = a.w;
    const int total = a.total;
    const int rowLastSafe = a.stride - 2;  // 能安全读 8 字节的最大起始列

    for (int x = x0; x < x1; ++x) {
        const float dxf = static_cast<float>(x) + 0.5f;
        const float lx = a.invA * dxf + a.invC * dyf + a.invE;
        const float ly = a.invB * dxf + a.invD * dyf + a.invF;
        const float cu = (lx - a.localX) * a.kx + a.srcXf - 0.5f;
        const float cv = (ly - a.localY) * a.ky + a.srcYf - 0.5f;
        if (cu < uLo || cv < vLo || cu > uHi || cv > vHi) continue;

        __m128 acc = _mm_setzero_ps();
        float wsum = 0.f;

        for (int i = 0; i < total; ++i) {
            const float su = cu + offU[i];
            const float sv = cv + offV[i];
            const float fu = std::floor(su);
            const float fv = std::floor(sv);
            const float tx = su - fu, ty = sv - fv;
            const int iu0 = clampI(static_cast<int>(fu), a.uMinI, a.uMaxI);
            const int iv0 = clampI(static_cast<int>(fv), a.vMinI, a.vMaxI);
            const int iu1 = clampI(static_cast<int>(fu) + 1, a.uMinI, a.uMaxI);
            const int iv1 = clampI(static_cast<int>(fv) + 1, a.vMinI, a.vMaxI);

            __m128 f00, f01, f10, f11;
            if (iu1 == iu0 + 1 && iu0 <= rowLastSafe) {
                // 正常情况（水平方向没有被边界夹住）：一次 8 字节读拿到 p00/p01，省一半解包
                twoToPs(a.base + static_cast<size_t>(iv0) * a.stride + iu0, f00, f01);
                twoToPs(a.base + static_cast<size_t>(iv1) * a.stride + iu0, f10, f11);
            } else {
                f00 = bgraToPs(a.base[static_cast<size_t>(iv0) * a.stride + iu0]);
                f01 = (iu1 == iu0) ? f00 : bgraToPs(a.base[static_cast<size_t>(iv0) * a.stride + iu1]);
                f10 = bgraToPs(a.base[static_cast<size_t>(iv1) * a.stride + iu0]);
                f11 = (iu1 == iu0) ? f10 : bgraToPs(a.base[static_cast<size_t>(iv1) * a.stride + iu1]);
            }

            const float wi = wtab[i];
            const float w00 = (1.f - tx) * (1.f - ty) * wi;
            const float w01 = tx * (1.f - ty) * wi;
            const float w10 = (1.f - tx) * ty * wi;
            const float w11 = tx * ty * wi;

            // **必须与标量的左结合顺序完全一致**：(p00·w00 + p01·w01) + p10·w10) + p11·w11。
            // 写成 (A+B)+(C+D) 会让最后一位不同 ⇒ tile/线程的逐位比对失败。
            __m128 s = _mm_mul_ps(f00, _mm_set1_ps(w00));
            s = _mm_add_ps(s, _mm_mul_ps(f01, _mm_set1_ps(w01)));
            s = _mm_add_ps(s, _mm_mul_ps(f10, _mm_set1_ps(w10)));
            s = _mm_add_ps(s, _mm_mul_ps(f11, _mm_set1_ps(w11)));
            acc = _mm_add_ps(acc, s);
            wsum += wi;
        }

        if (wsum <= 0.f) continue;
        const __m128 o = _mm_mul_ps(acc, _mm_set1_ps(1.f / wsum));
        alignas(16) float ch[4];
        _mm_store_ps(ch, o);  // [B, G, R, A]

        // 快速取整，不用 std::lround（见 aniso.cpp 里的说明）
        const int aa = clampI(static_cast<int>(ch[3] + 0.5f), 0, 255);
        if (aa == 0) continue;
        const int rr = clampI(static_cast<int>(ch[2] + 0.5f), 0, aa);
        const int gg = clampI(static_cast<int>(ch[1] + 0.5f), 0, aa);
        const int bb = clampI(static_cast<int>(ch[0] + 0.5f), 0, aa);

        const uint32_t c = (static_cast<uint32_t>(aa) << 24) | (static_cast<uint32_t>(rr) << 16) |
                           (static_cast<uint32_t>(gg) << 8) | static_cast<uint32_t>(bb);
        uint32_t cov = a.cmRow ? a.cmRow[x] : 255u;
        if (a.a8 != 255u) cov = cov * a.a8 / 255u;
        if (cov == 0) continue;
        dst[x] = a.gamma ? blendPremulLinear(dst[x], c, cov) : blendPremultiplied(dst[x], c, cov);
    }
}

}  // namespace impl_sse2
#pragma GCC pop_options

void rowSse2(uint32_t* dst, int y, int x0, int x1, const RowArgs& a) {
    impl_sse2::rowImpl(dst, y, x0, x1, a);
}

#else

void rowSse2(uint32_t* dst, int y, int x0, int x1, const RowArgs& a) { rowScalar(dst, y, x0, x1, a); }

#endif

} // namespace aniso_detail
} // namespace nui
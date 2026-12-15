// NakedUI - 模糊内核的 u16 平面快路（标量参考 + SSE2 + AVX2 + AVX-512BW）
//
// 为什么要平面 + 16 位：三次盒式就是"加加减减再除"，8 位 BGRA 交错布局逼着每像素
// 拆 4 通道、算 4 次除法、再拼回去（实测 12.3 ns/px，4K 要 104 ms，磨砂玻璃直接不可用）。
// 换成"每通道一条 u16 平面"之后，滑窗和全是 16 位 lane，一条指令处理 8/16/32 个像素。
//
// 除法怎么放进 16 位 lane：q = floor((sum + n/2) / n)，n = 2r+1 ≤ 129。
// 用 m = floor(2^s/n)+1（s = 16+e）做"乘 + 右移"，条件 sum < 2^s/ρ（ρ = m*n - 2^s ∈ [1,n-1]）
// 时逐位等于整数除法；sum 上界 255n + n/2。e 从 0 往上找第一个同时满足
// "m ≤ 65535" 与 "2^s/ρ > sum 上界" 的即可（n=3 -> e=0，n=129 -> e=7）。
// (sum*m)>>s 用 mulhi_epu16 取高 16 位再右移 e 位实现：低 16 位不参与 (>>16+e)，等价于一次
// 32×32 高位乘法，逐位精确。
//
// 逐位一致：三条 SIMD 档必须与这里的标量参考（以及 blur.cpp 的 32 位滑窗路径）逐位相同，
// 判据是 blur_test 里那份"朴素三重循环"。
#include "blur_simd.h"

#include "simd.h"

// immintrin.h 必须在任何 namespace 之外包含（理由见 blend_simd.cpp 顶部注释）
#if defined(NUI_X86_SIMD)
#define NUI_USE_X86_SIMD 1
#include <immintrin.h>
#endif

namespace nui {
namespace simd {

namespace {

// 半径上限：n = 2r+1 ≤ 129。再大时魔数塞不进 16 位 lane（n≈255 时 floor(2^24/n) 已 > 65535），
// 一律退回 blur.cpp 的 32 位滑窗路径（那条路对任意半径都正确，只是没有 SIMD）。
constexpr int kMaxFastRadius = 64;

struct Magic {
    uint16_t m = 0;
    int e = 0;
    bool ok = false;
};

// 见文件头：找第一个满足"魔数进 u16 + 精确覆盖 sum 上界"的 e
Magic magicFor(int n) {
    const uint32_t sumMax = 255u * static_cast<uint32_t>(n) + static_cast<uint32_t>(n / 2);
    for (int e = 0; e <= 16; ++e) {
        const uint32_t s = 16u + static_cast<uint32_t>(e);
        const uint32_t m = ((1u << s) / static_cast<uint32_t>(n)) + 1u;
        if (m > 0xFFFFu) continue;
        const uint32_t rho = m * static_cast<uint32_t>(n) - (1u << s);
        if (rho == 0) continue;
        if (((1u << s) / rho) > sumMax) return Magic{static_cast<uint16_t>(m), e, true};
    }
    return Magic{};
}

inline uint16_t divBy(uint32_t sum, const Magic& mg) { return static_cast<uint16_t>((sum * mg.m) >> (16 + mg.e)); }

// ---------------------------------------------------------------- 标量参考

void rowScalar(uint16_t* dst, const uint16_t* src, int w, int r, uint16_t* pad) {
    const int n = 2 * r + 1;
    const Magic mg = magicFor(n);
    const int half = n / 2;
    // pad[j] = src[clamp(j - r)]，长度至少 w + 2r + 1
    for (int j = 0; j < w; ++j) pad[j + r] = src[j];
    for (int j = 0; j < r; ++j) pad[j] = src[0];
    for (int j = 0; j < r + 1; ++j) pad[w + r + j] = src[w - 1];

    int s = 0;
    for (int j = 0; j < n; ++j) s += pad[j];
    for (int x = 0; x < w; ++x) {
        dst[x] = divBy(static_cast<uint32_t>(s + half), mg);
        s -= pad[x];
        s += pad[x + n];
    }
}

void colScalar(uint16_t* dst, const uint16_t* src, int w, int h, int r, uint16_t* sums, int imgLo, int imgHi) {
    const int n = 2 * r + 1;
    const Magic mg = magicFor(n);
    const int half = n / 2;
    const auto clampRow = [imgLo, imgHi](int y) { return y < imgLo ? imgLo : (y > imgHi ? imgHi : y); };
    for (int x = 0; x < w; ++x) sums[x] = 0;
    for (int k = -r; k <= r; ++k) {
        const uint16_t* s = src + static_cast<size_t>(clampRow(k)) * w;
        for (int x = 0; x < w; ++x) sums[x] = static_cast<uint16_t>(sums[x] + s[x]);
    }
    for (int y = 0; y < h; ++y) {
        uint16_t* d = dst + static_cast<size_t>(y) * w;
        const uint16_t* a = src + static_cast<size_t>(clampRow(y + r + 1)) * w;
        const uint16_t* b = src + static_cast<size_t>(clampRow(y - r)) * w;
        for (int x = 0; x < w; ++x) {
            d[x] = divBy(static_cast<uint32_t>(sums[x] + half), mg);
            sums[x] = static_cast<uint16_t>(sums[x] + a[x] - b[x]);
        }
    }
}

#if defined(NUI_USE_X86_SIMD)

// 类型安全的非对齐读写 + 变长右移：intrinsic 的指针形参在 GCC 里是 __m128i_u 之类，
// 直接传 uint16_t* 编不过；变长右移则必须走 _mm_srl_epi16 那一族（立即数版只收编译期常量）。
__attribute__((target("sse2"))) inline __m128i nuiLoad128(const uint16_t* p) {
    return _mm_loadu_si128(reinterpret_cast<const __m128i_u*>(p));
}
__attribute__((target("sse2"))) inline void nuiStore128(uint16_t* p, __m128i v) {
    _mm_storeu_si128(reinterpret_cast<__m128i_u*>(p), v);
}
__attribute__((target("sse2"))) inline __m128i nuiSrl128(__m128i v, int e) {
    return _mm_srl_epi16(v, _mm_cvtsi32_si128(e));
}
__attribute__((target("avx2"))) inline __m256i nuiLoad256(const uint16_t* p) {
    return _mm256_loadu_si256(reinterpret_cast<const __m256i_u*>(p));
}
__attribute__((target("avx2"))) inline void nuiStore256(uint16_t* p, __m256i v) {
    _mm256_storeu_si256(reinterpret_cast<__m256i_u*>(p), v);
}
__attribute__((target("avx2"))) inline __m256i nuiSrl256(__m256i v, int e) {
    return _mm256_srl_epi16(v, _mm_cvtsi32_si128(e));
}
__attribute__((target("avx512bw"))) inline __m512i nuiLoad512(const uint16_t* p) {
    return _mm512_loadu_si512(reinterpret_cast<const void*>(p));
}
__attribute__((target("avx512bw"))) inline void nuiStore512(uint16_t* p, __m512i v) {
    _mm512_storeu_si512(reinterpret_cast<void*>(p), v);
}
__attribute__((target("avx512bw"))) inline __m512i nuiSrl512(__m512i v, int e) {
    return _mm512_srl_epi16(v, _mm_cvtsi32_si128(e));
}

// 8 个 u16 lane 的包含式前缀和（块内）。横向盒式靠"前缀和之差"拿到窗口和：
// S[x] = P[x+n] - P[x]（P 在 u16 里回绕也不影响，因为窗口和 ≤ 65025）。
// 跨块只需求一个标量 carry；这样横向也能全向量化，且不用碰 128 位 lane 之间的搬运。
__attribute__((target("sse2"))) inline __m128i nuiScan8(__m128i v) {
    v = _mm_add_epi16(v, _mm_slli_si128(v, 2));
    v = _mm_add_epi16(v, _mm_slli_si128(v, 4));
    v = _mm_add_epi16(v, _mm_slli_si128(v, 8));
    return v;
}

#define NUI_BLUR_ROW(NAME, ATTR, T, L, LOADU, STOREU, ADD16, SUB16, MULHI, SRLV, SET1)                             \
    ATTR void NAME(uint16_t* dst, const uint16_t* src, int w, int r, uint16_t* scratch) {                          \
        const int n = 2 * r + 1;                                                                                   \
        const Magic mg = magicFor(n);                                                                              \
        const uint16_t half = static_cast<uint16_t>(n / 2);                                                        \
        const T vHalf = SET1(static_cast<short>(half));                                                            \
        const T vMag = SET1(static_cast<short>(mg.m));                                                             \
        uint16_t* pad = scratch;                                                                                   \
        uint16_t* pref = scratch + static_cast<size_t>(w) + 2u * static_cast<size_t>(r) + 64u;                     \
        for (int j = 0; j < w; ++j) pad[j + r] = src[j];                                                           \
        for (int j = 0; j < r; ++j) pad[j] = src[0];                                                               \
        for (int j = 0; j < r + 16; ++j) pad[w + r + j] = src[w - 1];                                              \
        const int len = w + 2 * r;                                                                                 \
        pref[0] = 0;                                                                                               \
        uint16_t carry = 0;                                                                                        \
        int i = 0;                                                                                                 \
        for (; i + 8 <= len; i += 8) {                                                                             \
            __m128i v = nuiScan8(nuiLoad128(pad + i));                                                             \
            v = _mm_add_epi16(v, _mm_set1_epi16(static_cast<short>(carry)));                                       \
            nuiStore128(pref + i + 1, v);                                                                          \
            carry = static_cast<uint16_t>(_mm_extract_epi16(v, 7));                                                \
        }                                                                                                          \
        for (; i < len; ++i) {                                                                                     \
            carry = static_cast<uint16_t>(carry + pad[i]);                                                         \
            pref[i + 1] = carry;                                                                                   \
        }                                                                                                          \
        int x = 0;                                                                                                 \
        for (; x + L <= w; x += L) {                                                                               \
            const T s = SUB16(LOADU(pref + x + n), LOADU(pref + x));                                               \
            STOREU(dst + x, SRLV(MULHI(ADD16(s, vHalf), vMag), mg.e));                                             \
        }                                                                                                          \
        for (; x < w; ++x) {                                                                                       \
            const uint16_t s = static_cast<uint16_t>(pref[x + n] - pref[x]);                                       \
            dst[x] = divBy(static_cast<uint32_t>(s) + half, mg);                                                   \
        }                                                                                                          \
    }

#define NUI_BLUR_COL(NAME, ATTR, T, L, LOADU, STOREU, ADD16, SUB16, MULHI, SRLV, SET1)                             \
    ATTR void NAME(uint16_t* dst, const uint16_t* src, int w, int h, int r, uint16_t* sums, int imgLo, int imgHi) { \
        const int n = 2 * r + 1;                                                                                   \
        const Magic mg = magicFor(n);                                                                              \
        const uint16_t half = static_cast<uint16_t>(n / 2);                                                        \
        const T vHalf = SET1(static_cast<short>(half));                                                            \
        const T vMag = SET1(static_cast<short>(mg.m));                                                             \
        for (int x = 0; x < w; ++x) sums[x] = 0;                                                                   \
        const auto clampRow = [imgLo, imgHi](int v) { return v < imgLo ? imgLo : (v > imgHi ? imgHi : v); };        \
        for (int k = -r; k <= r; ++k) {                                                                            \
            const uint16_t* s = src + static_cast<size_t>(clampRow(k)) * w;                                        \
            for (int x = 0; x < w; ++x) sums[x] = static_cast<uint16_t>(sums[x] + s[x]);                            \
        }                                                                                                          \
        for (int y = 0; y < h; ++y) {                                                                              \
            uint16_t* d = dst + static_cast<size_t>(y) * w;                                                        \
            const uint16_t* a = src + static_cast<size_t>(clampRow(y + r + 1)) * w;                                 \
            const uint16_t* b = src + static_cast<size_t>(clampRow(y - r)) * w;                                     \
            int x = 0;                                                                                             \
            for (; x + L <= w; x += L) {                                                                           \
                T v = LOADU(sums + x);                                                                              \
                const T q = SRLV(MULHI(ADD16(v, vHalf), vMag), mg.e);                                              \
                STOREU(d + x, q);                                                                                   \
                v = ADD16(v, LOADU(a + x));                                                                         \
                v = SUB16(v, LOADU(b + x));                                                                         \
                STOREU(sums + x, v);                                                                                \
            }                                                                                                      \
            for (; x < w; ++x) {                                                                                    \
                d[x] = divBy(static_cast<uint32_t>(sums[x] + half), mg);                                           \
                sums[x] = static_cast<uint16_t>(sums[x] + a[x] - b[x]);                                             \
            }                                                                                                      \
        }                                                                                                          \
    }

#define NUI_DEF_SSE2(NAME)                                                                                         \
    NUI_BLUR_ROW(NAME##Row_sse2, __attribute__((target("sse2"))), __m128i, 8, nuiLoad128, nuiStore128,             \
                 _mm_add_epi16, _mm_sub_epi16, _mm_mulhi_epu16, nuiSrl128, _mm_set1_epi16)                          \
    NUI_BLUR_COL(NAME##Col_sse2, __attribute__((target("sse2"))), __m128i, 8, nuiLoad128, nuiStore128,             \
                 _mm_add_epi16, _mm_sub_epi16, _mm_mulhi_epu16, nuiSrl128, _mm_set1_epi16)

#define NUI_DEF_AVX2(NAME)                                                                                         \
    NUI_BLUR_ROW(NAME##Row_avx2, __attribute__((target("avx2"))), __m256i, 16, nuiLoad256, nuiStore256,            \
                 _mm256_add_epi16, _mm256_sub_epi16, _mm256_mulhi_epu16, nuiSrl256, _mm256_set1_epi16)             \
    NUI_BLUR_COL(NAME##Col_avx2, __attribute__((target("avx2"))), __m256i, 16, nuiLoad256, nuiStore256,            \
                 _mm256_add_epi16, _mm256_sub_epi16, _mm256_mulhi_epu16, nuiSrl256, _mm256_set1_epi16)

#define NUI_DEF_AVX512(NAME)                                                                                       \
    NUI_BLUR_ROW(NAME##Row_avx512, __attribute__((target("avx512bw"))), __m512i, 32, nuiLoad512, nuiStore512,      \
                 _mm512_add_epi16, _mm512_sub_epi16, _mm512_mulhi_epu16, nuiSrl512, _mm512_set1_epi16)             \
    NUI_BLUR_COL(NAME##Col_avx512, __attribute__((target("avx512bw"))), __m512i, 32, nuiLoad512, nuiStore512,      \
                 _mm512_add_epi16, _mm512_sub_epi16, _mm512_mulhi_epu16, nuiSrl512, _mm512_set1_epi16)

NUI_DEF_SSE2(nuiBlur)
NUI_DEF_AVX2(nuiBlur)
NUI_DEF_AVX512(nuiBlur)

#endif  // NUI_USE_X86_SIMD

} // namespace

bool blurFastSupported(int r) { return r > 0 && r <= kMaxFastRadius && magicFor(2 * r + 1).ok; }

void blurRowU16(uint16_t* dst, const uint16_t* src, int w, int r, uint16_t* scratch) {
    if (w <= 0) return;
#if defined(NUI_USE_X86_SIMD)
    switch (activeLevel()) {
    case Level::Avx512: nuiBlurRow_avx512(dst, src, w, r, scratch); return;
    case Level::Avx2: nuiBlurRow_avx2(dst, src, w, r, scratch); return;
    case Level::Sse2: nuiBlurRow_sse2(dst, src, w, r, scratch); return;
    default: break;
    }
#endif
    rowScalar(dst, src, w, r, scratch);
}

void blurColU16(uint16_t* dst, const uint16_t* src, int w, int h, int r, uint16_t* sums, int imgLo, int imgHi) {
    if (w <= 0 || h <= 0) return;
    if (imgLo < 0) imgLo = 0;
    if (imgHi > h - 1) imgHi = h - 1;
    if (imgLo > imgHi) return;
#if defined(NUI_USE_X86_SIMD)
    switch (activeLevel()) {
    case Level::Avx512: nuiBlurCol_avx512(dst, src, w, h, r, sums, imgLo, imgHi); return;
    case Level::Avx2: nuiBlurCol_avx2(dst, src, w, h, r, sums, imgLo, imgHi); return;
    case Level::Sse2: nuiBlurCol_sse2(dst, src, w, h, r, sums, imgLo, imgHi); return;
    default: break;
    }
#endif
    colScalar(dst, src, w, h, r, sums, imgLo, imgHi);
}

} // namespace simd
} // namespace nui

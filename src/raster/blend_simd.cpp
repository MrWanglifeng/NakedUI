// NakedUI - 组透明合成内核（标量参考 + AVX2 + AVX-512BW）
//
// 只做一件事：dst = over(dst, scalePremul(src, a))，预乘像素，逐位与标量参考一致。
// 这是 drawGroup 末段那个 36 倍慢的循环（实测 11.0 ms / 1080p，比直绘慢一个半数量级）。
//
// 位精确的关键：
//   * 除以 255 一律用 floor(x/255)，x ∈ [0, 65025]；SIMD 用 (x * 0x8081) >> 23，
//     该式在 0..65025 上与整数除法逐值相等（composite_premul_exhaustive 测试穷举验证）。
//   * 通道拼装顺序、钳位位置都与标量代码一模一样，不做任何"顺手优化"。
#include "simd.h"

#include <cstring>

// immintrin.h 必须在任何 namespace 之外包含：放进匿名 namespace 会把 <cstdlib> 也拽进去，
// 于是 ::abs / ::div_t 这些在全局命名空间里找不到（GCC 下必现）。
#if defined(NUI_X86_SIMD)
#define NUI_USE_X86_SIMD 1
#include <immintrin.h>
#endif

namespace nui {
namespace simd {

namespace {

// ---------------------------------------------------------------- 标量参考

inline uint32_t scalePremulRef(uint32_t px, uint32_t a) {
    const uint32_t al = ((px >> 24) & 0xFFu) * a / 255u;
    const uint32_t r = ((px >> 16) & 0xFFu) * a / 255u;
    const uint32_t g = ((px >> 8) & 0xFFu) * a / 255u;
    const uint32_t b = (px & 0xFFu) * a / 255u;
    return (al << 24) | (r << 16) | (g << 8) | b;
}

inline uint32_t overRef(uint32_t dst, uint32_t src) {
    const uint32_t sa = src >> 24;
    if (sa == 0) return dst;
    if (sa == 255) return src;
    const uint32_t ia = 255u - sa;
    const uint32_t r = ((src >> 16) & 0xFFu) + ((dst >> 16) & 0xFFu) * ia / 255u;
    const uint32_t g = ((src >> 8) & 0xFFu) + ((dst >> 8) & 0xFFu) * ia / 255u;
    const uint32_t b = (src & 0xFFu) + (dst & 0xFFu) * ia / 255u;
    const uint32_t a = sa + (dst >> 24) * ia / 255u;
    return (a << 24) | ((r > 255u ? 255u : r) << 16) | ((g > 255u ? 255u : g) << 8) | (b > 255u ? 255u : b);
}

inline uint32_t compositeOne(uint32_t dst, uint32_t src, uint32_t a) {
    if ((src >> 24) == 0) return dst;
    const uint32_t sp = scalePremulRef(src, a);
    if ((sp >> 24) == 0) return dst;
    return overRef(dst, sp);
}

void compositeScalar(uint32_t* dst, const uint32_t* src, int n, uint32_t a) {
    for (int i = 0; i < n; ++i) dst[i] = compositeOne(dst[i], src[i], a);
}

// ---------------------------------------------------------------- AVX2

#if defined(NUI_USE_X86_SIMD)

__attribute__((target("avx2"))) void compositeAvx2(uint32_t* dst, const uint32_t* src, int n, uint32_t a) {
    if (a == 0) return;
    const __m256i va = _mm256_set1_epi32(static_cast<int>(a));
    const __m256i v255 = _mm256_set1_epi32(255);
    const __m256i v0 = _mm256_setzero_si256();
    const __m256i magic = _mm256_set1_epi32(0x8081);
    int i = 0;
    for (; i + 8 <= n; i += 8) {
        const __m256i s = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(src + i));
        const __m256i d = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(dst + i));
        if (_mm256_testz_si256(s, _mm256_set1_epi32(static_cast<int>(0xFF000000u)))) continue;

        // scalePremul：四通道同乘 a/255
        const __m256i pa = _mm256_srli_epi32(_mm256_mullo_epi32(_mm256_mullo_epi32(_mm256_srli_epi32(s, 24), va), magic), 23);
        const __m256i pr = _mm256_srli_epi32(
            _mm256_mullo_epi32(_mm256_mullo_epi32(_mm256_and_si256(_mm256_srli_epi32(s, 16), v255), va), magic), 23);
        const __m256i pg = _mm256_srli_epi32(
            _mm256_mullo_epi32(_mm256_mullo_epi32(_mm256_and_si256(_mm256_srli_epi32(s, 8), v255), va), magic), 23);
        const __m256i pb = _mm256_srli_epi32(_mm256_mullo_epi32(_mm256_mullo_epi32(_mm256_and_si256(s, v255), va), magic), 23);

        // over：dst * (255 - pa) / 255 + sp
        const __m256i ia = _mm256_sub_epi32(v255, pa);
        const __m256i dr = _mm256_srli_epi32(
            _mm256_mullo_epi32(_mm256_mullo_epi32(_mm256_and_si256(_mm256_srli_epi32(d, 16), v255), ia), magic), 23);
        const __m256i dg = _mm256_srli_epi32(
            _mm256_mullo_epi32(_mm256_mullo_epi32(_mm256_and_si256(_mm256_srli_epi32(d, 8), v255), ia), magic), 23);
        const __m256i db = _mm256_srli_epi32(_mm256_mullo_epi32(_mm256_mullo_epi32(_mm256_and_si256(d, v255), ia), magic), 23);
        const __m256i da =
            _mm256_srli_epi32(_mm256_mullo_epi32(_mm256_mullo_epi32(_mm256_srli_epi32(d, 24), ia), magic), 23);

        const __m256i r = _mm256_min_epu32(_mm256_add_epi32(pr, dr), v255);
        const __m256i g = _mm256_min_epu32(_mm256_add_epi32(pg, dg), v255);
        const __m256i b = _mm256_min_epu32(_mm256_add_epi32(pb, db), v255);
        const __m256i al = _mm256_add_epi32(pa, da);
        const __m256i res = _mm256_or_si256(
            _mm256_or_si256(_mm256_slli_epi32(al, 24), _mm256_slli_epi32(r, 16)),
            _mm256_or_si256(_mm256_slli_epi32(g, 8), b));

        // pa == 0 时标量直接返回 dst（等价于 blend 选 d）
        const __m256i keep = _mm256_cmpeq_epi32(pa, v0);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i), _mm256_blendv_epi8(res, d, keep));
    }
    for (; i < n; ++i) dst[i] = compositeOne(dst[i], src[i], a);
}

// ---------------------------------------------------------------- AVX-512BW

__attribute__((target("avx512f,avx512bw"))) void compositeAvx512(uint32_t* dst, const uint32_t* src, int n,
                                                                 uint32_t a) {
    if (a == 0) return;
    const __m512i va = _mm512_set1_epi32(static_cast<int>(a));
    const __m512i v255 = _mm512_set1_epi32(255);
    const __m512i magic = _mm512_set1_epi32(0x8081);
    int i = 0;
    for (; i + 16 <= n; i += 16) {
        const __m512i s = _mm512_loadu_si512(reinterpret_cast<const void*>(src + i));
        const __m512i d = _mm512_loadu_si512(reinterpret_cast<const void*>(dst + i));
        if (_mm512_test_epi32_mask(s, _mm512_set1_epi32(static_cast<int>(0xFF000000u))) == 0) continue;

        const __m512i pa = _mm512_srli_epi32(_mm512_mullo_epi32(_mm512_mullo_epi32(_mm512_srli_epi32(s, 24), va), magic), 23);
        const __m512i pr = _mm512_srli_epi32(
            _mm512_mullo_epi32(_mm512_mullo_epi32(_mm512_and_si512(_mm512_srli_epi32(s, 16), v255), va), magic), 23);
        const __m512i pg = _mm512_srli_epi32(
            _mm512_mullo_epi32(_mm512_mullo_epi32(_mm512_and_si512(_mm512_srli_epi32(s, 8), v255), va), magic), 23);
        const __m512i pb = _mm512_srli_epi32(_mm512_mullo_epi32(_mm512_mullo_epi32(_mm512_and_si512(s, v255), va), magic), 23);

        const __m512i ia = _mm512_sub_epi32(v255, pa);
        const __m512i dr = _mm512_srli_epi32(
            _mm512_mullo_epi32(_mm512_mullo_epi32(_mm512_and_si512(_mm512_srli_epi32(d, 16), v255), ia), magic), 23);
        const __m512i dg = _mm512_srli_epi32(
            _mm512_mullo_epi32(_mm512_mullo_epi32(_mm512_and_si512(_mm512_srli_epi32(d, 8), v255), ia), magic), 23);
        const __m512i db = _mm512_srli_epi32(_mm512_mullo_epi32(_mm512_mullo_epi32(_mm512_and_si512(d, v255), ia), magic), 23);
        const __m512i da =
            _mm512_srli_epi32(_mm512_mullo_epi32(_mm512_mullo_epi32(_mm512_srli_epi32(d, 24), ia), magic), 23);

        const __m512i r = _mm512_min_epu32(_mm512_add_epi32(pr, dr), v255);
        const __m512i g = _mm512_min_epu32(_mm512_add_epi32(pg, dg), v255);
        const __m512i b = _mm512_min_epu32(_mm512_add_epi32(pb, db), v255);
        const __m512i al = _mm512_add_epi32(pa, da);
        const __m512i res = _mm512_or_si512(
            _mm512_or_si512(_mm512_slli_epi32(al, 24), _mm512_slli_epi32(r, 16)),
            _mm512_or_si512(_mm512_slli_epi32(g, 8), b));

        const __mmask16 keep = _mm512_cmpeq_epi32_mask(pa, _mm512_setzero_si512());
        _mm512_storeu_si512(reinterpret_cast<void*>(dst + i), _mm512_mask_mov_epi32(res, keep, d));
    }
    for (; i < n; ++i) dst[i] = compositeOne(dst[i], src[i], a);
}

#endif // NUI_X86_SIMD

} // namespace

namespace {

// ---------------------------------------------------------------- 常量预乘色填充（标量参考）

// dst = overPremultiplied(dst, srgb)：与 surface.h 的那条快捷 over 逐位一致。
// 公式对四通道统一：out_c = min(255, src_c + floor(dst_c * (255-sa) / 255))。
//   sa == 0   → ia=255 → floor(dst*255/255)=dst，加 0 → 原样返回 ✓
//   sa == 255 → ia=0   → 0，加 src → 覆盖 ✓
void fillScalar(uint32_t* dst, int n, uint32_t srgb) {
    for (int i = 0; i < n; ++i) dst[i] = overRef(dst[i], srgb);
}

#ifdef NUI_USE_X86_SIMD

__attribute__((target("avx2"))) void fillAvx2(uint32_t* dst, int n, uint32_t srgb) {
    // 16 位车道版：一个 ymm 塞 8 像素（解包后 16 个 16 位通道），
    // 比 32 位车道省一半的 vpmulld（vpmulld 在这条路径上是唯一的瓶颈）。
    // floor(x/255) 仍用 (x*0x8081)>>23 的同一恒等式：
    //   vpmulhuw(x,0x8081) = (x*0x8081)>>16，再 >>7 就是 >>23，逐位等价。
    const uint32_t sa = srgb >> 24;
    const __m256i vzero = _mm256_setzero_si256();
    const __m256i ia16 = _mm256_set1_epi16(static_cast<short>(255u - sa));
    const __m256i magic16 = _mm256_set1_epi16(static_cast<short>(0x8081));
    const __m256i v255 = _mm256_set1_epi16(255);
    const __m256i sv = _mm256_set1_epi32(static_cast<int>(srgb));
    const __m256i sLo = _mm256_unpacklo_epi8(sv, vzero);
    const __m256i sHi = _mm256_unpackhi_epi8(sv, vzero);

    int i = 0;
    for (; i + 8 <= n; i += 8) {
        const __m256i d = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(dst + i));
        __m256i lo = _mm256_unpacklo_epi8(d, vzero);
        __m256i hi = _mm256_unpackhi_epi8(d, vzero);
        lo = _mm256_srli_epi16(_mm256_mulhi_epu16(_mm256_mullo_epi16(lo, ia16), magic16), 7);
        hi = _mm256_srli_epi16(_mm256_mulhi_epu16(_mm256_mullo_epi16(hi, ia16), magic16), 7);
        lo = _mm256_min_epu16(_mm256_adds_epu16(lo, sLo), v255);
        hi = _mm256_min_epu16(_mm256_adds_epu16(hi, sHi), v255);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i), _mm256_packus_epi16(lo, hi));
    }
    for (; i < n; ++i) dst[i] = overRef(dst[i], srgb);
}

__attribute__((target("avx512f,avx512bw"))) void fillAvx512(uint32_t* dst, int n, uint32_t srgb) {
    const __m512i v255 = _mm512_set1_epi32(255);
    const __m512i magic = _mm512_set1_epi32(0x8081);
    const uint32_t sa = srgb >> 24;
    const __m512i ia = _mm512_set1_epi32(static_cast<int>(255u - sa));
    const __m512i spR = _mm512_set1_epi32(static_cast<int>((srgb >> 16) & 0xFFu));
    const __m512i spG = _mm512_set1_epi32(static_cast<int>((srgb >> 8) & 0xFFu));
    const __m512i spB = _mm512_set1_epi32(static_cast<int>(srgb & 0xFFu));
    const __m512i spA = _mm512_set1_epi32(static_cast<int>(sa));

    int i = 0;
    for (; i + 16 <= n; i += 16) {
        const __m512i d = _mm512_loadu_si512(reinterpret_cast<const void*>(dst + i));
#define NUI_FILL512_CH(sh, resvar)                                                                        \
    const __m512i resvar = _mm512_srli_epi32(                                                             \
        _mm512_mullo_epi32(_mm512_mullo_epi32(_mm512_and_si512(_mm512_srli_epi32(d, sh), v255), ia), magic), \
        23)
        NUI_FILL512_CH(16, dr);
        NUI_FILL512_CH(8, dg);
        NUI_FILL512_CH(0, db);
        NUI_FILL512_CH(24, da);
#undef NUI_FILL512_CH
        const __m512i r = _mm512_min_epu32(_mm512_add_epi32(spR, dr), v255);
        const __m512i g = _mm512_min_epu32(_mm512_add_epi32(spG, dg), v255);
        const __m512i b = _mm512_min_epu32(_mm512_add_epi32(spB, db), v255);
        const __m512i a = _mm512_min_epu32(_mm512_add_epi32(spA, da), v255);
        const __m512i res = _mm512_or_si512(
            _mm512_or_si512(_mm512_slli_epi32(a, 24), _mm512_slli_epi32(r, 16)),
            _mm512_or_si512(_mm512_slli_epi32(g, 8), b));
        _mm512_storeu_si512(reinterpret_cast<void*>(dst + i), res);
    }
    for (; i < n; ++i) dst[i] = overRef(dst[i], srgb);
}

#endif // NUI_USE_X86_SIMD

} // namespace

namespace {

// 自检向量：16 个覆盖各种通道/alpha 组合的像素，跑一遍内核和标量参考比对。
// 目的不是"测覆盖率"，而是保证**没有在真实硬件上验证过的档位**（尤其 AVX-512）
// 万一出问题会当场降档，而不是画出花屏。
const uint32_t kSelfSrc[16] = {
    0x00FF0000u, 0x80FF0000u, 0x010000FFu, 0xFE00FF00u, 0xFFFFFFFFu, 0x00000000u, 0x7F123456u, 0xFF00FF00u,
    0x40404040u, 0xBF808080u, 0x20334455u, 0xDF667788u, 0x0199AABBu, 0xFE00CCDDu, 0x55112233u, 0xAAEEFF00u,
};
const uint32_t kSelfDst[16] = {
    0xFF000000u, 0xFF102030u, 0x80405060u, 0x00000000u, 0xFF7F7F7Fu, 0xFF00FF00u, 0x20123456u, 0xFFAABBCCu,
    0xFF010203u, 0x80F0E0D0u, 0xFF445566u, 0x01000000u, 0xFF998877u, 0x80665544u, 0xFFFFFFFFu, 0xFF123456u,
};

bool verifyLevel(Level lv) {
#ifdef NUI_USE_X86_SIMD
    if (static_cast<int>(lv) > static_cast<int>(cpuLevel())) return false;
    uint32_t dst[16], src[16];
    std::memcpy(dst, kSelfDst, sizeof kSelfDst);
    std::memcpy(src, kSelfSrc, sizeof kSelfSrc);
    switch (lv) {
    case Level::Avx512: compositeAvx512(dst, src, 16, 137u); break;
    case Level::Avx2: compositeAvx2(dst, src, 16, 137u); break;
    case Level::Sse2: compositeScalar(dst, src, 16, 137u); break;
    default: return true;
    }
    for (int i = 0; i < 16; ++i) {
        if (dst[i] != compositeOne(kSelfDst[i], kSelfSrc[i], 137u)) return false;
    }
    // 常量色填充内核：三个边界（半透明 / 全不透明 / 全透明）各跑一遍
    const uint32_t probes[3] = {0x80FF7F3Fu, 0xFFFFFFFFu, 0x00000000u};
    for (uint32_t pr : probes) {
        std::memcpy(dst, kSelfDst, sizeof kSelfDst);
        switch (lv) {
        case Level::Avx512: fillAvx512(dst, 16, pr); break;
        case Level::Avx2: fillAvx2(dst, 16, pr); break;
        default: fillScalar(dst, 16, pr); break;
        }
        for (int i = 0; i < 16; ++i) {
            if (dst[i] != overRef(kSelfDst[i], pr)) return false;
        }
    }
    return true;
#else
    (void)lv;
    return true;
#endif
}

// 自检过的档位（缓存；NAKEDUI_SIMD / setLevelOverride 变化时重新自检）
Level checkedLevel() {
    static Level chosen = Level::Scalar;
    static Level chosenFor = static_cast<Level>(-1);
    const Level want = level();
    if (chosenFor != want) {
        chosenFor = want;
        chosen = Level::Scalar;
#ifdef NUI_USE_X86_SIMD
        // 从高往低试，第一个通过自检的档位胜出
        for (int lv = static_cast<int>(want); lv > 0; --lv) {
            if (verifyLevel(static_cast<Level>(lv))) {
                chosen = static_cast<Level>(lv);
                break;
            }
        }
#endif
    }
    return chosen;
}

} // namespace

void compositePremulRow(uint32_t* dst, const uint32_t* src, int n, uint32_t a) {
    if (n <= 0 || a == 0) return;
    switch (checkedLevel()) {
    case Level::Avx512: compositeAvx512(dst, src, n, a); return;
    case Level::Avx2: compositeAvx2(dst, src, n, a); return;
    default: break;
    }
    // SSE2 档（以及非 x86）：标量参考。32 位整数乘法在 SSE2 下要拆成 16 位，
    // 收益被拆解开销吃掉，暂不单独写，档位仍然存在于分发链里。
    compositeScalar(dst, src, n, a);
}

void fillRowPremul(uint32_t* dst, int n, uint32_t srgb) {
    if (n <= 0) return;
    // 源 alpha 为 0 时 over 是严格的 no-op（哪怕通道非 0 这种非法预乘也不许写目标），
    // 提前返回能同时挡住非法输入和整块透明蒙层。
    if ((srgb >> 24) == 0) return;
    switch (checkedLevel()) {
    case Level::Avx512: fillAvx512(dst, n, srgb); return;
    case Level::Avx2: fillAvx2(dst, n, srgb); return;
    default: break;
    }
    fillScalar(dst, n, srgb);
}

namespace {

// ---------------------------------------------------------------- 双线性（标量参考）

inline uint32_t bilerpRef(uint32_t p00, uint32_t p10, uint32_t p01, uint32_t p11, uint32_t fx, uint32_t fy) {
    const uint32_t w00 = (256u - fx) * (256u - fy);
    const uint32_t w10 = fx * (256u - fy);
    const uint32_t w01 = (256u - fx) * fy;
    const uint32_t w11 = fx * fy;
    const auto ch = [&](int sh) {
        return (((p00 >> sh) & 0xFFu) * w00 + ((p10 >> sh) & 0xFFu) * w10 + ((p01 >> sh) & 0xFFu) * w01 +
                ((p11 >> sh) & 0xFFu) * w11) >>
               16;
    };
    return (ch(24) << 24) | (ch(16) << 16) | (ch(8) << 8) | ch(0);
}

void bilinearRowScalar(uint32_t* dst, const uint32_t* row0, const uint32_t* row1, int32_t sx16Base, int32_t stepX,
                       int srcX0, int xMaxSrc, uint32_t fy, int n) {
    for (int i = 0; i < n; ++i) {
        const int32_t sx16 = sx16Base + i * stepX;
        int ix = sx16 >> 16;
        int fx = (sx16 >> 8) & 0xFF;
        if (ix < srcX0) {
            ix = srcX0;
            fx = 0;
        }
        if (ix > xMaxSrc) ix = xMaxSrc;
        const int ix1 = ix + 1 > xMaxSrc ? xMaxSrc : ix + 1;
        const uint32_t s = bilerpRef(row0[ix], row0[ix1], row1[ix], row1[ix1], static_cast<uint32_t>(fx), fy);
        dst[i] = overRef(dst[i], s);
    }
}

#ifdef NUI_USE_X86_SIMD

__attribute__((target("avx2"))) void bilinearRowAvx2(uint32_t* dst, const uint32_t* row0, const uint32_t* row1,
                                                     int32_t sx16Base, int32_t stepX, int srcX0, int xMaxSrc,
                                                     uint32_t fy, int n) {
    const __m256i v255 = _mm256_set1_epi32(255);
    const __m256i v256 = _mm256_set1_epi32(256);
    const __m256i magic = _mm256_set1_epi32(0x8081);
    const __m256i vbase = _mm256_set1_epi32(sx16Base);
    const __m256i vstep = _mm256_set1_epi32(stepX);
    const __m256i vlane = _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7);
    const __m256i vsrcX0 = _mm256_set1_epi32(srcX0);
    const __m256i vxMax = _mm256_set1_epi32(xMaxSrc);
    const __m256i vfy = _mm256_set1_epi32(static_cast<int>(fy));
    const __m256i v256mfy = _mm256_sub_epi32(v256, vfy);

    int i = 0;
    for (; i + 8 <= n; i += 8) {
        const __m256i sx = _mm256_add_epi32(
            vbase, _mm256_mullo_epi32(_mm256_add_epi32(vlane, _mm256_set1_epi32(i)), vstep));
        __m256i ix = _mm256_srai_epi32(sx, 16);
        __m256i fx = _mm256_and_si256(_mm256_srai_epi32(sx, 8), v255);
        const __m256i lo = _mm256_cmpgt_epi32(vsrcX0, ix);  // ix < srcX0
        ix = _mm256_blendv_epi8(ix, vsrcX0, lo);
        fx = _mm256_blendv_epi8(fx, _mm256_setzero_si256(), lo);
        ix = _mm256_min_epi32(ix, vxMax);
        const __m256i ix1 = _mm256_min_epi32(_mm256_add_epi32(ix, _mm256_set1_epi32(1)), vxMax);

        const __m256i p00 = _mm256_i32gather_epi32(reinterpret_cast<const int*>(row0), ix, 4);
        const __m256i p10 = _mm256_i32gather_epi32(reinterpret_cast<const int*>(row0), ix1, 4);
        const __m256i p01 = _mm256_i32gather_epi32(reinterpret_cast<const int*>(row1), ix, 4);
        const __m256i p11 = _mm256_i32gather_epi32(reinterpret_cast<const int*>(row1), ix1, 4);

        const __m256i w00 = _mm256_mullo_epi32(_mm256_sub_epi32(v256, fx), v256mfy);
        const __m256i w10 = _mm256_mullo_epi32(fx, v256mfy);
        const __m256i w01 = _mm256_mullo_epi32(_mm256_sub_epi32(v256, fx), vfy);
        const __m256i w11 = _mm256_mullo_epi32(fx, vfy);

        // 通道加权：不能用 lambda（lambda 体会被当成独立函数，丢掉 target 属性 → 编译失败）
#define NUI_BILERP_CH(sh, resvar)                                                                          \
    const __m256i c00_##resvar = _mm256_and_si256(_mm256_srli_epi32(p00, sh), v255);                       \
    const __m256i c10_##resvar = _mm256_and_si256(_mm256_srli_epi32(p10, sh), v255);                       \
    const __m256i c01_##resvar = _mm256_and_si256(_mm256_srli_epi32(p01, sh), v255);                       \
    const __m256i c11_##resvar = _mm256_and_si256(_mm256_srli_epi32(p11, sh), v255);                       \
    const __m256i resvar = _mm256_srli_epi32(                                                              \
        _mm256_add_epi32(_mm256_add_epi32(_mm256_mullo_epi32(c00_##resvar, w00),                           \
                                          _mm256_mullo_epi32(c10_##resvar, w10)),                          \
                         _mm256_add_epi32(_mm256_mullo_epi32(c01_##resvar, w01),                           \
                                          _mm256_mullo_epi32(c11_##resvar, w11))),                         \
        16)

        NUI_BILERP_CH(24, ca);
        NUI_BILERP_CH(16, cr);
        NUI_BILERP_CH(8, cg);
        NUI_BILERP_CH(0, cb);
#undef NUI_BILERP_CH

        const __m256i res = _mm256_or_si256(
            _mm256_or_si256(_mm256_slli_epi32(ca, 24), _mm256_slli_epi32(cr, 16)),
            _mm256_or_si256(_mm256_slli_epi32(cg, 8), cb));

        // over（cov 恒 255）：sa==0 / sa==255 都被同一式覆盖，无需分支
        const __m256i d = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(dst + i));
        const __m256i ia = _mm256_sub_epi32(v255, ca);
#define NUI_INV(sh, resvar)                                                                                \
    const __m256i resvar = _mm256_srli_epi32(                                                              \
        _mm256_mullo_epi32(_mm256_mullo_epi32(_mm256_and_si256(_mm256_srli_epi32(d, sh), v255), ia), magic), \
        23)
        NUI_INV(16, invR);
        NUI_INV(8, invG);
        NUI_INV(0, invB);
        NUI_INV(24, invA);
#undef NUI_INV
        const __m256i rr = _mm256_min_epu32(_mm256_add_epi32(cr, invR), v255);
        const __m256i gg = _mm256_min_epu32(_mm256_add_epi32(cg, invG), v255);
        const __m256i bb = _mm256_min_epu32(_mm256_add_epi32(cb, invB), v255);
        const __m256i aa = _mm256_min_epu32(_mm256_add_epi32(ca, invA), v255);
        const __m256i out0 = _mm256_or_si256(
            _mm256_or_si256(_mm256_slli_epi32(aa, 24), _mm256_slli_epi32(rr, 16)),
            _mm256_or_si256(_mm256_slli_epi32(gg, 8), bb));
        // 源整体透明时标量两处都会提前返回（composite 的 (c>>24)==0、overPremultiplied 的 sa==0）。
        // 这条不能省：4 点插值的源像素若不是合法预乘（通道 > alpha），插值结果可能 alpha=0 而通道非 0，
        // 不走提前返回就会把"透明"的像素颜色写进目标。
        const __m256i keep = _mm256_cmpeq_epi32(ca, _mm256_setzero_si256());
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i), _mm256_blendv_epi8(out0, d, keep));
    }
    if (i < n) bilinearRowScalar(dst + i, row0, row1, sx16Base + i * stepX, stepX, srcX0, xMaxSrc, fy, n - i);
}

#endif // NUI_USE_X86_SIMD

} // namespace

void bilinearRowPremul(uint32_t* dst, const uint32_t* row0, const uint32_t* row1, int32_t sx16Base, int32_t stepX,
                       int srcX0, int xMaxSrc, uint32_t fy, int n) {
    if (n <= 0) return;
#ifdef NUI_USE_X86_SIMD
    // AVX-512 版暂不单独写：这台机器没有 AVX-512，写了也只能靠 16 像素自检兜底，
    // 反而是风险。AVX-512 机器落到 AVX2 内核，收益差别在 gather 吞吐上本就很小。
    if (level() == Level::Avx2 || level() == Level::Avx512) {
        bilinearRowAvx2(dst, row0, row1, sx16Base, stepX, srcX0, xMaxSrc, fy, n);
        return;
    }
#endif
    bilinearRowScalar(dst, row0, row1, sx16Base, stepX, srcX0, xMaxSrc, fy, n);
}

} // namespace simd
} // namespace nui

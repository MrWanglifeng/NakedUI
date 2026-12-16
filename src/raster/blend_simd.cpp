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

#include "nakedui/graphics/surface.h"

#include <cmath>
#include <cstdio>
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

// ---------------------------------------------------------------- 渐变行（标量参考）

// 与 rasterizer.cpp::lutIndex 逐位一致：v = t*255+0.5，[0,255] 夹取后截断取整。
inline int gradIndexRef(float t) {
    const float v = t * 255.f + 0.5f;
    if (v <= 0.f) return 0;
    if (v >= 255.f) return 255;
    return static_cast<int>(v);
}

inline float gradTRef(const GradRow& p, float x) {
    if (!p.radial) {
        // 与 gradientT 的线性分支一字不差（含运算顺序）：先 (x-from.x)*dx，
        // 再与行常量 (cy-from.y)*dy 相加，最后除以 len2。不许换成乘倒数。
        return (((x - p.ox) * p.dx + (p.cy - p.oy) * p.dy) / p.len2);
    }
    const float ddx = x - p.ox;
    const float ddy = p.cy - p.oy;
    return std::sqrt(ddx * ddx + ddy * ddy) / p.len2;
}

void gradRowScalar(uint32_t* dst, int x0, int n, const GradRow& p, const uint32_t* lut, bool over) {
    for (int k = 0; k < n; ++k) {
        const int j = x0 + k;
        const uint32_t px = lut[gradIndexRef(gradTRef(p, static_cast<float>(j) + 0.5f))];
        dst[j] = over ? overRef(dst[j], px) : px;
    }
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

// ---------------------------------------------------------------- 渐变行 AVX2

// 每批 8 像素，三件事都在寄存器里做完：
//   ① 算 t：cvtepi32_ps → (x-ox)*dx + (cy-oy)*dy（运算顺序与标量一字不差）→ divps
//   ② 取色：idx = cvttps(clamp(t*255+0.5)) → vpgatherdd 从 256 项 LUT 抓
//   ③ 落点：直写，或 16 位车道 over（8 位通道 × 8 位 alpha 天生落 16 位，vpmulhuw 直接给高位）
// 注意：浮点部分只能出现在 target("avx2") 里 —— 这一档没有 FMA，
// GCC 就没法把 mul+add 收缩成 fma，结果才和标量逐位相同。
// （目标带 avx512f 的版本会额外带 -ffp-contract=off，见 CMakeLists.txt）
__attribute__((target("avx2"))) void gradRowAvx2(uint32_t* dst, int x0, int n, const GradRow& p,
                                                 const uint32_t* lut, bool over) {
    const __m256i vzero8 = _mm256_setzero_si256();
    const __m256 vhalf = _mm256_set1_ps(0.5f);
    const __m256 v255f = _mm256_set1_ps(255.f);
    const __m256 vf0 = _mm256_setzero_ps();
    const __m256 vox = _mm256_set1_ps(p.ox);
    const __m256 vlen = _mm256_set1_ps(p.len2);
    const __m256 vdx = _mm256_set1_ps(p.dx);
    // 行不变量：(cy - oy) 与 (cy - oy) * dy 每行只算一次，同值同序 → 位精确
    const __m256 vdyc = _mm256_set1_ps(p.cy - p.oy);
    const __m256 vrowc = _mm256_set1_ps((p.cy - p.oy) * p.dy);
    const __m256i vlane = _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7);
    const __m256i vstep8 = _mm256_set1_epi32(8);
    const __m256i va255 = _mm256_set1_epi16(255);
    const __m256i vmagic = _mm256_set1_epi16(static_cast<short>(0x8081));

#define NUI_SPLAT_A16(v) _mm256_shufflehi_epi16(_mm256_shufflelo_epi16((v), 0xFF), 0xFF)
    // over（预乘，cov 恒 255，等价 overPremultiplied）：min(255, src + floor(dst*(255-sa)/255))
    // 逐 lane 各自算 alpha，所以不能像常量色那样把 ia 提到循环外。
#define NUI_GRAD_OVER16(sv, dv)                                                                       \
    _mm256_min_epu16(                                                                                 \
        _mm256_adds_epu16(                                                                            \
            (sv), _mm256_srli_epi16(                                                                  \
                      _mm256_mulhi_epu16(_mm256_mullo_epi16((dv), _mm256_sub_epi16(va255, NUI_SPLAT_A16(sv))), \
                                         vmagic),                                                 \
                      7)),                                                                        \
        va255)

    __m256i vx = _mm256_add_epi32(_mm256_set1_epi32(x0), vlane);
    int i = 0;
    for (; i + 8 <= n; i += 8) {
        const __m256 xf = _mm256_add_ps(_mm256_cvtepi32_ps(vx), vhalf);
        __m256 t;
        if (!p.radial) {
            t = _mm256_div_ps(_mm256_add_ps(_mm256_mul_ps(_mm256_sub_ps(xf, vox), vdx), vrowc), vlen);
        } else {
            const __m256 ddx = _mm256_sub_ps(xf, vox);
            const __m256 ss = _mm256_add_ps(_mm256_mul_ps(ddx, ddx), _mm256_mul_ps(vdyc, vdyc));
            t = _mm256_div_ps(_mm256_sqrt_ps(ss), vlen);
        }
        // lutIndex：先按浮点夹到 [0,255] 再截断 —— cvttps 对超出 int 范围的值给 INT_MIN，
        // 直接截断会把 t=+inf 变成 0 号色，所以夹取必须在转换之前。
        const __m256 v = _mm256_min_ps(_mm256_max_ps(_mm256_add_ps(_mm256_mul_ps(t, v255f), vhalf), vf0), v255f);
        const __m256i idx = _mm256_cvttps_epi32(v);
        const __m256i px = _mm256_i32gather_epi32(reinterpret_cast<const int*>(lut), idx, 4);
        uint32_t* out = dst + x0 + i;
        if (!over) {
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(out), px);
        } else {
            const __m256i d = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(out));
            const __m256i sLo = _mm256_unpacklo_epi8(px, vzero8);
            const __m256i sHi = _mm256_unpackhi_epi8(px, vzero8);
            const __m256i dLo = _mm256_unpacklo_epi8(d, vzero8);
            const __m256i dHi = _mm256_unpackhi_epi8(d, vzero8);
            const __m256i lo = NUI_GRAD_OVER16(sLo, dLo);
            const __m256i hi = NUI_GRAD_OVER16(sHi, dHi);
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(out), _mm256_packus_epi16(lo, hi));
        }
        vx = _mm256_add_epi32(vx, vstep8);
    }
#undef NUI_GRAD_OVER16
#undef NUI_SPLAT_A16
    if (i < n) gradRowScalar(dst, x0 + i, n - i, p, lut, over);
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

// ---------------------------------------------------------------- 渐变行 AVX-512BW

// 16 像素一批。浮点算式与 AVX2 档一字不差（这一档带 FMA，所以 TU 上加了
// -ffp-contract=off，禁止 GCC 把 mul+add 收缩成 fma —— 收缩就会改最低位）。
// 合成走 32 位车道（和 compositeAvx512 同一套 mulhi 恒等式），不换 16 位车道：
// 这一档的 32 位乘法是单周期，拆 16 位反而多两道 unpack。
__attribute__((target("avx512f,avx512bw"))) void gradRowAvx512(uint32_t* dst, int x0, int n, const GradRow& p,
                                                               const uint32_t* lut, bool over) {
    const __m512 vhalf = _mm512_set1_ps(0.5f);
    const __m512 v255f = _mm512_set1_ps(255.f);
    const __m512 vf0 = _mm512_setzero_ps();
    const __m512 vox = _mm512_set1_ps(p.ox);
    const __m512 vlen = _mm512_set1_ps(p.len2);
    const __m512 vdx = _mm512_set1_ps(p.dx);
    const __m512 vdyc = _mm512_set1_ps(p.cy - p.oy);
    const __m512 vrowc = _mm512_set1_ps((p.cy - p.oy) * p.dy);
    const __m512i v255 = _mm512_set1_epi32(255);
    const __m512i vmagic = _mm512_set1_epi32(0x8081);
    const __m512i vlane = _mm512_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15);
    const __m512i vstep16 = _mm512_set1_epi32(16);

    __m512i vx = _mm512_add_epi32(_mm512_set1_epi32(x0), vlane);
    int i = 0;
    for (; i + 16 <= n; i += 16) {
        const __m512 xf = _mm512_add_ps(_mm512_cvtepi32_ps(vx), vhalf);
        __m512 t;
        if (!p.radial) {
            t = _mm512_div_ps(_mm512_add_ps(_mm512_mul_ps(_mm512_sub_ps(xf, vox), vdx), vrowc), vlen);
        } else {
            const __m512 ddx = _mm512_sub_ps(xf, vox);
            const __m512 ss = _mm512_add_ps(_mm512_mul_ps(ddx, ddx), _mm512_mul_ps(vdyc, vdyc));
            t = _mm512_div_ps(_mm512_sqrt_ps(ss), vlen);
        }
        const __m512 v = _mm512_min_ps(_mm512_max_ps(_mm512_add_ps(_mm512_mul_ps(t, v255f), vhalf), vf0), v255f);
        const __m512i idx = _mm512_cvttps_epi32(v);
        const __m512i px = _mm512_i32gather_epi32(idx, reinterpret_cast<const int*>(lut), 4);
        uint32_t* out = dst + x0 + i;
        if (!over) {
            _mm512_storeu_si512(reinterpret_cast<void*>(out), px);
        } else {
            const __m512i d = _mm512_loadu_si512(reinterpret_cast<const void*>(out));
            const __m512i ia = _mm512_sub_epi32(v255, _mm512_srli_epi32(px, 24));
#define NUI_GRAD_CH512(sh, resvar)                                                                          \
    const __m512i resvar = _mm512_min_epu32(                                                                \
        _mm512_add_epi32(                                                                                   \
            _mm512_and_si512(_mm512_srli_epi32(px, sh), v255),                                               \
            _mm512_srli_epi32(                                                                              \
                _mm512_mullo_epi32(_mm512_mullo_epi32(_mm512_and_si512(_mm512_srli_epi32(d, sh), v255), ia), \
                                   vmagic),                                                                 \
                23)),                                                                                       \
        v255)
            NUI_GRAD_CH512(16, rr);
            NUI_GRAD_CH512(8, gg);
            NUI_GRAD_CH512(0, bb);
#undef NUI_GRAD_CH512
            const __m512i aa = _mm512_min_epu32(
                _mm512_add_epi32(_mm512_srli_epi32(px, 24),
                                 _mm512_srli_epi32(_mm512_mullo_epi32(
                                                       _mm512_mullo_epi32(_mm512_srli_epi32(d, 24), ia), vmagic),
                                                   23)),
                v255);
            const __m512i res = _mm512_or_si512(
                _mm512_or_si512(_mm512_slli_epi32(aa, 24), _mm512_slli_epi32(rr, 16)),
                _mm512_or_si512(_mm512_slli_epi32(gg, 8), bb));
            _mm512_storeu_si512(reinterpret_cast<void*>(out), res);
        }
        vx = _mm512_add_epi32(vx, vstep16);
    }
    if (i < n) gradRowScalar(dst, x0 + i, n - i, p, lut, over);
}

// ---------------------------------------------------------------- SSE2（保底档）

// SSE2 没有 32 位乘法（vpmulld 要 SSE4.1），但**16 位车道正好够用**：
// 通道 8 位 × alpha 8 位 ≤ 65025 落在 16 位内，floor(x/255) 复用同一个恒等式
//   vpmulhuw(x,0x8081)>>7 == (x*0x8081)>>23 == x/255   （x ≤ 65025）
// 一个 xmm 装 4 像素（解包后 16 个 16 位通道），和 AVX2 的算法一模一样，只是车道宽一半。
__attribute__((target("sse2"))) void compositeSse2(uint32_t* dst, const uint32_t* src, int n, uint32_t a) {
    if (a == 0) return;
    const __m128i va = _mm_set1_epi16(static_cast<short>(a));
    const __m128i v255 = _mm_set1_epi16(255);
    const __m128i zero = _mm_setzero_si128();
    const __m128i magic = _mm_set1_epi16(static_cast<short>(0x8081));
    const __m128i amask = _mm_set1_epi32(static_cast<int>(0xFF000000u));

    // floor(x/255)，x ≤ 65025；16 位车道下等价于 (x*0x8081)>>23
#define NUI_DIV255(v) _mm_srli_epi16(_mm_mulhi_epu16((v), magic), 7)
    // 乘一个 8 位系数再除 255 —— 系数必须显式传进来，不能把 a 焊死进宏：
    // over 那一半要乘的是 (255 - pa)，不是 a，焊死就会多乘一次 a（写这个宏时正好踩了）
#define NUI_SCALE16(v, mul) NUI_DIV255(_mm_mullo_epi16((v), (mul)))
    // 把每像素 lane 3 的 alpha 复制满该像素的 4 条 lane
#define NUI_SPLAT_A(v) _mm_shufflehi_epi16(_mm_shufflelo_epi16(v, 0xFF), 0xFF)

    int i = 0;
    for (; i + 4 <= n; i += 4) {
        const __m128i s = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src + i));
        if (_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_and_si128(s, amask), zero)) == 0xFFFF) continue;
        const __m128i d = _mm_loadu_si128(reinterpret_cast<const __m128i*>(dst + i));

        const __m128i sLo = _mm_unpacklo_epi8(s, zero);
        const __m128i sHi = _mm_unpackhi_epi8(s, zero);
        const __m128i dLo = _mm_unpacklo_epi8(d, zero);
        const __m128i dHi = _mm_unpackhi_epi8(d, zero);

        const __m128i paLo = NUI_SCALE16(sLo, va);
        const __m128i paHi = NUI_SCALE16(sHi, va);
        const __m128i aLo = NUI_SPLAT_A(paLo);  // 预乘后的 alpha，铺满四通道
        const __m128i aHi = NUI_SPLAT_A(paHi);
        const __m128i iaLo = _mm_sub_epi16(v255, aLo);
        const __m128i iaHi = _mm_sub_epi16(v255, aHi);

        // over：min(255, sp + floor(d * (255 - pa) / 255))
        // 上限 510，用 adds_epu16 保证不绕回，再 min_epi16（值都 < 32767，符号 min 等价于无符号）
        const __m128i rLo = _mm_min_epi16(_mm_adds_epu16(paLo, NUI_SCALE16(dLo, iaLo)), v255);
        const __m128i rHi = _mm_min_epi16(_mm_adds_epu16(paHi, NUI_SCALE16(dHi, iaHi)), v255);

        // pa 的 alpha 为 0（含"源 alpha 就是 0"）→ 标量是原样返回 dst
        const __m128i keepLo = _mm_cmpeq_epi16(aLo, zero);
        const __m128i keepHi = _mm_cmpeq_epi16(aHi, zero);
        const __m128i resLo = _mm_or_si128(_mm_andnot_si128(keepLo, rLo), _mm_and_si128(keepLo, dLo));
        const __m128i resHi = _mm_or_si128(_mm_andnot_si128(keepHi, rHi), _mm_and_si128(keepHi, dHi));

        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + i), _mm_packus_epi16(resLo, resHi));
    }
#undef NUI_SPLAT_A
#undef NUI_SCALE16
    for (; i < n; ++i) dst[i] = compositeOne(dst[i], src[i], a);
}

__attribute__((target("sse2"))) void fillSse2(uint32_t* dst, int n, uint32_t srgb) {
    const uint32_t sa = srgb >> 24;
    const __m128i zero = _mm_setzero_si128();
    const __m128i ia16 = _mm_set1_epi16(static_cast<short>(255u - sa));
    const __m128i magic = _mm_set1_epi16(static_cast<short>(0x8081));
    const __m128i v255 = _mm_set1_epi16(255);
    // set1_epi32 让同一个像素重复 4 遍，解包后每个像素的 [b,g,r,a] 正好铺满自己的 4 条 lane
    const __m128i sv = _mm_set1_epi32(static_cast<int>(srgb));
    const __m128i sLo = _mm_unpacklo_epi8(sv, zero);
    const __m128i sHi = _mm_unpackhi_epi8(sv, zero);

    int i = 0;
    for (; i + 4 <= n; i += 4) {
        const __m128i d = _mm_loadu_si128(reinterpret_cast<const __m128i*>(dst + i));
        __m128i lo = _mm_unpacklo_epi8(d, zero);
        __m128i hi = _mm_unpackhi_epi8(d, zero);
        lo = _mm_srli_epi16(_mm_mulhi_epu16(_mm_mullo_epi16(lo, ia16), magic), 7);
        hi = _mm_srli_epi16(_mm_mulhi_epu16(_mm_mullo_epi16(hi, ia16), magic), 7);
        lo = _mm_min_epi16(_mm_adds_epu16(lo, sLo), v255);
        hi = _mm_min_epi16(_mm_adds_epu16(hi, sHi), v255);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + i), _mm_packus_epi16(lo, hi));
    }
    for (; i < n; ++i) dst[i] = overRef(dst[i], srgb);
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

// ---------------------------------------------------------------- 覆盖率遮罩行
//
// 这条公式就是 surface.h::blendPremultiplied 逐字照抄，只是把"逐像素 8 次 /255"
// 摊到 8/16 个 lane 上同时算。两个分支必须分开写，因为取整位置不同：
//   sa == 255：先加后除   r = (sr*cov + dr*(255-cov)) / 255
//   sa <  255：先除后加   a = sa*cov/255；r = sr*cov/255 + dr*(255-a)/255
// 混用会差 ±1，而这一层是阴影/字形/圆角填充的公共底座，差 1 就是全屏差异。
// 有效性前提：所有被 /255 的乘积 ≤ 255*255 = 65025，magic 0x8081 的误差
// （k ≤ 255 时 ≤ 0.00386 < 1/255）正好在安全区内，与标量逐位相同。

void blendMaskScalar(uint32_t* dst, const uint8_t* cov, int n, uint32_t srgb) {
    for (int i = 0; i < n; ++i) dst[i] = blendPremultiplied(dst[i], srgb, cov[i]);
}

#if defined(NUI_USE_X86_SIMD)

__attribute__((target("avx2"))) void blendMaskAvx2(uint32_t* dst, const uint8_t* cov, int n, uint32_t srgb) {
    const __m256i v255 = _mm256_set1_epi32(255);
    const __m256i magic = _mm256_set1_epi32(0x8081);
    const uint32_t sa = (srgb >> 24) & 0xFFu;
    const uint32_t sr = (srgb >> 16) & 0xFFu;
    const uint32_t sg = (srgb >> 8) & 0xFFu;
    const uint32_t sb = srgb & 0xFFu;
    int i = 0;

    if (sa == 255) {
        const __m256i vsr = _mm256_set1_epi32(static_cast<int>(sr));
        const __m256i vsg = _mm256_set1_epi32(static_cast<int>(sg));
        const __m256i vsb = _mm256_set1_epi32(static_cast<int>(sb));
        for (; i + 8 <= n; i += 8) {
            const __m256i c = _mm256_cvtepu8_epi32(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(cov + i)));
            const __m256i d = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(dst + i));
            const __m256i ia = _mm256_sub_epi32(v255, c);
#define NUI_BMIX8(srcc, sh, resvar)                                                      \
    const __m256i resvar = _mm256_srli_epi32(                                            \
        _mm256_mullo_epi32(                                                             \
            _mm256_add_epi32(_mm256_mullo_epi32(srcc, c),                                \
                             _mm256_mullo_epi32(                                        \
                                 _mm256_and_si256(_mm256_srli_epi32(d, sh), v255), ia)), \
            magic),                                                                     \
        23)
            NUI_BMIX8(vsr, 16, r);
            NUI_BMIX8(vsg, 8, g);
            NUI_BMIX8(vsb, 0, b);
            NUI_BMIX8(v255, 24, a);
#undef NUI_BMIX8
            const __m256i res = _mm256_or_si256(
                _mm256_or_si256(_mm256_slli_epi32(a, 24), _mm256_slli_epi32(r, 16)),
                _mm256_or_si256(_mm256_slli_epi32(g, 8), b));
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i), res);
        }
    } else {
        const __m256i vsa = _mm256_set1_epi32(static_cast<int>(sa));
        const __m256i vsr = _mm256_set1_epi32(static_cast<int>(sr));
        const __m256i vsg = _mm256_set1_epi32(static_cast<int>(sg));
        const __m256i vsb = _mm256_set1_epi32(static_cast<int>(sb));
        for (; i + 8 <= n; i += 8) {
            const __m256i c = _mm256_cvtepu8_epi32(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(cov + i)));
            const __m256i d = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(dst + i));
#define NUI_BDIV255(v) _mm256_srli_epi32(_mm256_mullo_epi32((v), magic), 23)
            // 有效 alpha：a = sa*cov/255（a==0 时下面整段自动退化成"什么都不写"）
            const __m256i a = NUI_BDIV255(_mm256_mullo_epi32(vsa, c));
            const __m256i ia = _mm256_sub_epi32(v255, a);
            const __m256i pr = NUI_BDIV255(_mm256_mullo_epi32(vsr, c));
            const __m256i pg = NUI_BDIV255(_mm256_mullo_epi32(vsg, c));
            const __m256i pb = NUI_BDIV255(_mm256_mullo_epi32(vsb, c));
            const __m256i r = _mm256_min_epu32(
                _mm256_add_epi32(pr, NUI_BDIV255(_mm256_mullo_epi32(
                                        _mm256_and_si256(_mm256_srli_epi32(d, 16), v255), ia))),
                v255);
            const __m256i g = _mm256_min_epu32(
                _mm256_add_epi32(pg, NUI_BDIV255(_mm256_mullo_epi32(
                                        _mm256_and_si256(_mm256_srli_epi32(d, 8), v255), ia))),
                v255);
            const __m256i b = _mm256_min_epu32(
                _mm256_add_epi32(pb, NUI_BDIV255(_mm256_mullo_epi32(_mm256_and_si256(d, v255), ia))), v255);
            const __m256i da = _mm256_min_epu32(
                _mm256_add_epi32(a, NUI_BDIV255(_mm256_mullo_epi32(_mm256_srli_epi32(d, 24), ia))), v255);
#undef NUI_BDIV255
            const __m256i res = _mm256_or_si256(
                _mm256_or_si256(_mm256_slli_epi32(da, 24), _mm256_slli_epi32(r, 16)),
                _mm256_or_si256(_mm256_slli_epi32(g, 8), b));
            // a == 0 时标量直接 return dst；非法预乘色（通道 > alpha）下上面算出来的
            // 通道值不为 0，必须显式选回 dst 才逐位一致。
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i),
                                _mm256_blendv_epi8(res, d, _mm256_cmpeq_epi32(a, _mm256_setzero_si256())));
        }
    }
    for (; i < n; ++i) dst[i] = blendPremultiplied(dst[i], srgb, cov[i]);
}

__attribute__((target("avx512f,avx512bw"))) void blendMaskAvx512(uint32_t* dst, const uint8_t* cov, int n,
                                                                 uint32_t srgb) {
    const __m512i v255 = _mm512_set1_epi32(255);
    const __m512i magic = _mm512_set1_epi32(0x8081);
    const uint32_t sa = (srgb >> 24) & 0xFFu;
    const uint32_t sr = (srgb >> 16) & 0xFFu;
    const uint32_t sg = (srgb >> 8) & 0xFFu;
    const uint32_t sb = srgb & 0xFFu;
    int i = 0;

    if (sa == 255) {
        const __m512i vsr = _mm512_set1_epi32(static_cast<int>(sr));
        const __m512i vsg = _mm512_set1_epi32(static_cast<int>(sg));
        const __m512i vsb = _mm512_set1_epi32(static_cast<int>(sb));
        for (; i + 16 <= n; i += 16) {
            const __m512i c = _mm512_cvtepu8_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(cov + i)));
            const __m512i d = _mm512_loadu_si512(reinterpret_cast<const void*>(dst + i));
            const __m512i ia = _mm512_sub_epi32(v255, c);
#define NUI_BMIX16(srcc, sh, resvar)                                                                     \
    const __m512i resvar =                                                                                \
        _mm512_srli_epi32(_mm512_mullo_epi32(                                                             \
                              _mm512_add_epi32(_mm512_mullo_epi32(srcc, c),                               \
                                               _mm512_mullo_epi32(                                        \
                                                   _mm512_and_si512(_mm512_srli_epi32(d, sh), v255), ia)), \
                              magic),                                                                     \
                          23)
            NUI_BMIX16(vsr, 16, r);
            NUI_BMIX16(vsg, 8, g);
            NUI_BMIX16(vsb, 0, b);
            NUI_BMIX16(v255, 24, a);
#undef NUI_BMIX16
            const __m512i res = _mm512_or_si512(
                _mm512_or_si512(_mm512_slli_epi32(a, 24), _mm512_slli_epi32(r, 16)),
                _mm512_or_si512(_mm512_slli_epi32(g, 8), b));
            _mm512_storeu_si512(reinterpret_cast<void*>(dst + i), res);
        }
    } else {
        const __m512i vsa = _mm512_set1_epi32(static_cast<int>(sa));
        const __m512i vsr = _mm512_set1_epi32(static_cast<int>(sr));
        const __m512i vsg = _mm512_set1_epi32(static_cast<int>(sg));
        const __m512i vsb = _mm512_set1_epi32(static_cast<int>(sb));
        for (; i + 16 <= n; i += 16) {
            const __m512i c = _mm512_cvtepu8_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(cov + i)));
            const __m512i d = _mm512_loadu_si512(reinterpret_cast<const void*>(dst + i));
#define NUI_BDIV512(v) _mm512_srli_epi32(_mm512_mullo_epi32((v), magic), 23)
            const __m512i a = NUI_BDIV512(_mm512_mullo_epi32(vsa, c));
            const __m512i ia = _mm512_sub_epi32(v255, a);
            const __m512i pr = NUI_BDIV512(_mm512_mullo_epi32(vsr, c));
            const __m512i pg = NUI_BDIV512(_mm512_mullo_epi32(vsg, c));
            const __m512i pb = NUI_BDIV512(_mm512_mullo_epi32(vsb, c));
            const __m512i r = _mm512_min_epu32(
                _mm512_add_epi32(pr, NUI_BDIV512(_mm512_mullo_epi32(
                                        _mm512_and_si512(_mm512_srli_epi32(d, 16), v255), ia))),
                v255);
            const __m512i g = _mm512_min_epu32(
                _mm512_add_epi32(pg, NUI_BDIV512(_mm512_mullo_epi32(
                                        _mm512_and_si512(_mm512_srli_epi32(d, 8), v255), ia))),
                v255);
            const __m512i b = _mm512_min_epu32(
                _mm512_add_epi32(pb, NUI_BDIV512(_mm512_mullo_epi32(_mm512_and_si512(d, v255), ia))), v255);
            const __m512i da = _mm512_min_epu32(
                _mm512_add_epi32(a, NUI_BDIV512(_mm512_mullo_epi32(_mm512_srli_epi32(d, 24), ia))), v255);
#undef NUI_BDIV512
            const __m512i res = _mm512_or_si512(
                _mm512_or_si512(_mm512_slli_epi32(da, 24), _mm512_slli_epi32(r, 16)),
                _mm512_or_si512(_mm512_slli_epi32(g, 8), b));
            // 同 AVX2：a == 0 必须原样保留 dst（非法预乘色下通道值不为 0）
            const __mmask16 keep = _mm512_cmpeq_epi32_mask(a, _mm512_setzero_si512());
            _mm512_storeu_si512(reinterpret_cast<void*>(dst + i), _mm512_mask_blend_epi32(keep, res, d));
        }
    }
    for (; i < n; ++i) dst[i] = blendPremultiplied(dst[i], srgb, cov[i]);
}

#endif // NUI_USE_X86_SIMD

// ------------------------------------------------- 覆盖率 × 裁剪遮罩（1~4 层）

// 标量参考。逐层 (a * m) / 255 的**逐层截断**不能合并成一次乘法：
// (200*200/255)*200/255 = 156*200/255 = 122，而 200*200*200/255/255 = 123 —— 差 1。
// ClipMask::at() 就是逐层截断，这里必须照抄。
void blendMaskLayeredScalar(uint32_t* dst, const uint8_t* cov, const uint8_t* const* masks, int maskCount, int n,
                            uint32_t srgb) {
    for (int i = 0; i < n; ++i) {
        uint32_t a = cov[i];
        for (int m = 0; m < maskCount; ++m) {
            if (!masks[m] || a == 0) continue;
            a = (a * masks[m][i]) / 255u;
        }
        dst[i] = blendPremultiplied(dst[i], srgb, a);
    }
}

// ------------------------------------------------- 逐像素源色的 over（图层/图像 blit）

// 标量参考：直接调 surface.h 的同一条式子，保证"参考"就是定义
void blendSrcScalar(uint32_t* dst, const uint32_t* src, const uint8_t* mask, int n) {
    if (!mask) {
        // 覆盖率恒 255 时 blendPremultiplied 退化成 overPremultiplied。
        // 必须显式分成两条：混在一起写会让 cov 变成运行期值，编译器再也没法把
        // "cov==255" 常量传播掉 —— 实测由此从 0.30 ms 退化到 0.81 ms（640x480）。
        // 源全透明的像素直接不写：图层缓存里大部分像素是空的，这个跳过很值钱。
        for (int i = 0; i < n; ++i) {
            const uint32_t s = src[i];
            if ((s >> 24) == 0) continue;
            dst[i] = overPremultiplied(dst[i], s);
        }
        return;
    }
    for (int i = 0; i < n; ++i) {
        const uint32_t s = src[i];
        if ((s >> 24) == 0) continue;
        const uint32_t cov = mask[i];
        if (cov == 0) continue;
        dst[i] = blendPremultiplied(dst[i], s, cov);
    }
}

#if defined(NUI_USE_X86_SIMD)

// 调制：out[i] = cov[i] * m0[i] * m1[i] * ... （逐层 /255 精确截断）
//
// 每层的除法用恒等式 (p + 1 + (p>>8)) >> 8 == p/255（p = a*m ≤ 65025 时精确）。
// 32 位车道做：8 像素一次，向量里只多两条指令（vpmulld + 两次移位一次加）。
__attribute__((target("avx2"))) inline void modulateAvx2(uint8_t* out, const uint8_t* cov,
                                                        const uint8_t* const* masks, int maskCount, int n) {
    const __m256i one = _mm256_set1_epi32(1);
    int i = 0;
    for (; i + 8 <= n; i += 8) {
        __m256i c = _mm256_cvtepu8_epi32(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(cov + i)));
        for (int m = 0; m < maskCount; ++m) {
            if (!masks[m]) continue;
            const __m256i mv = _mm256_cvtepu8_epi32(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(masks[m] + i)));
            const __m256i p = _mm256_mullo_epi32(c, mv);
            c = _mm256_srli_epi32(_mm256_add_epi32(_mm256_add_epi32(p, one), _mm256_srli_epi32(p, 8)), 8);
        }
        const __m128i lo = _mm256_castsi256_si128(c);
        const __m128i hi = _mm256_extracti128_si256(c, 1);
        const __m128i p16 = _mm_packus_epi32(lo, hi);
        _mm_storel_epi64(reinterpret_cast<__m128i*>(out + i), _mm_packus_epi16(p16, p16));
    }
    for (; i < n; ++i) {
        uint32_t a = cov[i];
        for (int m = 0; m < maskCount; ++m) {
            if (masks[m]) a = (a * masks[m][i]) / 255u;
        }
        out[i] = static_cast<uint8_t>(a);
    }
}

__attribute__((target("avx512f,avx512bw"))) inline void modulateAvx512(uint8_t* out, const uint8_t* cov,
                                                                      const uint8_t* const* masks, int maskCount,
                                                                      int n) {
    const __m512i one = _mm512_set1_epi32(1);
    int i = 0;
    for (; i + 16 <= n; i += 16) {
        __m512i c = _mm512_cvtepu8_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(cov + i)));
        for (int m = 0; m < maskCount; ++m) {
            if (!masks[m]) continue;
            const __m512i mv = _mm512_cvtepu8_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(masks[m] + i)));
            const __m512i p = _mm512_mullo_epi32(c, mv);
            c = _mm512_srli_epi32(_mm512_add_epi32(_mm512_add_epi32(p, one), _mm512_srli_epi32(p, 8)), 8);
        }
        _mm_storeu_si128(reinterpret_cast<__m128i*>(out + i), _mm512_cvtepi32_epi8(c));
    }
    for (; i < n; ++i) {
        uint32_t a = cov[i];
        for (int m = 0; m < maskCount; ++m) {
            if (masks[m]) a = (a * masks[m][i]) / 255u;
        }
        out[i] = static_cast<uint8_t>(a);
    }
}

// 分块：先调制到栈上小缓冲，再交给已有的混合内核。
// 为什么不把调制直接写进混合循环：那样混合内核的 4 个分支（不透明/半透明 × AVX2/AVX-512）
// 都要各改一遍，而缓冲只有 256 字节、常驻 L1，往返成本可以忽略。
constexpr int kLayeredChunk = 256;

__attribute__((target("avx2"))) void blendMaskLayeredAvx2(uint32_t* dst, const uint8_t* cov,
                                                          const uint8_t* const* masks, int maskCount, int n,
                                                          uint32_t srgb) {
    alignas(32) uint8_t tmp[kLayeredChunk];
    for (int i = 0; i < n; i += kLayeredChunk) {
        const int cnt = (n - i < kLayeredChunk) ? (n - i) : kLayeredChunk;
        const uint8_t* shifted[4] = {nullptr, nullptr, nullptr, nullptr};
        for (int m = 0; m < maskCount; ++m) shifted[m] = masks[m] ? masks[m] + i : nullptr;
        modulateAvx2(tmp, cov + i, shifted, maskCount, cnt);
        blendMaskAvx2(dst + i, tmp, cnt, srgb);
    }
}

__attribute__((target("avx512f,avx512bw"))) void blendMaskLayeredAvx512(uint32_t* dst, const uint8_t* cov,
                                                                        const uint8_t* const* masks, int maskCount,
                                                                        int n, uint32_t srgb) {
    alignas(64) uint8_t tmp[kLayeredChunk];
    for (int i = 0; i < n; i += kLayeredChunk) {
        const int cnt = (n - i < kLayeredChunk) ? (n - i) : kLayeredChunk;
        const uint8_t* shifted[4] = {nullptr, nullptr, nullptr, nullptr};
        for (int m = 0; m < maskCount; ++m) shifted[m] = masks[m] ? masks[m] + i : nullptr;
        modulateAvx512(tmp, cov + i, shifted, maskCount, cnt);
        blendMaskAvx512(dst + i, tmp, cnt, srgb);
    }
}

// ------------------------------------------------- 逐像素源色的 over（图层/图像 blit）
//
// 两条分支必须分开算再按 lane 选：
//   sa == 255 : out = (src*cov + dst*(255-cov)) / 255               —— 每通道一次除法
//   sa != 255 : a = sa*cov/255; out = src*cov/255 + dst*(255-a)/255 —— 每通道三次除法
// 数学上不等价（截断次数不同），合并成一条会差 1，所以只能各算一遍再 blendv。
// 两者共同点：cov==0 与 a==0 都自动退化成"保持 dst"，不需要额外特判。

__attribute__((target("avx2"))) void blendSrcAvx2(uint32_t* dst, const uint32_t* src, const uint8_t* mask, int n) {
#define NUI_BDIV256(v) _mm256_srli_epi32(_mm256_mullo_epi32((v), magic), 23)
    const __m256i v255 = _mm256_set1_epi32(255);
    const __m256i magic = _mm256_set1_epi32(0x8081);
    int i = 0;
    for (; i + 8 <= n; i += 8) {
        const __m256i s = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(src + i));
        const __m256i d = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(dst + i));
        const __m256i cov = mask ? _mm256_cvtepu8_epi32(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(mask + i)))
                                 : v255;
        const __m256i sr = _mm256_and_si256(_mm256_srli_epi32(s, 16), v255);
        const __m256i sg = _mm256_and_si256(_mm256_srli_epi32(s, 8), v255);
        const __m256i sb = _mm256_and_si256(s, v255);
        const __m256i sa = _mm256_srli_epi32(s, 24);

        // 分支 A：sa == 255
        const __m256i iaA = _mm256_sub_epi32(v255, cov);
#define NUI_BSRA(srcch, dstch, resvar)                                                     \
    const __m256i resvar =                                                                 \
        NUI_BDIV256(_mm256_add_epi32(_mm256_mullo_epi32(srcch, cov), _mm256_mullo_epi32(dstch, iaA)))
        NUI_BSRA(sr, _mm256_and_si256(_mm256_srli_epi32(d, 16), v255), ra);
        NUI_BSRA(sg, _mm256_and_si256(_mm256_srli_epi32(d, 8), v255), ga);
        NUI_BSRA(sb, _mm256_and_si256(d, v255), ba);
        NUI_BSRA(v255, _mm256_srli_epi32(d, 24), aa);
#undef NUI_BSRA

        // 分支 B：sa != 255
        const __m256i aB = NUI_BDIV256(_mm256_mullo_epi32(sa, cov));
        const __m256i iaB = _mm256_sub_epi32(v255, aB);
        const __m256i rb = _mm256_add_epi32(
            NUI_BDIV256(_mm256_mullo_epi32(sr, cov)),
            NUI_BDIV256(_mm256_mullo_epi32(_mm256_and_si256(_mm256_srli_epi32(d, 16), v255), iaB)));
        const __m256i gb = _mm256_add_epi32(
            NUI_BDIV256(_mm256_mullo_epi32(sg, cov)),
            NUI_BDIV256(_mm256_mullo_epi32(_mm256_and_si256(_mm256_srli_epi32(d, 8), v255), iaB)));
        const __m256i bb = _mm256_add_epi32(
            NUI_BDIV256(_mm256_mullo_epi32(sb, cov)),
            NUI_BDIV256(_mm256_mullo_epi32(_mm256_and_si256(d, v255), iaB)));
        const __m256i ab =
            _mm256_add_epi32(aB, NUI_BDIV256(_mm256_mullo_epi32(_mm256_srli_epi32(d, 24), iaB)));

        const __m256i useA = _mm256_cmpeq_epi32(sa, v255);
        // clamp 到 255：预乘输入下 src + dst*(255-a)/255 天然 ≤ 255，但 surface.h 对
        // 非预乘输入有 min(255) 兜底，这里必须一致；否则 8 位拼包时溢出的高位会串进
        // 相邻通道（实测非预乘源 maxd 达 244）。min 对合法预乘数据是零成本恒等。
        const __m256i r = _mm256_min_epu32(_mm256_blendv_epi8(rb, ra, useA), v255);
        const __m256i g = _mm256_min_epu32(_mm256_blendv_epi8(gb, ga, useA), v255);
        const __m256i b = _mm256_min_epu32(_mm256_blendv_epi8(bb, ba, useA), v255);
        const __m256i a = _mm256_min_epu32(_mm256_blendv_epi8(ab, aa, useA), v255);
        const __m256i res = _mm256_or_si256(
            _mm256_or_si256(_mm256_slli_epi32(a, 24), _mm256_slli_epi32(r, 16)),
            _mm256_or_si256(_mm256_slli_epi32(g, 8), b));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst + i), res);
    }
    for (; i < n; ++i) {
        const uint32_t cov = mask ? mask[i] : 255u;
        if (cov == 0) continue;
        dst[i] = blendPremultiplied(dst[i], src[i], cov);
    }
#undef NUI_BDIV256
}

__attribute__((target("avx512f,avx512bw"))) void blendSrcAvx512(uint32_t* dst, const uint32_t* src,
                                                               const uint8_t* mask, int n) {
#define NUI_BDIV512(v) _mm512_srli_epi32(_mm512_mullo_epi32((v), magic), 23)
    const __m512i v255 = _mm512_set1_epi32(255);
    const __m512i magic = _mm512_set1_epi32(0x8081);
    int i = 0;
    for (; i + 16 <= n; i += 16) {
        const __m512i s = _mm512_loadu_si512(reinterpret_cast<const void*>(src + i));
        const __m512i d = _mm512_loadu_si512(reinterpret_cast<const void*>(dst + i));
        const __m512i cov =
            mask ? _mm512_cvtepu8_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(mask + i))) : v255;
        const __m512i sr = _mm512_and_si512(_mm512_srli_epi32(s, 16), v255);
        const __m512i sg = _mm512_and_si512(_mm512_srli_epi32(s, 8), v255);
        const __m512i sb = _mm512_and_si512(s, v255);
        const __m512i sa = _mm512_srli_epi32(s, 24);

        const __m512i iaA = _mm512_sub_epi32(v255, cov);
#define NUI_BSRA16(srcch, dstch, resvar)                                                   \
    const __m512i resvar =                                                                 \
        NUI_BDIV512(_mm512_add_epi32(_mm512_mullo_epi32(srcch, cov), _mm512_mullo_epi32(dstch, iaA)))
        NUI_BSRA16(sr, _mm512_and_si512(_mm512_srli_epi32(d, 16), v255), ra);
        NUI_BSRA16(sg, _mm512_and_si512(_mm512_srli_epi32(d, 8), v255), ga);
        NUI_BSRA16(sb, _mm512_and_si512(d, v255), ba);
        NUI_BSRA16(v255, _mm512_srli_epi32(d, 24), aa);
#undef NUI_BSRA16

        const __m512i aB = NUI_BDIV512(_mm512_mullo_epi32(sa, cov));
        const __m512i iaB = _mm512_sub_epi32(v255, aB);
        const __m512i rb = _mm512_add_epi32(
            NUI_BDIV512(_mm512_mullo_epi32(sr, cov)),
            NUI_BDIV512(_mm512_mullo_epi32(_mm512_and_si512(_mm512_srli_epi32(d, 16), v255), iaB)));
        const __m512i gb = _mm512_add_epi32(
            NUI_BDIV512(_mm512_mullo_epi32(sg, cov)),
            NUI_BDIV512(_mm512_mullo_epi32(_mm512_and_si512(_mm512_srli_epi32(d, 8), v255), iaB)));
        const __m512i bb = _mm512_add_epi32(
            NUI_BDIV512(_mm512_mullo_epi32(sb, cov)),
            NUI_BDIV512(_mm512_mullo_epi32(_mm512_and_si512(d, v255), iaB)));
        const __m512i ab =
            _mm512_add_epi32(aB, NUI_BDIV512(_mm512_mullo_epi32(_mm512_srli_epi32(d, 24), iaB)));

        const __mmask16 useA = _mm512_cmpeq_epi32_mask(sa, v255);
        const __m512i r = _mm512_min_epu32(_mm512_mask_blend_epi32(useA, rb, ra), v255);
        const __m512i g = _mm512_min_epu32(_mm512_mask_blend_epi32(useA, gb, ga), v255);
        const __m512i b = _mm512_min_epu32(_mm512_mask_blend_epi32(useA, bb, ba), v255);
        const __m512i a = _mm512_min_epu32(_mm512_mask_blend_epi32(useA, ab, aa), v255);
        const __m512i res = _mm512_or_si512(
            _mm512_or_si512(_mm512_slli_epi32(a, 24), _mm512_slli_epi32(r, 16)),
            _mm512_or_si512(_mm512_slli_epi32(g, 8), b));
        _mm512_storeu_si512(reinterpret_cast<void*>(dst + i), res);
    }
    for (; i < n; ++i) {
        const uint32_t cov = mask ? mask[i] : 255u;
        if (cov == 0) continue;
        dst[i] = blendPremultiplied(dst[i], src[i], cov);
    }
#undef NUI_BDIV512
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
    case Level::Sse2: compositeSse2(dst, src, 16, 137u); break;
    default: return true;
    }
    bool ok = true;
    for (int i = 0; i < 16; ++i) {
        if (dst[i] != compositeOne(kSelfDst[i], kSelfSrc[i], 137u)) {
            std::fprintf(stderr, "[verifyLevel] %s composite 第 %d 个探针不等: src=%08X dst=%08X got=%08X want=%08X\n",
                         levelName(lv), i, kSelfSrc[i], kSelfDst[i], dst[i],
                         compositeOne(kSelfDst[i], kSelfSrc[i], 137u));
            ok = false;
        }
    }
    if (!ok) return false;
    // 常量色填充内核：三个边界（半透明 / 全不透明 / 全透明）各跑一遍
    const uint32_t probes[3] = {0x80FF7F3Fu, 0xFFFFFFFFu, 0x00000000u};
    for (uint32_t pr : probes) {
        std::memcpy(dst, kSelfDst, sizeof kSelfDst);
        switch (lv) {
        case Level::Avx512: fillAvx512(dst, 16, pr); break;
        case Level::Avx2: fillAvx2(dst, 16, pr); break;
        case Level::Sse2: fillSse2(dst, 16, pr); break;
        default: fillScalar(dst, 16, pr); break;
        }
        for (int i = 0; i < 16; ++i) {
            if (dst[i] != overRef(kSelfDst[i], pr)) return false;
        }
    }

    // 覆盖率遮罩行：两个分支都得验（sa==255 是"先加后除"，sa<255 是"先除后加"，
    // 取整位置不同，互相不能替代）。覆盖率用 0/1/37/128/254/255 把边界压满。
    // 只有 AVX2 / AVX-512 有内核，别的档位不比（比就是拿没动过的缓冲当结果）。
    if (lv == Level::Avx2 || lv == Level::Avx512) {
        const uint32_t colors[4] = {0x5A000000u, 0xFFFFFFFFu, 0x00123456u, 0xC0336699u};
        uint8_t covs[64];
        for (int i = 0; i < 64; ++i) {
            const int k = i % 12;
            covs[i] = static_cast<uint8_t>(k == 0 ? 0 : k == 1 ? 1 : k == 2 ? 37 : k == 3 ? 128 : k == 4 ? 254
                                                 : k == 5 ? 255
                                                          : (i * 37) & 0xFF);
        }
        // 单独开 64 项的缓冲：上面那组自检向量只有 16 项，写满 64 项会越界
        uint32_t mbuf[64];
        uint32_t mwant[64];
        for (uint32_t pr : colors) {
            for (int i = 0; i < 64; ++i) mbuf[i] = kSelfDst[i % 16];
            std::memcpy(mwant, mbuf, sizeof mbuf);
            blendMaskScalar(mwant, covs, 64, pr);
            switch (lv) {
            case Level::Avx512: blendMaskAvx512(mbuf, covs, 64, pr); break;
            case Level::Avx2: blendMaskAvx2(mbuf, covs, 64, pr); break;
            default: break;  // SSE2 档没有遮罩行内核，标量即参考
            }
            for (int i = 0; i < 64; ++i) {
                if (mbuf[i] != mwant[i]) {
                    std::fprintf(stderr,
                                 "[verifyLevel] %s blendMask col=%08X cov=%d 第 %d 像素不等: got=%08X want=%08X\n",
                                 levelName(lv), pr, static_cast<int>(covs[i]), i, mbuf[i], mwant[i]);
                    return false;
                }
            }
        }
    }

    // 渐变行：造一张 alpha 阶梯（合法预乘）的 LUT，线性 / 径向各跑一遍，
    // 直写 / over 两种落点都比。t 会跑出 [0,1]，正好把两端的夹取也覆盖上。
    // 只有 AVX2 / AVX-512 有渐变内核，别的档位不用比（比就是拿没动过的缓冲当结果）。
    if (lv != Level::Avx2 && lv != Level::Avx512) return true;
    uint32_t lut[256];
    for (int i = 0; i < 256; ++i) {
        const uint32_t a = static_cast<uint32_t>(i);
        lut[i] = (a << 24) | (((a * 200u) / 255u) << 16) | (((a * 77u) / 255u) << 8) | ((a * 251u) / 255u);
    }
    GradRow lin;
    lin.ox = 1.5f;
    lin.oy = -0.75f;
    lin.dx = 3.7f;
    lin.dy = -2.3f;
    lin.cy = 12.5f;
    lin.len2 = lin.dx * lin.dx + lin.dy * lin.dy;
    GradRow rad;
    rad.radial = true;
    rad.ox = 30.5f;
    rad.oy = 20.5f;
    rad.cy = 40.25f;
    rad.len2 = 17.3f;
    const GradRow* geoms[2] = {&lin, &rad};
    uint32_t got[64], want[64];
    for (const GradRow* gp : geoms) {
        for (int over = 0; over < 2; ++over) {
            for (int i = 0; i < 64; ++i) want[i] = kSelfDst[i % 16];
            std::memcpy(got, want, sizeof got);
            gradRowScalar(want, 0, 64, *gp, lut, over != 0);
            switch (lv) {
            case Level::Avx512: gradRowAvx512(got, 0, 64, *gp, lut, over != 0); break;
            case Level::Avx2: gradRowAvx2(got, 0, 64, *gp, lut, over != 0); break;
            default: break;  // SSE2 档没有渐变内核（见 gradRow 的注释），标量即参考
            }
            for (int i = 0; i < 64; ++i) {
                if (got[i] != want[i]) {
                    std::fprintf(stderr,
                                 "[verifyLevel] %s grad %s over=%d 第 %d 像素不等: got=%08X want=%08X\n",
                                 levelName(lv), gp->radial ? "radial" : "linear", over, i, got[i], want[i]);
                    return false;
                }
            }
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

Level activeLevel() { return checkedLevel(); }

void compositePremulRow(uint32_t* dst, const uint32_t* src, int n, uint32_t a) {
    if (n <= 0 || a == 0) return;
    switch (checkedLevel()) {
#ifdef NUI_USE_X86_SIMD
    case Level::Avx512: compositeAvx512(dst, src, n, a); return;
    case Level::Avx2: compositeAvx2(dst, src, n, a); return;
    case Level::Sse2: compositeSse2(dst, src, n, a); return;
#endif
    default: break;
    }
    compositeScalar(dst, src, n, a);
}

void fillRowPremul(uint32_t* dst, int n, uint32_t srgb) {
    if (n <= 0) return;
    // 源 alpha 为 0 时 over 是严格的 no-op（哪怕通道非 0 这种非法预乘也不许写目标），
    // 提前返回能同时挡住非法输入和整块透明蒙层。
    if ((srgb >> 24) == 0) return;
    switch (checkedLevel()) {
#ifdef NUI_USE_X86_SIMD
    case Level::Avx512: fillAvx512(dst, n, srgb); return;
    case Level::Avx2: fillAvx2(dst, n, srgb); return;
    case Level::Sse2: fillSse2(dst, n, srgb); return;
#endif
    default: break;
    }
    fillScalar(dst, n, srgb);
}

void blendMaskRow(uint32_t* dst, const uint8_t* cov, int n, uint32_t srgb) {
    if (n <= 0 || !cov) return;
    switch (checkedLevel()) {
#ifdef NUI_USE_X86_SIMD
    case Level::Avx512: blendMaskAvx512(dst, cov, n, srgb); return;
    case Level::Avx2: blendMaskAvx2(dst, cov, n, srgb); return;
#endif
    // SSE2 档没有内核：缺 pmulld（32 位 lane 乘法），用 16 位 lane 又过不了
    // "一个 u16 里塞两个通道" 的进位问题，硬做反而更慢，留在标量。
    default: break;
    }
    blendMaskScalar(dst, cov, n, srgb);
}

void blendMaskRowLayered(uint32_t* dst, const uint8_t* cov, const uint8_t* const* masks, int maskCount, int n,
                         uint32_t srgb) {
    if (n <= 0 || !cov) return;
    if (!masks || maskCount <= 0) {
        blendMaskRow(dst, cov, n, srgb);
        return;
    }
    switch (checkedLevel()) {
#ifdef NUI_USE_X86_SIMD
    case Level::Avx512: blendMaskLayeredAvx512(dst, cov, masks, maskCount, n, srgb); return;
    case Level::Avx2: blendMaskLayeredAvx2(dst, cov, masks, maskCount, n, srgb); return;
#endif
    // SSE2 / 标量档：混合本身就没有 AVX2 内核，调制向量化省下的那点不够抵消
    // 一次缓冲往返，直接走标量参考（结果逐位相同）。
    default: break;
    }
    blendMaskLayeredScalar(dst, cov, masks, maskCount, n, srgb);
}

void blendSrcRow(uint32_t* dst, const uint32_t* src, const uint8_t* mask, int n) {
    if (n <= 0 || !src) return;
    switch (checkedLevel()) {
#ifdef NUI_USE_X86_SIMD
    case Level::Avx512: blendSrcAvx512(dst, src, mask, n); return;
    case Level::Avx2: blendSrcAvx2(dst, src, mask, n); return;
#endif
    // SSE2 档没有 pmulld：这条算式每通道要 3~4 次 32 位乘法，16 位 lane 塞不下
    // （通道间会进位），硬做反而更慢，留在标量。
    default: break;
    }
    blendSrcScalar(dst, src, mask, n);
}

void gradRow(uint32_t* dst, int x0, int n, const GradRow& p, const uint32_t* lut, bool over) {
    if (n <= 0 || !lut) return;
    switch (checkedLevel()) {
#ifdef NUI_USE_X86_SIMD
    case Level::Avx512: gradRowAvx512(dst, x0, n, p, lut, over); return;
    case Level::Avx2: gradRowAvx2(dst, x0, n, p, lut, over); return;
    // SSE2 档**故意**没有内核：这一档没有 gather，索引算出来还得逐像素标量查表，
    // 实测两条实现都比纯标量慢（一次是 _mm_setr_epi32 展开成移位串，一次是
    // 4 次 4 字节写 + 16 字节读的存储转发停顿）。没有 gather 的架构上这活儿做不划算。
#endif
    default: break;
    }
    gradRowScalar(dst, x0, n, p, lut, over);
}

namespace {

bool mask255RunScalar(const uint8_t* m, int n, int& pos, int& s, int& e) {
    int i = pos;
    while (i < n && m[i] != 255u) ++i;
    if (i >= n) {
        pos = n;
        return false;
    }
    s = i;
    while (i < n && m[i] == 255u) ++i;
    e = i;
    pos = i;
    return true;
}

#ifdef NUI_USE_X86_SIMD

__attribute__((target("avx2"))) bool mask255RunAvx2(const uint8_t* m, int n, int& pos, int& s, int& e) {
    const __m256i v255 = _mm256_set1_epi8(static_cast<char>(0xFF));
    int i = pos;
    // 整块 32 字节里一个 255 都没有 → 直接跳过（圆角遮罩的"全是 0"外圈走这条）
    while (i + 32 <= n) {
        const __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(m + i));
        if (_mm256_movemask_epi8(_mm256_cmpeq_epi8(v, v255)) != 0) break;
        i += 32;
    }
    while (i < n && m[i] != 255u) ++i;
    if (i >= n) {
        pos = n;
        return false;
    }
    s = i;
    while (i + 32 <= n) {
        const __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(m + i));
        const unsigned mk = static_cast<unsigned>(_mm256_movemask_epi8(_mm256_cmpeq_epi8(v, v255)));
        if (mk == 0xFFFFFFFFu) {
            i += 32;
            continue;
        }
        i += __builtin_ctz(~mk);  // 段尾就藏在第一个"不是 255"的位
        e = i;
        pos = i;
        return true;
    }
    while (i < n && m[i] == 255u) ++i;
    e = i;
    pos = i;
    return true;
}

#endif // NUI_USE_X86_SIMD

} // namespace

bool mask255Run(const uint8_t* m, int n, int& pos, int& s, int& e) {
    if (!m || pos >= n || n <= 0) return false;
#ifdef NUI_USE_X86_SIMD
    switch (checkedLevel()) {
    case Level::Avx512:
    case Level::Avx2: return mask255RunAvx2(m, n, pos, s, e);  // 纯字节比较，两档同一份实现
    default: break;
    }
#endif
    return mask255RunScalar(m, n, pos, s, e);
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

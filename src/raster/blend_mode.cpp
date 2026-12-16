// NakedUI 内核 - 混合模式合成数学（C2）
//
// 公式（W3C Compositing and Blending Level 1，"source-over + separable blend"）：
//   as = src.a/255, ab = dst.a/255
//   Cs = src/as, Cb = dst/ab                     （直通色；alpha 为 0 时该侧记 0）
//   Co = as(1-ab)·Cs + as·ab·B(Cb,Cs) + (1-as)·ab·Cb   （**已经是预乘量**，不要再乘 ao）
//   ao = as + ab - as·ab
//
// 三项的含义（这不是化简出来的，是必须都有的）：
//   ① as(1-ab)Cs  —— 底是透明的地方，源原地留下（否则混合模式会把透明底涂黑）；
//   ② as·ab·B    —— 底和源都盖住的地方，按混合函数 B 混；
//   ③ (1-as)ab·Cb —— 源没盖住的地方，底原样保留。
// SourceOver 时 B(Cb,Cs)=Cs，①②③ 合并即普通的 over，所以这套式子对 SourceOver 也成立。
//
// ================= 为什么正常路径不直接用上面那个式子 =================
// 上式要先反预乘（Cs = src/as）。这是每通道一次运行期除法，实测每像素 3 次 idiv
// 约 6.3 ns/px（4K 单线程 Multiply 全屏 53 ms），换成倒数表也只降到 6.3 —— 因为
// 查表本身也一样贵（3 次相关加载）。
//
// UI 里 99% 的合成发生在**不透明底**上（窗口表面 alpha=255）。此时 ab=1，式子塌成
//   Co = [as·B(Cb,Cs) + (1-as)·Cb]，且 Cb = dst 本身就是直通色。
// 再把 as·Cs = 255·sc（sc 是源的反预乘前的分量）代进去，B 里的 Cs 全部消掉：
//   Multiply : as·B = Cb·(sc + 255 - sa)/255
//   Screen   : as·B = 255·sa - (255-Cb)(sa-sc)/255
//   Add      : as·B = min(255·sa, sa·Cb + 255·sc)
//   Darken   : Cs<=Cb ⟺ 255·sc <= sa·Cb
//   Lighten  : 同上取反
//   Difference: 两个分支都能化成 sc / Cb 的整数式
//   Overlay/HardLight: 2·Cb·Cs·as/255 = 2·Cb·sc（下支），另一支同理
// 于是**一次除法、一次反预乘都不需要**，只剩 mul/shift。非不透明底（离屏层、组透明
// 内部）才走原始通用式子，那种情况本来就少。
//
// 每个模式的运算都在 uint32 里完成，上界 < 2^18，不存在溢出。
#include "raster/blend_mode.h"

#include "nakedui/graphics/surface.h"
#include "raster/blend_mode_simd.h"
#include "raster/simd.h"

#include <algorithm>
#include <cmath>

namespace nui {

namespace {

// 通用式子（非不透明底）用的 255/x 定点倒数表（1 KB）。
struct RecipTable {
    uint32_t r[256];
    constexpr RecipTable() : r() {
        for (int a = 1; a < 256; ++a) r[a] = (255u * 65536u + static_cast<uint32_t>(a) / 2u) / static_cast<uint32_t>(a);
    }
};
constexpr RecipTable kRecip{};

inline uint32_t div255(uint32_t v) { return v / 255u; }

inline uint32_t div65025(uint32_t v) { return (v + 32512u) / 65025u; }

inline uint32_t unmul(uint32_t c, uint32_t a) {
    if (a == 255u) return c;
    if (a == 0u) return 0u;
    return (c * kRecip.r[a]) >> 16;
}

// 单个通道的直通混合函数（测试与文档用；内核走下面的模板，避免热循环里带 switch）
inline uint32_t channelB(BlendMode mode, uint32_t cb, uint32_t cs) {
    switch (mode) {
        case BlendMode::Multiply: return div255(cb * cs + 127u);
        case BlendMode::Screen: return 255u - div255((255u - cb) * (255u - cs) + 127u);
        case BlendMode::Overlay:
            return cb <= 127u ? div255(2u * cb * cs + 127u)
                              : 255u - div255(2u * (255u - cb) * (255u - cs) + 127u);
        case BlendMode::HardLight:
            return cs <= 127u ? div255(2u * cb * cs + 127u)
                              : 255u - div255(2u * (255u - cb) * (255u - cs) + 127u);
        case BlendMode::Darken: return std::min(cb, cs);
        case BlendMode::Lighten: return std::max(cb, cs);
        case BlendMode::Add: return std::min(255u, cb + cs);
        case BlendMode::Difference: return cb > cs ? cb - cs : cs - cb;
        case BlendMode::ColorDodge:
            return cs >= 255u ? 255u : std::min(255u, (cb * 255u + (254u - cs) / 2u) / (255u - cs));
        case BlendMode::ColorBurn:
            return cs == 0u ? 0u : 255u - std::min(255u, ((255u - cb) * 255u + cs / 2u) / cs);
        case BlendMode::SoftLight: {
            const float b = cb / 255.f, s = cs / 255.f;
            const float d = b <= .25f ? ((16.f*b-12.f)*b+4.f)*b : std::sqrt(b);
            const float v = s <= .5f ? b - (1.f-2.f*s)*b*(1.f-b) : b + (2.f*s-1.f)*(d-b);
            return static_cast<uint32_t>(std::clamp(std::lround(v*255.f), 0l, 255l));
        }
        case BlendMode::Exclusion:
            return std::clamp<int>(static_cast<int>(cb + cs) - static_cast<int>((2u*cb*cs + 127u)/255u), 0, 255);
        case BlendMode::Hue: case BlendMode::Saturation: case BlendMode::Color: case BlendMode::Luminosity:
            break;
        case BlendMode::SourceOver: break;
    }
    return cs;
}

struct RgbF { float r, g, b; };
float lum(RgbF c) { return .3f*c.r + .59f*c.g + .11f*c.b; }
float sat(RgbF c) {
    return std::max({c.r,c.g,c.b}) - std::min({c.r,c.g,c.b});
}
RgbF setLum(RgbF c, float l) {
    const float delta = l-lum(c);
    c.r+=delta; c.g+=delta; c.b+=delta;
    const float lo=std::min({c.r,c.g,c.b}), hi=std::max({c.r,c.g,c.b});
    const float k=lo<0 ? l/(l-lo) : hi>1 ? (1-l)/(hi-l) : 1;
    return {l+(c.r-l)*k,l+(c.g-l)*k,l+(c.b-l)*k};
}
RgbF setSat(RgbF c, float s) {
    const float range = sat(c);
    if (range==0) return {};
    const float low = std::min({c.r,c.g,c.b});
    const float k = s/range;
    return {(c.r-low)*k,(c.g-low)*k,(c.b-low)*k};
}
RgbF nonSeparable(BlendMode m,RgbF cb,RgbF cs) {
    if(m==BlendMode::Color) return setLum(cs,lum(cb));
    if(m==BlendMode::Luminosity) return setLum(cb,lum(cs));
    if(m==BlendMode::Saturation) return setLum(setSat(cb,sat(cs)),lum(cb));
    return setLum(setSat(cs,sat(cb)),lum(cb));
}

// 不透明底（ab = 1）：直接给出**预乘输出分量**（此时 ao = 255，预乘即直通）
inline uint32_t channelOpaque(BlendMode mode, uint32_t cb, uint32_t sc, uint32_t sa) {
    const uint32_t inv = 255u - sa;  // 源没盖住的部分
    switch (mode) {
        case BlendMode::Multiply:
            // Cb·(sc + 255 - sa)/255
            return div255(cb * (sc + inv));
        case BlendMode::Screen:
            // 255·sa + inv·Cb - (255-Cb)(sa-sc)，整体 /255
            return div255(255u * sa + inv * cb - (255u - cb) * (sa - sc));
        case BlendMode::Add: {
            const uint32_t srcPart = std::min(255u * sa, sa * cb + 255u * sc);
            return div255(srcPart + inv * cb);
        }
        case BlendMode::Darken:
            // Cs <= Cb  ⟺  255·sc <= sa·Cb
            return (255u * sc <= sa * cb) ? div255(255u * sc + inv * cb) : cb;
        case BlendMode::Lighten:
            return (255u * sc >= sa * cb) ? div255(255u * sc + inv * cb) : cb;
        case BlendMode::Difference:
            return (255u * sc >= sa * cb) ? div255(255u * (sc + cb) - 2u * sa * cb) : (cb - sc);
        case BlendMode::Overlay:
            // 分界看 Cb（已经是不透明底，就是直通值）
            return cb <= 127u ? div255(2u * cb * sc + inv * cb)
                              : div255(255u * sa - 2u * (255u - cb) * (sa - sc) + inv * cb);
        case BlendMode::HardLight:
            // 分界看 Cs：Cs <= 127 ⟺ 255·sc <= 127·sa
            return (255u * sc <= 127u * sa) ? div255(2u * cb * sc + inv * cb)
                                            : div255(255u * sa - 2u * (255u - cb) * (sa - sc) + inv * cb);
        default: break; // PDF modes use the straight-color branch in blendOne.
    }
    return div255(255u * sc + inv * cb);
}

// 一个像素。模板参数让 8 个模式的 switch 在行循环外就被折叠掉。
template <BlendMode M>
inline uint32_t blendOne(uint32_t dst, uint32_t src) {
    const uint32_t sa = (src >> 24) & 0xFFu;
    if (sa == 0u) return dst;
    const uint32_t da = (dst >> 24) & 0xFFu;
    if constexpr (M >= BlendMode::ColorDodge) {
        if (!da) return src;
        auto straight = [](uint32_t p, uint32_t a) -> RgbF {
            return {float((p>>16)&255)/a,float((p>>8)&255)/a,float(p&255)/a};
        };
        auto byte = [](float v) { return uint32_t(std::clamp(std::lround(v*255),0l,255l)); };
        auto base=straight(dst,da), source=straight(src,sa);
        RgbF mixed;
        if constexpr (M >= BlendMode::Hue) mixed=nonSeparable(M,base,source);
        else {
            auto value = [&](float b,float s) { return channelB(M,byte(b),byte(s))/255.f; };
            mixed={value(base.r,source.r),value(base.g,source.g),value(base.b,source.b)};
        }
        const auto alpha=(sa*255+da*(255-sa)+127)/255;
        auto compose=[&](int shift,float value) {
            unsigned sc=(src>>shift)&255, dc=(dst>>shift)&255;
            unsigned c=div65025(255*(sc*(255-da)+dc*(255-sa))+sa*da*byte(value));
            return std::min(c,alpha)<<shift;
        };
        return (alpha<<24)|compose(16,mixed.r)|compose(8,mixed.g)|compose(0,mixed.b);
    }
    if (da == 255u) {
        const uint32_t r = channelOpaque(M, dst & 0xFFu, src & 0xFFu, sa);
        const uint32_t g = channelOpaque(M, (dst >> 8) & 0xFFu, (src >> 8) & 0xFFu, sa);
        const uint32_t b = channelOpaque(M, (dst >> 16) & 0xFFu, (src >> 16) & 0xFFu, sa);
        return 0xFF000000u | (b << 16) | (g << 8) | r;
    }

    // 半透明底：原始通用式子（含反预乘）
    const uint32_t outA = sa + da - div255(sa * da);
    if (outA == 0u) return 0u;
    uint32_t ch[3];
    for (int i = 0; i < 3; ++i) {
        const uint32_t sc = (src >> (8 * i)) & 0xFFu;
        const uint32_t dc = (dst >> (8 * i)) & 0xFFu;
        const uint32_t Cs = unmul(sc, sa);
        const uint32_t Cb = unmul(dc, da);
        uint32_t B = channelB(M, Cb, Cs);
        ch[i] = div65025(sa * (255u - da) * Cs + sa * da * B + (255u - sa) * da * Cb);
    }
    return (outA << 24) | (ch[2] << 16) | (ch[1] << 8) | ch[0];
}

template <BlendMode M>
void rowKernel(uint32_t* dst, const uint32_t* src, int n) {
    for (int x = 0; x < n; ++x) dst[x] = blendOne<M>(dst[x], src[x]);
}

} // namespace

uint32_t blendChannelSrgb(BlendMode mode, uint32_t cb, uint32_t cs) { return channelB(mode, cb, cs); }

uint32_t blendPremulMode(BlendMode mode, uint32_t dst, uint32_t src) {
    switch (mode) {
        case BlendMode::SourceOver: return blendPremultiplied(dst, src, 255u);
        case BlendMode::Multiply: return blendOne<BlendMode::Multiply>(dst, src);
        case BlendMode::Screen: return blendOne<BlendMode::Screen>(dst, src);
        case BlendMode::Overlay: return blendOne<BlendMode::Overlay>(dst, src);
        case BlendMode::HardLight: return blendOne<BlendMode::HardLight>(dst, src);
        case BlendMode::Darken: return blendOne<BlendMode::Darken>(dst, src);
        case BlendMode::Lighten: return blendOne<BlendMode::Lighten>(dst, src);
        case BlendMode::Add: return blendOne<BlendMode::Add>(dst, src);
        case BlendMode::Difference: return blendOne<BlendMode::Difference>(dst, src);
        case BlendMode::ColorDodge: return blendOne<BlendMode::ColorDodge>(dst, src);
        case BlendMode::ColorBurn: return blendOne<BlendMode::ColorBurn>(dst, src);
        case BlendMode::SoftLight: return blendOne<BlendMode::SoftLight>(dst, src);
        case BlendMode::Exclusion: return blendOne<BlendMode::Exclusion>(dst, src);
        case BlendMode::Hue: return blendOne<BlendMode::Hue>(dst, src);
        case BlendMode::Saturation: return blendOne<BlendMode::Saturation>(dst, src);
        case BlendMode::Color: return blendOne<BlendMode::Color>(dst, src);
        case BlendMode::Luminosity: return blendOne<BlendMode::Luminosity>(dst, src);
    }
    return dst;
}

void blendRowMode(BlendMode mode, uint32_t* dst, const uint32_t* src, int n) {
    switch (mode) {
        case BlendMode::SourceOver:
            for (int x = 0; x < n; ++x) dst[x] = blendPremultiplied(dst[x], src[x], 255u);
            return;
        default: break;
    }

    // SIMD 只在"整行不透明底"上开：那是窗口表面的常态，也正好是内核不覆盖半透明底的原因。
    // 半透明行（离屏层 / 组透明内部 / 首次合成到透明目标）继续走标量通用式子。
    const int lanes = simd::blendModeRowLanes(simd::activeLevel());
    if (lanes > 0 && n >= lanes && (n % lanes) == 0 && simd::blendModeRowSupported(simd::activeLevel(), mode)) {
        bool pure = true;
        for (int x = 0; x < n; ++x) {
            if ((dst[x] >> 24) != 255u) {
                pure = false;
                break;
            }
        }
        if (pure && simd::blendModeRowLevel(simd::activeLevel(), mode, dst, src, n)) return;
    }

    switch (mode) {
        case BlendMode::Multiply: rowKernel<BlendMode::Multiply>(dst, src, n); return;
        case BlendMode::Screen: rowKernel<BlendMode::Screen>(dst, src, n); return;
        case BlendMode::Overlay: rowKernel<BlendMode::Overlay>(dst, src, n); return;
        case BlendMode::HardLight: rowKernel<BlendMode::HardLight>(dst, src, n); return;
        case BlendMode::Darken: rowKernel<BlendMode::Darken>(dst, src, n); return;
        case BlendMode::Lighten: rowKernel<BlendMode::Lighten>(dst, src, n); return;
        case BlendMode::Add: rowKernel<BlendMode::Add>(dst, src, n); return;
        case BlendMode::Difference: rowKernel<BlendMode::Difference>(dst, src, n); return;
        case BlendMode::ColorDodge: rowKernel<BlendMode::ColorDodge>(dst, src, n); return;
        case BlendMode::ColorBurn: rowKernel<BlendMode::ColorBurn>(dst, src, n); return;
        case BlendMode::SoftLight: rowKernel<BlendMode::SoftLight>(dst, src, n); return;
        case BlendMode::Exclusion: rowKernel<BlendMode::Exclusion>(dst, src, n); return;
        case BlendMode::Hue: rowKernel<BlendMode::Hue>(dst, src, n); return;
        case BlendMode::Saturation: rowKernel<BlendMode::Saturation>(dst, src, n); return;
        case BlendMode::Color: rowKernel<BlendMode::Color>(dst, src, n); return;
        case BlendMode::Luminosity: rowKernel<BlendMode::Luminosity>(dst, src, n); return;
        case BlendMode::SourceOver: break;  // 函数开头已分流
    }
}

} // namespace nui

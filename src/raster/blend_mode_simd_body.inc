// 本文件被 blend_mode_simd.cpp 按三段 ISA 各 include 一次。
// 依赖宏：NUI_BLEND_LANES（4/8/16）、NUI_BLEND_SUFFIX（Sse2/Avx2/Avx512）
//
// 为什么用 include + 整段 pragma，而不是给每个函数挂 __attribute__((target))：
// 向量类型作返回值/形参时，一旦某个函数没在对应 ISA 下编译，GCC 就会报
// "-Wpsabi: 向量返回改变 ABI"，而那个档位就真的可能算错。整段编成同一 ISA，
// 这个边界就不存在了。

namespace {

using NUI_V = uint32_t __attribute__((vector_size(4 * NUI_BLEND_LANES)));

constexpr int kLanes = NUI_BLEND_LANES;

// floor(x/255)，仅对 x ≤ 65025 成立（与标量 x/255 逐值相等；组透明内核已穷举验证）
inline NUI_V vdiv255(NUI_V v) { return (v * 0x8081u) >> 23; }

inline NUI_V vmin(NUI_V a, NUI_V b) {
    const NUI_V m = (NUI_V)(a < b);
    return (a & m) | (b & ~m);
}

inline NUI_V vselect(NUI_V mask, NUI_V a, NUI_V b) { return (a & mask) | (b & ~mask); }

// 不透明底：一个通道的预乘输出。表达式与 blend_mode.cpp::channelOpaque 一字不差。
template <BlendMode M>
inline NUI_V chOpaque(NUI_V cb, NUI_V sc, NUI_V sa) {
    const NUI_V c255 = NUI_V{} + 255u;
    const NUI_V inv = c255 - sa;
    if constexpr (M == BlendMode::Multiply) {
        return vdiv255(cb * (sc + inv));
    } else if constexpr (M == BlendMode::Screen) {
        // sc 理论上不会大于 sa（预乘不变量），这里仍夹一下：万一带入的缓冲有舍入越界，
        // 无符号下溢会变成天文数字，结果会整片错。
        return vdiv255(c255 * sa + inv * cb - (c255 - cb) * (sa - vmin(sa, sc)));
    } else if constexpr (M == BlendMode::Add) {
        const NUI_V srcPart = vmin(c255 * sa, sa * cb + c255 * sc);
        return vdiv255(srcPart + inv * cb);
    } else if constexpr (M == BlendMode::Darken) {
        const NUI_V m = (NUI_V)(c255 * sc <= sa * cb);
        return vselect(m, vdiv255(c255 * sc + inv * cb), cb);
    } else if constexpr (M == BlendMode::Lighten) {
        const NUI_V m = (NUI_V)(c255 * sc >= sa * cb);
        return vselect(m, vdiv255(c255 * sc + inv * cb), cb);
    } else if constexpr (M == BlendMode::Overlay) {
        const NUI_V lowMask = (NUI_V)(cb <= NUI_V{} + 127u);
        const NUI_V low = vdiv255(2u * cb * sc + inv * cb);
        const NUI_V high = vdiv255(c255 * sa - 2u * (c255 - cb) * (sa - vmin(sa, sc)) + inv * cb);
        return vselect(lowMask, low, high);
    } else if constexpr (M == BlendMode::HardLight) {
        const NUI_V lowMask = (NUI_V)(c255 * sc <= NUI_V{} + 127u * sa);
        const NUI_V low = vdiv255(2u * cb * sc + inv * cb);
        const NUI_V high = vdiv255(c255 * sa - 2u * (c255 - cb) * (sa - vmin(sa, sc)) + inv * cb);
        return vselect(lowMask, low, high);
    } else {
        return sc;  // SourceOver / Difference 不走本内核
    }
}

template <BlendMode M>
inline void rowPure(uint32_t* dst, const uint32_t* src, int n) {
    int x = 0;
    for (; x + kLanes <= n; x += kLanes) {
        NUI_V s;
        NUI_V d;
        std::memcpy(&s, src + x, sizeof(NUI_V));
        std::memcpy(&d, dst + x, sizeof(NUI_V));
        const NUI_V sa = (s >> 24);
        const NUI_V sr = s & 255u;
        const NUI_V sg = (s >> 8) & 255u;
        const NUI_V sb = (s >> 16) & 255u;
        const NUI_V dr = d & 255u;
        const NUI_V dg = (d >> 8) & 255u;
        const NUI_V db = (d >> 16) & 255u;
        const NUI_V r = chOpaque<M>(dr, sr, sa);
        const NUI_V g = chOpaque<M>(dg, sg, sa);
        const NUI_V b = chOpaque<M>(db, sb, sa);
        const NUI_V o = (NUI_V{} + 0xFF000000u) | (b << 16) | (g << 8) | r;
        std::memcpy(dst + x, &o, sizeof(NUI_V));
    }
    for (; x < n; ++x) dst[x] = blendPremulMode(M, dst[x], src[x]);
}

}  // namespace

void NUI_BLEND_CAT(blendModeRow, NUI_BLEND_SUFFIX)(BlendMode m, uint32_t* dst, const uint32_t* src, int n) {
    switch (m) {
        case BlendMode::Multiply: rowPure<BlendMode::Multiply>(dst, src, n); return;
        case BlendMode::Screen: rowPure<BlendMode::Screen>(dst, src, n); return;
        case BlendMode::Add: rowPure<BlendMode::Add>(dst, src, n); return;
        case BlendMode::Darken: rowPure<BlendMode::Darken>(dst, src, n); return;
        case BlendMode::Lighten: rowPure<BlendMode::Lighten>(dst, src, n); return;
        case BlendMode::Overlay: rowPure<BlendMode::Overlay>(dst, src, n); return;
        case BlendMode::HardLight: rowPure<BlendMode::HardLight>(dst, src, n); return;
        default: return;
    }
}

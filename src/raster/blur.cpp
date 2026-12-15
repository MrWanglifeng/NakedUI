#include "blur.h"

#include "blur_simd.h"
#include "nakedui/core/engine.h"  // effectiveScheduler / engineConfig（S7 分带并行）

#include <algorithm>
#include <cstring>
#include <vector>

namespace nui {

namespace {

// 除数是运行时才知道的 (2r+1)，用"魔数乘 + 右移"替掉整数除法：
// m = floor(2^40/d) + 1，则 floor(sum*m/2^40) == floor(sum/d)，条件是 sum < 2^40/m 之余项。
// 这里 sum ≤ 255*(2r+1) < 2^17、d ≤ 511，误差项 < 2^26，远在安全区 —— 逐位等价，
// 只是把每像素一次 ~20 周期的除法换成一次 64 位乘法（阴影冷启动从 30ms 降到个位数就靠它）。
struct Div255ish {
    uint64_t m = 0;
    explicit Div255ish(int d) : m(((1ull << 40) / static_cast<uint64_t>(d)) + 1ull) {}
    inline uint32_t operator()(uint32_t s) const { return static_cast<uint32_t>((static_cast<uint64_t>(s) * m) >> 40); }
};

// ---------------- 单通道（alpha 遮罩语义：越界按 0） ----------------

// 一维盒式模糊（横向）。窗口半径 r，越界一律按 0 处理 ——
// 遮罩外面就是"没有形状"，不能钳边：钳边会把边缘的 alpha 拉成一条长尾巴。
void boxH8(const uint8_t* src, uint8_t* dst, int w, int h, int r) {
    const int n = 2 * r + 1;
    const Div255ish div(n);
    const int half = n / 2;
    int sum = 0;
    for (int y = 0; y < h; ++y) {
        const uint8_t* s = src + static_cast<size_t>(y) * static_cast<size_t>(w);
        uint8_t* d = dst + static_cast<size_t>(y) * static_cast<size_t>(w);
        sum = 0;
        for (int i = 0; i <= r && i < w; ++i) sum += s[i];
        for (int x = 0; x < w; ++x) {
            d[x] = static_cast<uint8_t>(div(static_cast<uint32_t>(sum + half)));
            const int add = x + r + 1;
            const int sub = x - r;
            if (add < w) sum += s[add];
            if (sub >= 0) sum -= s[sub];
        }
    }
}

// 纵向：每列的滑动和。逐行推整条 sum 数组，读写都在 L1 里。
void boxV8(const uint8_t* src, uint8_t* dst, int w, int h, int r) {
    const int n = 2 * r + 1;
    const Div255ish div(n);
    const int half = n / 2;
    std::vector<int> sum(static_cast<size_t>(w), 0);
    for (int y = 0; y <= r && y < h; ++y) {
        const uint8_t* s = src + static_cast<size_t>(y) * static_cast<size_t>(w);
        for (int x = 0; x < w; ++x) sum[static_cast<size_t>(x)] += s[x];
    }
    for (int y = 0; y < h; ++y) {
        uint8_t* d = dst + static_cast<size_t>(y) * static_cast<size_t>(w);
        for (int x = 0; x < w; ++x) {
            d[x] = static_cast<uint8_t>(div(static_cast<uint32_t>(sum[static_cast<size_t>(x)] + half)));
        }
        const int add = y + r + 1;
        const int sub = y - r;
        if (add < h) {
            const uint8_t* s = src + static_cast<size_t>(add) * static_cast<size_t>(w);
            for (int x = 0; x < w; ++x) sum[static_cast<size_t>(x)] += s[x];
        }
        if (sub >= 0) {
            const uint8_t* s = src + static_cast<size_t>(sub) * static_cast<size_t>(w);
            for (int x = 0; x < w; ++x) sum[static_cast<size_t>(x)] -= s[x];
        }
    }
}

// ---------------- 预乘 BGRA（背景语义：越界钳边） ----------------

inline void unpack(uint32_t p, int& b, int& g, int& r, int& a) {
    b = static_cast<int>(p & 0xFFu);
    g = static_cast<int>((p >> 8) & 0xFFu);
    r = static_cast<int>((p >> 16) & 0xFFu);
    a = static_cast<int>(p >> 24);
}

inline uint32_t pack4(int b, int g, int r, int a) {
    return static_cast<uint32_t>(b & 0xFF) | (static_cast<uint32_t>(g & 0xFF) << 8) |
           (static_cast<uint32_t>(r & 0xFF) << 16) | (static_cast<uint32_t>(a & 0xFF) << 24);
}

// 横向，钳边：sum(x) = Σ_{k=-r..r} src[clamp(x+k, 0, w-1)]
void boxH32(const uint32_t* src, uint32_t* dst, int w, int h, int r) {
    const int n = 2 * r + 1;
    const Div255ish div(n);
    const int half = n / 2;
    for (int y = 0; y < h; ++y) {
        const uint32_t* s = src + static_cast<size_t>(y) * static_cast<size_t>(w);
        uint32_t* d = dst + static_cast<size_t>(y) * static_cast<size_t>(w);
        int sb = 0, sg = 0, sr = 0, sa = 0;
        // 起点窗口：[0-r, 0+r]，越界钳到两端
        for (int k = -r; k <= r; ++k) {
            const int idx = k < 0 ? 0 : (k >= w ? w - 1 : k);
            int b, g, rr, a;
            unpack(s[idx], b, g, rr, a);
            sb += b;
            sg += g;
            sr += rr;
            sa += a;
        }
        for (int x = 0; x < w; ++x) {
            d[x] = pack4(static_cast<int>(div(static_cast<uint32_t>(sb + half))),
                         static_cast<int>(div(static_cast<uint32_t>(sg + half))),
                         static_cast<int>(div(static_cast<uint32_t>(sr + half))),
                         static_cast<int>(div(static_cast<uint32_t>(sa + half))));
            const int addIdx = (x + r + 1) < w ? (x + r + 1) : (w - 1);
            const int subIdx = (x - r) > 0 ? (x - r) : 0;
            int b, g, rr, a;
            unpack(s[addIdx], b, g, rr, a);
            sb += b;
            sg += g;
            sr += rr;
            sa += a;
            unpack(s[subIdx], b, g, rr, a);
            sb -= b;
            sg -= g;
            sr -= rr;
            sa -= a;
        }
    }
}

// 纵向，钳边：整行一起推四个通道的和
void boxV32(const uint32_t* src, uint32_t* dst, int w, int h, int r) {
    const int n = 2 * r + 1;
    const Div255ish div(n);
    const int half = n / 2;
    const size_t W = static_cast<size_t>(w);
    std::vector<int> sb(W, 0), sg(W, 0), sr(W, 0), sa(W, 0);
    auto addRow = [&](int row, int sign) {
        const uint32_t* s = src + static_cast<size_t>(row) * W;
        for (int x = 0; x < w; ++x) {
            int b, g, rr, a;
            unpack(s[x], b, g, rr, a);
            sb[static_cast<size_t>(x)] += sign * b;
            sg[static_cast<size_t>(x)] += sign * g;
            sr[static_cast<size_t>(x)] += sign * rr;
            sa[static_cast<size_t>(x)] += sign * a;
        }
    };
    for (int k = -r; k <= r; ++k) addRow(k < 0 ? 0 : (k >= h ? h - 1 : k), 1);
    for (int y = 0; y < h; ++y) {
        uint32_t* d = dst + static_cast<size_t>(y) * W;
        for (int x = 0; x < w; ++x) {
            const size_t xi = static_cast<size_t>(x);
            d[x] = pack4(static_cast<int>(div(static_cast<uint32_t>(sb[xi] + half))),
                         static_cast<int>(div(static_cast<uint32_t>(sg[xi] + half))),
                         static_cast<int>(div(static_cast<uint32_t>(sr[xi] + half))),
                         static_cast<int>(div(static_cast<uint32_t>(sa[xi] + half))));
        }
        const int addRowIdx = (y + r + 1) < h ? (y + r + 1) : (h - 1);
        const int subRowIdx = (y - r) > 0 ? (y - r) : 0;
        addRow(addRowIdx, 1);
        addRow(subRowIdx, -1);
    }
}

// ---------------- 快路：4 条 u16 平面 + 分带 ----------------
//
// 为什么分带而不是整幅：4 条 u16 平面 × 2 个乒乓缓冲 = 16 字节/像素，
// 3840×2160 整幅要 133 MB —— 一个 UI 库不该为一次磨砂玻璃吃这么多内存。
// 分带时每带上下各多带 3r 行"光晕"（三遍纵向盒式各吃掉 r 行），
// 带内核心行的结果与整幅计算**逐位相同**（"每遍 V 消耗 r 行"的直接结论）。
constexpr size_t kSlabBudgetBytes = 12u << 20;

// 把 px 的 [rowBegin,rowBegin+rows) 行里第 c 个通道去交错成一条 u16 平面（行号先钳到 [0,h)）。
void deinterleaveChannel(const uint32_t* px, int w, int h, int rowBegin, int rows, int c, uint16_t* plane) {
    const size_t st = static_cast<size_t>(w);
    const int shift = 8 * c;
    for (int y = 0; y < rows; ++y) {
        int sy = rowBegin + y;
        if (sy < 0) sy = 0;
        if (sy >= h) sy = h - 1;
        const uint32_t* s = px + static_cast<size_t>(sy) * st;
        uint16_t* d = plane + static_cast<size_t>(y) * st;
        for (int x = 0; x < w; ++x) d[x] = static_cast<uint16_t>((s[x] >> shift) & 0xFFu);
    }
}

// 分带快路：与 32 位标量滑窗逐位相同（同一取整口径），只是走 u16 平面 + SIMD。
// 必须先把源拷一份：带的上/下光晕会伸进"已经写回结果"的行，就地做会把模糊过的像素
// 再当成源喂给下一带。tmp 非空时直接拿它当源拷贝（省一次分配）。
void blurPremulFast(uint32_t* px, int w, int h, int r, uint32_t* tmp) {
    const int halo = 3 * r;
    const size_t total = static_cast<size_t>(w) * static_cast<size_t>(h);
    std::vector<uint32_t> owned;
    const uint32_t* src = tmp;
    if (src == nullptr) {
        owned.assign(px, px + total);
        src = owned.data();
    } else {
        std::memcpy(tmp, px, total * sizeof(uint32_t));
    }
    // 每带核心行数：2 条乒乓平面（u16）× 4 个通道同时跑，按预算摊
    const size_t perRow = static_cast<size_t>(w) * 8u;
    TaskScheduler* sched = effectiveScheduler();
    const bool useMt = sched != nullptr && engineConfig().multithreaded;
    size_t core = kSlabBudgetBytes / std::max<size_t>(perRow * 4u, 1u);
    if (core > static_cast<size_t>(h)) core = static_cast<size_t>(h);
    if (core < 16u) core = 16u;  // 半径特别大时宁可超一点预算，也不要退化成一行一带
    const int coreRows = static_cast<int>(core);

    // 横向快路要两块暂存：pad（w+2r+64）+ 前缀和 pref（w+2r+1）
    const size_t padLen = 2u * (static_cast<size_t>(w) + 2u * static_cast<size_t>(r) + 64u);

    // 一带的工作：每个通道独立（去交错 -> 3 遍 H/V -> 抄核心行），4 个通道天然可并行；
    // 带与带之间只读同一份 src、写互不相交的目标行，所以带也可以并行。
    const auto doBand = [&](int y0, int y1) {
        const int rb = y0 - halo;
        const int rows = (y1 + halo) - rb;
        const int outRows = y1 - y0;
        const size_t planeStride = static_cast<size_t>(rows) * static_cast<size_t>(w);
        const size_t outStride = static_cast<size_t>(outRows) * static_cast<size_t>(w);
        // 图像真实行在本带缓冲里的闭区间：带的两侧光晕是"真实邻居行"，只有图像边界才钳边
        const int imgLo = rb < 0 ? -rb : 0;
        const int imgHi = std::min(rows - 1, h - 1 - rb);

        std::vector<uint16_t> chan(outStride * 4u, 0);

        const auto doColor = [&](int c) {
            std::vector<uint16_t> planesA(planeStride, 0);
            std::vector<uint16_t> planesB(planeStride, 0);
            std::vector<uint16_t> pad(padLen, 0);
            std::vector<uint16_t> sums(static_cast<size_t>(w), 0);
            deinterleaveChannel(src, w, h, rb, rows, c, planesA.data());

            // 乒乓：H 就地做在 src 上，V 写到另一块；三遍之后结果落在"第三次 V 的目标"里。
            // 用缓冲号显式跟踪（早期版本用两个局部指针 swap，"最后结果在哪"靠人脑记，写错一次就静默出错）。
            int srcBuf = 0;
            for (int pass = 0; pass < 3; ++pass) {
                uint16_t* plane = (srcBuf == 0 ? planesA.data() : planesB.data());
                uint16_t* other = (srcBuf == 0 ? planesB.data() : planesA.data());
                for (int y = 0; y < rows; ++y) {
                    uint16_t* row = plane + static_cast<size_t>(y) * static_cast<size_t>(w);
                    simd::blurRowU16(row, row, w, r, pad.data());
                }
                simd::blurColU16(other, plane, w, rows, r, sums.data(), imgLo, imgHi);
                srcBuf = 1 - srcBuf;
            }
            const uint16_t* res = (srcBuf == 0 ? planesA.data() : planesB.data());
            uint16_t* out = chan.data() + static_cast<size_t>(c) * outStride;
            for (int y = 0; y < outRows; ++y) {
                std::memcpy(out + static_cast<size_t>(y) * static_cast<size_t>(w),
                            res + static_cast<size_t>(halo + y) * static_cast<size_t>(w),
                            static_cast<size_t>(w) * sizeof(uint16_t));
            }
        };

        if (useMt) {
            sched->parallelFor(4, doColor);
        } else {
            for (int c = 0; c < 4; ++c) doColor(c);
        }

        const uint16_t* cb = chan.data();
        const uint16_t* cg = cb + outStride;
        const uint16_t* cr = cb + outStride * 2u;
        const uint16_t* ca = cb + outStride * 3u;
        for (int y = 0; y < outRows; ++y) {
            const size_t o = static_cast<size_t>(y) * static_cast<size_t>(w);
            uint32_t* d = px + static_cast<size_t>(y0 + y) * static_cast<size_t>(w);
            for (int x = 0; x < w; ++x) {
                d[x] = static_cast<uint32_t>(cb[o + x] & 0xFFu) | ((cg[o + x] & 0xFFu) << 8) |
                       ((cr[o + x] & 0xFFu) << 16) | ((ca[o + x] & 0xFFu) << 24);
            }
        }
    };

    for (int y0 = 0; y0 < h; y0 += coreRows) doBand(y0, std::min(h, y0 + coreRows));
}

} // namespace

int blurRadiusFor(float blur) {
    if (!(blur > 0.f)) return 0;
    const int r = static_cast<int>(blur + 0.5f);
    return r < 1 ? 1 : r;
}

int blurPadFor(float blur) {
    const int r = blurRadiusFor(blur);
    return r > 0 ? 3 * r + 1 : 0;
}

void blurAlpha3(uint8_t* a, int w, int h, int r, uint8_t* tmp) {
    if (r <= 0 || w <= 0 || h <= 0 || a == nullptr || tmp == nullptr) return;
    for (int pass = 0; pass < 3; ++pass) {
        boxH8(a, tmp, w, h, r);
        boxV8(tmp, a, w, h, r);
    }
}

void blurAlpha3(uint8_t* a, int w, int h, int r) {
    if (r <= 0 || w <= 0 || h <= 0) return;
    std::vector<uint8_t> tmp(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
    blurAlpha3(a, w, h, r, tmp.data());
}

void blurPremul3(uint32_t* px, int w, int h, int r, uint32_t* tmp) {
    if (r <= 0 || w <= 0 || h <= 0 || px == nullptr || tmp == nullptr) return;
    // 快路：u16 平面 + SIMD（半径 ≤ 127）。与下面的 32 位滑窗逐位相同。
    if (simd::blurFastSupported(r)) {
        (void)tmp;
        blurPremulFast(px, w, h, r, tmp);
        return;
    }
    for (int pass = 0; pass < 3; ++pass) {
        boxH32(px, tmp, w, h, r);
        boxV32(tmp, px, w, h, r);
    }
}

} // namespace nui

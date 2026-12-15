#include "blur.h"

#include <algorithm>
#include <cstring>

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
    for (int pass = 0; pass < 3; ++pass) {
        boxH32(px, tmp, w, h, r);
        boxV32(tmp, px, w, h, r);
    }
}

} // namespace nui

#include "shadow.h"

#include "rasterizer.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace nui {

namespace {

// 除数是运行时才知道的 (2r+1)，用"魔数乘 + 右移"替掉整数除法：
// m = floor(2^40/d) + 1，则 floor(sum*m/2^40) == floor(sum/d)，条件是 sum < 2^40/m 之余项。
// 这里 sum ≤ 255*(2r+1) < 2^17、d ≤ 511，误差项 < 2^26，远在安全区 —— 逐位等价，
// 只是把每像素一次 ~20 周期的除法换成一次 64 位乘法（冷启动从 30ms 降到个位数就靠它）。
struct Div255ish {
    uint64_t m = 0;
    explicit Div255ish(int d) : m(((1ull << 40) / static_cast<uint64_t>(d)) + 1ull) {}
    inline uint32_t operator()(uint32_t s) const { return static_cast<uint32_t>((static_cast<uint64_t>(s) * m) >> 40); }
};

// 一维盒式模糊（横向）。窗口半径 r，越界一律按 0 处理 ——
// 遮罩外面就是"没有形状"，不能钳边：钳边会把边缘的 alpha 拉成一条长尾巴。
void boxH(const uint8_t* src, uint8_t* dst, int w, int h, int r) {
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
void boxV(const uint8_t* src, uint8_t* dst, int w, int h, int r) {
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

// 三次盒式（H+V 各一遍算一次），每遍半径相同：sigma ≈ r
void blurAlpha(std::vector<uint8_t>& a, int w, int h, int r) {
    if (r <= 0 || w <= 0 || h <= 0) return;
    std::vector<uint8_t> tmp(a.size(), 0);
    for (int pass = 0; pass < 3; ++pass) {
        boxH(a.data(), tmp.data(), w, h, r);
        boxV(tmp.data(), a.data(), w, h, r);
    }
}

int boxRadiusFor(float blur) {
    if (!(blur > 0.f)) return 0;
    const int r = static_cast<int>(blur + 0.5f);
    return r < 1 ? 1 : r;
}

// 把形状覆盖率放到画布 (ox,oy) 处
void placeShape(std::vector<uint8_t>& canvas, int cw, int ox, int oy, const std::vector<uint8_t>& shape, int sw, int sh) {
    for (int y = 0; y < sh; ++y) {
        std::memcpy(canvas.data() + static_cast<size_t>(y + oy) * static_cast<size_t>(cw) + ox,
                    shape.data() + static_cast<size_t>(y) * static_cast<size_t>(sw), static_cast<size_t>(sw));
    }
}

} // namespace

int shadowPadFor(float blur) {
    const int r = boxRadiusFor(blur);
    return r > 0 ? 3 * r + 1 : 0;
}

ShadowMask makeOuterShadowMask(int shapeW, int shapeH, float radius, float blur) {
    ShadowMask m;
    if (shapeW <= 0 || shapeH <= 0) return m;
    const int r = boxRadiusFor(blur);
    m.pad = shadowPadFor(blur);
    m.w = shapeW + 2 * m.pad;
    m.h = shapeH + 2 * m.pad;
    m.alpha.assign(static_cast<size_t>(m.w) * static_cast<size_t>(m.h), 0);

    std::vector<uint8_t> shape;
    makeRoundRectMask(shapeW, shapeH, radius, shape);
    placeShape(m.alpha, m.w, m.pad, m.pad, shape, shapeW, shapeH);
    blurAlpha(m.alpha, m.w, m.h, r);
    return m;
}

ShadowMask makeInnerShadowMask(int shapeW, int shapeH, float radius, float blur, int dx, int dy) {
    ShadowMask m;
    if (shapeW <= 0 || shapeH <= 0) return m;
    const int r = boxRadiusFor(blur);
    const int pad = r > 0 ? 3 * r + 1 : 0;

    std::vector<uint8_t> shape;
    makeRoundRectMask(shapeW, shapeH, radius, shape);

    std::vector<uint8_t> blurred(static_cast<size_t>(shapeW + 2 * pad) * static_cast<size_t>(shapeH + 2 * pad), 0);
    const int bw = shapeW + 2 * pad;
    const int bh = shapeH + 2 * pad;
    placeShape(blurred, bw, pad, pad, shape, shapeW, shapeH);
    blurAlpha(blurred, bw, bh, r);

    m.w = shapeW;
    m.h = shapeH;
    m.pad = 0;
    m.alpha.assign(static_cast<size_t>(shapeW) * static_cast<size_t>(shapeH), 0);
    for (int y = 0; y < shapeH; ++y) {
        for (int x = 0; x < shapeW; ++x) {
            const int bx = x + pad - dx;
            const int by = y + pad - dy;
            const uint32_t b = (bx >= 0 && bx < bw && by >= 0 && by < bh)
                                   ? blurred[static_cast<size_t>(by) * static_cast<size_t>(bw) + bx]
                                   : 0u;
            const uint32_t cov = shape[static_cast<size_t>(y) * static_cast<size_t>(shapeW) + x];
            if (cov == 0) continue;
            // 形状内壁：模糊覆盖越"满"越不该有阴影，所以取反再乘形状覆盖率
            m.alpha[static_cast<size_t>(y) * static_cast<size_t>(shapeW) + x] =
                static_cast<uint8_t>(ClipMask::mulCoverage(cov, 255u - b));
        }
    }
    return m;
}

} // namespace nui

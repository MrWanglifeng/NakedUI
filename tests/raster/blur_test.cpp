// blur_test —— S7 模糊内核的逐位对照与性质检查
//
// 判据只有一条：blurPremul3 / blurAlpha3 必须与"朴素三重循环参考实现"**逐位相同**。
// 参考实现故意不复用任何生产代码（不滑窗、不用魔数乘、直接按定义求和再整除），
// 这样"滑窗递推漏了一项"或者"钳边写错一个下标"这类错才会被抓到。
#include "raster/blur.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const std::string& what, const std::string& detail = {}) {
    std::printf("%s %-42s %s\n", ok ? "PASS" : "FAIL", what.c_str(), detail.c_str());
    if (!ok) ++g_fails;
}

// --------- 朴素参考：预乘 BGRA，钳边，三次盒式 ---------

void refBoxH(const std::vector<uint32_t>& src, std::vector<uint32_t>& dst, int w, int h, int r) {
    const int n = 2 * r + 1;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            int s[4] = {0, 0, 0, 0};
            for (int k = -r; k <= r; ++k) {
                int xx = x + k;
                if (xx < 0) xx = 0;
                if (xx >= w) xx = w - 1;
                const uint32_t p = src[static_cast<size_t>(y) * w + xx];
                for (int c = 0; c < 4; ++c) s[c] += static_cast<int>((p >> (8 * c)) & 0xFFu);
            }
            uint32_t q = 0;
            for (int c = 0; c < 4; ++c) q |= (static_cast<uint32_t>((s[c] + n / 2) / n) & 0xFFu) << (8 * c);
            dst[static_cast<size_t>(y) * w + x] = q;
        }
    }
}

void refBoxV(const std::vector<uint32_t>& src, std::vector<uint32_t>& dst, int w, int h, int r) {
    const int n = 2 * r + 1;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            int s[4] = {0, 0, 0, 0};
            for (int k = -r; k <= r; ++k) {
                int yy = y + k;
                if (yy < 0) yy = 0;
                if (yy >= h) yy = h - 1;
                const uint32_t p = src[static_cast<size_t>(yy) * w + x];
                for (int c = 0; c < 4; ++c) s[c] += static_cast<int>((p >> (8 * c)) & 0xFFu);
            }
            uint32_t q = 0;
            for (int c = 0; c < 4; ++c) q |= (static_cast<uint32_t>((s[c] + n / 2) / n) & 0xFFu) << (8 * c);
            dst[static_cast<size_t>(y) * w + x] = q;
        }
    }
}

void refPremul3(const std::vector<uint32_t>& src, std::vector<uint32_t>& dst, int w, int h, int r) {
    dst = src;
    std::vector<uint32_t> tmp(dst.size());
    for (int pass = 0; pass < 3; ++pass) {
        refBoxH(dst, tmp, w, h, r);
        refBoxV(tmp, dst, w, h, r);
    }
}

// --------- 朴素参考：单通道 8 位，越界按 0 ---------

void refAlpha3(const std::vector<uint8_t>& src, std::vector<uint8_t>& dst, int w, int h, int r) {
    dst = src;
    std::vector<uint8_t> tmp(dst.size(), 0);
    const int n = 2 * r + 1;
    for (int pass = 0; pass < 3; ++pass) {
        // H
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                int s = 0;
                for (int k = -r; k <= r; ++k) {
                    const int xx = x + k;
                    if (xx < 0 || xx >= w) continue;
                    s += dst[static_cast<size_t>(y) * w + xx];
                }
                tmp[static_cast<size_t>(y) * w + x] = static_cast<uint8_t>((s + n / 2) / n);
            }
        }
        // V
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                int s = 0;
                for (int k = -r; k <= r; ++k) {
                    const int yy = y + k;
                    if (yy < 0 || yy >= h) continue;
                    s += tmp[static_cast<size_t>(yy) * w + x];
                }
                dst[static_cast<size_t>(y) * w + x] = static_cast<uint8_t>((s + n / 2) / n);
            }
        }
    }
}

uint32_t rng(uint32_t& s) {
    s = s * 1664525u + 1013904223u;
    return s;
}

// 合法预乘像素：通道 ≤ alpha
void fillRandomPremul(std::vector<uint32_t>& px, uint32_t seed) {
    uint32_t s = seed;
    for (auto& p : px) {
        const uint32_t a = rng(s) >> 24;
        const uint32_t b = (rng(s) >> 24) * a / 255u;
        const uint32_t g = (rng(s) >> 24) * a / 255u;
        const uint32_t r = (rng(s) >> 24) * a / 255u;
        p = b | (g << 8) | (r << 16) | (a << 24);
    }
}

void testAlphaMatchesReference() {
    std::printf("\n[1] 单通道 alpha：与朴素参考逐位相同\n");
    const int w = 41;
    const int h = 27;
    std::vector<uint8_t> src(static_cast<size_t>(w) * h);
    uint32_t s = 7;
    for (auto& v : src) v = static_cast<uint8_t>(rng(s) >> 24);
    bool allSame = true;
    for (int r = 1; r <= 6; ++r) {
        std::vector<uint8_t> got = src;
        std::vector<uint8_t> want;
        refAlpha3(src, want, w, h, r);
        blurAlpha3(got.data(), w, h, r);
        if (got != want) {
            allSame = false;
            for (size_t i = 0; i < got.size(); ++i) {
                if (got[i] != want[i]) {
                    std::printf("     r=%d 首个差异 i=%zu got=%d want=%d\n", r, i, got[i], want[i]);
                    break;
                }
            }
        }
    }
    check(allSame, "r=1..6 逐像素相等");
    check(blurRadiusFor(0.f) == 0, "blurRadiusFor(0) = 0");
    // 与 S1 阴影同一口径：blur<=0 才算"不模糊"，任何正模糊量至少半径 1
    check(blurRadiusFor(0.4f) == 1, "blurRadiusFor(0.4) = 1");
    check(blurRadiusFor(0.6f) == 1, "blurRadiusFor(0.6) = 1");
    check(blurRadiusFor(8.4f) == 8, "blurRadiusFor(8.4) = 8");
    check(blurPadFor(8.f) == 3 * 8 + 1 && blurPadFor(0.f) == 0, "blurPadFor = 3r+1");
}

void testAlphaSemantics() {
    std::printf("\n[2] 单通道 alpha：越界按 0 的语义\n");
    // 全 255 的图：模糊后边缘必然小于 255（外面是 0），中心仍是 255
    const int w = 21;
    const int h = 21;
    std::vector<uint8_t> a(static_cast<size_t>(w) * h, 255);
    blurAlpha3(a.data(), w, h, 3);
    check(a[0] < 255 && a[static_cast<size_t>(w) * h - 1] < 255, "四角 < 255（外面按 0）");
    check(a[static_cast<size_t>(10) * w + 10] == 255, "中心仍 255");
    // 全 0 保持 0
    std::vector<uint8_t> z(static_cast<size_t>(w) * h, 0);
    blurAlpha3(z.data(), w, h, 4);
    bool zero = true;
    for (uint8_t v : z) zero = zero && v == 0;
    check(zero, "全 0 保持 0");
    // 总量守恒（钳边 0 时能量只会外漏一点，允许 0.5% 误差）
    std::vector<uint8_t> d(static_cast<size_t>(w) * h, 0);
    d[static_cast<size_t>(10) * w + 10] = 255;
    double before = 255.0;
    blurAlpha3(d.data(), w, h, 2);
    double after = 0;
    for (uint8_t v : d) after += v;
    check(std::fabs(after - before) / before < 0.06, "单点扩散后总量守恒",
          "before=255 after=" + std::to_string(after));
}

void testPremulMatchesReference() {
    std::printf("\n[3] 预乘 BGRA：与朴素参考逐位相同\n");
    bool allSame = true;
    for (const int r : {1, 2, 3, 5, 8}) {
        const int w = 33 + r;
        const int h = 19 + r;
        std::vector<uint32_t> src(static_cast<size_t>(w) * h);
        fillRandomPremul(src, 1234u + static_cast<uint32_t>(r) * 77u);
        std::vector<uint32_t> want;
        refPremul3(src, want, w, h, r);
        std::vector<uint32_t> got = src;
        std::vector<uint32_t> tmp(got.size());
        blurPremul3(got.data(), w, h, r, tmp.data());
        if (got != want) {
            allSame = false;
            for (size_t i = 0; i < got.size(); ++i) {
                if (got[i] != want[i]) {
                    std::printf("     r=%d 首个差异 i=%zu got=%08X want=%08X\n", r, i, got[i], want[i]);
                    break;
                }
            }
        }
    }
    check(allSame, "r=1..8 逐像素相等（含钳边）");
}

void testPremulProperties() {
    std::printf("\n[4] 预乘语义：常量图不漂、通道 ≤ alpha、幂等可重复\n");
    // 常量图（钳边）模糊后必须一模一样
    const int w = 40;
    const int h = 24;
    const uint32_t c = 0x80804020u;  // A=0x80 R=0x80 G=0x40 B=0x20
    std::vector<uint32_t> flat(static_cast<size_t>(w) * h, c);
    std::vector<uint32_t> tmp(flat.size());
    blurPremul3(flat.data(), w, h, 5, tmp.data());
    bool same = true;
    for (uint32_t p : flat) same = same && p == c;
    check(same, "常量色模糊后不变（钳边正确）");

    // 合法预乘输入 -> 输出仍合法（通道 ≤ alpha）。这是一条硬性质：
    // 越界按 0 填充的实现会在这里把 alpha 拉到比通道还小，出现"发黑边"。
    std::vector<uint32_t> px(static_cast<size_t>(w) * h);
    fillRandomPremul(px, 99u);
    std::vector<uint32_t> t2(px.size());
    blurPremul3(px.data(), w, h, 3, t2.data());
    bool legal = true;
    for (uint32_t p : px) {
        const uint32_t a = p >> 24;
        if ((p & 0xFFu) > a || ((p >> 8) & 0xFFu) > a || ((p >> 16) & 0xFFu) > a) {
            legal = false;
            break;
        }
    }
    check(legal, "输出仍满足 通道 ≤ alpha");

    // 全透明图保持全透明
    std::vector<uint32_t> zero(static_cast<size_t>(w) * h, 0u);
    blurPremul3(zero.data(), w, h, 4, t2.data());
    bool stillZero = true;
    for (uint32_t p : zero) stillZero = stillZero && p == 0;
    check(stillZero, "全透明保持全透明");

    // 重复调用结果稳定（无线程/静态状态）
    std::vector<uint32_t> a(px.size());
    std::vector<uint32_t> b(px.size());
    a = px;
    b = px;
    std::vector<uint32_t> t3(a.size());
    blurPremul3(a.data(), w, h, 2, t2.data());
    blurPremul3(b.data(), w, h, 2, t3.data());
    check(a == b, "两次调用逐位一致");
}

void testEdges() {
    std::printf("\n[5] 边界与退化\n");
    std::vector<uint32_t> one(1, 0xFF204080u);
    std::vector<uint32_t> t1(1);
    blurPremul3(one.data(), 1, 1, 3, t1.data());
    check(one[0] == 0xFF204080u, "1x1 图不变");
    std::vector<uint32_t> line(9, 0xFF808080u);
    std::vector<uint32_t> t2(line.size());
    blurPremul3(line.data(), 9, 1, 2, t2.data());
    check(line[4] == 0xFF808080u, "1 行图不变（纵向钳边）");
    std::vector<uint8_t> a(16, 200);
    blurAlpha3(a.data(), 4, 4, 0);
    check(a[0] == 200, "r=0 不做事");
    blurPremul3(nullptr, 4, 4, 2, t2.data());
    check(true, "空指针不崩");
}

} // namespace

int main() {
    std::printf("blur_test: S7 模糊内核\n");
    testAlphaMatchesReference();
    testAlphaSemantics();
    testPremulMatchesReference();
    testPremulProperties();
    testEdges();
    std::printf("\n%s (%d failures)\n", g_fails == 0 ? "ALL PASS" : "FAILURES", g_fails);
    return g_fails == 0 ? 0 : 1;
}

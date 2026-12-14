// NakedUI - 双线性缩放 SIMD 的逐位一致性验收
//
// 做法：把 blitImage 用"标量档"和"AVX2 档"各画一遍到相同初值的两块表面，逐像素比对；
// 再用测试里自带的参考实现（原样抄的 blitImage 标量循环）做第三方仲裁。
// 这样一旦 SIMD 内核和标量内核"一起错"，参考实现仍会把它揪出来。
#include "raster/rasterizer.h"
#include "raster/simd.h"

#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <vector>

using namespace nui;
using nui::simd::Level;

namespace {

int g_fails = 0;
long g_px = 0;

void check(bool ok, const char* what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what, detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

// ---- 参考实现：原样抄自 rasterizer.cpp::blitImage 的标量分支（含 1:1 与双线性两条） ----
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

void referenceBlit(std::vector<uint32_t>& dstPix, int W, int H, const ImageData& img, const Rect& srcIn,
                   const Rect& dstIn, float alpha) {
    const Rect area = dstIn.intersected(Rect(0, 0, W, H));
    if (area.isEmpty()) return;
    const Rect src = srcIn.intersected(Rect(0, 0, img.width, img.height));
    if (src.isEmpty()) return;
    const uint32_t a8 = static_cast<uint32_t>(std::min(std::max(alpha, 0.f), 1.f) * 255.f + 0.5f);
    if (a8 == 0) return;
    const int dw = dstIn.w > 0 ? dstIn.w : 1;
    const int dh = dstIn.h > 0 ? dstIn.h : 1;
    const bool exact = (src.w == dw && src.h == dh);
    const int xMax = src.x + src.w - 1;
    const int yMax = src.y + src.h - 1;
    const uint32_t* base = img.pixels.data();

    const auto composite = [&](int x, int y, uint32_t c) {
        if ((c >> 24) == 0) return;
        const uint32_t cov = a8;  // 无遮罩：cov = 255 * a8 / 255 = a8
        if (cov == 0) return;
        dstPix[static_cast<size_t>(y) * W + x] = blendPremultiplied(dstPix[static_cast<size_t>(y) * W + x], c, cov);
    };

    if (exact) {
        for (int y = area.top(); y < area.bottom(); ++y) {
            const uint32_t* srow = base + static_cast<size_t>(src.y + (y - dstIn.y)) * img.width;
            for (int x = area.left(); x < area.right(); ++x) composite(x, y, srow[src.x + (x - dstIn.x)]);
        }
        return;
    }
    const int32_t stepX = static_cast<int32_t>((static_cast<int64_t>(src.w) << 16) / dw);
    const int32_t stepY = static_cast<int32_t>((static_cast<int64_t>(src.h) << 16) / dh);
    for (int y = area.top(); y < area.bottom(); ++y) {
        const int32_t sy16 = (src.y << 16) + static_cast<int32_t>(static_cast<int64_t>(y - dstIn.y) * stepY) +
                             (stepY - (1 << 16)) / 2;
        int iy = sy16 >> 16;
        int fy = (sy16 >> 8) & 0xFF;
        if (iy < src.y) {
            iy = src.y;
            fy = 0;
        }
        if (iy > yMax) iy = yMax;
        const int iy1 = iy + 1 > yMax ? yMax : iy + 1;
        const uint32_t* r0 = base + static_cast<size_t>(iy) * img.width;
        const uint32_t* r1 = base + static_cast<size_t>(iy1) * img.width;
        for (int x = area.left(); x < area.right(); ++x) {
            const int32_t sx16 = (src.x << 16) + static_cast<int32_t>(static_cast<int64_t>(x - dstIn.x) * stepX) +
                                 (stepX - (1 << 16)) / 2;
            int ix = sx16 >> 16;
            int fx = (sx16 >> 8) & 0xFF;
            if (ix < src.x) {
                ix = src.x;
                fx = 0;
            }
            if (ix > xMax) ix = xMax;
            const int ix1 = ix + 1 > xMax ? xMax : ix + 1;
            composite(x, y, bilerpRef(r0[ix], r0[ix1], r1[ix], r1[ix1], static_cast<uint32_t>(fx),
                                      static_cast<uint32_t>(fy)));
        }
    }
}

struct Case {
    int sw, sh;
    Rect src, dst;
    float alpha;
    int pw, ph;  // 目标表面尺寸
    const char* name;
};

void runCase(const Case& c, std::mt19937& rng) {
    std::uniform_int_distribution<uint32_t> dv(0, 0xFFFFFFFFu);

    ImageData img;
    img.width = c.sw;
    img.height = c.sh;
    img.pixels.resize(static_cast<size_t>(c.sw) * static_cast<size_t>(c.sh));
    for (auto& p : img.pixels) p = dv(rng);  // 故意用完全随机的像素：连"非法预乘"这种病态输入也要对得上

    std::vector<uint32_t> init(static_cast<size_t>(c.pw) * static_cast<size_t>(c.ph));
    for (auto& p : init) p = dv(rng);

    std::vector<uint32_t> want = init;
    referenceBlit(want, c.pw, c.ph, img, c.src, c.dst, c.alpha);

    std::vector<uint32_t> gotScalar = init;
    std::vector<uint32_t> gotAvx2 = init;
    {
        Surface s;
        s.width = c.pw;
        s.height = c.ph;
        s.stride = c.pw;
        s.pixels = gotScalar.data();
        s.clip = Rect(0, 0, c.pw, c.ph);
        simd::setLevelOverride(Level::Scalar);
        blitImage(s, img, c.src, c.dst, c.alpha, nullptr, true, false);
    }
    if (simd::cpuLevel() >= Level::Avx2) {
        Surface s;
        s.width = c.pw;
        s.height = c.ph;
        s.stride = c.pw;
        s.pixels = gotAvx2.data();
        s.clip = Rect(0, 0, c.pw, c.ph);
        simd::setLevelOverride(Level::Avx2);
        blitImage(s, img, c.src, c.dst, c.alpha, nullptr, true, false);
    } else {
        gotAvx2 = gotScalar;
    }

    bool okRef = true, okSimd = true;
    std::string whereRef, whereSimd;
    for (size_t i = 0; i < want.size(); ++i) {
        if (gotScalar[i] != want[i] && okRef) {
            okRef = false;
            char b[128];
            std::snprintf(b, sizeof b, "%s: idx=%zu got=%08X want=%08X", c.name, i, gotScalar[i], want[i]);
            whereRef = b;
        }
        if (gotAvx2[i] != want[i] && okSimd) {
            okSimd = false;
            char b[128];
            std::snprintf(b, sizeof b, "%s: idx=%zu got=%08X want=%08X", c.name, i, gotAvx2[i], want[i]);
            whereSimd = b;
        }
    }
    g_px += static_cast<long>(want.size());
    check(okRef, "标量档 == 参考实现", whereRef);
    check(okSimd, "AVX2 档 == 参考实现", whereSimd);
}

} // namespace

int main() {
    std::printf("CPU 最高档: %s\n", simd::levelName(simd::cpuLevel()));
    std::mt19937 rng(20261214);

    const Case cases[] = {
        {97, 53, Rect(0, 0, 97, 53), Rect(0, 0, 300, 200), 1.f, 320, 220, "放大 3x"},
        {97, 53, Rect(0, 0, 97, 53), Rect(0, 0, 31, 17), 1.f, 64, 40, "缩小 3x"},
        {97, 53, Rect(0, 0, 97, 53), Rect(3, 5, 137, 71), 1.f, 160, 96, "非整数倍"},
        {97, 53, Rect(10, 7, 60, 40), Rect(-13, -9, 90, 60), 1.f, 128, 96, "越界裁剪"},
        {64, 64, Rect(0, 0, 64, 64), Rect(0, 0, 64, 64), 1.f, 80, 80, "1:1 平移"},
        {5, 3, Rect(0, 0, 5, 3), Rect(0, 0, 517, 301), 1.f, 520, 320, "极小图超大放大"},
        {97, 53, Rect(0, 0, 97, 53), Rect(0, 0, 300, 200), 0.5f, 320, 220, "半透明整体"},
        {2000, 1200, Rect(0, 0, 2000, 1200), Rect(0, 0, 640, 384), 1.f, 660, 400, "大图缩小（跨 8 的尾巴）"},
    };
    for (const Case& c : cases) runCase(c, rng);

    std::printf("\n比较像素数: %ld\n%s (%d 项失败)\n", g_px, g_fails == 0 ? "ALL PASS" : "FAILED", g_fails);
    return g_fails == 0 ? 0 : 1;
}

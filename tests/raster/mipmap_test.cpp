// NakedUI - I1 mip 链验收
//
// mip 链只为一件事存在：把"大比例缩小时核加权档的抽头数"从 O(1/scale²) 拉回近似常数。
// 所以这里钉的不是"看起来还行"，而是六条容易被悄悄弄坏的性质：
//   1. 链本身正确：尺寸减半、幂等（同一级只建一次）、1×1 处自然终止、level 0 是原图；
//   2. 2×2 平均 == 面积平均（预乘空间平均就是面积平均，纯色逐级不变）；
//   3. 奇数边长 clamp 复用末列末行（不许把边缘像素权重砍半变暗）；
//   4. 透明边缘不许渗黑（预乘下 R ≤ A 恒成立）；
//   5. 只在"真的划算"时才换级：≤2× 缩小与关掉开关必须逐位相同；
//   6. 子矩形（九宫格切片）永远不走 mip：逐位等于关掉开关的结果。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/image.h"
#include "raster/resample.h"

#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const char* what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what, detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

// 确定性噪声：同一份代码在任何机器上都生成同一张图，便于逐位比较
ImageRef makeNoise(int w, int h, uint32_t seed) {
    auto img = std::make_shared<ImageData>();
    img->width = w;
    img->height = h;
    img->pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
    uint32_t s = seed;
    for (auto& p : img->pixels) {
        s = s * 1664525u + 1013904223u;
        const uint32_t a = 0xFFu;
        const uint32_t r = (s >> 24) & 0xFFu;
        const uint32_t g = (s >> 16) & 0xFFu;
        const uint32_t b = (s >> 8) & 0xFFu;
        p = (a << 24) | (r << 16) | (g << 8) | b;  // 不透明：预乘 == 直通
    }
    return img;
}

std::vector<uint32_t> renderResample(const ImageRef& img, int w, int h, ImageQuality q, bool useMip,
                                     const Rect* srcIn = nullptr) {
    std::vector<uint32_t> buf(static_cast<size_t>(w) * static_cast<size_t>(h), 0xFFFFFFFFu);
    Surface dst = Surface::fromBuffer(buf.data(), w, h, w, PixelFormat::BGRA8);
    dst.clip = Rect(0, 0, w, h);
    const Rect src = srcIn ? *srcIn : Rect(0, 0, img->width, img->height);
    resampleImage(dst, *img, src, Rect(0, 0, w, h), 1.f, nullptr, q, false, useMip);
    return buf;
}

void testChainShape() {
    std::printf("\n[1] 链结构：尺寸减半、幂等、1×1 终止、level 0 是原图\n");
    const ImageRef img = makeNoise(256, 128, 7);
    const ImageRef l1 = mipNext(*img);
    const ImageRef l1b = mipNext(*img);
    check(l1 && l1->width == 128 && l1->height == 64, "level1 为 128×64",
          l1 ? std::to_string(l1->width) + "×" + std::to_string(l1->height) : "null");
    check(l1 == l1b, "重复调用返回同一级（幂等，不重复建）");
    check(l1 && l1->mipLevel == 1, "mipLevel 递增");
    const ImageRef l2 = mipAt(img, 2);
    check(l2 && l2->width == 64 && l2->height == 32, "level2 为 64×32",
          l2 ? std::to_string(l2->width) + "×" + std::to_string(l2->height) : "null");
    check(mipAt(img, 0) == img, "level 0 原样返回原图");
    check(mipAt(img, 99) && mipAt(img, 99)->width == 1 && mipAt(img, 99)->height == 1,
          "越界 level 返回最末一级（1×1）");
    check(!mipNext(*l2->mipNext) ? false : true, "链未断（64×32 还能继续降）");

    auto tiny = std::make_shared<ImageData>();
    tiny->width = 1;
    tiny->height = 1;
    tiny->pixels.assign(1, 0xFF112233u);
    check(!mipNext(*tiny), "1×1 再求下一级返回 nullptr（自然终止）");
}

void testSolidIsStable() {
    std::printf("\n[2] 2×2 平均 = 面积平均：纯色逐级不变\n");
    auto img = std::make_shared<ImageData>();
    img->width = 64;
    img->height = 64;
    img->pixels.assign(64 * 64, 0xFFFF8040u);
    bool ok = true;
    std::string bad;
    const ImageData* cur = img.get();
    for (int lv = 1; lv <= 4; ++lv) {
        ImageRef nx = mipNext(*cur);
        if (!nx) {
            ok = false;
            bad = "链提前断了 lv=" + std::to_string(lv);
            break;
        }
        for (uint32_t p : nx->pixels) {
            if (p != 0xFFFF8040u) {
                char tmp[64];
                std::snprintf(tmp, sizeof(tmp), "lv=%d 出现 %08X", lv, p);
                ok = false;
                bad = tmp;
                break;
            }
        }
        if (!ok) break;
        cur = nx.get();
    }
    check(ok, "四级下来每级每像素都等于原色（0xFFFF8040）", bad);
}

void testOddClamp() {
    std::printf("\n[3] 奇数边长：末列末行 clamp 复用（边缘不变暗）\n");
    // 3×3，每行同色：第 0 行 A、第 1 行 B、第 2 行 C。缩一级 = 2×2。
    // y=0 取行 0/1 → (A+B)/2；y=1 取行 1/2（clamp 后仍是 1/2，不越界）。
    const uint32_t A = 0xFF000000u, B = 0xFF646464u, C = 0xFFC8C8C8u;
    auto img = std::make_shared<ImageData>();
    img->width = 3;
    img->height = 3;
    img->pixels.assign(9, 0u);
    for (int x = 0; x < 3; ++x) {
        img->pixels[x] = A;
        img->pixels[3 + x] = B;
        img->pixels[6 + x] = C;
    }
    const ImageRef l1 = mipNext(*img);
    check(l1 && l1->width == 2 && l1->height == 2, "3×3 → 2×2",
          l1 ? std::to_string(l1->width) + "×" + std::to_string(l1->height) : "null");
    if (!l1) return;
    const auto v = [&](int x, int y) { return static_cast<int>(l1->pixels[static_cast<size_t>(y) * 2 + x] & 0xFFu); };
    // x 方向三列同色，所以横向平均无差别。3 行 → 2 行的约定是"每个输出行吃 2 个源行，
    // 越界的那一行 clamp 复用末行"（与 GL/D3D 的 mip 生成同口径）：
    // 上半 = (A+B)/2 = 50；下半吃行 2 + 行 2（clamp）= C = 200。
    const int top = v(0, 0), bot = v(0, 1);
    check(std::abs(top - 50) <= 1, "上半 = (A+B)/2 ≈ 50", std::to_string(top));
    check(bot == 200, "下半 = C（末行被 clamp 复用，既不越界也不变暗）", std::to_string(bot));
    check(bot >= 150, "边缘行不因权重砍半而变暗（≥ (B+C)/2）", std::to_string(bot));
}

void testPremulNoDarkEdge() {
    std::printf("\n[4] 预乘空间平均：透明边缘不渗黑\n");
    // 2×2：三个全透明 + 一个不透明红。平均后应当 R == A（红被稀释成半透明红），
    // 而不是"暗红 + 半透明"（后者就是解预乘再平均的典型错法）。
    auto img = std::make_shared<ImageData>();
    img->width = 2;
    img->height = 2;
    img->pixels = {0xFFFF0000u, 0x00000000u, 0x00000000u, 0x00000000u};
    const ImageRef l1 = mipNext(*img);
    if (!l1) {
        check(false, "2×2 缩一级失败");
        return;
    }
    const uint32_t p = l1->pixels[0];
    const int a = static_cast<int>((p >> 24) & 0xFFu);
    const int r = static_cast<int>((p >> 16) & 0xFFu);
    check(a == 64, "alpha = 255/4 ≈ 64", std::to_string(a));
    check(r == a, "R == A（预乘值守恒，没被背景稀释成暗红）", "r=" + std::to_string(r) + " a=" + std::to_string(a));
}

void testSmallScaleBitExact() {
    std::printf("\n[5] ≤2× 缩小时换级条件不成立：开关两态逐位相同\n");
    const ImageRef img = makeNoise(100, 100, 11);
    for (int q = 0; q < 3; ++q) {
        const ImageQuality quality = q == 0 ? ImageQuality::Box
                                    : q == 1 ? ImageQuality::CatmullRom
                                             : ImageQuality::Lanczos3;
        const auto on = renderResample(img, 60, 60, quality, true);
        const auto off = renderResample(img, 60, 60, quality, false);
        size_t diff = 0;
        for (size_t i = 0; i < on.size(); ++i) {
            if (on[i] != off[i]) ++diff;
        }
        const char* name = q == 0 ? "Box" : q == 1 ? "CatmullRom" : "Lanczos3";
        check(diff == 0, (std::string(name) + " 0.6× 缩小：开/关 mip 逐位相同").c_str(),
              std::to_string(diff) + " px differ");
    }
    check(!img->mipNext, "0.6× 缩小时连一级 mip 都没建（不浪费内存）");
}

void testSubRectBypassesMip() {
    std::printf("\n[6] 子矩形（九宫格切片）不走 mip\n");
    const ImageRef img = makeNoise(96, 96, 23);
    const Rect sub(16, 16, 64, 64);
    const auto on = renderResample(img, 12, 12, ImageQuality::Lanczos3, true, &sub);
    const auto off = renderResample(img, 12, 12, ImageQuality::Lanczos3, false, &sub);
    size_t diff = 0;
    for (size_t i = 0; i < on.size(); ++i) {
        if (on[i] != off[i]) ++diff;
    }
    check(diff == 0, "8× 缩小但源是子矩形：开/关 mip 逐位相同", std::to_string(diff) + " px differ");
    check(!img->mipNext, "子矩形路径不建 mip 链");
}

void testBigDownscaleQuality() {
    std::printf("\n[7] 大比例缩小：均值/棋盘格照旧正确（mip 只是换算法，不改色）\n");
    const ImageRef noise = makeNoise(256, 256, 31);
    const auto on = renderResample(noise, 16, 16, ImageQuality::Lanczos3, true);
    const auto off = renderResample(noise, 16, 16, ImageQuality::Lanczos3, false);
    double dr = 0, dg = 0, db = 0;
    const double n = static_cast<double>(on.size());
    for (size_t i = 0; i < on.size(); ++i) {
        dr += std::abs(static_cast<double>((on[i] >> 16) & 0xFFu) - static_cast<double>((off[i] >> 16) & 0xFFu));
        dg += std::abs(static_cast<double>((on[i] >> 8) & 0xFFu) - static_cast<double>((off[i] >> 8) & 0xFFu));
        db += std::abs(static_cast<double>(on[i] & 0xFFu) - static_cast<double>(off[i] & 0xFFu));
    }
    check(dr / n <= 3.0 && dg / n <= 3.0 && db / n <= 3.0, "16× 缩小：逐像素平均偏差 ≤ 3 灰阶",
          "dR=" + std::to_string(dr / n) + " dG=" + std::to_string(dg / n) + " dB=" + std::to_string(db / n));
    check(noise->mipNext && noise->mipNext->width == 128, "16× 缩小确实建了 mip 链");

    // 1px 棋盘格 256×256 → 16×16：每块覆盖 16×16 个棋盘格，黑白各半 → 恒等灰
    auto chk = std::make_shared<ImageData>();
    chk->width = 256;
    chk->height = 256;
    chk->pixels.resize(256 * 256);
    for (int y = 0; y < 256; ++y) {
        for (int x = 0; x < 256; ++x) {
            chk->pixels[static_cast<size_t>(y) * 256 + x] = ((x + y) & 1) ? 0xFFFFFFFFu : 0xFF000000u;
        }
    }
    const auto cb = renderResample(chk, 16, 16, ImageQuality::Box, true);
    int lo = 255, hi = 0;
    for (uint32_t p : cb) {
        const int v = static_cast<int>(p & 0xFFu);
        if (v < lo) lo = v;
        if (v > hi) hi = v;
    }
    check(hi - lo <= 2, "1px 棋盘格缩 16× 后处处同灰（mip 逐级平均不掉摩尔纹）",
          "min=" + std::to_string(lo) + " max=" + std::to_string(hi));
}

} // namespace

int main() {
    EngineConfig cfg = engineConfig();
    cfg.gammaCorrectBlend = false;
    cfg.multithreaded = false;
    cfg.mipmapDownscale = true;
    setEngineConfig(cfg);

    testChainShape();
    testSolidIsStable();
    testOddClamp();
    testPremulNoDarkEdge();
    testSmallScaleBitExact();
    testSubRectBypassesMip();
    testBigDownscaleQuality();

    std::printf("\n%s (%d 项失败)\n", g_fails == 0 ? "ALL PASS" : "FAILED", g_fails);
    return g_fails == 0 ? 0 : 1;
}

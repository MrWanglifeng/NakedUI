// NakedUI - drawImage 采样档位验收（质量优先档：Box / CatmullRom / Lanczos3）
//
// 这里钉的不是"能跑"，是四条容易被悄悄弄坏的性质：
//   1. 不需要缩放时必须逐位等于双线性档（否则"高质量"会变成"高质量但不一样"）；
//   2. 缩小时必须是面积平均（低通），否则棋盘格会糊成摩尔纹；
//   3. 放大时预乘空间不能破（透明边缘不许渗出黑边）；
//   4. 核带负瓣（CatmullRom/Lanczos）时不许冒出过冲亮/暗点，边缘必须 clamp 住。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/image.h"
#include "nakedui/graphics/surface.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"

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

ImageRef makeImage(int w, int h, const std::vector<uint32_t>& px) {
    auto img = std::make_shared<ImageData>();
    img->width = w;
    img->height = h;
    img->pixels = px;
    return img;
}

// 8x8 棋盘格：缩一半后每个目标像素正好吃到 2x2 = 两黑两白
ImageRef makeChecker8() {
    std::vector<uint32_t> px(64);
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) px[static_cast<size_t>(y) * 8 + x] = ((x + y) & 1) ? 0xFFFFFFFFu : 0xFF000000u;
    }
    return makeImage(8, 8, px);
}

// 左半边不透明红、右半边全透明（预乘值 0xFFFF0000 / 0x00000000）
ImageRef makeAlphaEdge4() {
    std::vector<uint32_t> px(16);
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) px[static_cast<size_t>(y) * 4 + x] = (x < 2) ? 0xFFFF0000u : 0x00000000u;
    }
    return makeImage(4, 4, px);
}

struct Offscreen {
    std::vector<uint32_t> pixels;
    Surface surface;
    DisplayList list;
    int w = 0;
    int h = 0;

    Offscreen(int width, int height) : w(width), h(height) {
        pixels.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0xFFFFFFFFu);
        surface = Surface::fromBuffer(pixels.data(), w, h, w, PixelFormat::BGRA8);
        surface.clip = Rect(0, 0, w, h);
    }
    uint32_t at(int x, int y) const { return pixels[static_cast<size_t>(y) * static_cast<size_t>(w) + x]; }
    void draw(const ImageRef& img, const Rect& dst, ImageQuality q) {
        DisplayListCanvas c(list, Rect(0, 0, w, h), 1.f);
        c.drawImage(img, Rect(0, 0, img->width, img->height), dst, 1.f, q);
    }
    void render() {
        Renderer r;
        r.render(surface, list);
    }
    // 同一张图 + 同一个目标，换档位后逐像素比
    static size_t diffPixels(const Offscreen& a, const Offscreen& b) {
        size_t n = 0;
        for (size_t i = 0; i < a.pixels.size(); ++i) {
            if (a.pixels[i] != b.pixels[i]) ++n;
        }
        return n;
    }
};

void testIdentityIsBitExact() {
    std::printf("\n[1] 不缩放时三档逐位一致\n");
    const ImageRef img = makeChecker8();
    Offscreen a(8, 8), b(8, 8), c(8, 8);
    a.draw(img, Rect(0, 0, 8, 8), ImageQuality::Bilinear);
    b.draw(img, Rect(0, 0, 8, 8), ImageQuality::CatmullRom);
    c.draw(img, Rect(0, 0, 8, 8), ImageQuality::Lanczos3);
    a.render();
    b.render();
    c.render();
    const size_t db = Offscreen::diffPixels(a, b);
    const size_t dc = Offscreen::diffPixels(a, c);
    check(db == 0, "CatmullRom 1:1 与 Bilinear 逐位相同", std::to_string(db) + " px differ");
    check(dc == 0, "Lanczos3 1:1 与 Bilinear 逐位相同", std::to_string(dc) + " px differ");
}

void testBoxDownscaleIsAreaAverage() {
    std::printf("\n[2] Box 缩小 = 面积平均\n");
    const ImageRef img = makeChecker8();
    Offscreen o(4, 4);
    o.draw(img, Rect(0, 0, 4, 4), ImageQuality::Box);
    o.render();
    int minv = 255, maxv = 0;
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            const int v = static_cast<int>(o.at(x, y) & 0xFFu);
            if (v < minv) minv = v;
            if (v > maxv) maxv = v;
        }
    }
    // 每块都该是 127/128 灰；有点抽样的话会出现黑/白块
    check(maxv - minv <= 1, "棋盘格缩一半后处处同灰（无摩尔纹）",
          "min=" + std::to_string(minv) + " max=" + std::to_string(maxv));
    check(minv >= 126 && maxv <= 129, "灰值落在 50% 附近", "min=" + std::to_string(minv) + " max=" + std::to_string(maxv));
}

void testCatmullRomRinging() {
    std::printf("\n[3] CatmullRom 放大：振铃受控、端点保真\n");
    // 2x2：左黑右白，放大 8 倍。CatmullRom 在阶跃边缘一定会有负瓣带来的轻微振铃
    // （这是它比 Box 锐的原因），但幅度必须很小，且不许把值冲出 0..255。
    std::vector<uint32_t> px = {0xFF000000u, 0xFFFFFFFFu, 0xFF000000u, 0xFFFFFFFFu};
    const ImageRef img = makeImage(2, 2, px);
    Offscreen o(16, 16);
    o.draw(img, Rect(0, 0, 16, 16), ImageQuality::CatmullRom);
    o.render();
    int prev = -1;
    int maxReversal = 0;
    int lo = 255, hi = 0;
    for (int x = 0; x < 16; ++x) {
        const int v = static_cast<int>(o.at(x, 4) & 0xFFu);
        if (v < lo) lo = v;
        if (v > hi) hi = v;
        if (prev >= 0 && prev - v > maxReversal) maxReversal = prev - v;
        prev = v;
    }
    check(lo >= 0 && hi <= 255, "通道值不越界", std::to_string(lo) + ".." + std::to_string(hi));
    check(maxReversal <= 4, "振铃反转幅度 ≤ 4（无可见过冲）", "reversal=" + std::to_string(maxReversal));
    const int first = static_cast<int>(o.at(0, 4) & 0xFFu);
    const int last = static_cast<int>(o.at(15, 4) & 0xFFu);
    check(first <= 6, "左端保持黑", std::to_string(first));
    check(last >= 240, "右端保持白", std::to_string(last));
}

void testPremultipliedEdge() {
    std::printf("\n[4] 放大时预乘不破（无黑边）\n");
    const ImageRef img = makeAlphaEdge4();
    Offscreen o(16, 16);
    o.draw(img, Rect(0, 0, 16, 16), ImageQuality::Lanczos3);
    o.render();
    // 白底上合成：红与白在预乘空间插值后 R 通道恒为 255，G/B 应相等且 = 255 - alpha。
    // 预乘一旦破了，R 会掉下来 —— 那就是粉黑边。
    bool ok = true;
    std::string bad;
    for (int x = 2; x <= 13; ++x) {
        const uint32_t p = o.at(x, 8);
        const int r = static_cast<int>((p >> 16) & 0xFFu);
        const int g = static_cast<int>((p >> 8) & 0xFFu);
        const int b = static_cast<int>(p & 0xFFu);
        if (r < 254 || g != b) {
            ok = false;
            bad = "x=" + std::to_string(x) + " r=" + std::to_string(r) + " g=" + std::to_string(g) +
                  " b=" + std::to_string(b);
            break;
        }
    }
    check(ok, "过渡带 R 恒 255 且 G==B（无黑边/彩边）", bad);
}

void testEdgeClamp() {
    std::printf("\n[5] 边缘 clamp-to-edge\n");
    // 1px 红框 4x4，放大到 16x16：四角必须还是红（clamp 到边缘像素，不许透出背景）
    std::vector<uint32_t> px(16, 0xFF000000u);
    for (int x = 0; x < 4; ++x) {
        px[x] = 0xFFFF0000u;
        px[12 + x] = 0xFFFF0000u;
    }
    for (int y = 0; y < 4; ++y) {
        px[static_cast<size_t>(y) * 4] = 0xFFFF0000u;
        px[static_cast<size_t>(y) * 4 + 3] = 0xFFFF0000u;
    }
    const ImageRef img = makeImage(4, 4, px);
    Offscreen o(16, 16);
    o.draw(img, Rect(0, 0, 16, 16), ImageQuality::CatmullRom);
    o.render();
    const uint32_t corner = o.at(0, 0);
    const int cr = static_cast<int>((corner >> 16) & 0xFFu);
    const int cg = static_cast<int>((corner >> 8) & 0xFFu);
    const int cb = static_cast<int>(corner & 0xFFu);
    check(cr >= 250 && cg <= 5 && cb <= 5, "左上角保持红（clamp 到边缘像素）",
          "rgb=" + std::to_string(cr) + "," + std::to_string(cg) + "," + std::to_string(cb));
    const uint32_t inner = o.at(8, 8);
    const int ir = static_cast<int>((inner >> 16) & 0xFFu);
    check(ir <= 5, "中心保持黑（没有被边缘污染）", "r=" + std::to_string(ir));
}

} // namespace

int main() {
    // 关掉 gamma 混合：本测试断的是采样几何，不是色彩空间
    EngineConfig cfg = engineConfig();
    cfg.gammaCorrectBlend = false;
    cfg.multithreaded = false;
    setEngineConfig(cfg);

    testIdentityIsBitExact();
    testBoxDownscaleIsAreaAverage();
    testCatmullRomRinging();
    testPremultipliedEdge();
    testEdgeClamp();

    std::printf("\n%s (%d 项失败)\n", g_fails == 0 ? "ALL PASS" : "FAILED", g_fails);
    return g_fails == 0 ? 0 : 1;
}

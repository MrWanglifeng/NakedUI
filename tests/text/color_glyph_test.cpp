// 彩色字形（COLR）与位图字形的像素级验收：
// 录一条文本指令 → Renderer 画到离屏 Surface → 检查像素真的是彩色的、位置落在框内。
#include "platform/win32/win32_font_catalog.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/font.h"
#include "nakedui/graphics/surface.h"
#include "raster/display_list_canvas.h"
#include "raster/rasterizer.h"
#include "raster/renderer.h"
#include "text/ttf_font_engine.h"

#include <array>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_checks = 0;
int g_fail = 0;

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (!ok) {
        ++g_fail;
        std::printf("  [FAIL] %s\n", what.c_str());
    }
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

    // 非灰阶像素数（r!=g 或 g!=b）：用来判断"真的画上了彩色"
    int colored() const {
        int n = 0;
        for (uint32_t p : pixels) {
            const int r = static_cast<int>((p >> 16) & 0xFF);
            const int g = static_cast<int>((p >> 8) & 0xFF);
            const int b = static_cast<int>(p & 0xFF);
            if (r != g || g != b) ++n;
        }
        return n;
    }

    int nonWhite() const {
        int n = 0;
        for (uint32_t p : pixels) {
            if ((p & 0x00FFFFFFu) != 0x00FFFFFFu) ++n;
        }
        return n;
    }
};

} // namespace

int main() {
    TtfFontEngine engine(&win32::resolveFontFiles);
    setFontEngine(&engine);

    // ---- 1. COLR v1：Segoe UI Emoji 的 ® ----
    {
        Offscreen c(96, 96);
        DisplayListCanvas canvas(c.list, Rect(0, 0, 96, 96), 1.f);
        FontSpec spec;
        spec.family = "Segoe UI Emoji";
        spec.pointSize = 48;
        canvas.setFont(spec);
        canvas.drawText(Rect(8, 8, 80, 80), "\xC2\xAE", Color(0, 0, 0, 255), 0);

        Renderer r;
        r.render(c.surface, c.list);
        const int colored = c.colored();
        const int ink = c.nonWhite();
        check(ink > 100, "COLR 字形画出了墨迹 " + std::to_string(ink) + " 像素");
        check(colored > 100, "COLR 字形是彩色的 " + std::to_string(colored) + " 彩色像素");
        std::printf("  [COLR] ink=%d colored=%d prims=%zu\n", ink, colored, r.lastPrimitiveCount());
    }

    // ---- 2. 位图字形：tests/data/sbix.ttf（sbix 里嵌了 4x5 PNG）----
    {
        if (!std::filesystem::exists("tests/data/sbix.ttf")) {
            std::printf("  [SKIP] 缺 tests/data/sbix.ttf\n");
        } else {
            TtfFontEngine sbix([](const std::string&) { return std::vector<std::string>{"tests/data/sbix.ttf"}; });
            setFontEngine(&sbix);

            Offscreen c(64, 64);
            DisplayListCanvas canvas(c.list, Rect(0, 0, 64, 64), 1.f);
            FontSpec spec;
            spec.family = "Calibri";
            spec.pointSize = 32;
            canvas.setFont(spec);
            canvas.drawText(Rect(4, 4, 56, 56), "A", Color(255, 0, 0, 255), 0);

            Renderer r;
            r.render(c.surface, c.list);
            const int colored = c.colored();
            check(colored > 0, "位图字形画出了彩色像素 " + std::to_string(colored));
            std::printf("  [BITMAP] colored=%d prims=%zu\n", colored, r.lastPrimitiveCount());
            setFontEngine(&engine);
        }
    }

    // 中文正文中回退得到的 emoji，每个图层必须沿用回退字体的字形编号空间。
    {
        FontSpec spec;
        spec.family = "Microsoft YaHei UI";
        const FontId font = engine.createFont(spec, 1.f);
        const auto emoji = engine.glyph(font, 0x1F600);
        const auto source = engine.glyphSource(font, emoji);
        const auto layers = engine.colorLayers(font, emoji);
        check(!layers.empty(), "中文正文中的表情命中彩色字体");
        bool sameFace = true;
        for (const auto& layer : layers)
            sameFace &= engine.glyphSource(font, layer.glyph) == source;
        check(sameFace, "回退字形和 COLR 图层来自同一字体");
    }

    // ---- 3. 普通文本不该被彩色路径吃掉 ----
    {
        Offscreen c(96, 64);
        DisplayListCanvas canvas(c.list, Rect(0, 0, 96, 64), 1.f);
        FontSpec spec;
        spec.family = "Segoe UI";
        spec.pointSize = 24;
        canvas.setFont(spec);
        canvas.drawText(Rect(4, 4, 88, 56), "Hello", Color(0, 0, 0, 255), 0);

        Renderer r;
        r.render(c.surface, c.list);
        check(c.colored() == 0, "普通文本保持灰阶（黑字）");
        check(c.nonWhite() > 50, "普通文本确实画上了 " + std::to_string(c.nonWhite()) + " 像素");
    }

    // ---- 4. 角度渐变（SweepGradient）逐像素采样 ----
    {
        Offscreen c(64, 64);
        Rasterizer rz;
        Brush b = Brush::sweep(PointF(32.f, 32.f), 0.f, 6.2831853f);
        b.stop(0.f, Color(255, 0, 0, 255)).stop(1.f, Color(0, 0, 255, 255));
        rz.fillRectGradient(c.surface, Rect(0, 0, 64, 64), b, PixelFormat::BGRA8, false, nullptr);

        auto pxAt = [&](int x, int y) {
            const size_t at = static_cast<size_t>(y) * 64u + static_cast<size_t>(x);
            const uint32_t p = c.pixels[at];
            return std::array<int, 3>{static_cast<int>((p >> 16) & 0xFF), static_cast<int>((p >> 8) & 0xFF),
                                      static_cast<int>(p & 0xFF)};
        };
        const auto right = pxAt(60, 32);  // 角度 0 → 首色标（红）
        const auto left = pxAt(4, 32);    // 角度 π → 中间（红蓝各半）
        check(right[0] > 200 && right[2] < 60, "sweep 右侧是首色标（红）");
        check(left[0] > 80 && left[0] < 190 && left[2] > 80, "sweep 左侧走到中间色（紫）");
        check(c.colored() == 64 * 64, "sweep 铺满了整块矩形");
    }

    // ---- 5. COLR v1 的几何变换真的进了 ColorLayer::m ----
    {
        FontSpec spec;
        spec.family = "Segoe UI Emoji";
        spec.pointSize = 48;
        const FontId fid = engine.createFont(spec, 1.f);
        const uint32_t cps[] = {0x1F600, 0x1F680, 0x26BD, 0x1F3A8, 0x2764, 0x1F308};
        int withM = 0;
        int rotated = 0;
        int layers = 0;
        for (uint32_t cp : cps) {
            const GlyphId gid = engine.glyph(fid, cp);
            if (gid == 0) continue;
            for (const ColorLayer& l : engine.colorLayers(fid, gid)) {
                ++layers;
                const float* m = l.m;
                if (m[0] != 1.f || m[1] != 0.f || m[2] != 0.f || m[3] != 1.f || m[4] != 0.f || m[5] != 0.f) {
                    ++withM;
                    if (m[1] != 0.f || m[2] != 0.f) ++rotated;  // 旋转/斜切：矩阵出现非对角项
                }
            }
        }
        std::printf("  [AFFINE] layers=%d withTransform=%d rotatedOrSkewed=%d\n", layers, withM, rotated);
        check(layers > 0, "取到了 COLR v1 图层 " + std::to_string(layers) + " 层");
        check(withM > 0, "至少一层带几何变换 " + std::to_string(withM) + " 层");
    }

    // ---- 6. 彩色字形的实际尺寸应约等于 1em（不因为走 v1 图层而放大） ----
    {
        const int em = 30;
        Offscreen c(160, 160);
        DisplayListCanvas canvas(c.list, Rect(0, 0, 160, 160), 1.f);
        FontSpec spec;
        spec.family = "Segoe UI Emoji";
        spec.pointSize = em;
        canvas.setFont(spec);
        canvas.drawText(Rect(8, 8, 144, 144), "\xF0\x9F\x98\x80", Color(0, 0, 0, 255), 0);

        Renderer r;
        r.render(c.surface, c.list);
        int minY = 1 << 30, maxY = -1;
        for (int y = 0; y < 160; ++y) {
            for (int x = 0; x < 160; ++x) {
                const uint32_t p = c.pixels[static_cast<size_t>(y) * 160u + static_cast<size_t>(x)];
                if ((p & 0x00FFFFFFu) != 0x00FFFFFFu) {
                    minY = std::min(minY, y);
                    maxY = std::max(maxY, y);
                }
            }
        }
        const int h = maxY >= minY ? maxY - minY + 1 : 0;
        // pointSize 是磅值：1pt = 96/72 px，所以 30pt 的字身约 40px，墨迹再略高一点
        const int emPx = em * 4 / 3;
        std::printf("  [EMOJI SIZE] inkHeight=%d (em=%dpt ~ %dpx, top=%d)\n", h, em, emPx, minY);
        check(h > emPx * 4 / 5 && h < emPx * 6 / 5, "😀 墨迹高度 " + std::to_string(h) + "px 约等于一个字身");
    }

    setFontEngine(nullptr);
    std::printf("\n[color_glyph_test] 断言 %d 条, 失败 %d 条\n", g_checks, g_fail);
    return g_fail == 0 ? 0 : 1;
}

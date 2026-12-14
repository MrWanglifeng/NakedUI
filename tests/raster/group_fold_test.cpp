// NakedUI - 组透明（Group Opacity）两条路径的逐位验收
//
// 组透明现在有两条路：
//   A. 折叠：组里只有一个"不透明纯色矩形 + 无遮罩"时，把组 alpha 折进笔刷 alpha，直绘。
//   B. 离屏：其余情况先画进按"组内容包围盒"裁出来的缓冲，再整体乘 alpha 合成。
// 两条路必须给出**同一个字节**的结果，否则"0 像素差"的承诺就破了。
//
// 验收方式：两条路各自与测试里自带的手算参考（floor 除 255 + 预乘 over，原样抄 surface.h）比对。
// 这样即使实现和参考一起漂移，只要参考是照规格写的，就能把差异抓出来。
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/surface.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"

#include <cstdio>
#include <random>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;
long g_px = 0;

void check(bool ok, const char* what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what, detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

// ---------------------------------------------------------------- 手算参考
// 与 src/raster/renderer.cpp 的 scalePremul 完全一致：一律向下取整
inline uint32_t scaleRef(uint32_t px, uint32_t a) {
    if (a >= 255u) return px;
    const uint32_t al = ((px >> 24) & 0xFFu) * a / 255u;
    const uint32_t r = ((px >> 16) & 0xFFu) * a / 255u;
    const uint32_t g = ((px >> 8) & 0xFFu) * a / 255u;
    const uint32_t b = (px & 0xFFu) * a / 255u;
    return (al << 24) | (r << 16) | (g << 8) | b;
}

// surface.h::overPremultiplied 原样抄写
inline uint32_t overRef(uint32_t dst, uint32_t src) {
    const uint32_t sa = src >> 24;
    if (sa == 0) return dst;
    if (sa == 255) return src;
    const uint32_t ia = 255u - sa;
    const uint32_t r = ((src >> 16) & 0xFFu) + ((dst >> 16) & 0xFFu) * ia / 255u;
    const uint32_t g = ((src >> 8) & 0xFFu) + ((dst >> 8) & 0xFFu) * ia / 255u;
    const uint32_t b = (src & 0xFFu) + (dst & 0xFFu) * ia / 255u;
    const uint32_t a = sa + (dst >> 24) * ia / 255u;
    const auto cl = [](uint32_t v) { return v > 255u ? 255u : v; };
    return (cl(a) << 24) | (cl(r) << 16) | (cl(g) << 8) | cl(b);
}

// surface.h::packPremultiplied(BGRA8) 原样抄写：直通色 -> 预乘（+127 四舍五入）
inline uint32_t premulRef(const Color& c) {
    const uint32_t a = c.a;
    if (a == 0) return 0;
    const uint32_t r = (static_cast<uint32_t>(c.r) * a + 127u) / 255u;
    const uint32_t g = (static_cast<uint32_t>(c.g) * a + 127u) / 255u;
    const uint32_t b = (static_cast<uint32_t>(c.b) * a + 127u) / 255u;
    return (a << 24) | (r << 16) | (g << 8) | b;
}

inline uint32_t alphaRef(float a) { return static_cast<uint32_t>(a * 255.f + 0.5f); }

struct Offscreen {
    std::vector<uint32_t> pixels;
    Surface surface;
    DisplayList list;
    int w = 0;
    int h = 0;

    Offscreen(int width, int height) : w(width), h(height) {
        pixels.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0u);
        surface = Surface::fromBuffer(pixels.data(), w, h, w, PixelFormat::BGRA8);
        surface.clip = Rect(0, 0, w, h);
    }

    void render() {
        Renderer r;
        r.render(surface, list);
    }

    size_t firstDiff(const std::vector<uint32_t>& want, std::string& where) const {
        size_t n = 0;
        for (size_t i = 0; i < pixels.size(); ++i) {
            if (pixels[i] == want[i]) continue;
            ++n;
            if (n == 1) {
                char b[160];
                std::snprintf(b, sizeof b, "idx=%zu (%d,%d) got=%08X want=%08X", i,
                              static_cast<int>(i % static_cast<size_t>(w)),
                              static_cast<int>(i / static_cast<size_t>(w)), pixels[i], want[i]);
                where = b;
            }
        }
        return n;
    }
};

// 涂满整个画面的背景 + 在 rect 处画一个不透明纯色矩形，再按组语义乘 alpha 合成
void paintRect(std::vector<uint32_t>& buf, int W, const Rect& r, uint32_t pm) {
    const Rect a = r.intersected(Rect(0, 0, W, static_cast<int>(buf.size()) / W));
    for (int y = a.top(); y < a.bottom(); ++y) {
        for (int x = a.left(); x < a.right(); ++x) {
            buf[static_cast<size_t>(y) * W + x] = overRef(buf[static_cast<size_t>(y) * W + x], pm);
        }
    }
}

void compositeAll(std::vector<uint32_t>& dst, const std::vector<uint32_t>& src, uint32_t a) {
    for (size_t i = 0; i < dst.size(); ++i) dst[i] = overRef(dst[i], scaleRef(src[i], a));
}

struct Case {
    const char* name;
    int w, h;
    Rect rect;
    Color color;
    float alpha;
};

// [1] 单图元折叠路径
void testFold(const Case& c, std::mt19937& rng) {
    std::uniform_int_distribution<uint32_t> dv(0, 0xFFFFFFFFu);

    Offscreen o(c.w, c.h);
    for (auto& p : o.pixels) p = dv(rng) | 0xFF000000u;  // 画面底：随机不透明色
    const std::vector<uint32_t> init = o.pixels;

    std::vector<uint32_t> want = init;
    {
        std::vector<uint32_t> tmp(init.size(), 0u);  // 离屏语义：先在空缓冲上画
        paintRect(tmp, c.w, c.rect, premulRef(c.color));
        compositeAll(want, tmp, alphaRef(c.alpha));
    }

    {
        DisplayListCanvas cv(o.list, Rect(0, 0, c.w, c.h), 1.f);
        cv.beginOpacity(c.alpha);
        cv.fillRect(c.rect, c.color);
        cv.endOpacity();
    }
    o.render();

    std::string where;
    const size_t bad = o.firstDiff(want, where);
    g_px += static_cast<long>(want.size());
    check(bad == 0, c.name, bad ? where + " n=" + std::to_string(bad) : "");
}

// [2] 多图元离屏路径（同时验证"包围盒裁剪"没有切掉任何该画的像素）
void testOffscreen(const Case& c, const Rect& extra, std::mt19937& rng) {
    std::uniform_int_distribution<uint32_t> dv(0, 0xFFFFFFFFu);

    Offscreen o(c.w, c.h);
    for (auto& p : o.pixels) p = dv(rng) | 0xFF000000u;
    const std::vector<uint32_t> init = o.pixels;

    std::vector<uint32_t> want = init;
    {
        std::vector<uint32_t> tmp(init.size(), 0u);
        paintRect(tmp, c.w, c.rect, premulRef(c.color));
        paintRect(tmp, c.w, extra, premulRef(c.color));
        compositeAll(want, tmp, alphaRef(c.alpha));
    }

    {
        DisplayListCanvas cv(o.list, Rect(0, 0, c.w, c.h), 1.f);
        cv.beginOpacity(c.alpha);
        cv.fillRect(c.rect, c.color);
        cv.fillRect(extra, c.color);
        cv.endOpacity();
    }
    o.render();

    std::string where;
    const size_t bad = o.firstDiff(want, where);
    g_px += static_cast<long>(want.size());
    check(bad == 0, c.name, bad ? where + " n=" + std::to_string(bad) : "");
}

// [3] 嵌套组：外层 alpha 乘在内层已合成的结果上（内层矩形不含遮罩，仍会走折叠路，
//     折叠后画进外层缓冲，再整体乘外层 alpha —— 等价于两次 scale）
void testNested(int w, int h, const Rect& r, const Color& color, float aIn, float aOut) {
    Offscreen o(w, h);
    for (auto& p : o.pixels) p = 0xFF203040u;
    const std::vector<uint32_t> init = o.pixels;

    std::vector<uint32_t> want = init;
    {
        std::vector<uint32_t> inner(init.size(), 0u);
        paintRect(inner, w, r, premulRef(color));
        std::vector<uint32_t> outer(init.size(), 0u);
        compositeAll(outer, inner, alphaRef(aIn));
        compositeAll(want, outer, alphaRef(aOut));
    }

    {
        DisplayListCanvas cv(o.list, Rect(0, 0, w, h), 1.f);
        cv.beginOpacity(aOut);
        cv.beginOpacity(aIn);
        cv.fillRect(r, color);
        cv.endOpacity();
        cv.endOpacity();
    }
    o.render();

    std::string where;
    const size_t bad = o.firstDiff(want, where);
    g_px += static_cast<long>(want.size());
    check(bad == 0, "嵌套组 0.6 * 0.5", bad ? where + " n=" + std::to_string(bad) : "");
}

// [4] 空组：什么都不画，目标必须一个字节都不动（包围盒为空时直接返回）
void testEmptyGroup(int w, int h) {
    Offscreen o(w, h);
    for (auto& p : o.pixels) p = 0xFF334455u;
    const std::vector<uint32_t> init = o.pixels;

    {
        DisplayListCanvas cv(o.list, Rect(0, 0, w, h), 1.f);
        cv.beginOpacity(0.5f);
        cv.endOpacity();
    }
    o.render();

    std::string where;
    const size_t bad = o.firstDiff(init, where);
    g_px += static_cast<long>(init.size());
    check(bad == 0, "空组不改目标", bad ? where : "");
}

} // namespace

int main() {
    std::mt19937 rng(20261214);

    std::printf("[1] 单图元折叠路径 vs 手算参考\n");
    const Case folds[] = {
        {"单矩形 0.5", 320, 200, Rect(20, 30, 120, 40), Color::fromHex(0x4C8DFF), 0.5f},
        {"单矩形 0.33", 320, 200, Rect(0, 0, 320, 200), Color::fromHex(0xE0A030), 0.33f},
        {"单矩形 0.2", 64, 48, Rect(-10, -10, 40, 20), Color::fromHex(0x102030), 0.2f},
        {"单矩形 0.75", 64, 48, Rect(40, 30, 60, 40), Color::fromHex(0xFFFFFF), 0.75f},
        {"单矩形 0.999", 64, 48, Rect(0, 0, 40, 20), Color::fromHex(0x00FF88), 0.999f},
        {"单矩形越界裁剪", 100, 80, Rect(-30, -30, 60, 60), Color::fromHex(0x884422), 0.5f},
        {"单矩形全越界", 100, 80, Rect(-90, -90, 20, 20), Color::fromHex(0x884422), 0.5f},
        {"单矩形 1px", 100, 80, Rect(50, 40, 1, 1), Color::fromHex(0xABCDEF), 0.5f},
    };
    for (const Case& c : folds) testFold(c, rng);

    std::printf("\n[2] 多图元离屏路径 vs 手算参考\n");
    testOffscreen({"双矩形不重叠", 320, 200, Rect(10, 10, 100, 50), Color::fromHex(0x4C8DFF), 0.5f},
                  Rect(200, 120, 80, 40), rng);
    testOffscreen({"双矩形重叠", 320, 200, Rect(30, 30, 120, 80), Color::fromHex(0x22CC88), 0.4f},
                  Rect(80, 60, 120, 80), rng);
    testOffscreen({"双矩形贴边", 256, 256, Rect(0, 0, 256, 40), Color::fromHex(0x999999), 0.6f},
                  Rect(0, 216, 256, 40), rng);

    std::printf("\n[3] 嵌套组\n");
    testNested(200, 150, Rect(20, 20, 100, 60), Color::fromHex(0x3366CC), 0.5f, 0.6f);

    std::printf("\n[4] 空组\n");
    testEmptyGroup(128, 96);

    std::printf("\n比较像素数: %ld\n%s (%d 项失败)\n", g_px, g_fails == 0 ? "ALL PASS" : "FAILED", g_fails);
    return g_fails == 0 ? 0 : 1;
}

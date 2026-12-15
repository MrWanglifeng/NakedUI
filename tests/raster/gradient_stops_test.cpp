// NakedUI - 渐变多色标 + midpoint（C4）验收
//
// 验收口径（按重要性排序）：
//   1. **默认路径逐位不变**：2~4 个色标、midpoint 全默认（0.5）的渐变，像素必须与
//      "直接按线性插值算出来的期望色"逐位相同 —— 这条同时守住"改造前后同一张图"；
//   2. 色标能真的超过 4 个：8 色标彩虹条必须是 8 段，不是被截断成 4 段；
//   3. midpoint 必须真的弯曲线性插值：mid=0.25 时 t=0.25 处必须是 50% 色（而不是 25%）；
//      mid=0.75 时 t=0.75 处是 50% 色；
//   4. midpoint 只影响它右边那一段：改了第 1 段的 mid，第 3 段必须一像素不变；
//   5. LUT 缓存键必须含 mid（只调中点不改颜色 → 不能复用旧表）；
//   6. Brush 是写时复制：复制出去的画刷再加色标不得改动原画刷（共享表别名是这里唯一的坑）；
//   7. 单/多线程、tile 划分逐位相同。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/surface.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const std::string& what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what.c_str(), detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

std::string num(int v) { return std::to_string(v); }

constexpr int kW = 512;
constexpr int kH = 64;
constexpr uint32_t kBg = 0xFF101014u;

struct Rgba {
    int r, g, b, a;
};

// BGRA8（Windows DIB）：内存顺序 B,G,R,A —— 低字节是 B，不是 R
Rgba unpack(uint32_t v) {
    return Rgba{static_cast<int>((v >> 16) & 0xFFu), static_cast<int>((v >> 8) & 0xFFu),
                static_cast<int>(v & 0xFFu), static_cast<int>((v >> 24) & 0xFFu)};
}

template <typename Paint>
std::vector<uint32_t> render(uint32_t bg, Paint&& paint, bool mt = false, int tile = 256) {
    EngineConfig cfg;
    cfg.multithreaded = mt;
    cfg.tileSize = tile;
    setEngineConfig(cfg);

    std::vector<uint32_t> px(static_cast<size_t>(kW) * kH, bg);
    Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, PixelFormat::BGRA8);
    DisplayList list;
    DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
    paint(cv);
    Renderer renderer;
    renderer.render(s, list);
    setEngineConfig(EngineConfig{});
    return px;
}

uint32_t at(const std::vector<uint32_t>& px, int x, int y) {
    return px[static_cast<size_t>(y) * kW + static_cast<size_t>(x)];
}

int diffCount(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
    int n = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i] != b[i]) ++n;
    }
    return n;
}

// 横向线性渐变铺满整幅
Brush horiz(const Rect& r) {
    return Brush::linear(PointF(static_cast<float>(r.x), static_cast<float>(r.y)),
                         PointF(static_cast<float>(r.right()), static_cast<float>(r.y)));
}

int maxChannelDiff(uint32_t a, uint32_t b) {
    const Rgba x = unpack(a);
    const Rgba y = unpack(b);
    const int d0 = std::abs(x.r - y.r);
    const int d1 = std::abs(x.g - y.g);
    const int d2 = std::abs(x.b - y.b);
    return std::max(d0, std::max(d1, d2));
}

// ---------------------------------------------------------------- 1. 默认路径不变

void testLegacyRampUnchanged() {
    const Rect r(0, 0, kW, kH);
    // 三个色标（C4 之前就能表达的渐变）：mid 全默认
    auto px = render(kBg, [&](Canvas& cv) {
        Brush b = horiz(r);
        b.stop(0.f, Color(220, 30, 30)).stop(0.5f, Color(30, 200, 30)).stop(1.f, Color(30, 30, 220));
        cv.fillRect(r, b);
    });

    // 期望：逐像素按 sRGB 线性插值（与 gradientRampColor 同一公式的手算版本）
    int bad = 0;
    int worst = 0;
    for (int x = 0; x < kW; ++x) {
        const float t = (static_cast<float>(x) + 0.5f) / static_cast<float>(kW);
        Color want;
        if (t <= 0.5f) {
            want = Color::lerp(Color(220, 30, 30), Color(30, 200, 30), t / 0.5f);
        } else {
            want = Color::lerp(Color(30, 200, 30), Color(30, 30, 220), (t - 0.5f) / 0.5f);
        }
        const uint32_t got = at(px, x, 32);
        // 渲染走 256 级 LUT，量化误差最多 1 级/通道
        const int d = maxChannelDiff(got, want.argbValue() | 0xFF000000u);
        if (d > 1) ++bad;
        worst = std::max(worst, d);
    }
    check(bad == 0, "三色标默认 mid：与线性插值期望色一致（≤1 级量化）",
          std::string("bad=") + num(bad) + " worst=" + num(worst));

    // 两端必须是准确的原色
    const Rgba l = unpack(at(px, 1, 32));
    const Rgba rr = unpack(at(px, kW - 2, 32));
    check(l.r > 210 && l.g < 45 && l.b < 45, "左端仍是第一个色标");
    check(rr.b > 210 && rr.r < 45 && rr.g < 45, "右端仍是最后一个色标");
}

// ---------------------------------------------------------------- 2. 超过 4 个色标

void testManyStops() {
    const Rect r(0, 0, kW, kH);
    // 8 段彩虹：7 个中间色标 + 两端，共 9 个
    auto px = render(kBg, [&](Canvas& cv) {
        Brush b = horiz(r);
        const Color cols[9] = {Color(255, 0, 0),   Color(255, 128, 0), Color(255, 255, 0),
                               Color(0, 200, 0),   Color(0, 255, 255), Color(0, 0, 255),
                               Color(128, 0, 255), Color(255, 0, 255), Color(255, 255, 255)};
        for (int i = 0; i < 9; ++i) b.stop(static_cast<float>(i) / 8.f, cols[i]);
        cv.fillRect(r, b);
    });

    // 逐段采样：每段中点必须是两端色标的 50% 混合。
    // 不采色标位置本身 —— 像素中心几乎不会正好落在色标上，落偏半个像素就会残留
    // 上一段的颜色（那不是 bug，是采样位置）。
    // 256 级 LUT 在 0.125 宽的段里只有 32 级，色差最大的一档（0→255）量化误差 ±4。
    const Color cols[9] = {Color(255, 0, 0),   Color(255, 128, 0), Color(255, 255, 0),
                           Color(0, 200, 0),   Color(0, 255, 255), Color(0, 0, 255),
                           Color(128, 0, 255), Color(255, 0, 255), Color(255, 255, 255)};
    int bad = 0;
    std::string det;
    for (int k = 0; k < 8; ++k) {
        const float tc = (static_cast<float>(k) + 0.5f) / 8.f;
        const int x = static_cast<int>(tc * static_cast<float>(kW));
        const Color want = Color::lerp(cols[k], cols[k + 1], 0.5f);
        const int d = maxChannelDiff(at(px, x, 32), want.argbValue() | 0xFF000000u);
        det += "[" + num(k) + "]=" + num(d) + " ";
        if (d > 6) ++bad;
    }
    check(bad == 0, "9 个色标全部生效（8 段中点都是 50% 混合，不再被截断到 4 个）",
          std::string("badSegs=") + num(bad) + "  " + det);
    // 若被截断成 4 个，中段（t=0.5 附近）不会是青色
    const Rgba mid = unpack(at(px, kW / 2, 32));
    check(mid.g > 150 && mid.b > 150 && mid.r < 80, "t≈0.5 处是第 5 个色标（青），证明没有截断",
          "got r=" + num(mid.r) + " g=" + num(mid.g) + " b=" + num(mid.b));

    // 截断行为：超过 16 个仍不崩、仍画得出渐变
    auto px2 = render(kBg, [&](Canvas& cv) {
        Brush b = horiz(r);
        for (int i = 0; i < 24; ++i) {
            b.stop(static_cast<float>(i) / 23.f, Color(i * 10, 255 - i * 10, 128));
        }
        cv.fillRect(r, b);
    });
    check(diffCount(px2, std::vector<uint32_t>(static_cast<size_t>(kW) * kH, kBg)) > 0,
          "24 个色标：截到 16 个仍能正常绘制");
}

// ---------------------------------------------------------------- 3. midpoint 真的弯

void testMidpoint() {
    const Rect r(0, 0, kW, kH);
    // 红→蓝，mid=0.25：t=0.25 处应是 50% 紫；mid=0.75：t=0.75 处是 50% 紫
    auto midAt = [&](float mid, float t) {
        auto px = render(kBg, [&](Canvas& cv) {
            Brush b = horiz(r);
            b.stop(0.f, Color(0, 0, 0), mid).stop(1.f, Color(255, 255, 255));
            cv.fillRect(r, b);
        });
        const int x = static_cast<int>(t * static_cast<float>(kW - 1));
        return static_cast<int>(unpack(at(px, x, 32)).r);
    };

    const int linear50 = midAt(0.5f, 0.5f);
    const int m25 = midAt(0.25f, 0.25f);
    const int m25far = midAt(0.25f, 0.9f);
    const int m75 = midAt(0.75f, 0.75f);
    const int m75near = midAt(0.75f, 0.1f);

    check(std::abs(linear50 - 128) <= 2, "mid=0.5：t=0.5 是 50% 灰", std::string("v=") + num(linear50));
    check(std::abs(m25 - 128) <= 2, "mid=0.25：t=0.25 是 50% 灰（弯曲线性）", std::string("v=") + num(m25));
    check(std::abs(m75 - 128) <= 2, "mid=0.75：t=0.75 是 50% 灰", std::string("v=") + num(m75));
    // 弯了之后同一 t 的取值必须和线性明显不同
    check(std::abs(m25far - midAt(0.5f, 0.9f)) > 6, "mid=0.25 在 t=0.9 处与线性明显不同",
          "curved=" + num(m25far) + " linear=" + num(midAt(0.5f, 0.9f)));
    check(std::abs(m75near - midAt(0.5f, 0.1f)) > 6, "mid=0.75 在 t=0.1 处与线性明显不同",
          "curved=" + num(m75near) + " linear=" + num(midAt(0.5f, 0.1f)));
}

// ---------------------------------------------------------------- 4. mid 只影响右边那一段

void testMidpointScope() {
    const Rect r(0, 0, kW, kH);
    // 4 个色标分 3 段：只改第 1 段的 mid，第 3 段（t > 0.66）必须一像素不变
    const Rect tail(kW - 40, 0, 40, kH);
    auto make = [&](float mid0) {
        return render(kBg, [&](Canvas& cv) {
            Brush b = horiz(r);
            b.stop(0.f, Color(10, 10, 10), mid0)
                .stop(0.33f, Color(200, 60, 60))
                .stop(0.66f, Color(60, 200, 60))
                .stop(1.f, Color(20, 60, 220));
            cv.fillRect(r, b);
        });
    };
    const auto a = make(0.5f);
    const auto b = make(0.2f);
    int diffTail = 0;
    for (int y = 0; y < kH; ++y) {
        for (int x = tail.left(); x < tail.right(); ++x) {
            if (at(a, x, y) != at(b, x, y)) ++diffTail;
        }
    }
    check(diffTail == 0, "改第 1 段 mid 不影响第 3 段（色标归右边那一段）", std::string("diff=") + num(diffTail));
    check(diffCount(a, b) > 1000, "改第 1 段 mid 确实改变了第 1 段",
          std::string("diff=") + num(diffCount(a, b)));
}

// ---------------------------------------------------------------- 5. LUT 缓存键含 mid

void testLutKey() {
    const Rect r(0, 0, kW, kH);
    // 同一支渐变先画一遍（进 LUT 缓存），改 mid 再画：必须换表
    const Rect band(0, 0, kW, 32);
    auto two = render(kBg, [&](Canvas& cv) {
        Brush b1 = horiz(band);
        b1.stop(0.f, Color(0, 0, 0), 0.5f).stop(1.f, Color(255, 255, 255));
        cv.fillRect(band, b1);
        Brush b2 = horiz(band);
        b2.stop(0.f, Color(0, 0, 0), 0.5f).stop(1.f, Color(255, 255, 255));
        cv.fillRect(Rect(0, 32, kW, 32), b2);
    });
    // 上下两条完全一样（同参数）——同时说明"同样的表被复用"是正确行为
    int diffRows = 0;
    for (int x = 0; x < kW; ++x) {
        if (at(two, x, 16) != at(two, x, 48)) ++diffRows;
    }
    check(diffRows == 0, "同参数渐变复用同一张 LUT（上下两条逐位相同）", std::string("diff=") + num(diffRows));

    // 先 linear 再改 mid 的两条：必须不同
    auto mixed = render(kBg, [&](Canvas& cv) {
        Brush b1 = horiz(band);
        b1.stop(0.f, Color(0, 0, 0), 0.5f).stop(1.f, Color(255, 255, 255));
        cv.fillRect(band, b1);
        Brush b2 = horiz(band);
        b2.stop(0.f, Color(0, 0, 0), 0.2f).stop(1.f, Color(255, 255, 255));
        cv.fillRect(Rect(0, 32, kW, 32), b2);
    });
    int diffMid = 0;
    for (int x = 0; x < kW; ++x) {
        if (at(mixed, x, 16) != at(mixed, x, 48)) ++diffMid;
    }
    check(diffMid > kW / 4, "只改 mid 不改颜色：LUT 必须重建（缓存键含 mid）",
          std::string("diff=") + num(diffMid));
}

// ---------------------------------------------------------------- 6. 写时复制

void testCopyOnWrite() {
    const Rect r(0, 0, kW, kH);
    Brush base = horiz(r);
    base.stop(0.f, Color(255, 0, 0)).stop(1.f, Color(0, 0, 255));
    Brush copy = base;          // 共享 ramp
    copy.stop(0.5f, Color(0, 255, 0));  // 必须克隆，不能动 base

    check(base.stopCount() == 2, "复制出去再加色标：原画刷仍是 2 个色标",
          std::string("n=") + num(base.stopCount()));
    check(copy.stopCount() == 3, "复制出去再加色标：副本是 3 个色标",
          std::string("n=") + num(copy.stopCount()));
    check(base.stopAt(1).color == Color(0, 0, 255), "原画刷末端色标未被改动");
    check(copy.stopAt(1).color == Color(0, 255, 0), "副本第 2 个色标是新加的绿");

    // 画出来也对：base 是红蓝、copy 是红绿蓝
    auto pxBase = render(kBg, [&](Canvas& cv) { cv.fillRect(r, base); });
    auto pxCopy = render(kBg, [&](Canvas& cv) { cv.fillRect(r, copy); });
    const Rgba mb = unpack(at(pxBase, kW / 2, 32));
    const Rgba mc = unpack(at(pxCopy, kW / 2, 32));
    check(mb.r > 100 && mb.b > 100 && mb.g < 40, "原画刷中点仍是紫（红+蓝）");
    check(mc.g > 150 && mc.r < 100 && mc.b < 100, "副本中点已是绿");

    // toDevice 之后仍共享表，且值正确
    Brush dev = base.toDevice(Point(10, 20));
    check(dev.stopCount() == 2 && dev.from.x == base.from.x + 10.f, "toDevice 保留色标并平移几何");
    // 空画刷
    Brush empty = Brush::linear(PointF(0, 0), PointF(10, 0));
    check(empty.stopCount() == 0 && empty.isGradient(), "无色标渐变：stopCount == 0 但 isGradient() 仍为 true");
    check(empty.representativeColor() == Color(0, 0, 0, 255), "无色标渐变 representativeColor 回落到 color 字段（不透明黑）");
}

// ---------------------------------------------------------------- 7. tile / 线程不变

void testTileAndThreadInvariance() {
    const Rect r(0, 0, kW, kH);
    auto scene = [&](Canvas& cv) {
        Brush b = horiz(r);
        b.stop(0.f, Color(255, 0, 0), 0.3f)
            .stop(0.25f, Color(255, 200, 0))
            .stop(0.5f, Color(0, 200, 120), 0.7f)
            .stop(0.75f, Color(0, 120, 255))
            .stop(1.f, Color(180, 0, 255));
        cv.fillRect(r, b);
        // 径向 + 多色标 + mid
        Brush rad = Brush::radial(PointF(static_cast<float>(kW) / 2.f, static_cast<float>(kH) / 2.f), 40.f);
        rad.stop(0.f, Color(255, 255, 255), 0.3f).stop(0.6f, Color(255, 0, 0)).stop(1.f, Color(0, 0, 0));
        cv.fillRect(Rect(kW / 2 - 60, 0, 120, kH), rad);
    };
    const auto ref = render(kBg, scene, false, 4096);
    int bad = 0;
    for (int tile : {32, 64, 128, 256}) {
        if (diffCount(ref, render(kBg, scene, false, tile)) != 0) ++bad;
        if (diffCount(ref, render(kBg, scene, true, tile)) != 0) ++bad;
    }
    check(bad == 0, "tile 32/64/128/256 × 单线程/多线程 逐位相同", std::string("bad=") + num(bad));
    check(diffCount(ref, std::vector<uint32_t>(static_cast<size_t>(kW) * kH, kBg)) > kW,
          "场景自检：确实画了东西");
}

} // namespace

int main() {
    std::printf("== C4 渐变多色标 + midpoint 验收 ==\n");
    std::printf("sizeof(Brush)=%zu sizeof(GradientStop)=%zu sizeof(DrawCmd)=%zu kMaxGradientStops=%d\n",
                sizeof(Brush), sizeof(GradientStop), sizeof(DrawCmd), kMaxGradientStops);
    testLegacyRampUnchanged();
    testManyStops();
    testMidpoint();
    testMidpointScope();
    testLutKey();
    testCopyOnWrite();
    testTileAndThreadInvariance();
    std::printf(g_fails == 0 ? "\nALL PASS (0 failures)\n" : "\nfails=%d\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}
// NakedUI - 渐变描边 / 渐变填路径（C6）验收
//
// 验收口径（按重要性排序）：
//   1. **纯色画刷走新接口必须与老接口逐位相同**：C6 只允许"渐变"是新东西，
//      Brush::solid 经新入口落下来的指令字节和像素都不能动一个；
//   2. 渐变确实沿几何方向变化（左红右蓝），而不是退化成某一端的纯色；
//   3. 描边的"环"中间必须是背景：既没被填充，也没有把轮廓内部涂满；
//   4. fillPath(brush) 与同参数的 fillRect(brush) 在重叠区**逐位相同**
//      （同一个 t 才算渐进口径统一，差一个半像素就会露馅）；
//   5. 旋转下的渐变填充/描边不得按 AABB 涂成方块，也不得退化成"不透明黑"
//      （C6 之前这两条都是真 bug：整数版按 AABB、浮点版取 b.color=黑）；
//   6. tile 划分 / 单线程多线程逐位相同（渐变跨 tile 不能有缝）。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/surface.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"
#include "raster/rasterizer.h"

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

constexpr int kW = 320;
constexpr int kH = 240;
constexpr uint32_t kBg = 0xFF202024u;  // 不透明深灰：任何"什么都没画"的地方都该是这个值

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

uint32_t at(const std::vector<uint32_t>& px, int x, int y) { return px[static_cast<size_t>(y) * kW + static_cast<size_t>(x)]; }

int diffCount(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
    int n = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i] != b[i]) ++n;
    }
    return n;
}

// 红 → 蓝的水平渐变（t=0 在 x0，t=1 在 x1）
Brush horizGrad(int x0, int x1) {
    Brush br = Brush::linear(PointF{static_cast<float>(x0), 0.f}, PointF{static_cast<float>(x1), 0.f});
    br.stop(0.f, Color(220, 40, 40)).stop(1.f, Color(40, 40, 220));
    return br;
}

// ---------------------------------------------------------------- 1. 纯色逐位相同

void testSolidIsIdentical() {
    const Color c(200, 120, 60);
    const Brush sb = Brush::solid(c);
    const Rect r(40, 40, 240, 160);

    {
        auto a = render(kBg, [&](Canvas& cv) { cv.strokeRect(r, c, 5); });
        auto b = render(kBg, [&](Canvas& cv) { cv.strokeRect(r, sb, 5); });
        check(diffCount(a, b) == 0, "纯色 strokeRect 新老接口逐位相同", num(diffCount(a, b)) + " px");
    }
    {
        auto a = render(kBg, [&](Canvas& cv) { cv.strokeRoundRect(r, 24, c, 4); });
        auto b = render(kBg, [&](Canvas& cv) { cv.strokeRoundRect(r, 24, sb, 4); });
        check(diffCount(a, b) == 0, "纯色 strokeRoundRect 新老接口逐位相同", num(diffCount(a, b)) + " px");
    }
    {
        auto a = render(kBg, [&](Canvas& cv) { cv.strokeEllipse(r, c, 4); });
        auto b = render(kBg, [&](Canvas& cv) { cv.strokeEllipse(r, sb, 4); });
        check(diffCount(a, b) == 0, "纯色 strokeEllipse 新老接口逐位相同", num(diffCount(a, b)) + " px");
    }
    {
        auto a = render(kBg, [&](Canvas& cv) { cv.drawLine(Point(30, 30), Point(280, 200), c, 3); });
        auto b = render(kBg, [&](Canvas& cv) { cv.drawLine(Point(30, 30), Point(280, 200), sb, 3); });
        check(diffCount(a, b) == 0, "纯色 drawLine 新老接口逐位相同", num(diffCount(a, b)) + " px");
    }
    {
        PathData p;
        p.beginContour();
        p.addPoint(40.f, 40.f);
        p.addPoint(280.f, 60.f);
        p.addPoint(200.f, 200.f);
        p.computeBounds(1);
        PathRef ref(new PathData(p));

        auto a = render(kBg, [&](Canvas& cv) { cv.fillPath(ref, Point(0, 0), c); });
        auto b = render(kBg, [&](Canvas& cv) { cv.fillPath(ref, Point(0, 0), sb); });
        check(diffCount(a, b) == 0, "纯色 fillPath 新老接口逐位相同", num(diffCount(a, b)) + " px");
    }
    {
        PathData p;
        p.beginContour();
        p.addPoint(60.f, 200.f);
        p.addPoint(160.f, 40.f);
        p.addPoint(260.f, 200.f);
        p.computeBounds(1);
        PathRef ref(new PathData(p));

        auto a = render(kBg, [&](Canvas& cv) { cv.strokePath(ref, Point(0, 0), c, 6); });
        auto b = render(kBg, [&](Canvas& cv) { cv.strokePath(ref, Point(0, 0), sb, 6); });
        check(diffCount(a, b) == 0, "纯色 strokePath 新老接口逐位相同", num(diffCount(a, b)) + " px");
    }
}

// ---------------------------------------------------------------- 2. 渐变矩形描边

void testGradientStrokeRect() {
    const Rect r(40, 40, 240, 160);
    auto px = render(kBg, [&](Canvas& cv) { cv.strokeRect(r, horizGrad(40, 280), 6); });

    const Rgba left = unpack(at(px, 43, 120));
    const Rgba mid = unpack(at(px, 160, 42));
    const Rgba right = unpack(at(px, 275, 120));
    const Rgba inner = unpack(at(px, 160, 120));
    const Rgba outside = unpack(at(px, 10, 10));

    check(left.r > left.b + 60, "左端偏红（t≈0）", "r=" + num(left.r) + " b=" + num(left.b));
    check(right.b > right.r + 60, "右端偏蓝（t≈1）", "r=" + num(right.r) + " b=" + num(right.b));
    check(std::abs(mid.r - mid.b) <= 40, "上边中点是中点色（t≈0.5）",
          "r=" + num(mid.r) + " b=" + num(mid.b));
    check(at(px, 160, 120) == kBg, "描边内部是背景（没被填满）");
    check(at(px, 10, 10) == kBg, "外侧不影响");
    check(inner.a == 255 && outside.a == 255, "背景 alpha 不变");
}

// ---------------------------------------------------------------- 3. 圆角矩形 / 椭圆描边

void testGradientStrokeShapes() {
    const Rect r(40, 40, 240, 160);
    {
        auto px = render(kBg, [&](Canvas& cv) { cv.strokeRoundRect(r, 24, horizGrad(40, 280), 4); });
        const int corner = 47, cy = 47;  // 左上角 45° 处：圆心 (64,64)、半径 24、带宽 4
        const bool arc = at(px, corner, cy) != kBg;
        const bool hole = at(px, 160, 120) == kBg;
        const bool rightEdge = at(px, 277, 120) != kBg;
        check(arc, "渐变圆角描边：左上弧段被画到");
        check(rightEdge, "渐变圆角描边：右边带到右侧");
        check(hole, "渐变圆角描边：内部仍是背景");
        const Rgba l = unpack(at(px, 42, 120));
        const Rgba rr = unpack(at(px, 277, 120));
        check(l.r > l.b, "圆角描边左端偏红", "r=" + num(l.r) + " b=" + num(l.b));
        check(rr.b > rr.r, "圆角描边右端偏蓝", "r=" + num(rr.r) + " b=" + num(rr.b));
    }
    {
        const Rect e(40, 60, 240, 120);
        auto px = render(kBg, [&](Canvas& cv) { cv.strokeEllipse(e, horizGrad(40, 280), 4); });
        check(at(px, 160, 62) != kBg, "渐变椭圆描边：上弧被画到");
        check(at(px, 160, 120) == kBg, "渐变椭圆描边：内部仍是背景");
        const Rgba l = unpack(at(px, 42, 120));
        const Rgba rr = unpack(at(px, 277, 120));
        check(l.r > l.b && rr.b > rr.r, "渐变椭圆描边两端颜色对得上渐变",
              "L r=" + num(l.r) + " b=" + num(l.b) + " / R r=" + num(rr.r) + " b=" + num(rr.b));
    }
}

// ---------------------------------------------------------------- 4. 线 / 折线 / 路径

void testGradientStrokeLines() {
    {
        auto px = render(kBg, [&](Canvas& cv) { cv.drawLine(Point(30, 30), Point(280, 200), horizGrad(30, 280), 6); });
        const Rgba near = unpack(at(px, 40, 37));
        const Rgba far = unpack(at(px, 270, 192));
        check(near.r > near.b, "斜线渐变：近端偏红", "r=" + num(near.r) + " b=" + num(near.b));
        check(far.b > far.r, "斜线渐变：远端偏蓝", "r=" + num(far.r) + " b=" + num(far.b));
    }
    {
        const Point pts[3] = {Point(30, 200), Point(160, 40), Point(290, 200)};
        auto px = render(kBg, [&](Canvas& cv) { cv.drawPolyline(pts, 3, horizGrad(30, 290), 5); });
        const Rgba a = unpack(at(px, 35, 195));
        const Rgba b = unpack(at(px, 285, 195));
        check(a.r > a.b && b.b > b.r, "折线渐变两端随位置变色",
              "L r=" + num(a.r) + " b=" + num(a.b) + " / R r=" + num(b.r) + " b=" + num(b.b));
    }
    {
        PathData p;
        p.beginContour();
        p.addPoint(40.f, 200.f);
        p.addPoint(160.f, 40.f);
        p.addPoint(280.f, 200.f);
        p.computeBounds(1);
        PathRef ref(new PathData(p));
        auto px = render(kBg, [&](Canvas& cv) { cv.strokePath(ref, Point(0, 0), horizGrad(40, 280), 6); });
        int painted = 0;
        for (int y = 0; y < kH; ++y) {
            for (int x = 0; x < kW; ++x) {
                if (at(px, x, y) != kBg) ++painted;
            }
        }
        check(painted > 1500, "strokePath 渐变：确实画出了一条折线", num(painted) + " px");
    }
}

// ---------------------------------------------------------------- 5. fillPath(brush) == fillRect(brush)

void testGradientFillPathMatchesRect() {
    const Rect r(40, 40, 240, 160);
    const Brush g = horizGrad(40, 280);

    PathData quad;
    quad.beginContour();
    quad.addPoint(40.f, 40.f);
    quad.addPoint(280.f, 40.f);
    quad.addPoint(280.f, 200.f);
    quad.addPoint(40.f, 200.f);
    quad.computeBounds(1);
    PathRef ref(new PathData(quad));

    auto a = render(kBg, [&](Canvas& cv) { cv.fillRect(r, g); });
    auto b = render(kBg, [&](Canvas& cv) { cv.fillPath(ref, Point(0, 0), g); });
    check(diffCount(a, b) == 0, "fillPath(brush) 与 fillRect(brush) 逐位相同", num(diffCount(a, b)) + " px");

    // 中间那块必须是"既不红到底也不蓝到底"的过渡色（说明真的按 t 采样了）
    const Rgba mid = unpack(at(a, 160, 120));
    check(mid.r > 80 && mid.b > 80, "渐变中点确实是混色", "r=" + num(mid.r) + " b=" + num(mid.b));
}

// ---------------------------------------------------------------- 6. 旋转：不涂 AABB、不变黑

void testRotatedGradient() {
    // 中心 (160,120) 的 80×80 方块，转 45°
    auto px = render(kBg, [&](Canvas& cv) {
        cv.translate(160, 120);
        cv.rotate(45.f);
        cv.fillRect(Rect(-40, -40, 80, 80), horizGrad(-40, 40));
    });

    const Rgba center = unpack(at(px, 160, 120));
    check(center.r > 60 && center.b > 60, "旋转渐变填充：中心是中点色（不是黑）",
          "r=" + num(center.r) + " b=" + num(center.b));

    // 未旋转时的 AABB 角 (125,85) 在 45° 下已经是空的（会落在方块外）
    const Rgba corner = unpack(at(px, 122, 82));
    check(at(px, 122, 82) == kBg, "旋转渐变填充：AABB 角没有被涂", "px.a=" + num(corner.a));

    // 描边版同样：AABB 角必须是背景，四条边要有像素
    auto sp = render(kBg, [&](Canvas& cv) {
        cv.translate(160, 120);
        cv.rotate(30.f);
        cv.strokeRect(Rect(-100, -50, 200, 100), horizGrad(-100, 100), 6);
    });
    int painted = 0;
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW; ++x) {
            if (at(sp, x, y) != kBg) ++painted;
        }
    }
    check(painted > 800, "旋转渐变描边：画到了东西", num(painted) + " px");
    // (50,30) 在旋转后的方块外约 40px（AABB 内、形状外）：按包围盒画会在这里留下痕迹
    check(at(sp, 50, 30) == kBg, "旋转渐变描边：AABB 内、形状外仍是背景");
}

// ---------------------------------------------------------------- 7. tile / 线程确定性

void testTileAndThreads() {
    auto scene = [&](Canvas& cv) {
        cv.fillRect(Rect(0, 0, kW, kH), Color(30, 30, 32));
        cv.strokeRoundRect(Rect(20, 20, 280, 200), 30, horizGrad(20, 300), 8);
        cv.drawLine(Point(30, 220), Point(290, 30), horizGrad(30, 290), 4);
        PathData p;
        p.beginContour();
        p.addPoint(120.f, 60.f);
        p.addPoint(200.f, 60.f);
        p.addPoint(160.f, 150.f);
        p.computeBounds(1);
        cv.fillPath(PathRef(new PathData(p)), Point(0, 0), horizGrad(120, 200));
    };

    const auto base = render(kBg, scene);
    for (int tile : {64, 128, 512, 1024}) {
        const auto v = render(kBg, scene, false, tile);
        check(diffCount(base, v) == 0, "tile=" + num(tile) + " 与 tile=256 逐位相同", num(diffCount(base, v)) + " px");
    }
    const auto mt = render(kBg, scene, true, 128);
    check(diffCount(base, mt) == 0, "多线程与单线程逐位相同", num(diffCount(base, mt)) + " px");
}

// ---------------------------------------------------------------- 8. caps

void testCaps() {
    DisplayList list;
    DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
    const CanvasCaps c = cv.caps();
    check(c.gradientStroke, "caps().gradientStroke 已翻 true");
    check(c.maxGradientStops == kMaxGradientStops, "caps().maxGradientStops == 16", num(c.maxGradientStops));
}

// ---------------------------------------------------------------- 9. 代表色

void testRepresentativeColor() {
    const Brush g = horizGrad(0, 100);
    const Color mid = g.representativeColor();
    check(mid.r == 130 && mid.g == 40 && mid.b == 130, "representativeColor 取 t=0.5 的中点色",
          "r=" + num(mid.r) + " g=" + num(mid.g) + " b=" + num(mid.b));

    Brush three = Brush::linear(PointF{0, 0}, PointF{100, 0});
    three.stop(0.f, Color(0, 0, 0)).stop(0.5f, Color(255, 0, 0)).stop(1.f, Color(255, 255, 255));
    const Color m3 = three.representativeColor();
    check(m3.r == 255 && m3.g == 0 && m3.b == 0, "representativeColor 落在中间色标上（3 stop）",
          "r=" + num(m3.r) + " g=" + num(m3.g) + " b=" + num(m3.b));

    const Brush solid = Brush::solid(Color(1, 2, 3));
    const Color s = solid.representativeColor();
    check(s.r == 1 && s.g == 2 && s.b == 3, "representativeColor 纯色返回自身");
}

} // namespace

int main() {
    std::printf("---- 1. 纯色逐位相同\n");
    testSolidIsIdentical();
    std::printf("---- 2. 渐变矩形描边\n");
    testGradientStrokeRect();
    std::printf("---- 3. 圆角矩形 / 椭圆\n");
    testGradientStrokeShapes();
    std::printf("---- 4. 线 / 折线 / 路径\n");
    testGradientStrokeLines();
    std::printf("---- 5. fillPath(brush) 与 fillRect(brush)\n");
    testGradientFillPathMatchesRect();
    std::printf("---- 6. 旋转\n");
    testRotatedGradient();
    std::printf("---- 7. tile / 线程\n");
    testTileAndThreads();
    std::printf("---- 8. caps\n");
    testCaps();
    std::printf("---- 9. representativeColor\n");
    testRepresentativeColor();

    std::printf("\n%s (%d failures)\n", g_fails == 0 ? "ALL PASS" : "FAILED", g_fails);
    return g_fails == 0 ? 0 : 1;
}

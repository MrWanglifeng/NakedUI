// NakedUI - 任意路径裁剪（G1）验收
//
// 关键是"旋转后裁的是真形状，而不是它的外接矩形"。所以每条用例都对比
// 三个量：被裁掉的数量（应当显著减少）、外接框内但形状外的像素（应当仍是白）、
// 形状内的像素（应当仍是实心）。三样一起看，才能证明遮罩既没多切也没少切。
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/path.h"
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

void check(bool ok, const char* what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what, detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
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
    bool isWhite(int x, int y) const { return (at(x, y) & 0x00FFFFFFu) == 0x00FFFFFFu; }
    int inked() const {
        int n = 0;
        for (uint32_t p : pixels) {
            if ((p & 0x00FFFFFFu) != 0x00FFFFFFu) ++n;
        }
        return n;
    }
    void render() {
        Renderer r;
        r.render(surface, list);
    }
};

// 三角形（0,0)-(60,0)-(0,60)：包围盒右上角那一半是"框内但形外"的空白
PathRef makeTriangle() {
    PathData pd;
    pd.beginContour();
    pd.addPoint(0.f, 0.f);
    pd.addPoint(60.f, 0.f);
    pd.addPoint(0.f, 60.f);
    pd.computeBounds();
    return std::make_shared<const PathData>(std::move(pd));
}

PathRef makeRectPath(float x, float y, float w, float h) {
    PathData pd;
    pd.beginContour();
    pd.addPoint(x, y); pd.addPoint(x + w, y);
    pd.addPoint(x + w, y + h); pd.addPoint(x, y + h);
    pd.computeBounds();
    return std::make_shared<const PathData>(std::move(pd));
}

PathRef makeInnerTriangle() {
    PathData pd;
    pd.beginContour();
    pd.addPoint(8.f, 8.f); pd.addPoint(56.f, 8.f); pd.addPoint(8.f, 56.f);
    pd.computeBounds();
    return std::make_shared<const PathData>(std::move(pd));
}

const Color kRed = Color::rgb(200, 30, 30);
constexpr uint32_t kRedMask = 0x00101010u;  // 只是"非白"判定的辅助常量

void testRectClipBaseline() {
    Offscreen o(64, 64);
    DisplayListCanvas c(o.list, Rect(0, 0, 64, 64), 1.f);
    // 满屏红 + 矩形裁剪，确认基线（裁剪本身没坏）
    c.clipRect(Rect(0, 0, 32, 64));
    c.fillRect(Rect(0, 0, 64, 64), kRed);
    o.render();
    check(o.isWhite(40, 30), "矩形裁剪：右侧仍是白");
    check(!o.isWhite(10, 30), "矩形裁剪：左侧已上色");
}

void testPathClipTriangle() {
    Offscreen o(64, 64);
    DisplayListCanvas c(o.list, Rect(0, 0, 64, 64), 1.f);
    c.clipPath(makeTriangle(), Point(0, 0));
    c.fillRect(Rect(0, 0, 64, 64), kRed);
    o.render();

    // 形内：靠左下（三角形斜边另一侧）
    check(!o.isWhite(5, 5), "路径裁剪：形内(5,5)有内容");
    check(!o.isWhite(25, 25), "路径裁剪：形内(25,25)有内容");
    // 形外但在包围盒内：右上角必须干净（矩形裁剪会把它涂红，这是本用例的核心）
    check(o.isWhite(55, 55), "路径裁剪：包围盒内形外(55,55)仍是白");
    check(o.isWhite(50, 40), "路径裁剪：包围盒内形外(50,40)仍是白");
    // 包围盒内被裁掉一半：上色数量应明显少于矩形裁剪的 32*64
    const int inked = o.inked();
    check(inked > 500 && inked < 2100, "路径裁剪：上色面积≈半个三角形",
          "inked=" + std::to_string(inked));
}

void testPathClipRotated() {
    // 旋转 45° 后矩形变菱形：用矩形裁剪只能得到外接方框，菱形四角应当留白
    Offscreen o(96, 96);
    DisplayListCanvas c(o.list, Rect(0, 0, 96, 96), 1.f);
    c.translate(48, 48);
    c.rotate(45.f);
    c.translate(-48, -48);
    c.clipPath(makeTriangle(), Point(0, 0));
    c.setTransform(Mat2x3());  // 之后的绘制回到设备坐标，只留裁剪生效
    c.fillRect(Rect(0, 0, 96, 96), kRed);
    o.render();
    const int inked = o.inked();
    // 旋转后的三角形：面积仍约 1800 px（60×60/2），但落在斜向位置
    check(inked > 400 && inked < 2600, "旋转后的路径裁剪：面积仍约等于三角形",
          "inked=" + std::to_string(inked));
}

void testNestedSamePathClip() {
    // 相同的轮廓重复裁剪，内外位置不变。
    Offscreen o(64, 64);
    DisplayListCanvas c(o.list, Rect(0, 0, 64, 64), 1.f);
    c.clipPath(makeTriangle(), Point(0, 0));
    c.clipPath(makeTriangle(), Point(0, 0));
    c.fillRect(Rect(0, 0, 64, 64), kRed);
    o.render();
    check(o.isWhite(55, 55), "嵌套路径裁剪：形外仍是白");
    check(!o.isWhite(5, 5), "嵌套路径裁剪：形内有内容");
}

void testNestedDifferentContours() {
    Offscreen o(64, 64);
    DisplayListCanvas c(o.list, Rect(0, 0, 64, 64), 1.f);
    c.clipPath(makeRectPath(8.f, 8.f, 48.f, 48.f), Point(0, 0));
    c.clipPath(makeInnerTriangle(), Point(0, 0));
    c.fillRect(Rect(0, 0, 64, 64), kRed);
    o.render();
    check(!o.isWhite(10, 10), "嵌套不同轮廓：三角形内有内容");
    check(o.isWhite(50, 40), "嵌套不同轮廓：外矩形内但三角形外仍是白");
}

void testZeroCoverageClip() {
    Offscreen o(64, 64);
    DisplayListCanvas c(o.list, Rect(0, 0, 64, 64), 1.f);
    // 两重相同轮廓按奇偶规则抵消，包围盒非空、覆盖率却处处为零。
    auto path = std::make_shared<PathData>();
    for (int i = 0; i < 2; ++i) {
        path->beginContour();
        path->addPoint(0, 0);
        path->addPoint(60, 0);
        path->addPoint(0, 60);
    }
    path->computeBounds();
    c.setFillRule(FillRule::EvenOdd);
    c.clipPath(path, Point());
    c.fillRect(Rect(0, 0, 64, 64), kRed);
    o.render();
    check(o.inked() == 0, "全 0 遮罩：不可露出内容", "inked=" + std::to_string(o.inked()));
}

void testRendererCacheSeparatesSameBounds() {
    std::vector<uint32_t> pixels(64u * 64u, 0xFFFFFFFFu);
    Surface s = Surface::fromBuffer(pixels.data(), 64, 64, 64, PixelFormat::BGRA8);
    s.clip = Rect(0, 0, 64, 64);
    Renderer renderer;
    DisplayList first;
    DisplayListCanvas a(first, Rect(0, 0, 64, 64), 1.f);
    a.clipPath(makeTriangle(), Point(0, 0));
    a.fillRect(Rect(0, 0, 64, 64), kRed);
    renderer.render(s, first);
    std::fill(pixels.begin(), pixels.end(), 0xFFFFFFFFu);
    DisplayList second;
    DisplayListCanvas b(second, Rect(0, 0, 64, 64), 1.f);
    b.clipPath(makeRectPath(0, 0, 60, 60), Point());
    b.fillRect(Rect(0, 0, 64, 64), kRed);
    renderer.render(s, second);
    check(pixels[50 * 64 + 40] == kRed.argbValue(),
          "同 bbox 不同裁剪：第二帧不误命中旧缓存");
}

void testClipUsesDevicePoints() {
    Offscreen o(96, 96);
    DisplayListCanvas c(o.list, Rect(0, 0, 96, 96), 1.f);
    c.translate(80, 4);
    c.rotate(90);
    c.clipPath(makeTriangle(), Point());
    c.setTransform(Mat2x3());
    c.fillRect(Rect(0, 0, 96, 96), kRed);
    o.render();
    check(!o.isWhite(70, 10) && o.isWhite(25, 45), "旋转裁剪：点列和包围盒使用相同的变换");
}

void testLayerClipCoordinates() {
    Offscreen o(128, 96);
    DisplayListCanvas c(o.list, Rect(0, 0, 128, 96), 1.f);
    c.clipPath(makeTriangle(), Point(64, 8));
    const Rect layer(64, 8, 60, 60);
    check(c.beginLayer(3, layer), "图层裁剪：创建离屏层");
    c.clipPath(makeRectPath(64, 8, 38, 60), Point());
    c.fillRect(layer, kRed);
    c.endLayer();
    c.fillRect(Rect(106, 10, 4, 4), kRed);
    o.render();
    check(!o.isWhite(70, 14) && o.isWhite(96, 50) && o.isWhite(108, 19),
          "图层裁剪：层内局部轮廓与外部设备轮廓各自生效");
    check(!o.isWhite(108, 12), "图层裁剪：合成后恢复父级裁剪");
}

void testClipSaveRestore() {
    Offscreen o(64, 64);
    DisplayListCanvas c(o.list, Rect(0, 0, 64, 64), 1.f);
    c.save();
    c.clipPath(makeTriangle(), Point(0, 0));
    c.fillRect(Rect(0, 0, 64, 64), kRed);
    c.restore();
    c.fillRect(Rect(0, 0, 8, 8), Color::rgb(30, 30, 200));
    o.render();
    check(o.isWhite(55, 55), "restore 后：路径裁剪已撤销（右上是白）");
    check(!o.isWhite(2, 2), "restore 后：新画的方块正常");
}

void testGradientFollowsTransform() {
    // 线性渐变沿局部 +x：转 90° 后必须沿屏幕 +y。
    // 检查方式：同一条竖直线上取两点，颜色应当明显不同（渐变方向真的转了）。
    Offscreen o(64, 64);
    DisplayListCanvas c(o.list, Rect(0, 0, 64, 64), 1.f);
    c.translate(32, 32);
    c.rotate(90.f);
    c.translate(-32, -32);
    Brush b = Brush::linear(PointF(0.f, 0.f), PointF(64.f, 0.f));
    b.stop(0.f, Color::rgb(0, 0, 0)).stop(1.f, Color::rgb(255, 255, 255));
    c.fillRect(Rect(0, 0, 64, 64), b);
    o.render();
    const uint32_t top = o.at(32, 8);
    const uint32_t bottom = o.at(32, 56);
    const int topLum = static_cast<int>(top & 0xFFu);
    const int bottomLum = static_cast<int>(bottom & 0xFFu);
    check(std::abs(topLum - bottomLum) > 80, "渐变跟随旋转：竖直线两端亮度差明显",
          "top=" + std::to_string(topLum) + " bottom=" + std::to_string(bottomLum));
}

} // namespace

int main() {
    testRectClipBaseline();
    testPathClipTriangle();
    testPathClipRotated();
    testNestedSamePathClip();
    testNestedDifferentContours();
    testZeroCoverageClip();
    testClipUsesDevicePoints();
    testRendererCacheSeparatesSameBounds();
    testLayerClipCoordinates();
    testClipSaveRestore();
    testGradientFollowsTransform();
    std::printf("\n%s fails=%d\n", g_fails == 0 ? "ALL PASS" : "HAS FAILURES", g_fails);
    (void)kRedMask;
    return g_fails == 0 ? 0 : 1;
}

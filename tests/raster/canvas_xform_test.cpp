// NakedUI - 变换栈与描边验收
//
// 这一套是"像素级"的：录一条指令 → Renderer 画到离屏 Surface → 检查像素落点。
// 变换最容易出的错不是崩溃，而是"看起来转了但位置偏一格"，只有查像素才发现。
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/image.h"
#include "nakedui/graphics/stroke.h"
#include "nakedui/graphics/surface.h"
#include "nakedui/graphics/transform.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"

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

void testMatrix() {
    std::printf("\n[1] 矩阵语义\n");
    // translate 之后 rotate：先转后移（Qt 语义）
    Mat2x3 m = Mat2x3::translation(10.f, 0.f) * Mat2x3::rotation(90.f);
    const PointF p = m.apply(PointF{1.f, 0.f});
    check(std::fabs(p.x - 10.f) < 0.01f && std::fabs(p.y - 1.f) < 0.01f, "先转 90° 再平移 (1,0)->(10,1)",
          "got " + std::to_string(p.x) + "," + std::to_string(p.y));

    check(Mat2x3::identity().isIdentity(), "单位矩阵判定");
    check(Mat2x3::translation(3.f, 4.f).isTranslation(), "纯平移判定");
    check(!Mat2x3(Mat2x3::rotation(45.f)).isAxisAligned(), "45° 不是轴对齐");
    check(Mat2x3(Mat2x3::rotation(90.f)).isAxisSwap(), "90° 是轴交换换而非轴对齐");

    Mat2x3 rt = Mat2x3::rotation(90.f);
    check(std::fabs(rt.angleDegrees() - 90.f) < 0.01f, "90° 角度还原", std::to_string(rt.angleDegrees()));
    Mat2x3 r30 = Mat2x3::rotation(30.f);
    check(std::fabs(r30.angleDegrees() - 30.f) < 0.01f, "30° 角度还原", std::to_string(r30.angleDegrees()));

    Mat2x3 inv;
    const bool ok = (Mat2x3::translation(5.f, 7.f) * Mat2x3::rotation(37.f) * Mat2x3::scaling(1.5f, 0.5f)).invert(inv);
    check(ok, "可逆");
    const PointF q = (Mat2x3::translation(5.f, 7.f) * Mat2x3::rotation(37.f) * Mat2x3::scaling(1.5f, 0.5f))
                         .apply(PointF{3.f, -2.f});
    const PointF back = inv.apply(q);
    check(std::fabs(back.x - 3.f) < 0.01f && std::fabs(back.y + 2.f) < 0.01f, "逆矩阵还原点");

    // 90° 旋转后包围盒长宽互换
    const RectF b = Mat2x3::rotation(90.f).mapRectF(Rect(0, 0, 20, 10));
    check(std::fabs(b.w - 10.f) < 0.01f && std::fabs(b.h - 20.f) < 0.01f, "90° 包围盒换长宽",
          std::to_string(b.w) + "x" + std::to_string(b.h));
}

void testFastPaths() {
    std::printf("\n[2] 快路不被破坏\n");
    {
        Offscreen c(80, 80);
        DisplayListCanvas canvas(c.list, Rect(0, 0, 80, 80), 1.f);
        canvas.translate(10, 12);
        canvas.fillRect(Rect(0, 0, 20, 20), Color(255, 0, 0, 255));
        check(c.list.cmds.size() == 1, "一条指令");
        const DrawCmd& cmd = c.list.cmds[0];
        check(cmd.type == CmdType::FillRect, "纯平移仍是 FillRect 快路");
        check(cmd.rect.x == 10 && cmd.rect.y == 12 && cmd.rect.w == 20, "平移量进设备矩形",
              std::to_string(cmd.rect.x) + "," + std::to_string(cmd.rect.y));
    }
    {
        Offscreen c(80, 80);
        DisplayListCanvas canvas(c.list, Rect(0, 0, 80, 80), 1.f);
        canvas.translate(40, 40);
        canvas.rotate(90.f);
        canvas.fillRect(Rect(-5, -5, 10, 10), Color(0, 0, 255, 255));
        check(c.list.cmds.size() == 1 && c.list.cmds[0].type == CmdType::FillRect,
              "90° 旋转仍是矩形快路");
        const Rect& r = c.list.cmds[0].rect;
        check(r.w == 10 && r.h == 10 && r.x == 35 && r.y == 35, "90° 后方块落在原位",
              std::to_string(r.x) + "," + std::to_string(r.y) + " " + std::to_string(r.w));
    }
    {
        Offscreen c(80, 80);
        DisplayListCanvas canvas(c.list, Rect(0, 0, 80, 80), 1.f);
        canvas.translate(20, 20);
        canvas.rotate(45.f);
        canvas.fillRect(Rect(0, 0, 20, 20), Color(255, 0, 0, 255));
        check(c.list.cmds.size() == 1 && c.list.cmds[0].type == CmdType::FillPath,
              "45° 填充退化成路径");
        check(c.list.cmds[0].path && c.list.cmds[0].path->pointCount() == 4, "路径仍是四个角");
    }
}

void testRotatedPixels() {
    std::printf("\n[3] 旋转后的像素落点\n");
    {
        Offscreen c(100, 100);
        DisplayListCanvas canvas(c.list, Rect(0, 0, 100, 100), 1.f);
        // 绕 (50,50) 转 45°，画一个 20x20 的红方块 → 变成菱形
        canvas.translate(50, 50);
        canvas.rotate(45.f);
        canvas.translate(-50, -50);
        canvas.fillRect(Rect(40, 40, 20, 20), Color(255, 0, 0, 255));
        c.render();
        const uint32_t center = c.at(50, 50);
        check(((center >> 16) & 0xFFu) > 240 && (center & 0xFFu) < 20, "菱形中心是红",
              std::to_string(center));
        check(c.isWhite(41, 41), "原方块角点被让空（真的转了）");
        check(!c.isWhite(50, 37), "菱形上顶点有墨");
        check(!c.isWhite(50, 63), "菱形下顶点有墨");
        check(c.isWhite(50, 30), "菱形外仍是底色");
    }
    {
        // 任意角度位图：4x4 纯红图，转 30° 摆到中心
        Offscreen c(80, 80);
        DisplayListCanvas canvas(c.list, Rect(0, 0, 80, 80), 1.f);
        const ImageRef img = makeSolidImage(4, 4, Color(255, 0, 0, 255));
        canvas.translate(40, 40);
        canvas.rotate(30.f);
        canvas.drawImage(img, Rect(0, 0, 4, 4), Rect(-20, -20, 40, 40), 1.f, true);
        check(c.list.cmds.size() == 1, "一条位图指令");
        check(c.list.cmds[0].hasXform, "带变换标记");
        c.render();
        const uint32_t center = c.at(40, 40);
        check(((center >> 16) & 0xFFu) > 240, "中心是红", std::to_string(center));
        check(c.isWhite(40, 10), "旋转后不再占满方框（角上留白）");
        check(!c.isWhite(28, 40), "旋转后的水平方向仍覆盖");
    }
}

void testDashAndCaps() {
    std::printf("\n[4] 虚线 / 线帽 / 拐角\n");
    {
        Offscreen c(120, 40);
        DisplayListCanvas canvas(c.list, Rect(0, 0, 120, 40), 1.f);
        StrokeStyle st;
        st.dashes = {6.f, 6.f};
        canvas.setStrokeStyle(st);
        canvas.drawLine(Point(10, 20), Point(110, 20), Color(0, 0, 0, 255), 2);
        check(c.list.cmds.size() == 1 && c.list.cmds[0].type == CmdType::FillPath, "虚线走路径");
        const int contours = c.list.cmds[0].path ? c.list.cmds[0].path->contourCount() : 0;
        check(contours >= 8, "100px / 12px 周期 ≈ 8 段实线", std::to_string(contours));
        c.render();
        // 起点在实段内，间隔处应当是底色
        check(!c.isWhite(11, 20), "实段上有墨");
        check(c.isWhite(19, 20), "虚段上是空的");
        check(!c.isWhite(23, 20), "下一个实段又有墨");
    }
    {
        // 圆头：端点向外鼓出半个线宽
        Offscreen butt(60, 60);
        DisplayListCanvas c1(butt.list, Rect(0, 0, 60, 60), 1.f);
        c1.drawLine(Point(20, 30), Point(40, 30), Color(0, 0, 0, 255), 10);
        butt.render();

        Offscreen round(60, 60);
        DisplayListCanvas c2(round.list, Rect(0, 0, 60, 60), 1.f);
        StrokeStyle st;
        st.cap = StrokeCap::Round;
        c2.setStrokeStyle(st);
        c2.drawLine(Point(20, 30), Point(40, 30), Color(0, 0, 0, 255), 10);
        round.render();
        check(round.inked() > butt.inked(), "圆头比平头多出两块半圆",
              std::to_string(round.inked()) + " > " + std::to_string(butt.inked()));
        check(!round.isWhite(17, 30), "圆头在端点左侧仍有墨");
    }
    {
        // 虚线描矩形：四条边都要断开（轮廓数远多于 4）
        Offscreen c(100, 100);
        DisplayListCanvas canvas(c.list, Rect(0, 0, 100, 100), 1.f);
        StrokeStyle st;
        st.dashes = {4.f, 4.f};
        canvas.setStrokeStyle(st);
        canvas.strokeRect(Rect(10, 10, 80, 80), Color(0, 0, 0, 255), 2);
        check(c.list.cmds.size() == 1 && c.list.cmds[0].type == CmdType::FillPath, "虚线矩形走路径");
        const int contours = c.list.cmds[0].path ? c.list.cmds[0].path->contourCount() : 0;
        check(contours > 20, "四边各断成多段", std::to_string(contours));
        c.render();
        check(!c.isWhite(14, 11), "左上角有墨");
        check(c.isWhite(50, 50), "内部是空的");
    }
}

void testStrokeStyleScope() {
    std::printf("\n[5] 描边样式的作用域\n");
    Offscreen c(60, 60);
    DisplayListCanvas canvas(c.list, Rect(0, 0, 60, 60), 1.f);
    StrokeStyle st;
    st.dashes = {2.f, 2.f};
    canvas.save();
    canvas.setStrokeStyle(st);
    check(canvas.strokeStyle().dashed(), "设置生效");
    canvas.restore();
    check(!canvas.strokeStyle().dashed(), "restore 回滚描边样式");
}

} // namespace

int main() {
    std::printf("NakedUI canvas_xform_test\n");
    testMatrix();
    testFastPaths();
    testRotatedPixels();
    testDashAndCaps();
    testStrokeStyleScope();
    std::printf("\n%s fails=%d\n", g_fails == 0 ? "OK" : "FAILED", g_fails);
    return g_fails == 0 ? 0 : 1;
}

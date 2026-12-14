// NakedUI - 九宫格（NinePatch）单指令验收
//
// 两件事必须钉住：
//  1. 单条 CmdType::NinePatch 与"手写 9 次 drawImage"必须**逐位相等** —— 切缝只要差一格，
//     边框上就会出现一条颜色不对的线，肉眼很明显，测试必须能抓到。
//  2. insets 参与 hash —— 否则改了边宽之后渲染器会继续复用旧 prim，画面停在上一版。
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/image.h"
#include "nakedui/graphics/ninepatch.h"
#include "nakedui/graphics/surface.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"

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

ImageRef makeImage(int w, int h, const std::vector<uint32_t>& px) {
    auto img = std::make_shared<ImageData>();
    img->width = w;
    img->height = h;
    img->pixels = px;
    return img;
}

// 每个像素都不同的"指纹图"：任何错位都会表现为像素差（纯色图会掩盖切缝错误）
ImageRef makeFingerprint(int w, int h) {
    std::vector<uint32_t> px(static_cast<size_t>(w) * static_cast<size_t>(h));
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const uint32_t r = static_cast<uint32_t>(x * 255 / (w - 1));
            const uint32_t g = static_cast<uint32_t>(y * 255 / (h - 1));
            const uint32_t b = static_cast<uint32_t>((x * 7 + y * 13) & 0xFF);
            px[static_cast<size_t>(y) * w + x] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }
    return makeImage(w, h, px);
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
    void render() {
        Renderer r;
        r.render(surface, list);
    }
    static size_t diff(const Offscreen& a, const Offscreen& b) {
        size_t n = 0;
        for (size_t i = 0; i < a.pixels.size(); ++i) {
            if (a.pixels[i] != b.pixels[i]) ++n;
        }
        return n;
    }
    int inked() const {
        int n = 0;
        for (uint32_t p : pixels) {
            if ((p & 0x00FFFFFFu) != 0x00FFFFFFu) ++n;
        }
        return n;
    }
};

// 参考实现：手工按 splitNinePatch 的几何，一块一块 drawImage
void paintManual(Canvas& c, const ImageRef& img, const Rect& src, const Margins& insets, const Rect& dst,
                 ImageQuality q) {
    const NinePatchSlices sl = splitNinePatch(src, insets, dst);
    for (int i = 0; i < 3; ++i) {
        const int sw = sl.sx[i + 1] - sl.sx[i];
        const int dw = sl.dx[i + 1] - sl.dx[i];
        if (sw <= 0 || dw <= 0) continue;
        for (int j = 0; j < 3; ++j) {
            const int sh = sl.sy[j + 1] - sl.sy[j];
            const int dh = sl.dy[j + 1] - sl.dy[j];
            if (sh <= 0 || dh <= 0) continue;
            c.drawImage(img, Rect(sl.sx[i], sl.sy[j], sw, sh), Rect(sl.dx[i], sl.dy[j], dw, dh), 1.f, q);
        }
    }
}

void testSlices() {
    std::printf("\n[1] 切片几何\n");
    const Rect src(0, 0, 24, 24);
    const Rect dst(10, 10, 100, 60);

    NinePatchSlices a = splitNinePatch(src, Margins(4, 5, 6, 7), dst);
    check(a.sx[0] == 0 && a.sx[1] == 4 && a.sx[2] == 18 && a.sx[3] == 24, "源侧 x 边界按 insets 切");
    check(a.sy[1] == 5 && a.sy[2] == 17, "源侧 y 边界按 insets 切");
    check(a.dx[0] == 10 && a.dx[1] == 14 && a.dx[2] == 104 && a.dx[3] == 110, "目标侧边宽不缩放");
    check(a.dy[1] == 15 && a.dy[2] == 63 && a.dy[3] == 70, "目标侧 y 边宽不缩放");
    check(a.any(), "非空");

    // insets 比源图还大：钳到源图，源矩形不能反（右边被钳成 0，sx[2] 与 sx[1] 重合）
    NinePatchSlices b = splitNinePatch(src, Margins(100, 100, 100, 100), dst);
    check(b.sx[1] == 24 && b.sx[2] == 24 && b.sx[3] == 24, "源侧超界被钳成单块");
    check(b.dx[1] <= b.dx[3] && b.dy[1] <= b.dy[3], "目标侧不出现负宽高");

    // 目标比 insets 还小：中间块被挤掉，而不是画成反转
    NinePatchSlices c = splitNinePatch(src, Margins(20, 20, 20, 20), Rect(0, 0, 9, 9));
    check(c.dx[1] == 4 && c.dx[2] == 5, "目标不足两倍边宽时中间留 1px 缝");
    check(c.dy[1] == 4 && c.dy[2] == 5, "纵向同理");

    // 全零 insets = 整图单块拉伸，跟 drawImage 等价
    NinePatchSlices d = splitNinePatch(src, Margins(0, 0, 0, 0), dst);
    check(d.sx[1] == 0 && d.sx[2] == 24, "零边宽：横向单块");
    check(d.any(), "零边宽仍算有效");
}

void testPixelEquality() {
    std::printf("\n[2] 单指令 vs 9 次 drawImage（逐位相等）\n");
    const ImageRef img = makeFingerprint(24, 24);
    const Rect src(0, 0, 24, 24);
    const Rect dst(12, 9, 96, 57);  // 非整数倍、双轴都拉伸
    const Margins ins(5, 6, 7, 8);

    const ImageQuality qs[] = {ImageQuality::Nearest, ImageQuality::Bilinear, ImageQuality::Box,
                               ImageQuality::CatmullRom, ImageQuality::Lanczos3};
    const char* names[] = {"Nearest", "Bilinear", "Box", "CatmullRom", "Lanczos3"};
    for (int i = 0; i < 5; ++i) {
        const std::string tag(names[i]);
        Offscreen one(160, 120);
        {
            DisplayListCanvas c(one.list, Rect(0, 0, 160, 120), 1.f);
            c.drawNinePatch(img, src, ins, dst, 1.f, qs[i]);
            check(one.list.cmds.size() == 1, (tag + " 只录一条指令").c_str());
            check(one.list.cmds[0].type == CmdType::NinePatch, (tag + " 类型正确").c_str());
        }
        one.render();

        Offscreen nine(160, 120);
        {
            DisplayListCanvas c(nine.list, Rect(0, 0, 160, 120), 1.f);
            paintManual(c, img, src, ins, dst, qs[i]);
        }
        nine.render();

        const size_t d = Offscreen::diff(one, nine);
        check(d == 0, (tag + " 与手写九块逐位相等").c_str(), std::to_string(d) + " px differ");
        check(one.inked() > 0, (tag + " 确实画出了东西").c_str(), std::to_string(one.inked()));
    }
}

void testSrcOffset() {
    std::printf("\n[3] 源矩形带偏移\n");
    const ImageRef img = makeFingerprint(32, 32);
    const Rect src(4, 6, 20, 18);
    const Rect dst(8, 8, 80, 60);
    const Margins ins(4, 5, 5, 4);

    Offscreen one(120, 100);
    {
        DisplayListCanvas c(one.list, Rect(0, 0, 120, 100), 1.f);
        c.drawNinePatch(img, src, ins, dst, 1.f, ImageQuality::Bilinear);
    }
    one.render();

    Offscreen nine(120, 100);
    {
        DisplayListCanvas c(nine.list, Rect(0, 0, 120, 100), 1.f);
        paintManual(c, img, src, ins, dst, ImageQuality::Bilinear);
    }
    nine.render();
    const size_t d = Offscreen::diff(one, nine);
    check(d == 0, "偏移源矩形同样逐位相等", std::to_string(d) + " px differ");

    // 画到外面去也必须裁住（切块后不能越界写）
    Offscreen edge(20, 20);
    {
        DisplayListCanvas c(edge.list, Rect(0, 0, 20, 20), 1.f);
        c.drawNinePatch(img, src, ins, Rect(-6, -6, 40, 40), 1.f, ImageQuality::Nearest);
    }
    edge.render();
    check(edge.inked() > 0, "越界目标仍画出可见部分");
}

void testHashInsets() {
    std::printf("\n[4] insets 参与 hash\n");
    const ImageRef img = makeFingerprint(24, 24);
    const Rect src(0, 0, 24, 24);
    const Rect dst(10, 10, 90, 70);

    DisplayList listA;
    {
        DisplayListCanvas c(listA, Rect(0, 0, 120, 100), 1.f);
        c.drawNinePatch(img, src, Margins(2, 2, 2, 2), dst, 1.f, ImageQuality::Nearest);
    }
    DisplayList listB;
    {
        DisplayListCanvas c(listB, Rect(0, 0, 120, 100), 1.f);
        c.drawNinePatch(img, src, Margins(10, 10, 10, 10), dst, 1.f, ImageQuality::Nearest);
    }

    // 同一个 Renderer 连着渲染两条指令列表：第二次必须重算 prim，不能沿用旧切片
    Renderer shared;
    Offscreen a(120, 100);
    shared.render(a.surface, listA);
    Offscreen b(120, 100);
    shared.render(b.surface, listB);

    Offscreen fresh(120, 100);
    {
        Renderer r;
        r.render(fresh.surface, listB);
    }
    check(Offscreen::diff(b, fresh) == 0, "复用 Renderer 改 insets 后结果与全新渲染一致",
          std::to_string(Offscreen::diff(b, fresh)) + " px differ");
    check(Offscreen::diff(a, b) != 0, "不同 insets 画出的确实不同");
}

void testRotatedFallback() {
    std::printf("\n[5] 非轴对齐退回 9 次 drawImage\n");
    const ImageRef img = makeFingerprint(16, 16);
    Offscreen c(80, 80);
    {
        DisplayListCanvas canvas(c.list, Rect(0, 0, 80, 80), 1.f);
        canvas.translate(40, 40);
        canvas.rotate(30.f);
        canvas.translate(-40, -40);
        canvas.drawNinePatch(img, Rect(0, 0, 16, 16), Margins(4, 4, 4, 4), Rect(20, 20, 40, 40), 1.f,
                             ImageQuality::Bilinear);
        check(c.list.cmds.size() == 9, "旋转时录成 9 条 Image", std::to_string(c.list.cmds.size()));
        bool allImg = true;
        for (const DrawCmd& cmd : c.list.cmds) allImg = allImg && cmd.type == CmdType::Image;
        check(allImg, "全部是 Image 指令");
    }
    c.render();
    check(c.inked() > 0, "旋转后仍有墨", std::to_string(c.inked()));
}

void testScaleFactor() {
    std::printf("\n[6] 坐标口径（设备像素）与变换缩放\n");
    const ImageRef img = makeFingerprint(24, 24);
    {
        // scale_（DPI）只影响字号与 dp()，几何本身已是设备像素：这里矩形必须原样透传
        Offscreen c(200, 120);
        DisplayListCanvas canvas(c.list, Rect(0, 0, 200, 120), 2.f);
        canvas.drawNinePatch(img, Rect(0, 0, 24, 24), Margins(4, 4, 4, 4), Rect(10, 10, 50, 40), 1.f,
                             ImageQuality::Nearest);
        const DrawCmd& cmd = c.list.cmds[0];
        check(cmd.rect.w == 50 && cmd.rect.h == 40, "DPI 因子不进几何",
              std::to_string(cmd.rect.w) + "x" + std::to_string(cmd.rect.h));
        check(cmd.insets.left == 4 && cmd.insets.top == 4, "DPI 因子也不进 insets",
              std::to_string(cmd.insets.left));
        c.render();
        check(c.inked() > 0, "出图正常");
    }
    {
        // 变换的缩放必须进几何，也进 insets（否则放大后面板边框相对变细）
        Offscreen c(200, 200);
        DisplayListCanvas canvas(c.list, Rect(0, 0, 200, 200), 1.f);
        canvas.scale(2.f, 2.f);
        canvas.drawNinePatch(img, Rect(0, 0, 24, 24), Margins(4, 4, 4, 4), Rect(10, 10, 50, 40), 1.f,
                             ImageQuality::Nearest);
        const DrawCmd& cmd = c.list.cmds[0];
        check(cmd.rect.w == 100 && cmd.rect.h == 80, "变换缩放进目标矩形",
              std::to_string(cmd.rect.w) + "x" + std::to_string(cmd.rect.h));
        check(cmd.insets.left == 8 && cmd.insets.top == 8, "变换缩放也进 insets",
              std::to_string(cmd.insets.left));
        check(!cmd.hasXform, "纯缩放仍是轴对齐，不需要走 xform 路径");
    }
}

} // namespace

int main() {
    std::printf("NakedUI ninepatch_test\n");
    testSlices();
    testPixelEquality();
    testSrcOffset();
    testHashInsets();
    testRotatedFallback();
    testScaleFactor();
    std::printf("\n%s fails=%d\n", g_fails == 0 ? "OK" : "FAILED", g_fails);
    return g_fails == 0 ? 0 : 1;
}

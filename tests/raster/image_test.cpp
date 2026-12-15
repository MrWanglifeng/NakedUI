// NakedUI - 值语义位图验收：造图 / 采样 / 旋转 / 编解码往返
//
// 重点不是"跑通"，是"像素对不对"：缩放核、旋转映射、预乘/直通换算，
// 每一条都用具体像素值钉住，改实现时能立刻发现偏了一格。
#include "nakedui/graphics/image.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const char* what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what, detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

void checkColor(const Color& got, const Color& want, int tol, const char* what) {
    const bool ok = std::abs(got.r - want.r) <= tol && std::abs(got.g - want.g) <= tol &&
                    std::abs(got.b - want.b) <= tol && std::abs(got.a - want.a) <= tol;
    char buf[128];
    std::snprintf(buf, sizeof(buf), "got(%d,%d,%d,%d) want(%d,%d,%d,%d) tol=%d", got.r, got.g, got.b, got.a,
                  want.r, want.g, want.b, want.a, tol);
    check(ok, what, buf);
}

// 4x4 四象限图：左上红、右上绿、左下蓝、右下白（全不透明 → 预乘即自身）
Bitmap makeQuad() {
    Bitmap img(4, 4);
    uint32_t* p = img.mutablePixels();
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            const bool right = x >= 2;
            const bool bottom = y >= 2;
            uint32_t c = 0;
            if (!right && !bottom) c = 0xFFFF0000u;        // 红
            else if (right && !bottom) c = 0xFF00FF00u;    // 绿
            else if (!right && bottom) c = 0xFF0000FFu;    // 蓝
            else c = 0xFFFFFFFFu;                          // 白
            p[y * 4 + x] = c;
        }
    }
    return img;
}

void testBasic() {
    std::printf("\n[1] 构造 / 缓冲 / 越界\n");
    Bitmap empty;
    check(!empty.valid(), "默认构造是空图");
    check(empty.width() == 0 && empty.height() == 0, "空图尺寸为 0");

    Bitmap blank(5, 3);
    check(blank.valid() && blank.width() == 5 && blank.height() == 3, "构造空白画布");
    checkColor(blank.colorAt(0, 0), Color(0, 0, 0, 0), 0, "空白画布是透明");
    checkColor(blank.colorAt(-1, 0), Color(0, 0, 0, 0), 0, "越界读透明");

    // 带行距的缓冲：每行后面垫 8 字节垃圾，必须只拷 w*4
    const int stride = 4 * 4 + 8;
    std::vector<uint8_t> raw(static_cast<size_t>(stride) * 2, 0xCD);
    const uint32_t red = 0xFFFF0000u;
    const uint32_t blue = 0xFF0000FFu;
    std::memcpy(raw.data(), &red, 4);
    std::memcpy(raw.data() + stride, &blue, 4);
    Bitmap fromBuf = Bitmap::fromBuffer(1, 2, stride, raw.data());
    check(fromBuf.valid() && fromBuf.width() == 1 && fromBuf.height() == 2, "fromBuffer 尺寸");
    checkColor(fromBuf.colorAt(0, 0), Color(255, 0, 0, 255), 0, "fromBuffer 第一行不串行");
    checkColor(fromBuf.colorAt(0, 1), Color(0, 0, 255, 255), 0, "fromBuffer 第二行跨行距");

    // COW：拷贝后改副本不能污染原件
    Bitmap a = makeQuad();
    Bitmap b = a;
    b.mutablePixels()[0] = 0xFF00FFFFu;
    checkColor(a.colorAt(0, 0), Color(255, 0, 0, 255), 0, "拷贝后改副本，原件不变");
    checkColor(b.colorAt(0, 0), Color(0, 255, 255, 255), 0, "副本真的改了");
}

void testSampling() {
    std::printf("\n[2] 缩放采样\n");
    Bitmap quad = makeQuad();

    // 缩小一半用 Box：2x2 => 1x1，四象限等权，平均后是 (128,128,128)
    Bitmap one = quad.scaled(1, 1, Bitmap::Sampling::Box);
    check(one.valid() && one.width() == 1 && one.height() == 1, "Box 缩到 1x1");
    checkColor(one.colorAt(0, 0), Color(128, 128, 128, 255), 1, "Box 面积平均 = 四色等权");

    // 放大一倍用 Bilinear：边界处必须出现混色，不能是硬边
    Bitmap up = quad.scaled(8, 8, Bitmap::Sampling::Bilinear);
    check(up.valid() && up.width() == 8, "双线性放大尺寸");
    const Color nearCorner = up.colorAt(3, 3);
    const bool blended = nearCorner.r < 250 || nearCorner.g > 5;
    check(blended, "双线性在象限交界处产生过渡色");

    // 最近邻：放大后每个像素必须仍是四原色之一
    Bitmap nearest = quad.scaled(8, 8, Bitmap::Sampling::Nearest);
    bool onlyPure = true;
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) {
            const Color c = nearest.colorAt(x, y);
            const bool pure = (c.r == 255 && c.g == 0 && c.b == 0) || (c.r == 0 && c.g == 255 && c.b == 0) ||
                              (c.r == 0 && c.g == 0 && c.b == 255) || (c.r == 255 && c.g == 255 && c.b == 255);
            if (!pure) onlyPure = false;
        }
    }
    check(onlyPure, "最近邻不产生新颜色");

    // 同尺寸缩放应原样返回（不白白拷一份）
    Bitmap same = quad.scaled(4, 4, Bitmap::Sampling::Box);
    check(same.ref() == quad.ref(), "同尺寸缩放直接共享像素");

    // 透明图缩放：alpha=0 的像素不能渗出颜色
    Bitmap clear(2, 2);
    Bitmap upClear = clear.scaled(4, 4, Bitmap::Sampling::Bilinear);
    checkColor(upClear.colorAt(1, 1), Color(0, 0, 0, 0), 0, "全透明图放大后仍全透明");
}

void testOrient() {
    std::printf("\n[3] 翻转 / 裁剪 / 旋转\n");
    Bitmap quad = makeQuad();

    Bitmap mir = quad.mirrored(true, false);
    checkColor(mir.colorAt(0, 0), Color(0, 255, 0, 255), 0, "水平翻转：左上变绿");
    checkColor(mir.colorAt(3, 0), Color(255, 0, 0, 255), 0, "水平翻转：右上变红");

    Bitmap mirV = quad.mirrored(false, true);
    checkColor(mirV.colorAt(0, 0), Color(0, 0, 255, 255), 0, "垂直翻转：左上变蓝");

    Bitmap crop = quad.cropped(Rect(2, 2, 2, 2));
    check(crop.width() == 2 && crop.height() == 2, "裁剪尺寸");
    checkColor(crop.colorAt(0, 0), Color(255, 255, 255, 255), 0, "裁剪取到右下白块");
    check(!quad.cropped(Rect(10, 10, 2, 2)).valid(), "裁到图外得到空图");

    // 顺时针 90：左上红跑到右上
    Bitmap r90 = quad.rotated90(90);
    check(r90.width() == 4 && r90.height() == 4, "90 度方形图尺寸不变");
    checkColor(r90.colorAt(3, 0), Color(255, 0, 0, 255), 0, "顺时针 90：红到右上");
    checkColor(r90.colorAt(3, 3), Color(0, 255, 0, 255), 0, "顺时针 90：绿到右下");
    checkColor(r90.colorAt(0, 0), Color(0, 0, 255, 255), 0, "顺时针 90：蓝到左上");

    Bitmap r180 = quad.rotated90(180);
    checkColor(r180.colorAt(3, 3), Color(255, 0, 0, 255), 0, "180 度：红到右下");

    Bitmap r270 = quad.rotated90(270);
    checkColor(r270.colorAt(0, 3), Color(255, 0, 0, 255), 0, "270 度：红到左下");

    // 非方形图 + 非 90 倍数：按最近的 90 倍数处理，尺寸读得出来
    Bitmap wide(6, 2);
    Bitmap w90 = wide.rotated90(90);
    check(w90.width() == 2 && w90.height() == 6, "横图转 90 后变竖图");
    Bitmap w89 = wide.rotated90(89);
    check(w89.width() == 2 && w89.height() == 6, "89 度归到 90 度");
    check(wide.rotated90(0).ref() == wide.ref(), "0 度不拷贝");
}

void testCodec() {
    std::printf("\n[4] PNG 往返 / BMP 解码\n");
    Bitmap quad = makeQuad();

    const std::string pngPath = "ut_image_roundtrip.png";
    const bool saved = quad.savePng(pngPath);
    check(saved, "savePng 写盘");
    if (saved) {
        Bitmap back = Bitmap::load(pngPath);
        check(back.valid() && back.width() == 4 && back.height() == 4, "PNG 读回尺寸");
        if (back.valid()) {
            checkColor(back.colorAt(0, 0), Color(255, 0, 0, 255), 0, "PNG 往返：红");
            checkColor(back.colorAt(3, 0), Color(0, 255, 0, 255), 0, "PNG 往返：绿");
            checkColor(back.colorAt(0, 3), Color(0, 0, 255, 255), 0, "PNG 往返：蓝");
            checkColor(back.colorAt(3, 3), Color(255, 255, 255, 255), 0, "PNG 往返：白");
        }
        std::remove(pngPath.c_str());
    }

    // 半透明往返：预乘 → PNG（直通）→ 解码（预乘），通道允许 ±1 舍入
    Bitmap semi(1, 1);
    semi.mutablePixels()[0] = 0x80800000u;  // a=128，预乘红（直通 = 255）
    const std::string semiPath = "ut_image_semi.png";
    if (semi.savePng(semiPath)) {
        Bitmap back = Bitmap::load(semiPath);
        checkColor(back.colorAt(0, 0), Color(255, 0, 0, 128), 1, "半透明 PNG 往返");
        std::remove(semiPath.c_str());
    }

    // 手搓一张 2x1 的 24 位 BMP（左红右绿），验证 BGR 顺序与自下而上
    std::vector<uint8_t> bmp;
    const int rowBytes = 8;  // 2 像素 * 3 字节 = 6，补到 4 的倍数 = 8
    const uint32_t pixOff = 14 + 40;
    auto put16 = [&bmp](uint16_t v) {
        bmp.push_back(static_cast<uint8_t>(v & 0xFF));
        bmp.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    };
    auto put32 = [&bmp](uint32_t v) {
        bmp.push_back(static_cast<uint8_t>(v & 0xFF));
        bmp.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        bmp.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
        bmp.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    };
    bmp.push_back('B');
    bmp.push_back('M');
    put32(pixOff + rowBytes);  // 文件大小
    put32(0);
    put32(pixOff);
    put32(40);                 // header size
    put32(2);                  // width
    put32(1);                  // height（正数 = 自下而上）
    put16(1);                  // planes
    put16(24);                 // bpp
    put32(0);                  // BI_RGB
    put32(rowBytes);
    put32(2835);
    put32(2835);
    put32(0);
    put32(0);
    // 像素：B G R
    bmp.push_back(0x00); bmp.push_back(0x00); bmp.push_back(0xFF);  // 红
    bmp.push_back(0x00); bmp.push_back(0xFF); bmp.push_back(0x00);  // 绿
    bmp.push_back(0x00); bmp.push_back(0x00);                        // 行尾补齐

    Bitmap bmpImg = Bitmap::loadMemory(bmp.data(), bmp.size());
    check(bmpImg.valid() && bmpImg.width() == 2 && bmpImg.height() == 1, "BMP 24 位解码尺寸");
    if (bmpImg.valid()) {
        checkColor(bmpImg.colorAt(0, 0), Color(255, 0, 0, 255), 0, "BMP 左像素是红（BGR 顺序）");
        checkColor(bmpImg.colorAt(1, 0), Color(0, 255, 0, 255), 0, "BMP 右像素是绿");
    }

    check(!Bitmap::loadMemory(bmp.data(), 4).valid(), "截断的 BMP 返回空图而不是崩");
    const uint8_t junk[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    check(!Bitmap::loadMemory(junk, sizeof(junk)).valid(), "未知魔数返回空图");
}

void testChannelConversion() {
    std::printf("\n[5] 预乘 / 直通换算\n");
    // 预乘不变量：通道值不得超过 alpha，否则解出来必然溢出（这里刻意用合法值）
    Bitmap img(1, 1);
    img.mutablePixels()[0] = 0x80402010u;  // a=128, r=0x40 g=0x20 b=0x10（预乘）

    // colorAt 走的是"解预乘"，直接把预乘值翻成直通
    const Color c = img.colorAt(0, 0);
    check(c.a == 128 && c.r >= 0x7E && c.r <= 0x82, "colorAt 解预乘：红回到 ~128",
          "r=" + std::to_string(c.r));
    check(c.g >= 0x3F && c.g <= 0x41, "colorAt 解预乘：绿回到 ~64", "g=" + std::to_string(c.g));

    // unpremultiplied() 改的是内存里的值本身：pixels() 读回来应是直通值
    const Bitmap straight = img.unpremultiplied();
    const uint32_t* sp = straight.pixels();
    check(sp && ((sp[0] >> 24) & 0xFFu) == 128u, "unpremultiplied 保持 alpha");
    check(sp && ((sp[0] >> 16) & 0xFFu) == 0x80u, "unpremultiplied 红通道变 0x80",
          "r=" + std::to_string(sp ? ((sp[0] >> 16) & 0xFFu) : 0u));
    check(sp && ((sp[0] >> 8) & 0xFFu) == 0x40u, "unpremultiplied 绿通道变 0x40",
          "g=" + std::to_string(sp ? ((sp[0] >> 8) & 0xFFu) : 0u));
    // 原件不受影响（值语义 + COW）
    check(img.pixels()[0] == 0x80402010u, "unpremultiplied 不改原件");

    // 再乘回去：与原始预乘值完全一致
    const Bitmap round = straight.premultiplied();
    check(round.pixels()[0] == 0x80402010u, "预乘往返逐位一致",
          "got=" + std::to_string(round.pixels()[0]));

    // alpha=0 的像素不能"诈尸"：乘完必须还是全 0
    Bitmap clear(1, 1);
    clear.mutablePixels()[0] = 0x00FF0000u;  // 非法预乘（a=0 却有颜色），解得的值应被压掉
    const Bitmap clearPm = clear.unpremultiplied().premultiplied();
    check((clearPm.pixels()[0] >> 24) == 0u, "alpha=0 解预乘后仍是全透明");
}

// [6] I4：五档重载 —— CPU 造图与渲染器同一套重采样
void testScaledQuality() {
    std::printf("\n[6] scaled(…, ImageQuality) 五档\n");
    Bitmap quad = makeQuad();
    // Nearest/Bilinear 与旧 Sampling 档逐位相同（同一条循环）
    const Bitmap n1 = quad.scaled(8, 8, Bitmap::Sampling::Nearest);
    const Bitmap n2 = quad.scaled(8, 8, ImageQuality::Nearest);
    const Bitmap b1 = quad.scaled(8, 8, Bitmap::Sampling::Bilinear);
    const Bitmap b2 = quad.scaled(8, 8, ImageQuality::Bilinear);
    check(std::memcmp(n1.pixels(), n2.pixels(), n1.width() * n1.height() * 4) == 0,
          "Nearest 两版逐位相同");
    check(std::memcmp(b1.pixels(), b2.pixels(), b1.width() * b1.height() * 4) == 0,
          "Bilinear 两版逐位相同");

    // 同尺寸仍共享像素（不白白拷一份）
    check(quad.scaled(4, 4, ImageQuality::Lanczos3).ref() == quad.ref(), "同尺寸 Lanczos3 直接共享像素");

    // Box 缩到 1x1：四象限等权 = 128 灰；与解析面积平均（旧 Sampling::Box）差 ≤1
    const Bitmap boxQ = quad.scaled(1, 1, ImageQuality::Box);
    const Color boxC = boxQ.colorAt(0, 0);
    check(boxC.r >= 127 && boxC.r <= 129, "ImageQuality::Box 1x1 ≈ 128", "r=" + std::to_string(boxC.r));
    const Color oldBox = quad.scaled(1, 1, Bitmap::Sampling::Box).colorAt(0, 0);
    check(std::abs(static_cast<int>(boxC.r) - static_cast<int>(oldBox.r)) <= 1,
          "与解析面积平均差 ≤1 灰阶",
          "new=" + std::to_string(boxC.r) + " old=" + std::to_string(oldBox.r));

    // 大比例缩小：1px 棋盘格 64x64 -> 8x8，Lanczos3 必须处处同灰（无摩尔纹）
    Bitmap chk(64, 64);
    {
        uint32_t* p = chk.mutablePixels();
        for (int y = 0; y < 64; ++y) {
            for (int x = 0; x < 64; ++x) p[y * 64 + x] = ((x + y) & 1) ? 0xFFFFFFFFu : 0xFF000000u;
        }
    }
    const Bitmap small = chk.scaled(8, 8, ImageQuality::Lanczos3);
    int lo = 255, hi = 0;
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) {
            const int v = small.colorAt(x, y).r;
            if (v < lo) lo = v;
            if (v > hi) hi = v;
        }
    }
    check(hi - lo <= 2, "Lanczos3 缩 8× 后处处同灰（mip + 宽核生效）",
          "min=" + std::to_string(lo) + " max=" + std::to_string(hi));
    check(chk.ref()->mipNext != nullptr, "8× 缩小确实建了 mip 链");

    // 全透明图放大不能诈尸着色
    Bitmap clear(2, 2);
    checkColor(clear.scaled(8, 8, ImageQuality::Lanczos3).colorAt(4, 4), Color(0, 0, 0, 0), 0,
               "全透明图 Lanczos3 放大后仍全透明");
}

} // namespace

int main() {
    std::printf("NakedUI bitmap_test\n");
    testBasic();
    testSampling();
    testOrient();
    testCodec();
    testChannelConversion();
    testScaledQuality();
    std::printf("\n%s fails=%d\n", g_fails == 0 ? "OK" : "FAILED", g_fails);
    return g_fails == 0 ? 0 : 1;
}

// 下划线 / 删除线取自字体度量（#36）
//
// 口径：
//   * 位置与粗细来自 post.underlinePosition/underlineThickness 和
//     OS/2.yStrikeoutPosition/yStrikeoutSize，按 em 像素折算，不再写死 1px；
//   * 字体没给（post 3.0 的 CFF、缺 OS/2）时按字号推兜底值，粗细仍 >= 1px；
//   * TextUnderline / TextStrikeOut 是 TextFlag 的新位（0x2000 / 0x4000），
//     线要和字形同色、铺满整行（含分散对齐拉开的间距），竖排不画；
//   * 位置口径：y 向下，基线为 0，负数 = 基线上方（删除线），正数 = 基线下方（下划线）。
#include "platform/win32/win32_font_catalog.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/font.h"
#include "nakedui/graphics/surface.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"
#include "text/ttf_font_engine.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool ok, const std::string& name, const std::string& note = std::string()) {
    if (ok) {
        ++g_pass;
        std::printf("  [PASS] %s %s\n", name.c_str(), note.c_str());
    } else {
        ++g_fail;
        std::printf("  [FAIL] %s %s\n", name.c_str(), note.c_str());
    }
}

// 假引擎：只报 ascent，用来验"引擎不实现 decoration() 时的兜底"
struct BareEngine : FontEngine {
    FontId createFont(const FontSpec&, float) override { return 1; }
    int lineHeight(FontId) override { return 20; }
    int ascent(FontId) override { return 16; }
    GlyphId glyph(FontId, uint32_t cp) override { return cp; }
    int advance(FontId, GlyphId) override { return 8; }
    bool outline(FontId, GlyphId, GlyphOutline&) override { return false; }
};

struct Canvas32 {
    int w = 0;
    int h = 0;
    std::vector<uint32_t> pixels;
    Surface surface;

    Canvas32(int width, int height) : w(width), h(height), pixels(static_cast<size_t>(width) * height, 0xFFFFFFFFu) {
        surface = Surface::fromBuffer(pixels.data(), w, h, w, PixelFormat::BGRA8);
        surface.clip = Rect(0, 0, w, h);
    }

    bool dark(int x, int y) const {
        if (x < 0 || y < 0 || x >= w || y >= h) return false;
        return (pixels[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] & 0xFFu) < 128u;
    }

    // 一行里"从 startX 起 lineW 列"有多少列是深色
    int darkRun(int y, int startX, int lineW) const {
        int n = 0;
        for (int i = 0; i < lineW; ++i) {
            if (dark(startX + i, y)) ++n;
        }
        return n;
    }
};

void drawText(Canvas32& cv, const FontSpec& spec, const Rect& r, const std::string& text, int flags, int& lineW,
              int& ascentPx) {
    Font font(spec, 1.f);
    lineW = 0;
    ascentPx = 0;
    if (!font.valid()) return;
    const TextLayout layout = layoutText(text, font, -1, false);
    lineW = layout.width;
    if (!layout.lines.empty()) lineW = layout.lines[0].width;
    ascentPx = font.ascent();

    DisplayList list;
    DisplayListCanvas canvas(list, Rect(0, 0, cv.w, cv.h), 1.f);
    canvas.setFont(spec);
    canvas.drawText(r, text, Color(0, 0, 0, 255), flags);
    Renderer renderer;
    renderer.render(cv.surface, list);
}

} // namespace

int main() {
    TtfFontEngine engine(&win32::resolveFontFiles);
    setFontEngine(&engine);

    // ---------------- 1. 度量本身 ----------------
    std::printf("== 装饰线度量 ==\n");
    FontSpec spec;
    spec.family = "Microsoft YaHei";
    spec.pointSize = 16;
    {
        const FontId id = engine.createFont(spec, 1.f);
        const TextDecoration d = engine.decoration(id);
        // msyh: upem 2048, post.underlinePosition -178 / thickness 129,
        //       OS/2 yStrikeoutPosition 655 / size 102
        // 引擎按 96dpi 折算 em 像素：16pt → 21px
        const float upper = 21.f / 2048.f;
        const int expUnderPos = static_cast<int>(std::lround(178.f * upper));
        const int expUnderTh = std::max(1, static_cast<int>(std::lround(129.f * upper)));
        const int expStrikePos = static_cast<int>(std::lround(-655.f * upper));
        const int expStrikeSz = std::max(1, static_cast<int>(std::lround(102.f * upper)));
        check(d.fromFont, "msyh 16px 两套度量都来自字体");
        check(static_cast<int>(d.underlinePosition) == expUnderPos, "下划线位置 = post 折算",
              std::to_string(d.underlinePosition) + " vs " + std::to_string(expUnderPos));
        check(static_cast<int>(d.underlineThickness) == expUnderTh, "下划线粗细 = post 折算",
              std::to_string(d.underlineThickness));
        check(static_cast<int>(d.strikeoutPosition) == expStrikePos, "删除线位置 = OS/2 折算（基线上方取负）",
              std::to_string(d.strikeoutPosition) + " vs " + std::to_string(expStrikePos));
        check(static_cast<int>(d.strikeoutSize) == expStrikeSz, "删除线粗细 = OS/2 折算", std::to_string(d.strikeoutSize));
        check(d.underlinePosition > 0.f, "下划线在基线下方（y 向下为正）");
        check(d.strikeoutPosition < 0.f && d.strikeoutPosition < d.underlinePosition,
              "删除线在基线上方、且高于下划线");
    }

    // 字号放大时线要跟着变粗：48pt（=64px em）下 msyh 的 129/2048 em ≈ 4px
    {
        spec.pointSize = 48;
        const FontId id = engine.createFont(spec, 1.f);
        const TextDecoration d = engine.decoration(id);
        check(static_cast<int>(d.underlineThickness) == static_cast<int>(std::lround(129.f * 64.f / 2048.f)),
              "64px em 下划线粗细 ~4px", std::to_string(d.underlineThickness));
        check(static_cast<int>(d.underlinePosition) == static_cast<int>(std::lround(178.f * 64.f / 2048.f)),
              "64px em 下划线位置 ~6px", std::to_string(d.underlinePosition));
    }

    // Arial：post 0xFFFF 值不同（-217 / 150），验证不是拿一套常数冒充
    {
        FontSpec arial;
        arial.family = "Arial";
        arial.pointSize = 16;
        const FontId id = engine.createFont(arial, 1.f);
        const TextDecoration d = engine.decoration(id);
        const float upper = 21.f / 2048.f;  // 16pt → 21px
        check(static_cast<int>(d.underlinePosition) == static_cast<int>(std::lround(217.f * upper)),
              "Arial 下划线位置 = -217 折算", std::to_string(d.underlinePosition));
        check(static_cast<int>(d.underlineThickness) == std::max(1, static_cast<int>(std::lround(150.f * upper))),
              "Arial 下划线粗细 = 150 折算", std::to_string(d.underlineThickness));
    }

    // 引擎没有 decoration() 实现时，基类兜底按 ascent 推
    {
        BareEngine bare;
        const TextDecoration d = bare.decoration(1);
        check(d.underlineThickness >= 1.f && d.underlinePosition < 0.f, "兜底：有下划线且粗细 >= 1px",
              std::to_string(d.underlinePosition) + "/" + std::to_string(d.underlineThickness));
        check(d.strikeoutPosition < d.underlinePosition, "兜底：删除线高于下划线");
    }

    // ---------------- 2. 渲染像素 ----------------
    std::printf("== 渲染位置 ==\n");
    FontSpec body;
    body.family = "Microsoft YaHei";
    body.pointSize = 32;
    const FontId bodyId = engine.createFont(body, 1.f);
    const TextDecoration dec = engine.decoration(bodyId);
    const int underT = static_cast<int>(dec.underlineThickness);
    const int strikeT = static_cast<int>(dec.strikeoutSize);

    const Rect box(20, 20, 600, 80);
    int lineW = 0;
    int asc = 0;
    {
        Canvas32 cv(640, 120);
        drawText(cv, body, box, "管道手册 NakedUI", TextUnderline, lineW, asc);
        const int baseline = box.y + asc;
        const int underY = baseline + static_cast<int>(dec.underlinePosition);
        check(lineW > 50, "行宽量得出来", std::to_string(lineW));

        bool solid = true;
        for (int i = 0; i < underT; ++i) {
            const int n = cv.darkRun(underY + i, box.x, lineW);
            if (n < lineW - 2) solid = false;
            check(n >= lineW - 2, "下划线第 " + std::to_string(i) + " 行铺满整行", std::to_string(n) + "/" +
                                                                                    std::to_string(lineW));
        }
        check(solid, "下划线厚度 = 字体度量给的值", std::to_string(underT));
        // 再往下 1px 应该已经干净（没有写成 2px 粗）
        check(cv.darkRun(underY + underT, box.x, lineW) < lineW / 4, "下划线下方不留脏边");
    }

    {
        Canvas32 cv(640, 120);
        drawText(cv, body, box, "管道手册 NakedUI", TextStrikeOut, lineW, asc);
        const int baseline = box.y + asc;
        const int strikeY = baseline + static_cast<int>(dec.strikeoutPosition);
        int n = 0;
        for (int i = 0; i < strikeT; ++i) n = std::max(n, cv.darkRun(strikeY + i, box.x, lineW));
        check(n >= lineW - 2, "删除线铺满整行", std::to_string(n) + "/" + std::to_string(lineW));
        check(strikeY < baseline, "删除线在基线上方", std::to_string(strikeY) + " < " + std::to_string(baseline));
    }

    // 两个标志一起开：两条线都要在，且删除线更高
    {
        Canvas32 cv(640, 120);
        drawText(cv, body, box, "管道手册 NakedUI", TextUnderline | TextStrikeOut, lineW, asc);
        const int baseline = box.y + asc;
        const int underY = baseline + static_cast<int>(dec.underlinePosition);
        const int strikeY = baseline + static_cast<int>(dec.strikeoutPosition);
        check(cv.darkRun(underY, box.x, lineW) >= lineW - 2, "同开时下划线在");
        check(cv.darkRun(strikeY, box.x, lineW) >= lineW - 2, "同开时删除线在");
        check(strikeY < underY, "删除线高于下划线");
    }

    // 不给标志就不该有那条线
    {
        Canvas32 cv(640, 120);
        drawText(cv, body, box, "管道手册 NakedUI", 0, lineW, asc);
        const int baseline = box.y + asc;
        const int underY = baseline + static_cast<int>(dec.underlinePosition);
        int n = 0;
        for (int i = 0; i < underT; ++i) n = std::max(n, cv.darkRun(underY + i, box.x, lineW));
        check(n < lineW / 4, "无标志时没有下划线", std::to_string(n));
    }

    // 居中对齐：线跟着行起点走，不从矩形左边起
    {
        Canvas32 cv(640, 120);
        const Rect wide(20, 20, 600, 80);
        drawText(cv, body, wide, "管道手册", TextUnderline | AlignHCenter, lineW, asc);
        const int baseline = wide.y + asc;
        const int underY = baseline + static_cast<int>(dec.underlinePosition);
        const int startX = wide.x + (wide.w - lineW) / 2;
        check(cv.darkRun(underY, startX, lineW) >= lineW - 2, "居中时下划线跟着行起点");
        check(cv.darkRun(underY, wide.x, startX - wide.x - 10) < 3 || startX - wide.x < 10,
              "居中时矩形左侧留白处没有线");
    }

    // 竖排：线是竖的——下划线贴列右侧、删除线在列中部，沿整列铺开（#40）
    {
        Canvas32 cvA(200, 200);
        Canvas32 cvB(200, 200);
        Canvas32 cvC(200, 200);
        FontSpec vert = body;
        drawText(cvA, vert, Rect(20, 20, 60, 160), "竖向排版", TextVertical, lineW, asc);
        drawText(cvB, vert, Rect(20, 20, 60, 160), "竖向排版", TextVertical | TextUnderline, lineW, asc);
        drawText(cvC, vert, Rect(20, 20, 60, 160), "竖向排版", TextVertical | TextStrikeOut, lineW, asc);
        check(!(cvA.pixels == cvB.pixels), "竖排下划线不再是空操作");
        check(!(cvA.pixels == cvC.pixels), "竖排删除线也画出来了");

        // 列宽 = 行高，下划线贴在列右边缘（x ≈ 20 + lineW - t - 1）
        // 列宽 = 行高（一列就是字身宽），不是横排那行字的宽度
        Font vf(body, 1.f);
        const int colW = vf.valid() && vf.lineHeight() > 0 ? vf.lineHeight() : lineW;
        int bestX = -1;
        int bestN = 0;
        for (int x = 20 + colW - 8; x <= 20 + colW; ++x) {
            int n = 0;
            for (int y = 22; y < 170; ++y) {
                if (cvB.dark(x, y)) ++n;
            }
            if (n > bestN) {
                bestN = n;
                bestX = x;
            }
        }
        check(bestN > 80 && bestX >= 20 + colW - 4, "下划线是贴列右边的竖线",
              "x=" + std::to_string(bestX) + " 列宽=" + std::to_string(colW) + " 长度=" +
                  std::to_string(bestN));

        // 删除线在列中部：该列中心附近应有一整条
        int midN = 0;
        for (int y = 22; y < 170; ++y) {
            if (cvC.dark(20 + colW / 2, y)) ++midN;
        }
        check(midN > 80, "删除线在列中部竖着铺", std::to_string(midN));
    }

    // 量高要把装饰线算进去，否则下划线会被矩形裁掉（#46）
    {
        Font mf(body, 1.f);
        FontEngine* fe = fontEngine();
        const TextDecoration dec = (mf.valid() && fe) ? fe->decoration(mf.id()) : TextDecoration{};
        const int need = mf.valid() ? mf.ascent() + static_cast<int>(std::lround(dec.underlinePosition + dec.underlineThickness))
                                    : 0;

        const Size plain = measureTextStandalone("管道设计手册", body, 1.f, -1, 0);
        const Size under = measureTextStandalone("管道设计手册", body, 1.f, -1, TextUnderline);
        check(under.w == plain.w, "加下划线不改变宽度");
        // 下划线底边超出 descender 时才补高，没超出就保持原高——两种情况都算"盖得住"
        const int want = std::max(plain.h, need);
        check(under.h == want, "加下划线后高度 = max(原高, 下划线底边)",
              "plain=" + std::to_string(plain.h) + " need=" + std::to_string(need) + " got=" +
                  std::to_string(under.h));
        check(under.h >= need, "下划线底边落在量高范围内");

        const Size vPlain = measureTextStandalone("管道设计", body, 1.f, -1, TextVertical);
        const Size vUnder = measureTextStandalone("管道设计", body, 1.f, -1, TextVertical | TextUnderline);
        check(vUnder.w > vPlain.w, "竖排下划线让宽度变大（线在列右侧）",
              std::to_string(vPlain.w) + " → " + std::to_string(vUnder.w));
        check(vUnder.h == vPlain.h, "竖排下划线不改变高度");

        // 去掉标志位必须回到原值（不能把预留写死在缓存里）
        const Size again = measureTextStandalone("管道设计手册", body, 1.f, -1, 0);
        check(again.h == plain.h, "不带装饰线时量高回到原值");
    }

    std::printf("\nPASS %d / FAIL %d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}

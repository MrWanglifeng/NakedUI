// 竖排（TextVertical）验收：度量、排版、vert/vrt2 标点替换、换列、绘制落点
//
// 口径：
//   * 一列宽 = 行高；PlacedGlyph.y 是"相对列顶"的整像素偏移（已含垂直原点）；
//   * 竖排推进用 vhea/vmtx 的字高，不是字宽；
//   * 「，」「。」这类标点在竖排下换成竖排字形（gid 与横排不同）。
#include "platform/win32/win32_font_catalog.h"
#include "nakedui/graphics/font.h"
#include "text/ttf_font_engine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool ok, const char* name, const std::string& note = "") {
    if (ok) {
        ++g_pass;
        std::printf("  [PASS] %s %s\n", name, note.c_str());
    } else {
        ++g_fail;
        std::printf("  [FAIL] %s %s\n", name, note.c_str());
    }
}

FontSpec makeSpec(int size) {
    FontSpec s;
    s.family = "Microsoft YaHei UI";
    s.pointSize = size;
    return s;
}

} // namespace

int main() {
    TtfFontEngine engine(&win32::resolveFontFiles);
    setFontEngine(&engine);

    const FontSpec spec = makeSpec(16);
    const Font font(spec, 1.f);
    if (!font.valid()) {
        std::printf("SKIP：找不到 Microsoft YaHei UI\n");
        return 0;
    }
    std::printf("lineHeight=%d ascent=%d\n", font.lineHeight(), font.ascent());

    // 1) 基本排版：4 个 CJK 字 → 1 列 4 格，列宽 = 行高
    const std::string text = "\xE4\xB8\xAD\xE6\x96\x87\xE7\xAB\x96\xE6\x8E\x92";  // 中文竖排
    const TextLayout v = layoutTextVertical(text, font, -1, false);
    check(v.vertical, "布局标了 vertical");
    check(v.lines.size() == 1, "单列", "lines=" + std::to_string(v.lines.size()));
    check(v.lines.size() == 1 && v.lines[0].glyphs.size() == 4, "4 个字形");
    check(v.width == font.lineHeight(), "列宽 = 行高", "w=" + std::to_string(v.width));
    check(v.height > 3 * font.lineHeight(), "列高 ≈ 4 格", "h=" + std::to_string(v.height));

    // 2) 逐格推进：y 单调递增，增量等于引擎给的字高（CJK 方块字 = em，不等于带 lineGap 的行高）
    FontEngine* fe = fontEngine();
    bool mono = true;
    int stepPx = 0;
    for (size_t i = 1; i < v.lines[0].glyphs.size(); ++i) {
        const PlacedGlyph& prev = v.lines[0].glyphs[i - 1];
        const int dy = v.lines[0].glyphs[i].y - prev.y;
        const int expect = fe->advanceHeight(font.id(), prev.glyph);
        if (dy != expect || expect <= 0) mono = false;
        stepPx = expect;
    }
    check(mono, "相邻字 y 差 = 引擎字高（竖排推进用字身，不是字宽）", "step=" + std::to_string(stepPx));
    check(stepPx > 0 && stepPx <= font.lineHeight(), "字高不超过行高（行高含 lineGap）",
          std::to_string(stepPx) + " <= " + std::to_string(font.lineHeight()));

    // 3) 水平居中：CJK 方块字的 x 偏移应当接近 0（列宽 = 行高 > 字宽时居中留白）
    const int cx = v.lines[0].glyphs[0].x;
    check(cx >= 0 && cx <= font.lineHeight() / 2, "首字水平居中", "x=" + std::to_string(cx));

    // 4) 换列：列高只够两格时，4 个字排成 2 列
    const TextLayout wrapped = layoutTextVertical(text, font, font.lineHeight() * 2 + 2, true);
    check(wrapped.lines.size() == 2, "列高不足时换列", "lines=" + std::to_string(wrapped.lines.size()));
    check(wrapped.width == 2 * font.lineHeight(), "两列宽 = 2×行高",
          "w=" + std::to_string(wrapped.width));

    // 5) vert/vrt2：竖排标点的字形必须和横排不同
    const TextLayout h = layoutText("\xEF\xBC\x8C", font, -1, false);  // ，
    const TextLayout vp = layoutTextVertical("\xEF\xBC\x8C", font, -1, false);
    check(!h.lines.empty() && !vp.lines.empty(), "标点都能排出字形");
    if (!h.lines.empty() && !vp.lines.empty()) {
        check(h.lines[0].glyphs[0].glyph != vp.lines[0].glyphs[0].glyph,
              "「，」在竖排下换成竖排字形",
              "h=" + std::to_string(h.lines[0].glyphs[0].glyph) + " v=" +
                  std::to_string(vp.lines[0].glyphs[0].glyph));
    }

    // 6) 竖排里拉丁字母保持正立（不旋转）：字形 id 与横排一致
    const TextLayout hA = layoutText("A", font, -1, false);
    const TextLayout vA = layoutTextVertical("A", font, -1, false);
    check(!hA.lines.empty() && !vA.lines.empty() && hA.lines[0].glyphs[0].glyph == vA.lines[0].glyphs[0].glyph,
          "拉丁字母竖排不换字形（正立，不做 90° 旋转）");

    // 7) 硬换行：\n 直接开新列
    const TextLayout br = layoutTextVertical("\xE4\xB8\xAD\n\xE6\x96\x87", font, -1, false);
    check(br.lines.size() == 2, "\\n 开新列", "lines=" + std::to_string(br.lines.size()));

    // 8) 测量口径：measureTextStandalone 带 TextVertical 时宽高互换
    const Size sv = measureTextStandalone(text, spec, 1.f, -1, TextVertical);
    check(sv.w == font.lineHeight() && sv.h > 3 * font.lineHeight(), "测量结果与排版权威口径一致",
          std::to_string(sv.w) + "x" + std::to_string(sv.h));

    // 9) 光标/命中/选区（#40）：竖排光标是横杠，沿列纵向走
    {
        // "中文竖排"：0 中 1 文 2 竖 3 排
        const int lh = font.lineHeight();  // 列宽
        // 列内一格的高度取自 vmtx（可能不等于行高），用前两个插入点的差量出来
        const float adv = v.lines[0].carets.size() > 1 ? v.lines[0].carets[1].y - v.lines[0].carets[0].y
                                                       : static_cast<float>(lh);
        const TextCaret& c0 = v.lines[0].carets.front();
        check(!v.lines[0].carets.empty() && c0.index == 0 && std::fabs(c0.y) < 0.01f,
              "列顶插入点 index=0 y=0");
        check(v.lines[0].carets.size() == 8, "4 个字 → 8 个插入点",
              std::to_string(v.lines[0].carets.size()));

        // 点第 3 个字的上半部 → 下标 2
        const int hit = hitTestText(v, lh / 2.f, adv * 2.f + 2.f);
        check(hit == 2, "命中：第 3 格上半 → 下标 2", std::to_string(hit));
        const int hit4 = hitTestText(v, lh / 2.f, adv * 3.f + adv * 0.9f);
        check(hit4 == 4, "命中：第 4 格底部 → 下标 4", std::to_string(hit4));

        // 光标：index 2 → 列内第 2 格顶，矩形是横杠（宽 = 列宽、高 2）
        const Rect cr = caretRect(v, 2);
        check(cr.w == lh && cr.h == 2 && cr.x == 0, "光标矩形是横杠",
              std::to_string(cr.x) + "," + std::to_string(cr.y) + " " + std::to_string(cr.w) + "x" +
                  std::to_string(cr.h));
        check(std::fabs(static_cast<float>(cr.y) - adv * 2.f) < 1.5f, "光标 y 落在第 2 格边界",
              std::to_string(cr.y));
        check(std::fabs(caretY(v, 3) - adv * 3.f) < 1.5f, "caretY(3) 跟着列走",
              std::to_string(caretY(v, 3)));
        check(caretX(v, 3) == 0.f, "单列时光标横坐标就是列左");

        // 选区：0..2 覆盖前两格，竖条宽 = 列宽、高 ≈ 2 格
        const std::vector<Rect> sel = selectionRects(v, 0, 2);
        check(sel.size() == 1, "单列选区只有 1 个矩形", std::to_string(sel.size()));
        if (!sel.empty()) {
            check(sel[0].w == lh, "选区宽 = 列宽", std::to_string(sel[0].w));
            check(std::fabs(static_cast<float>(sel[0].h) - adv * 2.f) < 1.5f, "选区高 ≈ 两格",
                  std::to_string(sel[0].h));
        }

        // 两列时：x 跨列命中第二列
        const TextLayout v2 = layoutTextVertical("\xE4\xB8\xAD\n\xE6\x96\x87", font, -1, false);
        const int hitCol2 = hitTestText(v2, lh + lh / 2.f, 2.f);
        check(v2.lines.size() == 2 && hitCol2 == 2, "第二列命中 → 下标 2", std::to_string(hitCol2));
        const Rect cr2 = caretRect(v2, 2);
        check(cr2.x == lh, "第二列的光标横坐标 = 列宽", std::to_string(cr2.x));
    }

    std::printf("PASS %d / FAIL %d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
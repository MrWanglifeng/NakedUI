// Bidi（UAX#9 子集）+ UAX#14 断行验收：段落方向、视觉重排、CJK 禁则、混排
//
// 口径：
//   * layoutText 输出的 glyphs 已是**视觉顺序**，x 单调递增（从左到右画）；
//   * TextLayout.rtl = 基段落方向（P2/P3：第一个强字符）；
//   * 阿拉伯/希伯来单元内部逻辑反序，但单元整体按级别重排；
//   * 「，。」粘前字、「（《」粘后字（UAX#14 行首/行尾禁则），不再靠 isCjk 猜。
#include "platform/win32/win32_font_catalog.h"
#include "nakedui/graphics/font.h"
#include "text/ttf_font_engine.h"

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

FontSpec makeSpec(const char* family, int size) {
    FontSpec s;
    s.family = family;
    s.pointSize = size;
    return s;
}

bool xMonotonic(const TextLine& line) {
    int last = -1000000;
    for (const PlacedGlyph& g : line.glyphs) {
        if (g.x + g.sp < last) return false;
        last = g.x + g.sp;
    }
    return true;
}

} // namespace

int main() {
    TtfFontEngine engine(&win32::resolveFontFiles);
    setFontEngine(&engine);

    // 用 Tahoma：阿拉伯 + 希伯来 + 拉丁都覆盖，避免回退链干扰
    const FontSpec spec = makeSpec("Tahoma", 16);
    const Font font(spec, 1.f);
    if (!font.valid()) {
        std::printf("SKIP：找不到 Tahoma\n");
        return 0;
    }

    // 1) 纯拉丁：不打 rtl 标记，字形顺序与逻辑一致
    {
        const TextLayout l = layoutText("AVfi", font, -1, false);
        check(!l.rtl, "拉丁 rtl=false");
        check(l.lines.size() == 1 && l.lines[0].glyphs.size() >= 3, "拉丁有字形");
        check(xMonotonic(l.lines[0]), "拉丁 x 单调");
    }

    // 2) 纯希伯来：rtl=true，且视觉顺序下 x 单调
    {
        const std::string he = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D";  // שלום
        const TextLayout l = layoutText(he, font, -1, false);
        check(l.rtl, "希伯来 rtl=true");
        check(l.lines.size() == 1 && l.lines[0].glyphs.size() == 4, "希伯来 4 个字形",
              "n=" + std::to_string(l.lines.empty() ? 0 : l.lines[0].glyphs.size()));
        check(!l.lines.empty() && xMonotonic(l.lines[0]), "希伯来视觉顺序 x 单调");
        check(!l.lines.empty() && l.lines[0].glyphs.front().x == 0, "行首从 x=0 起笔");
    }

    // 3) 纯阿拉伯：rtl=true（阿拉伯字母在 Tahoma 里是孤立形，不做 init/medi/fina 连写）
    {
        const std::string ar = "\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7";  // مرحبا
        const TextLayout l = layoutText(ar, font, -1, false);
        check(l.rtl, "阿拉伯 rtl=true");
        check(l.lines.size() == 1 && l.lines[0].glyphs.size() == 5, "阿拉伯 5 个字形");
        check(!l.lines.empty() && xMonotonic(l.lines[0]), "阿拉伯视觉顺序 x 单调");
    }

    // 4) 混排 "abc مرحبا"：基方向由第一个强字符 L 决定 → rtl=false
    {
        const std::string mix = "abc \xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7";
        const TextLayout l = layoutText(mix, font, -1, false);
        check(!l.rtl, "混排基方向 L → rtl=false");
        check(l.lines.size() == 1, "混排单行");
        check(!l.lines.empty() && xMonotonic(l.lines[0]), "混排视觉顺序 x 单调");
        // 空格左边是 abc（L），右边是 R 段 → R 段在视觉上紧跟空格，仍靠左
        check(!l.lines.empty() && l.lines[0].glyphs.front().x == 0, "混排行首 x=0");
    }

    // 5) 混排 "مرحبا abc"：首强字符 R → 整段 rtl，abc 跑到视觉左侧
    {
        const std::string mix = "\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7 abc";
        const TextLayout l = layoutText(mix, font, -1, false);
        check(l.rtl, "混排基方向 R → rtl=true");
        check(!l.lines.empty() && xMonotonic(l.lines[0]), "RTL 混排视觉顺序 x 单调");
    }

    // 6) UAX#14 行首禁则：「，」不能起行 —— 宽度只够 2 字时必须带标点一起走
    const Font cjkSpecFont(makeSpec("Microsoft YaHei UI", 16), 1.f);
    if (cjkSpecFont.valid()) {
        const std::string cn = "\xE4\xB8\xAD\xE6\x96\x87\xEF\xBC\x8C\xE6\xB5\x8B\xE8\xAF\x95";  // 中文，测试
        const TextLayout full = layoutText(cn, cjkSpecFont, -1, false);
        check(full.lines.size() == 1 && full.lines[0].glyphs.size() == 5, "中文，测试 5 字形");

        // 宽度给 3 字余量：第一行应是「中文，」（3 字形），不能是「中文」+「，测试」
        const int w = full.width * 65 / 100;
        const TextLayout wrapped = layoutText(cn, cjkSpecFont, w, true);
        check(wrapped.lines.size() == 2, "窄宽度切成两行",
              "lines=" + std::to_string(wrapped.lines.size()));
        check(!wrapped.lines.empty() && wrapped.lines[0].glyphs.size() == 3,
              "行首禁则：第一行带「，」", "n=" + std::to_string(wrapped.lines.empty() ? 0 : wrapped.lines[0].glyphs.size()));

        // 「（」不能结尾：宽度够「中（」时，括号必须推到下一行跟后字
        const std::string cn2 = "\xE4\xB8\xAD\xEF\xBC\x88\xE6\x96\x87";  // 中（文
        const TextLayout f2 = layoutText(cn2, cjkSpecFont, -1, false);
        const int w2 = f2.width * 5 / 10 + f2.width / 20;
        const TextLayout w2l = layoutText(cn2, cjkSpecFont, w2, true);
        check(w2l.lines.size() >= 2, "中（文 换行");
        check(!w2l.lines.empty() && w2l.lines[0].glyphs.size() == 1,
              "行尾禁则：第一行只有「中」", "n=" + std::to_string(w2l.lines.empty() ? 0 : w2l.lines[0].glyphs.size()));
    }

    std::printf("\nbidi_text_test: PASS %d / FAIL %d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
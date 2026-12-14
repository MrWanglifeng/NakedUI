// 命中测试与光标/选区验收（#34）
//
// 口径：
//   * 坐标都相对排版原点（左上角），y 用 lineHeight 分行；
//   * 下标是整串的逻辑码位下标（不是字节、不是字形序号）；
//   * RTL 行的插入点 index 随 x **递减**：点最右边得到该行最小的逻辑下标；
//   * 选区逐行给矩形，整行选满时宽度等于 line.width（不会因行尾空格缩进去）。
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

void check(bool ok, const std::string& name) {
    if (ok) {
        ++g_pass;
        std::printf("  [PASS] %s\n", name.c_str());
    } else {
        ++g_fail;
        std::printf("  [FAIL] %s\n", name.c_str());
    }
}

bool near(float a, float b, float tol = 1.5f) { return std::fabs(a - b) <= tol; }

FontSpec makeSpec(const char* family, int size) {
    FontSpec s;
    s.family = family;
    s.pointSize = size;
    return s;
}

} // namespace

int main() {
    TtfFontEngine engine(&win32::resolveFontFiles);
    setFontEngine(&engine);

    const Font font(makeSpec("Microsoft YaHei UI", 16), 1.f);
    if (!font.valid()) {
        std::printf("SKIP：找不到 Microsoft YaHei UI\n");
        return 0;
    }
    const int lh = font.lineHeight();

    // ---------- 1) 单行 LTR：插入点表、命中测试、光标位置
    {
        const std::string text = "Hello 世界";
        const TextLayout l = layoutText(text, font, -1, false);
        check(l.lines.size() == 1, "单行");
        check(l.lineHeight == lh, "lineHeight 落进 TextLayout");
        const TextLine& line = l.lines[0];
        check(line.start == 0, "首行 start=0");
        check(line.carets.size() >= 8, "插入点表够用：carets=" + std::to_string(line.carets.size()));
        check(!line.carets.empty() && near(line.carets.front().x, 0.f), "第一个插入点在 x=0");
        check(!line.carets.empty() && near(line.carets.back().x, static_cast<float>(line.width)),
              "最后一个插入点在行尾");

        check(hitTestText(l, 0.f, 5.f) == 0, "点最左 → 下标 0");
        check(hitTestText(l, static_cast<float>(line.width), 5.f) == 8, "点最右 → 下标 8");

        // 第 3 个字（索引 3）之前：光标 x 应当等于该字形左边界
        check(near(caretX(l, 3), static_cast<float>(line.glyphs[3].x)), "caretX(3) = 第 4 个字形左边界");
        const Rect r = caretRect(l, 3);
        check(r.w == 1 && r.h == lh, "caretRect 宽 1、高 = lineHeight");
        check(r.y == 0, "首行光标 y=0");

        // 点第 3 个字形中间偏左 → 靠向 3；偏右 → 靠向 4
        const float mid = static_cast<float>(line.glyphs[3].x) + 1.f;
        check(hitTestText(l, mid, 5.f) == 3, "点字符左半边 → 左侧边界");
        const float right = static_cast<float>(line.glyphs[4].x) - 1.f;
        check(hitTestText(l, right, 5.f) == 4, "点字符右半边 → 右侧边界");
    }

    // ---------- 2) 自动换行：跨行下标与光标
    {
        const std::string text = "中文测试中文测试";
        const TextLayout full = layoutText(text, font, -1, false);
        const int w = full.width / 4;  // 两个字宽（整串 8 字 → 4 行）
        const TextLayout l = layoutText(text, font, w, true);
        check(l.lines.size() == 4, "两字宽切成 4 行：lines=" + std::to_string(l.lines.size()));
        check(l.lines.size() >= 2 && l.lines[1].start == 2, "第二行 start=2");
        check(l.lines.size() >= 3 && l.lines[2].start == 4, "第三行 start=4");

        const Rect r = caretRect(l, 4);
        check(r.y == 2 * lh, "下标 4 的光标落在第 3 行");
        check(r.x == 0, "行首光标 x=0");

        const int idx = hitTestText(l, 1.f, static_cast<float>(2 * lh + 3));
        check(idx == 4, "点第 3 行最左 → 下标 4");

        // 选区 [1,5) 覆盖三行：第 0 行尾 1 字、第 1 行整行、第 2 行首 1 字
        const std::vector<Rect> rs = selectionRects(l, 1, 5);
        check(rs.size() == 3, "跨三行选区给 3 个矩形：n=" + std::to_string(rs.size()));
        check(!rs.empty() && rs[0].y == 0, "第一段选区 y=0");
        check(rs.size() >= 2 && rs[1].y == lh, "第二段选区 y=lineHeight");
        check(rs.size() >= 3 && rs[2].y == 2 * lh, "第三段选区 y=2*lineHeight");
        check(rs.size() >= 2 && rs[1].w == l.lines[1].width, "中间整行选满满宽");
    }

    // ---------- 3) 选区宽度：整行选满 = line.width
    {
        const std::string text = "中文测试";
        const TextLayout l = layoutText(text, font, -1, false);
        const std::vector<Rect> rs = selectionRects(l, 0, 4);
        check(rs.size() == 1, "整行选区 1 个矩形");
        check(!rs.empty() && rs[0].w == l.lines[0].width, "整行选区宽 = 行宽");

        const std::vector<Rect> rs2 = selectionRects(l, 0, 2);
        check(rs2.size() == 1 && rs2[0].w > 0, "半行选区有宽度");
        const std::vector<Rect> rs3 = selectionRects(l, 3, 1);  // 反序
        check(rs3.size() == 1 && rs3[0].w > 0, "反序选区同样成立");
        check(selectionRects(l, 2, 2).empty(), "空选区没有矩形");
    }

    // ---------- 4) RTL：行首在右边，index 随 x 递减
    {
        const Font hebrew(makeSpec("Tahoma", 16), 1.f);
        if (hebrew.valid()) {
            const std::string text = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D";  // שלום
            const TextLayout l = layoutText(text, hebrew, -1, false);
            check(l.rtl, "希伯来判定为 RTL");
            check(l.lines.size() == 1 && l.lines[0].glyphs.size() == 4, "4 个字形");
            const TextLine& line = l.lines[0];
            check(!line.carets.empty() && line.carets.front().x < line.carets.back().x, "插入点 x 升序");
            check(!line.carets.empty() && line.carets.front().index == 4, "视觉最左边是逻辑下标 4");
            check(!line.carets.empty() && line.carets.back().index == 0, "视觉最右边是逻辑下标 0");

            check(hitTestText(l, 0.f, 3.f) == 4, "点最左 → 下标 4（RTL 行尾）");
            check(hitTestText(l, static_cast<float>(line.width), 3.f) == 0, "点最右 → 下标 0（RTL 行首）");
            check(near(caretX(l, 0), static_cast<float>(line.width)), "下标 0 的光标在右端");
            check(near(caretX(l, 4), 0.f), "下标 4 的光标在左端");

            const std::vector<Rect> rs = selectionRects(l, 0, 2);
            check(rs.size() == 1 && rs[0].w > 0 && rs[0].x > 0, "RTL 选区从右侧起算");
        }
    }

    // ---------- 5) 硬换行：空行也给插入点，光标不越界
    {
        const std::string text = "ab\n\ncd";
        const TextLayout l = layoutText(text, font, -1, true);
        check(l.lines.size() == 3, "三段：lines=" + std::to_string(l.lines.size()));
        check(l.lines.size() >= 2 && l.lines[1].start == 3, "空行 start=3（跳过两个换行）");
        check(l.lines.size() >= 2 && !l.lines[1].carets.empty(), "空行也有插入点");
        check(textLineAt(l, -50.f) == 0, "y 负值夹到首行");
        check(textLineAt(l, 99999.f) == static_cast<int>(l.lines.size()) - 1, "y 越界夹到末行");
    }

    // ---------- 6) UTF-16 下标（#49）：Win32 侧按 UTF-16 码元计，内核按码点
    {
        // a=1 码元，😀=2，中=1，Ж=1
        const std::string text = "a😀中Ж";
        check(utf16Length(text) == 5, "UTF-16 长度 = 5（emoji 占 2）");
        check(decodeUtf8(text).size() == 4, "码点数 = 4");

        check(codepointToUtf16(text, 0) == 0, "码点 0 → UTF-16 0");
        check(codepointToUtf16(text, 1) == 1, "码点 1（emoji 前）→ UTF-16 1");
        check(codepointToUtf16(text, 2) == 3, "码点 2（emoji 后）→ UTF-16 3");
        check(codepointToUtf16(text, 3) == 4, "码点 3 → UTF-16 4");
        check(codepointToUtf16(text, 4) == 5, "码点 4（结尾）→ UTF-16 5");
        check(codepointToUtf16(text, 99) == 5, "码点越界夹到结尾");

        check(utf16ToCodepoint(text, 0) == 0, "UTF-16 0 → 码点 0");
        check(utf16ToCodepoint(text, 1) == 1, "UTF-16 1 → 码点 1");
        check(utf16ToCodepoint(text, 2) == 1, "代理对中间 → 回落到码点 1（emoji 起点）");
        check(utf16ToCodepoint(text, 3) == 2, "UTF-16 3 → 码点 2");
        check(utf16ToCodepoint(text, 5) == 4, "UTF-16 5 → 码点 4");
        check(utf16ToCodepoint(text, 99) == 4, "UTF-16 越界夹到结尾");

        check(utf8ByteToUtf16(text, 0) == 0, "字节 0 → UTF-16 0");
        check(utf8ByteToUtf16(text, 1) == 1, "字节 1（emoji 前）→ UTF-16 1");
        check(utf8ByteToUtf16(text, 5) == 3, "字节 5（emoji 后）→ UTF-16 3");
        check(utf16ToUtf8Byte(text, 3) == 5, "UTF-16 3 → 字节 5");
        check(utf16ToUtf8Byte(text, 2) == 1, "UTF-16 2（代理对中间）→ 字节 1");

        // 双向一致：每个码点边界来回换算都对得上
        bool roundTrip = true;
        for (std::size_t cp = 0; cp <= 4; ++cp) {
            const std::size_t u16 = codepointToUtf16(text, static_cast<int>(cp));
            if (utf16ToCodepoint(text, u16) != static_cast<int>(cp)) roundTrip = false;
        }
        check(roundTrip, "码点 ↔ UTF-16 往返一致");

        // 和排版对齐：同一段文字，UTF-16 位置换算成码点后 caretX 与直接给码点一致
        const TextLayout l = layoutText(text, font, -1, false);
        const int cp2 = utf16ToCodepoint(text, 3);
        check(cp2 == 2, "「a😀」之后是码点 2");
        check(near(caretX(l, cp2), caretX(l, 2)), "换算后的光标位置与码点口径一致");
        check(caretRect(l, cp2).x == caretRect(l, 2).x, "caretRect 同口径");
    }

    std::printf("\ntext_caret_test: PASS %d / FAIL %d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
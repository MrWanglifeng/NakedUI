// LineEdit 接入排版内核验收（#41）
//
// 口径：
//   * 编辑框的度量不再自己按"每字推进量"累加，而是直接拿 layoutText 的结果，
//     所以整形的连字、字距（kerning）都会体现在光标位置里；
//   * 对外 API 仍按 UTF-8 字节索引，内部换算成排版下标再走 hitTestText/caretRect；
//   * 光标永远落在码点边界上（中文 3 字节，不会停在半个字里）。
#include "platform/win32/win32_font_catalog.h"
#include "nakedui/graphics/font.h"
#include "nakedui/widgets/lineedit.h"
#include "text/ttf_font_engine.h"

#include <cstdio>
#include <string>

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

void click(LineEdit& le, int x, int y) {
    MouseEvent e(MouseAction::MousePress, Point(x, y), Point(x, y), MouseButton::Left, LeftButton, 0, NoModifier);
    le.mousePressEvent(e);
    MouseEvent r(MouseAction::MouseRelease, Point(x, y), Point(x, y), MouseButton::Left, 0, 0, NoModifier);
    le.mouseReleaseEvent(r);
}

bool onBoundary(const std::string& s, size_t i) {
    if (i > s.size()) return false;
    if (i == s.size()) return true;
    return (static_cast<unsigned char>(s[i]) & 0xC0) != 0x80;
}

// 让编辑框的字号与下面 layoutText 用的 16pt 对齐（不改的话默认字更小，量的和比的对不上）
void useFont16(LineEdit& le) {
    LineEditStyle st = le.style();
    st.fontPt = 16;
    le.setStyle(st);
}

std::vector<size_t> cpBytes(const std::string& text) {
    std::vector<size_t> t{0};
    for (size_t i = 0; i < text.size();) {
        const unsigned char ch = static_cast<unsigned char>(text[i]);
        size_t len = 1;
        if ((ch & 0xE0) == 0xC0) len = 2;
        else if ((ch & 0xF0) == 0xE0) len = 3;
        else if ((ch & 0xF8) == 0xF0) len = 4;
        i += len;
        t.push_back(i);
    }
    return t;
}

// 第 line 行的起点（码点下标）换算回 UTF-8 字节偏移
size_t lineStartByteOf(const TextLayout& lay, size_t line, const std::vector<size_t>& cpByte) {
    if (lay.lines.empty()) return 0;
    const size_t idx = std::min(line, lay.lines.size() - 1);
    const size_t cp = static_cast<size_t>(std::max(0, lay.lines[idx].start));
    return cpByte[std::min(cp, cpByte.size() - 1)];
}

} // namespace

int main() {
    TtfFontEngine engine(&win32::resolveFontFiles);
    setFontEngine(&engine);

    FontSpec spec;
    spec.family = "Microsoft YaHei UI";
    spec.pointSize = 16;
    const Font font(spec, 1.f);
    if (!font.valid()) {
        std::printf("SKIP：找不到 Microsoft YaHei UI\n");
        return 0;
    }

    // ---------- 1) 单行：命中点落在码点边界，且与内核算出的插入点一致
    {
        LineEdit le;
        useFont16(le);
        le.setInnerPadding(8);
        le.setCornerRadius(0);
        le.resize(240, 32);
        const std::string text = "Hello 世界 AV";
        le.setText(text);
        check(le.caret() == 0, "setText 不动光标（程序化赋值不抢焦点）");

        const TextLayout lay = layoutText(text, font, -1, false);
        const TextLine& line = lay.lines[0];
        const std::vector<size_t> cpByte = cpBytes(text);

        // 逐个插入点：按其内核算出的 x 点一下，光标必须回到同一个字节偏移
        bool allOk = true;
        std::string firstBad;
        for (const TextCaret& c : line.carets) {
            const size_t want = cpByte[std::min<size_t>(static_cast<size_t>(c.index), cpByte.size() - 1)];
            const int pad = le.innerPaddingLogical();
            click(le, static_cast<int>(c.x) + pad, 16);
            if (le.caret() != want) {
                allOk = false;
                if (firstBad.empty()) {
                    firstBad = "index=" + std::to_string(c.index) + " x=" + std::to_string(static_cast<int>(c.x)) +
                               " caret=" + std::to_string(le.caret()) + " want=" + std::to_string(want);
                }
            }
        }
        check(allOk, "每个插入点点一下都回到同一字节偏移" + (firstBad.empty() ? std::string() : "，首个偏差：" + firstBad));
    }

    // ---------- 2) 汉字中点：不断在半个字里
    {
        LineEdit le;
        useFont16(le);
        le.setInnerPadding(0);
        le.resize(240, 32);
        const std::string text = "中文abd";
        le.setText(text);
        const std::vector<size_t> cpByte = cpBytes(text);

        const TextLayout lay = layoutText(text, font, -1, false);
        const TextLine& line = lay.lines[0];
        bool allOk = true;
        bool inRange = true;
        // 在每个字形内部点一下：只能落在该字的起点或终点边界上
        for (size_t k = 0; k + 1 < line.carets.size(); ++k) {
            const float x = line.carets[k].x + (line.carets[k + 1].x - line.carets[k].x) * 0.34f;
            click(le, static_cast<int>(x), 16);
            if (!onBoundary(text, le.caret())) {
                allOk = false;
                std::printf("    偏差：k=%zu caret=%zu\n", k, le.caret());
            }
            const size_t lo = cpByte[std::min(k, cpByte.size() - 1)];
            const size_t hi = cpByte[std::min(k + 1, cpByte.size() - 1)];
            if (le.caret() != lo && le.caret() != hi) inRange = false;
        }
        check(allOk, "点在字形内部只落在码点边界");
        check(inRange, "并且只可能落在该字的前后两个边界之一");
    }

    // ---------- 3) 换行：行数与 layoutText(wrap) 完全一致
    {
        LineEdit le;
        useFont16(le);
        le.setWrap(true);
        le.setInnerPadding(8);
        le.resize(120, 220);   // 高到装得下全部 7 行：末行在框内，才能真的点到
        const std::string text = "工厂管道设计软件 PipeDraw 的单据编号 DN150×100 要能换行";
        le.setText(text);
        const std::vector<size_t> cpByte = cpBytes(text);

        const int maxW = 120 - 2 * le.innerPaddingLogical();
        const TextLayout lay = layoutText(text, font, maxW, true);
        check(le.lineCount() == static_cast<int>(lay.lines.size()),
              "lineCount 跟 layoutText 一致：edit=" + std::to_string(le.lineCount()) +
                  " layout=" + std::to_string(lay.lines.size()));

        // 点最后一行的行首：y 必须真的映射到那一行，光标落在该行起点
        const int last = le.lineCount() - 1;
        const int lh = lay.lineHeight;
        const int total = lh * le.lineCount();
        const int top = total >= 220 ? 0 : (220 - total) / 2;   // 内容比框高时贴顶（不再居中）
        click(le, le.innerPaddingLogical() + 1, top + last * lh + lh / 2);
        const size_t lineStartCp = lineStartByteOf(lay, static_cast<size_t>(last), cpByte);
        check(le.caret() == lineStartCp, "末行行首点击 → caret=" + std::to_string(le.caret()) +
                                            " 该行起点=" + std::to_string(lineStartCp));
        check(onBoundary(text, le.caret()), "末行点击落在码点边界");

        // 上键：回到上一视觉行（要真的往下走再往上，才能看出变化）
        le.setCaret(text.size());
        KeyEvent up(Key_Up, 0, std::string());
        le.keyPressEvent(up);
        check(le.caret() < text.size(), "上键离开末行：caret=" + std::to_string(le.caret()));
        check(onBoundary(text, le.caret()), "上键落点也是码点边界");
    }

    // ---------- 4) 选区：selectAll 后有选区，点击清掉
    {
        LineEdit le;
        useFont16(le);
        le.setInnerPadding(8);
        le.resize(300, 32);
        const std::string text = "AVAVE";
        le.setText(text);
        le.selectAll();
        check(le.hasSelection(), "selectAll 有选区");
        check(le.selectedText() == text, "选中内容正确");
        click(le, 8, 16);
        check(!le.hasSelection(), "点击后清选区");
    }

    // ---- 输入法组合串内的光标（#50）：IME 可以给到串中间的位置
    {
        LineEdit le;
        le.resize(240, 28);
        le.setText("ab");
        le.setCaret(2);  // 正文末尾
        const size_t base = le.caretUtf16();
        check(base == 2, "正文 'ab' 的显示位置 = UTF-16 2");

        le.compositionEvent("nihao", false);
        check(le.compositionCursor() == 5, "新组合串光标默认在串尾");
        check(le.caretUtf16() == base + 5, "组合串在串尾时显示位置 = 2+5");

        // 输入法把光标放到串中间
        le.compositionCursorEvent(2);
        check(le.compositionCursor() == 2, "GCS_CURSORPOS=2 被接受");
        check(le.caretUtf16() == base + 2, "显示位置跟着到组合串中间");
        check(le.caret() == 2, "正文插入符不动");

        // 平台直接写显示位置：落在组合串里只动组合内光标
        le.setCaretUtf16(base + 4);
        check(le.compositionCursor() == 4, "setCaretUtf16 落在组合串内 → 移动组合内光标");
        check(le.caret() == 2, "setCaretUtf16 落在组合串内 → 正文插入符仍不动");

        // 落在正文里就动正文插入符
        le.setCaretUtf16(1);
        check(le.caret() == 1, "setCaretUtf16 落在正文 → 正文插入符跟着走");

        // 上屏：组合串清空、光标复位，正文插入到 caret 之后
        le.compositionEvent("你好", true);
        check(le.caretUtf16() == 3, "上屏后插入符 = 1 + '你好' 的 2 个码元");
        check(le.text().find("你好") != std::string::npos, "上屏文字进了正文");
    }

    // emoji 在组合串里：一个码点占 2 个 UTF-16 码元
    {
        LineEdit le;
        le.resize(240, 28);
        le.setText("");
        le.setCaret(0);
        le.compositionEvent("😀a", false);
        check(le.caretUtf16() == 3, "preedit '😀a' 的码元数 = 3");
        le.compositionCursorEvent(1);  // 代理对中间：Win32 不该发，但必须不崩
        check(le.compositionCursor() == 1, "代理对中间的偏移被接受（不崩）");
        le.compositionCursorEvent(3);
        check(le.caretUtf16() == 3, "回到串尾");
        le.compositionEvent("😀a", true);
        check(le.text() == "😀a", "emoji 组合串正常上屏");
    }

    // ---- 回显掩码（Password / NoEcho）----
    // 口径：掩码只改"画出来的串"，正文、选区、剪贴板、UTF-16 换算都按原文；
    // 掩码字符按原码点字节数挑，所以字节索引与码点边界仍然一一对应。
    {
        LineEdit le;
        le.resize(240, 28);
        le.setText("abc中文");
        check(le.text() == "abc中文", "Normal：文本原样");

        le.setEchoMode(LineEdit::EchoMode::Password);
        check(le.echoMode() == LineEdit::EchoMode::Password, "echoMode 切到 Password");
        check(le.text() == "abc中文", "Password：真实文本不变");

        le.setCaret(3);
        check(le.caret() == 3, "Password：字节索引仍按原文口径");
        le.setCaret(6);
        check(le.caret() == 6, "Password：中文之后仍是第 6 字节");
        le.selectRange(3, 6);
        check(le.selectedText() == "中", "Password：按字节选中的正好是「中」");

        le.selectAll();
        check(le.selectedText() == "abc中文", "Password：选区取的是原文");
        check(le.lineCount() == 1, "Password：行数正常");

        // 掩码 + 换行：排版走的是掩码串，但不能崩、行数守恒
        le.setWrap(true);
        check(le.lineCount() >= 1, "Password+Wrap：行数守恒");
        le.setWrap(false);

        le.setEchoMode(LineEdit::EchoMode::NoEcho);
        check(le.text() == "abc中文", "NoEcho：真实文本不变");
        le.setCaret(3);
        check(le.caret() == 3, "NoEcho：字节换算正常");

        le.setEchoMode(LineEdit::EchoMode::Normal);
        check(le.echoMode() == LineEdit::EchoMode::Normal, "切回 Normal");
        check(le.text() == "abc中文", "切回 Normal 后文本仍完整");
        le.selectAll();
        check(le.selectedText() == "abc中文", "切回 Normal 后选区仍正确");
    }

    // ---- 密码圆点的几何（第 2 项：点更大、间距更疏）----
    // 圆点不是字形，点径/点距由 maskDots() 单独给；这里用 textPositionRect 反查节拍，
    // 并要求光标、命中与节拍同源，避免"点画在一处、光标停在另一处"。
    {
        LineEdit le;
        le.resize(260, 30);
        le.setText("abcdefghij");
        const int pitchNormalStar = [&] {
            LineEdit star;
            star.resize(260, 30);
            star.setText("**********");
            return star.textPositionRect(1).x - star.textPositionRect(0).x;
        }();
        le.setEchoMode(LineEdit::EchoMode::Password);
        const int pitch = le.textPositionRect(1).x - le.textPositionRect(0).x;
        check(pitch > pitchNormalStar, "Password：圆点间距比星号字宽更疏");
        check(pitch >= 9, "Password：圆点间距至少要容下一点径加一道缝");
        // 节拍要线性：第 i 个光标 = origin + pitch * i，否则一串点会越走越偏
        check(le.textPositionRect(5).x - le.textPositionRect(4).x == pitch, "Password：节拍线性");
        // 点串不能画出输入区右侧
        check(le.textPositionRect(10).x <= le.width(), "Password：末位光标仍在输入区内");
        // 命中按节拍反算：点在第二个圆点中心，光标应落到 1 字节处
        const Rect second = le.textPositionRect(1);
        const Rect first = le.textPositionRect(0);
        check(le.textOffsetAt(Point(first.x + pitch + pitch / 2, second.y + 2)) == 1,
              "Password：点中第二个圆点，光标落在第 1 字节");
    }

    std::printf("\npass=%d fail=%d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
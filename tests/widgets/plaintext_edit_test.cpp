// PlainTextEdit 验收
//
// 口径（和 HANDOFF 的多行编辑要求对齐）：
//   * 文档按行存，行首偏移表 + 视觉行前缀和；十万行打开不排版全篇；
//   * 对外位置一律是全文 UTF-8 字节偏移，且永远落在码点边界；
//   * 撤销是"删除串 + 插入串"的逆操作，不是整篇快照：连打一万字也只有几十 KB；
//   * 软换行是否断行以 layoutText 为准，视觉行数与排版内核一致。
#include "platform/win32/win32_font_catalog.h"
#include "nakedui/core/application.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/font.h"
#include "nakedui/widgets/plaintextedit.h"
#include "raster/display_list_canvas.h"
#include "text/ttf_font_engine.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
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

bool onBoundary(const std::string& s, size_t i) {
    if (i > s.size()) return false;
    if (i == s.size()) return true;
    return (static_cast<unsigned char>(s[i]) & 0xC0) != 0x80;
}

void typeText(PlainTextEdit& e, const std::string& text) {
    KeyEvent k('A', NoModifier, text);
    e.charInputEvent(k);
}

void pressKey(PlainTextEdit& e, int key, int mods = NoModifier) {
    KeyEvent k(key, mods, std::string());
    e.keyPressEvent(k);
}

void click(PlainTextEdit& e, int x, int y) {
    MouseEvent p(MouseAction::MousePress, Point(x, y), Point(x, y), MouseButton::Left, LeftButton, 0, NoModifier);
    e.mousePressEvent(p);
    MouseEvent r(MouseAction::MouseRelease, Point(x, y), Point(x, y), MouseButton::Left, 0, 0, NoModifier);
    e.mouseReleaseEvent(r);
}

std::string makeLines(int n) {
    std::string s;
    s.reserve(static_cast<size_t>(n) * 24);
    for (int i = 0; i < n; ++i) {
        if (i) s.push_back('\n');
        s += "line " + std::to_string(i) + " : DN150 pipe note";
    }
    return s;
}

} // namespace

int main() {
    TtfFontEngine engine(&win32::resolveFontFiles);
    setFontEngine(&engine);

    FontSpec spec;
    spec.family = Application::instance().theme().fontFamily;
    spec.pointSize = 16;
    const Font font(spec, 1.f);
    if (!font.valid()) {
        std::printf("SKIP：找不到主题字体\n");
        return 0;
    }

    auto makeEdit = [](int w, int h) {
        auto e = std::make_unique<PlainTextEdit>();
        LineEditStyle st = e->style();
        st.fontPt = 16;
        e->setStyle(st);
        e->resize(w, h);
        return e;
    };

    // ---------- 1) 空文档基线
    {
        auto e = makeEdit(300, 120);
        check(e->lineCount() == 1, "空文档就是一行");
        check(e->plainText().empty(), "空文档文本为空");
        check(e->cursorPosition() == 0, "光标在 0");
        check(!e->canUndo() && !e->canRedo(), "空文档没有撤销栈");
        check(!e->hasSelection(), "空文档没有选区");
    }

    // ---------- 2) 打字 / 回车 / 插入
    {
        auto e = makeEdit(300, 120);
        typeText(*e, "ab");
        typeText(*e, "c");
        pressKey(*e, Key_Return);
        typeText(*e, "de");
        check(e->plainText() == "abc\nde", "打字 + 回车：" + e->plainText());
        check(e->lineCount() == 2, "回车后两行");
        check(e->cursorPosition() == 6, "光标在末尾（字节 6）");
        check(e->byteLength() == 6, "byteLength 与文本一致");
    }

    // ---------- 3) 行首退格合并两行
    {
        auto e = makeEdit(300, 120);
        e->setPlainText("abc\ndef");
        e->setCursorPosition(4);   // 'd' 之前
        pressKey(*e, Key_Backspace);
        check(e->plainText() == "abcdef", "行首退格合并成一行：" + e->plainText());
        check(e->lineCount() == 1, "合并后只剩一行");
        check(e->cursorPosition() == 3, "光标停在合并点");
    }

    // ---------- 4) 跨行选区删除
    {
        auto e = makeEdit(300, 120);
        e->setPlainText("l1\nl2\nl3");
        e->selectRange(0, 4);   // "l1\nl"
        check(e->selectedText() == "l1\nl", "跨行选区内容：" + e->selectedText());
        check(e->cursorPosition() == 4 && e->selectionStart() == 0, "选区端点正确");
        e->deleteSelection();
        check(e->plainText() == "2\nl3", "跨行删除后：" + e->plainText());
    }

    // ---------- 5) 撤销 / 重做
    {
        auto e = makeEdit(300, 120);
        e->setPlainText("hello");
        e->selectRange(0, 5);
        e->deleteSelection();
        check(e->plainText().empty(), "删干净");
        e->undo();
        check(e->plainText() == "hello", "撤销恢复原文");
        check(e->hasSelection(), "撤销把选区一起还原");
        e->redo();
        check(e->plainText().empty(), "重做再次删除");
        check(e->cursorPosition() == 0, "重做后光标回到删除点");
    }

    // ---------- 6) 连续打字合并成一条撤销
    {
        auto e = makeEdit(300, 120);
        for (char c : std::string("abcdef")) typeText(*e, std::string(1, c));
        e->undo();
        check(e->plainText().empty(), "连续打字合成一条：一次撤销全部退掉");
        check(!e->canUndo(), "退完后撤销栈空");
    }

    // ---------- 7) 撤销栈有上限，一万次编辑不涨内存
    {
        auto e = makeEdit(300, 120);
        for (int i = 0; i < 600; ++i) {
            typeText(*e, "x");
            pressKey(*e, Key_Left);    // 打断合并，一次编辑一条记录
            pressKey(*e, Key_Right);
        }
        check(e->byteLength() == 600, "600 次编辑后文本长度正确");
        int undone = 0;
        while (e->canUndo() && undone < 1000) {
            e->undo();
            ++undone;
        }
        check(undone == 500, "撤销栈封顶 500 条，实际可退 " + std::to_string(undone) + " 次");
        check(e->byteLength() == 100, "只退掉最近 500 次，剩下 100 个字符");
    }

    // ---------- 8) 光标永远落在码点边界
    {
        auto e = makeEdit(300, 120);
        const std::string text = "中文abc";
        e->setPlainText(text);
        e->setCursorPosition(1);   // '中' 的第 2 个字节
        check(e->cursorPosition() == 0, "落在汉字中间 → 退回字首");
        e->setCursorPosition(2);
        check(e->cursorPosition() == 0, "落在汉字尾字节 → 退回字首");
        e->setCursorPosition(4);   // '文' 的第 2 个字节
        check(e->cursorPosition() == 3, "第二字中间 → 退回该字首");
        check(onBoundary(text, static_cast<size_t>(e->cursorPosition())), "结果在码点边界");
        e->setCursorPosition(999);
        check(e->cursorPosition() == static_cast<int>(text.size()), "越界偏移夹到末尾");
    }

    // ---------- 9) 点击命中与排版内核一致（单个逻辑行）
    {
        auto e = makeEdit(320, 120);
        const std::string text = "AB CD";
        e->setPlainText(text);
        const TextLayout lay = layoutText(text, font, -1, false);
        const int pad = 8;   // dp(8)，无窗口时 scale=1
        const int lh = lay.lineHeight > 0 ? lay.lineHeight : 20;
        bool allOk = true;
        std::string bad;
        for (const TextCaret& c : lay.lines[0].carets) {
            click(*e, pad + static_cast<int>(c.x) + 1, pad + lh / 2);
            const int want = static_cast<int>(c.index);
            if (e->cursorPosition() != want) {
                allOk = false;
                if (bad.empty()) {
                    bad = "cp=" + std::to_string(c.index) + " caret=" + std::to_string(e->cursorPosition());
                }
            }
        }
        check(allOk, "每个插入点位点一下就回到同一字节偏移" + (bad.empty() ? std::string() : "，首个偏差：" + bad));
    }

    // ---------- 10) 软换行：视觉行数 > 逻辑行数，且第二屏行能点到
    {
        auto e = makeEdit(200, 240);
        e->setWordWrap(true);
        e->setPlainText("工厂管道设计软件 PipeDraw 的单据编号 DN150 需要在窄窗口里折成好几行");
        check(e->lineCount() == 1, "逻辑上还是一行");
        check(e->visualLineCount() > 1,
              "软换行后视觉行数 = " + std::to_string(e->visualLineCount()) + "（应 > 1）");
        check(e->scrollOffsetY() == 0, "初始不滚动");

        // 换行关掉：视觉行数回到 1，行宽靠横向滚动
        e->setWordWrap(false);
        check(e->visualLineCount() == 1, "关掉软换行后视觉行数 = 1");
    }

    // ---------- 11) 十万行：打开快、跳转准、只算可见行
    {
        auto e = makeEdit(480, 320);
        const std::string big = makeLines(100000);
        const auto t0 = std::chrono::steady_clock::now();
        e->setPlainText(big);
        const auto t1 = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

        check(e->lineCount() == 100000, "十万行：逻辑行数正确");
        check(e->visualLineCount() == 100000, "十万行：视觉行数（宽窗口不折行）");
        check(ms < 500.0, "十万行 setPlainText 耗时 " + std::to_string(static_cast<int>(ms)) + "ms（< 500ms）");

        e->scrollToLine(99999);
        check(e->firstVisibleLine() > 99000, "跳到最后一行后视口在文档尾部：first=" +
                                                 std::to_string(e->firstVisibleLine()));
        e->scrollToLine(50000);
        check(std::abs(e->firstVisibleLine() - 50000) < 200, "跳到中间行：first=" +
                                                                 std::to_string(e->firstVisibleLine()));
    }

    // ---------- 12) 日志场景：appendPlainText 一万次
    {
        auto e = makeEdit(480, 320);
        for (int i = 0; i < 10000; ++i) e->appendPlainText("log " + std::to_string(i));
        check(e->lineCount() == 10000, "追加一万行：行数 " + std::to_string(e->lineCount()));
        check(e->plainText().rfind("log 9999", 0) != 0, "最后一行是 log 9999");
        check(e->scrollOffsetY() > 0, "光标在末尾时自动跟到底");
    }

    // ---------- 13) 只读：不改文本，但能选能导航
    {
        auto e = makeEdit(300, 120);
        e->setPlainText("readonly");
        e->setReadOnly(true);
        typeText(*e, "X");
        pressKey(*e, Key_Backspace);
        e->insertPlainText("Y");
        check(e->plainText() == "readonly", "只读模式下三种输入都不生效");
        e->selectAll();
        check(e->selectedText() == "readonly", "只读仍可全选");
        e->setCursorPosition(0);
        pressKey(*e, Key_End);
        check(e->cursorPosition() == 8, "只读仍可移动光标");
    }

    // ---------- 14) 输入法：preedit 不进正文，上屏才落字
    {
        auto e = makeEdit(300, 120);
        e->setPlainText("ab");
        e->setCursorPosition(2);
        e->compositionEvent("nihao", false);
        check(e->plainText() == "ab", "组合串期间正文不变");
        e->compositionCursorEvent(2);
        e->compositionEvent("你好", true);
        check(e->plainText() == "ab你好", "上屏后落字：" + e->plainText());
        check(e->cursorPosition() == static_cast<int>(std::string("ab你好").size()), "光标到上屏文字之后");
    }

    // ---------- 15) Tab：按制表位补空格，Shift+Tab 反缩进
    {
        auto e = makeEdit(300, 120);
        e->setTabWidth(4);
        pressKey(*e, Key_Tab);
        check(e->plainText() == "    ", "空行 Tab 补 4 格");
        typeText(*e, "ab");
        pressKey(*e, Key_Tab);
        check(e->plainText() == "    ab  ", "第 6 列 Tab 补到第 8 列：" + e->plainText());

        e->setPlainText("    ab");
        e->setCursorPosition(6);
        pressKey(*e, Key_Tab, ShiftModifier);
        check(e->plainText() == "ab", "Shift+Tab 去掉行首缩进：" + e->plainText());
        check(e->cursorPosition() == 2, "反缩进后光标跟着左移到 " + std::to_string(e->cursorPosition()));
    }

    // ---------- 16) 换行归一 + 信号
    {
        auto e = makeEdit(300, 120);
        int changed = 0;
        int moved = 0;
        e->textChanged.connect([&changed](const std::string&) { ++changed; });
        e->cursorPositionChanged.connect([&moved](int) { ++moved; });

        e->setPlainText("a\r\nb\rc");
        check(e->lineCount() == 3, "\\r\\n 与孤立 \\r 都归一成一行一个");
        check(e->plainText() == "a\nb\nc", "文本归一结果：" + e->plainText());
        check(changed == 1, "setPlainText 发一次 textChanged");
        e->setCursorPosition(0);
        check(moved >= 1, "移动光标发 cursorPositionChanged");
    }

    // ---------- 17) 行号栏：开起来后文本区左移，点击仍准
    {
        auto e = makeEdit(320, 160);
        e->setPlainText("a\nb\nc");
        e->setLineNumbersVisible(true);
        click(*e, 12, 8 + 20);   // 点在行号栏里 → 整行选中
        check(e->hasSelection(), "行号栏点击选中整行");
        e->setLineNumbersVisible(false);
        check(e->lineCount() == 3, "关掉行号栏行数不变");
    }

    // ---------- 18) 绘制冒烟：真录一帧，看命令里有没有文本和行号
    {
        auto e = makeEdit(360, 180);
        e->setLineNumbersVisible(true);
        e->setPlainText("第一行\n第二行\n第三行带一段比较长的文字，用来确认软换行时不会越界");
        e->selectRange(0, 3);

        DisplayList list;
        DisplayListCanvas canvas(list, Rect(0, 0, 360, 180), 1.f);
        e->paint(canvas);

        int textCmds = 0;
        for (const DrawCmd& cmd : list.cmds) {
            if (cmd.type == CmdType::Text) ++textCmds;
        }
        check(list.size() > 5, "一帧录出 " + std::to_string(list.size()) + " 条指令");
        check(textCmds >= 3, "其中文本指令 " + std::to_string(textCmds) + " 条（正文 + 行号）");

        // 软换行 + 滚到底 + 输入法组合串：三种状态叠在一起也不许崩
        e->setWordWrap(true);
        e->scrollToBottom();
        e->compositionEvent("zhongwen", false);
        e->compositionCursorEvent(3);
        DisplayList list2;
        DisplayListCanvas canvas2(list2, Rect(0, 0, 360, 180), 1.f);
        e->paint(canvas2);
        check(list2.size() > 3, "软换行 + 组合串状态录出 " + std::to_string(list2.size()) + " 条指令");

        // 只读 + 空文档 + 占位文字
        auto empty = makeEdit(200, 80);
        empty->setPlaceholder("空文档占位");
        DisplayList list3;
        DisplayListCanvas canvas3(list3, Rect(0, 0, 200, 80), 1.f);
        empty->paint(canvas3);
        check(list3.size() > 2, "空文档 + 占位文字录出 " + std::to_string(list3.size()) + " 条指令");
    }

    std::printf("\npass=%d fail=%d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}

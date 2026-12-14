// NakedUI - SpinBox 单测：范围钳制 / 步进 / 前缀后缀 / 提交回退 / 键盘与按钮
// 期望输出末行 fails=0。
#include "nakedui/graphics/font.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/spinbox.h"

#include <cstdio>
#include <string>

using namespace nui;

namespace {

int g_fails = 0;

// 每字固定 10px、行高 16px：宽度断言才有确定值
class StubFontEngine : public FontEngine {
public:
    FontId createFont(const FontSpec&, float) override { return 1; }
    int lineHeight(FontId) override { return 16; }
    int ascent(FontId) override { return 12; }
    GlyphId glyph(FontId, uint32_t codepoint) override { return codepoint ? codepoint : 1; }
    int advance(FontId, GlyphId) override { return 10; }
    bool outline(FontId, GlyphId, GlyphOutline&) override { return false; }
};

StubFontEngine g_stubFont;

void check(bool ok, const std::string& tag, const std::string& detail) {
    if (!ok) ++g_fails;
    std::printf("%s %-44s %s\n", ok ? "PASS" : "FAIL", tag.c_str(), detail.c_str());
}

void expectInt(const char* tag, int got, int want) {
    char buf[128];
    std::snprintf(buf, sizeof buf, "got=%d want=%d", got, want);
    check(got == want, tag, buf);
}

void expectStr(const char* tag, const std::string& got, const std::string& want) {
    check(got == want, tag, "got=\"" + got + "\" want=\"" + want + "\"");
}

// 走真实路径敲回车：文本提交 / 键盘步进都经过这条链
void pressEnter(SpinBox& sb) {
    KeyEvent e(Key_Return, 0, std::string());
    sb.editor()->keyPressEvent(e);
}

void pressKey(SpinBox& sb, int key) {
    KeyEvent e(key, 0, std::string());
    sb.editor()->keyPressEvent(e);
}

// ---- 1. 值与范围 ----
void testRange() {
    std::printf("\n[1] 值与范围\n");
    SpinBox sb;
    expectInt("默认 min", sb.minimum(), 0);
    expectInt("默认 max", sb.maximum(), 99);
    expectInt("默认值", sb.value(), 0);
    expectStr("默认文本", sb.text(), "0");

    int hits = 0;
    int last = -1;
    sb.valueChanged.connect([&](int v) {
        ++hits;
        last = v;
    });

    sb.setValue(42);
    expectInt("setValue 生效", sb.value(), 42);
    expectInt("程序设值也发 valueChanged（QSpinBox 语义）", hits, 1);
    expectInt("信号带新值", last, 42);

    sb.setValue(42);
    expectInt("同值不重复发", hits, 1);

    sb.setValue(1000);
    expectInt("超出上限被夹住", sb.value(), 99);
    sb.setValue(-5);
    expectInt("低于下限被夹住", sb.value(), 0);

    // range 给反了：自动交换（与 ProgressBar 一条规矩）
    sb.setRange(80, 20);
    expectInt("倒序参数自动交换 min", sb.minimum(), 20);
    expectInt("倒序参数自动交换 max", sb.maximum(), 80);
    expectInt("换范围后值被夹回", sb.value(), 20);
}

// ---- 2. 步进与回绕 ----
void testStep() {
    std::printf("\n[2] 步进\n");
    SpinBox sb;
    sb.setRange(0, 10);
    sb.setValue(5);
    expectInt("默认 singleStep", sb.singleStep(), 1);
    expectInt("默认 pageStep", sb.pageStep(), 10);

    sb.stepBy(1);
    expectInt("+1", sb.value(), 6);
    sb.stepBy(-2);
    expectInt("-2", sb.value(), 4);

    sb.setSingleStep(3);
    sb.stepBy(1);
    expectInt("按 singleStep 走", sb.value(), 7);
    sb.stepBy(5);
    expectInt("撞上限夹住", sb.value(), 10);

    sb.setPageStep(4);
    expectInt("pageStep 可设", sb.pageStep(), 4);

    // 回绕：到顶继续加 = 回到 min，而不是卡住
    sb.setSingleStep(1);
    sb.setWrapping(true);
    sb.setValue(10);
    sb.stepBy(1);
    expectInt("回绕到 min", sb.value(), 0);
    sb.stepBy(-1);
    expectInt("回绕到 max", sb.value(), 10);

    // 大步长跨圈：按 range 长度取模
    sb.setValue(9);
    sb.setSingleStep(5);
    sb.stepBy(1);
    expectInt("跨圈取模 9+5→3", sb.value(), 3);

    // 不循环时越界就是夹住
    sb.setWrapping(false);
    sb.setSingleStep(1);
    sb.setValue(10);
    sb.stepBy(1);
    expectInt("关掉回绕后夹住", sb.value(), 10);
}

// ---- 3. 前缀 / 后缀 / 文本显示 ----
void testText() {
    std::printf("\n[3] 文本\n");
    SpinBox sb;
    sb.setRange(1, 500);
    sb.setSuffix(" mm");
    sb.setValue(120);
    expectStr("带后缀", sb.text(), "120 mm");

    sb.setPrefix("L=");
    expectStr("带前缀与后缀", sb.text(), "L=120 mm");
    expectStr("编辑框同步", sb.editor()->text(), "L=120 mm");

    // 提交：前缀必须原样在，否则当作无效输入退回
    sb.editor()->setText("L=200 mm");
    pressEnter(sb);
    expectInt("完整串解析", sb.value(), 200);
    expectStr("规范化回显", sb.text(), "L=200 mm");

    sb.editor()->setText("200");
    pressEnter(sb);
    expectInt("缺前缀视为无效 → 值不变", sb.value(), 200);
    expectStr("文本退回上一个有效值", sb.editor()->text(), "L=200 mm");

    sb.editor()->setText("L=abc mm");
    pressEnter(sb);
    expectInt("非数字无效", sb.value(), 200);
    expectStr("仍退回有效值", sb.editor()->text(), "L=200 mm");

    sb.editor()->setText("L=9999 mm");
    pressEnter(sb);
    expectInt("超范围提交被夹住", sb.value(), 500);
    expectStr("回显夹后的值", sb.editor()->text(), "L=500 mm");

    sb.editor()->setText("  L=7 mm  ");
    pressEnter(sb);
    expectInt("前后空格容忍", sb.value(), 7);
}

// ---- 4. 键盘跟踪与特殊键 ----
void testKeyboard() {
    std::printf("\n[4] 键盘\n");
    SpinBox sb;
    sb.setRange(0, 100);
    sb.setKeyboardTracking(true);
    sb.editor()->setText("55");
    expectInt("输入过程中实时改值", sb.value(), 55);

    sb.editor()->setText("500");
    expectInt("超范围不实时改值", sb.value(), 55);
    pressEnter(sb);
    expectInt("提交时才夹住", sb.value(), 100);

    sb.setValue(50);
    pressKey(sb, Key_Up);
    expectInt("Up 加一步", sb.value(), 51);
    pressKey(sb, Key_Down);
    expectInt("Down 减一步", sb.value(), 50);

    sb.setPageStep(20);
    pressKey(sb, Key_PageUp);
    expectInt("PageUp 走 pageStep", sb.value(), 70);
    pressKey(sb, Key_PageDown);
    expectInt("PageDown 走 pageStep", sb.value(), 50);

    // 关掉 keyboardTracking：打字不再及时改值
    sb.setKeyboardTracking(false);
    sb.editor()->setText("80");
    expectInt("关掉跟踪后不实时改", sb.value(), 50);
    pressEnter(sb);
    expectInt("回车仍然提交", sb.value(), 80);
}

// ---- 5. 鼠标按钮与几何 ----
void testButtons() {
    std::printf("\n[5] 按钮\n");
    SpinBox sb;
    sb.setRange(0, 99);
    sb.setValue(10);
    sb.setGeometry(Rect(0, 0, 120, 34));

    const Rect up = sb.upButtonRect();
    const Rect dn = sb.downButtonRect();
    const Rect col = sb.buttonColumnRect();
    check(!col.isEmpty(), "默认有箭头列", "not empty");
    expectInt("上下两格等高", up.h + dn.h, col.h);
    expectInt("箭头列贴右边", col.x + col.w, 120 - sb.dp(2));

    MouseEvent p1(MouseAction::MousePress, Point(up.x + up.w / 2, up.y + up.h / 2), Point(0, 0),
                  MouseButton::Left, 0, 0, NoModifier);
    check(sb.mousePressEvent(p1), "按上箭头被接受", "accepted");
    expectInt("点一下加一步", sb.value(), 11);
    MouseEvent r1(MouseAction::MouseRelease, Point(up.x + 2, up.y + 2), Point(0, 0), MouseButton::Left, 0, 0,
                  NoModifier);
    sb.mouseReleaseEvent(r1);

    MouseEvent p2(MouseAction::MousePress, Point(dn.x + 2, dn.y + 2), Point(0, 0), MouseButton::Left, 0, 0,
                  NoModifier);
    sb.mousePressEvent(p2);
    expectInt("按下箭头减一步", sb.value(), 10);
    sb.mouseReleaseEvent(r1);

    // 滚轮
    MouseEvent w(MouseAction::MouseWheel, Point(40, 17), Point(0, 0), MouseButton::None, 0, 120, NoModifier);
    check(sb.wheelEvent(w), "滚轮被接受", "accepted");
    expectInt("滚一格加一步", sb.value(), 11);
    MouseEvent w2(MouseAction::MouseWheel, Point(40, 17), Point(0, 0), MouseButton::None, 0, -120, NoModifier);
    sb.wheelEvent(w2);
    expectInt("反向滚一格减一步", sb.value(), 10);

    // 点在编辑区不抢（交给内部编辑框）
    MouseEvent mid(MouseAction::MousePress, Point(20, 17), Point(0, 0), MouseButton::Left, 0, 0, NoModifier);
    check(!sb.mousePressEvent(mid), "编辑区不抢鼠标", "pass");

    // NoButtons：编辑框吃满，箭头列消失
    sb.setButtonSymbols(SpinBox::ButtonSymbols::NoButtons);
    check(sb.buttonColumnRect().isEmpty(), "NoButtons 无箭头列", "empty");
    expectInt("编辑框吃满宽度", sb.fieldRect().w, 120 - sb.dp(4));
    expectInt("最小宽也变小", sb.minimumSizeHint().w, sb.dp(44));
}

// ---- 6. 只读与尺寸 ----
void testReadOnlyAndSize() {
    std::printf("\n[6] 只读与尺寸\n");
    SpinBox sb;
    sb.setRange(0, 999);
    sb.setValue(7);
    check(!sb.isReadOnly(), "默认可编辑", "false");
    sb.setReadOnly(true);
    check(sb.isReadOnly(), "只读生效", "true");
    check(sb.editor()->isReadOnly(), "内部编辑框同步只读", "true");

    const int w2 = sb.sizeHint().w;
    sb.setValue(999);
    const int w3 = sb.sizeHint().w;
    expectInt("位数变多宽度不变（按最大位数预留）", w3, w2);
    check(w3 > sb.minimumSizeHint().w, "sizeHint 大于最小宽", "wider");

    sb.setButtonSymbols(SpinBox::ButtonSymbols::NoButtons);
    check(sb.sizeHint().w < w3, "去掉箭头列更窄", "narrower");
}

// ---- 7. 点进去 = 选中数值 ----
void testClickSelect() {
    std::printf("\n[7] 点选数值\n");
    SpinBox sb;
    sb.setRange(0, 999);
    sb.setPrefix("L=");
    sb.setSuffix(" mm");
    sb.setValue(120);
    sb.setGeometry(Rect(0, 0, 140, 34));

    const Rect f = sb.fieldRect();
    MouseEvent press(MouseAction::MousePress, Point(f.x + f.w / 2, f.y + f.h / 2), Point(0, 0),
                           MouseButton::Left, 0, 0, NoModifier);
    check(sb.editor()->mousePressEvent(press), "点文字区由编辑框接受", "accepted");
    expectStr("选中范围只有数字（不含前后缀）", sb.editor()->selectedText(), "120");

    // 选着数字直接敲 = 替换数字，前后缀仍在 → 串合法
    KeyEvent k(0, 0, std::string("7"));
    sb.editor()->charInputEvent(k);
    expectStr("替换后前后缀保留", sb.editor()->text(), "L=7 mm");
    expectInt("实时跟踪生效", sb.value(), 7);

    MouseEvent rel(MouseAction::MouseRelease, Point(f.x + 4, f.y + 4), Point(0, 0), MouseButton::Left, 0, 0,
                         NoModifier);
    sb.editor()->mouseReleaseEvent(rel);
}

}  // namespace

int main() {
    setFontEngine(&g_stubFont);
    std::printf("NakedUI SpinBox test\n");
    testRange();
    testStep();
    testText();
    testKeyboard();
    testButtons();
    testReadOnlyAndSize();
    testClickSelect();
    std::printf("\nfails=%d\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}
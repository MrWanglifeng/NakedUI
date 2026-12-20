// NakedUI - Switch 单测：状态迁移、信号次数、点击/键盘、几何、样式
// 期望输出末行 fails=0。
#include "nakedui/graphics/font.h"
#include "nakedui/widgets/switch.h"

#include <cstdio>
#include <string>

using namespace nui;

namespace {

int g_fails = 0;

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
    std::printf("%s %-42s %s\n", ok ? "PASS" : "FAIL", tag.c_str(), detail.c_str());
}

void expectInt(const char* tag, int got, int want) {
    char buf[128];
    std::snprintf(buf, sizeof buf, "got=%d want=%d", got, want);
    check(got == want, tag, buf);
}

void expectRect(const char* tag, const Rect& got, const Rect& want) {
    char buf[192];
    std::snprintf(buf, sizeof buf, "got=(%d,%d,%d,%d) want=(%d,%d,%d,%d)", got.x, got.y, got.w, got.h, want.x,
                  want.y, want.w, want.h);
    check(got == want, tag, buf);
}

// 事件是 protected：测试里开个口子
class TestSwitch : public Switch {
public:
    using Switch::Switch;   // 继承构造函数（using 声明不会自动带过来）
    using Switch::keyPressEvent;
    using Switch::mouseMoveEvent;
    using Switch::mousePressEvent;
    using Switch::mouseReleaseEvent;
};

MouseEvent press(const Point& p) {
    return MouseEvent(MouseAction::MousePress, p, p, MouseButton::Left, LeftButton, 0, NoModifier);
}
MouseEvent release(const Point& p) {
    return MouseEvent(MouseAction::MouseRelease, p, p, MouseButton::Left, NoButton, 0, NoModifier);
}
KeyEvent key(int k) { return KeyEvent(k, NoModifier, std::string()); }

// ---- 1. 程序设置：不播动画、不发信号 ----
void testSetChecked() {
    std::printf("\n[1] setChecked\n");
    TestSwitch s("自动保存");
    int emits = 0;
    bool last = true;
    s.toggled.connect([&](bool on) {
        ++emits;
        last = on;
    });

    check(!s.isChecked(), "默认关", "false");
    s.setChecked(true);
    check(s.isChecked(), "setChecked(true)", "true");
    expectInt("setChecked 不发 toggled", emits, 0);
    s.setChecked(true);  // 幂等
    expectInt("重复 setChecked 不发", emits, 0);
    s.setChecked(false);
    check(!s.isChecked(), "setChecked(false)", "false");

    // toggle 才发，并且带上新状态
    s.toggle();
    expectInt("toggle 发一次", emits, 1);
    check(last, "toggled 参数=新状态", "true");
    s.toggle();
    expectInt("再 toggle 又一次", emits, 2);
    check(!last, "toggled 参数=false", "false");
}

// ---- 2. 禁用 ----
void testDisabled() {
    std::printf("\n[2] 禁用\n");
    TestSwitch s("x");
    s.setEnabled(false);
    int emits = 0;
    s.toggled.connect([&](bool) { ++emits; });
    s.toggle();
    expectInt("禁用时 toggle 无效", emits, 0);
    check(!s.isChecked(), "禁用时状态不变", "false");

    TestSwitch t("y");
    t.setEnabled(false);
    t.setChecked(true);  // 程序设置不受 enabled 限制（与 CheckBox 一致）
    check(t.isChecked(), "禁用时仍可程序设置", "true");
}

// ---- 3. 鼠标：按下+松开都在控件内才切换 ----
void testMouse() {
    std::printf("\n[3] 鼠标\n");
    TestSwitch s("x");
    s.setGeometry(Rect(0, 0, 120, 28));
    int emits = 0;
    s.toggled.connect([&](bool) { ++emits; });

    MouseEvent p1 = press(Point(10, 10));
    check(s.mousePressEvent(p1), "按下被接受", "true");
    MouseEvent r1 = release(Point(10, 10));
    check(s.mouseReleaseEvent(r1), "松开被接受", "true");
    expectInt("点一下切换", emits, 1);

    // 按下在内、松开跑到控件外：不切换（拖出去松手等于取消）
    MouseEvent p2 = press(Point(10, 10));
    s.mousePressEvent(p2);
    MouseEvent r2 = release(Point(500, 500));
    s.mouseReleaseEvent(r2);
    expectInt("松手在控件外不切换", emits, 1);

    // 边界外按下：直接不吃事件
    MouseEvent p3 = press(Point(500, 500));
    check(!s.mousePressEvent(p3), "界外按下返回 false", "false");

    // 右键不处理
    MouseEvent rb(MouseAction::MousePress, Point(10, 10), Point(10, 10), MouseButton::Right, RightButton, 0,
                  NoModifier);
    check(!s.mousePressEvent(rb), "右键按下返回 false", "false");
}

// ---- 4. 键盘 ----
void testKeyboard() {
    std::printf("\n[4] 键盘\n");
    TestSwitch s("x");
    int emits = 0;
    s.toggled.connect([&](bool) { ++emits; });

    KeyEvent space = key(Key_Space);
    check(s.keyPressEvent(space), "Space 被接受", "true");
    expectInt("Space 切换一次", emits, 1);
    check(s.isChecked(), "Space 后为开", "true");

    KeyEvent tab = key(Key_Tab);
    check(!s.keyPressEvent(tab), "Tab 不处理", "false");
    expectInt("Tab 不切换", emits, 1);
}

// ---- 5. 几何与尺寸 ----
void testGeometry() {
    std::printf("\n[5] 几何\n");
    TestSwitch s("开关");
    s.setGeometry(Rect(0, 0, 200, 28));

    expectRect("trackRect 垂直居中", s.trackRect(), Rect(0, 4, 36, 20));
    // 文字区从轨道右边 + gap(8) 开始
    expectRect("labelRect", s.labelRect(), Rect(44, 0, 156, 28));

    // 36 + 8 + 两字(20)
    expectInt("sizeHint 宽", s.sizeHint().w, 64);
    expectInt("sizeHint 高 = controlHeightSmall", s.sizeHint().h, 28);
    expectInt("minimumSizeHint 宽 = 轨道宽", s.minimumSizeHint().w, 36);
    expectInt("minimumSizeHint 高 = 轨道高", s.minimumSizeHint().h, 20);

    // 无文字时只剩轨道宽
    TestSwitch bare;
    expectInt("无文字 sizeHint 宽", bare.sizeHint().w, 36);
}

// ---- 6. 样式 ----
void testStyle() {
    std::printf("\n[6] 样式\n");
    TestSwitch s("x");
    // trackRect 会按控件尺寸夹取，未布局时 rect 为空；先给一个可用几何再断言主题轨道宽。
    s.setGeometry(Rect(0, 0, 200, 40));
    expectInt("主题轨道宽", s.trackRect().w, 36);
    check(!s.hasExplicitStyle(), "默认跟随主题", "false");

    SwitchStyle st = s.style();
    st.trackWidth = 60;
    st.trackHeight = 26;
    s.setStyle(st);
    check(s.hasExplicitStyle(), "setStyle 生效", "true");
    s.setGeometry(Rect(0, 0, 200, 40));
    expectRect("覆盖后的 trackRect", s.trackRect(), Rect(0, 7, 60, 26));
    expectInt("覆盖后 sizeHint 宽", s.sizeHint().w, 60 + 8 + 10);

    s.clearStyle();
    check(!s.hasExplicitStyle(), "clearStyle 回到主题", "false");
    expectInt("回主题轨道宽", s.trackRect().w, 36);

    // 换主题通知不崩，且能重解析
    s.notifyStyleChanged();
    expectInt("notifyStyleChanged 后仍可查询", s.trackRect().w, 36);
}

}  // namespace

int main() {
    setFontEngine(&g_stubFont);
    std::printf("NakedUI Switch test\n");
    testSetChecked();
    testDisabled();
    testMouse();
    testKeyboard();
    testGeometry();
    testStyle();
    std::printf("\nfails=%d\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}
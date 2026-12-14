// 命令组验收：CommandGroup / CommandButton
//
// 口径（与 include/nakedui/widgets/commandgroup.h 的注释对齐）：
//   * 组里承载的是真 CommandButton 控件；组只负责"选档 + 排列 + 互斥 + 组级装饰"；
//   * Auto 档 **从大到小**依次优先（Large → Medium → Small），装不下才降；
//   * 档位/朝向随宿主类型走：Ribbon 大横排、Sidebar 小竖排；
//   * 整组只占一个 Tab 停留点，组内用方向键走（到头不循环），空格/回车激活，
//     Home/End 到两端，PageUp/PageDown 翻页；游标移出视口时自动滚回来。
#include "platform/win32/win32_font_catalog.h"
#include "nakedui/core/application.h"
#include "nakedui/core/window.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/font.h"
#include "nakedui/theme/theme.h"
#include "nakedui/widgets/commandbutton.h"
#include "nakedui/widgets/commandgroup.h"
#include "nakedui/widgets/button.h"
#include "raster/display_list_canvas.h"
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

void checkInt(const std::string& name, int got, int want) {
    check(got == want, name + " = " + std::to_string(got) + "（期望 " + std::to_string(want) + "）");
}

// 造一条 8 枚按钮的横排命令组（字长不一，用来验自由宽度）
CommandGroup* makeStrip(Widget* parent, int buttons = 8) {
    auto* g = new CommandGroup(CommandGroup::Orientation::Horizontal, parent);
    static const char* kText[8] = {"选择", "对焊接头", "支管接头", "角接接头",
                                   "补强圈", "螺纹连接", "支架焊缝", "法兰连接"};
    for (int i = 0; i < buttons; ++i) g->addButton(kText[i % 8], IconId::Grid);
    return g;
}

int paintCommands(CommandGroup& g) {
    DisplayList list;
    DisplayListCanvas canvas(list, Rect(0, 0, g.width(), g.height()), 1.f);
    g.paint(canvas);
    return list.size();
}

// ---------------------------------------------------------------- 1. 档位

void testAutoSizeOrder() {
    std::printf("\n[1] Auto 从大到小依次优先\n");

    // 宽高都给足 → Large（图标上、文字下）
    {
        auto* host = new Widget();
        auto* g = makeStrip(host);
        g->setGeometry(Rect(0, 0, 1600, 96));
        check(g->resolvedItemSize() == CommandButtonSize::Large, "空间充足 → Large");
        // 自由宽度：字长的按钮不会和字短的一样宽
        check(g->buttonRect(0).w != g->buttonRect(1).w, "自由宽度：不同文字得到不同宽");
        check(g->buttonRect(0).h <= 96, "按钮高不超过宿主给的高度");
        delete host;
    }
    // 高度只够中档 → Medium（降档由交叉方向卡住，不是按宽度）
    {
        auto* host = new Widget();
        auto* g = makeStrip(host);
        g->setGeometry(Rect(0, 0, 1600, 40));
        check(g->resolvedItemSize() == CommandButtonSize::Medium, "高度只够中档 → Medium");
        delete host;
    }
    // 宽度很窄 → Small + 溢出
    {
        auto* host = new Widget();
        auto* g = makeStrip(host);
        g->setGeometry(Rect(0, 0, 240, 40));
        check(g->resolvedItemSize() == CommandButtonSize::Small, "窄带 → Small");
        check(g->hasOverflow(), "窄带同时开溢出");
        delete host;
    }
    // 宿主类型：侧栏窄轨 → 小档竖排；功能区 → 大档横排
    {
        auto* host = new Widget();
        auto* rail = makeStrip(host, 5);
        rail->setHost(CommandGroup::Host::Sidebar);
        rail->setGeometry(Rect(0, 0, 44, 400));
        check(rail->orientation() == CommandGroup::Orientation::Vertical, "侧栏宿主 → 竖排");
        check(rail->resolvedItemSize() == CommandButtonSize::Small, "侧栏宿主 → Small");
        delete host;
    }
    {
        auto* host = new Widget();
        auto* g = makeStrip(host, 4);
        g->setHost(CommandGroup::Host::Ribbon);
        g->setGeometry(Rect(0, 0, 900, 92));
        check(g->orientation() == CommandGroup::Orientation::Horizontal, "功能区宿主 → 横排");
        check(g->resolvedItemSize() == CommandButtonSize::Large, "功能区宿主 → Large");
        delete host;
    }
    // 显式设档永远压过 Auto
    {
        auto* host = new Widget();
        auto* g = makeStrip(host);
        g->setGeometry(Rect(0, 0, 1600, 96));
        g->setItemSize(CommandButtonSize::Small);
        check(!g->isAutoItemSize(), "setItemSize 关掉 Auto");
        check(g->resolvedItemSize() == CommandButtonSize::Small, "显式 Small 不被抬高");
        delete host;
    }
}

// ---------------------------------------------------------------- 2. 键盘

void testKeyboard() {
    std::printf("\n[2] 键盘导航（整组一个 Tab 点）\n");
    Window win("cg-test");
    win.resize(1200, 200);
    // 离屏跑：不 show()（不建窗口也不闪），但对内可见 —— 焦点链只认 isVisible()
    win.setVisible(true);

    auto* before = new Button("before", &win);
    auto* g = makeStrip(&win, 5);
    g->setGeometry(Rect(0, 40, 900, 64));
    g->setCurrentIndex(0);

    auto* after = new Button("after", &win);

    // Tab 链里只有组自己这一站，组内按钮不在链上
    win.setFocusWidget(before);
    win.frameKeyPress(Key_Tab, 0);
    check(win.focusWidget() == g, "Tab 落到组本身（不落到组内按钮）");
    checkInt("进组后游标 = 当前项", g->cursorIndex(), 0);

    int activated = -1;
    g->buttonClicked.connect([&](int i) { activated = i; });

    win.frameKeyPress(Key_Right, 0);
    checkInt("右移一格", g->cursorIndex(), 1);
    win.frameKeyPress(Key_End, 0);
    checkInt("End 到最后一枚", g->cursorIndex(), 4);
    win.frameKeyPress(Key_Right, 0);
    checkInt("到头不循环", g->cursorIndex(), 4);
    win.frameKeyPress(Key_Home, 0);
    checkInt("Home 回第一枚", g->cursorIndex(), 0);
    win.frameKeyPress(Key_Left, 0);
    checkInt("起始端也不循环", g->cursorIndex(), 0);

    win.frameKeyPress(Key_Right, 0);   // 游标到 1
    win.frameKeyPress(Key_Space, 0);
    checkInt("空格激活游标那一枚", activated, 1);
    checkInt("互斥组连带选中它", g->currentIndex(), 1);
    win.frameKeyPress(Key_Return, 0);
    checkInt("回车同样激活", activated, 1);

    // Tab 继续往后走：整组只耽误一次 Tab
    win.frameKeyPress(Key_Tab, 0);
    check(win.focusWidget() == after, "Tab 离开整组，直接到下一个控件");

    // 竖排用上下，左右不接
    auto* rail = new CommandGroup(CommandGroup::Orientation::Vertical, &win);
    rail->addButton("A", IconId::Grid);
    rail->addButton("B", IconId::Grid);
    rail->setGeometry(Rect(0, 40, 44, 200));
    win.setFocusWidget(nullptr);
    rail->setFocus();
    win.frameKeyPress(Key_Down, 0);
    checkInt("竖排下移", rail->cursorIndex(), 1);
    win.frameKeyPress(Key_Left, 0);
    checkInt("竖排不接左右键", rail->cursorIndex(), 1);
}

// ---------------------------------------------------------------- 3. 溢出与游标自动滚动

void testOverflowKeyboard() {
    std::printf("\n[3] 溢出时键盘翻页 / 游标自动滚入\n");
    Window win("cg-test-overflow");
    win.resize(600, 200);
    auto* g = makeStrip(&win, 8);
    g->setGeometry(Rect(0, 20, 240, 40));
    check(g->hasOverflow(), "窄带溢出");

    // 游标走到视口外的按钮：滚动量应该跟上（不必等动画跑完，target 已经挪了）
    g->setCurrentIndex(0);
    g->setFocus();
    for (int i = 0; i < 7; ++i) win.frameKeyPress(Key_Right, 0);
    checkInt("游标到最后一枚", g->cursorIndex(), 7);
    g->animate(1000.0);   // 离屏没有帧循环，手动把滚动动画跑到底
    check(g->scrollOffset() > 0, "游标移出视口后自动滚回来");

    const int before = g->scrollOffset();
    win.frameKeyPress(Key_PageUp, 0);
    g->animate(1000.0);
    check(g->scrollOffset() < before, "PageUp 往回翻");

    // 不溢出时 PageUp/PageDown 不吞键（留给外层滚动容器）
    auto* small = makeStrip(&win, 2);
    small->setGeometry(Rect(0, 90, 600, 64));
    check(!small->hasOverflow(), "宽带给足不溢出");
    KeyEvent e(Key_PageDown, 0, std::string());
    check(!small->keyPressEvent(e), "不溢出时 PageDown 不接");
}

// ---------------------------------------------------------------- 4. 绘制冒烟

void testPaint() {
    std::printf("\n[4] 绘制冒烟\n");
    auto* host = new Widget();
    auto* g = makeStrip(host, 6);
    g->addSeparator();
    g->setGeometry(Rect(0, 0, 700, 64));
    check(paintCommands(*g) > 0, "有绘制指令");
    delete host;
}

}  // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    TtfFontEngine engine(&win32::resolveFontFiles);
    setFontEngine(&engine);

    testAutoSizeOrder();
    testKeyboard();
    testOverflowKeyboard();
    testPaint();

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    std::printf("fails=%d\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}

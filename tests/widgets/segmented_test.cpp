// 分段控件验收：SegmentedControl
//
// 口径（与 docs/HANDOFF.md §4.8 对齐）：
//   * 一条轨道 + N 个等宽段落，选中段是一块滑块；段不建子控件；
//   * setCurrentIndex 只在真变了时发 currentChanged（程序设置也发，-1 = 不选）；
//   * 点段切换（按下拖出松手 = 取消）、←/→/Home/End 切换、禁用一律不响应。
#include "platform/win32/win32_font_catalog.h"
#include "nakedui/core/application.h"
#include "nakedui/graphics/font.h"
#include "nakedui/widgets/segmented.h"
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

void clickAt(SegmentedControl& s, const Point& p) {
    MouseEvent down(MousePress, p, p, MouseButton::Left, LeftButton, 0, NoModifier);
    s.mousePressEvent(down);
    MouseEvent up(MouseRelease, p, p, MouseButton::Left, NoButton, 0, NoModifier);
    s.mouseReleaseEvent(up);
}

void pressKey(SegmentedControl& s, int key) {
    KeyEvent e(key, NoModifier, std::string());
    s.keyPressEvent(e);
}

int paintCommands(SegmentedControl& s) {
    DisplayList list;
    DisplayListCanvas canvas(list, Rect(0, 0, s.width(), s.height()), 1.f);
    s.paint(canvas);
    return list.size();
}

// ---------------------------------------------------------------- 1. 段与选择

void testItems() {
    std::printf("\n[1] 段与选择\n");
    SegmentedControl s;
    checkInt("初始 0 段", s.itemCount(), 0);
    checkInt("初始不选", s.currentIndex(), -1);

    const int a = s.addItem("单页");
    const int b = s.addItem("连续");
    const int c = s.addItem("双页");
    checkInt("索引 0/1/2", a + b + c, 3);
    checkInt("段数", s.itemCount(), 3);
    checkInt("首段默认选中", s.currentIndex(), 0);
    check(s.itemText(1) == "连续", "itemText");
    check(s.itemText(9).empty(), "越界 itemText 为空");

    s.setItemText(0, "单页视图");
    check(s.itemText(0) == "单页视图", "setItemText");

    const int ins = s.insertItem(0, "封面");
    checkInt("insertItem 返回索引", ins, 0);
    check(s.itemText(0) == "封面", "插入位置正确");
    checkInt("插入在选中段之前 → 选中后移", s.currentIndex(), 1);

    int changes = 0;
    int last = -9;
    s.currentChanged.connect([&](int i) {
        ++changes;
        last = i;
    });

    s.setCurrentIndex(3);
    checkInt("setCurrentIndex(3)", s.currentIndex(), 3);
    checkInt("发一次信号", changes, 1);
    checkInt("信号值", last, 3);

    s.setCurrentIndex(3);
    checkInt("设成当前值不发信号", changes, 1);
    s.setCurrentIndex(9);
    checkInt("越界忽略", s.currentIndex(), 3);
    s.setCurrentIndex(-1);
    checkInt("-1 = 不选", s.currentIndex(), -1);
    checkInt("不选也发信号", last, -1);

    s.clearItems();
    checkInt("clearItems", s.itemCount(), 0);
    checkInt("清空后不选", s.currentIndex(), -1);
}

// ---------------------------------------------------------------- 2. 几何与命中

void testGeometry() {
    std::printf("\n[2] 几何与命中\n");
    SegmentedControl s;
    s.addItem("一");
    s.addItem("二");
    s.addItem("三");
    s.setGeometry(Rect(0, 0, 300, 28));

    const int pad = s.dp(2);
    const Rect r0 = s.segmentRect(0);
    const Rect r2 = s.segmentRect(2);
    checkInt("首段左边留出轨道内边距", r0.x, pad);
    checkInt("末段右边留出轨道内边距", s.width() - r2.right(), pad);
    const int gap = s.dp(6);
    const int usable = 300 - pad * 2 - gap * 2;
    checkInt("相邻段之间留 6dp 间距", s.segmentRect(1).x - r0.right(), gap);
    checkInt("三段等分（首段宽）", r0.w, usable / 3 + (0 < usable % 3 ? 1 : 0));
    check(r0.w > 0, "段宽为正");
    checkInt("越界段为空矩形", s.segmentRect(5).w, 0);
    checkInt("首段中心命中 0", s.segmentAt(Point(r0.x + r0.w / 2, 14)), 0);
    checkInt("第三段中心命中 2", s.segmentAt(Point(r2.x + r2.w / 2, 14)), 2);
    checkInt("轨道内边距处不命中", s.segmentAt(Point(0, 14)), -1);
    checkInt("控件外不命中", s.segmentAt(Point(-5, 14)), -1);

    check(s.sizeHint().h >= s.dp(28), "高度至少 28dp");
    check(s.sizeHint().w > 0, "宽度为正");
    check(s.minimumSizeHint().w < s.sizeHint().w, "最小宽度更小");
}

// ---------------------------------------------------------------- 3. 鼠标

void testMouse() {
    std::printf("\n[3] 点击切换\n");
    SegmentedControl s;
    s.addItem("一");
    s.addItem("二");
    s.addItem("三");
    s.setGeometry(Rect(0, 0, 300, 28));

    int changes = 0;
    s.currentChanged.connect([&](int) { ++changes; });

    const Rect r1 = s.segmentRect(1);
    clickAt(s, Point(r1.x + r1.w / 2, r1.y + r1.h / 2));
    checkInt("点第二段 → 选中 1", s.currentIndex(), 1);
    checkInt("发一次", changes, 1);

    // 按下在第二段、松开在第三段 = 取消
    const Rect r2 = s.segmentRect(2);
    const Point down(r1.x + 2, r1.y + 2);
    MouseEvent press(MousePress, down, down, MouseButton::Left, LeftButton, 0, NoModifier);
    s.mousePressEvent(press);
    const Point up(r2.x + r2.w / 2, r2.y + 2);
    MouseEvent release(MouseRelease, up, up, MouseButton::Left, NoButton, 0, NoModifier);
    s.mouseReleaseEvent(release);
    checkInt("拖到别的段松手不切换", s.currentIndex(), 1);
    checkInt("也不发信号", changes, 1);

    // 悬停：mouseMove 只更 hover，不选中
    MouseEvent move(MouseMove, Point(r2.x + 2, 14), Point(r2.x + 2, 14), MouseButton::None, NoButton, 0,
                    NoModifier);
    s.mouseMoveEvent(move);
    checkInt("悬停不改变选中", s.currentIndex(), 1);
    s.leaveEvent();

    // 右键 / 空白 / 禁用
    MouseEvent right(MousePress, Point(r1.x + 2, 14), Point(r1.x + 2, 14), MouseButton::Right, RightButton,
                     0, NoModifier);
    check(!s.mousePressEvent(right), "右键不处理");
    checkInt("禁用前选中 1", s.currentIndex(), 1);
    s.setEnabled(false);
    clickAt(s, Point(r1.x + 2, 14));
    checkInt("禁用时点击无效", s.currentIndex(), 1);
    s.setEnabled(true);
}

// ---------------------------------------------------------------- 4. 键盘

void testKeys() {
    std::printf("\n[4] 键盘切换\n");
    SegmentedControl s;
    s.addItem("一");
    s.addItem("二");
    s.addItem("三");
    s.setGeometry(Rect(0, 0, 300, 28));

    pressKey(s, Key_Right);
    checkInt("→ 到 1", s.currentIndex(), 1);
    pressKey(s, Key_Right);
    checkInt("→ 到 2", s.currentIndex(), 2);
    pressKey(s, Key_Right);
    checkInt("→ 到头不越界", s.currentIndex(), 2);
    pressKey(s, Key_Left);
    checkInt("← 到 1", s.currentIndex(), 1);
    pressKey(s, Key_Home);
    checkInt("Home 到 0", s.currentIndex(), 0);
    pressKey(s, Key_Left);
    checkInt("← 到头不越界", s.currentIndex(), 0);
    pressKey(s, Key_End);
    checkInt("End 到末段", s.currentIndex(), 2);

    KeyEvent tab(Key_Tab, NoModifier, std::string());
    check(!s.keyPressEvent(tab), "Tab 不吞");

    s.setEnabled(false);
    pressKey(s, Key_Left);
    checkInt("禁用时键盘无效", s.currentIndex(), 2);
}

// ---------------------------------------------------------------- 5. 样式与绘制

void testStyleAndPaint() {
    std::printf("\n[5] 样式与绘制\n");
    SegmentedControl s;
    s.addItem("一");
    s.addItem("二");
    s.setGeometry(Rect(0, 0, 200, 28));
    check(paintCommands(s) >= 4, "轨道 + 滑块 + 两段文字");

    s.setCurrentIndex(-1);
    const int noThumb = paintCommands(s);
    s.setCurrentIndex(0);
    check(paintCommands(s) > noThumb, "选中后多出滑块");

    s.setEnabled(false);
    check(paintCommands(s) > 0, "禁用态可绘制");
    s.setEnabled(true);

    SegmentedStyle st = s.style();
    st.track = Color::fromHex(0x101010);
    st.padding = 4;
    st.radius = 2;
    s.setStyle(st);
    check(s.hasExplicitStyle(), "显式样式标记");
    check(s.style().track == Color::fromHex(0x101010), "轨道色被覆盖");
    checkInt("内边距跟随样式", s.segmentRect(0).x, s.dp(4));
    s.notifyStyleChanged();
    check(s.style().track == Color::fromHex(0x101010), "主题变化不冲掉显式样式");
    s.clearStyle();
    check(!s.hasExplicitStyle(), "clearStyle");
    check(s.style().track == Application::instance().theme().surfaceAlt, "回到主题轨道色");

    // 空控件
    SegmentedControl empty;
    empty.setGeometry(Rect(0, 0, 100, 28));
    check(paintCommands(empty) >= 1, "空控件只画轨道");
}

} // namespace

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    TtfFontEngine engine(&win32::resolveFontFiles);
    setFontEngine(&engine);

    testItems();
    testGeometry();
    testMouse();
    testKeys();
    testStyleAndPaint();

    std::printf("\npass=%d fail=%d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}


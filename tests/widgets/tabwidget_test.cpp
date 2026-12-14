// NakedUI - TabWidget 单测：页生命周期、命中、切页、宽度压缩、键盘、样式
// 期望输出末行 fails=0。
#include "nakedui/graphics/font.h"
#include "nakedui/widgets/tabwidget.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

// 每字固定 10px、行高 16px：标签宽度的断言才有确定值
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
    std::printf("%s %-40s %s\n", ok ? "PASS" : "FAIL", tag.c_str(), detail.c_str());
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
class TestTabs : public TabWidget {
public:
    using TabWidget::keyPressEvent;
    using TabWidget::mouseMoveEvent;
    using TabWidget::mousePressEvent;
    using TabWidget::mouseReleaseEvent;
};

MouseEvent press(const Point& p) {
    return MouseEvent(MouseAction::MousePress, p, p, MouseButton::Left, LeftButton, 0, NoModifier);
}
MouseEvent release(const Point& p) {
    return MouseEvent(MouseAction::MouseRelease, p, p, MouseButton::Left, NoButton, 0, NoModifier);
}
MouseEvent moveTo(const Point& p) {
    return MouseEvent(MouseAction::MouseMove, p, p, MouseButton::None, NoButton, 0, NoModifier);
}
KeyEvent key(int k, int mods = NoModifier) { return KeyEvent(k, mods, std::string()); }

// 尺寸固定的探针页面（不碰字体，完全确定）
class Probe : public Widget {
public:
    Probe(Size hint, Size minSize) : hint_(hint), min_(minSize) {}
    Size sizeHint() const override { return hint_; }
    Size minimumSizeHint() const override { return min_; }

private:
    Size hint_;
    Size min_;
};

// ---- 1. 空表：所有查询安全 ----
void testEmpty() {
    std::printf("\n[1] 空标签页\n");
    TestTabs t;
    t.setGeometry(Rect(0, 0, 400, 300));

    expectInt("count", t.count(), 0);
    expectInt("currentIndex", t.currentIndex(), -1);
    check(t.currentPage() == nullptr, "currentPage", "== nullptr");
    expectInt("tabAt(0,0)", t.tabAt(Point(0, 0)), -1);
    check(t.tabRect(0).isEmpty(), "tabRect(0) 空", "isEmpty");
    check(t.closeRect(0).isEmpty(), "closeRect(0) 空", "isEmpty");
    expectInt("tabBarHeight", t.tabBarHeight(), 36);
    expectRect("pageRect", t.pageRect(), Rect(0, 36, 400, 264));

    // 空白标签条也允许点击：不吃事件
    MouseEvent p = press(Point(10, 10));
    check(!t.mousePressEvent(p), "空白区 mouse press", "return false");
    KeyEvent k = key(Key_Right);
    check(!t.keyPressEvent(k), "空表 key Right", "return false");
}

// ---- 2. 增删页：自动选中、插入位置、当前页跟随 ----
void testTabsLifecycle() {
    std::printf("\n[2] 增删页\n");
    TestTabs t;
    t.setGeometry(Rect(0, 0, 600, 400));

    auto* pa = new Probe(Size(200, 100), Size(50, 50));
    auto* pb = new Probe(Size(200, 100), Size(50, 50));

    expectInt("addTab(A) 返回", t.addTab("A", pa), 0);
    expectInt("第一页自动选中", t.currentIndex(), 0);
    check(pa->parent() == &t, "页面被接管", "parent == tabs");
    check(pa->isVisible(), "第 0 页可见", "visible");
    expectRect("页面几何", pa->geometry(), Rect(0, 36, 600, 364));

    expectInt("addTab(B) 返回", t.addTab("B", pb), 1);
    expectInt("已有当前页时不动", t.currentIndex(), 0);
    check(!pb->isVisible(), "第 1 页隐藏", "!visible");

    // 插到当前页左边：当前页跟着往右挪，选中的还是原来那一页
    expectInt("insertTab(0,C)", t.insertTab(0, "C", nullptr), 0);
    expectInt("count", t.count(), 3);
    expectInt("当前页跟随", t.currentIndex(), 1);
    check(t.tabText(0) == "C" && t.tabText(1) == "A" && t.tabText(2) == "B", "标签顺序", "C A B");
    check(t.currentPage() == pa, "currentPage 仍是 A", "== pa");

    // 越界 index 被夹到两端
    expectInt("insertTab(99) 夹到末尾", t.insertTab(99, "D", nullptr), 3);
    check(t.tabText(3) == "D", "末尾标签", "D");
    expectInt("insertTab(-5) 夹到开头", t.insertTab(-5, "E", nullptr), 0);
    check(t.tabText(0) == "E", "开头标签", "E");
    expectInt("当前页再挪一位", t.currentIndex(), 2);

    // 同一个页面塞进两个容器：拒绝
    TestTabs other;
    expectInt("跨容器抢页面", other.addTab("X", pa), -1);

    t.setCurrentIndex(99);  // 越界：当没听见
    expectInt("越界 setCurrentIndex 不生效", t.currentIndex(), 2);
}

// ---- 3. 移除：页面所有权交还、当前页顶替 ----
void testRemove() {
    std::printf("\n[3] 移除标签\n");
    TestTabs t;
    t.setGeometry(Rect(0, 0, 600, 400));

    auto* pa = new Probe(Size(200, 100), Size(50, 50));
    auto* pb = new Probe(Size(200, 100), Size(50, 50));
    t.addTab("A", pa);
    t.addTab("B", pb);
    t.setCurrentIndex(0);

    int changed = -2;
    t.currentChanged.connect([&changed](int i) { changed = i; });

    Widget* gone = t.removeTab(0);
    check(gone == pa, "removeTab 返回页面", "== pa");
    check(pa->parent() == nullptr, "页面被摘链", "parent == nullptr");
    check(!pa->isVisible(), "页面隐藏", "!visible");
    expectInt("count", t.count(), 1);
    expectInt("当前页顶替", t.currentIndex(), 0);
    expectInt("currentChanged 发了", changed, 0);
    check(t.currentPage() == pb, "新的当前页是 B", "== pb");
    check(pb->isVisible(), "B 可见", "visible");

    expectInt("removeTab(99) 越界", t.removeTab(99) == nullptr ? 0 : 1, 0);

    changed = -2;
    check(t.removeTab(0) == pb, "移除最后一页", "== pb");
    expectInt("空了 current=-1", t.currentIndex(), -1);
    expectInt("currentChanged(-1)", changed, -1);

    // clearTabs：一次清空，只发一次信号
    TestTabs t2;
    t2.setGeometry(Rect(0, 0, 400, 300));
    auto* p1 = new Probe(Size(10, 10), Size(10, 10));
    auto* p2 = new Probe(Size(10, 10), Size(10, 10));
    t2.addTab("1", p1);
    t2.addTab("2", p2);
    int calls = 0;
    t2.currentChanged.connect([&calls](int) { ++calls; });
    t2.clearTabs();
    expectInt("clearTabs count", t2.count(), 0);
    expectInt("clearTabs 只发一次", calls, 1);
    check(p1->parent() == nullptr && p2->parent() == nullptr, "页面全部摘链", "nullptr");
    delete p1;
    delete p2;
    delete pa;
    delete pb;
}

// ---- 4. 切页：可见性 + 页面几何 ----
void testSwitch() {
    std::printf("\n[4] 切页\n");
    TestTabs t;
    t.setGeometry(Rect(0, 0, 600, 400));

    auto* pa = new Probe(Size(100, 100), Size(50, 50));
    auto* pb = new Probe(Size(100, 100), Size(50, 50));
    t.addTab("A", pa);
    t.addTab("B", pb);

    int changed = -2;
    int changes = 0;
    t.currentChanged.connect([&](int i) {
        changed = i;
        ++changes;
    });

    t.setCurrentIndex(1);
    expectInt("current", t.currentIndex(), 1);
    check(!pa->isVisible() && pb->isVisible(), "可见性对调", "A 隐 B 显");
    expectInt("currentChanged 参数", changed, 1);
    expectInt("currentChanged 次数", changes, 1);

    t.setCurrentIndex(1);  // 同一页：不发信号
    expectInt("重复设置不发信号", changes, 1);

    // 窗口变高：页面跟着变
    t.resize(600, 500);
    expectRect("缩放后页面几何", pb->geometry(), Rect(0, 36, 600, 464));
}

// ---- 5. 命中：矩形边界、切页、关闭按钮 ----
void testHitAndClick() {
    std::printf("\n[5] 命中与点击\n");
    TestTabs t;
    t.setGeometry(Rect(0, 0, 600, 400));

    auto* pa = new Probe(Size(100, 100), Size(50, 50));
    auto* pb = new Probe(Size(100, 100), Size(50, 50));
    t.addTab("A", pa);  // 1 字 → 28 + 10 = 38
    t.addTab("B", pb);

    expectRect("tabRect(0)", t.tabRect(0), Rect(0, 0, 38, 36));
    expectRect("tabRect(1)", t.tabRect(1), Rect(38, 0, 38, 36));
    expectInt("tabAt 左边界", t.tabAt(Point(0, 0)), 0);
    expectInt("tabAt 右边界外一格", t.tabAt(Point(38, 0)), 1);
    expectInt("tabAt 上一格", t.tabAt(Point(37, 0)), 0);
    expectInt("tabAt 标签条下方", t.tabAt(Point(10, 36)), -1);
    expectInt("tabAt 空白处", t.tabAt(Point(200, 10)), -1);

    int clicked = -1;
    t.tabClicked.connect([&clicked](int i) { clicked = i; });

    MouseEvent p1 = press(Point(40, 10));
    check(t.mousePressEvent(p1), "点第 1 个标签", "return true");
    MouseEvent r1 = release(Point(40, 10));
    check(t.mouseReleaseEvent(r1), "松开", "return true");
    expectInt("切到 1", t.currentIndex(), 1);
    expectInt("tabClicked", clicked, 1);

    // 再点同一个：只发 tabClicked
    clicked = -1;
    MouseEvent p2 = press(Point(40, 10));
    t.mousePressEvent(p2);
    MouseEvent r2 = release(Point(40, 10));
    t.mouseReleaseEvent(r2);
    expectInt("仍为 1", t.currentIndex(), 1);
    expectInt("tabClicked 仍发", clicked, 1);

    // 按下在 A、松开在 B：不算点击
    clicked = -1;
    MouseEvent p3 = press(Point(5, 10));
    t.mousePressEvent(p3);
    MouseEvent r3 = release(Point(40, 10));
    t.mouseReleaseEvent(r3);
    expectInt("跨标签松开不切页", t.currentIndex(), 1);
    expectInt("跨标签松开不发 tabClicked", clicked, -1);

    // 禁用标签：吃掉点击，不切页
    t.setTabEnabled(0, false);
    MouseEvent p4 = press(Point(5, 10));
    check(t.mousePressEvent(p4), "禁用标签吃点击", "return true");
    MouseEvent r4 = release(Point(5, 10));
    t.mouseReleaseEvent(r4);
    expectInt("禁用标签不切页", t.currentIndex(), 1);
    t.setTabEnabled(0, true);

    // 关闭按钮：移开松开不算
    t.setTabsClosable(true);
    int closeReq = -1;
    t.tabCloseRequested.connect([&closeReq](int i) { closeReq = i; });
    const Rect cr = t.closeRect(1);
    check(!cr.isEmpty(), "关闭按钮矩形", "非空");
    MouseEvent c1 = press(Point(cr.x + 2, cr.y + 2));
    t.mousePressEvent(c1);
    MouseEvent c2 = release(Point(cr.x + 2, cr.y + 2));
    t.mouseReleaseEvent(c2);
    expectInt("关掉第 1 个", closeReq, 1);
    expectInt("关闭不改当前页", t.currentIndex(), 1);

    closeReq = -1;
    MouseEvent c3 = press(Point(cr.x + 2, cr.y + 2));
    t.mousePressEvent(c3);
    MouseEvent c4 = release(Point(5, 10));
    t.mouseReleaseEvent(c4);
    expectInt("按下关闭却松在别处", closeReq, -1);
    expectInt("也不切页", t.currentIndex(), 1);

    // 悬停：标签 / 关闭按钮
    t.setTabsClosable(false);
    MouseEvent m1 = moveTo(Point(40, 10));
    t.mouseMoveEvent(m1);
    MouseEvent m2 = moveTo(Point(500, 10));
    t.mouseMoveEvent(m2);
    check(true, "悬停不崩", "空白区 OK");
}

// ---- 6. 宽度：自然宽、等比压缩、放不下 ----
void testWidths() {
    std::printf("\n[6] 宽度压缩\n");
    TestTabs t;
    t.setGeometry(Rect(0, 0, 900, 300));

    auto* p = new Probe(Size(10, 10), Size(10, 10));
    t.addTab("第一页", p);   // 3 字 → 28 + 30 = 58
    t.addTab("第二页", nullptr);
    t.addTab("第三页", nullptr);

    expectRect("自然宽 0", t.tabRect(0), Rect(0, 0, 58, 36));
    expectInt("自然宽 1 起点", t.tabRect(1).x, 58);
    expectInt("自然宽 2 右边", t.tabRect(2).right(), 174);

    // 中间档：132 的下限 + 18 的余量，按 14 的权重等比分成 6/6/6
    t.resize(150, 300);
    expectInt("压缩 0 宽", t.tabRect(0).w, 50);
    expectInt("压缩 1 宽", t.tabRect(1).w, 50);
    expectInt("压缩 2 宽", t.tabRect(2).w, 50);
    expectInt("压缩后严格铺满", t.tabRect(2).right(), 150);

    // 极限档：连下限都放不下 → 第三个记 0（不画、不可点）
    t.resize(100, 300);
    expectInt("极限 0 宽", t.tabRect(0).w, 44);
    expectInt("极限 1 宽", t.tabRect(1).w, 44);
    check(t.tabRect(2).isEmpty(), "极限 2 宽为 0", "isEmpty");
    expectInt("tabAt 落在放不下的标签", t.tabAt(Point(95, 10)), -1);

    // 放回宽窗口：宽度恢复（缓存失效要靠 resize 里的 invalidateTabs）
    t.resize(900, 300);
    expectInt("恢复 0 宽", t.tabRect(0).w, 58);

    // 改文字 / 图标 / 关闭按钮都要重算宽度
    t.setTabText(0, "第一页改长");
    expectInt("改文字后变宽", t.tabRect(0).w, 78);
    t.setTabIcon(0, IconId::Settings);
    expectInt("加图标再宽 20", t.tabRect(0).w, 98);
    t.setTabsClosable(true);
    expectInt("加关闭区再宽 22", t.tabRect(0).w, 120);
    t.setTabsClosable(false);
    expectInt("关掉关闭区收回来", t.tabRect(0).w, 98);
}

// ---- 7. 键盘 ----
void testKeyboard() {
    std::printf("\n[7] 键盘\n");
    TestTabs t;
    t.setGeometry(Rect(0, 0, 600, 300));
    t.addTab("A", nullptr);
    t.addTab("B", nullptr);
    t.addTab("C", nullptr);
    t.addTab("D", nullptr);
    t.setTabEnabled(1, false);

    KeyEvent r = key(Key_Right);
    t.keyPressEvent(r);
    expectInt("Right 跳过禁用", t.currentIndex(), 2);

    KeyEvent l = key(Key_Left);
    t.keyPressEvent(l);
    expectInt("Left 跳过禁用", t.currentIndex(), 0);

    KeyEvent l2 = key(Key_Left);
    t.keyPressEvent(l2);
    expectInt("Left 到头不动", t.currentIndex(), 0);

    KeyEvent e = key(Key_End);
    t.keyPressEvent(e);
    expectInt("End", t.currentIndex(), 3);

    KeyEvent h = key(Key_Home);
    t.keyPressEvent(h);
    expectInt("Home", t.currentIndex(), 0);

    KeyEvent c1 = key(Key_Tab, ControlModifier);
    t.keyPressEvent(c1);
    expectInt("Ctrl+Tab 下一个", t.currentIndex(), 2);

    KeyEvent c2 = key(Key_Tab, ControlModifier | ShiftModifier);
    t.keyPressEvent(c2);
    expectInt("Ctrl+Shift+Tab 上一个", t.currentIndex(), 0);

    KeyEvent c3 = key(Key_Tab, ControlModifier | ShiftModifier);
    t.keyPressEvent(c3);
    expectInt("Ctrl+Shift+Tab 回绕到末尾", t.currentIndex(), 3);

    KeyEvent other = key(Key_Space);
    check(!t.keyPressEvent(other), "其它键不处理", "return false");
}

// ---- 8. 样式与尺寸 ----
void testStyleAndHint() {
    std::printf("\n[8] 样式与尺寸\n");
    TestTabs t;
    t.setGeometry(Rect(0, 0, 400, 300));

    auto* pg = new Probe(Size(320, 200), Size(100, 80));
    t.addTab("页面", pg);

    const Size hint = t.sizeHint();
    check(hint.w >= 320, "sizeHint 取页面宽", "w>=320");
    expectInt("sizeHint 高 = 36 + 页高", hint.h, 236);

    TabStyle s = t.style();
    s.barHeight = 50;
    s.minTabWidth = 60;
    t.setStyle(s);
    expectInt("自定义标签条高", t.tabBarHeight(), 50);
    expectRect("页面区下移", t.pageRect(), Rect(0, 50, 400, 250));
    check(t.hasExplicitStyle(), "显式样式标记", "true");

    t.clearStyle();
    expectInt("恢复主题高", t.tabBarHeight(), 36);
    check(!t.hasExplicitStyle(), "显式样式清掉", "false");

    // 换主题：样式缓存要失效（这里用 notifyStyleChanged 直接验）
    t.notifyStyleChanged();
    expectInt("notifyStyleChanged 后仍是主题值", t.tabBarHeight(), 36);

    // 释放：控件析构时页面跟着走
    Probe* child = new Probe(Size(10, 10), Size(10, 10));
    {
        TestTabs t2;
        t2.addTab("x", child);
    }
    check(true, "控件析构不崩", "页面随父销毁");
}

} // namespace

int main() {
    setFontEngine(&g_stubFont);
    std::printf("NakedUI TabWidget test\n");
    testEmpty();
    testTabsLifecycle();
    testRemove();
    testSwitch();
    testHitAndClick();
    testWidths();
    testKeyboard();
    testStyleAndHint();
    std::printf("\nfails=%d\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}
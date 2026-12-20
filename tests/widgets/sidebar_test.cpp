// 侧边栏验收：Sidebar
//
// 口径（与 docs/HANDOFF.md §4.13 对齐）：
//   * 窄条 = 互斥图标按钮；点当前那枚 = 收起，点别的 = 切页，收起态点任意 = 展开并切过去；
//   * 页面内容是直接子控件：只有"展开 + 当前页"可见，且正好铺满内容区（避开标题带与抓手）；
//   * 收起 = 本控件宽度动画到只剩窄条（frameMargin*2 + 窄条），页面全隐藏；
//   * 标题带的关闭键 = 收起 + pageCloseRequested(index)，页本身留着；
//   * saveState/restoreState 往返保住 index / collapsed / width 三项。
#include "platform/win32/win32_font_catalog.h"
#include "nakedui/core/application.h"
#include "nakedui/core/layout.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/font.h"
#include "nakedui/theme/theme.h"
#include "nakedui/widgets/label.h"
#include "nakedui/widgets/commandgroup.h"
#include "nakedui/widgets/commandbutton.h"
#include "nakedui/widgets/sidebar.h"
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

// 点窄条上的第 index 枚页面按钮：按钮已经交给内部的 CommandGroup，
// 所以按下/抬起要送到它身上（坐标是它自己的局部坐标）。
void clickButton(Sidebar& s, int index) {
    CommandGroup* strip = s.strip();
    if (!strip) return;
    // v1.5x 起组里承载的是真正的 CommandButton 控件，点击要走那个子控件
    CommandButton* btn = strip->button(index);
    Widget* target = btn ? static_cast<Widget*>(btn) : static_cast<Widget*>(strip);
    Rect b;
    if (btn) {
        const Rect g = btn->geometry();
        b = Rect(g.x, g.y, g.w, g.h);
    } else {
        b = strip->buttonRect(index);
    }
    if (b.isEmpty()) return;
    // 事件交给子控件时坐标要换成它自己的局部坐标
    const Point p = btn ? Point(b.w / 2, b.h / 2) : Point(b.x + b.w / 2, b.y + b.h / 2);
    MouseEvent down(MousePress, p, p, MouseButton::Left, LeftButton, 0, NoModifier);
    target->mousePressEvent(down);
    MouseEvent up(MouseRelease, p, p, MouseButton::Left, NoButton, 0, NoModifier);
    target->mouseReleaseEvent(up);
}

void clickClose(Sidebar& s, const Point& p) {
    MouseEvent down(MousePress, p, p, MouseButton::Left, LeftButton, 0, NoModifier);
    s.mousePressEvent(down);
    MouseEvent up(MouseRelease, p, p, MouseButton::Left, NoButton, 0, NoModifier);
    s.mouseReleaseEvent(up);
}

int paintCommands(Sidebar& s) {
    DisplayList list;
    DisplayListCanvas canvas(list, Rect(0, 0, s.width(), s.height()), 1.f);
    s.paint(canvas);
    return list.size();
}

// 窄条第 index 枚按钮的中心（真几何由窄条命令组排，这里取它的矩形再换到 Sidebar 坐标）
// 注：按钮几何走公有 pageButtonRect()（buttonRect 已收进 private）。
// 目前没有用例需要点按钮，先留注释不保留未使用的辅助函数（零告警是硬约定）。

// ---------------------------------------------------------------- 1. 默认

void testDefaults() {
    std::printf("\n[1] 默认状态\n");
    Sidebar s;
    checkInt("默认 0 页", s.pageCount(), 0);
    checkInt("默认没有当前页", s.currentIndex(), -1);
    check(!s.isCollapsed(), "默认展开");
    check(s.isPageHeaderVisible(), "默认显示标题带");
    check(s.isPageCloseVisible(), "默认显示关闭键");
    check(s.isBorderVisible(), "默认画外框");
    check(s.isResizable(), "默认可拖宽");
    check(s.pageAt(0) == nullptr, "越界页 nullptr");
    check(s.currentPage() == nullptr, "没有当前页");
    checkInt("默认内容宽 240dp", s.expandedWidth(), 240);
    check(s.stripThickness() >= s.dp(30), "窄条至少 30dp");
    // 收起态只剩窄条本身：抓手带那一格收起时不占位（否则外框会把那块"空区"圈出来，
// 看着就是"侧栏收不干净"）。展开时宽度照旧含抓手。
    checkInt("收起宽度 = 窄条", s.minimumSizeHint().w, s.stripThickness());
}

// ---------------------------------------------------------------- 2. 页面

void testPages() {
    std::printf("\n[2] 页面增删与可见性\n");
    Sidebar s;
    auto* a = new Label("A");
    auto* b = new Label("B");
    auto* c = new Label("C");
    s.addPage(IconId::Layers, "图层", a);
    s.addPage(IconId::Folder, "模型", b);
    checkInt("2 页", s.pageCount(), 2);
    checkInt("首加页成为当前页", s.currentIndex(), 0);
    check(s.pageTitle(0) == "图层", "第 0 页标题");
    check(s.pageIcon(1) == IconId::Folder, "第 1 页图标");
    check(a->isVisible(), "当前页可见");
    check(!b->isVisible(), "非当前页隐藏");
    check(a->parent() == &s, "页面挂成直接子控件");

    s.setCurrentIndex(1);
    check(!a->isVisible() && b->isVisible(), "切页后可见性跟着换");
    check(s.currentPage() == b, "currentPage 跟着走");

    s.insertPage(0, IconId::Eye, "眼睛", c);
    checkInt("插到最前，页数 3", s.pageCount(), 3);
    checkInt("插入点之前的当前页索引顺延（1 -> 2）", s.currentIndex(), 2);
    check(s.pageTitle(0) == "眼睛", "新页在第 0 位");

    Widget* taken = s.takePage(0);
    check(taken == c, "takePage 返回内容");
    check(taken->parent() == nullptr, "takePage 不删控件、父链断开");
    checkInt("拿走一页后 2 页", s.pageCount(), 2);

    s.removePage(0);
    checkInt("删一页后 1 页", s.pageCount(), 1);
    check(s.currentIndex() == 0, "删除后当前页夹到范围内");

    s.clearPages();
    checkInt("清空后 0 页", s.pageCount(), 0);
    checkInt("清空后当前页 -1", s.currentIndex(), -1);
}

// ---------------------------------------------------------------- 3. 摆位

void testLayout() {
    std::printf("\n[3] 内容区摆位\n");
    Sidebar s;
    auto* page = new Label("A");
    s.addPage(IconId::Layers, "图层", page);
    s.setGeometry(Rect(0, 0, 300, 400));

    const int strip = s.stripThickness();
    const int grip = s.dp(s.gripWidth());
    const int header = s.pageHeaderHeight();
    check(page->x() == s.dp(s.frameMarginLeft()) + strip, "内容从窄条右侧开始");
    check(page->y() == s.dp(s.frameMarginTop()) + header, "内容接在标题带下方");
    check(page->width() == 300 - strip - grip, "内容宽度扣掉窄条与抓手");
    check(page->height() == 400 - header, "内容高度扣掉标题带");

    // 标题带关掉：内容顶到最上面
    s.setPageHeaderVisible(false);
    check(page->y() == s.dp(s.frameMarginTop()), "关掉标题带后内容顶到外框顶");

    // 抓手关掉：内容吃满整宽
    s.setResizable(false);
    check(page->width() == 300 - strip, "关掉抓手后内容吃满");

    // 贴右边：内容和窄条换边
    s.setPageHeaderVisible(true);
    s.setResizable(true);
    s.setSide(Sidebar::Side::Right);
    check(page->x() == s.dp(s.frameMarginLeft()) + grip, "贴右时内容让开外侧抓手");
    check(page->width() == 300 - strip - grip, "贴右时宽度同样扣掉窄条与抓手");

    s.setPageHeaderHeight(40);
    checkInt("标题带高度可覆盖", s.pageHeaderHeight(), 40);
    check(page->y() == 40, "覆盖高度后内容跟着下移");

    // 抓手绘制位置 API：默认边框中间，切成不绘制后不再为抓手掌宽
    check(s.gripPlacement() == Sidebar::GripPlacement::BorderMiddle, "默认抓手在边框中间");
    s.setGripPlacement(Sidebar::GripPlacement::Inside);
    check(page->width() == 300 - strip - grip, "抓手在内部时内容仍让开整条抓手带");
    s.setGripPlacement(Sidebar::GripPlacement::Outside);
    check(page->width() == 300 - strip - grip, "抓手在外部时内容同样让开整条抓手带");
    s.setGripPlacement(Sidebar::GripPlacement::None);
    check(page->width() == 300 - strip, "不绘制抓手时内容吃满整宽");
    s.setGripPlacement(Sidebar::GripPlacement::BorderMiddle);
}

// ---------------------------------------------------------------- 4. 收起 / 展开

void testCollapse() {
    std::printf("\n[4] 收起与展开\n");
    Sidebar s;
    auto* page = new Label("A");
    s.addPage(IconId::Layers, "图层", page);
    s.setExpandedWidth(200);
    // 总宽 = 外框外边距 + 窄条 + 内容 + 抓手（minimumSizeHint 只有收起态那一段，不含抓手）
    s.setGeometry(Rect(0, 0, s.minimumSizeHint().w + s.dp(s.gripWidth()) + 200, 300));
    const int expandedW = s.width();

    bool collapsedSignal = false;
    s.collapsedChanged.connect([&](bool on) { collapsedSignal = (on == true); });
    s.setCollapsed(true);
    check(collapsedSignal, "收起发 collapsedChanged(true)");
    check(page->isVisible(), "收起动画期间页面仍随面板被裁窄");
    s.animate(20.0);
    check(s.sizeHint().w == s.width(), "收起动画期间 sizeHint 跟当前帧宽度一致");
    s.animate(1000.0);  // 离屏没有帧循环，手动把动画跑到底
    check(!page->isVisible(), "收起动画结束后页面隐藏");
    checkInt("收起后宽度只剩窄条", s.width(), s.minimumSizeHint().w);

    s.setCollapsed(false);
    s.animate(1000.0);
    checkInt("展开后回到原宽度", s.width(), expandedW);
    check(page->isVisible(), "展开后当前页回来");

    s.setExpandedWidth(300);
    checkInt("setExpandedWidth 生效", s.expandedWidth(), 300);
    s.setWidthLimits(50, 260);
    checkInt("超上限被夹住", s.expandedWidth(), 260);
}

// ---------------------------------------------------------------- 5. 交互

void testInteraction() {
    std::printf("\n[5] 窄条与关闭键交互\n");
    Sidebar s;
    s.addPage(IconId::Layers, "图层", new Label("A"));
    s.addPage(IconId::Folder, "模型", new Label("B"));
    s.addPage(IconId::Settings, "设置", new Label("C"));
    s.setGeometry(Rect(0, 0, 300, 400));

    clickButton(s, 1);
    checkInt("点第 2 枚 = 切到第 1 页", s.currentIndex(), 1);

    clickButton(s, 1);
    check(s.isCollapsed(), "再点当前那枚 = 收起");
    s.animate(1000.0);

    clickButton(s, 2);
    check(!s.isCollapsed(), "收起态点任意一枚 = 展开");
    checkInt("并切到那一页", s.currentIndex(), 2);
    s.animate(1000.0);

    int requested = -99;
    s.pageCloseRequested.connect([&](int i) { requested = i; });
    // 关闭键贴内侧：贴左时在标题带右端
    const int header = s.pageHeaderHeight();
    const int side = std::max(s.dp(16), header - s.dp(6));
    const Point closePt(s.width() - s.dp(4) - side / 2, header / 2);
    clickClose(s, closePt);
    checkInt("关闭键发出当前页索引", requested, 2);
    check(s.isCollapsed(), "关闭键同时收起");
    checkInt("页并没被删掉", s.pageCount(), 3);
}

// ---------------------------------------------------------------- 6. 状态

void testState() {
    std::printf("\n[6] saveState / restoreState\n");
    Sidebar s;
    s.addPage(IconId::Layers, "图层", new Label("A"));
    s.addPage(IconId::Folder, "模型", new Label("B"));
    s.setGeometry(Rect(0, 0, 300, 400));
    s.setCurrentIndex(1);
    s.setExpandedWidth(180);
    const std::string state = s.saveState();
    check(state.find("index=1") != std::string::npos, "状态里有 index");
    check(state.find("width=180") != std::string::npos, "状态里有 width");

    Sidebar t;
    t.addPage(IconId::Layers, "图层", new Label("A"));
    t.addPage(IconId::Folder, "模型", new Label("B"));
    t.setGeometry(Rect(0, 0, 300, 400));
    check(t.restoreState(state), "restoreState 成功");
    checkInt("恢复当前页", t.currentIndex(), 1);
    checkInt("恢复宽度", t.expandedWidth(), 180);
    check(!t.restoreState(""), "空状态串返回 false");
}

// ---------------------------------------------------------------- 7. 绘制

void testPaint() {
    std::printf("\n[7] 绘制冒烟\n");
    Sidebar s;
    s.addPage(IconId::Layers, "图层", new Label("A"));
    s.setGeometry(Rect(0, 0, 300, 400));
    check(paintCommands(s) > 0, "展开态有绘制指令");
    const int expanded = paintCommands(s);
    s.setCollapsed(true);
    s.animate(1000.0);
    const int collapsed = paintCommands(s);
    check(collapsed > 0, "收起态也有绘制指令");
    check(collapsed < expanded, "收起态比展开态少画（内容不画了）");
}

// ---------------------------------------------------------------- 8. 宿主布局联动

void testHostLinkage() {
    std::printf("\n[8] 宿主布局联动（拖宽自动让位）\n");
    // 宿主：一个 800 宽的 HBox，侧栏 stretch=0（按期望宽度占位），右侧邻居 stretch=1（吃剩余）
    Widget host;
    Sidebar s;
    s.addPage(IconId::Layers, "图层", new Label("A"));
    s.setGeometry(Rect(0, 0, 300, 400));
    Widget neighbour;
    auto box = std::make_unique<Layout>(Layout::Horizontal, Margins(0), 0);
    box->addWidget(&s, 0);
    box->addWidget(&neighbour, 1);
    host.setLayout(std::move(box));
    host.setGeometry(Rect(0, 0, 800, 400));
    host.relayout();

    const int w0 = s.width();
    const int n0 = neighbour.width();
    check(w0 == s.sizeHint().w, "侧栏按期望宽度落位");
    check(n0 == 800 - w0, "邻居吃掉剩余宽度");

    // 拖宽 120：侧栏只报"我更宽了"，重排由宿主布局完成（不需要任何手工搬邻居的代码）
    s.setExpandedWidth(s.expandedWidth() + 120);
    host.relayout();
    check(s.width() == w0 + 120, "拖宽后侧栏变宽");
    check(neighbour.width() == n0 - 120, "邻居同步让位");
    check(s.width() + neighbour.width() == 800, "两者宽度之和守恒");

    // 收起：侧栏期望宽度塌到只剩窄条，邻居把空间收回；布局里也要有逐帧过渡
    const int expandedW = s.width();
    s.setCollapsed(true);
    s.animate(20.0);
    host.relayout();
    const int midW = s.width();
    check(midW > 0 && midW < expandedW, "收起在布局里按中间宽度过渡");
    s.animate(1000.0);
    host.relayout();
    const int collapsedW = s.width();
    check(collapsedW < midW, "收起后侧栏变窄");
    check(neighbour.width() > n0 - 120, "收起后邻居收回空间");

    s.setCollapsed(false);
    s.animate(20.0);
    host.relayout();
    check(s.width() > collapsedW && s.width() < expandedW, "展开在布局里同样逐帧过渡");
    s.animate(1000.0);
    host.relayout();
    checkInt("展开动画结束回到原宽", s.width(), expandedW);
}

}  // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    TtfFontEngine engine(&win32::resolveFontFiles);
    setFontEngine(&engine);

    testDefaults();
    testPages();
    testLayout();
    testCollapse();
    testInteraction();
    testState();
    testPaint();
    testHostLinkage();

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    std::printf("fails=%d\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}


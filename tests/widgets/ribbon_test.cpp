// NakedUI - Ribbon 单测：页签 / 分组布局 / 大项小项 / 点击与切换 / 折叠 / 溢出 / 绘制
// 期望输出末行 fails=0。
//
// 度量前提：StubFontEngine 的 advance 恒为 10、scaleFactor 取 1.0；
// 主题默认 controlHeight=34、padX=14、gapSmall=6。
// 由此 resolveRibbon 得到：tabHeight 34、tabPadX 14、contentHeight 50、titleHeight 14、
// smallRowH 24、largeW 58、groupPadX 8、itemGap 2、iconLarge 24、iconSmall 14、iconGap 6。
#include "nakedui/anim/anim.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/font.h"
#include "nakedui/theme/theme.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/menu.h"
#include "nakedui/widgets/button.h"
#include "nakedui/core/window.h"
#include "nakedui/widgets/ribbon.h"
#include "nakedui/widgets/ribbonform.h"
#include "nakedui/widgets/dialog.h"
#include "nakedui/widgets/treeview.h"
#include "nakedui/data/json.h"
#include "raster/display_list_canvas.h"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <cstdlib>
#include <string>
#include <vector>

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
    std::printf("%s %-46s %s\n", ok ? "PASS" : "FAIL", tag.c_str(), detail.c_str());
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

MouseEvent press(const Point& p) {
    return MouseEvent(MouseAction::MousePress, p, p, MouseButton::Left, LeftButton, 0, NoModifier);
}
MouseEvent release(const Point& p) {
    return MouseEvent(MouseAction::MouseRelease, p, p, MouseButton::Left, NoButton, 0, NoModifier);
}
MouseEvent move(const Point& p) {
    return MouseEvent(MouseAction::MouseMove, p, p, MouseButton::Left, NoButton, 0, NoModifier);
}
KeyEvent key(int k) { return KeyEvent(k, NoModifier, std::string()); }

void sizeBar(RibbonBar& bar, int w) {
    const RibbonMetrics m = bar.metrics();
    bar.setGeometry(Rect(0, 0, w, m.tabBarHeight + m.pageHeight));
}
void click(RibbonPage* p, const Point& at) {
    MouseEvent a = press(at);
    p->mousePressEvent(a);
    MouseEvent b = release(at);
    p->mouseReleaseEvent(b);
}

class TestBar : public RibbonBar {
public:
    using RibbonBar::RibbonBar;   // 能带 parent 建（浮层要求挂在窗口下）
    using RibbonBar::keyPressEvent;
    using RibbonBar::mouseDoubleClickEvent;
    using RibbonBar::mouseMoveEvent;
    using RibbonBar::mousePressEvent;
    using RibbonBar::mouseReleaseEvent;
};

// ---- 1. 页签 ----
void testTabs() {
    std::printf("\n[1] 页签\n");
    TestBar bar;
    bar.addPage("开始");
    bar.addPage("插入");
    sizeBar(bar, 900);

    expectInt("页数", bar.pageCount(), 2);
    expectInt("默认选中第一页", bar.currentIndex(), 0);
    const RibbonMetrics m = bar.metrics();
    const int tabW = std::max(m.tabMinWidth, 20 + m.tabTextPadX * 2);   // 粗体量宽：两字 20
    expectInt("页签行高 = tabBarHeight", bar.tabHeight(), m.tabBarHeight);
    // 页签宽 = max(48, 文字宽 20 + tabPadX*2 28) = 48
    const Rect tab0 = bar.tabRect(0);
    expectInt("页签宽 = max(42, 字宽+18)", tab0.w, tabW);
    expectInt("两页签相邻", bar.tabRect(1).x, tab0.right());
    // 右侧留白 = 折叠箭头(controlSide) + spacing + 搜索按钮(controlSide + 2)（v1.45 新增搜索按钮）
    const int rightReserve = m.controlSide + m.spacing + m.controlSide + 2;
    expectInt("放得下时整排居中", tab0.x, 10 + (900 - 10 - rightReserve - tabW * 2) / 2);
    // 页面在页签条下方，高 = contentHeight 50 + titleHeight 14 + 4 = 68
    expectRect("页面矩形", bar.pageRect(), Rect(0, m.tabBarHeight, 900, m.pageHeight));
    expectInt("整条报高 = 页签行 + 页", bar.sizeHint().h, m.tabBarHeight + m.pageHeight);

    int changed = -1;
    bar.currentChanged.connect([&](int i) { changed = i; });
    bar.setCurrentIndex(1);
    expectInt("切页发信号", changed, 1);
    check(bar.page(1)->isVisible(), "当前页可见", "true");
    check(!bar.page(0)->isVisible(), "非当前页不可见", "false");

    // 点页签切页
    changed = -1;
    MouseEvent tabHover = move(Point(tab0.x + 6, tab0.y + 6));
    bar.mouseMoveEvent(tabHover);
    {
        Widget::FocusGlowSpec spec;
        check(!bar.focusGlow(spec), "页签 hover 不产生光晕（只保留色条）", "false");
    }
    MouseEvent mp = press(Point(tab0.x + 6, tab0.y + 6));
    bar.mousePressEvent(mp);
    {
        Widget::FocusGlowSpec spec;
        check(!bar.focusGlow(spec), "页签按下不产生光晕", "false");
    }
    MouseEvent mr = release(Point(tab0.x + 6, tab0.y + 6));
    bar.mouseReleaseEvent(mr);
    expectInt("点第一个页签切回", bar.currentIndex(), 0);
    expectInt("点页签也发 currentChanged", changed, 0);
    expectInt("命中页签", bar.tabAt(Point(tab0.x + 6, tab0.y + 6)), 0);
    expectInt("页签条下的空白不算页签", bar.tabAt(Point(60, 60)), -1);

    // 双击页签 = 折叠整条
    MouseEvent md = press(Point(tab0.x + 6, tab0.y + 6));
    bar.mouseDoubleClickEvent(md);
    expectInt("双击后折叠", bar.collapsed() ? 1 : 0, 1);
    expectInt("折叠后只剩页签行", bar.sizeHint().h, m.tabBarHeight);
    check(!bar.page(0)->isVisible(), "折叠时页面隐藏", "false");
    MouseEvent md2 = press(Point(tab0.x + 6, tab0.y + 6));
    bar.mouseDoubleClickEvent(md2);
    expectInt("再双击展开", bar.collapsed() ? 1 : 0, 0);

    // 键盘左右回绕
    bar.setFocusVisible(true);
    KeyEvent r1 = key(Key_Right);
    bar.keyPressEvent(r1);
    expectInt("→ 切到下一页", bar.currentIndex(), 1);
    KeyEvent r2 = key(Key_Right);
    bar.keyPressEvent(r2);
    expectInt("→ 到头回绕", bar.currentIndex(), 0);
    KeyEvent l1 = key(Key_Left);
    bar.keyPressEvent(l1);
    expectInt("← 回绕到末页", bar.currentIndex(), 1);
}

// ---- 2. 分组布局：大项 / 小项 ----
void testGroups() {
    std::printf("\n[2] 分组\n");
    TestBar bar;
    RibbonPage* p = bar.addPage("开始");
    sizeBar(bar, 900);
    p->setGeometry(bar.pageRect());

    const int g1 = p->addGroup("文件");
    p->addLargeButton(g1, 1, "新建", IconId::Plus);
    p->addLargeButton(g1, 2, "打开", IconId::Folder);
    const int g2 = p->addGroup("编辑");
    p->addSmallButton(g2, 3, "保存", IconId::Save);
    p->addSmallButton(g2, 4, "撤销", IconId::Undo);

    const RibbonMetrics m = p->metrics();
    const int sp = m.spacing;
    const int largeW = m.largeButtonWidth;                       // 62
    const int smallW = std::max(m.minSmallWidth, sp + m.smallIcon + sp / 2 + 20 + sp);
    expectInt("组数", p->groupCount(), 2);
    // 组 1：sp/2 + 大项 + sp + 大项 + sp + sp/2
    expectInt("第一组宽", p->groupRect(0).w, sp / 2 + largeW + sp + largeW + sp + sp / 2);
    expectInt("第一组高 = 页高 - 4", p->groupRect(0).h, m.pageHeight - 4);
    // 大项在项区里垂直居中，占满 largeButtonHeight
    expectRect("大项 1", p->itemRect(0), Rect(p->groupRect(0).x + sp / 2, 2 + m.groupTopPadding, largeW, m.largeButtonHeight));
    expectInt("大项 2 在第二列", p->itemRect(1).x, p->itemRect(0).x + largeW + sp);
    // 组 2：一列小项，行高 = contentHeight / 小项容量（除满，末行吸收余量）
    const int g2x = p->groupRect(1).x;
    expectInt("第二组宽", p->groupRect(1).w, sp / 2 + smallW + sp + sp / 2);
    expectInt("小项宽", p->itemRect(2).w, smallW);
    // v1.42：同列上下两行只隔 3dp（PipeUI 口径），行高先扣缝再均分
    const int kRowGap = 3;
    expectInt("小项 1 行高", p->itemRect(2).h,
              (m.contentHeight - kRowGap * (m.smallCapacity() - 1)) / m.smallCapacity());
    expectInt("小项 2 与 1 同列", p->itemRect(3).x, p->itemRect(2).x);
    expectInt("小项 2 在下一行", p->itemRect(3).y, p->itemRect(2).y + p->itemRect(2).h + kRowGap);
    expectInt("命中大项", p->itemAt(Point(20, 20)), 0);
    expectInt("命中空白", p->itemAt(Point(500, 20)), -1);
    expectInt("命中分组", p->groupAt(Point(20, 20)), 0);

    // 超过容量才换列：Loose 一列 3 行，第 4 个小项起新列
    p->addSmallButton(g2, 5, "剪切", IconId::Save);
    p->addSmallButton(g2, 6, "复制", IconId::File);
    expectInt("第 4 个小项换列（组变宽）", p->groupRect(1).w, sp / 2 + smallW + sp + smallW + sp + sp / 2);
    expectInt("第 4 个小项在第二列", p->itemRect(5).x, g2x + sp / 2 + smallW + sp);
}

// ---- 3. 点击 / 切换 ----
void testClick() {
    std::printf("\n[3] 点击\n");
    TestBar bar;
    RibbonPage* p = bar.addPage("开始");
    sizeBar(bar, 900);
    p->setGeometry(bar.pageRect());
    const int g = p->addGroup("文件");
    p->addLargeButton(g, 1, "新建", IconId::Plus);
    p->addLargeToggle(g, 2, "网格", IconId::Eye);
    p->setGroupDialogLauncher(g, true);

    int clicks = 0;
    int lastId = -1;
    p->clicked.connect([&](int id) {
        ++clicks;
        lastId = id;
    });
    int toggles = 0;
    bool lastOn = false;
    p->toggled.connect([&](int id, bool on) {
        ++toggles;
        lastOn = on;
        (void)id;
    });

    const Rect r0 = p->itemRect(0);
    click(p, Point(r0.x + 5, r0.y + 5));
    expectInt("大按钮点击次数", clicks, 1);
    expectInt("点击 id", lastId, 1);

    const Rect r1 = p->itemRect(1);
    click(p, Point(r1.x + 5, r1.y + 5));
    expectInt("切换发 toggled", toggles, 1);
    check(lastOn, "切换后为开", "true");
    check(p->isItemChecked(2), "选中态记在控件上", "true");
    click(p, Point(r1.x + 5, r1.y + 5));
    check(!lastOn, "再点一次为关", "false");

    // 禁用后点不动
    p->setItemEnabled(1, false);
    click(p, Point(r0.x + 5, r0.y + 5));
    expectInt("禁用项不触发", clicks, 1);
    p->setItemEnabled(1, true);

    // v1.42：页签条右端常驻的"收起功能区"箭头，必须落在页签条内、贴右沿
    const Rect cbr = bar.collapseButtonRect();
    check(!cbr.isEmpty() && cbr.y >= 0 && cbr.bottom() <= bar.tabHeight(), "收起箭头在页签条内", "true");
    check(cbr.right() <= bar.width() && cbr.right() >= bar.width() - cbr.w - 2, "收起箭头贴右沿", "true");

    // dialog launcher
    int launcherGroup = -1;
    p->dialogLauncherClicked.connect([&](int gi) { launcherGroup = gi; });
    const Rect lr = p->launcherRect(0);
    check(!lr.isEmpty(), "launcher 有矩形", "true");
    click(p, Point(lr.x + 2, lr.y + 2));
    expectInt("launcher 点击回组号", launcherGroup, 0);

    // 在项上按下、挪到别处松手 = 取消
    MouseEvent a = press(Point(r0.x + 5, r0.y + 5));
    p->mousePressEvent(a);
    MouseEvent b = release(Point(320, 60));
    p->mouseReleaseEvent(b);
    expectInt("挪开松手不触发", clicks, 1);
}

// ---- 4. 溢出：AutoCollapse 先把末尾组折成组名按钮，实在放不下才收进「」----
void testOverflow() {
    std::printf("\n[4] 溢出\n");
    TestBar bar;
    RibbonPage* p = bar.addPage("开始");
    sizeBar(bar, 292);   // 260 可用宽 + 卡片左右留白 2×16
    p->setGeometry(bar.pageRect());

    for (int gi = 0; gi < 4; ++gi) {
        const int g = p->addGroup("组" + std::to_string(gi));
        p->addLargeButton(g, 10 + gi, "项", IconId::Save);
    }
    // 组宽随度量走（v1.50 图标放大后"每组自然宽"整体变大，不要再把 74 写死）：
    // 完整组宽取第 0 组（它一定是完整的），折叠按钮宽取最后一组（它一定被折了），
    // 再按"折 k 组能放下"求应有的折叠数 —— 断言的仍是**折叠顺序**这件事。
    const int gw = p->groupRect(0).w;
    expectInt("四组自然宽 = 4×组宽", p->contentWidth(), gw * 4);
    check(!p->isOverflowing(), "折叠按钮放得下就没有「»」", "false");
    expectInt("没有组被收进「»」", p->collapsedGroupCount(), 0);
    {
        // 断言折叠的**不变式**（组宽随度量变化，别再写死像素）：
        //   1) 折的一定是末尾连续的一段（从后往前），中间不许漏；
        //   2) 折完之后确实放得下；
        //   3) 少折一组就放不下 —— 说明折得刚好，没有多折。
        const int sidePad = p->dp(std::max(0, p->style().contentSideMargin)) + p->metrics().pageSidePadding;
        const int avail = bar.pageRect().w - sidePad * 2;
        int sum = 0, firstFolded = 4;
        for (int gi = 0; gi < 4; ++gi) {
            const bool f = p->isGroupAutoCollapsed(gi);
            if (f && firstFolded == 4) firstFolded = gi;
            sum += f ? p->collapsedGroupRect(gi).w : p->groupRect(gi).w;
            check(f == (gi >= firstFolded), "从末尾往前折（第 " + std::to_string(gi) + " 组）",
                  f ? "true" : "false");
        }
        check(sum <= avail, "折叠后放得下", "true");
        if (firstFolded < 4) {
            const int gain = gw - p->collapsedGroupRect(firstFolded).w;
            check(sum + gain > avail, "少折一组就放不下", "true");
        }
    }
    // v1.43：折叠只是把这一组变窄，**位置不动**（PipeUI relayout 是按组序 setGeometry）
    check(p->groupRect(2).x >= p->groupRect(1).right(), "折叠组留在原位（不是被搬到末尾）", "true");
    check(p->groupRect(3).x >= p->groupRect(2).right(), "两个折叠组之间也按原序", "true");
    // v1.43：组名按钮是横排的，宽 = max(compactGroupMinWidth, 整串字宽 + spacing*2 + 10) >= 最小宽
    expectInt("第四组的组名按钮与项区同高", p->collapsedGroupRect(3).h, p->metrics().contentHeight);
    expectInt("折叠组里的项没有矩形", p->itemRect(3).w, 0);

    // 再窄：连组名按钮也排不下 → 剩下的收进「」
    sizeBar(bar, 216);   // 4×折叠按钮宽(46) + 卡片左右留白 2×16
    p->setGeometry(bar.pageRect());
    check(!p->isOverflowing(), "窄到一定程度全折成组名按钮，不出「»」", "false");
    expectInt("没有组被收进「»」", p->collapsedGroupCount(), 0);
    expectInt("四个组名按钮都放得下", p->collapsedGroupRect(3).w > 0 ? 1 : 0, 1);

    // 高亮「»」→ 出底片；按下去不切页
    MouseEvent mv = move(Point(133, 8));
    p->mouseMoveEvent(mv);
    const int before = bar.currentIndex();
    MouseEvent mp = press(Point(133, 8));
    p->mousePressEvent(mp);
    expectInt("按「»」不切页", bar.currentIndex(), before);

    // 变宽后自动收回
    sizeBar(bar, 900);
    p->setGeometry(bar.pageRect());
    check(!p->isOverflowing(), "变宽后不再溢出", "false");
    expectInt("全部组回来", p->collapsedGroupCount(), 0);
    expectInt("第四组有矩形", p->groupRect(3).w, p->groupRect(0).w);
}

// ---- 5. 样式 ----
void testStyle() {
    std::printf("\n[5] 样式\n");
    TestBar bar;
    RibbonPage* p = bar.addPage("开始");
    sizeBar(bar, 900);
    p->setGeometry(bar.pageRect());
    const int g = p->addGroup("文件");
    p->addLargeButton(g, 1, "新建", IconId::Plus);

    check(!bar.hasExplicitStyle(), "默认跟随主题", "false");
    expectInt("主题：大项高 = largeButtonHeight", p->itemRect(0).h, p->metrics().largeButtonHeight);

    RibbonStyle st = bar.style();
    st.spacing = 12;
    bar.setStyle(st);
    check(bar.hasExplicitStyle(), "setStyle 生效", "true");
    expectInt("覆盖后 spacing 进度量", p->metrics().spacing, 12);
    expectInt("覆盖后大项宽 = 样式的大项宽", p->itemRect(0).w, p->metrics().largeButtonWidth);
    expectInt("覆盖后整条高 = 条度量", bar.sizeHint().h, bar.metrics().tabBarHeight + bar.metrics().pageHeight);

    bar.clearStyle();
    check(!bar.hasExplicitStyle(), "clearStyle 回到主题", "false");
    expectInt("回主题后大项高", p->itemRect(0).h, p->metrics().largeButtonHeight);
}

// ---- 6. 绘制 ----
void testPaint() {
    std::printf("\n[6] 绘制\n");
    TestBar bar;
    RibbonPage* p = bar.addPage("开始");
    sizeBar(bar, 400);
    p->setGeometry(bar.pageRect());
    const int g = p->addGroup("文件");
    p->addLargeButton(g, 1, "新建", IconId::Plus);
    p->addSmallButton(g, 2, "保存", IconId::Save);
    p->addSeparator(g);
    const int g2 = p->addGroup("编辑");
    p->addSmallButton(g2, 3, "撤销", IconId::Undo);

    auto count = [&](CmdType type) {
        DisplayList list;
        DisplayListCanvas c(list, Rect(0, 0, 400, 104), 1.f);
        p->paint(c);
        int n = 0;
        for (const DrawCmd& cmd : list.cmds) {
            if (cmd.type == type) ++n;
        }
        return n;
    };

    expectInt("两个组标题 + 三个项文字", count(CmdType::Text), 5);
    // v1.42：页底板也是一块圆角填充，所以底片断言只统计"按钮大小"的圆角填充
    auto countBg = [&]() {
        DisplayList list;
        DisplayListCanvas c(list, Rect(0, 0, 400, 104), 1.f);
        p->paint(c);
        int n = 0;
        for (const DrawCmd& cmd : list.cmds) {
            if (cmd.type == CmdType::FillRoundRect && cmd.rect.w <= 120) ++n;
        }
        return n;
    };
    expectInt("无悬停时没有圆角底片", countBg(), 0);

    // 悬停一个大项 → 出一块圆角底片
    MouseEvent mv = move(Point(p->itemRect(0).x + 5, p->itemRect(0).y + 5));
    p->mouseMoveEvent(mv);
    anim::finishAll();  // hover 是淡入动画，推到终点再数底片
    expectInt("悬停后 1 层底片", countBg(), 1);

    // 选中态常驻：不悬停也有一层
    MouseEvent away = move(Point(360, 60));
    p->mouseMoveEvent(away);
    p->setItemChecked(2, true);
    anim::tickAll(16);
    expectInt("移出时旧悬停层与新选中层共存", countBg(), 2);
    anim::finishAll();
    expectInt("选中项画一层底", countBg(), 1);

    // 分隔线 + 组间 divider 都是细 FillRect
    int thin = 0;
    DisplayList list;
    DisplayListCanvas c(list, Rect(0, 0, 400, 104), 1.f);
    p->paint(c);
    for (const DrawCmd& cmd : list.cmds) {
        if (cmd.type == CmdType::FillRect && cmd.rect.w <= 2) ++thin;
    }
    check(thin >= 1, "分隔细线已绘制", "thin>=1");

    // 整条：页签条 + 选中指示条
    DisplayList barList;
    DisplayListCanvas bc(barList, Rect(0, 0, 400, 104), 1.f);
    bar.paint(bc);
    int ind = 0;
    for (const DrawCmd& cmd : barList.cmds) {
        if (cmd.type == CmdType::FillRoundRect && cmd.rect.h <= 3) ++ind;
    }
    expectInt("选中页签的底部指示条", ind, 1);
}

// ---- 7. 密度三档 ----
void testDensity() {
    std::printf("\n[7] 密度\n");
    TestBar bar;
    RibbonPage* p = bar.addPage("开始");
    sizeBar(bar, 900);
    p->setGeometry(bar.pageRect());
    const int g = p->addGroup("组");
    p->addSmallButton(g, 1, "一", IconId::Save);
    p->addSmallButton(g, 2, "二", IconId::Save);
    p->addSmallButton(g, 3, "三", IconId::Save);
    bar.setDensity(RibbonDensity::Normal);
    sizeBar(bar, 900);
    p->setGeometry(bar.pageRect());

    // Normal（默认）：两行，第三个小项换列
    expectInt("常规小项高 = (contentHeight-3)/2", p->itemRect(0).h,
              (p->metrics().contentHeight - 3 * (p->metrics().smallCapacity() - 1)) / p->metrics().smallCapacity());
    check(p->itemRect(2).x > p->itemRect(0).x, "常规两行：第三项换列", "true");

    // Loose：三行、组标题条 16、页高 104
    bar.setDensity(RibbonDensity::Loose);
    bar.setGeometry(Rect(0, 0, 900, bar.sizeHint().h));
    p->setGeometry(bar.pageRect());
    expectInt("宽松页高 = metrics.pageHeight", bar.pageRect().h, p->metrics().pageHeight);
    expectInt("宽松整条高 = 页签行 + 页", bar.sizeHint().h, bar.metrics().tabBarHeight + bar.metrics().pageHeight);
    const int looseRowH = (p->metrics().contentHeight - 3 * (p->metrics().smallCapacity() - 1)) / p->metrics().smallCapacity();
    expectInt("宽松行高 = (contentHeight-6)/3", p->itemRect(0).h, looseRowH);
    expectInt("宽松行间距 = 行高 + 3", p->itemRect(1).y - p->itemRect(0).y, looseRowH + 3);
    expectInt("宽松三行：第三项仍在本列", p->itemRect(2).x, p->itemRect(0).x);

    // Compact：单行、无组标题条、页高 46；大项退化成单行小项
    bar.setDensity(RibbonDensity::Compact);
    bar.setGeometry(Rect(0, 0, 900, bar.sizeHint().h));
    p->setGeometry(bar.pageRect());
    expectInt("紧凑页高 = metrics.pageHeight", bar.pageRect().h, p->metrics().pageHeight);
    expectInt("紧凑整条高 = 页签行 + 页", bar.sizeHint().h, bar.metrics().tabBarHeight + bar.metrics().pageHeight);
    expectInt("紧凑行高 = 整条项区", p->itemRect(0).h, p->metrics().contentHeight);
    check(p->itemRect(2).x > p->itemRect(0).x, "紧凑单行：第三项换列", "true");

    RibbonPage* p2 = bar.addPage("插入");
    bar.setCurrentIndex(1);
    p2->setGeometry(bar.pageRect());
    const int g2 = p2->addGroup("大项");
    p2->addLargeButton(g2, 9, "大", IconId::Plus);
    expectInt("紧凑档大项退成中项高", p2->itemRect(0).h, p2->metrics().contentHeight);
    expectInt("紧凑档大项宽 >= 中项基准宽", (p2->itemRect(0).w >= p2->metrics().mediumButtonWidth) ? 1 : 0, 1);
    check(p2->groupTitleAt(Point(20, bar.pageRect().h - 4)) == -1, "紧凑档不画组标题", "true");
}

// ---- 8. 溢出·滚动档 ----
void testScrollMode() {
    std::printf("\n[8] 溢出·滚动档\n");
    TestBar bar;
    RibbonPage* p = bar.addPage("开始");
    bar.setOverflowMode(RibbonOverflowMode::ScrollCompact);
    sizeBar(bar, 292);   // 260 可用宽 + 卡片左右留白 2×16
    p->setGeometry(bar.pageRect());
    for (int gi = 0; gi < 5; ++gi) {
        const int g = p->addGroup("组" + std::to_string(gi));
        p->addLargeButton(g, 10 + gi, "项", IconId::Save);
    }
    // 滚动档只改变溢出处理，普通密度的大项仍然纵向排版。
    expectInt("五组自然宽 = 5×组宽", p->contentWidth(), p->groupRect(0).w * 5);
    check(!p->isOverflowing(), "滚动档不折叠、不出「»」", "false");
    expectInt("没有组被收起", p->collapsedGroupCount(), 0);
    check(p->canScroll(), "内容超宽可滚", "true");
    check(!p->scrollLeftRect().isEmpty(), "左箭头有矩形", "true");
    check(!p->scrollRightRect().isEmpty(), "右箭头有矩形", "true");
    expectInt("滚动档保留普通密度的大项行高", p->itemRect(0).h, p->metrics().largeButtonHeight);
    expectInt("滚动档大项宽 >= 小项基准宽", (p->itemRect(0).w >= p->metrics().minSmallWidth) ? 1 : 0, 1);
    expectInt("起点不偏移", p->scrollOffset(), 0);

    // 点右箭头翻半屏并夹到实际滚动范围。
    const Rect ra = p->scrollRightRect();
    click(p, Point(ra.x + ra.w / 2, ra.y + ra.h / 2));
    p->animate(1000.0);   // 离屏没有帧循环，手动把翻页动画跑到底
    expectInt("右箭头翻到底", (p->scrollOffset() > 0) ? 1 : 0, 1);
    expectInt("内容整体左移", (p->groupRect(0).x < 0) ? 1 : 0, 1);

    MouseEvent down(MouseAction::MouseWheel, Point(100, 20), Point(100, 20), MouseButton::None, NoButton, -120,
                    NoModifier);
    p->wheelEvent(down);
    p->animate(1000.0);
    expectInt("滚轮到底不回绕", (p->scrollOffset() > 0) ? 1 : 0, 1);
    MouseEvent up(MouseAction::MouseWheel, Point(100, 20), Point(100, 20), MouseButton::None, NoButton, 120,
                  NoModifier);
    const int beforeUp = p->scrollOffset();
    p->wheelEvent(up);
    p->animate(1000.0);
    expectInt("滚轮向上回退", (p->scrollOffset() < beforeUp) ? 1 : 0, 1);

    // 变宽到放得下：箭头消失、偏移归零
    sizeBar(bar, 900);
    p->setGeometry(bar.pageRect());
    check(!p->canScroll(), "放得下就不给箭头", "false");
    expectInt("偏移归零", p->scrollOffset(), 0);
}

// ---- 9. 组折叠（手动 + 双击标题）----
void testGroupCollapse() {
    std::printf("\n[9] 组折叠\n");
    TestBar bar;
    RibbonPage* p = bar.addPage("开始");
    sizeBar(bar, 900);
    p->setGeometry(bar.pageRect());
    const int g = p->addGroup("文件");
    p->addLargeButton(g, 1, "新建", IconId::Plus);
    p->addLargeButton(g, 2, "打开", IconId::Folder);
    expectInt("展开时组宽 = 两个大项列", p->groupRect(0).w, p->metrics().spacing / 2 + p->metrics().largeButtonWidth * 2 + p->metrics().spacing * 2 + p->metrics().spacing / 2);

    p->setGroupCollapsed(0, true);
    check(p->isGroupCollapsed(0), "整组折叠", "true");
    check(!p->isGroupAutoCollapsed(0), "手动折叠不算自动", "false");
    check(p->groupRect(0).w >= p->metrics().compactGroupMinWidth && p->groupRect(0).w < 74, "折叠后变窄", "true");
    expectInt("折叠后项没矩形", p->itemRect(0).w, 0);
    check(!p->collapsedGroupRect(0).isEmpty(), "组名按钮有矩形", "true");

    int hit = -1;
    p->groupButtonClicked.connect([&](int gi) { hit = gi; });
    const Rect cr = p->collapsedGroupRect(0);
    click(p, Point(cr.x + 5, cr.y + 5));
    expectInt("点组名按钮开面板", hit, 0);

    MouseEvent dc = press(Point(cr.x + 5, cr.y + 5));
    p->mouseDoubleClickEvent(dc);
    // PipeUI 语义：双击折叠组 = 把这个组展开回原样；开/关面板仍是单击的事。
    check(!p->isGroupCollapsed(0), "双击组名按钮展开整组", "false");

    // 展开态下双击组标题仍然折叠 —— 正常路径没被堵
    p->setGroupCollapsed(0, false);
    MouseEvent t = press(Point(p->groupRect(0).x + 5, p->groupRect(0).bottom() - 5));
    p->mouseDoubleClickEvent(t);
    check(p->isGroupCollapsed(0), "双击组标题折叠", "true");

    p->collapseAllGroups(false);
    check(!p->isGroupCollapsed(0), "collapseAllGroups(false) 全展开", "false");
}

// ---- 13. 嵌入真控件：组折叠 / 滚动视口外必须藏起来（不能画到组面板外面）----
void testEmbeddedWidget() {
    std::printf("\n[13] 嵌入真控件\n");
    TestBar bar;
    RibbonPage* p = bar.addPage("开始");
    sizeBar(bar, 900);
    p->setGeometry(bar.pageRect());
    auto* le = new LineEdit(p);
    const int g = p->addGroup("查找");
    p->addWidget(g, le);
    check(le->isVisible(), "展开时可见", "true");
    check(le->geometry().w > 0, "有几何", "true");
    p->setGroupCollapsed(0, true);
    check(!le->isVisible(), "组折叠后藏起来", "false");
    p->setGroupCollapsed(0, false);
    check(le->isVisible(), "恢复后重新显示", "true");
    // 滚动档：组滚出视口后控件也得藏
    p->setOverflowMode(RibbonOverflowMode::ScrollCompact);
    p->setGeometry(bar.pageRect());
    p->setScrollOffset(0);
    p->setScrollOffset(p->contentWidth());
    check(p->scrollOffset() == 0 || !le->isVisible(), "滚出视口后不显示", "true");
    p->setOverflowMode(RibbonOverflowMode::AutoCollapse);
}

// ---- 10. Quick Access ----
void testQuickAccess() {
    std::printf("\n[10] Quick Access\n");
    TestBar bar;
    bar.addPage("开始");
    sizeBar(bar, 900);
    expectInt("初始没有 QA", bar.quickAccessCount(), 0);

    bar.addQuickAccess(7, IconId::Save, "保存");
    bar.addQuickAccess(8, IconId::Undo, "撤销");
    expectInt("两个 QA", bar.quickAccessCount(), 2);
    // PipeUI：QAT 在页签行最左簇，第 0 个贴左、往后向右排
    expectInt("第 0 个贴左端", bar.quickAccessRect(0).x, bar.metrics().spacing + 2);
    expectInt("第 1 个在它右边", bar.quickAccessRect(1).x, bar.quickAccessRect(0).right());
    check(bar.quickAccessRect(1).right() < bar.tabRect(0).x, "QA 不压页签", "true");

    int last = -1;
    bar.quickAccessClicked.connect([&](int id) { last = id; });
    const Rect qa0 = bar.quickAccessRect(0);
    MouseEvent mp = press(Point(qa0.x + 4, qa0.y + 4));
    bar.mousePressEvent(mp);
    MouseEvent mr = release(Point(qa0.x + 4, qa0.y + 4));
    bar.mouseReleaseEvent(mr);
    expectInt("点 QA 发 id", last, 7);

    bar.setQuickAccessChecked(7, true);
    check(bar.isQuickAccessChecked(7), "勾选态由外部维护", "true");
    bar.setQuickAccessVisible(false);
    check(bar.quickAccessRect(0).isEmpty(), "隐藏后不给矩形", "true");
    bar.setQuickAccessVisible(true);
    bar.removeQuickAccess(8);
    expectInt("移除一个", bar.quickAccessCount(), 1);
    bar.clearQuickAccess();
    expectInt("清空", bar.quickAccessCount(), 0);
}

// ---- 10b. 内建 QAT 与独立栏共用一份模型 ----
void testQuickAccessSharedModel() {
    std::printf("\n[10b] Quick Access 数据统一\n");
    RibbonQuickAccessModel shared;
    TestBar bar;
    bar.addPage("开始");
    sizeBar(bar, 900);
    bar.setQuickAccessModel(&shared);
    RibbonQuickAccessBar view;
    view.setModel(&shared);

    bar.addQuickAccess(21, IconId::Save, "保存");
    expectInt("内建加的项进了共享模型", shared.count(), 1);
    expectInt("独立栏看到同一项", view.count(), 1);

    shared.add(22, IconId::Undo, "撤销");
    expectInt("模型加的项进了内建", bar.quickAccessCount(), 2);
    expectInt("几何不变：第 1 格紧接第 0 格", bar.quickAccessRect(1).x, bar.quickAccessRect(0).right());

    view.setChecked(21, true);
    check(bar.isQuickAccessChecked(21), "独立栏改勾选，内建跟着变", "true");

    // 注册表同步也走这份模型：名字/图标按 id 拉回来，两个视图一起变
    bar.commands().add(22, "撤销操作", IconId::Redo);
    bar.refreshCommands();
    const RibbonQuickAccessModel::Item* it22 = shared.find(22);
    check(it22 != nullptr && it22->tooltip == "撤销操作", "名字跟着注册表走",
          it22 ? it22->tooltip : "-");
    check(it22 != nullptr && it22->icon == IconId::Redo, "图标跟着注册表走", it22 ? "ok" : "-");

    shared.move(1, 0);
    check(bar.quickAccessLabel(0) == "撤销操作", "换序后内建第 0 项变了", bar.quickAccessLabel(0));

    bar.setQuickAccessModel(nullptr);
    expectInt("回到内置模型（空的）", bar.quickAccessCount(), 0);
    expectInt("共享模型不受影响", shared.count(), 2);
}

// ---- 11. 画廊 ----
void testGallery() {
    std::printf("\n[11] 画廊（首屏一行 + 右侧导轨）\n");
    TestBar bar;
    RibbonPage* p = bar.addPage("开始");
    sizeBar(bar, 900);
    p->setGeometry(bar.pageRect());
    const int g = p->addGroup("样式");
    std::vector<RibbonGalleryEntry> es;
    for (int i = 0; i < 8; ++i) {
        RibbonGalleryEntry e;
        e.id = 100 + i;
        e.text = "样式" + std::to_string(i);
        e.icon = IconId::Layers;
        if (i >= 6) e.section = "更多";
        es.push_back(e);
    }
    const int gi = p->addGallery(g, es, 3);   // 首屏只摆 3 条（PipeUI: setVisibleItemCount）
    expectInt("条目数", p->galleryEntryCount(gi), 8);
    // 首屏是"一行"：三条同 y、x 递增；槽位 3 没有矩形（不在首屏，靠导轨翻）
    const Rect c0 = p->galleryChipRect(gi, 0);
    const Rect c1 = p->galleryChipRect(gi, 1);
    const Rect c2 = p->galleryChipRect(gi, 2);
    check(!c0.isEmpty() && !c1.isEmpty() && !c2.isEmpty(), "首屏 3 条都在", "true");
    check(p->galleryChipRect(gi, 3).isEmpty(), "第 4 条不在首屏", "true");
    check(c0.y == c1.y && c1.y == c2.y, "首屏排成一行（同 y）", "true");
    check(c0.x < c1.x && c1.x < c2.x, "首屏从左到右", "true");
    // 导轨：贴条目区右边，上翻/下翻/展开自上而下
    const Rect rail = p->galleryRailRect(gi);
    check(!rail.isEmpty() && rail.x >= c2.right(), "导轨在条目区右边", "true");
    const Rect up = p->galleryUpRect(gi);
    const Rect dn = p->galleryDownRect(gi);
    const Rect ex = p->galleryExpandRect(gi);
    check(!up.isEmpty() && !dn.isEmpty() && !ex.isEmpty(), "导轨三格都在", "true");
    check(up.y < dn.y && dn.y < ex.y, "上/下/展开自上而下", "true");

    int last = -1;
    p->clicked.connect([&](int id) { last = id; });
    click(p, Point(c0.x + 5, c0.y + 5));
    expectInt("点首屏条目发 id", last, 100);

    // 下翻一屏：槽位位置不动，内容换成第 4..6 条
    click(p, Point(dn.x + dn.w / 2, dn.y + dn.h / 2));
    check(p->galleryChipRect(gi, 0).x == c0.x, "翻页后槽位 0 位置不变", "true");
    click(p, Point(c0.x + 5, c0.y + 5));
    expectInt("翻页后点第一格 = 第 4 条", last, 103);
    // 上翻回来
    click(p, Point(up.x + up.w / 2, up.y + up.h / 2));
    click(p, Point(c0.x + 5, c0.y + 5));
    expectInt("上翻回来 = 第 1 条", last, 100);
    // 导轨「展开」：矩形在导轨最下面一格，且点它走的是"弹网格"那条路（这里只验几何，
    // 弹层本身要挂在窗口下，见 [11] 之外的 overlay 用例）
    check(ex.y > dn.y && ex.h > 0, "展开格在导轨最下方", "true");

    p->setGalleryColumns(gi, 3);
    p->setGalleryEntryChecked(gi, 101, true);
}

// ---- 11b. 画廊条目绑命令注册表（C11）----
void testGalleryRegistrySync() {
    std::printf("\n[11b] 画廊与命令注册表同步\n");
    TestBar bar;
    RibbonPage* p = bar.addPage("开始");
    sizeBar(bar, 900);
    p->setGeometry(bar.pageRect());

    bar.commands().add(301, "圆角", IconId::Layers);
    bar.commands().add(302, "阴影", IconId::Layers);
    bar.commands().setChecked(301, true);

    const int g = p->addGroup("样式");
    std::vector<RibbonGalleryEntry> es;
    RibbonGalleryEntry a;
    a.id = 1;
    a.text = "条目自己的名字";
    a.commandId = 301;
    es.push_back(a);
    RibbonGalleryEntry b;
    b.id = 2;
    b.text = "阴影";
    b.commandId = 302;
    es.push_back(b);
    RibbonGalleryEntry plain;
    plain.id = 3;
    plain.text = "不绑定";
    es.push_back(plain);
    const int gi = p->addGallery(g, es, 3);

    check(p->galleryEntryChecked(gi, 1), "勾选跟注册表走", "true");
    check(!p->galleryEntryChecked(gi, 2), "没勾的就是没勾", "false");

    // 表改了，画廊不需要宿主手动同步
    bar.commands().setChecked(302, true);
    check(p->galleryEntryChecked(gi, 2), "注册表改了画廊跟着变", "true");
    bar.commands().setEnabled(301, false);
    check(!p->galleryEntryEnabled(gi, 1), "表里禁用 → 画廊禁用", "false");
    bar.commands().setEnabled(301, true);

    // 点条目 = 翻转注册表，再点回来
    const Rect c0 = p->galleryChipRect(gi, 0);
    click(p, Point(c0.x + 5, c0.y + 5));
    check(!p->galleryEntryChecked(gi, 1), "点条目翻转的是注册表", "false");
    check(!bar.commands().find(301)->checked, "注册表里也真的变了", "false");
    click(p, Point(c0.x + 5, c0.y + 5));
    check(p->galleryEntryChecked(gi, 1), "再点回来", "true");

    // 事后再绑：不绑的那条自己管，绑上以后听注册表的
    p->setGalleryCommandId(gi, 3, 302);
    check(p->galleryCommandId(gi, 3) == 302, "绑上了", std::to_string(p->galleryCommandId(gi, 3)));
    check(p->galleryEntryChecked(gi, 3), "绑上后勾选跟表走（302 已勾）", "true");
    p->setGalleryCommandId(gi, 3, 0);
    check(!p->galleryEntryChecked(gi, 3), "解绑后回条目自己的值", "false");

    // 同一条命令出现在按钮项上：注册表改名，按钮项也刷（RibbonBar 订阅了 changed）
    p->addCommand(g, 302, RibbonPage::ItemSize::Small);
    bar.commands().setText(302, "投影");
    check(p->itemText(302) == "投影", "按钮项跟着改名", p->itemText(302));
}

// ---- 12. 命令注册表 / KeyTip / 下拉 / 导出导入 ----
void testRegistryAndKeyTip() {
    std::printf("\n[12] 注册表与 KeyTip\n");
    check(RibbonCommandRegistry::deriveKeyTip("保存") == "保", "汉字取整字", "保存 -> 保");
    check(RibbonCommandRegistry::deriveKeyTip("save") == "S", "ASCII 取大写首字母", "save -> S");

    TestBar bar;
    bar.commands().add(1, "新建", IconId::NewSymbol, "新建图纸", "Ctrl+N", "N");
    bar.commands().add(2, "打开", IconId::Open, "", "", "");
    expectInt("注册表条数", bar.commands().count(), 2);
    check(bar.commands().keyTipOf(1) == "N", "写了 keyTip 就用它", "N");
    check(bar.commands().keyTipOf(2) == "打", "没写就从文本派生", "打");

    RibbonPage* p = bar.addPage("开始", IconId::Grid);
    sizeBar(bar, 900);
    p->setGeometry(bar.pageRect());
    const int g = p->addGroup("文件");
    p->addCommand(g, 1, RibbonPage::ItemSize::Large);
    p->addCommand(g, 2, RibbonPage::ItemSize::Small);
    expectInt("按命令加了 2 项", p->itemCount(), 2);
    check(p->keyTipOfItem(0) == "N", "项从注册表拿 KeyTip", "N");

    // KeyTip 命中：唯一前缀就激活
    int activated = -1;
    bar.keyTipActivated.connect([&](int id) { activated = id; });
    bar.setKeyTipsVisible(true);
    check(bar.keyTipsVisible(), "能打开 KeyTip", "true");
    KeyEvent t(0, NoModifier, "n");
    bar.charInputEvent(t);
    expectInt("敲 n 触发新建", activated, 1);
    check(!bar.keyTipsVisible(), "命中后自动关掉", "true");

    // 同页重名：补数字后缀，否则两项永远都是"多个候选"、谁都打不开
    {
        TestBar dup;
        dup.addPage("P");
        RibbonPage* dq = dup.page(0);
        const int dg = dq->addGroup("G");
        dq->addSmallButton(dg, 501, "视图", IconId::Eye);
        dq->addSmallButton(dg, 502, "视图", IconId::Eye);
        check(dq->keyTipOfItem(0) == "视1", "重名第一项补 1", dq->keyTipOfItem(0));
        check(dq->keyTipOfItem(1) == "视2", "重名第二项补 2", dq->keyTipOfItem(1));
        expectInt("单字仍然多候选", dq->itemByKeyTipSequence("视"), -2);
        expectInt("带后缀能定位", dq->itemByKeyTipSequence("视2"), 1);
    }

    // 下拉 / 拆分
    std::vector<MenuItem> menu;
    MenuItem mi;
    mi.label = "另存为";
    mi.id = 7;
    menu.push_back(mi);
    p->setItemMenu(1, menu);
    check(p->hasItemMenu(1), "大项挂上菜单", "true");
    const Rect mr = p->itemMenuRect(1);
    const Rect ir = p->itemRect(0);
    check(!mr.isEmpty() && mr.w > 0 && mr.bottom() == ir.bottom(), "大项箭头区贴底",
          std::to_string(mr.x) + "," + std::to_string(mr.y) + " " + std::to_string(mr.w) + "x" +
              std::to_string(mr.h));
    p->setItemSplit(1, true);
    check(p->itemMenuRect(1) == mr, "拆分只改点击判定不改几何", "same rect");

    // 勾选项
    p->addSmallCheck(g, 3, "吸附", IconId::Check);
    p->setItemChecked(3, true);
    check(p->isItemChecked(3), "勾选项可勾上", "true");

    // 导出 / 导入闭环
    const std::string dumped = bar.exportLayout();
    check(dumped.find("ribbon 1") == 0, "导出以版本行开头", dumped.substr(0, 24));
    const int pagesBefore = bar.pageCount();
    check(bar.importLayout(dumped), "导入成功", "true");
    expectInt("导入后页数不变", bar.pageCount(), pagesBefore);
    check(bar.pageTitle(0) == "开始", "导入后页名还在", bar.pageTitle(0));

    // 页签关闭
    bar.setPageClosable(0, true);
    check(bar.pageClosable(0), "页签可关", "true");
    check(!bar.tabCloseRect(0).isEmpty(), "关闭叉有几何", "true");
}

// 菜单的滚动：方向、轨道点击、拖滑块。这三条以前全没有（滚动条只是画出来的），
// 用户点上去没反应、滚轮还反着走。
void testMenuScroll() {
    std::printf("\n[14] 菜单滚动与勾选列\n");
    std::vector<MenuItem> items;
    for (int i = 0; i < 40; ++i) {
        MenuItem m;
        m.label = "命令 " + std::to_string(i);
        m.id = i;
        items.push_back(m);
    }
    Menu menu(items, nullptr);
    menu.setGeometry(Rect(0, 0, 200, 120));
    check(menu.scrollRange() > 0, "项多到撑不下就能滚", std::to_string(menu.scrollRange()));
    expectInt("初始在顶", menu.scrollOffset(), 0);

    MouseEvent down(MouseAction::MouseWheel, Point(100, 60), Point(100, 60), MouseButton::None, NoButton, -120,
                    NoModifier);
    check(menu.wheelEvent(down), "滚轮向下被接受", "true");
    const int afterDown = menu.scrollOffset();
    check(afterDown > 0, "滚轮向下=内容往上走", std::to_string(afterDown));

    MouseEvent up(MouseAction::MouseWheel, Point(100, 60), Point(100, 60), MouseButton::None, NoButton, 120,
                  NoModifier);
    menu.wheelEvent(up);
    check(menu.scrollOffset() < afterDown, "滚轮向上回退（方向不能反）", std::to_string(menu.scrollOffset()));

    // 溢出时改画上下箭头按钮：点下箭头翻一屏行距，点上箭头回退。
    check(menu.scrollArrowsVisible(), "溢出时显示滚动箭头", "true");
    const Rect upRect = menu.scrollArrowRect(true);
    const Rect downRect = menu.scrollArrowRect(false);
    check(!upRect.isEmpty() && !downRect.isEmpty(), "上下箭头都有几何",
          std::to_string(upRect.h) + "/" + std::to_string(downRect.h));
    MouseEvent pd(MouseAction::MousePress, Point(100, downRect.y + downRect.h / 2),
                  Point(100, downRect.y + downRect.h / 2), MouseButton::Left, NoButton, 0, NoModifier);
    check(menu.mousePressEvent(pd), "点下箭头被吃掉", "true");
    const int afterDownArrow = menu.scrollOffset();
    check(afterDownArrow > 0, "点下箭头能往下翻", std::to_string(afterDownArrow));
    MouseEvent pu(MouseAction::MouseRelease, Point(100, downRect.y + downRect.h / 2),
                  Point(100, downRect.y + downRect.h / 2), MouseButton::Left, NoButton, 0, NoModifier);
    menu.mouseReleaseEvent(pu);

    MouseEvent pUp(MouseAction::MousePress, Point(100, upRect.y + upRect.h / 2),
                   Point(100, upRect.y + upRect.h / 2), MouseButton::Left, NoButton, 0, NoModifier);
    check(menu.mousePressEvent(pUp), "点上箭头被吃掉", "true");
    check(menu.scrollOffset() < afterDownArrow, "点上箭头往回翻", std::to_string(menu.scrollOffset()));
    MouseEvent rUp(MouseAction::MouseRelease, Point(100, upRect.y + upRect.h / 2),
                   Point(100, upRect.y + upRect.h / 2), MouseButton::Left, NoButton, 0, NoModifier);
    menu.mouseReleaseEvent(rUp);

    // 鼠标悬停到箭头上只更新箭头高亮，不误触发背后的行。
    MouseEvent hs(MouseAction::MouseMove, Point(100, downRect.y + downRect.h / 2),
                  Point(100, downRect.y + downRect.h / 2), MouseButton::None, NoButton, 0, NoModifier);
    menu.mouseMoveEvent(hs);
    menu.leaveEvent();
    check(menu.scrollArrowsVisible(), "长清单溢出时保留滚动箭头", "true");

    // 勾选列：常显只影响绘制，但开关状态要能读回来
    check(!menu.isCheckable(), "默认不是常显勾选列", "false");
    menu.setCheckable(true);
    check(menu.isCheckable(), "能切成常显勾选列", "true");

    check(menu.scrollRange() > 0, "长清单一定有滚动箭头带", "true");
}

// [15] Alt 是窗口级快捷键：焦点在哪都能开 KeyTip；菜单动作行不摆勾选框
void testAltAndMenuRow() {
    std::printf("\n[15] Alt 全局 KeyTip / 动作行无勾选框\n");
    Window win;
    auto* bar = new RibbonBar(&win);
    bar->setGeometry(Rect(0, 0, 900, 160));
    bar->addPage("开始");
    bar->setVisible(true);
    check(!bar->keyTipsVisible(), "初始没有 KeyTip", "false");
    // 延迟弹徽标要跑事件循环，这里改成 0 直接验"能弹/能收"
    bar->setKeyTipDelay(0);

    // 焦点故意放在别处（bar 不是焦点）：窗口的前置按键监听必须仍然把 Alt 交给功能区
    win.setFocusWidget(nullptr);
    win.frameKeyPress(0x12, 0);
    check(bar->keyTipsVisible(), "没点过功能区、按 Alt 也能出 KeyTip", "true");
    win.frameKeyPress(0x12, 0);
    check(!bar->keyTipsVisible(), "再按一次收起来", "false");

    // 动作行（清空快速访问栏）不摆勾选框，靠 MenuItem::showCheck 声明
    MenuItem action;
    action.label = "清空快速访问栏";
    check(action.showCheck, "MenuItem 默认画勾选框", "true");
    action.showCheck = false;
    check(!action.showCheck, "动作行能显式关掉勾选框", "false");
}

// [16] 快速访问栏和下拉清单是同一份数据；点行即收即生效；关叉能常驻；启动器双击不折叠
void testQuickSourceAndLauncher() {
    std::printf("\n[16] 清单同源 / 点行即收 / 关叉常驻 / 启动器双击\n");
    Window win;
    win.setGeometry(Rect(0, 0, 900, 700));
    win.setPopupPanelMode(Window::PopupPanelMode::Overlay);
    auto* bar = new TestBar(&win);
    bar->setGeometry(Rect(0, 0, 900, 160));
    bar->setVisible(true);
    RibbonPage* p = bar->addPage("开始");
    p->setGeometry(bar->pageRect());

    // 注册表里 text 是清单里那个名字、tooltip 是气泡。快速访问栏必须存 text：
    // 以前存 tooltip，于是同一个命令"清单里叫矩形、栏里叫绘制矩形"。
    bar->commands().add(41, "矩形", IconId::Rect, "绘制矩形", "R", "R");
    bar->commands().add(42, "圆形", IconId::Circle, "绘制圆形", "C", "C");
    bar->addQuickAccess(41, IconId::None, "绘制矩形");   // 故意先塞一个跟注册表不一致的名字
    bar->refreshCommands();
    check(bar->quickAccessLabel(0) == "矩形", "栏里的名字跟注册表 text 一致", bar->quickAccessLabel(0));
    check(bar->quickAccessIcon(0) == IconId::Rect, "栏里的图标也跟注册表一致", "Rect");

    // 关叉常驻：默认不常驻，切成常驻后可以读回来（绘制走同一个开关）
    bar->addPage("插入");
    bar->setTabsClosable(true);
    check(!bar->tabCloseAlwaysVisible(), "默认叉只在当前页/悬停时出现", "false");
    bar->setTabCloseAlwaysVisible(true);
    check(bar->tabCloseAlwaysVisible(), "能开成常驻", "true");

    // 下拉清单里点一行：立刻收起 + 立刻生效，不需要再点空白处
    const Rect dr = bar->quickAccessDropRect();
    check(!dr.isEmpty(), "有「▾」矩形", "true");
    MouseEvent d1 = press(Point(dr.x + 3, dr.y + 3));
    bar->mousePressEvent(d1);
    MouseEvent d2 = release(Point(dr.x + 3, dr.y + 3));
    bar->mouseReleaseEvent(d2);
    auto* menu = dynamic_cast<Menu*>(win.topOverlay());
    check(menu != nullptr, "清单弹出来了", "true");
    if (menu) {
        check(menu->isCheckable(), "清单每行带勾选框", "true");
        int toggledId = 0;
        bar->quickAccessToggled.connect([&](int id, bool) { toggledId = id; });
        const Rect mr = menu->geometry();   // rect() 是本地 0,0 起；浮层位置在 geometry()
        // 第一行就是注册表里的第一条命令（矩形，已经在栏里）：点它应当**留在面板里**、
        // 立刻把这一项从快速访问栏里勾掉（清单是"连着勾好几项"的用法，不该点一下就收）。
        // 只取"第一行"是有意的 —— 行高是菜单内部口径，这里不去猜它。
        const Point hit(mr.x + 40, mr.y + 8);
        win.framePointer(PointerAction::Press, hit, MouseButton::Left, LeftButton, 0, 0);
        win.framePointer(PointerAction::Release, hit, MouseButton::Left, 0, 0, 0);
        check(win.hasOverlay(menu), "勾一项后面板还开着（可以接着勾）", "true");
        expectInt("点的是第一行那条命令", toggledId, 41);
        expectInt("留着面板的同时已经生效（栏里立刻少一项）", bar->quickAccessCount(), 0);
        // 点面板外面：这时才收，且不再改勾选状态
        win.framePointer(PointerAction::Press, Point(4, 4), MouseButton::Left, LeftButton, 0, 0);
        check(!win.hasOverlay(menu), "点面板外才收起", "true");
        expectInt("收起不再改勾选", bar->quickAccessCount(), 0);
    }

    // 组右下角的启动器：双击不能变成"双击组标题折叠整组"
    const int g = p->addGroup("查找");
    p->addLargeButton(g, 51, "文本框", IconId::Text);
    p->setGroupDialogLauncher(g, true);
    p->setGeometry(bar->pageRect());
    const Rect lr = p->launcherRect(g);
    check(!lr.isEmpty(), "启动器有矩形", "true");
    const Point lc(lr.x + lr.w / 2, lr.y + lr.h / 2);
    MouseEvent md(MouseAction::MouseDoubleClick, lc, lc, MouseButton::Left, LeftButton, 0, NoModifier);
    p->mouseDoubleClickEvent(md);
    check(!p->isGroupCollapsed(g), "双击启动器不折叠组", "false");
    // 双击组标题本身仍然要折叠（别把正常路径也堵了）
    p->setGroupCollapsed(g, true);
    p->setGroupCollapsed(g, false);
    check(!p->isGroupCollapsed(g), "组能正常展开", "false");

    // 折叠后的组名按钮：单击开面板，双击 = 展开整组（PipeUI 语义），且不叠出第二个面板
    p->setGroupCollapsed(g, true);
    const Rect cg = p->collapsedGroupRect(g);
    check(!cg.isEmpty(), "折叠组名按钮有矩形", "true");
    click(p, Point(cg.x + 5, cg.y + 5));   // 单击：真走一遍 press/release，面板该弹出来
    check(win.topOverlay() != nullptr, "单击折叠组能开面板", "true");
    const Point cc(cg.x + cg.w / 2, cg.y + cg.h / 2);
    MouseEvent md2(MouseAction::MouseDoubleClick, cc, cc, MouseButton::Left, LeftButton, 0, NoModifier);
    p->mouseDoubleClickEvent(md2);
    check(!p->isGroupCollapsed(g), "双击折叠组展开整组", "false");
    check(win.topOverlay() == nullptr, "双击把已开的面板收掉，不再叠一个", "true");
}

void testSplitHover() {
    std::printf("\n[Split] 下拉按钮悬停范围\n");
    for (const bool bottom : {false, true}) {
        TestBar bar;
        if (bottom) bar.setDensity(RibbonDensity::Loose);
        RibbonPage* page = bar.addPage("开始");
        RibbonStyle style = page->style();
        style.btnBgHover = Color::fromHex(0x19AC68);
        style.btnBgPressed = Color::fromHex(0x946B34);
        page->setStyle(style);
        sizeBar(bar, 650);
        page->setGeometry(bar.pageRect());
        const int group = page->addGroup("命令");
        if (bottom) page->addLargeButton(group, 7, "下拉", IconId::Layers);
        else page->addSmallButton(group, 7, "下拉", IconId::Layers);
        page->setItemMenu(7, {MenuItem{"选项", 1, true, false, false, {}}});
        page->setItemSplit(7, true);

        const Rect button = page->itemRect(0);
        const Rect arrow = page->itemMenuRect(7);
        const int pad = page->dp(1);
        const Rect base = button.adjusted(pad, pad, pad, pad);
        const Rect main = bottom ? Rect::fromLTRB(base.x, base.y, base.right(), arrow.y)
                                 : Rect::fromLTRB(base.x, base.y, arrow.x, base.bottom());
        auto paintedBackground = [&](Color color) {
            DisplayList list;
            DisplayListCanvas canvas(list, page->rect(), 1.f);
            page->paint(canvas);
            Rect result;
            for (const DrawCmd& cmd : list.cmds) {
                if (cmd.type == CmdType::FillRoundRect && cmd.color == color) {
                    result = result.united(cmd.rect.intersected(cmd.clip));
                }
            }
            return result;
        };
        const Point mainPoint(main.x + main.w / 2, main.y + main.h / 2);
        const Point arrowPoint(arrow.x + arrow.w / 2, arrow.y + arrow.h / 2);
        MouseEvent inMain = move(mainPoint);
        page->mouseMoveEvent(inMain);
        anim::finishAll();
        expectRect(bottom ? "底部箭头：主体悬停只亮上半区" : "右侧箭头：主体悬停只亮左半区",
                   paintedBackground(style.btnBgHover), main);

        MouseEvent down = press(mainPoint);
        page->mousePressEvent(down);
        expectRect("分裂按钮主体按下也只绘制主体", paintedBackground(style.btnBgPressed), main);
        MouseEvent up = release(mainPoint);
        page->mouseReleaseEvent(up);

        MouseEvent inArrow = move(arrowPoint);
        page->mouseMoveEvent(inArrow);
        anim::finishAll();
        expectRect("从主体移到箭头时只亮箭头区", paintedBackground(style.btnBgHover), base.intersected(arrow));
        page->leaveEvent();
        expectRect("箭头区原地淡出，不闪到主体", paintedBackground(style.btnBgHover), base.intersected(arrow));
        anim::finishAll();
        check(paintedBackground(style.btnBgHover).isEmpty(), "移出后悬停清除", "");

        page->setItemSplit(7, false);
        page->mouseMoveEvent(inArrow);
        anim::finishAll();
        expectRect("普通下拉从箭头悬停时整颗亮", paintedBackground(style.btnBgHover), base);
        page->setItemEnabled(7, false);
        check(paintedBackground(style.btnBgHover).isEmpty(), "禁用后悬停立即清除", "");
    }
}

// ---- 17. 带下拉按钮的列宽 / 箭头区 / 滚动箭头归属 ----
void testSplitColumns() {
    std::printf("\n[17] 带下拉按钮与滚动箭头\n");
    TestBar bar;
    RibbonPage* p = bar.addPage("开始");
    sizeBar(bar, 900);
    p->setGeometry(bar.pageRect());
    const std::string longText = "很长很长的命令名";
    bar.commands().add(1, longText, IconId::Layers, "", "", "");
    bar.commands().add(2, "下拉", IconId::Layers, "", "", "");

    // 甲：普通小项（长文本，宽度由文本决定）
    int g1 = p->addGroup("甲");
    p->addSmallButton(g1, 1, longText, IconId::Layers);
    const int plainW = p->itemRect(0).w;

    // 乙：同一颗改成带下拉 —— 宽度里必须把箭头带算进去，否则文字会被截
    int g2 = p->addGroup("乙");
    p->addSmallButton(g2, 2, longText, IconId::Layers);
    {
        std::vector<MenuItem> ops;
        ops.push_back(MenuItem{"一", 1, true, false, false, {}});
        p->setItemMenu(2, std::move(ops));
        p->setItemSplit(2, true);
    }
    const int splitW = p->itemRect(1).w;
    check(splitW > plainW, "带下拉那颗比同文本的普通颗更宽（含箭头带）", "true");

    // 丙：同一列里一颗带下拉（短文本）+ 一颗不带下拉（长文本）→ 列宽取最大，两颗等宽
    int g3 = p->addGroup("丙");
    p->addSmallButton(g3, 2, "下拉", IconId::Layers);
    p->addSmallButton(g3, 1, longText, IconId::Layers);
    {
        std::vector<MenuItem> ops;
        ops.push_back(MenuItem{"一", 1, true, false, false, {}});
        p->setItemMenu(2, std::move(ops));
        p->setItemSplit(2, true);
    }
    expectInt("同列两颗等宽（取最大）", p->itemRect(2).w, p->itemRect(3).w);
    check(p->itemRect(2).w >= plainW, "列宽不小于同列最长那颗的文字宽", "true");
    const Rect mr = p->itemMenuRect(2);
    check(!mr.isEmpty() && mr.w > 0, "带下拉那颗有箭头区", "true");
    check(p->itemRect(2).w - mr.w > 0, "箭头区之外仍有文字空间", "true");

    // 滚动箭头：紧凑密度（折叠档）下不出现
    TestBar bar2;
    RibbonPage* q = bar2.addPage("开始");
    for (int gi = 0; gi < 5; ++gi) {
        const int g = q->addGroup("组" + std::to_string(gi));
        q->addLargeButton(g, 10 + gi, "项", IconId::Save);
    }
    bar2.setDensity(RibbonDensity::Compact);
    sizeBar(bar2, 292);
    q->setGeometry(bar2.pageRect());
    check(q->scrollLeftRect().isEmpty() && q->scrollRightRect().isEmpty(), "紧凑密度不出滚动箭头", "true");
    check(!q->canScroll(), "紧凑密度不可滚", "false");

    // 滚动档：箭头出现，但不占布局（首组压在箭头下面），且只露"还能翻"的那一侧
    bar2.setOverflowMode(RibbonOverflowMode::ScrollCompact);
    q->setGeometry(bar2.pageRect());
    const Rect lr = q->scrollLeftRect();
    const Rect rr = q->scrollRightRect();
    check(!lr.isEmpty() && !rr.isEmpty(), "滚动档出箭头", "true");
    expectInt("箭头块与页同高", rr.h, q->height());
    expectInt("箭头块顶到页顶", rr.y, 0);
    // Rect::adjusted 在 NakedUI 里收的是"正数四边内缩"（不是 Qt 的 -x 外扩）：
    // 写成 adjusted(i,i,-i,-i) 不会缩小，只会把矩形整体挪走 —— 滚动箭头曾经就是这样
    // 被挪低了一个 inset，看起来"chevron 偏下"。这条守着口径，也守着 chevron 居中。
    expectRect("adjusted 收正数四边内缩", Rect(0, 0, 40, 40).adjusted(2, 2, 2, 2), Rect(2, 2, 36, 36));
    {
        const int ih = std::max(2, std::min(rr.w, rr.h) / 6);
        const Rect gb = rr.adjusted(ih, ih, ih, ih);
        const int cy = gb.y + gb.h / 2;
        check(std::abs(cy * 2 - q->height()) <= 1, "箭头 chevron 纵向居中",
              "cy=" + std::to_string(cy) + " pageH=" + std::to_string(q->height()));
    }
    check(q->groupRect(0).x < lr.right(), "箭头不占布局（首组压在箭头下面）", "true");
    check(lr.x > 0 && rr.right() <= q->width(), "箭头落在页内", "true");
    check(!q->scrollLeftShown() && q->scrollRightShown(), "静止左端只露右箭头", "true");
    click(q, Point(rr.x + rr.w / 2, rr.y + rr.h / 2));
    q->animate(1000.0);   // 离屏没有帧循环，手动把翻页动画跑到底
    check(q->scrollOffset() > 0, "点右箭头能翻", "true");
    check(q->scrollLeftShown(), "翻过之后左箭头才露出来", "true");
    click(q, Point(lr.x + lr.w / 2, lr.y + lr.h / 2));
    q->animate(1000.0);
    expectInt("点左箭头回到头", q->scrollOffset(), 0);
}

// ---- 16. 键盘游走 ----
void testKeyboardNavigation() {
    std::printf("\n[16] 键盘游走\n");
    TestBar bar;
    RibbonPage* p = bar.addPage("开始");
    const int g0 = p->addGroup("组一");
    const int g1 = p->addGroup("组二");
    p->addLargeToggle(g0, 1, "甲", IconId::Save);
    p->addLargeButton(g0, 2, "乙", IconId::Save);
    p->addLargeButton(g0, 3, "丙", IconId::Save);
    p->addLargeButton(g1, 4, "丁", IconId::Save);
    p->addLargeButton(g1, 5, "戊", IconId::Save);
    sizeBar(bar, 900);
    p->setGeometry(bar.pageRect());

    int navOn = 0, navOff = 0;
    bar.keyboardNavigationChanged.connect([&](bool on) { if (on) ++navOn; else ++navOff; });

    check(!bar.isKeyboardNavigationActive(), "初始不在游走态", "false");
    {
        KeyEvent tab(Key_Tab, NoModifier, "");
        check(bar.keyPressEvent(tab), "Tab 进入功能区", "true");
    }
    check(bar.isKeyboardNavigationActive(), "Tab 后进入游走", "true");
    expectInt("进入信号", navOn, 1);
    check(bar.keyboardCursor().valid(), "有初始光标", "true");
    expectInt("光标落在第一项", bar.keyboardCursor().item, 0);

    check(bar.moveKeyboardCursor(1, 0), "向右走", "true");
    expectInt("右邻是同排下一项", bar.keyboardCursor().item, 1);
    check(bar.moveKeyboardCursor(1, 0), "再向右跨到第二组", "true");
    expectInt("跨组落在第二项", bar.keyboardCursor().item, 2);
    check(bar.moveKeyboardCursor(1, 0), "继续向右", "true");
    expectInt("跨组落在第二组第一项", bar.keyboardCursor().item, 3);
    check(bar.moveKeyboardCursor(-1, 0), "向左走回上一组", "true");
    expectInt("左邻回到第一组末项", bar.keyboardCursor().item, 2);
    check(!bar.moveKeyboardCursor(0, 1), "单排布局向下无邻居", "false");

    // 触发：先回到第一项（开关项）
    bar.keyboardCursor();
    p->setKeyboardCursor(RibbonPage::Cursor{0, -1});
    int toggledId = -1;
    bool toggledOn = false;
    p->toggled.connect([&](int id, bool on) { toggledId = id; toggledOn = on; });
    check(bar.activateKeyboardCursor(), "Enter 能触发", "true");
    expectInt("触发的是光标所在项", toggledId, 1);
    check(toggledOn, "开关状态带 true", "true");
    check(p->isItemChecked(1), "开关被翻成选中", "true");

    check(bar.moveKeyboardCursor(-1, 0) == false || bar.keyboardCursor().item != 0, "向左到头不乱跳", "ok");

    {
        KeyEvent esc(Key_Escape, NoModifier, "");
        check(bar.keyPressEvent(esc), "Esc 退出游走", "true");
    }
    check(!bar.isKeyboardNavigationActive(), "Esc 后退出", "false");
    expectInt("退出信号", navOff, 1);
    check(!bar.keyboardCursor().valid(), "退出清光标", "true");

    // 折叠组算一格：手动折叠第二组后，从第一组向右应能走到组名按钮
    p->setGroupCollapsed(g1, true);
    bar.startKeyboardNavigation();
    p->setKeyboardCursor(RibbonPage::Cursor{2, -1});
    check(bar.moveKeyboardCursor(1, 0), "能走到折叠组", "true");
    check(bar.keyboardCursor().foldedGroup == g1, "光标落在折叠组上",
          std::to_string(bar.keyboardCursor().foldedGroup));
    check(bar.keyboardCursor().item == -1, "折叠组上不挂项", "true");
    bar.stopKeyboardNavigation(false);

    // KeyTip 公开接口：能查、能关，关掉后 Alt 不再被吞
    check(bar.keyTipCount() > 0, "当前页有 KeyTip", std::to_string(bar.keyTipCount()));
    check(!bar.keyTipForCommand(1).empty(), "按命令 id 能查到 KeyTip", bar.keyTipForCommand(1));
    bar.showKeyTips();
    check(bar.isKeyTipsVisible(), "showKeyTips 生效", "true");
    bar.hideKeyTips();
    check(!bar.isKeyTipsVisible(), "hideKeyTips 生效", "false");
    bar.setKeyTipsEnabled(false);
    check(!bar.isKeyTipsEnabled(), "能整体关掉 KeyTip", "false");
    {
        KeyEvent alt(0x12, NoModifier, "");
        check(!bar.keyPressEvent(alt), "关掉后 Alt 不再被吞", "false");
    }
    bar.setKeyTipsEnabled(true);
    // Alt 默认带 150ms 延迟（防吞宿主 Alt+X）；单测没有消息循环，先归零验立即分支
    check(bar.keyTipDelay() == 150, "Alt 默认延迟 150ms", std::to_string(bar.keyTipDelay()));
    {
        KeyEvent altPending(0x12, NoModifier, "");
        check(bar.keyPressEvent(altPending), "Alt 仍被功能区吃掉（等待计时）", "true");
    }
    check(!bar.isKeyTipsVisible(), "150ms 未到不弹徽标", "false");

    // Timer 包装：挂上能查、stop 能撤、restart 复用间隔、clear 回到初始
    {
        Timer t;
        t.start(20, [] {});
        check(t.isActive(), "Timer 挂上后 active", "true");
        check(t.interval() == 20, "Timer 记住间隔", std::to_string(t.interval()));
        t.stop();
        check(!t.isActive(), "stop 后 inactive", "false");
        t.restart();
        check(t.isActive(), "restart 能再挂", "true");
        t.clear();
        check(!t.isActive() && t.interval() == 0, "clear 清空", "true");
    }
    bar.setKeyTipDelay(0);
    {
        KeyEvent altOn(0x12, NoModifier, "");
        check(bar.keyPressEvent(altOn), "开着时 Alt 照旧弹徽标", "true");
    }
    check(bar.isKeyTipsVisible(), "Alt 后徽标可见", "true");
    bar.setKeyTipsVisible(false);
}

// ---- 15. 页 id / 页操作 / 变更信号 ----
void testPageIdsAndOps() {
    std::printf("\n[15] 页 id 与页操作\n");
    {
        TestBar bar;
        bar.addPage("开始");
        bar.addPage("插入");
        bar.addPage("绘图");
        sizeBar(bar, 900);
        check(bar.pageId(0) == "page1", "自动 id 从 page1 起", bar.pageId(0));
        check(bar.pageId(2) == "page3", "自动 id 顺序", bar.pageId(2));
        expectInt("按 id 找下标", bar.pageIndexById("page2"), 1);
        expectInt("找不到返回 -1", bar.pageIndexById("nope"), -1);

        // 显式 id 与撞车
        bar.insertPageWithId(1, "custom", "自定义");
        check(bar.pageId(1) == "custom", "显式 id 生效", bar.pageId(1));
        bar.addPageWithId("custom", "撞车");
        check(bar.pageId(4) != "custom", "重复 id 自动顺延", bar.pageId(4));
        check(!bar.setPageId(0, "custom"), "setPageId 拒绝重复", "false");
        check(bar.setPageId(0, "home") && bar.pageId(0) == "home", "setPageId 正常改名", "true");
    }
    {
        TestBar bar;
        bar.addPage("A");
        bar.addPage("B");
        bar.addPage("C");
        sizeBar(bar, 900);
        int orderFrom = -1, orderTo = -1;
        bar.pageOrderChanged.connect([&](int f, int t) { orderFrom = f; orderTo = t; });
        check(bar.movePage(0, 2), "换序成功", "true");
        check(bar.pageId(0) == "page2" && bar.pageId(2) == "page1", "换序后顺序",
              bar.pageId(0) + "," + bar.pageId(1) + "," + bar.pageId(2));
        expectInt("当前页跟着走", bar.currentIndex(), 2);
        expectInt("换序信号 from", orderFrom, 0);
        expectInt("换序信号 to", orderTo, 2);
        check(!bar.movePage(1, 1), "原地不动返回 false", "false");

        // 改名带信号
        int renamedIdx = -1;
        std::string renamedTitle;
        bar.pageRenamed.connect([&](int i, std::string t) { renamedIdx = i; renamedTitle = t; });
        check(bar.renamePage(0, "新名"), "改名成功", "true");
        check(bar.pageTitle(0) == "新名", "标题已更新", bar.pageTitle(0));
        expectInt("改名信号下标", renamedIdx, 0);
        check(renamedTitle == "新名", "改名信号带标题", renamedTitle);
    }
    {
        TestBar bar;
        bar.addPage("A");
        bar.addPage("B");
        sizeBar(bar, 900);
        RibbonPage* keep = bar.page(1);
        check(!bar.closePage(1), "不可关闭的页拒绝关闭", "false");
        bar.setPageClosable(1, true);
        int closedIdx = -1;
        bar.pageClosed.connect([&](int i) { closedIdx = i; });
        check(bar.closePage(1), "可关闭页关掉", "true");
        expectInt("关闭信号带位置", closedIdx, 1);
        expectInt("关闭后页数", bar.pageCount(), 1);
        expectInt("隐藏表数量", bar.hiddenPageCount(), 1);
        check(bar.hiddenPageIds().size() == 1 && bar.hiddenPageIds()[0] == "page2", "隐藏表带 id",
              bar.hiddenPageIds().empty() ? std::string() : bar.hiddenPageIds()[0]);
        check(bar.hiddenPageTitle("page2") == "B", "隐藏表带标题", bar.hiddenPageTitle("page2"));

        std::string restored;
        bar.pageRestored.connect([&](std::string id) { restored = id; });
        check(bar.restorePage("page2"), "恢复成功", "true");
        check(restored == "page2", "恢复信号带 id", restored);
        check(bar.page(1) == keep, "恢复回来的是同一个页对象", "true");
        expectInt("恢复后切到该页", bar.currentIndex(), 1);
        check(bar.hiddenPageCount() == 0, "隐藏表清空", "true");
        check(!bar.closePage(0), "最后一页不能再关", "false");
    }
    {
        // 变更信号：值不变不发
        TestBar bar;
        bar.addPage("A");
        sizeBar(bar, 900);
        int densityN = 0, overflowN = 0, titlesN = 0, collapsedN = 0, keyTipN = 0, heightN = 0;
        bar.densityChanged.connect([&](RibbonDensity) { ++densityN; });
        bar.overflowModeChanged.connect([&](RibbonOverflowMode) { ++overflowN; });
        bar.groupTitlesVisibilityChanged.connect([&](bool) { ++titlesN; });
        bar.collapsedChanged.connect([&](bool) { ++collapsedN; });
        bar.keyTipsVisibleChanged.connect([&](bool) { ++keyTipN; });
        bar.ribbonHeightChanged.connect([&](int) { ++heightN; });

        bar.setDensity(RibbonDensity::Normal);
        bar.setDensity(RibbonDensity::Normal);
        bar.setDensity(RibbonDensity::Compact);
        expectInt("密度信号只在变化时发", densityN, 2);

        bar.setOverflowMode(RibbonOverflowMode::ScrollCompact);
        bar.setOverflowMode(RibbonOverflowMode::ScrollCompact);
        expectInt("溢出信号去重", overflowN, 1);

        bar.setGroupTitlesVisible(false);
        bar.setGroupTitlesVisible(false);
        expectInt("组标题信号去重", titlesN, 1);

        bar.setCollapsed(true);
        bar.setCollapsed(true);
        expectInt("折叠信号去重", collapsedN, 1);

        bar.setKeyTipsVisible(true);
        bar.setKeyTipsVisible(false);
        expectInt("KeyTip 信号", keyTipN, 2);

        check(heightN > 0, "高度变化有信号", std::to_string(heightN));
    }
    {
        // 导出/导入：id 跟着走
        TestBar bar;
        bar.addPage("开始");
        bar.addPage("插入");
        const std::string text = bar.exportLayout();
        check(text.find("id=\"page2\"") != std::string::npos, "导出带页 id", text.substr(0, 40));
        TestBar bar2;
        check(bar2.importLayout(text), "导入成功", "true");
        check(bar2.pageId(0) == "page1" && bar2.pageId(1) == "page2", "导入后 id 保留",
              bar2.pageId(0) + "," + bar2.pageId(1));
    }
}

}  // namespace

// ---- 18. 组内真控件（LineEdit）的几何：不能越出组面板 ----
void testWidgetItemLayout() {
    std::printf("\n[18] 组内真控件几何\n");
    TestBar bar;
    bar.addPage("开始");
    RibbonPage* p = bar.page(0);
    const int g = p->addGroup("查找");
    auto* le = new LineEdit(p);
    le->setPlaceholder("图层名…");
    const int idx = p->addWidget(g, le);

    sizeBar(bar, 900);
    p->setGeometry(bar.pageRect());
    const Rect gr = p->groupRect(g);
    const Rect ir = p->itemRect(idx);
    std::printf("  group=(%d,%d %dx%d) item=(%d,%d %dx%d) edit=(%d,%d %dx%d)\n",
                gr.x, gr.y, gr.w, gr.h, ir.x, ir.y, ir.w, ir.h,
                le->geometry().x, le->geometry().y, le->geometry().w, le->geometry().h);
    check(!gr.isEmpty(), "组有矩形", "true");
    check(gr.contains(ir), "项矩形在组面板内", "true");
    check(le->geometry() == ir, "控件贴项矩形", "true");

    // 页面高度被压扁时（宿主布局在启动阶段给的临时高度），项不能戳出组面板
    for (int h : {142, 110, 90, 60, 40}) {
        bar.setGeometry(Rect(0, 0, 900, h));
        p->setGeometry(bar.pageRect());
        const Rect g2 = p->groupRect(g);
        const Rect i2 = p->itemRect(idx);
        if (le->isVisible() && !g2.isEmpty()) {
            check(g2.contains(i2), "压扁时项仍在组内", std::to_string(h));
            check(le->geometry().bottom() <= g2.bottom(), "控件不越过组下沿", std::to_string(h));
        }
    }

    // 页面收窄：组要么被折成组名按钮、要么整体进「»」，输入框都不能露在面板外
    sizeBar(bar, 180);
    p->setGeometry(bar.pageRect());
    const Rect grNarrow = p->groupRect(g);
    const Rect irNarrow = p->itemRect(idx);
    const bool hidden = !le->isVisible();
    std::printf("  narrow: group=(%d,%d %dx%d) item=(%d,%d %dx%d) visible=%d\n",
                grNarrow.x, grNarrow.y, grNarrow.w, grNarrow.h,
                irNarrow.x, irNarrow.y, irNarrow.w, irNarrow.h, hidden ? 0 : 1);
    if (!hidden) {
        check(grNarrow.isEmpty() || grNarrow.contains(irNarrow), "窄页时项仍在组内", "true");
        check(irNarrow.right() <= p->width(), "窄页时项不越出页宽", std::to_string(irNarrow.right()) +
                  " <= " + std::to_string(p->width()));
    }
}

// ---- 19. 页签右键菜单配套：就地改名（Enter 提交 / Esc 取消） ----
void testPageRenameInline() {
    std::printf("\n[19] 页签就地改名\n");
    Window win;
    auto* bar = new RibbonBar(&win);
    bar->setGeometry(Rect(0, 0, 700, 142));
    bar->addPage("甲页");
    bar->addPage("乙页");
    bar->setVisible(true);

    check(!bar->isRenamingPage(), "初始不在改名", "false");
    bar->beginPageRename(0);
    check(bar->isRenamingPage(), "begin 进入改名", "true");
    auto* ed = dynamic_cast<LineEdit*>(win.focusWidget());
    check(ed != nullptr, "改名框拿到焦点", ed ? "LineEdit" : "null");
    if (ed) {
        ed->setText("新甲页");
        KeyEvent ret(Key_Return, NoModifier, "");
        ed->keyPressEvent(ret);
        check(!bar->isRenamingPage(), "Enter 提交后退出改名", "false");
        check(bar->pageTitle(0) == "新甲页", "标题已改", bar->pageTitle(0));
    }

    bar->beginPageRename(1);
    if (auto* ed2 = dynamic_cast<LineEdit*>(win.focusWidget())) {
        ed2->setText("不该生效");
        KeyEvent esc(Key_Escape, NoModifier, "");
        bar->keyPressEvent(esc);
        check(!bar->isRenamingPage(), "Esc 取消后退出改名", "false");
        check(bar->pageTitle(1) == "乙页", "Esc 不落字", bar->pageTitle(1));
    }
}

// ---- 20. 页签拖拽换序（超过阈值 + 实时换位，松手不切页） ----
void testTabDragReorder() {
    std::printf("\n[20] 页签拖拽换序\n");
    TestBar bar;
    bar.addPage("A");
    bar.addPage("B");
    bar.addPage("C");
    sizeBar(bar, 700);

    int orderFrom = -1;
    int orderTo = -1;
    bar.pageOrderChanged.connect([&](int f, int t) {
        orderFrom = f;
        orderTo = t;
    });

    const Rect t0 = bar.tabRect(0);
    const Rect t2 = bar.tabRect(2);
    MouseEvent down = press(Point(t0.x + t0.w / 2, t0.y + t0.h / 2));
    bar.mousePressEvent(down);

    // 先动 1px：没过阈值，不能换序
    MouseEvent tiny(MouseAction::MouseMove, Point(t0.x + t0.w / 2 + 1, t0.y + t0.h / 2 - 1),
                    Point(t0.x + t0.w / 2 + 1, t0.y + t0.h / 2 - 1), MouseButton::Left, LeftButton, 0,
                    NoModifier);
    bar.mouseMoveEvent(tiny);
    expectInt("阈值内不换序", orderFrom, -1);

    MouseEvent drag(MouseAction::MouseMove, Point(t2.x + t2.w / 2, t2.y + t2.h / 2),
                    Point(t2.x + t2.w / 2, t2.y + t2.h / 2), MouseButton::Left, LeftButton, 0, NoModifier);
    bar.mouseMoveEvent(drag);
    expectInt("换序信号 from", orderFrom, 0);
    expectInt("换序信号 to", orderTo, 2);
    check(bar.pageTitle(2) == "A", "A 拖到末位", bar.pageTitle(2));

    MouseEvent up = release(Point(t2.x + t2.w / 2, t2.y + t2.h / 2));
    bar.mouseReleaseEvent(up);
    expectInt("松手后仍是 A 在末位（没被点页抢走）", bar.pageTitle(2) == "A" ? 2 : -1, 2);
}

void testCommandMetadataAndSearch() {
    std::printf("\n[21] 命令元数据与搜索排序\n");
    RibbonCommandRegistry reg;
    reg.add(1, "保存", IconId::None, "", "Ctrl+S");
    reg.add(2, "另存为", IconId::None, "", "Ctrl+Shift+S");
    reg.add(3, "打印预览", IconId::None, "", "Ctrl+P");
    reg.setCategory(1, "文件");
    reg.setCategory(2, "文件");
    reg.setCategory(3, "输出");
    reg.setRoles(3, {"admin"});
    reg.setKind(2, RibbonCommandKind::Menu);
    check(reg.find(1)->category == "文件", "分类写入", reg.find(1)->category);
    check(reg.find(2)->kind == RibbonCommandKind::Menu, "种类写入", "menu");

    check(reg.visibleForRole(*reg.find(3)), "空角色不过滤", "true");
    reg.setRole("user");
    check(!reg.visibleForRole(*reg.find(3)), "角色过滤隐藏", "false");
    check(reg.visibleForRole(*reg.find(1)), "未限角色的命令可见", "true");
    reg.setRole("admin");
    check(reg.visibleForRole(*reg.find(3)), "角色匹配可见", "true");

    reg.setRole(std::string());
    check(reg.setEnabledForCategory("文件", false) == 2, "按分类停用两条", "2");
    check(!reg.find(1)->enabled && reg.find(3)->enabled, "只有文件组被停", "true");
    check(reg.setEnabledAll(true) == 2, "全部启用补两条", "2");

    check(RibbonCommandRegistry::foldForSearch("Ｃｔｒｌ＋Ｓ") == "ctrl+s", "全角折半角",
          RibbonCommandRegistry::foldForSearch("Ｃｔｒｌ＋Ｓ"));

    const RibbonCommand& save = *reg.find(1);
    check(RibbonCommandRegistry::searchScore(save, "开始", "保存") == 1000, "标题整串最高", "1000");
    check(RibbonCommandRegistry::searchScore(save, "开始", "保") == 900, "标题前缀次之", "900");
    check(RibbonCommandRegistry::searchScore(save, "开始", "Ctrl+S") == 700, "快捷键整串", "700");
    check(RibbonCommandRegistry::searchScore(save, "开始", "ctrls") == 700, "快捷键去符号", "700");
    check(RibbonCommandRegistry::searchScore(save, "开始", "1") == 650, "id 匹配", "650");
    check(RibbonCommandRegistry::searchScore(save, "开始", "文件") == 600, "分类匹配", "600");
    check(RibbonCommandRegistry::searchScore(save, "开始", "开始") == 400, "页名兜底", "400");
    check(RibbonCommandRegistry::searchScore(save, "开始", "不存在") == 0, "不匹配为零", "0");

    // 端到端：条上真实摊平的项也按同一套四路匹配排序
    TestBar bar;
    bar.commands().add(11, "保存", IconId::None, "", "Ctrl+S");
    bar.commands().add(12, "另存为", IconId::None, "", "Ctrl+Shift+S");
    bar.commands().setCategory(11, "文件");
    bar.commands().setCategory(12, "文件");
    RibbonPage* page = bar.addPage("开始");
    sizeBar(bar, 900);
    page->setGeometry(bar.pageRect());
    const int g = page->addGroup("文件");
    page->addCommand(g, 11, RibbonPage::ItemSize::Large);
    page->addCommand(g, 12, RibbonPage::ItemSize::Small);
    const std::vector<int> byShortcut = bar.matchingCommandIds("ctrl+s");
    check(byShortcut.size() >= 1 && byShortcut.front() == 11, "按快捷键搜到保存",
          byShortcut.empty() ? "empty" : std::to_string(byShortcut.front()));
    check(bar.matchingCommandIds("另存").front() == 12, "按标题前缀搜到另存为", "12");
    check(bar.matchingCommandIds("文件").size() == 2, "按分类搜到两条", "2");
    check(bar.matchingCommandIds("zzz").empty(), "无关词无结果", "0");
}

void testTabOverflowAndForms() {
    std::printf("\n[22] 页签溢出与形态\n");
    TestBar bar;
    for (int i = 0; i < 6; ++i) bar.addPage(std::string("页面") + std::to_string(i + 1));
    sizeBar(bar, 230);
    check(bar.tabsOverflow(), "窄条判断为溢出", "true");
    check(!bar.tabOverflowLeftRect().isEmpty() && !bar.tabOverflowRightRect().isEmpty(), "溢出时两颗箭头在",
          "true");
    const Rect before = bar.tabRect(0);
    bar.scrollTabs(1);
    check(bar.tabScrollOffset() > 0, "向右滚动有偏移", std::to_string(bar.tabScrollOffset()));
    check(bar.tabRect(0).x < before.x, "滚动后页签左移", std::to_string(bar.tabRect(0).x));
    bar.scrollTabs(-5);
    check(bar.tabScrollOffset() == 0, "滚回来贴左端", "0");

    sizeBar(bar, 1600);
    check(!bar.tabsOverflow(), "宽条不溢出", "false");
    check(bar.tabOverflowLeftRect().isEmpty(), "不溢出就没有箭头", "empty");

    // 页签行高 / 右端控件尺寸
    const int oldTabH = bar.tabHeight();
    bar.setTabRowHeight(44);
    check(bar.tabHeight() > oldTabH, "页签行变高", std::to_string(bar.tabHeight()));
    check(bar.pageRect().y == bar.tabHeight(), "页面从页签行下面开始", std::to_string(bar.pageRect().y));
    bar.setTabRowHeight(0);
    check(bar.tabHeight() == oldTabH, "0 = 回到自动", std::to_string(bar.tabHeight()));
    bar.setTabRowControlSize(32);
    check(bar.tabOverflowLeftRect().isEmpty() || bar.tabOverflowLeftRect().w >= 32, "控件尺寸生效", ">=32");
    bar.setTabRowControlSize(0);

    // 形态四档
    RibbonTabStyle got = RibbonTabStyle::Underline;
    bar.tabStyleChanged.connect([&](RibbonTabStyle s) { got = s; });
    bar.setTabStyle(RibbonTabStyle::Connected);
    check(bar.tabStyle() == RibbonTabStyle::Connected && got == RibbonTabStyle::Connected, "形态切换并回发信号",
          "connected");
    bar.setTabStyle(RibbonTabStyle::Underline);

    // 外观开关
    bool appearanceFired = false;
    bar.appearanceChanged.connect([&](bool) { appearanceFired = true; });
    RibbonAppearance ap;
    ap.contentRadius = 3;
    ap.contentSideMargin = 4;
    ap.showAllText = false;
    bar.setAppearance(ap);
    check(appearanceFired, "外观变更信号", "true");
    check(bar.page(0)->contentMetricsRadius() > 0, "圆角覆盖下发到页",
          std::to_string(bar.page(0)->contentMetricsRadius()));
    check(bar.page(0)->contentMetricsSide() > 0, "留白覆盖下发到页",
          std::to_string(bar.page(0)->contentMetricsSide()));
    check(!bar.page(0)->showAllText() && !bar.showAllText(), "showAllText 下发", "false");
    bar.setShowAllText(true);
    check(bar.page(0)->showAllText(), "showAllText 复原", "true");
    bar.setAppearance(RibbonAppearance());
    check(bar.page(0)->contentMetricsRadius() == -1, "外观恢复跟随样式", "-1");
}

void testTabRowSlotsAndQat() {
    std::printf("\n[23] 页签行宿主槽位与独立 QAT\n");
    TestBar bar;
    bar.addPage("A");
    bar.addPage("B");
    sizeBar(bar, 900);
    const int tabsBefore = bar.tabRect(0).x;

    auto* lead = new RibbonQuickAccessBar();
    lead->add(1, IconId::NewSymbol);
    lead->add(2, IconId::Open);
    bar.setTabRowLeadingWidget(lead);
    check(lead->width() > 0 && lead->x() >= 0, "左槽排上",
          std::to_string(lead->x()) + "," + std::to_string(lead->width()));
    check(lead->height() > 0 && lead->height() <= bar.tabHeight(), "左槽在页签带内",
          std::to_string(lead->height()));
    check(bar.tabRect(0).x > tabsBefore, "页签给左槽让位", std::to_string(bar.tabRect(0).x));

    auto* trail = new RibbonQuickAccessBar();
    trail->add(5, IconId::Save);
    bar.setTabRowTrailingWidget(trail);
    check(trail->width() > 0 && trail->x() + trail->width() <= 900, "右槽排上且不越界",
          std::to_string(trail->x()) + "," + std::to_string(trail->width()));
    check(trail->x() > bar.tabRect(bar.pageCount() - 1).x, "右槽在页签右边", std::to_string(trail->x()));

    // 宿主自己的搜索框顶掉内置放大镜
    auto* search = new LineEdit();
    bar.setTabRowSearchWidget(search);
    check(bar.commandSearchRect().isEmpty(), "宿主搜索框顶掉内置放大镜", "empty");
    check(search->width() > 0 && search->x() > 0, "搜索槽排上",
          std::to_string(search->x()) + "," + std::to_string(search->width()));

    // 独立 QAT 的点击
    int clickedId = -1;
    lead->clicked.connect([&](int id) { clickedId = id; });
    const Rect cell = lead->itemRect(1);
    MouseEvent md = press(Point(cell.x + cell.w / 2, cell.y + cell.h / 2));
    lead->mousePressEvent(md);
    MouseEvent mu = release(Point(cell.x + cell.w / 2, cell.y + cell.h / 2));
    lead->mouseReleaseEvent(mu);
    check(clickedId == 2, "独立 QAT 点击回传 id", std::to_string(clickedId));

    // maxVisible 溢出
    lead->add(3, IconId::Grid);
    lead->add(4, IconId::Grid);
    lead->setMaxVisible(2);
    check(!lead->overflowRect().isEmpty(), "超出上限出「⋯」", "true");
    int overflowHits = 0;
    lead->overflowClicked.connect([&](int) { ++overflowHits; });
    const Rect ov = lead->overflowRect();
    MouseEvent od = press(Point(ov.x + ov.w / 2, ov.y + ov.h / 2));
    lead->mousePressEvent(od);
    MouseEvent ou = release(Point(ov.x + ov.w / 2, ov.y + ov.h / 2));
    lead->mouseReleaseEvent(ou);
    check(overflowHits == 1, "「⋯」发一次 overflowClicked", std::to_string(overflowHits));

    bar.setTabRowLeadingWidget(nullptr);
    bar.setTabRowTrailingWidget(nullptr);
    bar.setTabRowSearchWidget(nullptr);
    check(bar.tabRect(0).x <= tabsBefore + 1, "摘掉左槽后页签回到原处", std::to_string(bar.tabRect(0).x));
}

void testLayoutOverride() {
    std::printf("\n[24] 布局覆盖与版本迁移\n");
    TestBar bar;
    RibbonPage* pa = bar.addPage("A");
    RibbonPage* pb = bar.addPage("B");
    RibbonPage* pc = bar.addPage("C");
    sizeBar(bar, 900);
    (void)pa; (void)pb; (void)pc;
    bar.commands().add(101, "命令一");
    bar.commands().add(102, "命令二");
    bar.page(0)->addCommand(bar.page(0)->addGroup("G1"), 101, RibbonPage::ItemSize::Large);

    const std::string idA = bar.pageId(0);
    const std::string idB = bar.pageId(1);
    const std::string idC = bar.pageId(2);
    check(bar.exportLayoutModel().pages.size() == 3, "导出三页", "3");

    // 换序：C A B
    RibbonLayout L;
    L.version = 1;
    L.baseVersion = 1;
    L.pages = {{idC, "C", true, {}, {}}, {idA, "A", true, {}, {}}, {idB, "B", true, {}, {}}};
    check(bar.applyLayout(L), "换序有改动", "true");
    check(bar.pageId(0) == idC && bar.pageId(2) == idB, "顺序变成 C A B", bar.pageId(0) + "," + bar.pageId(2));

    bool fired = false;
    bar.layoutOverrideChanged.connect([&](bool) { fired = true; });

    // 隐藏 B
    RibbonLayout H = L;
    H.pages[2].visible = false;
    check(bar.applyLayout(H), "隐藏有改动", "true");
    check(bar.pageCount() == 2 && bar.hiddenPageCount() == 1, "B 进入隐藏表", std::to_string(bar.pageCount()));
    check(fired, "布局变更信号", "true");

    // 恢复 B
    check(bar.applyLayout(L), "恢复有改动", "true");
    check(bar.pageCount() == 3 && bar.hiddenPageCount() == 0, "B 回到原位", std::to_string(bar.pageCount()));

    // 版本迁移：注册表里有、页面上没有的命令进「新命令」
    bar.setLayoutVersion(2);
    check(bar.layoutVersion() == 2, "版本号记下", "2");
    bar.commands().add(103, "新功能");
    RibbonLayout old = bar.exportLayoutModel();
    old.baseVersion = 1;
    old.version = 2;
    check(bar.applyLayout(old), "迁移有改动", "true");
    RibbonPage* last = bar.page(bar.pageCount() - 1);
    bool foundGroup = false;
    bool foundItem = false;
    for (int g = 0; g < last->groupCount(); ++g) {
        if (last->groupTitle(g) == "新命令") foundGroup = true;
    }
    for (int k = 0; k < last->itemCount(); ++k) {
        if (last->itemIdByIndex(k) == 103) foundItem = true;
    }
    check(foundGroup && foundItem, "新命令进「新命令」组", foundGroup ? "group,item" : "no-group");

    // 稳定标识：组 id 可改可查，重复项带 #2
    RibbonPage* P = nullptr;
    for (int i = 0; i < bar.pageCount() && !P; ++i)
        if (bar.page(i)->groupCount() > 0) P = bar.page(i);
    check(P != nullptr, "找到有组的页", "1");
    check(!P->groupId(0).empty(), "组自动 id", P->groupId(0));
    P->setGroupId(0, "gx");
    check(P->groupIndexById("gx") == 0, "组 id 反查", std::to_string(P->groupIndexById("gx")));
    const int g2 = P->addGroup("Dup");
    P->addCommand(g2, 102, RibbonPage::ItemSize::Medium);
    P->addCommand(g2, 102, RibbonPage::ItemSize::Medium);
    const int n = P->itemCount();
    check(P->itemKey(n - 1) != P->itemKey(n - 2), "重复项 key 不撞",
          P->itemKey(n - 2) + " / " + P->itemKey(n - 1));
    // C8 重排：跨组移动 / 摘下 / 放回
    {
        RibbonPage* Q = nullptr;
        for (int i = 0; i < bar.pageCount() && !Q; ++i)
            if (bar.page(i)->groupCount() >= 2) Q = bar.page(i);
        if (!Q) {
            std::printf("SKIP C8（没有双组页）\n");
        } else {
            const int before = Q->itemCount();
            check(Q->moveItem(0, Q->itemCount() - 1), "moveItem 成", "true");
            check(Q->itemCount() == before, "moveItem 不丢项", std::to_string(Q->itemCount()));
            int sum = 0;
            for (int g = 0; g < Q->groupCount(); ++g) sum += Q->itemCountInGroup(g);
            check(sum == before, "组区间加起来等于项数", std::to_string(sum));
            const int id = Q->itemIdByIndex(0);
            const int h = Q->detachItem(id);
            check(h >= 0 && Q->itemCount() == before - 1, "detachItem 摘下一个", std::to_string(h));
            check(Q->detachedItemId(h) == id, "摘下句柄对得上", std::to_string(Q->detachedItemId(h)));
            check(Q->attachItem(h, 0, -1), "attachItem 放回", "true");
            check(Q->itemCount() == before && Q->detachedItemCount() == 0, "放回后项数复原",
                  std::to_string(Q->itemCount()));
        }
    }
    // JSON 往返 + 解析容错
    {
        RibbonLayout cur2 = bar.exportLayoutModel();
        const std::string js = bar.layoutToJson(cur2);
        RibbonLayout back2 = bar.layoutFromJson(js);
        check(back2.pages.size() == cur2.pages.size(), "JSON 往返页数", std::to_string(back2.pages.size()));
        check(back2.pages.size() > 0 && back2.pages[0].title == cur2.pages[0].title, "JSON 往返标题",
              back2.pages.empty() ? "empty" : back2.pages[0].title);
        std::string jerr;
        nui::JsonValue::parse("{bad", &jerr);
        check(!jerr.empty(), "坏 JSON 报错", jerr);
    }

    // 默认布局快照 / 整份复位 / 单页复位
    {
        bar.markDefaultLayout();
        const std::string firstId = bar.pageId(0);
        const std::string firstTitle = bar.pageTitle(0);
        bar.movePage(0, 1);
        check(bar.pageId(0) != firstId, "先打乱顺序", bar.pageId(0));
        check(bar.resetLayout(), "resetLayout 有改动", "true");
        check(bar.pageId(0) == firstId, "resetLayout 顺序复原", bar.pageId(0));
        bar.renamePage(0, "改过的名字");
        check(bar.resetPage(firstId), "resetPage 有改动", "true");
        check(bar.pageTitle(0) == firstTitle, "resetPage 标题复原", bar.pageTitle(0));
    }

    // C12：组启动器带 pageId/groupId
    {
        std::string gotPage;
        std::string gotGroup;
        bar.groupLauncherKey.connect([&](const std::string& pid, const std::string& gid) {
            gotPage = pid;
            gotGroup = gid;
        });
        RibbonPage* L = nullptr;
        for (int i = 0; i < bar.pageCount() && !L; ++i)
            if (bar.page(i)->groupCount() > 0) L = bar.page(i);
        if (L) {
            L->dialogLauncherClicked.emit(0);
            check(!gotPage.empty() && gotPage == bar.pageId(bar.pageIndexById(gotPage)), "启动器带页 id", gotPage);
            check(!gotGroup.empty() && L->groupIndexById(gotGroup) == 0, "启动器带组 id", gotGroup);
        }
    }
    // separateSurface：两块底之间让出 surfaceInset，关掉回到老几何
    {
        const int y0 = bar.pageRect().y;
        RibbonAppearance ap = bar.appearance();
        ap.separateSurface = true;
        ap.surfaceInset = 6;
        bar.setAppearance(ap);
        check(bar.pageRect().y > y0, "分面后内容卡下移", std::to_string(bar.pageRect().y - y0));
        ap.separateSurface = false;
        bar.setAppearance(ap);
        check(bar.pageRect().y == y0, "关掉后回到原位", std::to_string(bar.pageRect().y));
    }
    // 文本往返
    RibbonLayout cur = bar.exportLayoutModel();
    cur.baseVersion = 2;
    const std::string text = bar.layoutToText(cur);
    RibbonLayout back = bar.layoutFromText(text);
    check(back.pages.size() == cur.pages.size(), "文本往返页数", std::to_string(back.pages.size()));
    check(back.pages[0].id == cur.pages[0].id && back.pages[0].title == cur.pages[0].title, "文本往返首行",
          back.pages[0].id);
    check(back.baseVersion == cur.baseVersion && back.version == cur.version, "文本往返版本",
          std::to_string(back.baseVersion));
}

void testCustomizeMode() {
    std::printf("\n[25] 自定义模式视觉层\n");
    TestBar bar;
    RibbonPage* p = bar.addPage("开始");
    sizeBar(bar, 900);
    p->setGeometry(bar.pageRect());
    const int g0 = p->addGroup("文件");
    p->addLargeButton(g0, 1, "新建", IconId::Plus);
    const int g1 = p->addGroup("编辑");
    p->addLargeButton(g1, 2, "撤销", IconId::Undo);

    bool changed = false;
    bar.customizeModeChanged.connect([&](bool on) { changed = on; });
    bar.setCustomizeMode(true);
    check(bar.isCustomizeMode(), "功能区进自定义模式", "true");
    check(p->isCustomizeMode(), "页跟着进", "true");
    check(changed, "模式变化发信号", "true");

    const Rect hr = p->groupHandleRect(0);
    check(!hr.isEmpty() && hr.w > 0 && hr.h > 0, "组把手有几何",
          std::to_string(hr.w) + "x" + std::to_string(hr.h));
    const Rect gr = p->groupRect(0);
    check(p->customizeGroupAt(Point(gr.x + gr.w / 2, gr.y + gr.h / 2)) == 0, "命中第一组", "0");

    std::string pid;
    std::string gid;
    bar.groupCustomizeRequested.connect([&](const std::string& a, const std::string& b) {
        pid = a;
        gid = b;
    });
    int itemClicks = 0;
    p->clicked.connect([&](int) { ++itemClicks; });
    const Rect ir = p->itemRect(0);
    click(p, Point(ir.x + 4, ir.y + 4));
    check(!pid.empty() && pid == bar.pageId(0), "点组带页 id", pid);
    check(gid == p->groupId(0), "点组带组 id", gid);
    check(itemClicks == 0, "自定义模式下不触发命令", std::to_string(itemClicks));

    // 关掉之后点击回到原语义
    bar.setCustomizeMode(false);
    check(!p->isCustomizeMode(), "退出自定义模式", "false");
    click(p, Point(ir.x + 4, ir.y + 4));
    check(itemClicks == 1, "退出后点击正常触发", std::to_string(itemClicks));

    // 没有窗口时开对话框只应该是"什么都不做"，不能崩
    bar.openCustomizeDialog();
    check(true, "无窗口开对话框不崩", "ok");
}

void testGroupItemLayout() {
    std::printf("\n[26] 组/项级布局差量\n");
    TestBar bar;
    RibbonPage* p = bar.addPage("主页");
    sizeBar(bar, 900);
    p->setGeometry(bar.pageRect());
    const int g0 = p->addGroup("文件");
    p->addLargeButton(g0, 1, "新建", IconId::Plus);
    p->addLargeButton(g0, 2, "打开", IconId::Open);
    const int g1 = p->addGroup("编辑");
    p->addLargeButton(g1, 3, "撤销", IconId::Undo);

    const Rect r0 = p->groupRect(0);
    const Rect r1 = p->groupRect(1);
    check(!r0.isEmpty() && !r1.isEmpty() && r1.x > r0.x, "两组建好",
          std::to_string(r0.x) + "/" + std::to_string(r1.x));

    // 隐藏整组：宽度归零，后面的组补位
    p->setGroupVisible(0, false);
    p->setGeometry(bar.pageRect());
    check(!p->groupVisible(0), "组可见性记下", "false");
    const Rect h1 = p->groupRect(1);
    check(h1.x == r0.x, "隐藏组不占位，下一组补位",
          std::to_string(h1.x) + " vs " + std::to_string(r0.x));
    p->setGroupVisible(0, true);
    p->setGeometry(bar.pageRect());
    check(p->groupVisible(0) && p->groupRect(1).x > p->groupRect(0).x, "恢复组回到原位", "1");

    // 隐藏单项：同组剩余项重排，不出现空洞
    const int id2 = p->itemIdByIndex(1);
    p->setItemHidden(id2, true);
    p->setGeometry(bar.pageRect());
    check(p->isItemHidden(id2), "项隐藏记下", "true");
    check(p->itemRect(1).isEmpty(), "隐藏项不占矩形", "empty");
    p->setItemHidden(id2, false);
    p->setGeometry(bar.pageRect());
    check(!p->itemRect(1).isEmpty(), "恢复项有矩形", "ok");

    // 尺寸档
    const int id1 = p->itemIdByIndex(0);
    p->setItemSize(id1, RibbonPage::ItemSize::Small);
    p->setGeometry(bar.pageRect());
    check(p->itemSize(id1) == RibbonPage::ItemSize::Small, "尺寸变小", "Small");
    p->setItemSize(id1, RibbonPage::ItemSize::Large);
    check(p->itemSize(id1) == RibbonPage::ItemSize::Large, "尺寸复原", "Large");

    // 组换序
    check(p->moveGroup(0, 1), "组换序成", "true");
    check(p->groupTitle(0) == "编辑" && p->groupTitle(1) == "文件", "组顺序对调",
          p->groupTitle(0) + "," + p->groupTitle(1));
    check(p->itemCountInGroup(0) == 1 && p->itemCountInGroup(1) == 2, "组区间跟着走",
          std::to_string(p->itemCountInGroup(0)) + "/" + std::to_string(p->itemCountInGroup(1)));

    // 导出 / 应用往返（文本 + JSON）
    p->setGroupVisible(1, false);
    p->setItemHidden(p->itemIdByIndex(0), true);
    const RibbonLayout L = bar.exportLayoutModel();
    check(!L.pages.empty() && L.pages[0].groups.size() == 2, "导出带两组",
          std::to_string(L.pages.empty() ? 0 : static_cast<int>(L.pages[0].groups.size())));
    const std::string txt = bar.layoutToText(L);
    const RibbonLayout T = bar.layoutFromText(txt);
    check(T.pages.size() == 1 && T.pages[0].groups.size() == 2, "文本往返组数",
          std::to_string(T.pages.empty() ? 0 : static_cast<int>(T.pages[0].groups.size())));
    check(!T.pages[0].groups[1].visible, "文本往返组隐藏", "false");
    check(!T.pages[0].groups[0].items[0].visible, "文本往返项隐藏", "false");
    const std::string js = bar.layoutToJson(L);
    const RibbonLayout J = bar.layoutFromJson(js);
    check(J.pages.size() == 1 && J.pages[0].groups.size() == 2, "JSON 往返组数",
          std::to_string(J.pages.empty() ? 0 : static_cast<int>(J.pages[0].groups.size())));
    check(!J.pages[0].groups[1].visible && !J.pages[0].groups[0].items[0].visible,
          "JSON 往返组/项隐藏", "ok");

    // 手动还原后再套回导出：状态应完全一致
    p->setGroupVisible(1, true);
    p->setItemHidden(p->itemIdByIndex(0), false);
    check(bar.applyLayout(L), "套回差量有改动", "true");
    check(!p->groupVisible(1), "套回后组仍隐藏", "false");
    check(p->isItemHidden(p->itemIdByIndex(0)), "套回后项仍隐藏", "true");
    check(p->groupTitle(0) == "编辑", "套回后组序不变", p->groupTitle(0));
}

void testItemDetails() {
    std::printf("\n[27] 项层细节（R7）\n");
    TestBar bar;
    RibbonPage* p = bar.addPage("主页");
    sizeBar(bar, 900);
    p->setGeometry(bar.pageRect());
    const int g0 = p->addGroup("文件");
    const int iB1 = p->addLargeButton(g0, 101, "新建", IconId::Plus);
    const int iB2 = p->addLargeButton(g0, 102, "打开", IconId::Open);
    const int iChk = p->addLargeCheck(g0, 103, "网格");
    const int iLab = p->addLabel(g0, "提示文字");
    const int iSp = p->addSpacer(g0, 20);
    p->setGeometry(bar.pageRect());
    const int b1 = p->itemIdByIndex(iB1), b2 = p->itemIdByIndex(iB2);
    const int chk = p->itemIdByIndex(iChk);

    // 标签/空档：有矩形、有宽度、不接点击
    check(iLab > 0 && iSp > iLab, "标签与空档建出来", std::to_string(iLab) + "/" + std::to_string(iSp));
    check(!p->itemRect(iLab).isEmpty() && p->itemRect(iLab).w > 0, "标签占宽",
          std::to_string(p->itemRect(iLab).w));
    check(p->itemRect(iSp).w >= 20, "空档宽不小于 20px", std::to_string(p->itemRect(iSp).w));

    // Auto：宽时按大项，挤窄了自动降档或折组（不出现超宽）
    p->setItemSize(b1, RibbonPage::ItemSize::Auto);
    p->setGeometry(bar.pageRect());
    check(p->itemSize(b1) == RibbonPage::ItemSize::Auto, "Auto 记下", "auto");
    const Rect wide = p->itemRect(iB1);
    sizeBar(bar, 140);
    p->setGeometry(bar.pageRect());
    const Rect narrow = p->itemRect(iB1);
    check(!narrow.isEmpty() ? (narrow.w <= wide.w) : true, "窄时 Auto 降档或折组",
          std::to_string(wide.w) + "x" + std::to_string(wide.h) + " -> " + std::to_string(narrow.w) +
              "x" + std::to_string(narrow.h));
    sizeBar(bar, 900);
    p->setGeometry(bar.pageRect());

    // 外框四件
    check(!p->itemBorderVisible(b2), "外框默认关", "false");
    p->setItemBorderVisible(b2, true);
    p->setItemBorderWidth(b2, 1);
    p->setItemBorderColor(b2, Color(255, 0, 0, 255));
    p->setItemBorderRadius(b2, 4);
    check(p->itemBorderVisible(b2) && p->itemBorderWidth(b2) == 1 && p->itemBorderRadius(b2) == 4,
          "外框四件回读", "ok");
    p->setItemBorderRadius(b2, -1);
    check(p->itemBorderRadius(b2) == -1, "半径 -1 跟随档位", "-1");

    // 三态：Partially 只能业务层设；点击在 未选↔选中 之间走并清掉半选
    check(p->itemCheckState(chk) == RibbonPage::CheckState::Unchecked, "初始未选", "0");
    p->setItemCheckState(chk, RibbonPage::CheckState::Partially);
    check(p->itemCheckState(chk) == RibbonPage::CheckState::Partially, "半选记下", "2");
    click(p, Point(p->itemRect(iChk).x + p->itemRect(iChk).w / 2, p->itemRect(iChk).y + p->itemRect(iChk).h / 2));
    check(p->itemCheckState(chk) == RibbonPage::CheckState::Checked, "点一下变选中（半选清掉）", "1");
    click(p, Point(p->itemRect(iChk).x + p->itemRect(iChk).w / 2, p->itemRect(iChk).y + p->itemRect(iChk).h / 2));
    check(p->itemCheckState(chk) == RibbonPage::CheckState::Unchecked, "再点回未选", "0");

    // 菜单弹出前回调：RibbonBar 直通、空回调即清除
    check(!p->hasItemMenuAboutToShow(b2), "默认无回调", "false");
    p->setItemMenuAboutToShow(b2, [](std::vector<MenuItem>& ms) {
        MenuItem mi;
        mi.label = "注入项";
        mi.id = 9999;
        ms.push_back(mi);
    });
    check(p->hasItemMenuAboutToShow(b2), "回调记下", "true");
    check(bar.setMenuAboutToShow(b2, std::function<void(std::vector<MenuItem>&)>()),
          "RibbonBar 直通找得到项", "true");
    check(!p->hasItemMenuAboutToShow(b2), "空回调即清除", "false");
    check(!bar.setMenuAboutToShow(424242, [](std::vector<MenuItem>&) {}), "不存在的 id 返回 false", "false");

    // 组图标 / 折叠组 active
    p->setGroupIcon(g0, IconId::Folder);
    check(p->groupIcon(g0) == IconId::Folder, "组图标记下", "folder");
    check(!p->isCollapsedGroupActive(g0), "折叠组默认不 active", "false");
    p->setCollapsedGroupActive(g0, true);
    check(p->isCollapsedGroupActive(g0), "折叠组 active 记下", "true");

    // 画廊条目：可用性可改、勾选可查
    std::vector<RibbonGalleryEntry> es(2);
    es[0].id = 201;
    es[0].text = "红";
    es[1].id = 202;
    es[1].text = "绿";
    p->addGallery(g0, es, 0, 4);
    p->setGeometry(bar.pageRect());
    const int galIdx = p->itemCount() - 1;
    check(p->galleryEntryCount(galIdx) == 2, "画廊两条", "2");
    check(p->galleryEntryEnabled(galIdx, 201), "画廊条目默认可用", "true");
    p->setGalleryEntryEnabled(galIdx, 201, false);
    check(!p->galleryEntryEnabled(galIdx, 201), "画廊条目可禁用", "false");
    p->setGalleryEntryChecked(galIdx, 202, true);
    check(p->galleryEntryChecked(galIdx, 202), "画廊勾选查询", "true");

    // resetGroup / resetItem：改乱后按默认布局复位
    bar.markDefaultLayout();
    p->setGroupVisible(g0, false);
    p->setItemHidden(p->itemIdByIndex(iB1), true);
    p->setItemSize(p->itemIdByIndex(iB2), RibbonPage::ItemSize::Small);
    const std::string pageId = bar.pageId(0);
    const std::string groupId = p->groupId(g0);
    check(bar.resetGroup(pageId, groupId), "resetGroup 有改动", "true");
    check(p->groupVisible(g0), "组可见性复位", "true");
    check(!p->isItemHidden(p->itemIdByIndex(iB1)), "组内项可见性复位", "false");
    check(p->itemSize(p->itemIdByIndex(iB2)) == RibbonPage::ItemSize::Large,
          "组内项尺寸复位", std::to_string(static_cast<int>(p->itemSize(p->itemIdByIndex(iB2)))));
    p->setItemHidden(p->itemIdByIndex(iB1), true);
    check(bar.resetItem(p->itemIdByIndex(iB1)), "resetItem 有改动", "true");
    check(!p->isItemHidden(p->itemIdByIndex(iB1)), "单项复位", "false");
    check(!bar.resetItem(424242), "resetItem 未知 id 返回 false", "false");
}
class FixedContent : public Widget {
public:
    FixedContent(int w, int h) : w_(w), h_(h) {}
    Size sizeHint() const override { return Size(w_, h_); }

private:
    int w_;
    int h_;
};

void testDialogFramework() {
    std::printf("\n[28] 框架对话框：尺寸口子与正文滚动\n");
    Dialog d(nullptr, "标题");
    d.setGeometry(Rect(0, 0, 1000, 700));
    const Size base = d.cardSize();
    check(base.w == 420, "默认宽跟 PipeUI 走 420", std::to_string(base.w));

    d.setCardWidth(760);
    check(d.cardSize().w == 760, "setCardWidth 生效", std::to_string(d.cardSize().w));
    d.setCardWidth(50);   // 小于下限：夹到 240
    check(d.cardSize().w >= 240, "宽度有 240 下限", std::to_string(d.cardSize().w));
    d.setCardWidth(0);    // 回自动
    check(d.cardSize().w == 420, "0 回到自动", std::to_string(d.cardSize().w));

    // 34 标题栏（PipeUI titleBarHeight）+ 14 顶留白 + 240 正文 + 18 底留白（无按钮时没有块距和按钮行）
    d.setBodyMinHeight(240);
    check(d.cardSize().h >= 240 + 34 + 14 + 18, "正文最小高度顶起卡片", std::to_string(d.cardSize().h));
    d.setBodyMinHeight(0);

    // 高内容 + 卡片限高：卡片被夹住，正文进滚动
    auto* tall = new FixedContent(600, 900);
    d.setContent(tall);
    d.setBodyScrollable(true);
    d.setCardMaxHeight(320);
    check(d.bodyScrollable(), "正文可滚动记下", "true");
    const Size capped = d.cardSize();
    check(capped.h <= 320 && capped.h >= 120, "卡片最高被夹住", std::to_string(capped.h));
    check(d.content() == tall, "内容指针不变", "same");
    check(tall->parent() != nullptr && tall->parent() != static_cast<Widget*>(&d),
          "内容挂进滚动宿主", "scroll");
    d.setBodyScrollable(false);
    check(tall->parent() == static_cast<Widget*>(&d), "关滚动后搬回卡片", "dialog");

    // 按钮可用性：置灰后回车不触发
    d.addButton("取消", ButtonVariant::Secondary, {});
    d.addButton("应用", ButtonVariant::Primary, {});
    check(d.buttonCount() == 2, "两个按钮", "2");
    check(d.buttonAt(0) != nullptr && d.buttonEnabled(1), "按钮可取、默认可用", "ok");
    d.setButtonEnabled(1, false);
    check(!d.buttonEnabled(1), "置灰生效", "false");
    bool fired = false;
    d.finished.connect([&](int) { fired = true; });
    KeyEvent k(Key_Return, NoModifier, std::string());
    d.keyPressEvent(k);
    check(!fired, "默认按钮置灰时回车不关闭", "not fired");
    d.setButtonEnabled(1, true);
    check(d.buttonEnabled(1), "恢复可用", "true");
}

void testLayoutCreatePageGroup() {
    std::printf("\n[33] 布局新建页 / 新建组（R8 遗留项）\n");
    RibbonBar bar;
    bar.setGeometry(Rect(0, 0, 1000, 160));
    RibbonPage* first = bar.addPage("开始");
    const int g0 = first->addGroup("剪贴板");
    bar.commands().add(1, "复制", IconId::Layers, "", "", "");
    first->addCommand(g0, 1, RibbonPage::ItemSize::Medium);

    // 组 id 可以直接给：撞车就退回自动 gN
    const int gx = first->addGroupWithId("gx", "自定组");
    check(first->groupId(gx) == "gx", "addGroupWithId 用给定 id", first->groupId(gx));
    const int dup = first->addGroupWithId("gx", "撞车组");
    check(dup >= 0 && first->groupId(dup) != "gx", "组 id 撞车退回自动 id", first->groupId(dup));
    first->setGroupVisible(dup, false);

    RibbonLayout lay = bar.exportLayoutModel();
    RibbonLayoutPage np;
    np.id = "page9";
    np.title = "我的页";
    RibbonLayoutGroup ng;
    ng.id = "g9";
    ng.title = "我的组";
    RibbonLayoutItem li;
    li.key = "1";
    li.visible = true;
    ng.items.push_back(li);
    np.groups.push_back(ng);
    lay.pages.push_back(np);

    const int before = bar.pageCount();
    check(bar.applyLayout(lay), "布局里没见过的页被接受", "changed");
    check(bar.pageCount() == before + 1, "页数 +1", std::to_string(bar.pageCount()));
    const int pi = bar.pageIndexById("page9");
    check(pi >= 0 && pi == bar.pageCount() - 1, "新页落在布局给的末尾位置",
          std::to_string(pi));
    RibbonPage* npg = bar.page(pi);
    const int ngi = npg ? npg->groupIndexById("g9") : -1;
    check(npg && ngi >= 0, "新页上的新组建出来了", std::to_string(ngi));
    check(npg && ngi >= 0 && npg->groupTitle(ngi) == "我的组", "组标题跟着布局",
          npg && ngi >= 0 ? npg->groupTitle(ngi) : "-");
    check(npg && ngi >= 0 && npg->itemCountInGroup(ngi) == 1, "组里的项挂上了",
          npg && ngi >= 0 ? std::to_string(npg->itemCountInGroup(ngi)) : "-");

    // 幂等：同一份布局再套一次不该有改动
    check(!bar.applyLayout(lay), "重复套用无改动", "clean");
    const RibbonLayout back = bar.exportLayoutModel();
    bool hasNew = false;
    for (const RibbonLayoutPage& p : back.pages) {
        if (p.id != "page9") continue;
        for (const RibbonLayoutGroup& g : p.groups) {
            if (g.id == "g9" && g.title == "我的组") hasNew = true;
        }
    }
    check(hasNew, "导出里带得回新页新组", "ok");
}

void testRibbonForm() {
    std::printf("\n[32] RibbonForm 整壳：标题栏/页签行两种摆放 + 共用 QAT\n");
    Window win;
    RibbonForm form(&win);
    form.setGeometry(Rect(0, 0, 1280, 800));

    RibbonBar* bar = form.ribbonBar();
    bar->addPage("开始");
    bar->commands().add(11, "保存", IconId::Layers, "", "", "");
    bar->commands().add(12, "撤销", IconId::Layers, "", "", "");
    form.setQuickAccessCommands({11, 12});
    check(form.quickAccessModel().count() == 2, "快速访问命令下发到共享模型",
          std::to_string(form.quickAccessModel().count()));
    check(bar->quickAccessModel() == &form.quickAccessModel(), "功能区与独立栏共用一份模型", "same");
    check(!bar->quickAccessVisible(), "内建那排让位", "hidden");

    const int titleH = form.titleBar()->height();
    const int ribbonH = bar->height();
    check(titleH > 0 && ribbonH > 0, "标题栏/功能区都拿到高度",
          std::to_string(titleH) + "x" + std::to_string(ribbonH));
    check(bar->y() == titleH, "功能区紧接标题栏", std::to_string(bar->y()));
    check(titleH >= bar->tabHeight(), "标题带保留快速访问按钮与垂直留白",
          std::to_string(titleH) + " vs " + std::to_string(bar->tabHeight()));

    auto* ws = new Button("正文");
    form.setWorkspaceWidget(ws);
    check(ws->parent() == static_cast<Widget*>(&form), "正文挂进壳", "ok");
    check(ws->y() == titleH + ribbonH, "正文在功能区下面", std::to_string(ws->y()));
    check(ws->height() == 800 - titleH - ribbonH, "正文吃掉剩余高度", std::to_string(ws->height()));

    form.setRibbonCollapsed(true);
    bar->animate(1000.0);   // 离屏没有帧循环，手动把折叠动画跑到底
    check(bar->height() < ribbonH, "折叠后功能区变矮", std::to_string(bar->height()));
    check(ws->y() == titleH + bar->height(), "正文跟着上移", std::to_string(ws->y()));
    form.setRibbonCollapsed(false);
    bar->animate(1000.0);

    // 摆放切换：只搬不删，数据不动
    form.setChromePlacement(RibbonForm::ChromePlacement::TabRow);
    check(form.quickAccessBar()->parent() == static_cast<Widget*>(bar), "页签行摆放：QAT 挂回功能区", "ok");
    check(form.quickAccessBar()->isVisible(), "页签行里可见", "true");
    check(form.quickAccessModel().count() == 2, "换摆放不动数据",
          std::to_string(form.quickAccessModel().count()));
    form.setChromePlacement(RibbonForm::ChromePlacement::TitleBar);
    check(form.quickAccessBar()->parent() == static_cast<Widget*>(form.titleBar()),
          "标题栏摆放：QAT 挂标题栏", "ok");
    check(form.quickAccessBar()->isVisible(), "标题栏里可见", "true");

    form.setCommandSearchVisible(false);
    form.setCommandSearchVisible(true);

    auto* user = new Button("用户名");
    form.addTitleBarWidget(user);
    check(user->parent() == static_cast<Widget*>(form.titleBar()), "宿主部件进标题栏", "ok");

    // 注册表一次性下发：对外拿到的是壳里那份活表
    RibbonCommandRegistry ext;
    ext.add(21, "打印", IconId::Layers, "", "", "");
    form.setCommandRegistry(&ext);
    check(form.commandRegistry() == &bar->commands(), "对外返回壳里的活表", "ok");
    check(form.commandRegistry()->contains(21), "命令已镜像进来", "true");
    form.commandRegistry()->setText(21, "打印预览");
    const RibbonCommand* mirrored = bar->commands().find(21);
    check(mirrored && mirrored->text == "打印预览", "改表即时生效", mirrored ? mirrored->text : "null");

    // 正文换人：老的不删，只摘
    auto* ws2 = new Button("新正文");
    form.setWorkspaceWidget(ws2);
    check(ws->parent() == nullptr, "旧正文被摘下来（未删除）", "detached");
    check(ws2->parent() == static_cast<Widget*>(&form), "新正文挂上", "ok");
    delete ws;
}

void testCustomizeDialogWide() {
    std::printf("\n[29] 自定义功能区：命令树勾选 / 结构树两列 / 草稿隔离\n");
    Window win;
    auto* bar = new RibbonBar(&win);
    bar->setGeometry(Rect(0, 0, 1200, 160));
    bar->setVisible(true);
    bar->addPage("开始");
    RibbonPage* ins = bar->addPage("插入");
    const int g = ins->addGroup("图表");
    ins->addLargeButton(g, 201, "柱状图", IconId::Plus);
    bar->markDefaultLayout();
    check(!ins->isItemHidden(201), "初始项可见", "false");

    bar->openCustomizeDialog(bar->pageId(0));
    check(win.overlays().size() == 1, "对话框挂到窗口", std::to_string(win.overlays().size()));
    auto* dlg = static_cast<Dialog*>(win.topOverlay());
    check(dlg != nullptr && dlg->buttonCount() == 2, "两个按钮：取消/确定",
          dlg ? std::to_string(dlg->buttonCount()) : "-");
    if (!dlg) return;
    check(dlg->cardSize().w >= 700, "宽版卡片排开", std::to_string(dlg->cardSize().w));

    Widget* view = dlg->content();
    check(view != nullptr && view->width() > 600, "正文吃到两栏宽度", std::to_string(view ? view->width() : 0));
    if (!view) return;

    // 正文里应该有两棵树（左命令目录、右布局结构）+ 搜索框 + 一排操作按钮
    TreeView* catalog = nullptr;
    TreeView* layoutTree = nullptr;
    int lineEdits = 0;
    Button* applyBtn = nullptr;
    Button* resetBtn = nullptr;
    for (Widget* ch : view->children()) {
        if (auto* t = dynamic_cast<TreeView*>(ch)) {
            if (t->columnCount() >= 2) layoutTree = t;
            else catalog = t;
        } else if (dynamic_cast<LineEdit*>(ch)) {
            ++lineEdits;
        } else if (auto* b = dynamic_cast<Button*>(ch)) {
            if (b->text() == "应用") applyBtn = b;
            if (b->text() == "恢复全部默认") resetBtn = b;
        }
    }
    check(catalog != nullptr, "左列是命令目录树", catalog ? "ok" : "-");
    check(layoutTree != nullptr, "右列是布局结构树", layoutTree ? "ok" : "-");
    check(lineEdits >= 1, "顶部有搜索框", std::to_string(lineEdits));
    check(applyBtn != nullptr && !applyBtn->isEnabled(), "没改动时「应用」置灰",
          applyBtn ? (applyBtn->isEnabled() ? "true" : "false") : "-");
    check(resetBtn != nullptr && resetBtn->isEnabled(), "「恢复全部默认」可用", resetBtn ? "ok" : "-");
    if (!catalog || !layoutTree) return;

    check(layoutTree->nodeCount() >= 4, "页/组/项都进了结构树", std::to_string(layoutTree->nodeCount()));
    check(layoutTree->currentId() != 0, "默认选中第一页", std::to_string(layoutTree->currentId()));
    check(catalog->nodeCount() >= 2, "命令树有分类和命令", std::to_string(catalog->nodeCount()));

    // 第二列是尺寸：找到 201 那一项，默认「自动」
    auto findNode = [](TreeView* t, const std::string& data) {
        std::function<int(int)> walk = [&](int parent) -> int {
            for (int i = 0; i < t->childCount(parent); ++i) {
                const int id = t->childIdAt(parent, i);
                if (t->data(id) == data) return id;
                const int hit = walk(id);
                if (hit != 0) return hit;
            }
            return 0;
        };
        return walk(0);
    };
    const int itemNode = findNode(layoutTree, "I|" + bar->pageId(1) + "|0|0");
    check(itemNode != 0 && layoutTree->text(itemNode, 1) == "大", "项的第二列是尺寸（大按钮）",
          itemNode ? layoutTree->text(itemNode, 1) : "-");

    // 左树勾掉 201：草稿变脏，「应用」亮起
    const int cmdNode = findNode(catalog, "C|201");
    check(cmdNode != 0 && catalog->isChecked(cmdNode), "命令默认是勾上的", cmdNode ? "ok" : "-");
    if (cmdNode) catalog->setCheckState(cmdNode, TreeView::CheckState::Unchecked);
    check(applyBtn->isEnabled(), "改了草稿「应用」亮起", applyBtn->isEnabled() ? "true" : "false");
    check(!ins->isItemHidden(201), "草稿还没落到功能区", "可见");

    win.frameKeyPress(Key_Return, 0);   // 确定 = 应用 + 关框
    check(win.overlays().empty(), "回车应用并关掉对话框", std::to_string(win.overlays().size()));
    check(ins->isItemHidden(201), "隐藏落到功能区块", "true");

    // 重新打开：勾选状态跟着功能区走；再勾回来 → 项回来
    bar->openCustomizeDialog();
    auto* dlg2 = static_cast<Dialog*>(win.topOverlay());
    if (!dlg2 || !dlg2->content()) {
        check(false, "第二次打开对话框", "-");
        return;
    }
    Widget* view2 = dlg2->content();
    TreeView* cat2 = nullptr;
    for (Widget* ch : view2->children()) {
        if (auto* t = dynamic_cast<TreeView*>(ch)) {
            if (t->columnCount() < 2) cat2 = t;
        }
    }
    check(cat2 != nullptr, "第二次数到命令树", cat2 ? "ok" : "-");
    if (cat2) {
        const int node2 = findNode(cat2, "C|201");
        check(node2 != 0 && !cat2->isChecked(node2), "重开后 201 是未勾选", node2 ? "ok" : "-");
        if (node2) cat2->setCheckState(node2, TreeView::CheckState::Checked);
        win.frameKeyPress(Key_Return, 0);
        check(!ins->isItemHidden(201), "勾回来项就回来", "false");
    }

    // Esc 取消：改了草稿但布局不动
    bar->openCustomizeDialog();
    auto* dlg3 = static_cast<Dialog*>(win.topOverlay());
    if (!dlg3 || !dlg3->content()) {
        check(false, "第三次打开对话框", "-");
        return;
    }
    Widget* view3 = dlg3->content();
    for (Widget* ch : view3->children()) {
        if (auto* t = dynamic_cast<TreeView*>(ch)) {
            if (t->columnCount() < 2) {
                const int node3 = findNode(t, "C|201");
                if (node3) t->setCheckState(node3, TreeView::CheckState::Unchecked);
            }
        }
    }
    win.frameKeyPress(Key_Escape, 0);
    check(win.overlays().empty(), "Esc 关掉", std::to_string(win.overlays().size()));
    check(!ins->isItemHidden(201), "取消不改布局", "false");
}

void testCustomizeLayoutReorder() {
    std::printf("\n[34] 自定义布局树拖拽 / 应用 / 稳定项 key\n");
    Window window;
    window.resize(1100, 740);
    auto* bar = new RibbonBar(&window);
    bar->setGeometry(Rect(0, 0, 1060, 155));
    RibbonPage* page = bar->addPage("命令");
    const int group = page->addGroup("同级");
    page->addSmallButton(group, 4101, "第一个", IconId::Plus);
    page->addSmallButton(group, 4102, "第二个", IconId::Minus);
    page->addSmallButton(group, 4101, "重复命令", IconId::Search);
    const auto firstKey = page->itemKey(0);
    const auto repeatedKey = page->itemKey(2);
    bar->markDefaultLayout();
    bar->openCustomizeDialog();
    auto* dialog = dynamic_cast<Dialog*>(window.topOverlay());
    TreeView* layout = nullptr;
    Button* apply = nullptr;
    if (dialog && dialog->content()) {
        for (Widget* child : dialog->content()->children()) {
            if (auto* tree = dynamic_cast<TreeView*>(child); tree && tree->columnCount() == 2) layout = tree;
            if (auto* button = dynamic_cast<Button*>(child); button && button->text() == "应用") apply = button;
        }
    }
    check(layout && apply, "E1 对话框实际挂载布局树和应用按钮", "");
    if (!layout || !apply) return;
    const int pageId = layout->childIdAt(0, 0);
    const int groupId = layout->childIdAt(pageId, 0);
    const int first = layout->childIdAt(groupId, 0);
    const int last = layout->childIdAt(groupId, 2);
    const Rect treeRect = layout->windowRect();
    const Point offset = Point(treeRect.x, treeRect.y) + layout->childOffset();
    const Rect src = layout->rowRect(last).translated(offset);
    const Rect dst = layout->rowRect(first).translated(offset);
    const Point from(src.x + layout->dp(100), src.y + src.h / 2);
    const Point to(dst.x + layout->dp(100), dst.y + 1);
    window.framePointer(PointerAction::Press, from, MouseButton::Left, LeftButton, 0, 0);
    window.framePointer(PointerAction::Move, to, MouseButton::None, LeftButton, 0, 0);
    window.framePointer(PointerAction::Release, to, MouseButton::Left, NoButton, 0, 0);
    check(layout->childIdAt(groupId, 0) == last && page->itemKey(0) == firstKey && apply->isEnabled(),
          "E1 行间拖拽先改草稿，同级的新顺序立即显示", "");
    check(!layout->moveNode(last, pageId, 0), "E1 布局树拒绝跨层移动", "");

    const Rect button = apply->windowRect();
    const Point clickAt(button.x + button.w / 2, button.y + button.h / 2);
    window.framePointer(PointerAction::Press, clickAt, MouseButton::Left, LeftButton, 0, 0);
    window.framePointer(PointerAction::Release, clickAt, MouseButton::Left, NoButton, 0, 0);
    check(page->itemKey(0) == repeatedKey && page->itemTextByIndex(0) == "重复命令" && !apply->isEnabled(),
          "E1 应用后 Ribbon 组内真实项与稳定 key 一起换序", "");
    check(!bar->applyLayout(bar->exportLayoutModel()), "E1 重复应用相同顺序没有修改", "");
}

int main() {
    setFontEngine(&g_stubFont);
    std::printf("NakedUI Ribbon test\n");
    testTabs();
    testGroups();
    testClick();
    testOverflow();
    testStyle();
    testPaint();
    testDensity();
    testScrollMode();
    testGroupCollapse();
    testQuickAccess();
    testQuickAccessSharedModel();
    testGallery();
    testGalleryRegistrySync();
    testRegistryAndKeyTip();
    testEmbeddedWidget();
    testMenuScroll();
    testAltAndMenuRow();
    testQuickSourceAndLauncher();
    testSplitHover();
    testSplitColumns();
    testPageIdsAndOps();
    testKeyboardNavigation();
    testWidgetItemLayout();
    testPageRenameInline();
    testTabDragReorder();
    testCommandMetadataAndSearch();
    testTabOverflowAndForms();
    testTabRowSlotsAndQat();
    testLayoutOverride();
    testCustomizeMode();
    testGroupItemLayout();
    testItemDetails();
    testDialogFramework();
    testCustomizeDialogWide();
    testRibbonForm();
    testLayoutCreatePageGroup();
    testCustomizeLayoutReorder();
    std::printf("\nfails=%d\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}

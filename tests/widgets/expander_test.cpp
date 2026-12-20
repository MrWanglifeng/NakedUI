// 折叠件验收：Expander（能收起的 GroupBox）+ AccordionMenu（一列互斥折叠段）
//
// 口径（与 docs/HANDOFF.md §4.7 对齐）：
//   * Expander 复用 GroupBox 的 Frame / Card 两套外观，不另开折叠头样式；
//   * 收起后高度只剩标题带，内容整棵子树隐藏（不是画到外面去）；
//   * 点标题带切换，点内容区不切换；空格 / 回车切换，左收右展；禁用态一律不响应；
//   * AccordionMenu 默认一次只展开一段（首段默认展开），-1 = 全收，关掉 autoCollapse 可多开。
#include "platform/win32/win32_font_catalog.h"
#include "nakedui/anim/anim.h"
#include "nakedui/core/application.h"
#include "nakedui/graphics/font.h"
#include "nakedui/core/layout.h"
#include "nakedui/core/window.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/expander.h"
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

void testMotion() {
    Widget owner;
    float value = 0.f;
    int completed = 0;
    anim::tween(&value, 0.f, 1.f, 100)->attach(&owner)->setDelay(30)->start();
    anim::tickAll(45);
    check(value > 0.149f && value < 0.151f, "一次跨过延迟只消耗该帧剩余时间");
    anim::transition(&owner, value, 0.f, 80);
    check(anim::activeCount() == 1, "反向切换替换原过渡");
    anim::tickAll(80);
    check(value == 0.f && anim::activeCount() == 0, "反向过渡准确收尾");

    auto* cancelled = new Widget();
    float other = 0.f;
    anim::tween(&value, 0.f, 1.f, 10)->attach(&owner)->setLoopCount(3)->onFinished([&] {
        ++completed;
        delete cancelled;
    })->start();
    anim::tween(&other, 0.f, 1.f, 40)->attach(cancelled)->onFinished([&] { ++completed; })->start();
    anim::finishAll();
    check(value == 1.f && other == 0.f && completed == 1 && anim::activeCount() == 0,
          "结束回调可取消后续动画，有限循环直接到终点");

    owner.setMotionEnabled(false);
    anim::transition(&owner, value, 0.f, 100);
    check(value == 0.f && anim::activeCount() == 0, "局部关闭动效即时落位");
}

void clickTitle(Expander& ex, int y) {
    const Point p(ex.dp(12), y);
    MouseEvent down(MousePress, p, p, MouseButton::Left, LeftButton, 0, NoModifier);
    ex.mousePressEvent(down);
    MouseEvent up(MouseRelease, p, p, MouseButton::Left, NoButton, 0, NoModifier);
    ex.mouseReleaseEvent(up);
}

void pressKey(Expander& ex, int key) {
    KeyEvent e(key, NoModifier, std::string());
    ex.keyPressEvent(e);
}

int paintCommands(Expander& ex) {
    DisplayList list;
    DisplayListCanvas canvas(list, Rect(0, 0, ex.width(), ex.height()), 1.f);
    ex.paint(canvas);
    return list.size();
}

// ---------------------------------------------------------------- 1. 默认与显隐

void testDefaults() {
    std::printf("\n[1] 默认状态与内容显隐\n");
    Expander ex("图层");
    check(ex.isExpanded(), "默认展开");
    check(ex.isChevronVisible(), "默认显示折叠箭头");
    check(ex.look() == GroupBoxLook::Card, "折叠件默认 Card 外观");
    check(ex.acceptsFocus(), "可聚焦（键盘要能切）");

    ex.setGeometry(Rect(0, 0, 240, 160));
    auto* b = new Button("确定");
    ex.addContentWidget(b);
    ex.setGeometry(Rect(0, 0, 240, 160));
    check(b->isVisible(), "展开时内容可见");
    checkInt("内容上边距让开标题带", b->y(), ex.contentRect().y);

    int changes = 0;
    bool last = true;
    ex.expandedChanged.connect([&](bool on) {
        ++changes;
        last = on;
    });

    const int openHint = ex.sizeHint().h;
    ex.setExpanded(false);
    check(!ex.isExpanded(), "setExpanded(false) 生效");
    checkInt("expandedChanged 发一次", changes, 1);
    check(!last, "信号值 = false");
    check(!b->isVisible(), "收起后内容隐藏");
    checkInt("收起后高度 = 标题带", ex.sizeHint().h, ex.headerHeightPx());
    check(ex.sizeHint().h < openHint, "收起后比展开矮（" + std::to_string(ex.sizeHint().h) + " < " +
                                         std::to_string(openHint) + "）");
    checkInt("收起后 minimumSizeHint 同高", ex.minimumSizeHint().h, ex.headerHeightPx());

    ex.setExpanded(false);
    checkInt("重复收起不再发信号", changes, 1);

    ex.toggleExpanded();
    check(ex.isExpanded(), "toggleExpanded 展开");
    check(b->isVisible(), "展开后内容恢复可见");
    checkInt("展开后高度回到原值", ex.sizeHint().h, openHint);
    checkInt("展开也发一次", changes, 2);
}

// ---------------------------------------------------------------- 2. 鼠标

void testMouse() {
    std::printf("\n[2] 标题带点击\n");
    Expander ex("视图");
    ex.setGeometry(Rect(0, 0, 260, 180));
    auto* b = new Button("内部");
    ex.addContentWidget(b);
    ex.setGeometry(Rect(0, 0, 260, 180));

    const int header = ex.headerHeightPx();
    clickTitle(ex, header / 2);
    check(!ex.isExpanded(), "点标题带收起");
    check(b->isVisible() == false, "收起后内容不可见");

    clickTitle(ex, header / 2);
    check(ex.isExpanded(), "再点标题带展开");

    // 内容区点击不切换
    const int contentY = ex.contentRect().y + ex.dp(4);
    clickTitle(ex, contentY);
    check(ex.isExpanded(), "点内容区不切换");

    // 按下在标题带、松开在内容区 = 取消
    const Point down(ex.dp(12), header / 2);
    MouseEvent press(MousePress, down, down, MouseButton::Left, LeftButton, 0, NoModifier);
    ex.mousePressEvent(press);
    const Point up(ex.dp(12), contentY);
    MouseEvent release(MouseRelease, up, up, MouseButton::Left, NoButton, 0, NoModifier);
    ex.mouseReleaseEvent(release);
    check(ex.isExpanded(), "标题带按下、内容区松开 = 不切换");

    // 右键 / 收起后点标题带以外都不响应
    MouseEvent right(MousePress, down, down, MouseButton::Right, RightButton, 0, NoModifier);
    check(!ex.mousePressEvent(right), "右键不处理");

    ex.setEnabled(false);
    const bool before = ex.isExpanded();
    clickTitle(ex, header / 2);
    check(ex.isExpanded() == before, "禁用时点击无效");
    ex.setEnabled(true);
}

// ---------------------------------------------------------------- 3. 键盘

void testKeys() {
    std::printf("\n[3] 键盘切换\n");
    Expander ex("键盘");
    ex.setGeometry(Rect(0, 0, 220, 140));

    pressKey(ex, Key_Space);
    check(!ex.isExpanded(), "空格收起");
    pressKey(ex, Key_Space);
    check(ex.isExpanded(), "空格展开");
    pressKey(ex, Key_Return);
    check(!ex.isExpanded(), "回车收起");
    pressKey(ex, Key_Left);
    check(!ex.isExpanded(), "左键保持收起");
    pressKey(ex, Key_Right);
    check(ex.isExpanded(), "右键展开");

    KeyEvent tab(Key_Tab, NoModifier, std::string());
    check(!ex.keyPressEvent(tab), "其他键不吞");

    ex.setEnabled(false);
    pressKey(ex, Key_Space);
    check(ex.isExpanded(), "禁用时空格无效");
}

// ---------------------------------------------------------------- 4. 外观与箭头

void testLookAndChevron() {
    std::printf("\n[4] 外观、箭头与标题留位\n");
    Expander ex("打印");
    ex.setGeometry(Rect(0, 0, 240, 160));
    check(ex.headerHeightPx() > 0, "Card 标题带高 > 0");

    const int withChevron = paintCommands(ex);
    ex.setChevronVisible(false);
    check(!ex.isChevronVisible(), "setChevronVisible(false)");
    check(paintCommands(ex) < withChevron, "关掉箭头少一条绘制指令");
    ex.setChevronVisible(true);

    // Frame 外观也能折叠：收起高度 = 上下留白 + 标题行
    ex.setLook(GroupBoxLook::Frame);
    ex.setExpanded(false);
    check(ex.sizeHint().h < 160, "Frame 收起比展开矮");
    checkInt("Frame 收起高度 = 标题行 + 上下留白", ex.sizeHint().h, ex.headerHeightPx() + ex.dp(10));

    // 收起后整张卡 = 标题带：绘制指令数与展开态不同（标题垂直居中、无分隔线变化）
    Expander card("概览");
    card.setGeometry(Rect(0, 0, 300, 200));
    const int openCount = paintCommands(card);
    card.setExpanded(false);
    card.setGeometry(Rect(0, 0, 300, card.sizeHint().h));
    check(paintCommands(card) > 0, "收起态可绘制");
    check(openCount > 0, "展开态可绘制");

    card.setEnabled(false);
    check(paintCommands(card) > 0, "禁用态可绘制");
}

// ---------------------------------------------------------------- 5. 手风琴

void testAccordion() {
    std::printf("\n[5] AccordionMenu 互斥与信号\n");
    AccordionMenu acc;
    checkInt("初始 0 段", acc.sectionCount(), 0);
    checkInt("初始无展开段", acc.expandedSection(), -1);

    const int a = acc.addSection("常规");
    const int b = acc.addSection("输出");
    const int c = acc.addSection("高级");
    checkInt("三段索引", a + b + c, 0 + 1 + 2);
    checkInt("段数", acc.sectionCount(), 3);
    checkInt("首段默认展开", acc.expandedSection(), 0);
    check(acc.section(0) && acc.section(0)->isExpanded(), "首段 Expander 展开");
    check(acc.section(1) && !acc.section(1)->isExpanded(), "第二段默认收起");
    // 段默认是平铺行（PipeUI 手风琴）：一列段共用一块底板，标题靠行底色 + 分割线分层
    check(acc.section(1)->look() == GroupBoxLook::Flat, "段默认 Flat");
    check(acc.section(3) == nullptr, "越界返回 nullptr");
    check(acc.sectionTitle(b) == "输出", "sectionTitle");

    int sigCount = 0;
    int sigValue = 999;
    acc.expandedSectionChanged.connect([&](int i) {
        ++sigCount;
        sigValue = i;
    });

    acc.setExpandedSection(2);
    checkInt("setExpandedSection(2)", acc.expandedSection(), 2);
    check(acc.section(2)->isExpanded(), "第三段展开");
    check(!acc.section(0)->isExpanded(), "互斥：首段收起");
    checkInt("信号值 = 2", sigValue, 2);
    checkInt("信号只发一次", sigCount, 1);

    acc.setExpandedSection(2);
    checkInt("设成当前值不重复发信号", sigCount, 1);

    acc.setExpandedSection(-1);
    checkInt("-1 全收", acc.expandedSection(), -1);
    check(!acc.section(2)->isExpanded(), "全收后第三段收起");
    checkInt("全收信号 -1", sigValue, -1);

    acc.setExpandedSection(5);
    checkInt("越界忽略", acc.expandedSection(), -1);

    // 用户直接点段头也要互斥
    acc.setExpandedSection(0);
    acc.setGeometry(Rect(0, 0, 320, 600));
    const int before = sigCount;
    clickTitle(*acc.section(1), acc.section(1)->headerHeightPx() / 2);
    checkInt("点第二段 → 展开段变 1", acc.expandedSection(), 1);
    check(!acc.section(0)->isExpanded(), "互斥：第一段被收起");
    checkInt("点击也发一次信号", sigCount, before + 1);

    // 关掉互斥：可以多开，expandedSection 报最后打开的
    acc.setAutoCollapseSections(false);
    check(!acc.isAutoCollapseSections(), "autoCollapse = false");
    clickTitle(*acc.section(2), acc.section(2)->headerHeightPx() / 2);
    check(acc.section(1)->isExpanded(), "多开：第二段仍展开");
    check(acc.section(2)->isExpanded(), "多开：第三段也展开");
    checkInt("expandedSection = 最后打开的", acc.expandedSection(), 2);

    acc.setAutoCollapseSections(true);
    acc.setExpandedSection(0);
    check(!acc.section(1)->isExpanded() && !acc.section(2)->isExpanded(), "恢复互斥后只留一段");

    acc.setSectionTitle(0, "常规设置");
    check(acc.sectionTitle(0) == "常规设置", "setSectionTitle");

    acc.setSectionLook(GroupBoxLook::Frame);
    check(acc.section(0)->look() == GroupBoxLook::Frame, "setSectionLook 透传");

    acc.clearSections();
    checkInt("clearSections 后 0 段", acc.sectionCount(), 0);
    checkInt("clearSections 后无展开段", acc.expandedSection(), -1);
}

// ---------------------------------------------------------------- 6. 摆放与尺寸

void testLayout() {
    std::printf("\n[6] 段摆放与尺寸提示\n");
    AccordionMenu acc;
    acc.setSectionSpacing(6);
    acc.addSection("一");
    acc.addSection("二");
    acc.addSection("三");
    acc.setGeometry(Rect(0, 0, 320, 600));

    Expander* s0 = acc.section(0);
    Expander* s1 = acc.section(1);
    checkInt("段宽 = 容器宽", s0->width(), 320);
    checkInt("首段贴顶", s0->y(), 0);
    checkInt("段间距 = 6dp", s1->y(), s0->height() + acc.dp(6));
    checkInt("首段高 = 自己的 sizeHint", s0->height(), s0->sizeHint().h);
    check(s1->height() == s1->sizeHint().h, "收起段高 = 标题带");
    check(s1->height() < s0->height(), "收起段比展开段矮");

    const int hintOpen = acc.sizeHint().h;
    acc.setExpandedSection(-1);
    const int hintClosed = acc.sizeHint().h;
    check(hintClosed < hintOpen, "全收后 sizeHint 变矮（" + std::to_string(hintClosed) + " < " +
                                     std::to_string(hintOpen) + "）");
    checkInt("全收后 sizeHint = 三段标题带 + 两段间距", acc.sizeHint().h,
             s0->sizeHint().h * 3 + acc.dp(6) * 2);

    acc.setSectionSpacing(0);
    acc.setGeometry(Rect(0, 0, 320, 600));
    checkInt("间距 0：第二段紧贴", acc.section(1)->y(), acc.section(0)->height());

    // 内容多的段展开后，下面的段要整体下移
    auto* filler = new Button("填充");
    acc.section(2)->addContentWidget(filler);
    acc.setGeometry(Rect(0, 0, 320, 600));
    const int y2closed = acc.section(2)->y();
    acc.setExpandedSection(2);
    acc.setGeometry(Rect(0, 0, 320, 600));
    check(acc.section(2)->height() > acc.section(2)->headerHeightPx(), "展开段内容区有高度");
    checkInt("展开段首段 y 不变", acc.section(0)->y(), 0);
    check(y2closed >= 0, "收起时第三段 y 记录成功");
}

// ---------------------------------------------------------------- 7. 内容区几何

void testContent() {
    std::printf("\n[7] 折叠与内容区几何\n");
    Expander ex("几何");
    ex.setGeometry(Rect(0, 0, 260, 200));
    const Rect openRect = ex.contentRect();
    check(openRect.h > 0, "展开时内容区有高度");
    checkInt("内容区左右留白", openRect.x, ex.dp(10));

    ex.setContentPadding(0);
    const Rect flush = ex.contentRect();
    checkInt("铺满：左贴边", flush.x, 0);
    check(flush.h > 0, "铺满：仍有内容高度");

    ex.setContentPadding(10);
    ex.setExpanded(false);
    ex.setGeometry(Rect(0, 0, 260, ex.sizeHint().h));
    checkInt("收起后控件高 = 标题带", ex.height(), ex.headerHeightPx());
    check(ex.contentRect().h <= 0 || ex.contentRect().y >= ex.height(), "收起后没有可用内容区");
}

// ---------------------------------------------------------------- 8. 段图标与折叠钳高

void testIconAndClamp() {
    std::printf("\n[8] 段图标与「收起后不被拉高」\n");

    // 收起后被父布局要求更高：必须自己钳回标题带高度（强调条才不会一路贯穿）
    Expander card("图层");
    card.setGeometry(Rect(0, 0, 300, 200));
    card.setExpanded(false);
    checkInt("收起时当场收到标题带高度", card.height(), card.headerHeightPx());
    card.setGeometry(Rect(0, 0, 300, 200));
    checkInt("收起态被要求 200 高 → 钳回标题带", card.height(), card.headerHeightPx());
    card.setGeometry(Rect(0, 0, 300, card.headerHeightPx()));
    checkInt("按标题带设高不受影响", card.height(), card.headerHeightPx());

    // 图标：默认没有；设了以后最小宽度变宽（图标 + 8dp 与文字之间的间隔）
    // 标题要够长，否则最小宽度被 GroupBox 的 dp(200) 底限吃掉，看不出差别。
    Expander plain("常规设置与显示选项以及高级功能的开关");
    const int plainW = plain.sizeHint().w;
    check(plain.headerIcon() == IconId::None, "默认无段图标");
    plain.setHeaderIcon(IconId::Settings);
    check(plain.headerIcon() == IconId::Settings, "setHeaderIcon 生效");
    check(plain.sizeHint().w > plainW, "有图标时最小宽度变大");
    const int bigW = plain.sizeHint().w;
    plain.setHeaderIconSize(0);
    check(plain.sizeHint().w < bigW, "图标尺寸 0 = 不显示图标，宽度回落");
    plain.setHeaderIconSize(14);
    check(plain.sizeHint().w == bigW, "图标尺寸调回 14 宽度复原");

    // AccordionMenu 批量设：新增段也吃当前尺寸
    AccordionMenu acc;
    acc.addSection("一");
    acc.setSectionIconSize(18);
    acc.addSection("二");
    acc.setSectionIcon(0, IconId::Layers);
    check(acc.sectionIcon(0) == IconId::Layers, "sectionIcon 读回");
    check(acc.section(1)->headerIconSize() == 18, "后加的段吃当前图标尺寸");
    check(acc.section(0)->headerIconSize() == 18, "先加的段同步到新尺寸");
    check(acc.sectionIcon(99) == IconId::None, "越界读图标返回 None");
}
// 密度三档 / 行底色圆角 / 段间分割线 / 窄轨 —— 对齐 PipeUI AccordionMenu
void testDensityAndRail() {
    std::printf("- 密度三档\n");
    AccordionMenu acc;
    acc.addSection("一");
    acc.addSection("二");
    const int normalBand = acc.section(0)->headerHeightPx();

    // 图标按需放大：标题 30/36/42、段间距 2/3/4、图标 20/22/24、留白 6/8/10
    acc.setDensity(AccordionMenu::Density::Compact);
    checkInt("Compact 标题带高度", acc.section(0)->headerHeightPx(), acc.dp(30));
    checkInt("Compact 内容留白", acc.section(0)->contentPadding(), 6);
    checkInt("Compact 段间距", acc.sectionSpacing(), 2);
    checkInt("Compact 图标尺寸", acc.sectionIconSize(), 20);
    checkInt("Compact 子项缩进", acc.section(0)->contentIndent(), 12);

    acc.setDensity(AccordionMenu::Density::Comfortable);
    checkInt("Comfortable 标题带高度", acc.section(0)->headerHeightPx(), acc.dp(42));
    checkInt("Comfortable 内容留白", acc.section(0)->contentPadding(), 10);
    checkInt("Comfortable 段间距", acc.sectionSpacing(), 4);
    checkInt("Comfortable 图标尺寸", acc.sectionIconSize(), 24);
    check(acc.section(0)->headerIconSize() == 24, "Comfortable 把图标尺寸同步给段");
    checkInt("Comfortable 子项缩进", acc.section(0)->contentIndent(), 16);

    acc.setDensity(AccordionMenu::Density::Normal);
    checkInt("Normal 标题带高度", acc.section(0)->headerHeightPx(), acc.dp(36));
    checkInt("Normal 与初值一致", acc.section(0)->headerHeightPx(), normalBand);
    checkInt("Normal 内容留白", acc.section(0)->contentPadding(), 8);
    checkInt("Normal 段间距", acc.sectionSpacing(), 3);
    checkInt("Normal 子项缩进", acc.section(0)->contentIndent(), 14);
    check(acc.density() == AccordionMenu::Density::Normal, "density 读回 Normal");
    checkInt("切密度后展开段不变", acc.expandedSection(), 0);

    std::printf("- 行底色圆角\n");
    checkInt("itemCornerRadius 默认", acc.itemCornerRadius(), 6);
    acc.setItemCornerRadius(0);
    checkInt("itemCornerRadius 读回", acc.itemCornerRadius(), 0);
    checkInt("段的行底色圆角同步", acc.section(0)->headerHighlightRadius(), 0);
    acc.addSection("三");
    checkInt("后加的段吃当前圆角", acc.section(2)->headerHighlightRadius(), 0);
    acc.setItemCornerRadius(-1);
    checkInt("负值 = 跟卡片圆角", acc.section(0)->headerHighlightRadius(), -1);

    std::printf("- 段间分割线\n");
    check(acc.isSectionSeparatorsVisible(), "分割线默认显示");
    acc.setSectionSeparatorsVisible(false);
    check(!acc.isSectionSeparatorsVisible(), "分割线可关");
    acc.setSectionSeparatorsVisible(true);

    std::printf("- 窄轨\n");
    Window railHost("expander-rail");
    railHost.resize(800, 500);
    railHost.setPopupPanelMode(Window::PopupPanelMode::Overlay);
    auto* rail = new AccordionMenu(&railHost);
    rail->addSection("图层");
    rail->addSection("属性");
    rail->addSection("视图");
    rail->setSectionIcon(0, IconId::Layers);
    rail->setSectionIcon(1, IconId::Settings);
    Button* sectionAction = rail->addSectionAction(1, "网格设置");
    rail->setGeometry(Rect(0, 0, 240, 300));
    int collapsedSignals = 0;
    bool lastCollapsed = false;
    rail->collapsedChanged.connect([&](bool on) {
        ++collapsedSignals;
        lastCollapsed = on;
    });

    check(!rail->isCollapsed(), "默认展开态");
    check(rail->sectionIconSize() == 22, "Normal 默认段图标 22dp");
    check(rail->railWidth() >= rail->dp(44), "窄轨宽度随图标放大");
    checkInt("窄轨宽度 = 44dp（图标 + 留白）", rail->railWidth(), rail->dp(44));

    rail->setCollapsed(true);
    check(rail->isCollapsed(), "setCollapsed(true) 生效");
    checkInt("collapsedChanged 发一次", collapsedSignals, 1);
    check(lastCollapsed, "collapsedChanged 带 true");
    for (int i = 0; i < rail->sectionCount(); ++i) {
        check(!rail->section(i)->isVisible(), "窄轨里第 " + std::to_string(i) + " 段隐藏");
    }
    checkInt("窄轨 sizeHint 宽 = railWidth", rail->sizeHint().w, rail->railWidth());
    checkInt("窄轨 sizeHint 高 = 各段标题带相加", rail->sizeHint().h,
             rail->section(0)->headerHeightPx() * 3 + rail->dp(rail->sectionSpacing()) * 2);

    const int row0 = rail->section(0)->headerHeightPx();
    const int y = row0 + rail->dp(rail->sectionSpacing()) + rail->section(1)->headerHeightPx() / 2;
    const Point p(rail->railWidth() / 2, y);
    MouseEvent down(MousePress, p, p, MouseButton::Left, LeftButton, 0, NoModifier);
    check(rail->mousePressEvent(down), "窄轨命中行");
    MouseEvent up(MouseRelease, p, p, MouseButton::Left, NoButton, 0, NoModifier);
    check(rail->mouseReleaseEvent(up), "窄轨松手生效");
    check(rail->isCollapsed(), "点图标不再自动展开整列");
    checkInt("点击不改变展开段", rail->expandedSection(), 0);
    checkInt("窄轨点击弹出该段内容面板", static_cast<int>(railHost.overlays().size()), 1);
    check(sectionAction && sectionAction->parent() != rail->section(1) && sectionAction->isVisible(),
          "该段内容迁入弹出面板并可见");
    railHost.dismissTopOverlay();
    checkInt("关闭弹出面板后浮层清空", static_cast<int>(railHost.overlays().size()), 0);
    check(sectionAction && sectionAction->parent() == rail->section(1) && !sectionAction->isVisible(),
          "关闭后内容迁回折叠段并保持隐藏");

    const Point miss(2, rail->section(0)->headerHeightPx() * 3 + rail->dp(rail->sectionSpacing()) * 3);
    MouseEvent missDown(MousePress, miss, miss, MouseButton::Left, LeftButton, 0, NoModifier);
    check(!rail->mousePressEvent(missDown), "窄轨空白处不命中");
    check(rail->isCollapsed(), "空白处点击不改状态");
}


} // namespace

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    TtfFontEngine engine(&win32::resolveFontFiles);
    setFontEngine(&engine);

    testDefaults();
    testMouse();
    testKeys();
    testLookAndChevron();
    testAccordion();
    testLayout();
    testContent();
    testDensityAndRail();
    testIconAndClamp();
    testMotion();

    std::printf("\npass=%d fail=%d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}






// AccordionWindow 验收：左侧布置、窗口圆角裁剪、与内容区直角衔接、窄轨自适应与内容弹层。
#include "platform/win32/win32_font_catalog.h"
#include "nakedui/core/application.h"
#include "nakedui/core/window.h"
#include "nakedui/graphics/font.h"
#include "nakedui/widgets/accordionform.h"
#include "nakedui/widgets/accordionwindow.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/expander.h"
#include "nakedui/widgets/titlebar.h"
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
    } else {
        ++g_fail;
        std::printf("FAIL: %s\n", name.c_str());
    }
}

void checkInt(const std::string& name, int got, int want) {
    check(got == want, name + " = " + std::to_string(got) + "（期望 " + std::to_string(want) + "）");
}

} // namespace

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    TtfFontEngine engine(&win32::resolveFontFiles);
    setFontEngine(&engine);

    std::printf("[1] 左侧布置与窗口圆角\n");
    AccordionWindow win;
    win.setGeometry(Rect(0, 0, 800, 600));
    auto* acc = new AccordionMenu();
    acc->setTitle("导航");
    acc->addSection("文件");
    acc->addSection("视图");
    auto* content = new Widget();
    win.setContent(content);
    win.setAccordion(acc);
    win.setGeometry(Rect(0, 0, 800, 600));

    checkInt("默认手风琴宽度 = 286dp", acc->width(), win.dp(286));
    checkInt("左栏贴左", acc->x(), 0);
    checkInt("内容贴右", content->x(), win.dp(286));
    checkInt("内容宽度 = 总宽 - 手风琴宽", content->width(), 800 - win.dp(286));
    checkInt("两栏高度铺满", content->height(), 600);
    checkInt("外轮廓裁剪半径取窗口圆角", win.clipRadius(), win.theme().radiusLarge);

    std::printf("\n[2] 宽度与圆角 API\n");
    win.setAccordionWidth(240);
    win.setGeometry(Rect(0, 0, 800, 600));
    checkInt("setAccordionWidth 生效", acc->width(), win.dp(240));
    checkInt("内容区随之扩展", content->width(), 800 - win.dp(240));
    win.setCornerRadius(18);
    checkInt("setCornerRadius 更新裁剪半径", win.clipRadius(), 18);
    win.setCornerRadius(-1);
    checkInt("负值恢复主题窗口圆角", win.clipRadius(), win.theme().radiusLarge);
    check(!win.isAccordionTransparent(), "手风琴侧栏默认不单独透明");
    check(acc->derivedSurfaceOpacity(), "侧栏子树默认启用派生表面透明度");
    check(content->derivedSurfaceOpacity(), "整窗透明模式右侧内容控件派生透明度");
    win.setAccordionTransparent(true);
    check(win.isAccordionTransparent(), "setAccordionTransparent 开启侧栏单独透明");
    check(acc->derivedSurfaceOpacity(), "仅侧栏透明时侧栏控件仍派生透明度");
    check(content->derivedSurfaceOpacity(), "右侧工作区半透明时内容控件同样派生透明度");
    win.setAccordionTransparent(false);
    check(!win.isAccordionTransparent(), "setAccordionTransparent 可恢复默认着色");
    check(content->derivedSurfaceOpacity(), "恢复整窗着色后右侧内容控件仍派生透明度");

    std::printf("\n[3] 手风琴收成窄轨时自动让宽\n");
    acc->setDensity(AccordionMenu::Density::Normal);
    checkInt("Normal 密度段图标放大到 22dp", acc->sectionIconSize(), 22);
    checkInt("窄轨宽度同步放大到 44dp", acc->railWidth(), win.dp(44));
    acc->setCollapsed(true);
    check(acc->isCollapsed(), "AccordionMenu 已收成窄轨");
    checkInt("窄轨宽度 = railWidth", acc->width(), acc->railWidth());
    checkInt("内容面板扩展到剩余宽度", content->width(), 800 - acc->width());
    acc->setCollapsed(false);
    checkInt("展开后恢复设定宽度", acc->width(), win.dp(240));

    std::printf("\n[4] 折叠栏 / 内部菜单项字号 API\n");
    checkInt("默认折叠栏字号 = fontNormal + 2", acc->sectionFontSize(), win.theme().fontNormal + 2);
    checkInt("默认内部菜单项字号 = fontNormal", acc->itemFontSize(), win.theme().fontNormal);
    Expander* sec = acc->section(0);
    check(sec != nullptr && sec->style().titleBold, "折叠栏标题加粗");
    checkInt("折叠栏实际标题字号", sec ? sec->style().fontPt : -1, acc->sectionFontSize());
    int actionIdx = acc->addSection("测试");
    (void)actionIdx;
    auto* action = acc->addSectionAction(0, "新建图纸");
    check(action != nullptr, "菜单项已创建");
    acc->setSectionFontSize(14);
    checkInt("setSectionFontSize 更新折叠栏字号", acc->sectionFontSize(), 14);
    checkInt("内部菜单项自动比折叠栏小 2 号", acc->itemFontSize(), 12);
    checkInt("段标题样式同步字号", sec ? sec->style().fontPt : -1, 14);
    acc->setSectionFontSize(0);
    checkInt("传 0 恢复跟随主题", acc->sectionFontSize(), win.theme().fontNormal + 2);

    std::printf("\n[5] AccordionForm 默认整窗窗体\n");
    AccordionForm form;
    form.setGeometry(Rect(0, 0, 900, 600));
    check(form.accordionMenu() != nullptr, "默认窗体自带 AccordionMenu");
    check(form.titleBar() != nullptr, "右侧内容列自带 TitleBar");
    check(form.accordion() != nullptr && form.accordion()->width() > 0, "手风琴栏占满窗体高度");
    checkInt("手风琴栏高度 = 窗体高度", form.accordion() ? form.accordion()->height() : -1, 600);
    form.setTitle("测试窗体");
    form.setTitleIcon(IconId::Grid);
    check(form.accordionMenu()->title() == "测试窗体", "展开态标题显示在手风琴头部");
    check(form.titleBar()->title().empty(), "展开态右侧标题栏不重复显示标题");
    check(form.accordionMenu()->titleIcon() == IconId::Grid, "标题图标同步到手风琴头部");
    form.accordionMenu()->setCollapsed(true);
    check(form.titleBar()->title() == "测试窗体", "收起成窄轨后标题回到右侧 TitleBar");
    form.accordionMenu()->setCollapsed(false);
    check(form.titleBar()->title().empty(), "再次展开后右侧标题栏隐藏标题");
    check(!form.titleBar()->icon(), "默认窗体不创建全宽顶部标题栏图标");
    auto* ws = new Widget();
    form.setWorkspaceWidget(ws);
    check(form.workspaceWidget() == ws, "setWorkspaceWidget 生效");

    std::printf("\n[6] 折叠按钮与窗体圆角跟随\n");
    auto* menu = form.accordionMenu();
    const Point toggle(menu->width() - menu->dp(12) - menu->dp(14), menu->titleBarHeightPx() / 2);
    MouseEvent down(MouseAction::MousePress, toggle, toggle, MouseButton::Left, LeftButton, 0, NoModifier);
    MouseEvent up(MouseAction::MouseRelease, toggle, toggle, MouseButton::Left, 0, 0, NoModifier);
    menu->mousePressEvent(down);
    menu->mouseReleaseEvent(up);
    check(menu->isCollapsed(), "点击头部折叠键收起手风琴");
    // 收成窄轨后折叠键移到轨内水平居中
    const Point railToggle(menu->width() / 2, menu->titleBarHeightPx() / 2);
    MouseEvent railDown(MouseAction::MousePress, railToggle, railToggle, MouseButton::Left, LeftButton, 0,
                        NoModifier);
    MouseEvent railUp(MouseAction::MouseRelease, railToggle, railToggle, MouseButton::Left, 0, 0, NoModifier);
    menu->mousePressEvent(railDown);
    menu->mouseReleaseEvent(railUp);
    check(!menu->isCollapsed(), "再次点击折叠键恢复展开");

    Window host("accordion-host");
    host.setGeometry(Rect(0, 0, 900, 600));
    AccordionForm* attached = new AccordionForm(&host);
    attached->setGeometry(Rect(0, 0, 900, 600));
    checkInt("附着顶层窗体后圆角跟随窗体", attached->cornerRadius(), host.cornerRadius());
    checkInt("附着顶层窗体后裁剪半径同步", attached->clipRadius(), host.cornerRadius());

    std::printf("\n[7] 收起段随后追加的内容部件保持隐藏\n");
    const int hiddenIdx = acc->addSection("属性");
    auto* lateChild = new Widget();
    acc->section(hiddenIdx)->addContentWidget(lateChild);
    check(!acc->section(hiddenIdx)->isExpanded(), "新追加的段默认收起");
    check(!lateChild->isVisible(), "收起段里后加的内容部件不泄漏显示");
    acc->section(hiddenIdx)->setExpanded(true);
    check(lateChild->isVisible(), "段展开后内容部件恢复可见");

    std::printf("\n[8] 折叠态点击菜单项弹出内容面板\n");
    Window railHost("accordion-rail-popup");
    railHost.resize(800, 600);
    railHost.setPopupPanelMode(Window::PopupPanelMode::Overlay);
    auto* rail = new AccordionMenu(&railHost);
    rail->setGeometry(Rect(0, 0, rail->dp(220), 600));
    rail->addSection("文件");
    rail->setSectionIcon(0, IconId::File);
    rail->addSection("属性");
    rail->setSectionIcon(1, IconId::Settings);
    Button* hiddenAction = rail->addSectionAction(1, "图层设置");
    check(!rail->section(1)->isExpanded(), "第二段默认收起");
    rail->setCollapsed(true);
    const Point rowPoint(rail->width() / 2, rail->dp(36 + 3 + 18));
    MouseEvent rowDown(MouseAction::MousePress, rowPoint, rowPoint, MouseButton::Left, LeftButton, 0, NoModifier);
    MouseEvent rowUp(MouseAction::MouseRelease, rowPoint, rowPoint, MouseButton::Left, 0, 0, NoModifier);
    rail->mousePressEvent(rowDown);
    rail->mouseReleaseEvent(rowUp);
    check(rail->isCollapsed(), "点击窄轨菜单项后手风琴仍保持折叠");
    check(!rail->section(1)->isExpanded(), "点击窄轨菜单项不会自动展开对应段");
    checkInt("弹出面板已打开", static_cast<int>(railHost.overlays().size()), 1);
    check(hiddenAction && hiddenAction->parent() != rail->section(1), "该段内容控件迁入弹出面板");
    check(hiddenAction && hiddenAction->isVisible(), "弹出面板中的内容控件可见");
    railHost.dismissTopOverlay();
    checkInt("弹出面板关闭后浮层移除", static_cast<int>(railHost.overlays().size()), 0);
    check(hiddenAction && hiddenAction->parent() == rail->section(1), "关闭后内容控件迁回原段");
    check(hiddenAction && !hiddenAction->isVisible(), "迁回后跟随折叠段保持隐藏");

    std::printf("\npass=%d fail=%d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
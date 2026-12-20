// NakedUI - 手风琴窗体（默认整窗形态，对齐 PipeUI 的手风琴外壳）
//
// 与 AccordionWindow 的关系：
//   · AccordionWindow 是两栏容器：手风琴面板 + 内容面板，谁都能直接用；
//   · AccordionForm 是库内默认窗体：整块铺满窗口，不再套全宽顶部标题栏。
//     手风琴栏从窗口顶一直通到底，带走自己的头部（标识图标 + 标题 + 收起键）；
//     右侧内容列在顶部放一条同级 TitleBar（承载窗口控制键与宿主插槽），
//     展开时标题归手风琴头部展示，收起成窄轨后自动回到右侧 TitleBar。
//
// 用法：
//     auto* form = new AccordionForm;
//     form->setTitle("Pipe Manage");
//     form->setWorkspaceWidget(workspace);
//     win->layout()->addWidget(form, 1);
#pragma once

#include "nakedui/graphics/icon.h"
#include "nakedui/widgets/accordionwindow.h"

#include <string>

namespace nui {

class AccordionMenu;
class TitleBar;
class Widget;

class AccordionForm final : public AccordionWindow {
public:
    explicit AccordionForm(Widget* parent = nullptr);
    ~AccordionForm() override;

    // 默认手风琴菜单（已挂到本窗体内，可直接加段/加项）。
    AccordionMenu* accordionMenu() const { return accordion(); }

    // 右侧内容列顶部的标题栏（与手风琴头部同高，承载窗口按钮和宿主控件）。
    TitleBar* titleBar() const { return title_; }

    // 内容区：标题栏下方的主体区域，填满右侧列剩余高度。
    void setWorkspaceWidget(Widget* w);
    Widget* workspaceWidget() const { return workspace_; }

    // 窗口标题：展开时显示在手风琴头部，收起成窄轨后出现在右侧标题栏。
    void setTitle(const std::string& title);
    const std::string& title() const { return titleText_; }
    void setTitleIcon(IconId icon);
    IconId titleIcon() const { return titleIcon_; }

    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    void notifyStyleChanged() override;

private:
    void syncIdentity();
    void layoutChrome();

    AccordionMenu* menu_ = nullptr;
    Widget* content_ = nullptr;
    Widget* workspaceHost_ = nullptr;
    TitleBar* title_ = nullptr;
    Widget* workspace_ = nullptr;
    std::string titleText_;
    IconId titleIcon_ = IconId::None;
    int collapsedConn_ = 0;
};

} // namespace nui
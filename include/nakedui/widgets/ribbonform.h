// NakedUI - Ribbon 整壳（对齐 PipeUI 的 PipeRibbonForm）
//
// 与"把 RibbonBar 塞进任意窗口"的关系：
//   · RibbonBar 仍是独立控件，谁都能直接用；
//   · RibbonForm 是**组合壳**：自绘标题栏 + 快速访问栏 + 命令搜索 + Ribbon + 正文。
//     两者共用同一套 RibbonBar / QAT 数据，区别只在摆位。
//
// 版面（两种摆放）：
//   TitleBar（默认）：
//     标题栏： [QAT] ………标题居中……… [搜索] [用户控件] [最小化][最大化][关闭]
//     Ribbon： 页签条（不再放 QAT；搜索也收到标题栏）
//   TabRow：
//     标题栏： ………标题居中……… [用户控件] [最小化][最大化][关闭]
//     Ribbon： 页签行左端 QAT、右端搜索
//
// 快速访问栏数据只有一份：内建那排（hidden 掉）与这里的独立 RibbonQuickAccessBar
// 共用同一个 RibbonQuickAccessModel，宿主改哪边都一样。
#pragma once

#include "nakedui/widgets/button.h"
#include "nakedui/widgets/ribbon.h"
#include "nakedui/widgets/titlebar.h"
#include "nakedui/widgets/titlebarbutton.h"
#include "nakedui/widgets/chiprow.h"

#include <string>
#include <vector>

namespace nui {

class RibbonForm : public Widget {
public:
    enum class ChromePlacement {
        TitleBar,   // 快速访问栏 / 搜索按钮放窗口标题栏（Office 口径，默认）
        TabRow,     // 放 Ribbon 页签行：QAT 靠左、搜索靠右
    };

    explicit RibbonForm(Widget* parent = nullptr);
    ~RibbonForm() override;

    TitleBar* titleBar() const { return title_; }
    RibbonBar* ribbonBar() const { return ribbon_; }
    RibbonQuickAccessBar* quickAccessBar() const { return quick_; }
    // 内建 QAT 与独立栏共用的那一份数据
    RibbonQuickAccessModel& quickAccessModel() { return qat_; }

    // 命令注册表一次性下发（功能区持有整条一份）：
    void setCommandRegistry(RibbonCommandRegistry* registry);   // nullptr = 用功能区自带的
    RibbonCommandRegistry* commandRegistry() const;

    // 快速访问栏显示哪些命令（顺序即显示顺序）。图标/名字从注册表取，没登记就用 id 兜底。
    void setQuickAccessCommands(const std::vector<int>& commandIds);
    std::vector<int> quickAccessCommands() const;

    void setChromePlacement(ChromePlacement placement);
    ChromePlacement chromePlacement() const { return placement_; }

    void setQuickAccessVisible(bool on);
    bool quickAccessVisible() const { return quickVisible_; }
    void setCommandSearchVisible(bool on);
    bool commandSearchVisible() const { return searchVisible_; }

    // 标题栏左侧（QAT 之后）插一个宿主部件；标题栏右侧（系统按钮左边）插一个
    void addTitleBarLeadingWidget(Widget* w);
    void addTitleBarWidget(Widget* w);

    // ---- 标题栏按钮与标签（宿主最常加的三类东西，这里一步到位）----
    // "图标 + 文字"按钮（联系我们 / 关于 / 帮助），靠系统按钮一侧
    TitleBarButton* addTitleBarTextButton(IconId icon, const std::string& text,
                                          const std::string& tip = std::string());
    // 只有图标的方按钮，靠系统按钮一侧
    TitleBarButton* addTitleBarIconButton(IconId icon, const std::string& tip = std::string());
    // 左侧（标题前面）的一枚"图标 + 文字"按钮，如"自动保存"这类开关的标签
    TitleBarButton* addTitleBarLeadingTextButton(IconId icon, const std::string& text,
                                                 const std::string& tip = std::string());
    // 左侧的"标签 + 控件"一行（自动保存 = 标签 + Switch）
    ChipRow* addTitleBarLeadingChip(const std::string& label, Widget* control);

    // 正文：Ribbon 下面那块空间。不删除旧控件，只摘下来
    void setWorkspaceWidget(Widget* w);
    Widget* workspaceWidget() const { return workspace_; }

    void setRibbonCollapsed(bool on);
    bool ribbonCollapsed() const;
    void setTitle(const std::string& title);

    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    void paint(Canvas& c) override;
    void resizeEvent(const Size& oldSize) override;
    void notifyStyleChanged() override;

private:
    void applyChromePlacement();
    void layoutChildren();
    void syncChromeColor();   // 标题带 = 页签带（PipeUI 的 chromeColor 口径）
    void syncChromeMetrics(); // 标题带高度对齐页签行：两条合成一条 chrome

    TitleBar* title_ = nullptr;
    RibbonBar* ribbon_ = nullptr;
    RibbonQuickAccessBar* quick_ = nullptr;
    RibbonCommandSearchButton* search_ = nullptr;  // 标题栏摆放时的放大镜（页签行摆放时收起）
    Widget* workspace_ = nullptr;
    RibbonQuickAccessModel qat_;
    std::vector<Widget*> titleWidgets_;   // 宿主加在系统按钮左边的
    ChromePlacement placement_ = ChromePlacement::TitleBar;
    bool quickVisible_ = true;
    bool searchVisible_ = true;
    int ribbonConn_ = 0;
};

}   // namespace nui
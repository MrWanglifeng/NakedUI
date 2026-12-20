#include "nakedui/widgets/accordionform.h"

#include "nakedui/core/layout.h"
#include "nakedui/core/window.h"
#include "nakedui/graphics/icon.h"
#include "nakedui/widgets/expander.h"
#include "nakedui/widgets/titlebar.h"

#include <algorithm>
#include <cmath>

namespace nui {

AccordionForm::AccordionForm(Widget* parent) : AccordionWindow(parent) {
    setFocusVisible(false);

    // 默认手风琴面板：Flat 外观、Normal 密度，和 PipeUI 示例中的整高侧栏一致。
    menu_ = new AccordionMenu();
    menu_->setSectionLook(GroupBoxLook::Flat);
    menu_->setDensity(AccordionMenu::Density::Normal);
    setAccordionWidth(286);
    setAccordion(menu_);

    // 右侧内容列：顶部同级 TitleBar + 下方主体槽位；整窗不再额外套全宽标题栏。
    content_ = new Widget();
    setContent(content_);
    content_->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(0), 0)));

    title_ = new TitleBar(std::string(), content_);
    title_->setBarHeight(36);   // 与 AccordionMenu 默认 36dp 头部对齐
    content_->layout()->addWidget(title_);

    workspaceHost_ = new Widget(content_);
    workspaceHost_->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(0), 0)));
    content_->layout()->addWidget(workspaceHost_, 1);

    collapsedConn_ = menu_->collapsedChanged.connect([this](bool) {
        syncIdentity();
        layoutChrome();
    });

    setTitle("手风琴");
    layoutChrome();
}

AccordionForm::~AccordionForm() {
    if (menu_ && collapsedConn_ != 0) {
        menu_->collapsedChanged.disconnect(collapsedConn_);
        collapsedConn_ = 0;
    }
}

void AccordionForm::setTitle(const std::string& title) {
    if (titleText_ == title) return;
    titleText_ = title;
    if (menu_) menu_->setTitle(titleText_);
    syncIdentity();
    layoutChrome();
    if (Window* w = window()) w->setTitle(titleText_);
}

void AccordionForm::setTitleIcon(IconId icon) {
    if (titleIcon_ == icon) return;
    titleIcon_ = icon;
    if (menu_) menu_->setTitleIcon(icon);
}

void AccordionForm::syncIdentity() {
    if (!title_ || !menu_) return;
    // 展开态：身份标题在手风琴头部；收起成窄轨后：标题回到右侧 TitleBar。
    title_->setTitle(menu_->isCollapsed() ? titleText_ : std::string());
}

void AccordionForm::layoutChrome() {
    if (!title_ || !menu_) return;
    const float s = std::max(0.5f, scaleFactor());
    int headerPx = menu_->titleBarHeightPx();
    if (headerPx <= 0) headerPx = dp(36);
    const int logical = std::max(24, static_cast<int>(std::lround(headerPx / s)));
    if (const TitleBarStyle ts = resolveTitleBar(theme()); ts.height != logical) {
        // 高度只在密度/标题显隐影响下变化，重排由 TitleBar::setBarHeight 自己触发。
        title_->setBarHeight(logical);
    }
}

void AccordionForm::setWorkspaceWidget(Widget* w) {
    if (workspace_ == w) return;
    if (workspace_ && workspace_->parent() == workspaceHost_) {
        workspace_->setVisible(false);
        workspaceHost_->releaseChild(workspace_);
    }
    if (workspaceHost_ && workspaceHost_->layout()) workspaceHost_->layout()->clear();
    workspace_ = w;
    if (workspace_ && workspaceHost_) workspaceHost_->layout()->addWidget(workspace_, 1);
    update();
}

Size AccordionForm::sizeHint() const {
    Size s = AccordionWindow::sizeHint();
    s.w = std::max(s.w, dp(640));
    s.h = std::max(s.h, dp(420));
    return s;
}

Size AccordionForm::minimumSizeHint() const {
    Size s = AccordionWindow::minimumSizeHint();
    s.w = std::max(s.w, dp(480));
    s.h = std::max(s.h, dp(260));
    return s;
}

void AccordionForm::notifyStyleChanged() {
    AccordionWindow::notifyStyleChanged();
    layoutChrome();
}

} // namespace nui
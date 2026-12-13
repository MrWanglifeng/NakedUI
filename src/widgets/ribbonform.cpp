// NakedUI - Ribbon 整壳（对齐 PipeUI 的 PipeRibbonForm）
#include "nakedui/widgets/ribbonform.h"

#include "nakedui/theme.h"
#include "nakedui/window.h"

#include <algorithm>

namespace nui {

RibbonForm::RibbonForm(Widget* parent) : Widget(parent) {
    setClipRadius(0);
    setFocusVisible(false);

    title_ = new TitleBar(std::string(), this);
    ribbon_ = new RibbonBar(this);
    // 内建那排 QAT 让位给本壳统一持有的独立栏（数据仍是一份，见 qat_）
    ribbon_->setQuickAccessVisible(false);
    ribbon_->setQuickAccessModel(&qat_);

    quick_ = new RibbonQuickAccessBar();
    quick_->setModel(&qat_);

    search_ = new Button("搜索", nullptr);
    search_->clicked.connect([this] { ribbon_->openCommandSearch(); });

    applyChromePlacement();
    syncChromeColor();

    ribbonConn_ = ribbon_->ribbonHeightChanged.connect([this](int) {
        layoutChildren();
        updateGeometry();
        update();
    });
}

RibbonForm::~RibbonForm() {
    if (ribbonConn_ != 0) ribbon_->ribbonHeightChanged.disconnect(ribbonConn_);
}

void RibbonForm::syncChromeColor() {
    // 标题带 = 页签带 = 整壳底板（PipeUI 的 chromeColor 三色合一）。
    // 标题栏自己那块底直接改成页签带的颜色，正文区由本壳的 paint 铺同一色。
    const RibbonStyle rs = resolveRibbon(theme(), ribbon_->density());
    TitleBarStyle ts = resolveTitleBar(theme());
    ts.background = rs.tabStripBg;
    ts.border = Color(0, 0, 0, 0);
    title_->setStyle(ts);
}

void RibbonForm::applyChromePlacement() {
    if (!title_ || !ribbon_ || !quick_) return;

    if (placement_ == ChromePlacement::TitleBar) {
        // 从页签行摘下来（只摘不删），挂回标题栏；搜索收进标题栏右侧
        ribbon_->removeTabRowWidget(quick_);
        title_->addLeadingWidget(quick_);
        quick_->setVisible(quickVisible_);

        ribbon_->setCommandSearchVisible(false);
        title_->addTrailingWidget(search_);
        search_->setVisible(searchVisible_);
    } else {
        title_->removeSlotWidget(quick_);
        ribbon_->addTabRowWidget(quick_);
        quick_->setVisible(quickVisible_);

        title_->removeSlotWidget(search_);
        search_->setVisible(false);
        ribbon_->setCommandSearchVisible(searchVisible_);
    }
    layoutChildren();
    updateGeometry();
    update();
}

void RibbonForm::layoutChildren() {
    const int w = width();
    const int h = height();
    if (w <= 0 || h <= 0) return;

    const int titleH = title_->sizeHint().h;
    title_->setGeometry(Rect(0, 0, w, titleH));

    const int ribbonH = ribbon_->sizeHint().h;
    ribbon_->setGeometry(Rect(0, titleH, w, ribbonH));

    if (workspace_) {
        workspace_->setGeometry(Rect(0, titleH + ribbonH, w, std::max(0, h - titleH - ribbonH)));
    }
}

void RibbonForm::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    layoutChildren();
}

void RibbonForm::notifyStyleChanged() {
    Widget::notifyStyleChanged();
    syncChromeColor();
    layoutChildren();
    update();
}

void RibbonForm::setCommandRegistry(RibbonCommandRegistry* registry) {
    if (!registry) return;
    // 一次性下发：功能区持有一份自己的表（页里只记 id），之后用 commandRegistry() 改即可。
    ribbon_->commands().clear();
    for (const RibbonCommand& c : registry->commands()) ribbon_->commands().add(c);
}

RibbonCommandRegistry* RibbonForm::commandRegistry() const {
    return &ribbon_->commands();
}

void RibbonForm::setQuickAccessCommands(const std::vector<int>& commandIds) {
    qat_.clear();
    const RibbonCommandRegistry& reg = ribbon_->commands();
    for (int id : commandIds) {
        const RibbonCommand* c = reg.find(id);
        qat_.add(id, c ? c->icon : IconId::None, c ? (c->text.empty() ? c->tooltip : c->text) : std::string());
    }
}

std::vector<int> RibbonForm::quickAccessCommands() const {
    std::vector<int> ids;
    for (const RibbonQuickAccessModel::Item& it : qat_.items()) ids.push_back(it.id);
    return ids;
}

void RibbonForm::setChromePlacement(ChromePlacement placement) {
    if (placement_ == placement) return;
    placement_ = placement;
    applyChromePlacement();
}

void RibbonForm::setQuickAccessVisible(bool on) {
    quickVisible_ = on;
    if (quick_) quick_->setVisible(on);
    if (placement_ == ChromePlacement::TabRow) ribbon_->refreshTabRowLayout();
}

void RibbonForm::setCommandSearchVisible(bool on) {
    searchVisible_ = on;
    if (placement_ == ChromePlacement::TitleBar) {
        if (search_) search_->setVisible(on);
    } else {
        ribbon_->setCommandSearchVisible(on);
    }
}

void RibbonForm::addTitleBarLeadingWidget(Widget* w) {
    if (!w || !title_) return;
    title_->addLeadingWidget(w);
}

void RibbonForm::addTitleBarWidget(Widget* w) {
    if (!w || !title_) return;
    titleWidgets_.push_back(w);
    title_->addTrailingWidget(w);
}

void RibbonForm::setWorkspaceWidget(Widget* w) {
    if (workspace_ == w) return;
    if (workspace_) releaseChild(workspace_);   // 只摘下来，不删
    workspace_ = w;
    if (workspace_) {
        addChild(workspace_);
        layoutChildren();
    }
    update();
}

void RibbonForm::setRibbonCollapsed(bool on) {
    ribbon_->setCollapsed(on);
    layoutChildren();
}

bool RibbonForm::ribbonCollapsed() const {
    return ribbon_->collapsed();
}

void RibbonForm::setTitle(const std::string& title) {
    title_->setTitle(title);
    if (Window* w = window()) w->setTitle(title);
}

Size RibbonForm::sizeHint() const {
    const int th = title_->sizeHint().h;
    const int rh = ribbon_->sizeHint().h;
    return Size(std::max(dp(640), ribbon_->sizeHint().w), th + rh + dp(320));
}

Size RibbonForm::minimumSizeHint() const {
    const int th = title_->sizeHint().h;
    const int rh = ribbon_->sizeHint().h;
    return Size(dp(480), th + rh + dp(120));
}

void RibbonForm::paint(Canvas& c) {
    // 整壳一块底：Ribbon 下方的工作区不再露出另一档深色。
    // 宿主往工作区里放的控件如果自己铺色，仍然盖在这层之上。
    const RibbonStyle rs = resolveRibbon(theme(), ribbon_->density());
    c.fillRect(Rect(0, 0, width(), height()), rs.tabStripBg);
}

}   // namespace nui
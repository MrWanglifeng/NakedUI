// NakedUI - Ribbon 整壳（对齐 PipeUI 的 PipeRibbonForm）
#include "nakedui/widgets/ribbonform.h"

#include "nakedui/theme/theme.h"
#include "nakedui/core/window.h"

#include <algorithm>
#include <cmath>

namespace nui {

namespace {
// 标题带比页签行高出的逻辑像素（右侧系统部件靠它拿到上下的呼吸边距）
constexpr int kTitleExtraLogical = 8;
// QAT 方按钮上下至少各留这么多逻辑像素：26 的按钮要 34 的带子才不顶天立地
constexpr int kQatPadLogical = 8;
}

RibbonForm::RibbonForm(Widget* parent) : Widget(parent) {
    setClipRadius(0);
    setFocusVisible(false);

    title_ = new TitleBar(std::string(), this);
    // 窗口标题在整条 chrome 上居中（左上角有 QAT，靠左会让标题偏到 QAT 右边去）
    title_->setTitleCentered(true);
    ribbon_ = new RibbonBar(this);
    // 内建那排 QAT 让位给本壳统一持有的独立栏（数据仍是一份，见 qat_）
    ribbon_->setQuickAccessVisible(false);
    ribbon_->setQuickAccessModel(&qat_);

    quick_ = new RibbonQuickAccessBar();
    quick_->setModel(&qat_);
    quick_->clicked.connect(ribbon_->guard(), [bar = ribbon_](int id) { bar->activateQuickAccess(id); });

    search_ = new RibbonCommandSearchButton();
    // 放大镜被本壳收进了标题栏：页签行右端那一格是空的，所以必须把**自己的窗口坐标**
    // 当锚点交给命令面板。走 openCommandSearch() 会让面板按"页签行那一格"定位，
    // 那格为空 → 直接 return，表现为"点了没反应"。
    search_->clicked.connect([this] {
        const Rect anchor = search_->windowRect();
        ribbon_->openCommandSearchAt(anchor);
    });

    // QAT 右端常驻「▾」：自定义快速访问栏（H 版 _customize）。数据只有一份，
    // 菜单的勾选状态由 RibbonBar 从共享模型里读，改完 QAT 立刻跟着变。
    quick_->setCustomizeVisible(true);
    quick_->customizeClicked.connect([this] {
        const Rect anchor = quick_->windowRect();
        const Rect cz = quick_->customizeRect();
        ribbon_->openQuickCustomizeAt(
            Rect(anchor.x + cz.x, anchor.y + cz.y, std::max(1, cz.w), std::max(1, cz.h)));
    });

    syncChromeMetrics();
    applyChromePlacement();
    syncChromeColor();

    ribbonConn_ = ribbon_->ribbonHeightChanged.connect([this](int) {
        syncChromeMetrics();
        layoutChildren();
        updateGeometry();
        update();
    });
}

// 一体化：标题带和页签行同高、同底色、无分隔线，上边这两条看起来就是一条 chrome。
// 页签行高是设备像素（受 DPI 缩放），TitleBar 收的是逻辑像素，所以按 scaleFactor 折回去。
// 标题带比页签行再高一点：右侧那排系统部件（联系我们/关于/主题）原本顶天立地，
// 上下各留 3 逻辑像素的余量才不像"贴在边框上"。
void RibbonForm::syncChromeMetrics() {
    if (!title_ || !ribbon_) return;
    const float s = std::max(0.5f, scaleFactor());
    const int logical = static_cast<int>(std::lround(ribbon_->tabHeight() / s));
    // 三个下限取最大：页签行 + 留白、主题的 titleBarHeight、QAT 方按钮 + 上下呼吸边。
    // 少了最后一条，26dp 的 QAT 放进来就是贴顶贴底（图标再大点干脆被裁）。
    const RibbonStyle rs = resolveRibbon(theme(), ribbon_->density());
    const int qatFloor = std::max(20, rs.quickAccessButton) + kQatPadLogical;
    const int themeFloor = resolveTitleBar(theme()).height;
    title_->setBarHeight(std::max(26, std::max(std::max(logical + kTitleExtraLogical, themeFloor),
                                               qatFloor)));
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
        // 从页签行摘下来（只摘不删），挂回标题栏
        ribbon_->removeTabRowWidget(quick_);
        title_->addLeadingWidget(quick_);
        quick_->setVisible(quickVisible_);

        // 搜索入口跟系统按钮一起走标题栏，并**排在宿主后加的部件左边**
        // （用户口径：放大镜在"联系我们"左侧）。trailing 的顺序是"先加的在左"，
        // 这里用 index 0 保证重复 apply 也不会漂到最右端。
        ribbon_->setCommandSearchVisible(false);
        title_->removeSlotWidget(search_);
        title_->addTrailingWidget(search_, 0);
        search_->setVisible(searchVisible_);
    } else {
        title_->removeSlotWidget(quick_);
        title_->removeSlotWidget(search_);
        ribbon_->addTabRowWidget(quick_);
        quick_->setVisible(quickVisible_);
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
    syncChromeMetrics();
    syncChromeColor();
    layoutChildren();
    update();
}

void RibbonForm::setCommandRegistry(RibbonCommandRegistry* registry) {
    if (!registry) return;
    // 一次性下发：功能区持有一份自己的表（页里只记 id），之后用 commandRegistry() 改即可。
    ribbon_->commands().replaceFrom(*registry);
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
    qat_.syncFromRegistry(reg);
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

TitleBarButton* RibbonForm::addTitleBarTextButton(IconId icon, const std::string& text,
                                                  const std::string& tip) {
    if (!title_) return nullptr;
    TitleBarButton* b = title_->addTextButton(icon, text, tip, /*leading=*/false);
    titleWidgets_.push_back(b);
    return b;
}

TitleBarButton* RibbonForm::addTitleBarIconButton(IconId icon, const std::string& tip) {
    if (!title_) return nullptr;
    TitleBarButton* b = title_->addIconButton(icon, tip, /*leading=*/false);
    titleWidgets_.push_back(b);
    return b;
}

TitleBarButton* RibbonForm::addTitleBarLeadingTextButton(IconId icon, const std::string& text,
                                                         const std::string& tip) {
    if (!title_) return nullptr;
    return title_->addTextButton(icon, text, tip, /*leading=*/true);
}

ChipRow* RibbonForm::addTitleBarLeadingChip(const std::string& label, Widget* control) {
    if (!title_) return nullptr;
    auto* chip = new ChipRow(8, 6, 4, title_);
    chip->addLabel(label, /*muted=*/true);
    if (control) chip->addWidget(control);
    title_->addLeadingWidget(chip);
    return chip;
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
    // 顶部 chrome（标题带 + 功能区）铺一块底，功能区页签带自己再画一遍也是同一色，
    // 所以两条之间不会露出任何缝；正文区铺主题 surface，子控件画在自己那一层。
    const RibbonStyle rs = resolveRibbon(theme(), ribbon_->density());
    const int titleH = title_->sizeHint().h;
    const int ribbonH = ribbon_->height();
    const int chromeH = std::min(height(), titleH + ribbonH);
    c.fillRect(Rect(0, 0, width(), chromeH), rs.tabStripBg);
    if (chromeH < height()) c.fillRect(Rect(0, chromeH, width(), height() - chromeH), theme().surface);
}

}   // namespace nui

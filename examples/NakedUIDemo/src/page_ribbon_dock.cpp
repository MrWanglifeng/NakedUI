// 独立示例：Ribbon 功能区 + Dock 停靠工作区
//
// 页面结构：顶部一小条控制行 → RibbonBar → DockManager（中央工作区 + 四边面板）→ StatusBar。
// DockManager 的分割比例按容器实际尺度计算，所以等第一帧拿到真实尺寸后再铺面板。
#include "ui_helpers.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

using namespace nui;

namespace demo {
namespace {

class CanvasPane final : public Widget {
public:
    explicit CanvasPane(Widget* parent = nullptr) : Widget(parent) {}

    void paint(Canvas& c) override {
        const Theme& t = theme();
        c.fillRect(rect(), t.surfaceAlt);

        const int step = dp(24);
        const Color grid = t.border.withAlpha(70);
        for (int x = 0; x < width(); x += step) c.fillRect(Rect(x, 0, 1, height()), grid);
        for (int y = 0; y < height(); y += step) c.fillRect(Rect(0, y, width(), 1), grid);

        const Color pipe = t.accent;
        const int y0 = height() / 2;
        c.fillRect(Rect(dp(40), y0, width() - dp(80), 2), pipe);
        c.fillRect(Rect(dp(40), y0, 2, -dp(80)), pipe);
        c.fillRect(Rect(width() - dp(42), y0, 2, dp(80)), pipe);

        c.setFont(FontSpec{t.fontFamily, t.fontHeading, true, false});
        c.drawText(Rect(0, height() / 2 - dp(56), width(), dp(30)), "中央工作区", t.textPrimary,
                   AlignHCenter | AlignVCenter);
        c.setFont(FontSpec{t.fontFamily, t.fontSmall, false, false});
        c.drawText(Rect(0, height() / 2 + dp(26), width(), dp(24)),
                   "setCentralDockWidget 钉住：别的面板并不进来，它也拖不走", t.textSecondary,
                   AlignHCenter | AlignVCenter);
        c.drawText(Rect(0, height() / 2 + dp(50), width(), dp(24)),
                   "把「图层」的页签拖出来松手 → 变真浮窗；再停回任意一侧", t.textSecondary,
                   AlignHCenter | AlignVCenter);
    }
};

class OnceAfterFrame final : public Widget {
public:
    OnceAfterFrame(Widget* parent, std::function<void()> fn)
        : Widget(parent), fn_(std::move(fn)) {
        setAnimated(true);
        setVisible(false);
    }

    bool animate(double) override {
        auto fn = std::move(fn_);
        fn_ = nullptr;
        if (fn) fn();
        return false;
    }

private:
    std::function<void()> fn_;
};

struct DockHandles {
    DockManager* dock = nullptr;
    DockWidget* inspector = nullptr;
    DockWidget* output = nullptr;
    std::string initialPerspective;
};

Widget* makeInspectorPanel(StatusBar* status) {
    auto* root = new Widget();
    root->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(12, 10, 12, 10), 8)));

    auto* caption = new Label("标注属性", root);
    caption->setBold(true);
    root->layout()->addWidget(caption);

    auto* visible = new Switch("显示标注", root);
    visible->setChecked(true);
    root->layout()->addWidget(visible);

    auto* autoLeader = new Switch("自动引线", root);
    root->layout()->addWidget(autoLeader);

    auto* font = new FontComboBox(root);
    font->setCurrentFamily(theme().fontFamily);
    root->layout()->addWidget(font);

    auto* size = new SpinBox(root);
    size->setRange(6, 72);
    size->setValue(11);
    size->setSuffix(" pt");
    root->layout()->addWidget(size);

    auto* echo = new Label("字体 " + font->currentFamily() + " · 11 pt", root);
    echo->setMuted(true);
    echo->setFontSize(9);
    echo->setWordWrap(true);
    root->layout()->addWidget(echo);
    root->layout()->addStretch(1);

    font->familyChanged.connect([echo, size, status](const std::string& family) {
        echo->setText("字体 " + family + " · " + std::to_string(size->value()) + " pt");
        if (status) status->showMessage("属性字体 → " + family);
    });
    size->valueChanged.connect([echo, font](int v) {
        echo->setText("字体 " + font->currentFamily() + " · " + std::to_string(v) + " pt");
    });
    visible->toggled.connect([status](bool on) {
        if (status) status->showMessage(on ? "标注图层已启用" : "标注图层已淡化");
    });
    return root;
}

Widget* makeLayerPanel() {
    auto* tree = new TreeView();
    tree->setAccessibleName("图层");
    tree->setCheckMode(TreeView::CheckMode::Checkbox);
    const int drawing = tree->addNode(0, "A-101 管段平面图");
    const int equip = tree->addNode(drawing, "设备");
    tree->addNode(equip, "泵 P-101");
    tree->addNode(equip, "换热器 E-201");
    const int pipes = tree->addNode(drawing, "管道");
    tree->addNode(pipes, "DN150 主蒸汽");
    tree->addNode(pipes, "DN80 冷凝水");
    const int notes = tree->addNode(drawing, "标注");
    tree->addNode(notes, "焊缝编号");
    tree->addNode(notes, "材料表");
    tree->setExpanded(drawing, true);
    tree->setExpanded(pipes, true);
    tree->setIcon(drawing, IconId::File);
    tree->setIcon(pipes, IconId::Layers);
    tree->setIcon(equip, IconId::Grid);
    tree->setCheckState(drawing, TreeView::CheckState::Checked);
    tree->setCheckState(pipes, TreeView::CheckState::Checked);
    tree->setCheckState(equip, TreeView::CheckState::Checked);
    return tree;
}

Widget* makeProjectPanel() {
    auto* tree = new TreeView();
    tree->setAccessibleName("项目");
    const int rootNode = tree->addNode(0, "PIPE Works · 2026-12");
    tree->addNode(rootNode, "图纸 (12)");
    tree->addNode(rootNode, "材料表 (3)");
    tree->addNode(rootNode, "计算书 (2)");
    tree->setExpanded(rootNode, true);
    tree->setIcon(rootNode, IconId::Folder);
    return tree;
}

Widget* makeLogPanel() {
    auto* log = new PlainTextEdit();
    log->setReadOnly(true);
    log->setLineNumbersVisible(true);
    log->setPlainText(
        "[12:00:01] DockManager 就绪：中央工作区 + 图层 / 属性 / 输出 三块面板\n"
        "[12:00:01] 拖页签到另一块区域可并成页签组，拖到窗外松手就是浮窗\n");
    return log;
}

void buildDockContent(DockManager* dock, DockHandles* handles, StatusBar* status) {
    auto* central = new DockWidget("canvas", "画布");
    central->setContent(new CanvasPane());
    central->setMinimumSize(Size(dock->dp(420), dock->dp(280)));
    dock->addDockWidget(DockSide::Center, central);
    dock->setCentralDockWidget(central);

    auto* layers = new DockWidget("layers", "图层");
    layers->setContent(makeLayerPanel());
    layers->setMinimumSize(Size(dock->dp(220), dock->dp(180)));
    dock->addDockWidget(DockSide::Left, layers, central->area());

    auto* project = new DockWidget("project", "项目");
    project->setContent(makeProjectPanel());
    project->setMinimumSize(Size(dock->dp(220), dock->dp(180)));
    dock->addDockWidget(DockSide::Center, project, layers->area());

    auto* inspector = new DockWidget("inspector", "属性");
    inspector->setContent(makeInspectorPanel(status));
    inspector->setMinimumSize(Size(dock->dp(280), dock->dp(220)));
    dock->addDockWidget(DockSide::Right, inspector, central->area());

    auto* output = new DockWidget("output", "输出");
    output->setContent(makeLogPanel());
    output->setMinimumSize(Size(dock->dp(200), dock->dp(110)));
    dock->addDockWidget(DockSide::Bottom, output, central->area());

    DockContainer* container = dock->container();
    if (Splitter* root = container ? container->splitterAt("") : nullptr) {
        if (root->count() == 3) root->setSizes({300, 900, 320});
    }
    if (Splitter* inner = container ? container->splitterAt("1") : nullptr) {
        if (inner->count() == 2) inner->setSizes({540, 170});
    }

    handles->inspector = inspector;
    handles->output = output;
    dock->addPerspective("初始布局");
    handles->initialPerspective = "初始布局";
}

}   // namespace

Widget* makeRibbonDockPage(Window* win) {
    (void)win;
    auto* page = new Widget();
    page->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(0), 0)));

    auto handles = std::make_shared<DockHandles>();

    // ---- 控制行：密度 / 溢出 / 面板动作 ----
    auto* controlHost = new Panel(page);
    auto* controlLay = new Layout(Layout::Horizontal, Margins(12, 8, 12, 8), 8);
    controlHost->setLayout(std::unique_ptr<Layout>(controlLay));
    page->layout()->addWidget(controlHost);

    auto* densityCaption = new Label("Ribbon 密度", controlHost);
    densityCaption->setMuted(true);
    densityCaption->setFontSize(9);
    controlLay->addWidget(densityCaption);

    auto* bLoose = new Button("宽松 3 行", controlHost);
    auto* bNormal = new Button("常规 2 行", controlHost);
    auto* bCompact = new Button("紧凑 1 行", controlHost);
    for (Button* b : {bLoose, bNormal, bCompact}) {
        b->setFontSize(9);
        controlLay->addWidget(b);
    }

    auto* overflowCaption = new Label("溢出", controlHost);
    overflowCaption->setMuted(true);
    overflowCaption->setFontSize(9);
    controlLay->addWidget(overflowCaption);

    auto* bOverflow = new Button("切换折叠 / 滚动档", controlHost);
    bOverflow->setFontSize(9);
    controlLay->addWidget(bOverflow);

    controlLay->addStretch(1);

    // ---- Ribbon ----
    auto* ribbon = new RibbonBar(page);
    ribbon->addQuickAccess(91, IconId::Save, "保存（快速访问）");
    ribbon->addQuickAccess(92, IconId::Undo, "撤销（快速访问）");
    ribbon->addQuickAccess(93, IconId::Redo, "重做（快速访问）");

    RibbonPage* home = ribbon->addPage("开始", IconId::Grid);
    const int gFile = home->addGroup("文件");
    home->addLargeButton(gFile, 1, "新建", IconId::NewSymbol, "新建图纸");
    home->addLargeButton(gFile, 2, "打开", IconId::Open, "打开已有文件");
    home->addLargeButton(gFile, 3, "保存", IconId::Save, "保存当前图纸");
    const int gClip = home->addGroup("剪贴板");
    home->addSmallButton(gClip, 4, "粘贴", IconId::Paste);
    home->addSmallButton(gClip, 5, "复制", IconId::Copy);
    home->addSeparator(gClip);
    home->addSmallButton(gClip, 6, "格式", IconId::DrawingStyle);
    home->setGroupDialogLauncher(gClip, true);
    const int gView = home->addGroup("视图");
    home->addSmallToggle(gView, 7, "网格", IconId::Grid, "显示网格");
    home->addSmallToggle(gView, 8, "标尺", IconId::Leader, "显示标尺");
    const int gZoom = home->addGroup("缩放");
    home->addLargeButton(gZoom, 9, "放大", IconId::ZoomIn);
    home->addLargeButton(gZoom, 10, "缩小", IconId::ZoomOut);

    RibbonPage* insert = ribbon->addPage("插入", IconId::Plus);
    const int gShape = insert->addGroup("图元");
    insert->addLargeButton(gShape, 21, "矩形", IconId::Rect);
    insert->addLargeButton(gShape, 22, "圆形", IconId::Circle);
    const int gText = insert->addGroup("文本");
    insert->addSmallButton(gText, 23, "文本框", IconId::Text);
    insert->addSmallButton(gText, 24, "引线", IconId::Leader);
    const int gStyle = insert->addGroup("线型");
    std::vector<RibbonGalleryEntry> styles;
    const char* styleNames[] = {"实线 0.25", "实线 0.35", "实线 0.5", "虚线 0.35", "点划 0.35", "双点划"};
    for (int i = 0; i < 6; ++i) {
        RibbonGalleryEntry entry;
        entry.id = 300 + i;
        entry.text = styleNames[i];
        entry.icon = IconId::Layers;
        if (i >= 4) entry.section = "更多线型";
        styles.push_back(entry);
    }
    const int gallery = insert->addGallery(gStyle, styles);
    insert->setGalleryColumns(gallery, 3);

    RibbonPage* view = ribbon->addPage("视图", IconId::Eye);
    const int gTheme = view->addGroup("窗口");
    view->addSmallButton(gTheme, 31, "重排", IconId::Grid);
    view->addSmallButton(gTheme, 32, "全屏", IconId::Maximize);

    page->layout()->addWidget(ribbon);

    // ---- Dock 工作区 ----
    auto* workspace = new Widget(page);
    workspace->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(0), 0)));
    page->layout()->addWidget(workspace, 1);

    auto* dock = new DockManager(workspace);
    handles->dock = dock;
    workspace->layout()->addWidget(dock, 1);

    auto* status = new StatusBar(workspace);
    status->showMessage("Ribbon 与 Dock 已就绪 · 拖页签试试停靠 / 浮出");
    status->addPermanentWidget(new Button("100%"));
    status->addPermanentWidget(new Button("毫米"));
    workspace->layout()->addWidget(status);

    new OnceAfterFrame(dock, [dock, handles, status]() {
        buildDockContent(dock, handles.get(), status);
        status->showMessage("面板已就绪：中央画布 + 图层 / 项目 / 属性 / 输出");
    });

    // ---- 控制行剩余按钮 ----
    auto* echo = new Label("", controlHost);
    echo->setMuted(true);
    echo->setFontSize(9);

    bLoose->clicked.connect([ribbon, echo]() {
        ribbon->setDensity(RibbonDensity::Loose);
        echo->setText("密度 = 宽松：3 行");
    });
    bNormal->clicked.connect([ribbon, echo]() {
        ribbon->setDensity(RibbonDensity::Normal);
        echo->setText("密度 = 常规：2 行");
    });
    bCompact->clicked.connect([ribbon, echo]() {
        ribbon->setDensity(RibbonDensity::Compact);
        echo->setText("密度 = 紧凑：1 行、不画组标题");
    });
    bOverflow->clicked.connect([ribbon, echo]() {
        const bool scroll = ribbon->overflowMode() != RibbonOverflowMode::ScrollCompact;
        ribbon->setOverflowMode(scroll ? RibbonOverflowMode::ScrollCompact
                                       : RibbonOverflowMode::AutoCollapse);
        echo->setText(scroll ? "溢出 = 滚动档：大项压成单行 + 左右箭头"
                             : "溢出 = 折叠档：末尾组折成组名按钮");
    });

    auto* floatBtn = new Button("浮出属性", controlHost);
    floatBtn->setFontSize(9);
    controlLay->addWidget(floatBtn);
    floatBtn->clicked.connect([handles, status]() {
        DockManager* d = handles->dock;
        DockWidget* w = handles->inspector;
        if (!d || !w) return;
        const bool floating = d->isFloating(w);
        d->setDockWidgetFloating(w, !floating);
        status->showMessage(floating ? "属性面板已停回主窗" : "属性面板已浮出（拖回窗内任意一侧可停回）");
    });

    auto* autoHideBtn = new Button("自动隐藏", controlHost);
    autoHideBtn->setFontSize(9);
    controlLay->addWidget(autoHideBtn);
    autoHideBtn->clicked.connect([handles, status]() {
        DockManager* d = handles->dock;
        DockWidget* w = handles->inspector;
        if (!d || !w) return;
        const bool hidden = d->isAutoHidden(w);
        d->setDockWidgetAutoHidden(w, !hidden, DockSide::Right);
        status->showMessage(hidden ? "属性面板已展开回右侧" : "属性面板已收进右边缘（点边缘页签弹出）");
    });

    auto* saveBtn = new Button("保存布局", controlHost);
    saveBtn->setFontSize(9);
    controlLay->addWidget(saveBtn);
    saveBtn->clicked.connect([handles, status]() {
        if (!handles->dock) return;
        handles->dock->saveStateToFile("nakedui-demo-dock.json");
        status->showMessage("布局已存到 nakedui-demo-dock.json");
    });

    auto* restoreBtn = new Button("恢复布局", controlHost);
    restoreBtn->setFontSize(9);
    controlLay->addWidget(restoreBtn);
    restoreBtn->clicked.connect([handles, status]() {
        if (!handles->dock || handles->initialPerspective.empty()) {
            status->showMessage("面板还没铺好，稍等一下再点");
            return;
        }
        const bool ok = handles->dock->restorePerspective(handles->initialPerspective);
        status->showMessage(ok ? "已恢复「初始布局」" : "没有找到「初始布局」");
    });

    controlLay->addWidget(echo);

    // ---- Ribbon / 面板 的交互都回显到状态栏 ----
    const auto log = [status](const std::string& text) { status->showMessage(text); };
    for (RibbonPage* p : {home, insert, view}) {
        p->clicked.connect([log](int id) { log("Ribbon clicked id=" + std::to_string(id)); });
        p->toggled.connect([log](int id, bool on) {
            log("Ribbon toggled id=" + std::to_string(id) + " → " + (on ? "开" : "关"));
        });
        p->dialogLauncherClicked.connect([log](int group) {
            log("对话框启动器：第 " + std::to_string(group) + " 组");
        });
    }
    ribbon->currentChanged.connect([ribbon, log](int i) { log("当前页 = " + ribbon->pageTitle(i)); });
    ribbon->quickAccessClicked.connect([log](int id) { log("快速访问 clicked id=" + std::to_string(id)); });

    return page;
}

}   // namespace demo
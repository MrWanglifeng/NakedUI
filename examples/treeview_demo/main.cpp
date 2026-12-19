// NakedUI 工作台示例（统一 demo）：标题栏 + 功能区 + 侧栏 + 停靠区 + 状态条
//
// 一个窗口把主要部件串起来：
//   * TitleBar / RibbonBar        —— 顶部壳
//   * Sidebar                     —— 左侧窄条 + 标题带 + 页面栈（图层树 / 属性 / 视图）
//   * DockManager                 —— 中央停靠区（画布 / 输出 / 浏览器表格），含浮出、自动隐藏、透视
//   * TreeView / TableView        —— 分别落在侧栏页面和停靠面板里
//   * StatusBar                   —— 底部消息 + 右下角缩放柄
//
// 快捷键：F5 保存布局，F9 恢复布局。命令行参数沿用原 dock 示例的验收开关。
#include "nakedui/nakedui.h"

#include <windows.h>

#include <cwctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

using namespace nui;
namespace fs = std::filesystem;

namespace {

bool hasArg(const wchar_t* flag) {
    const std::wstring_view command(GetCommandLineW());
    const std::wstring_view option(flag);
    for (size_t at = command.find(option); at != std::wstring_view::npos; at = command.find(option, at + option.size())) {
        const size_t end = at + option.size();
        if ((at == 0 || std::iswspace(command[at - 1])) &&
            (end == command.size() || std::iswspace(command[end]))) return true;
    }
    return false;
}

fs::path configDirectory() {
    std::wstring value(32768, L'\0');
    DWORD count = GetEnvironmentVariableW(L"NAKEDUI_DOCK_CONFIG", value.data(), static_cast<DWORD>(value.size()));
    if (count > 0 && count < value.size()) return fs::path(value.substr(0, count));
    count = GetEnvironmentVariableW(L"LOCALAPPDATA", value.data(), static_cast<DWORD>(value.size()));
    if (count > 0 && count < value.size()) return fs::path(value.substr(0, count)) / L"NakedUI" / L"Workbench";
    return fs::path(L"WorkbenchSettings");
}

std::string utf8Path(const fs::path& path) {
    const auto utf8 = path.u8string();
    return std::string(utf8.begin(), utf8.end());
}

bool writeSettings(const fs::path& path, const std::string& text) {
    fs::path temporary = path;
    temporary += L".tmp";
    std::ofstream stream(temporary, std::ios::binary);
    stream << text;
    stream.close();
    std::error_code ec;
    if (stream) {
        fs::rename(temporary, path, ec);
        if (!ec) return true;
    }
    fs::remove(temporary, ec);
    return false;
}

std::string readSettings(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary);
    return stream ? std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()) : std::string{};
}

Layout* row(Widget* parent, Layout::Direction direction = Layout::Horizontal, int gap = 6) {
    auto layout = std::make_unique<Layout>(direction, Margins(6, 4, 6, 4), gap);
    auto* result = layout.get();
    parent->setLayout(std::move(layout));
    return result;
}

Button* action(Widget* host, Layout* layout, const std::string& text, std::function<void()> callback) {
    auto* button = new Button(text, host);
    button->setVariant(ButtonVariant::Ghost);
    button->clicked.connect(std::move(callback));
    if (layout) layout->addWidget(button);
    return button;
}

ComboBox* choice(Widget* host, Layout* layout, std::vector<std::string> items, int index,
                 std::function<void(int)> callback) {
    auto* combo = new ComboBox(host);
    combo->setItems(std::move(items));
    combo->setCurrentIndex(index);
    combo->currentIndexChanged.connect(std::move(callback));
    layout->addWidget(combo);
    return combo;
}

// 侧栏「图层」页里的图纸结构
class LayerTreeModel : public VectorTreeModel {
public:
    LayerTreeModel() {
        setColumnCount(2);
        const int drawing = addNode(0, "ISO-2026-0001");
        setIcon(drawing, IconId::File);
        const int group = addNode(drawing, "管线层");
        setIcon(group, IconId::Layers);
        for (auto name : {"底图", "管线", "标注", "焊口", "辅助线"}) {
            const int id = addNode(group, name);
            setText(id, "可见", 1);
        }
        const int lazy = addNode(0, "外部参照（点箭头加载）");
        setIcon(lazy, IconId::Folder);
        lazy_ = lazy;
        const int history = addNode(0, "历史版本");
        setIcon(history, IconId::Folder);
        for (int i = 1; i <= 12; ++i) {
            const int id = addNode(history, "V" + std::to_string(i));
            setText(id, "已归档", 1);
        }
        setAllCheckable(true);
        setCheckAggregation(true);
    }

    bool isLazy(int id) const override { return id == lazy_ && !loaded_; }

    void fetchChildren(int id) override {
        if (!isLazy(id)) return;
        loaded_ = true;
        const int child = addNode(id, "从数据源加载的参照");
        setText(child, "已加载", 1);
        setCheckable(child, true);
    }

private:
    int lazy_ = 0;
    bool loaded_ = false;
};

// 停靠面板「浏览器」里的表格
class PartsTableModel : public VectorTableModel {
public:
    PartsTableModel() {
        setColumnCount(5);
        setHeaders({"编号", "名称", "规格", "数量", "状态"});
        setRowCount(60);
        static const char* names[] = {"无缝钢管", "对焊弯头", "等径三通", "法兰盖", "螺栓组"};
        static const char* specs[] = {"DN200", "DN150", "DN100", "DN80", "M20×120"};
        for (int i = 0; i < 60; ++i) {
            setCell(i, 0, "EL-" + std::to_string(1000 + i));
            setCell(i, 1, names[i % 5]);
            setCell(i, 2, specs[i % 5]);
            setCell(i, 3, std::to_string(2 + i % 17));
            setCell(i, 4, (i % 4 == 0) ? "待校核" : "已校核");
        }
    }
};

class Workbench : public Window {
public:
    Workbench() : Window("NakedUI 工作台"), config_(configDirectory()) {
        setFrameless(!hasArg(L"--demo-native-frame"));
        setLayout(std::make_unique<Layout>(Layout::Vertical, Margins(0), 0));
        if (isFrameless()) titleBar_ = new TitleBar(title(), this);

        ribbon_ = new RibbonBar(this);
        buildRibbon();

        auto* body = new Widget(this);
        body->setLayout(std::make_unique<Layout>(Layout::Horizontal, Margins(6), 6));
        body_ = body;

        sidebar_ = new Sidebar(body);
        sidebar_->setExpandedWidth(dp(248));
        sidebar_->setPageCloseVisible(false);
        buildSidebar();

        auto* dockHost = new Widget(body);
        dockHost->setLayout(std::make_unique<Layout>(Layout::Vertical, Margins(0), 0));
        dock_ = new DockManager(dockHost);
        dockHost->layout()->addWidget(dock_, 1);
        body->layout()->addWidget(sidebar_);
        body->layout()->addWidget(dockHost, 1);

        status_ = new StatusBar(this);
        status_->showMessage("就绪：F5 保存布局，F9 恢复布局");

        layoutMain();
        buildPanels();
        addKeyListener([this](int key, int) {
            if (hasModalOverlay()) return false;
            if (key == VK_F5) { saveLayout(); return true; }
            if (key == VK_F9) { restoreLayout(); return true; }
            return false;
        });
    }

    void load() {
        initial_ = dock_->saveState();
        if (!hasArg(L"--demo-clean")) {
            const auto path = config_ / "layout.json";
            std::error_code ec;
            if (fs::is_regular_file(path, ec)) {
                message(dock_->loadStateFromFile(utf8Path(path)) ? "已恢复上次保存的布局" : "上次布局无效，已加载默认布局");
            }
            const auto perspectives = readSettings(config_ / "perspectives.json");
            if (!perspectives.empty() && !dock_->restorePerspectives(perspectives)) message("透视文件无效");
        }
        syncChrome();
        refreshPerspectives();
        if (hasArg(L"--demo-float")) dock_->floatDockArea(properties_ ? properties_->area() : nullptr);
        if (hasArg(L"--demo-autohide")) dock_->setDockAreaAutoHide(properties_ ? properties_->area() : nullptr, DockSide::Right);
        if (hasArg(L"--demo-tabs") && properties_ && properties_->area()) {
            for (int i = 1; i <= 8; ++i) {
                const auto label = "扩展面板 " + std::to_string(i);
                panel("extra" + std::to_string(i), label, IconId::File, page(label, "可编辑内容"),
                      DockSide::Center, properties_->area());
            }
        }
        if (hasArg(L"--demo-json")) message(dock_->restoreState(dock_->saveState()) ? "快照往返成功" : "快照恢复失败");
        // 换肤自检：命令行 --demo-dock-skin 或环境变量 NAKEDUI_DOCK_SKIN=1 都行
        // （验收脚本只设环境变量，省得和外层引号打架）
        if (hasArg(L"--demo-dock-skin") || std::getenv("NAKEDUI_DOCK_SKIN")) applyDockSkin();
        if (hasArg(L"--demo-itemview-skin") || std::getenv("NAKEDUI_ITEMVIEW_SKIN")) applyItemViewSkin();
        if (hasArg(L"--demo-save")) saveLayout();
        syncChrome();
    }

    // 换肤自检：给停靠区套一份高对比的自定义 DockStyle（L5 的"单实例 setStyle"）
    void applyDockSkin() {
        DockStyle s = resolveDock(theme());
        s.frameBg = Color(28, 34, 48);
        s.frameBorder = Color(96, 148, 255);
        s.frameRadius = 10;
        s.frameBorderWidth = 2;
        s.titleBg = Color(38, 48, 68);
        s.titleDivider = Color(72, 92, 130);
        s.titleBottomLine = Color(96, 148, 255);
        s.tabHover = Color(52, 66, 94);
        s.tabIndicator = Color(255, 214, 120);
        s.tabText = Color(178, 196, 226);
        s.tabTextActive = Color(255, 214, 120);
        s.tabIcon = Color(150, 172, 208);
        s.tabIconActive = Color(255, 214, 120);
        s.buttonHover = Color(62, 82, 118);
        s.buttonCloseHover = Color(210, 78, 78);
        s.buttonGlyph = Color(178, 196, 226);
        s.railBg = Color(32, 40, 56);
        s.railEdge = Color(96, 148, 255);
        s.railCellHover = Color(52, 66, 94);
        s.railText = Color(214, 228, 248);
        s.railIcon = Color(150, 172, 208);
        s.railActiveBar = Color(255, 214, 120);
        s.flyoutBg = Color(28, 34, 48);
        s.flyoutBorder = Color(96, 148, 255);
        s.flyoutHeaderBg = Color(38, 48, 68);
        s.flyoutHeaderText = Color(255, 214, 120);
        s.emptyBg = Color(24, 30, 42);
        s.emptyText = Color(140, 162, 196);
        s.floatTitleBg = Color(38, 48, 68);
        s.floatTitleText = Color(255, 214, 120);
        s.floatBorder = Color(96, 148, 255);
        s.floatButtonHover = Color(62, 82, 118);
        s.windowBg = Color(20, 25, 36);
        s.insertLine = Color(255, 214, 120);
        s.dropSlotFill = Color(96, 148, 255, 40);
        s.dropSlotEdge = Color(96, 148, 255, 190);
        s.previewLitBg = Color(96, 148, 255, 70);
        s.previewIdleBg = Color(150, 172, 208, 26);
        s.previewLitEdge = Color(96, 148, 255, 240);
        s.previewIdleEdge = Color(150, 172, 208, 130);
        s.previewLitGlyph = Color(255, 214, 120);
        s.previewIdleGlyph = Color(150, 172, 208, 140);
        dock_->setStyle(s);
        if (workspace_) workspace_->setStyle(s);
        message("已套用自定义 DockStyle");
    }

    // 族级样式自检：窗口级 ItemViewStyle 当"合并备用"，控件自己没 setStyle 时才生效
    void applyItemViewSkin() {
        ItemViewStyle iv = resolveItemView(theme());
        iv.headerBg = Color(46, 30, 66);
        iv.headerBottomLine = Color(214, 120, 255);
        iv.headerDivider = Color(120, 70, 150);
        iv.headerText = Color(240, 214, 255);
        iv.sortArrow = Color(255, 214, 120);
        iv.rowAlt = Color(46, 30, 66);
        iv.rowHover = Color(70, 44, 98);
        iv.rowSelected = Color(120, 70, 170);
        iv.rowCurrent = Color(88, 56, 124);
        iv.gridLine = Color(90, 60, 120);
        iv.text = Color(236, 226, 248);
        setItemViewStyle(iv);
        message("已套用窗口级 ItemViewStyle（族级备用外观）");
    }

private:
    void layoutMain() {
        auto* root = layout();
        root->clear();
        if (titleBar_) root->addWidget(titleBar_);
        root->addWidget(ribbon_);
        root->addWidget(body_, 1);
        root->addWidget(status_);
        root->apply(rect());
        update();
    }

    Widget* page(const std::string& name, const std::string& value) {
        auto* content = new Widget();
        auto* layout = row(content, Layout::Vertical);
        auto* label = new Label(name, content);
        label->setBold(true);
        layout->addWidget(label);
        auto* edit = new LineEdit(content);
        edit->setText(value);
        layout->addWidget(edit);
        layout->addWidget(new Widget(content), 1);
        return content;
    }

    DockWidget* panel(std::string id, const std::string& title, IconId icon, Widget* content,
                      DockSide side, DockArea* reference = nullptr) {
        auto* dock = new DockWidget(id, title);
        dock->setIcon(static_cast<int>(icon));
        dock->setContent(content);
        return dock_->addDockWidget(side, dock, reference);
    }

    // ---------------------------------------------------------------- 侧栏
    void buildSidebar() {
        // 页 1：图层树（TreeView + 过滤）
        auto* layers = new Widget();
        auto* layersLayout = row(layers, Layout::Vertical, 4);
        auto* search = new LineEdit(layers);
        search->setPlaceholder("过滤名称");
        layersLayout->addWidget(search);
        auto* tree = new TreeView(layers);
        tree->setModel(&filter_);
        tree->setAccessibleName("图层树");
        tree->setHeaderVisible(true);
        tree->setColumnTitle(0, "名称");
        tree->setColumnTitle(1, "状态");
        tree->setColumnWidth(1, 84);
        tree->setSelectionMode(TreeView::SelectionMode::Extended);
        tree->setEditable(true);
        tree->setDragDropEnabled(true);
        tree->setDefaultContextMenuEnabled(true);
        tree->setAlternatingRowColors(true);
        tree->setRootDecorationLines(true);
        tree->setGridLines(true, true);
        tree->editCommitted.connect([this](int id, int col, const std::string& value) { tree_.setText(id, value, col); });
        tree->nodeMoved.connect([this, tree](int id, int parent, int) {
            message("已将「" + std::string(tree->text(id)) + "」移到「" +
                    (parent ? std::string(tree->text(parent)) : std::string("根节点")) + "」下");
        });
        search->textChanged.connect([this, search](const std::string& text) {
            if (text.empty()) {
                filter_.setPredicate({});
                message("已清除过滤");
            } else {
                filter_.setPredicate([text](const TreeModel& source, int id) {
                    return source.cellText(id, 0).find(text) != std::string_view::npos;
                });
                message("过滤时保留命中项的祖先路径");
            }
        });
        layersLayout->addWidget(tree, 1);
        sidebar_->addPage(IconId::Layers, "图层", layers);

        // 页 2：属性表单
        auto* fields = new Widget();
        auto* propertyLayout = row(fields, Layout::Vertical, 6);
        auto* drawing = new LineEdit(fields);
        drawing->setText("ISO-2026-0001");
        auto* scale = new ComboBox(fields);
        scale->setItems({"1:25", "1:50", "1:100"});
        scale->setCurrentIndex(1);
        auto* weight = new LineEdit(fields);
        weight->setText("0.35 mm");
        auto* dimensions = new CheckBox("显示尺寸标注", fields);
        dimensions->setChecked(true);
        const std::pair<const char*, Widget*> items[] = {
            {"图号", drawing}, {"比例", scale}, {"线宽", weight}, {"选项", dimensions}};
        for (const auto& [label, control] : items) {
            auto* field = new Widget(fields);
            auto* tail = row(field);
            tail->addWidget(new Label(label, field));
            field->addChild(control);
            tail->addWidget(control, 1);
            propertyLayout->addWidget(field);
        }
        propertyLayout->addWidget(new Widget(fields), 1);
        sidebar_->addPage(IconId::Settings, "属性", fields);

        // 页 3：视图开关（手风琴：密度 / 行底色圆角 / 段间分割线 / 窄轨都能现场试）
        auto* toggles = new Widget();
        auto* toggleLayout = row(toggles, Layout::Vertical, 4);
        auto* accordion = new AccordionMenu(toggles);
        accordion->addSection("显示选项");
        accordion->addSection("捕捉设置");
        accordion->addSection("单位与精度");
        accordion->setSectionIcon(0, IconId::Eye);
        accordion->setSectionIcon(1, IconId::Grid);
        accordion->setSectionIcon(2, IconId::Settings);
        accordion->setDensity(AccordionMenu::Density::Comfortable);
        accordion->section(0)->addContentWidget(new CheckBox("显示网格", accordion->section(0)));
        accordion->section(0)->addContentWidget(new CheckBox("显示坐标轴", accordion->section(0)));
        accordion->section(1)->addContentWidget(new CheckBox("端点捕捉", accordion->section(1)));
        accordion->section(2)->addContentWidget(new Label("毫米 · 0.00", accordion->section(2)));
        toggleLayout->addWidget(accordion, 1);

        auto* densityRow = row(toggles, Layout::Horizontal, 6);
        auto* rail = action(toggles, densityRow, "窄轨", [this, accordion] {
            accordion->setCollapsed(!accordion->isCollapsed());
            message(accordion->isCollapsed()
                        ? "窄轨：整列只剩图标，点图标展开并切到该段"
                        : "已展开整列");
        });
        rail->setToolTip("收起成图标轨（宿主按 railWidth() 同步宽度）");
        choice(toggles, densityRow, {"Compact", "Normal", "Comfortable"}, 2, [accordion](int i) {
            accordion->setDensity(static_cast<AccordionMenu::Density>(i));
        });
        sidebar_->addPage(IconId::Menu, "视图", toggles);
        sidebar_->setCurrentIndex(0);
        sidebar_->setPageCloseVisible(false);   // 工作台侧栏页不关（页是固定的）
    }

    // ---------------------------------------------------------------- 功能区
    void buildRibbon() {
        auto* start = ribbon_->addPage("开始");
        const int file = start->addGroup("布局");
        start->addMediumButton(file, 1, "保存", IconId::Save);
        start->addMediumButton(file, 2, "恢复", IconId::Undo);
        start->addMediumButton(file, 3, "重置", IconId::Refresh);
        const int panels = start->addGroup("面板");
        start->addMediumButton(panels, 4, "浮出整组", IconId::External);
        start->addMediumButton(panels, 5, "自动隐藏", IconId::ArrowRight);
        start->addMediumButton(panels, 6, "面板列表", IconId::Menu);
        const int sidebar = start->addGroup("侧栏");
        start->addMediumButton(sidebar, 7, "收起侧栏", IconId::ChevronLeft);

        auto* insert = ribbon_->addPage("插入");
        const int content = insert->addGroup("内容");
        insert->addMediumButton(content, 11, "添加构件", IconId::Plus);
        insert->addMediumButton(content, 12, "查找", IconId::Search);

        auto* view = ribbon_->addPage("视图");
        const int themeGroup = view->addGroup("外观");
        view->addMediumButton(themeGroup, 21, "深色现代", IconId::Eye);
        view->addMediumButton(themeGroup, 22, "工业方角", IconId::Grid);
        view->addMediumButton(themeGroup, 25, "下一主题", IconId::Refresh);
        const int perspective = view->addGroup("透视");
        view->addMediumButton(perspective, 23, "存为透视", IconId::Save);
        view->addMediumButton(perspective, 24, "删除透视", IconId::Trash);

        ribbon_->pageCustomizeRequested.connect([this](int tab) {
            ribbon_->openCustomizeDialog(ribbon_->pageId(tab));
        });

        // 功能区按钮 -> 行为（页面级的 clicked 带命令 id，逻辑和上面的页面定义一一对应）
        const auto dispatch = [this](int id) {
            switch (id) {
                case 1: saveLayout(); break;
                case 2: restoreLayout(); break;
                case 3:
                    message(dock_->restoreState(initial_) ? "已还原默认布局" : "还原失败");
                    syncChrome();
                    break;
                case 4: floatGroup(); break;
                case 5:
                    if (auto* area = firstGroup()) {
                        if (dock_->isDockAreaAutoHidden(area)) dock_->restoreAutoHideDockArea(area);
                        else dock_->setDockAreaAutoHide(area);
                        syncChrome();
                    } else {
                        message("当前没有多页签区域");
                    }
                    break;
                case 6: runPanelMenu(); break;
                case 7:
                    sidebar_->toggleCollapsed();
                    message(sidebar_->isCollapsed() ? "侧栏已收起" : "侧栏已展开");
                    break;
                case 11: message("插入构件（示例）"); break;
                case 12: message("查找（示例）"); break;
                case 21: Application::instance().setTheme(Theme::darkModern()); break;
                case 22: Application::instance().setTheme(Theme::darkIndustrial()); break;
                case 25: {
                    static int themeIndex = 0;
                    themeIndex = (themeIndex + 1) % Theme::builtinThemeCount();
                    Application::instance().setTheme(Theme::builtinTheme(themeIndex));
                    message("主题：" + Theme::builtinThemeInfo(themeIndex).name);
                    break;
                }
                case 23: savePerspective(); break;
                case 24: removePerspective(); break;
                default: break;
            }
        };
        start->clicked.connect(dispatch);
        insert->clicked.connect(dispatch);
        view->clicked.connect(dispatch);
    }

    // ---------------------------------------------------------------- 停靠区
    void buildPanels() {
        // 中央：内层 DockManager 作为工作区（“画布”外壳里再装一套停靠世界），
    // 三篇文档是工作区里的 DockWidget，可以在工作区内拖动重排 / 停靠 / 劈分。
    workspace_ = new DockManager();
    dock_->setWorkspaceManager(workspace_);
    canvas_ = dock_->dockWidget(DockManager::CentralDockId);
    if (canvas_) {
        canvas_->setTitle("画布");
        canvas_->setIcon(static_cast<int>(IconId::File));
    }
    auto addDocument = [this](const char* id, const char* title, Widget* content, DockArea* ref) {
        auto* doc = new DockWidget(id, title);
        doc->setIcon(static_cast<int>(IconId::File));
        doc->setContent(content);
        return workspace_->addDockWidget(DockSide::Center, doc, ref);
    };
    auto* iso = addDocument("P-003", "P-003 管段 ISO 图",
                            page("P-003 · 600# · A335-P11", "管段长度 1240 mm，坡度 1:100。"), nullptr);
    addDocument("EL-002", "弯头 R=1.5D 详图", page("弯头 R=1.5D", "编号 EL-002"),
                iso && iso->area() ? iso->area() : nullptr);
    addDocument("SPEC-600", "等级库 600# 校核", page("等级库 600#", "校核状态：已复核"),
                iso && iso->area() ? iso->area() : nullptr);
    if (iso && iso->area()) iso->area()->setCurrentIndex(0);

        // 底部：输出日志
        auto* output = panel("output", "输出", IconId::Info, page("操作日志", "工作台已就绪"), DockSide::Bottom, canvas_->area());
        (void)output;

        auto* table = new TableView();
        table->setModel(&parts_);
        table->setHeaderVisible(true);
        table->setClickSortEnabled(true);
        table->setColumnWidth(0, 96);
        table->setColumnWidth(1, 120);
        table->setColumnWidth(2, 78);
        table->setColumnWidth(3, 56);
        table->setStretchLastSection(true);
        auto* browserHost = new Widget();
        auto* browserLayout = row(browserHost, Layout::Vertical, 4);
        auto* model = new ComboBox(browserHost);
        model->setItems({"模型空间", "布局 1 · A1 横", "布局 2 · A3 竖"});
        model->setCurrentIndex(0);
        browserLayout->addWidget(model);
        browserLayout->addWidget(table, 1);
        auto* browser = panel("browser", "浏览器", IconId::Folder, browserHost, DockSide::Right, canvas_->area());

        // 属性与浏览器同组（页签并排），不额外再开一列
        auto* fields = new Widget();
        auto* propertyLayout = row(fields, Layout::Vertical, 6);
        auto* drawing = new LineEdit(fields);
        drawing->setText("ISO-2026-0001");
        auto* weight = new LineEdit(fields);
        weight->setText("0.35 mm");
        const std::pair<const char*, Widget*> items[] = {{"图号", drawing}, {"线宽", weight}};
        for (const auto& [label, control] : items) {
            auto* field = new Widget(fields);
            auto* tail = row(field);
            tail->addWidget(new Label(label, field));
            field->addChild(control);
            tail->addWidget(control, 1);
            propertyLayout->addWidget(field);
        }
        propertyLayout->addWidget(new Widget(fields), 1);
        properties_ = panel("props", "属性", IconId::Settings, fields, DockSide::Center, browser->area());
        auto* history = panel("history", "历史", IconId::Info, page("最近操作", "打开图纸"), DockSide::Center, properties_->area());
        history->close();

        dock_->setCentralDockWidget(canvas_);
        syncChrome();

        dock_->setTitleBarButtonFactory([this](DockArea* area) {
            auto* menu = new Button("•••");
            menu->setVariant(ButtonVariant::Ghost);
            menu->setToolTip("面板菜单");
            menu->clicked.connect([this, area, menu] {
                dock_->showDockContextMenu(area->currentDock(), menu->mapToGlobal(Point(0, menu->height())));
            });
            return std::vector<Widget*>{menu};
        });
    }

    void runPanelMenu() {
        std::vector<MenuItem> items;
        const auto pages = dock_->dockWidgets();
        for (int i = 0; i < static_cast<int>(pages.size()); ++i) {
            MenuItem item;
            item.label = pages[i]->title();
            item.id = i;
            items.push_back(item);
        }
        if (auto* menu = Menu::popupAt(ribbon_, Rect(0, ribbon_->height(), 1, 1), items)) {
            menu->triggered.connect([this, pages](int index) {
                DockWidget* page = pages.at(index);
                page->toggleView(true);
                if (page->area()) page->area()->setCurrentIndex(page->area()->indexOf(page));
                if (auto* host = page->window(); host && host != this) host->raiseToFront();
                syncChrome();
            });
        }
    }

    DockArea* firstGroup() const {
        for (DockArea* area : dock_->container()->areas()) {
            if (area->count() > 1 && !dock_->isCentralArea(area)) return area;
        }
        for (DockWidget* dock : dock_->dockWidgets()) {
            if (dock->area() && dock->area()->count() > 1 && dock_->isDockAreaAutoHidden(dock->area())) return dock->area();
        }
        return nullptr;
    }

    void floatGroup() {
        if (auto* area = firstGroup()) dock_->floatDockArea(area);
        else message("当前没有多页签区域");
    }

    bool createConfig() const {
        std::error_code ec;
        fs::create_directories(config_, ec);
        return !ec;
    }

    void saveLayout() {
        message(createConfig() && dock_->saveStateToFile(utf8Path(config_ / "layout.json"))
            ? "布局已保存" : "布局写入失败");
    }

    void restoreLayout() {
        std::error_code ec;
        const auto path = config_ / "layout.json";
        const bool saved = fs::is_regular_file(path, ec);
        message(saved ? (dock_->loadStateFromFile(utf8Path(path)) ? "已恢复布局" : "布局文件无效")
                      : "没有可恢复的布局");
        syncChrome();
    }

    void savePerspective() {
        const std::string name = "透视 " + std::to_string(dock_->perspectives().size() + 1);
        dock_->addPerspective(name);
        message(createConfig() && writeSettings(config_ / "perspectives.json", dock_->savePerspectives())
                    ? "已存为「" + name + "」" : "透视写入失败");
        refreshPerspectives();
    }

    void removePerspective() {
        const auto names = dock_->perspectives();
        if (names.empty()) {
            message("还没有保存过透视");
            return;
        }
        dock_->removePerspective(names.back());
        message(createConfig() && writeSettings(config_ / "perspectives.json", dock_->savePerspectives())
                    ? "已删除「" + names.back() + "」" : "透视写入失败");
        refreshPerspectives();
    }

    void refreshPerspectives() {
        const auto names = dock_->perspectives();
        message(names.empty() ? std::string("透视：暂无") : "透视：" + std::to_string(names.size()) + " 个");
    }

    void syncChrome() {
        if (canvas_ && canvas_->area()) canvas_->area()->setTitleBarVisible(!dock_->isCentralArea(canvas_->area()));
    }

    void message(const std::string& text) {
        if (status_) status_->showMessage(text);
    }

    fs::path config_;
    std::string initial_;
    LayerTreeModel tree_;
    FilterTreeModel filter_{&tree_};
    PartsTableModel parts_;
    TitleBar* titleBar_ = nullptr;
    RibbonBar* ribbon_ = nullptr;
    Widget* body_ = nullptr;
    Sidebar* sidebar_ = nullptr;
    DockManager* dock_ = nullptr;
    DockManager* workspace_ = nullptr;
    DockWidget* canvas_ = nullptr;
    DockWidget* properties_ = nullptr;
    StatusBar* status_ = nullptr;
};

} // namespace

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    auto& app = Application::instance();
    if (!app.init()) return 1;
    Workbench demo;
    demo.setGeometry(Rect(0, 0, static_cast<int>(1255 * demo.scaleFactor()), demo.dp(827)));
    demo.centerOnScreen();
    demo.show();
    Timer setup(40, [&demo] { demo.load(); });
    return app.exec();
}

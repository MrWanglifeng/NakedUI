#include "nakedui/nakedui.h"
#include "nakedui/widgets/dialog.h"
#include "nakedui/widgets/dockarea.h"
#include "nakedui/widgets/dockcontainer.h"
#include "nakedui/widgets/dockmanager.h"
#include "nakedui/widgets/dockwidget.h"
#include "nakedui/widgets/splitter.h"
#include "nakedui/widgets/toast.h"

#include <windows.h>

#include <filesystem>
#include <fstream>
#include <cwctype>
#include <memory>
#include <string>
#include <string_view>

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
    if (count > 0 && count < value.size()) return fs::path(value.substr(0, count)) / L"NakedUI" / L"DockDemo";
    return fs::path(L"DockDemoSettings");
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

Theme dockTheme(bool dark) {
    auto tone = [dark](unsigned day, unsigned night) { return Color::fromHex(dark ? night : day); };
    Theme theme = Theme::darkModern();
    theme.windowBackground = tone(0xFDFDFE, 0x1F2122);
    theme.surface = tone(0xFDFDFE, 0x1F2122);
    theme.surfaceAlt = tone(0xE5EAF0, 0x25282A);
    theme.border = tone(0xCFD6E0, 0x3E444B);
    theme.borderStrong = tone(0xB6C2D2, 0x4B545C);
    theme.windowFrame = theme.border;
    theme.textPrimary = tone(0x1E2329, 0xE8EBEF);
    theme.textSecondary = tone(0x465976, 0xBFC8D2);
    theme.textDisabled = tone(0x8794A6, 0x858C93);
    theme.controlBg = tone(0xEEF3F9, 0x2C2F33);
    theme.controlHover = tone(0xE8EEF6, 0x34383C);
    theme.controlPressed = tone(0xD5E2F2, 0x41464B);
    theme.track = theme.controlBg;
    theme.knob = theme.textPrimary;
    theme.controlHeight = 28;
    theme.fontNormal = 9;
    theme.radiusSmall = 4;
    theme.radius = 4;
    theme.setAccent(tone(0x236AC7, 0x859FB7));
    theme.textOnAccent = tone(0xFFFFFF, 0x14171A);
    theme.accentText = theme.textOnAccent;
    return theme;
}

Layout* row(Widget* parent, Layout::Direction direction = Layout::Horizontal) {
    auto layout = std::make_unique<Layout>(direction, Margins(6, 3, 6, 3), 6);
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

class DockDemo : public Window {
public:
    DockDemo() : Window("NakedUI Dock 示例"), config_(configDirectory()) {
        setFrameless(!hasArg(L"--demo-native-frame"));
        setLayout(std::make_unique<Layout>(Layout::Vertical, Margins(7, 0, 7, 4), 0));
        if (isFrameless()) {
            titleBar_ = new TitleBar(title(), this);
            titleBar_->setBarHeight(34);
        }
        actions_ = new Widget(this);
        options_ = new Widget(this);
        actions_->setMinimumSize(Size(0, dp(45)));
        dockHost_ = new Widget(this);
        dockHost_->setLayout(std::make_unique<Layout>(Layout::Vertical, Margins(8, 8, 8, 5), 0));
        dock_ = new DockManager(dockHost_);
        dockHost_->layout()->addWidget(dock_, 1);
        buildPanels();
        buildActions(actions_, options_);
        status_ = new Label("就绪", this);
        status_->setMinimumSize(Size(0, dp(30)));
        layoutMain(false);
        addKeyListener([this](int key, int) {
            if (hasModalOverlay()) return false;
            if (key == VK_F5) { saveLayout(); return true; }
            if (key == VK_F9) { restoreLayout(); return true; }
            return false;
        });
    }

    void load() {
        if (auto* columns = dynamic_cast<Splitter*>(canvas_->area()->parent())) {
            if (columns->count() == 3) columns->setSizes({300, 720, 300});
            if (auto* rows = dynamic_cast<Splitter*>(columns->parent()); rows && rows->count() == 2) {
                rows->setSizes({620, 200});
            }
        }
        initial_ = dock_->saveState();
        if (!hasArg(L"--demo-clean")) {
            const auto path = config_ / "layout.json";
            std::error_code ec;
            if (fs::is_regular_file(path, ec)) {
                message(dock_->loadStateFromFile(utf8Path(path)) ? "已恢复上次保存的布局" : "上次布局无效，已加载默认布局");
            } else if (fs::is_regular_file("dock_layout.json", ec)) {
                message(dock_->loadStateFromFile("dock_layout.json") ? "已读取旧版 dock_layout.json" : "旧版布局无法读取");
            }
            const auto perspectives = readSettings(config_ / "perspectives.json");
            if (!perspectives.empty() && !dock_->restorePerspectives(perspectives)) message("透视文件无效");
        }
        syncChrome();
        refreshPerspectives();
        if (hasArg(L"--demo-float")) dock_->floatDockArea(properties_->area());
        if (hasArg(L"--demo-float-group")) floatGroup();
        if (hasArg(L"--demo-autohide")) dock_->setDockAreaAutoHide(properties_->area(), DockSide::Right);
        if (hasArg(L"--demo-empty")) dock_->clearLayout();
        if (hasArg(L"--demo-tabs") && properties_->area()) {
            for (int i = 1; i <= 8; ++i) {
                const auto label = "扩展面板 " + std::to_string(i);
                panel("extra" + std::to_string(i), label, IconId::File, page(label, "可编辑内容"),
                      DockSide::Center, properties_->area());
            }
        }
        if (hasArg(L"--demo-json")) message(dock_->restoreState(dock_->saveState()) ? "快照往返成功" : "快照恢复失败");
        if (hasArg(L"--demo-save")) saveLayout();
        if (hasArg(L"--demo-toast")) Toast::success(this, "布局示例已就绪");
        if (hasArg(L"--demo-dialog")) {
            auto* dialog = new Dialog(this, "停靠布局");
            dialog->setMessage("按 Esc 或点击关闭返回停靠演示。");
            dialog->addButton("关闭", ButtonVariant::Primary, {});
            dialog->open();
        }
        syncChrome();
    }

private:
    void layoutMain(bool showOptions) {
        options_->setVisible(showOptions);
        auto* root = layout();
        root->clear();
        if (titleBar_) root->addWidget(titleBar_);
        root->addWidget(actions_);
        if (showOptions) root->addWidget(options_);
        root->addWidget(dockHost_, 1);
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

    void buildPanels() {
        auto* output = panel("output", "输出", IconId::Info, page("操作日志", "Dock 示例已就绪"), DockSide::Bottom);
        auto* layersContent = new Panel();
        auto* layerLayout = row(layersContent, Layout::Vertical);
        for (auto name : {"底图", "管线", "标注", "焊口", "辅助线"}) {
            auto* layer = new CheckBox(name, layersContent);
            layer->setChecked(true);
            layerLayout->addWidget(layer);
        }
        layerLayout->addWidget(new Widget(layersContent), 1);
        auto* layers = panel("project", "图层", IconId::Layers, layersContent, DockSide::Top, output->area());
        auto* documents = new TabWidget();
        documents->addTab("P-003 管段 ISO 图", page("P-003 · 600# · A335-P11", "管段长度 1240 mm，坡度 1:100。"));
        documents->addTab("弯头 R=1.5D 详图", page("弯头 R=1.5D", "编号 EL-002"));
        documents->addTab("等级库 600# 校核", page("等级库 600#", "校核状态：已复核"));
        documents->setCurrentIndex(0);
        canvas_ = panel(DockManager::CentralDockId, "画布", IconId::File, documents, DockSide::Right, layers->area());
        auto* fields = new Widget();
        auto* propertyLayout = row(fields, Layout::Vertical);
        auto* drawing = new LineEdit();
        drawing->setText("ISO-2026-0001");
        auto* scale = new ComboBox();
        scale->setItems({"1:25", "1:50", "1:100"});
        scale->setCurrentIndex(1);
        auto* weight = new LineEdit();
        weight->setText("0.35 mm");
        auto* dimensions = new CheckBox("显示尺寸标注");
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
        properties_ = panel("props", "属性", IconId::Settings, fields, DockSide::Right, canvas_->area());
        auto* browser = new Widget();
        auto* browserLayout = row(browser, Layout::Vertical);
        auto* model = new ComboBox(browser);
        model->setItems({"模型空间", "布局 1 · A1 横", "布局 2 · A3 竖"});
        model->setCurrentIndex(0);
        browserLayout->addWidget(model);
        browserLayout->addWidget(new Widget(browser), 1);
        panel("layers", "浏览器", IconId::Folder, browser, DockSide::Center, layers->area());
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

    void buildActions(Widget* actions, Widget* options) {
        auto* primary = row(actions);
        action(actions, primary, "保存布局", [this] { saveLayout(); });
        action(actions, primary, "恢复布局", [this] { restoreLayout(); });
        action(actions, primary, "重置布局", [this] {
            message(dock_->restoreState(initial_) ? "已还原默认布局" : "还原失败");
            syncChrome();
        });
        auto* workspace = action(actions, primary, "工作区", [this] {
            dock_->setCentralDockWidget(dock_->isCentralArea(canvas_->area()) ? nullptr : canvas_);
            syncChrome();
        });
        workspace->setToolTip("固定或解开中央画布");
        action(actions, primary, "浮出整组", [this] { floatGroup(); });
        action(actions, primary, "自动隐藏整组", [this] {
            if (auto* area = firstGroup()) {
                if (dock_->isDockAreaAutoHidden(area)) dock_->restoreAutoHideDockArea(area);
                else dock_->setDockAreaAutoHide(area);
            }
        });
        action(actions, primary, "面板", [this, actions] {
            std::vector<MenuItem> items;
            const auto pages = dock_->dockWidgets();
            for (int i = 0; i < static_cast<int>(pages.size()); ++i) {
                MenuItem item;
                item.label = pages[i]->title();
                item.id = i;
                items.push_back(item);
            }
            if (auto* menu = Menu::popupAt(actions, Rect(0, actions->height(), 1, 1), items)) {
                menu->triggered.connect([this, pages](int index) {
                    DockWidget* page = pages.at(index);
                    page->toggleView(true);
                    if (page->area()) page->area()->setCurrentIndex(page->area()->indexOf(page));
                    if (auto* host = page->window(); host && host != this) host->raiseToFront();
                    syncChrome();
                });
            }
        });
        choice(actions, primary, {"Azure（亮）", "Obsidian（暗）"}, hasArg(L"--demo-dark") ? 1 : 0,
               [](int index) { Application::instance().setTheme(dockTheme(index == 1)); });
        primary->addWidget(new Widget(actions), 1);
        auto* more = action(actions, primary, "»", [this] { layoutMain(!options_->isVisible()); });
        more->setToolTip("自动隐藏设置和布局透视");

        auto* settings = row(options);
        choice(options, settings, {"图标+文字", "仅文字", "仅图标"}, 0,
               [this](int i) { dock_->setAutoHideLabelMode(static_cast<DockAutoHideLabelMode>(i)); });
        choice(options, settings, {"跟随边", "横排", "竖排"}, 0,
               [this](int i) { dock_->setAutoHideTabOrientation(static_cast<DockAutoHideTabOrientation>(i)); });
        choice(options, settings, {"每组一格", "每面板一格"}, 1,
               [this](int i) { dock_->setAutoHideTabMode(static_cast<DockAutoHideTabMode>(i)); });
        choice(options, settings, {"弹出层可调尺寸", "固定弹出尺寸"}, 0,
               [this](int i) { dock_->setAutoHideFlyoutResizable(i == 0); });
        name_ = new LineEdit(options);
        name_->setPlaceholder("透视名称");
        settings->addWidget(name_, 1);
        action(options, settings, "存为透视", [this] {
            if (name_->text().empty()) { message("请输入透视名称"); return; }
            dock_->addPerspective(name_->text());
            refreshPerspectives();
            message(savePerspectiveFile() ? "透视已保存" : "透视写入失败");
        });
        perspectives_ = choice(options, settings, {"选择透视"}, 0, [this](int i) {
            if (i <= 0) return;
            message(dock_->restorePerspective(perspectives_->currentText()) ? "已切换布局透视" : "透视恢复失败");
            syncChrome();
        });
        action(options, settings, "删除透视", [this] {
            if (perspectives_->currentIndex() <= 0) return;
            dock_->removePerspective(perspectives_->currentText());
            refreshPerspectives();
            message(savePerspectiveFile() ? "透视已删除" : "透视写入失败");
        });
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
        message((saved ? dock_->loadStateFromFile(utf8Path(path)) : dock_->loadStateFromFile("dock_layout.json"))
            ? "已恢复布局" : "没有可恢复的布局");
        syncChrome();
    }

    void refreshPerspectives() {
        auto names = dock_->perspectives();
        names.insert(names.begin(), "选择透视");
        perspectives_->setItems(std::move(names));
        perspectives_->setCurrentIndex(0);
    }

    bool savePerspectiveFile() {
        return createConfig() && writeSettings(config_ / "perspectives.json", dock_->savePerspectives());
    }

    void syncChrome() {
        if (canvas_ && canvas_->area()) canvas_->area()->setTitleBarVisible(!dock_->isCentralArea(canvas_->area()));
    }

    void message(const std::string& text) {
        if (status_) status_->setText(text);
    }

    fs::path config_;
    std::string initial_;
    TitleBar* titleBar_ = nullptr;
    Widget* actions_ = nullptr;
    Widget* options_ = nullptr;
    Widget* dockHost_ = nullptr;
    DockManager* dock_ = nullptr;
    DockWidget* canvas_ = nullptr;
    DockWidget* properties_ = nullptr;
    Label* status_ = nullptr;
    LineEdit* name_ = nullptr;
    ComboBox* perspectives_ = nullptr;
};

} // namespace

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    auto& app = Application::instance();
    if (!app.init()) return 1;
    app.setTheme(dockTheme(hasArg(L"--demo-dark")));
    DockDemo demo;
    demo.setGeometry(Rect(0, 0, static_cast<int>(1255 * demo.scaleFactor()), demo.dp(827)));
    demo.centerOnScreen();
    demo.show();
    Timer setup(40, [&demo] { demo.load(); });
    return app.exec();
}

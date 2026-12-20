#include "file_picker_showcase.h"
#include "nakedui/nakedui.h"

#include <memory>
#include <utility>

namespace gallery {
namespace {

using namespace nui;

Panel* section(const std::string& title) {
    auto* panel = new Panel();
    panel->setLayout(std::make_unique<Layout>(Layout::Vertical, Margins(18, 14, 18, 14), 8));
    auto* heading = new Label(title, panel);
    heading->setBold(true);
    heading->setFontSize(13);
    panel->layout()->addWidget(heading);
    return panel;
}

Widget* row(Widget& parent) {
    auto* content = new Widget(&parent);
    content->setLayout(std::make_unique<Layout>(Layout::Horizontal, Margins(0), 8));
    parent.layout()->addWidget(content);
    return content;
}

void action(Widget& parent, const std::string& label, std::function<void()> invoke) {
    auto* button = new Button(label, &parent);
    button->clicked.connect(std::move(invoke));
    parent.layout()->addWidget(button);
}

void editPreset(Window* owner, Label* output, DialogPresentation presentation) {
    if (!owner) return;
    auto* dialog = new Dialog(owner, "新建绘图预设");
    auto* form = new Widget();
    form->setLayout(std::make_unique<Layout>(Layout::Vertical, Margins(0), 8));
    auto* name = new LineEdit(form);
    name->setAccessibleLabel("预设名称");
    name->setPlaceholder("预设名称");
    name->setText("二维绘图");
    form->layout()->addWidget(name);
    auto* font = new FontComboBox(form);
    font->setAccessibleLabel("标注字体");
    font->setCurrentFamily(theme().fontFamily);
    form->layout()->addWidget(font);
    auto* snap = new Switch("开启对象捕捉", form);
    snap->setChecked(true);
    form->layout()->addWidget(snap);
    dialog->setContent(form);
    dialog->setBodyScrollable(true);
    dialog->addButton("取消", ButtonVariant::Secondary);
    dialog->addButton("应用", ButtonVariant::Primary);
    dialog->setButtonEnabled(1, !name->text().empty());
    name->textChanged.connect([dialog](const std::string& value) { dialog->setButtonEnabled(1, !value.empty()); });
    dialog->finished.connect(output->guard(), [output, name, font, snap](int result) {
        if (result != 1) {
            output->setText("已取消预设");
            return;
        }
        output->setText(name->text() + " · " + font->currentFamily() +
                        (snap->isChecked() ? " · 对象捕捉已开启" : " · 对象捕捉已关闭"));
    });
    dialog->open(presentation);
}

class MotionPreview final : public Widget {
public:
    explicit MotionPreview(Widget* parent) : Widget(parent) {}
    Size sizeHint() const override { return Size(dp(160), dp(70)); }

    void toggle() {
        selected_ = !selected_;
        anim::transition(this, progress_, selected_ ? 1.f : 0.f,
                         theme().motionLayoutMs, theme().motionStandard);
        update();
    }

    void paint(Canvas& canvas) override {
        const Rect area = rect().adjusted(dp(12), dp(8), -dp(12), -dp(8));
        if (area.isEmpty()) return;
        canvas.fillRoundRect(area, dp(12), theme().surfaceAlt);
        const int size = std::min(area.h - dp(8), dp(36));
        if (size <= 0) return;
        const auto travel = std::max(0, area.w - size - dp(16));
        const Rect tile(area.x + dp(8) + static_cast<int>(travel * progress_),
                        area.y + (area.h - size) / 2, size, size);
        Canvas::ShadowSpec shadow;
        shadow.blur = static_cast<float>(dp(7));
        shadow.dy = static_cast<float>(dp(2));
        canvas.drawShadow(tile, dp(8), shadow);
        canvas.fillRoundRect(tile, dp(8), anim::lerp(theme().controlHover, theme().accent, progress_));
    }

private:
    bool selected_ = false;
    float progress_ = 0.f;
};

std::unique_ptr<Window> makeWorkspace() {
    auto window = std::make_unique<Window>("NakedUI · 绘图工作台");
    auto* owner = window.get();
    owner->setFrameless(true);
    owner->setLayout(std::make_unique<Layout>(Layout::Vertical, Margins(0), 0));
    auto* form = new RibbonForm(owner);
    form->setTitle(owner->title());
    owner->layout()->addWidget(form, 1);
    auto* ribbon = form->ribbonBar();
    auto* page = ribbon->addPage("开始");
    const int commands = page->addGroup("工作台");
    page->addLargeButton(commands, 1, "打开", IconId::Folder);
    page->addLargeButton(commands, 2, "恢复布局", IconId::Refresh);
    form->setQuickAccessCommands({1});

    auto* workspace = new Widget();
    workspace->setLayout(std::make_unique<Layout>(Layout::Vertical, Margins(0), 0));
    auto* dock = new DockManager(workspace);
    auto* status = new StatusBar(workspace);
    status->showMessage("可拖动面板页签进行停靠或浮出");
    workspace->layout()->addWidget(dock, 1);
    workspace->layout()->addWidget(status);
    form->setWorkspaceWidget(workspace);

    auto* document = new DockWidget("document", "说明");
    auto* notes = new PlainTextEdit();
    notes->setPlainText("绘图工作台\n\n从左侧树选择图层。把右侧属性面板拖出窗口，再停回。\n"
                        "用 Ribbon 恢复初始布局，或从快速访问栏打开文件。\n");
    document->setContent(notes);
    dock->addDockWidget(DockSide::Center, document);
    dock->setCentralDockWidget(document);

    auto* tree = new TreeView();
    tree->setAccessibleName("图层");
    const int layers = tree->addNode(0, "楼层");
    tree->addNode(layers, "地面");
    tree->addNode(layers, "墙体");
    const int annotations = tree->addNode(layers, "标注");
    tree->setExpanded(layers, true);
    tree->currentChanged.connect([tree, status](int id) { if (id) status->showMessage("当前图层 · " + tree->text(id)); });
    auto* browser = new DockWidget("layers", "图层");
    browser->setContent(tree);
    dock->addDockWidget(DockSide::Left, browser, document->area());

    auto* inspector = new DockWidget("properties", "属性");
    auto* fields = section("标注属性");
    auto* font = new FontComboBox(fields);
    font->setCurrentFamily(theme().fontFamily);
    font->familyChanged.connect([notes, status](const std::string& family) {
        auto custom = notes->theme();
        custom.fontFamily = family;
        notes->setThemeOverride(custom);
        status->showMessage("工作区字体 · " + family);
    });
    fields->layout()->addWidget(font);
    auto* visible = new Switch("显示标注", fields);
    visible->setChecked(true);
    visible->toggled.connect([tree, annotations, status](bool on) {
        tree->setDim(annotations, !on);
        status->showMessage(on ? "标注图层已启用" : "标注图层已淡化");
    });
    fields->layout()->addWidget(visible);
    fields->layout()->addStretch(1);
    inspector->setContent(fields);
    dock->addDockWidget(DockSide::Right, inspector, document->area());

    const auto invoke = [owner, dock, status](int command) {
        if (command == 2 && dock->restorePerspective("初始布局")) status->showMessage("已恢复初始布局");
        if (command != 1) return;
        FileDialogOptions options;
        options.presentation = DialogPresentation::NativeWindow;
        showFileDialog(owner, std::move(options), [life = status->guard(), status](auto files) {
            if (life.alive() && !files.empty()) status->showMessage(files.front());
        });
    };
    page->clicked.connect(invoke);
    form->quickAccessBar()->clicked.connect(invoke);
    owner->resize(1040, 680);
    owner->centerOnScreen();
    owner->show();
    dock->addPerspective("初始布局");
    return window;
}

} // namespace

nui::Panel* makeDialogShowcase() {
    using namespace nui;
    auto* panel = section("表单对话框与文件浏览器");
    auto* actions = row(*panel);
    auto* output = new Label("选择方式并打开示例", panel);
    output->setWordWrap(true);
    action(*actions, "窗口内表单", [panel, output] { editPreset(panel->window(), output, DialogPresentation::Overlay); });
    action(*actions, "独立模态表单", [panel, output] { editPreset(panel->window(), output, DialogPresentation::NativeWindow); });
    actions->layout()->addStretch(1);

    auto* fileRow = row(*panel);
    auto* presentation = new ComboBox(fileRow);
    presentation->setItems({"自绘独立窗口", "窗口内浮层", "Windows 原生"});
    presentation->setCurrentIndex(0);
    presentation->setAccessibleLabel("文件浏览器窗口形式");
    fileRow->layout()->addWidget(presentation);
    const auto choose = [panel, output, presentation](FileDialogMode mode) {
        const auto life = output->guard();
        const auto display = presentation->currentIndex() == 0 ? FileDialog::CustomWindow
            : presentation->currentIndex() == 1 ? FileDialog::Overlay : FileDialog::SystemNative;
        const std::string filter = "所有文件 (*.*);;文本文档 (*.txt *.md);;图片 (*.png *.jpg *.bmp)";
        std::vector<std::string> paths;
        std::string path;
        switch (mode) {
        case FileDialogMode::OpenFile:
            path = FileDialog::getOpenFileName(panel, "打开", {}, filter, display);
            break;
        case FileDialogMode::OpenFiles:
            paths = FileDialog::getOpenFileNames(panel, "打开多个文件", {}, filter, display);
            break;
        case FileDialogMode::SaveFile:
            path = FileDialog::getSaveFileName(panel, "另存为", "绘图预设", "文本文档 (*.txt);;所有文件 (*.*)", display);
            break;
        case FileDialogMode::SelectDirectory:
            path = FileDialog::getExistingDirectory(panel, display);
            break;
        }
        if (!life.alive()) return;
        if (!path.empty()) paths.push_back(path);
        output->setText(paths.empty() ? "已取消文件选择" : std::to_string(paths.size()) + " 项 · " + paths.front());
    };
    action(*fileRow, "打开", [choose] { choose(FileDialogMode::OpenFile); });
    action(*fileRow, "多选", [choose] { choose(FileDialogMode::OpenFiles); });
    action(*fileRow, "另存为", [choose] { choose(FileDialogMode::SaveFile); });
    action(*fileRow, "选择目录", [choose] { choose(FileDialogMode::SelectDirectory); });
    fileRow->layout()->addStretch(1);
    panel->layout()->addWidget(output);
    return panel;
}

nui::Panel* makeEffectsShowcase(nui::Window& window) {
    using namespace nui;
    auto* panel = section("动画与窗体材质");
    auto* controls = row(*panel);
    auto* preview = new MotionPreview(panel);
    auto* chrome = new ComboBox(controls);
    chrome->setItems({"实色窗口", "窗后高斯模糊", "系统亚克力"});
    chrome->setCurrentIndex(0);
    chrome->setAccessibleLabel("窗体材质");
    chrome->currentIndexChanged.connect([&window](int index) {
        window.setBackdropBlur(index == 1);
        window.setAcrylicBackdrop(index == 2);
    });
    controls->layout()->addWidget(chrome);
    auto* reduce = new Switch("减少动效", controls);
    reduce->setChecked(Application::instance().reducedMotion());
    reduce->toggled.connect([](bool on) { Application::instance().setReducedMotion(on); });
    controls->layout()->addWidget(reduce);
    action(*controls, "切换动画方向", [preview] { preview->toggle(); });
    controls->layout()->addStretch(1);
    panel->layout()->addWidget(preview);

    auto* opacityRow = row(*panel);
    auto* value = new Label("窗体透明度 100%", opacityRow);
    opacityRow->layout()->addWidget(value);
    auto* opacity = new Slider(opacityRow);
    opacity->setAccessibleLabel("窗体透明度");
    opacity->setRange(65, 100);
    opacity->setValue(100);
    opacity->valueChanged.connect([value, &window](int percent) {
        window.setOpacity(static_cast<float>(percent) / 100.f);
        value->setText("窗体透明度 " + std::to_string(percent) + "%");
    });
    opacityRow->layout()->addWidget(opacity, 1);
    return panel;
}

nui::Panel* makeWorkspaceShowcase() {
    using namespace nui;
    auto* panel = section("Ribbon 工作台");
    auto* actions = row(*panel);
    auto workspace = std::make_shared<std::unique_ptr<Window>>();
    action(*actions, "打开绘图工作台", [workspace] {
        if (*workspace && (*workspace)->isShown()) (*workspace)->raiseToFront();
        else *workspace = makeWorkspace();
    });
    actions->layout()->addStretch(1);
    return panel;
}

} // namespace gallery

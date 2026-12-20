// 独立示例：手风琴菜单 + 右侧工作区
//
// 版式对齐 PipeUI 示例项目：左侧 AccordionMenu 占据整个窗体高度（Flat 外观、可收成图标窄轨），
// 右侧是随菜单项切换内容的工作区，底部带状态栏。
#include "ui_helpers.h"
#include "demo_app.h"

#include <memory>
#include <string>

using namespace nui;

namespace demo {
namespace {

struct AccState {
    std::string active = "文件 / 新建图纸";
    bool grid = true;
    bool snap = true;
    bool ruler = true;
    int lineWidth = 35;   // 0.35 mm
};

class WorkspaceCanvas final : public Widget {
public:
    WorkspaceCanvas(std::shared_ptr<AccState> state, Widget* parent = nullptr)
        : Widget(parent), state_(std::move(state)) {
        setMinimumSize(Size(dp(320), dp(240)));
    }

    void paint(Canvas& c) override {
        const Theme& t = theme();
        const Rect r = rect();
        Window* win = window();
        const bool acrylic = win && win->acrylicBackdropActive();
        c.fillRect(r, acrylic ? win->acrylicTint(t.surfaceAlt, 0.46f) : t.surfaceAlt);

        if (state_->grid) {
            const int step = dp(24);
            const Color grid = t.border.withAlpha(75);
            for (int x = 0; x < width(); x += step) c.fillRect(Rect(x, 0, 1, height()), grid);
            for (int y = 0; y < height(); y += step) c.fillRect(Rect(0, y, width(), 1), grid);
        }

        if (state_->ruler) {
            const int band = dp(22);
            const Color bandBg = acrylic ? win->acrylicTint(t.surface, 0.58f) : t.surface;
            c.fillRect(Rect(0, 0, width(), band), bandBg);
            c.fillRect(Rect(0, 0, band, height()), bandBg);
            c.fillRect(Rect(0, band, width(), 1), t.border);
            c.fillRect(Rect(band, 0, 1, height()), t.border);
            c.setFont(FontSpec{t.fontFamily, t.fontSmall, false, false});
            for (int x = band; x < width(); x += dp(48)) {
                c.fillRect(Rect(x, band - dp(6), 1, dp(6)), t.borderStrong);
                c.drawText(Rect(x + dp(4), 0, dp(42), band), std::to_string(x / dp(48) * 10), t.textDisabled,
                           AlignLeft | AlignVCenter);
            }
            for (int y = band; y < height(); y += dp(48)) {
                c.fillRect(Rect(band - dp(6), y, dp(6), 1), t.borderStrong);
            }
        }

        // 一段管道示意
        const Color pipe = t.accent;
        const int y0 = height() / 2;
        c.fillRect(Rect(dp(80), y0, width() - dp(160), dp(3)), pipe);
        c.fillRect(Rect(dp(80), y0 - dp(70), dp(3), dp(73)), pipe);
        c.fillRect(Rect(width() - dp(83), y0, dp(3), dp(70)), pipe);
        if (state_->snap) {
            c.fillRoundRect(Rect(dp(73), y0 - dp(77), dp(17), dp(17)), dp(8), pipe.withAlpha(180));
            c.fillRoundRect(Rect(width() - dp(90), y0 - dp(8), dp(17), dp(17)), dp(8), pipe.withAlpha(180));
        }

        // 标题
        c.setFont(FontSpec{t.fontFamily, t.fontHeading, true, false});
        c.drawText(Rect(0, height() / 2 - dp(72), width(), dp(30)), "内容工作区", t.textPrimary,
                   AlignHCenter | AlignVCenter);
        c.setFont(FontSpec{t.fontFamily, t.fontNormal, false, false});
        c.drawText(Rect(0, height() / 2 + dp(30), width(), dp(24)), "当前菜单项：" + state_->active,
                   t.textSecondary, AlignHCenter | AlignVCenter);
        c.setFont(FontSpec{t.fontFamily, t.fontSmall, false, false});
        c.drawText(Rect(0, height() / 2 + dp(56), width(), dp(22)),
                   "线宽 " + std::to_string(state_->lineWidth) + " ×0.01 mm · 栅格" +
                       (state_->grid ? "开" : "关") + " · 捕捉" + (state_->snap ? "开" : "关") +
                       " · 标尺" + (state_->ruler ? "开" : "关"),
                   t.textDisabled, AlignHCenter | AlignVCenter);
    }

private:
    std::shared_ptr<AccState> state_;
};

}   // namespace

Widget* makeAccordionPage(Window* win) {
    (void)win;
    auto state = std::make_shared<AccState>();

    // ---- 库内默认手风琴窗体：整窗铺满，无全宽顶部标题栏 ----
    // 左侧手风琴栏从窗口顶通到底，自带头部（标识 + 标题 + 收起键）；
    // 右侧内容列顶部是同级 TitleBar，承载窗口控制键与主题/光晕/FPS。
    auto* form = new AccordionForm();
    form->setTitle("NakedUI 手风琴");
    form->setTitleIcon(IconId::Grid);
    form->setAccordionWidth(286);
    // 手风琴菜单侧栏单独透明：只透出原生 Acrylic 模糊，右侧工作区保留自身着色。
    form->setAccordionTransparent(true);

    // 演示壳控件挂到右侧 TitleBar 的 trailing 槽位。
    demo::attachChromeWidgets(form->titleBar());

    auto* right = new Widget();
    right->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(0), 0)));

    // 标题栏只保留窗口控制与主题/FPS 等全局 chrome；页面级的状态信息放在标题栏下方的信息条里。
    auto* infoBar = new Widget(right);
    infoBar->setLayout(std::unique_ptr<Layout>(
        new Layout(Layout::Horizontal, Margins(16, 8, 16, 6), 8)));
    auto* activeLabel = new Label("当前菜单项：" + state->active, infoBar);
    activeLabel->setMuted(true);
    activeLabel->setFontSize(9);
    infoBar->layout()->addWidget(activeLabel, 1);
    right->layout()->addWidget(infoBar);

    auto* workspace = new WorkspaceCanvas(state, right);
    right->layout()->addWidget(workspace, 1);

    auto* status = new StatusBar(right);
    status->showMessage("独立手风琴窗体已就绪 · 点击菜单项切换内容；收起后在窄轨上点击图标弹出该段内容");
    status->addPermanentWidget(new Button("100%"));
    status->addPermanentWidget(new Button("毫米"));
    right->layout()->addWidget(status);
    form->setWorkspaceWidget(right);

    // ---- 手风琴本体：使用默认窗体自带的手风琴菜单 ----
    auto* acc = form->accordionMenu();
    acc->setDensity(AccordionMenu::Density::Normal);

    auto setActive = [state, activeLabel, status, workspace](const std::string& path) {
        state->active = path;
        activeLabel->setText("当前菜单项：" + path);
        status->showMessage("已切换到：" + path);
        workspace->update();
    };
    auto refreshWorkspace = [workspace, status, state](const std::string& msg) {
        workspace->update();
        if (!msg.empty()) status->showMessage(msg);
    };

    // 0 · 文件
    acc->addSection("文件");
    acc->setSectionIcon(0, IconId::File);
    acc->addSectionAction(0, "新建图纸", [setActive]() { setActive("文件 / 新建图纸"); });
    acc->addSectionAction(0, "打开图纸…", [setActive]() { setActive("文件 / 打开图纸"); });
    acc->addSectionAction(0, "保存", [setActive]() { setActive("文件 / 保存"); });
    acc->addSectionAction(0, "另存为…", [setActive]() { setActive("文件 / 另存为"); });

    // 1 · 项目
    acc->addSection("项目");
    acc->setSectionIcon(1, IconId::Folder);
    acc->addSectionAction(1, "图纸列表", [setActive]() { setActive("项目 / 图纸列表"); });
    acc->addSectionAction(1, "材料表", [setActive]() { setActive("项目 / 材料表"); });
    acc->addSectionAction(1, "计算书", [setActive]() { setActive("项目 / 计算书"); });

    // 2 · 视图
    acc->addSection("视图");
    acc->setSectionIcon(2, IconId::Eye);
    auto* gridSwitch = new Switch("显示栅格");
    gridSwitch->setChecked(state->grid);
    gridSwitch->toggled.connect([state, refreshWorkspace](bool on) {
        state->grid = on;
        refreshWorkspace(on ? "显示栅格：开" : "显示栅格：关");
    });
    acc->section(2)->addContentWidget(gridSwitch);
    auto* snapSwitch = new Switch("对象捕捉");
    snapSwitch->setChecked(state->snap);
    snapSwitch->toggled.connect([state, refreshWorkspace](bool on) {
        state->snap = on;
        refreshWorkspace(on ? "对象捕捉：开" : "对象捕捉：关");
    });
    acc->section(2)->addContentWidget(snapSwitch);
    auto* rulerSwitch = new Switch("显示标尺");
    rulerSwitch->setChecked(state->ruler);
    rulerSwitch->toggled.connect([state, refreshWorkspace](bool on) {
        state->ruler = on;
        refreshWorkspace(on ? "显示标尺：开" : "显示标尺：关");
    });
    acc->section(2)->addContentWidget(rulerSwitch);
    auto* quality = new ComboBox();
    quality->setItems({"标准显示", "高质量显示", "线框显示"});
    quality->setCurrentIndex(0);
    quality->currentIndexChanged.connect([setActive, quality](int) {
        setActive("视图 / " + quality->currentText());
    });
    acc->section(2)->addContentWidget(quality);

    // 3 · 属性
    acc->addSection("属性");
    acc->setSectionIcon(3, IconId::Settings);
    auto* layerEdit = new LineEdit();
    layerEdit->setPlaceholder("当前图层名称");
    layerEdit->setText("管道-主蒸汽");
    layerEdit->textChanged.connect([setActive](const std::string& t) {
        setActive("属性 / 图层 " + t);
    });
    acc->section(3)->addContentWidget(layerEdit);
    auto* widthSpin = new SpinBox();
    widthSpin->setRange(10, 150);
    widthSpin->setValue(state->lineWidth);
    widthSpin->setSuffix(" ×0.01mm");
    widthSpin->setSingleStep(5);
    widthSpin->valueChanged.connect([state, refreshWorkspace](int v) {
        state->lineWidth = v;
        refreshWorkspace("线宽值：" + std::to_string(v));
    });
    acc->section(3)->addContentWidget(widthSpin);
    auto* lineType = new ComboBox();
    lineType->setItems({"实线", "虚线", "点划线", "双点划线"});
    lineType->setCurrentIndex(0);
    lineType->currentIndexChanged.connect([setActive, lineType](int) {
        setActive("属性 / 线型 " + lineType->currentText());
    });
    acc->section(3)->addContentWidget(lineType);
    auto* layerColor = new ColorButton();
    layerColor->setColor(Color::fromHex(0x4C8DFF));
    layerColor->setShowHex(false);
    layerColor->colorChanged.connect([setActive](const Color&) { setActive("属性 / 图层颜色"); });
    acc->section(3)->addContentWidget(layerColor);

    // 4 · 关于
    acc->addSection("关于");
    acc->setSectionIcon(4, IconId::Info);
    acc->addSectionAction(4, "版本 0.2.0", [setActive]() { setActive("关于 / 版本信息"); });
    acc->addSectionAction(4, "帮助文档", [setActive]() { setActive("关于 / 帮助文档"); });
    acc->addSectionAction(4, "检查更新", [setActive]() { setActive("关于 / 检查更新"); });

    acc->setExpandedSection(0);

    return form;
}

}   // namespace demo
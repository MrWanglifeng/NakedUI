// NakedUI 独立组件示例 —— 公共窗口壳实现
//
// 每个组件示例程序共用这套壳：
//   · 自绘标题栏 + 主题下拉（全部内置主题：2 套基础 + 5 亮 / 5 暗现代主题）
//   · 光晕开关（对应 Theme::glowEnabled）
//   · FPS 实测标签（证明帧时钟在跑）
//   · 单页展示区（由各自页面 builder 提供）
#include "demo_app.h"

#include "nakedui/nakedui.h"

#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

using namespace nui;

namespace demo {
namespace {

std::unique_ptr<Window> g_window;
Label* g_fps = nullptr;
ComboBox* g_themeCombo = nullptr;
Switch* g_glowSwitch = nullptr;
bool g_syncingTheme = false;

class FpsTicker final : public Widget {
public:
    explicit FpsTicker(Widget* parent) : Widget(parent) {
        setAnimated(true);
        setVisible(false);
    }

    bool animate(double dtMs) override {
        accumMs_ += dtMs;
        ++frames_;
        if (accumMs_ >= 500.0) {
            const double fps = frames_ * 1000.0 / accumMs_;
            if (g_fps) {
                g_fps->setText(std::to_string(static_cast<int>(Application::instance().refreshRate() + 0.5)) +
                               " Hz / " + std::to_string(static_cast<int>(fps + 0.5)) + " FPS");
            }
            accumMs_ = 0.0;
            frames_ = 0;
        }
        return true;
    }

private:
    double accumMs_ = 0.0;
    int frames_ = 0;
};

std::string themeLabel(int index) {
    const ThemePresetInfo info = Theme::builtinThemeInfo(index);
    char prefix[8];
    std::snprintf(prefix, sizeof(prefix), "%02d ", index + 1);
    return std::string(prefix) + info.name + (info.dark ? " · 暗" : " · 亮");
}

std::string pageTitle(const std::string& id) {
    if (id == "common") return "通用组件";
    if (id == "ribbon_dock") return "Ribbon + Dock";
    if (id == "accordion") return "手风琴菜单 + 工作区";
    if (id == "buttons") return "按钮 · 图标 · 图像";
    if (id == "selection") return "勾选 · 单选 · 开关 · 分段";
    if (id == "text") return "文本输入 · 下拉 · 面包屑";
    if (id == "numeric") return "滑块 · 进度 · 数字 · 取色";
    if (id == "containers") return "容器 · 分组 · 标签页";
    if (id == "navigation") return "侧栏 · 状态栏 · 信息条";
    if (id == "commands") return "工具条 · 命令组";
    if (id == "data") return "树 · 表 · 虚拟列表";
    if (id == "overlays") return "菜单 · 浮层 · 对话框 · 文件浏览";
    if (id == "ribbon") return "Ribbon 功能区";
    if (id == "dock") return "Dock 停靠工作区";
    if (id == "accordion") return "手风琴 · 折叠段";
    if (id == "themes") return "主题总览与切换";
    return id;
}

void applyGlowForCurrentTheme(bool on) {
    const int idx = g_themeCombo ? g_themeCombo->currentIndex() : 0;
    Theme t = Theme::builtinTheme(idx >= 0 ? idx : 0);
    t.glowEnabled = on;
    Application::instance().setTheme(t);
}

void initChrome(Window* win) {
    (void)new FpsTicker(win);

    const int count = Theme::builtinThemeCount();
    int startTheme = 0;
    if (const char* env = std::getenv("NAKEDUI_DEMO_THEME")) startTheme = std::atoi(env);
    if (startTheme < 0 || startTheme >= count) startTheme = 0;
    if (g_themeCombo) {
        g_syncingTheme = true;
        g_themeCombo->setCurrentIndex(startTheme);
        g_syncingTheme = false;
    }
    Theme initial = Theme::builtinTheme(startTheme);
    if (g_glowSwitch) initial.glowEnabled = g_glowSwitch->isChecked();
    Application::instance().setTheme(initial);
}

void buildUi(Window* win, const std::string& title, PageBuilder builder) {
    win->setFrameless(true);
    win->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(0), 0)));

    auto* bar = new TitleBar(title, win);
    win->layout()->addWidget(bar);
    attachChromeWidgets(bar);

    Widget* page = builder ? builder(win) : nullptr;
    if (page) win->layout()->addWidget(page, 1);

    initChrome(win);
}

}   // namespace

void attachChromeWidgets(TitleBar* bar) {
    if (!bar) return;

    auto* themeCaption = new Label("主题", bar);
    themeCaption->setFontSize(9);
    themeCaption->setMuted(true);
    bar->addTrailingWidget(themeCaption);

    g_themeCombo = new ComboBox(bar);
    std::vector<std::string> names;
    const int count = Theme::builtinThemeCount();
    names.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) names.push_back(themeLabel(i));
    g_themeCombo->setItems(names);
    g_themeCombo->setMinimumSize(Size(bar->dp(176), bar->dp(28)));
    g_themeCombo->setToolTip("切换全部内置主题：2 套基础主题 + 5 套亮色 + 5 套暗色现代主题");
    bar->addTrailingWidget(g_themeCombo);

    auto* glowSwitch = new Switch("光晕", bar);
    g_glowSwitch = glowSwitch;
    glowSwitch->setChecked(Application::instance().theme().glowEnabled);
    glowSwitch->setToolTip("主题级总开关：控制按钮 / 输入框 / 滑块等全部顶层光晕");
    bar->addTrailingWidget(glowSwitch);

    // 滚动惯性：库默认关，示例默认开，方便随手对比"一拨一跳"与"滑过去"。
    auto* inertiaSwitch = new Switch("滚动惯性", bar);
    inertiaSwitch->setChecked(Application::instance().scrollInertia());
    inertiaSwitch->setToolTip("滚轮惯性总开关：关掉即回到一格一跳到目标的精确手感");
    inertiaSwitch->toggled.connect([](bool on) { Application::instance().setScrollInertia(on); });
    bar->addTrailingWidget(inertiaSwitch);

    g_fps = new Label("165 Hz / 165 FPS", bar);
    g_fps->setFontSize(9);
    g_fps->setMuted(true);
    g_fps->setFixedSize(Size(bar->dp(104), bar->dp(20)));
    g_fps->setAlignment(AlignRight | AlignVCenter);
    bar->addTrailingWidget(g_fps);

    g_syncingTheme = true;
    g_themeCombo->currentIndexChanged.connect([](int idx) {
        if (g_syncingTheme || idx < 0) return;
        g_syncingTheme = true;
        Application::instance().setTheme(Theme::builtinTheme(idx));
        g_syncingTheme = false;
    });
    glowSwitch->toggled.connect([](bool on) { applyGlowForCurrentTheme(on); });
}

void applyThemeIndex(int index) {
    const int count = Theme::builtinThemeCount();
    if (index < 0 || index >= count) return;
    if (g_themeCombo && g_themeCombo->currentIndex() != index) {
        g_syncingTheme = true;
        g_themeCombo->setCurrentIndex(index);
        g_syncingTheme = false;
    }
    Theme t = Theme::builtinTheme(index);
    if (g_glowSwitch) t.glowEnabled = g_glowSwitch->isChecked();
    Application::instance().setTheme(t);
}

int runStandalone(const std::string& id, const std::string& /*title*/, PageBuilder builder) {
    Application& app = Application::instance();
    if (!app.init()) return 1;
    app.setAppName("NakedUI Demo · " + id);
    Settings::instance().loadDefault();

    app.setAnimationsEnabled(true);
    app.setReducedMotion(false);
    // 示例默认打开滚动惯性（库默认关）；标题栏上有开关可随时对比。
    app.setScrollInertia(true);
    app.setTheme(Theme::darkModern());

    const std::string fullTitle = "NakedUI 组件示例 · " + pageTitle(id);
    g_window = std::make_unique<Window>(fullTitle);
    if (id == "accordion") {
        // 手风琴示例使用 Windows 11 原生 Acrylic 半透明窗体：
        // Win11 22H2+ 走 DWM 材质 + DirectComposition 透明合成；旧系统自动回退。
        g_window->setFrameless(true);
        g_window->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(0), 0)));
        // 0.45：只保留轻量主题着色，让桌面内容在模糊后清晰可见（文字/图标本身仍不透明）。
        g_window->setAcrylicBackdrop(true, 0.35f);
        Widget* page = builder ? builder(g_window.get()) : nullptr;
        if (page) g_window->layout()->addWidget(page, 1);
        initChrome(g_window.get());
    } else {
        buildUi(g_window.get(), fullTitle, builder);
    }

    const Rect screen = app.screenRect(0);
    g_window->resize(screen.isEmpty() ? 1440 : std::min(1560, screen.w * 9 / 10),
                     screen.isEmpty() ? 900 : std::min(980, screen.h * 9 / 10));
    g_window->centerOnScreen();
    g_window->show();

    const int code = app.exec();
    Settings::instance().sync();
    g_window.reset();
    g_fps = nullptr;
    g_themeCombo = nullptr;
    g_glowSwitch = nullptr;
    return code;
}

}   // namespace demo
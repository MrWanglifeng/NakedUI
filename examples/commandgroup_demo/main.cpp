// NakedUI 示例：命令组（CommandGroup + CommandButton）
//
// 这个示例专门盯两件事：
//   1. 组里承载的是**真正的 CommandButton 控件**（各自 hover / 焦点 / 可单独换皮）；
//   2. 三档几何由组按可用宽度自动挑（Large 竖排 → Medium 横排 → Small 小横排），
//      宽度是自由宽度：max(图标宽, 文字宽) + 两侧内边距。
#include "nakedui/nakedui.h"

#include <windows.h>
#include <shellapi.h>
#include <cstdlib>
#include <memory>
#include <string>

using namespace nui;

namespace {

// 分段开关（命令行第一个参数）：排查崩溃/布局时二分用
//   1 = 只建 A 组（Auto 横排）
//   2 = + B 组（强制 Medium + 分割线）
//   3 = + C 组（强制 Small）
//   4 = + D 段（竖轨 + 切档按钮）
//   0/空 = 全量（含每帧状态行）
int g_stage = 0;

bool hasArg(const wchar_t* flag) {
    int n = 0;
    auto* argv = CommandLineToArgvW(GetCommandLineW(), &n);
    bool hit = false;
    for (int i = 1; i < n && !hit; ++i) hit = (wcscmp(argv[i], flag) == 0);
    if (argv) LocalFree(argv);
    return hit;
}
std::unique_ptr<Window> g_window;
Label* g_status = nullptr;
CommandGroup* g_auto = nullptr;
std::string g_lastStatus;

Label* makeLabel(const std::string& text, int px, const Color& c, Widget* parent) {
    auto* l = new Label(text, parent);
    l->setFontSize(px);
    l->setColor(c);
    return l;
}

const char* sizeName(CommandButtonSize s) {
    switch (s) {
        case CommandButtonSize::Large: return "Large";
        case CommandButtonSize::Medium: return "Medium";
        case CommandButtonSize::Small: return "Small";
    }
    return "?";
}

void refreshStatus() {
    if (!g_status || !g_auto) return;
    std::string text = "A 组：";
    text += g_auto->isAutoItemSize() ? "Auto → " : "强制 ";
    text += sizeName(g_auto->resolvedItemSize());
    text += " · 组宽 " + std::to_string(g_auto->width()) + " · 单钮宽 " + std::to_string(g_auto->buttonRect(0).w) +
            " · 溢出 " + (g_auto->hasOverflow() ? "是" : "否");
    for (int i = 0; i < 3 && i < g_auto->count(); ++i) {
        const Rect rr = g_auto->buttonRect(i);
        text += " [" + std::to_string(i) + "]x=" + std::to_string(rr.x) + ",w=" + std::to_string(rr.w) + ",h=" +
                std::to_string(rr.h);
    }
    if (text == g_lastStatus) return;   // 每帧刷新，但只有变了才写回（避免无谓重绘）
    g_lastStatus = text;
    g_status->setText(text);
}

// 每帧刷一次状态行：组宽/档位是布局算出来的，没有信号可挂
class StatusTicker : public Widget {
public:
    explicit StatusTicker(Widget* parent) : Widget(parent) { setAnimated(true); }
    bool animate(double) override {
        refreshStatus();
        return true;
    }
};

void buildOverflowCase(Widget* root, Layout* lay);
void buildUi(Window* win) {
    // 窗口根布局要显式建：Window 默认不带 layout()
    win->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(0), 0)));

    // 内容挂进 ScrollArea：它给内容定宽（Vertical Layout 里的换行文本才不会把整页顶宽）
    auto* scroll = new ScrollArea(win);
    win->layout()->addWidget(scroll, 1);

    auto* root = new Panel();
    root->setBackground(theme().surface);
    auto* lay = new Layout(Layout::Vertical, Margins(24, 18, 24, 14), 10);
    root->setLayout(std::unique_ptr<Layout>(lay));
    scroll->setContent(root);

    auto* header = new Widget(root);
    auto* headerLay = new Layout(Layout::Horizontal, Margins(0), 8);
    header->setLayout(std::unique_ptr<Layout>(headerLay));
    auto* title = makeLabel("命令组 · CommandGroup（组里是真正的 CommandButton 控件）", 13, theme().textPrimary, header);
    title->setBold(true);
    headerLay->addWidget(title);
    headerLay->addStretch(1);
    auto* themeBtn = new Button("主题：" + Theme::builtinThemeInfo(0).name, header);
    themeBtn->setVariant(ButtonVariant::Secondary);
    themeBtn->clicked.connect([win]() {
        static int themeIndex = 0;
        themeIndex = (themeIndex + 1) % Theme::builtinThemeCount();
        Application::instance().setTheme(Theme::builtinTheme(themeIndex));
        // 示例里有些底板/文字色在构建时取了 theme() 快照：换主题后延后重建整棵 UI。
        post([win]() {
            win->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(0), 0)));
            const auto old = win->children();
            for (Widget* child : old) delete child;
            buildUi(win);
        });
    });
    headerLay->addWidget(themeBtn);
    lay->addWidget(header);

    auto* desc = new Label(
        "Auto 档从大到小依次优先：装得下 Large（图标上、文字下）就用 Large，装不下降 Medium（图标左、文字右），"
        "再降 Small；都放不下就开溢出（两端箭头 + 滚轮）。宽度是自由宽度：max(图标宽, 文字宽) + 两侧内边距。"
        "键盘：Tab 进组 → 左右（竖排上下）移动 → 空格/回车激活 → Home/End 到两端 → PageUp/PageDown 翻页，"
        "整组只占一个 Tab 停留点。",
        root);
    desc->setWordWrap(true);
    desc->setColor(theme().textSecondary);
    lay->addWidget(desc);

    // 溢出档自检放在描述下面（不然会被挤到可视区外，截图看不到）
    if (hasArg(L"--demo-overflow") || std::getenv("NAKEDUI_CG_OVERFLOW")) buildOverflowCase(root, lay);

    // ---- A：Auto（默认）。拉到满宽 → 应该吃到 Large ----
    if (g_stage != 9) {
    g_auto = new CommandGroup(CommandGroup::Orientation::Horizontal, root);
    g_auto->addButton("选择", IconId::Grid);
    g_auto->addButton("对焊接头", IconId::NewSymbol);
    g_auto->addButton("支管接头", IconId::Open);
    g_auto->addButton("角接接头", IconId::Trim);
    g_auto->addButton("补强圈", IconId::Copy);
    g_auto->addButton("螺纹连接", IconId::DrawingStyle);
    g_auto->addButton("支架焊缝", IconId::Leader);
    g_auto->addButton("法兰连接", IconId::Save);
    g_auto->setCurrentIndex(0);
    g_auto->buttonClicked.connect([](int) { refreshStatus(); });
    lay->addWidget(g_auto, 0);
    }

    // ---- B：强制 Medium（横排中按钮），带一条分类分割线 ----
    if (g_stage == 0 || g_stage >= 2) {
    auto* rowB = new Widget(root);
    auto* rowBLay = new Layout(Layout::Horizontal, Margins(0), 8);
    rowB->setLayout(std::unique_ptr<Layout>(rowBLay));
    auto* b = new CommandGroup(CommandGroup::Orientation::Horizontal, rowB);
    b->setItemSize(CommandButtonSize::Medium);
    b->addButton("选择", IconId::Grid);
    b->addButton("对焊接头", IconId::NewSymbol);
    b->addSeparator();
    b->addButton("支管接头", IconId::Open);
    b->addButton("角接接头", IconId::Trim);
    b->setCurrentIndex(1);
    rowBLay->addWidget(b, 0);
    lay->addWidget(rowB);
    }

    // ---- C：强制 Small（小横排）----
    if (g_stage == 0 || g_stage >= 3) {
    auto* rowC = new Widget(root);
    auto* rowCLay = new Layout(Layout::Horizontal, Margins(0), 8);
    rowC->setLayout(std::unique_ptr<Layout>(rowCLay));
    auto* c = new CommandGroup(CommandGroup::Orientation::Horizontal, rowC);
    c->setItemSize(CommandButtonSize::Small);
    c->addButton("网格", IconId::Grid);
    c->addButton("标尺", IconId::Leader);
    c->addButton("缩放", IconId::ZoomIn);
    c->addButton("铺满", IconId::Eye);
    c->setCurrentIndex(2);
    rowCLay->addWidget(c, 0);
    lay->addWidget(rowC);
    }

    // ---- D：竖轨（侧栏那种窄轨，只画图标）+ 切档按钮 ----
    if (g_stage == 0 || g_stage >= 4) {
    auto* below = new Widget(root);
    auto* belowLay = new Layout(Layout::Horizontal, Margins(0), 12);
    below->setLayout(std::unique_ptr<Layout>(belowLay));

    auto* rail = new Panel(below);
    rail->setBackground(theme().surfaceAlt);
    rail->setBorderColor(theme().border);
    rail->setFixedSize(Size(48, 260));
    auto* railLay = new Layout(Layout::Vertical, Margins(4), 0);
    rail->setLayout(std::unique_ptr<Layout>(railLay));
    auto* v = new CommandGroup(CommandGroup::Orientation::Vertical, rail);
    // 这就是侧栏那条窄轨：告诉组宿主类型，Auto 直接 Small、竖排（不用自己钉档）
    v->setHost(CommandGroup::Host::Sidebar);
    v->setScrollable(false);
    v->addButton("", IconId::Grid);
    v->addButton("", IconId::NewSymbol);
    v->addButton("", IconId::Open);
    v->addButton("", IconId::Trim);
    v->addButton("", IconId::Copy);
    v->setCurrentIndex(0);
    railLay->addWidget(v, 1);
    belowLay->addWidget(rail, 0);

    // ---- 切档按钮：直接改 A 组的档位 ----
    auto* ops = new Widget(below);
    auto* opsLay = new Layout(Layout::Vertical, Margins(0), 8);
    ops->setLayout(std::unique_ptr<Layout>(opsLay));

    auto* opsTitle = makeLabel("A 组切档", 10, theme().textPrimary, ops);
    opsTitle->setBold(true);
    opsLay->addWidget(opsTitle);

    auto addOp = [&](const std::string& caption, CommandButtonSize sz, bool autoMode) {
        auto* btn = new Button(caption, ops);
        btn->clicked.connect([sz, autoMode]() {
            if (!g_auto) return;
            if (autoMode) {
                g_auto->setAutoItemSize(true);
            } else {
                g_auto->setItemSize(sz);
            }
            refreshStatus();
        });
        opsLay->addWidget(btn);
    };
    addOp("自动（从大到小挑档）", CommandButtonSize::Medium, true);
    addOp("强制 Large（图标上、文字下）", CommandButtonSize::Large, false);
    addOp("强制 Medium（图标左、文字右）", CommandButtonSize::Medium, false);
    addOp("强制 Small（小横排）", CommandButtonSize::Small, false);

    g_status = makeLabel("", 9, theme().textSecondary, ops);
    opsLay->addWidget(g_status);
    opsLay->addStretch(1);

    belowLay->addWidget(ops, 1);
    lay->addWidget(below, 1);
    }

    if (g_stage == 0) {
        auto* ticker = new StatusTicker(root);   // 挂在树上只是借帧时钟，不占布局空间
        ticker->setVisible(false);
    }

    // 溢出档自检（E 段）在描述下面就已经建好了，这里不再重复。
}

int runApp() {
    Application& app = Application::instance();
    if (!app.init()) return 1;

    // NAKEDUI_NO_ANIM=1：关掉动效总闸门。用来对比帧驱动的 CPU 开销，
    // 也是像素回归跑带动画界面时的开关。
    if (const char* v = std::getenv("NAKEDUI_NO_ANIM")) {
        if (v[0] == '1') app.setAnimationsEnabled(false);
    }

    g_window = std::make_unique<Window>("NakedUI · 命令组（CommandGroup / CommandButton）build " __DATE__);
    buildUi(g_window.get());
    g_window->resize(1080, 720);
    g_window->centerOnScreen();
    g_window->show();

    const int code = app.exec();
    g_window.reset();
    return code;
}

}   // namespace

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR cmdLine, int) {
    if (cmdLine && *cmdLine) g_stage = std::atoi(cmdLine);
    return runApp();
}

namespace {
// 溢出档自检：一条窄带塞 8 枚按钮 —— 两端出现箭头、滚轮/点箭头翻页（带动画），
// 半露的按钮靠 Widget::childrenClip 裁在视口里。
void buildOverflowCase(Widget* root, Layout* lay) {
    auto* host = new Widget(root);
    auto* hostLay = new Layout(Layout::Horizontal, Margins(0), 8);
    host->setLayout(std::unique_ptr<Layout>(hostLay));

    // 窄窗容器：宽度被钉死，组在里面按 stretch 1 吃满这 300dp —— 内容放不下就开溢出
    auto* frame = new Panel(host);
    frame->setBackground(theme().surfaceAlt);
    frame->setBorderColor(theme().border);
    frame->setFixedSize(Size(300, 40));
    auto* frameLay = new Layout(Layout::Horizontal, Margins(3), 0);
    frame->setLayout(std::unique_ptr<Layout>(frameLay));

    auto* g = new CommandGroup(CommandGroup::Orientation::Horizontal, frame);
    g->setItemSize(CommandButtonSize::Small);
    g->addButton("网格", IconId::Grid);
    g->addButton("标尺", IconId::Leader);
    g->addButton("缩放", IconId::ZoomIn);
    g->addButton("铺满", IconId::Eye);
    g->addButton("捕捉", IconId::Grid);
    g->addButton("正交", IconId::Trim);
    g->addButton("追踪", IconId::Open);
    g->addButton("等轴", IconId::Copy);
    g->setCurrentIndex(0);
    frameLay->addWidget(g, 1);
    hostLay->addWidget(frame, 0);

    auto* tip = makeLabel("← 溢出档：点箭头 / 滚轮 翻页（滑动动画）", 9, theme().textSecondary, host);
    hostLay->addWidget(tip, 0);
    hostLay->addStretch(1);
    lay->addWidget(host);

    // 自动翻一页（等第一帧布局完成后再动），用来给截图/验收一个"滑到一半"的样本
    struct AutoPage : public Widget {
        CommandGroup* g = nullptr;
        double t = 0;
        explicit AutoPage(Widget* parent) : Widget(parent) { setAnimated(true); }
        bool animate(double dt) override {
            t += dt;
            // 布局会按 sizeHint 把组撑到内容宽，这里在第一帧之后手动钉成窄带（300dp）
            if (g && t > 30 && t - dt <= 30) g->resize(300, 34);
            if (g && t > 400 && t - dt <= 400) g->scrollPage(1);   // 到点自动往后翻一页
            return t < 2000;
        }
    };
    auto* pager = new AutoPage(root);
    pager->g = g;
    pager->setVisible(false);
}
}   // namespace

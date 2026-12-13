// NakedUI 示例：Dock 停靠系统 + 对话框 + Toast
//
// 演示点：
//   1. 四边停靠 + 页签分组（往同一块区域里并面板就是页签）
//   2. 拖页签换位置：区域十字（切一刀）/ 容器四边（新建边栏）/ 中央格（并页签）
//   3. 拖到容器外 → 浮出成独立窗口；双击标题带也能浮出/收回
//   4. 标题带上的"自动隐藏"键 → 收进侧边条，点竖标签弹出
//   5. 布局快照（F5 存 / F9 恢复）
//   6. 对话框（模态 + Tab 焦点锁 + Esc）与 Toast（不挡鼠标）
#include "nakedui/nakedui.h"
#include "nakedui/widgets/dialog.h"
#include "nakedui/widgets/dockarea.h"
#include "nakedui/widgets/dockmanager.h"
#include "nakedui/widgets/dockwidget.h"
#include "nakedui/widgets/label.h"
#include "nakedui/widgets/panel.h"
#include "nakedui/widgets/toast.h"

#include <windows.h>

#include <memory>
#include <string>

using namespace nui;

namespace {

DockManager* g_mgr = nullptr;
Window* g_win = nullptr;
DockWidget* g_props = nullptr;
std::string g_snapshot;

Widget* makePage(const std::string& heading, const std::string& body) {
    auto* page = new Panel();
    auto* lay = new Layout(Layout::Vertical, Margins(16, 14, 16, 14), 8);
    page->setLayout(std::unique_ptr<Layout>(lay));

    auto* title = new Label(heading, page);
    title->setBold(true);
    title->setFontSize(13);
    lay->addWidget(title);

    auto* text = new Label(body, page);
    text->setMuted(true);
    text->setWordWrap(true);
    lay->addWidget(text);
    lay->addWidget(new Widget(page), 1);   // 吃掉剩余高度，正文贴顶（Label 自身垂直居中）
    return page;
}

DockWidget* addDock(DockSide side, const char* id, const char* title, const std::string& heading,
                    const std::string& body, DockArea* ref = nullptr) {
    auto* dock = new DockWidget(id, title);
    dock->setContent(makePage(heading, body));
    g_mgr->addDockWidget(side, dock, ref);
    return dock;
}

Widget* buildToolbar(Widget* host) {
    auto* bar = new Widget(host);
    auto* lay = new Layout(Layout::Horizontal, Margins(12, 8, 12, 8), 8);
    bar->setLayout(std::unique_ptr<Layout>(lay));
    bar->setMinimumSize(Size(0, 44));

    auto* hint = new Label("拖动页签换位置 · 拖到窗口外浮出 · 标题带右键有菜单", bar);
    hint->setMuted(true);
    lay->addWidget(hint, 1);

    auto* toastBtn = new Button("弹个 Toast", bar);
    toastBtn->clicked.connect([] { Toast::success(g_win, "布局已保存到临时快照"); });
    lay->addWidget(toastBtn);

    auto* dlgBtn = new Button("打开对话框", bar);
    dlgBtn->setVariant(ButtonVariant::Primary);
    dlgBtn->clicked.connect([] {
        auto* d = new Dialog(g_win, "关闭面板");
        d->setMessage("“属性”面板会被收起，可以之后从“视图”菜单再打开。");
        d->addButton("取消", ButtonVariant::Secondary, {});
        d->addButton("关闭它", ButtonVariant::Danger, [] { Toast::warning(g_win, "属性面板已关闭"); });
        d->open();
    });
    lay->addWidget(dlgBtn);

    auto* saveBtn = new Button("保存布局", bar);
    saveBtn->clicked.connect([] {
        g_snapshot = g_mgr->saveState();
        Toast::success(g_win, "已保存当前布局");
    });
    lay->addWidget(saveBtn);

    auto* restoreBtn = new Button("恢复布局", bar);
    restoreBtn->clicked.connect([] {
        if (g_snapshot.empty()) {
            Toast::error(g_win, "还没有保存过布局");
            return;
        }
        if (g_mgr->restoreState(g_snapshot)) Toast::success(g_win, "已恢复");
        else Toast::error(g_win, "恢复失败");
    });
    lay->addWidget(restoreBtn);
    return bar;
}

void buildUi(Window* win) {
    auto* lay = new Layout(Layout::Vertical, Margins(0), 0);
    win->setLayout(std::unique_ptr<Layout>(lay));

    lay->addWidget(buildToolbar(win));

    g_mgr = new DockManager(win);
    lay->addWidget(g_mgr, 1);

    // 中央工作区：真做（不是伪装成普通面板）。它钉在中间 ——
    // 别的面板并页签进不来、它自己也拖不走 / 浮不出去 / 收不进侧边条，
    // 标题带上连"浮动 / 自动隐藏"这两个键都不画。
    g_mgr->setCentralWidget(makePage("视口", "中央工作区。钉在中间的那一块——别的面板停不进来（PipeUI 的中央块不接页签），"
                                               "拖到这儿松手只会留在原地，也不会把它挤成半截。"));
    DockWidget* viewport = g_mgr->dockWidget(DockManager::CentralDockId);
    DockArea* viewportArea = viewport ? viewport->area() : nullptr;

    // 侧边：以中央区域为参照"插到它左边/右边"，同向会直接插进根分割器
    addDock(DockSide::Left, "project", "项目", "项目",
            "这里是一棵文件树的位置。\n面板本身只管内容，停在哪由停靠区决定 —— 同一块面板可以并成页签、"
            "可以浮成窗口、也可以收进侧边条，内容状态不会重建。\n\n把“图层”拖到自己身上试试："
            "中央格是“并成页签”，四支箭头是“在那一侧切一刀”。", viewportArea);

    DockWidget* props = addDock(DockSide::Right, "props", "属性", "属性",
                                "右侧区域。标题带上从左到右是：菜单 / 自动隐藏 / 浮动 / 关闭。\n"
                                "自动隐藏会把它收进右边那条竖带，点竖标签再弹出来。", viewportArea);
    g_props = props;

    // 同一个参照区域内落 Center = 并成页签，不新建区域
    addDock(DockSide::Center, "layers", "图层", "图层",
            "和“属性”并成一组页签。焦点在标题带上时用左右键切页签，Ctrl+W 关当前页。",
            props->area());

    // 中央工作区不收页签（和 PipeUI 一致），所以“历史”并到右侧那组里
    addDock(DockSide::Center, "history", "历史", "历史",
            "和“属性 / 图层”并成一组页签 —— 中央工作区不接页签，这是钉住中央块之后的变化。",
            props->area());

    addDock(DockSide::Bottom, "output", "输出", "输出",
            "底部输出区。\nF6 在区域之间轮换焦点，Shift+F6 反向。", viewportArea);
}

// 命令行开关（方便截图/自测）：--demo-toast 起来就弹三条 Toast，--demo-dialog 直接开对话框
bool hasArg(const wchar_t* needle) {
    const std::wstring cmd = GetCommandLineW();
    return cmd.find(needle) != std::wstring::npos;
}

void showStartupDemo(Window* win) {
    if (hasArg(L"--demo-toast")) {
        Toast::success(win, "布局已保存", 9000);
        Toast::warning(win, "“属性”面板已收进自动隐藏条", 9000);
        Toast::error(win, "恢复失败：快照版本不匹配", 9000);
    }
    if (hasArg(L"--demo-dialog")) {
        auto* d = new Dialog(win, "删除面板");
        d->setMessage("“图层”面板会从当前区域移除，可以之后再拖回来。这只是个演示对话框："
                      "它下面的窗口整体不可点，Tab 也出不去，Esc 可以关掉。");
        d->addButton("取消", ButtonVariant::Secondary, {});
        d->addButton("删除", ButtonVariant::Danger, [win] { Toast::warning(win, "图层面板已移除（演示）", 9000); });
        d->open();
    }
    if (hasArg(L"--demo-autohide") && g_props) g_props->setAutoHidden(true);
    // --demo-float：把"属性"那一组（属性/图层/历史三个页签）整块浮出来。
    // 渲染侧加固之后这条路径可以自动触发了（见 docs/DOCK_REVIEW.md 的 P0 记录）。
    if (hasArg(L"--demo-float") && g_props) g_props->setFloating(true);
    if (hasArg(L"--demo-json")) {
        // 存一次快照再原样恢复：输出 JSON 长度，方便手工核对格式
        const std::string json = g_mgr->saveState();
        Toast::success(g_win, "快照 " + std::to_string(json.size()) + " 字节：" +
                                  (g_mgr->restoreState(json) ? "恢复成功" : "恢复失败"),
                      9000);
    }
    // --demo-empty：清空布局，看容器的空状态提示（"把面板拖到这里…"）
    if (hasArg(L"--demo-empty")) g_mgr->clearLayout();
    // --demo-tabs：往右栏再塞 8 个页签，把页签条撑到溢出，验证 «/» 滚动键与整名 tooltip
    if (hasArg(L"--demo-tabs")) {
        for (int i = 1; i <= 8; ++i) {
            char id[16], title[32];
            std::snprintf(id, sizeof id, "extra%d", i);
            std::snprintf(title, sizeof title, "扩展面板 %d（长标题）", i);
            addDock(DockSide::Center, id, title, title,
                    "这一页是为验证页签溢出加的：页签条放不下时两端出现 «/» 滚动键，"
                    "标题被裁短，悬停显示全名。");
        }
    }
    // --demo-save：落盘一份 JSON 再读回来（走 saveStateToFile/loadStateFromFile）
    if (hasArg(L"--demo-save")) {
        const std::string path = "dock_layout.json";
        const bool ok = g_mgr->saveStateToFile(path) && g_mgr->loadStateFromFile(path);
        Toast::success(g_win, std::string("布局落盘并读回：") + (ok ? "成功" : "失败"), 9000);
    }
}

int runApp() {
    Application& app = Application::instance();
    if (!app.init()) return 1;

    Window win("NakedUI · Dock 停靠系统演示");
    // 示例程序用"真窗口"（系统标题栏 + 边框）：库默认是无边框自绘，
    // 这里显式要回来，好验证 Dock 挂在普通顶层窗上的一切（拖动、最大化、Toast、模态遮罩）。
    // --demo-frameless 走无边框，方便对照两种壳子。
    win.setFrameless(hasArg(L"--demo-frameless"));
    g_win = &win;
    buildUi(&win);
    win.resize(1440, 900);
    win.centerOnScreen();
    win.show();
    showStartupDemo(&win);

    const int code = app.exec();
    g_win = nullptr;
    return code;
}

}  // namespace

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) { return runApp(); }
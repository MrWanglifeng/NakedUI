// NakedUI - Toast（非阻塞提示）
//
// 和对话框的分工：对话框要用户先做决定，Toast 只是"我告诉你一声"，不抢焦点。
// 宿主是 InputTransparent 浮层，但卡片局部可命中（与 PipeUI ToastLayer 的 mask 同语义）：
// 卡片外的鼠标原样穿透到下面控件；卡片本体接收点击，右上角关闭按钮可提前关掉。
//
// 版式：默认窗口顶部居中，向下堆叠（最新的一条在最上面），条数不设上限，
// 新条插入时旧条平滑让位；每条 2.6 秒后淡出并缩小移除（可指定时长；0 = 常驻到 clear()）。
// 可通过 ToastOptions 指定弹出位置（四角/上下左右居中）、卡片逻辑尺寸与停留时间。
// 入场淡入 + 由小放大，离场淡出 + 由大缩小；卡片底色按类型状态色（信息/成功/警告/错误）半透明填充，
// 左侧保留一条 3px 状态竖条，浅描边，和库内其他浮层同一套半径。
//
//   Toast::show(window, "已保存");
//   Toast::show(window, "布局已恢复", ToastKind::Success);
//   Toast::show(window, "右下角常驻提示", ToastKind::Info,
//               ToastOptions{ToastPlacement::BottomRight, 320, 64, 0});
//   Toast::clear(window);
//
// 承载形态跟随 Window::setPopupPanelMode()：Overlay 时挂在窗口内浮层链，
// TopLevel 时改用独立顶层 PopupWindow（可越过窗口边界，支持越界/跨屏）。
// Screen* 位置无论窗口模式都会走独立顶层窗口。
#pragma once

#include <string>

namespace nui {

class Window;

enum class ToastKind {
    Info,
    Success,
    Warning,
    Error,
};

// 弹出锚点：默认相对 owner 窗口（三个顶部位置向下堆叠，三个底部位置向上堆叠）。
// Screen* 位置相对 owner 所在显示器工作区，并强制使用独立顶层弹出窗口，
// 可让提示从屏幕顶部弹出（不受 owner 窗口边界限制）。
enum class ToastPlacement {
    TopLeft,
    TopCenter,
    TopRight,
    BottomLeft,
    BottomCenter,
    BottomRight,
    ScreenTopLeft,
    ScreenTopCenter,
    ScreenTopRight,
    ScreenBottomLeft,
    ScreenBottomCenter,
    ScreenBottomRight,
};

// Toast 单条选项。尺寸与偏移均使用逻辑 dp；0 表示自适应/无偏移。
struct ToastOptions {
    ToastPlacement placement = ToastPlacement::TopCenter;
    int widthDp = 0;        // <= 0: 按文本自适应
    int heightDp = 0;       // <= 0: 按文本自适应
    int durationMs = 2600;  // <= 0: 常驻，直到 clear() 或窗口关闭
    int offsetX = 0;        // 正数向右偏移
    int offsetY = 0;        // 正数向下偏移
};

class Toast {
public:
    // durationMs <= 0 表示常驻（直到 clear 或窗口关闭）
    static void show(Window* w, const std::string& text, ToastKind kind = ToastKind::Info, int durationMs = 2600);
    static void show(Window* w, const std::string& text, const ToastOptions& options);
    static void show(Window* w, const std::string& text, ToastKind kind, const ToastOptions& options);
    static void success(Window* w, const std::string& text, int durationMs = 2600);
    static void success(Window* w, const std::string& text, const ToastOptions& options);
    static void warning(Window* w, const std::string& text, int durationMs = 3200);
    static void warning(Window* w, const std::string& text, const ToastOptions& options);
    static void error(Window* w, const std::string& text, int durationMs = 4000);
    static void error(Window* w, const std::string& text, const ToastOptions& options);
    // 清掉某个窗口上的所有 Toast
    static void clear(Window* w);
};

}  // namespace nui
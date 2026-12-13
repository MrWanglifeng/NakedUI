// NakedUI - Toast（非阻塞提示）
//
// 和对话框的分工：对话框要用户先做决定，Toast 只是"我告诉你一声"，不挡任何操作。
// 所以它是 InputTransparent 浮层 —— 鼠标直接穿过去，点得到下面的东西；也不抢焦点。
//
// 版式：窗口底部居中，向上堆叠（最新的一条在最下面），最多同时 4 条，
// 每条 2.6 秒后淡出（可指定时长；0 = 常驻到 clear()）。
// 左侧一条 3px 竖条按类型着色，浅底 + 1px 描边，和库内其他浮层同一套半径。
//
//   Toast::show(window, "已保存");
//   Toast::show(window, "布局已恢复", ToastKind::Success);
//   Toast::clear(window);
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

class Toast {
public:
    // durationMs <= 0 表示常驻（直到 clear 或窗口关闭）
    static void show(Window* w, const std::string& text, ToastKind kind = ToastKind::Info, int durationMs = 2600);
    static void success(Window* w, const std::string& text, int durationMs = 2600);
    static void warning(Window* w, const std::string& text, int durationMs = 3200);
    static void error(Window* w, const std::string& text, int durationMs = 4000);
    // 清掉某个窗口上的所有 Toast
    static void clear(Window* w);
};

}  // namespace nui
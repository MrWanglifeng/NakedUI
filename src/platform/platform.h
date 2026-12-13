// NakedUI 内部：平台服务（由后端实现）
#pragma once

#include <functional>

namespace nui {

class Window;

namespace detail {

bool platformInit();
int platformExec();
void platformQuit();

int platformStartTimer(int intervalMs, std::function<void()> fn);
void platformStopTimer(int id);

// 显示器刷新率（Hz），查询失败时返回 60
double platformRefreshRate();
// 等到下一次垂直同步；返回 false 时调用方应自行退让
bool platformWaitForFrame();
// 注册动画帧回调：返回 true 表示还有活动动画，需要继续下一帧
void platformSetAnimationTick(std::function<bool(double dtMs)> fn);

double platformScaleFactor();

// 全局坐标（物理像素）下指针所在的本库窗口；命中别的程序/桌面返回 nullptr。
// 跨 HWND 拖放靠它判定"松手时落在谁家"，不涉及任何窗口枚举或热键。
Window* platformWindowAtPoint(int x, int y);
// 同上，但跳过 excludeHandle 这扇窗（拖拽中的跟手窗就压在指针底下，不能算落点）。
// 走 z 序枚举而不是 WindowFromPoint：跟手窗不是点击穿透的，必须显式跳过。
Window* platformWindowAtPointBesides(int x, int y, void* excludeHandle);

// 把窗口提到最前并给焦点（浮窗被点击、拖放落点切窗口时用）
void platformRaiseWindow(void* nativeHandle);

// 全局指针位置（物理像素）。拖拽脱成真窗之后鼠标消息可能不再落到主窗，
// 跟手与"松手"只能靠轮询 —— 这两个就是轮询用的最小查询（PipeUI 的 QCursor::pos/isLeftButtonDown）。
void platformCursorPos(int* x, int* y);
bool platformLeftButtonDown();

// 剪贴板（UTF-8 文本）：内核的文本编辑不知道系统剪贴板长什么样，只调这两个
std::string platformClipboardText();
void platformClipboardSetText(const std::string& text);

} // namespace detail
} // namespace nui
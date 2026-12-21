// NakedUI 内部：平台服务（由后端实现）
#pragma once

#include "nakedui/graphics/geometry.h"

#include <functional>
#include <string>
#include <vector>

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

// 把 UI 线程的消息泵从"空闲等待"里踢醒一次（内核的跨线程队列投递完任务就调它）。
// 可从任意线程调用；不携带任何任务内容——任务队列归内核，平台只负责叫醒。
void platformWake();
// 同步泵一轮消息（不推进动画）。模态等待、打印进度这类场合用。
void platformProcessEvents();

double platformScaleFactor();

// ---------------- 显示器 ----------------
//
// "换屏了"和"缩放变了"是两件事：两块屏可能 DPI 完全一样（换屏但 scale 不变），
// 也可能同一块屏该了系统缩放。前者靠这里的枚举判定，后者靠 WM_DPICHANGED。
int platformScreenCount();                    // 至少返回 1（查询失败按单屏处理）
Rect platformScreenRect(int index);           // 物理像素，虚拟桌面坐标；越界返回空矩形
// 显示器工作区（物理像素，虚拟桌面坐标）：不含任务栏/停靠栏。独立弹窗按它避让。
Rect platformScreenWorkRect(int index);
Rect platformScreenWorkRectAtPoint(int x, int y);
float platformScreenScale(int index);         // 1.0 / 1.25 / 1.5 / 2.0；越界返回 1.0
int platformScreenIndexAtPoint(int x, int y); // 点所在屏的序号；失败返回 0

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
// 截屏后在顶层遮罩上拾取屏幕颜色（鼠标左键确认，右键 / Esc 取消）。返回 false 表示取消或失败。
bool platformPickScreenColor(int* r, int* g, int* b);
// 采样桌面物理像素（屏幕坐标）的颜色（取色器吸管用）
bool platformScreenColorAt(int x, int y, int* r, int* g, int* b);

// 剪贴板（UTF-8 文本）：内核的文本编辑不知道系统剪贴板长什么样，只调这两个
std::string platformClipboardText();
bool platformReadClipboardText(std::string& text);
bool platformClipboardSetText(const std::string& text, void* owner = nullptr);

std::vector<std::string> platformDriveRoots();
bool platformRecyclePath(const std::string& path);
bool platformRenamePath(const std::string& from, const std::string& to);

} // namespace detail
} // namespace nui

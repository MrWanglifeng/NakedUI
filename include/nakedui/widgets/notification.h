// NakedUI - Notification（弹出式通知）
//
// 与 Toast 的分工：Toast 是不可操作的短时提示；Notification 是卡片式通知，
// 支持标题、正文、状态图标、关闭按钮和操作按钮，可以常驻、可以堆叠排队。
//
//   NotificationOptions opt;
//   opt.title = "导出完成";
//   opt.body = "已生成 12 个 PDF 文件。";
//   opt.status = NotificationStatus::Success;
//   opt.actions.push_back({"打开目录", [] { ... }, true});
//   Notification::show(window, opt);
//
// 承载形态：
//   * Screen* 位置强制使用独立顶层 PopupWindow，可越过 owner 窗口边界；
//   * Window* 位置跟随 Window::popupPanelMode()；
//   * 默认位置为屏幕右上角。
// 卡片入场/离场与 Toast 同款：淡入并从小放大，淡出并缩小；文字与按钮在动画期间
// 以整张卡片位图快照缩放，避免逐帧重排造成抖动。
#pragma once

#include <functional>
#include <string>
#include <vector>

namespace nui {

class Window;

enum class NotificationStatus {
    Info,
    Success,
    Warning,
    Error,
};

enum class NotificationPlacement {
    ScreenTopRight,
    ScreenTopCenter,
    ScreenBottomRight,
    WindowTopRight,
};

struct NotificationAction {
    std::string text;
    std::function<void()> onClick;
    bool primary = false;
};

// 尺寸/间距使用逻辑 dp；durationMs <= 0 表示常驻，直到手动关闭。
struct NotificationOptions {
    std::string id;        // 空则自动生成
    std::string title;
    std::string body;
    NotificationStatus status = NotificationStatus::Info;
    NotificationPlacement placement = NotificationPlacement::ScreenTopRight;
    int durationMs = 5000;
    int widthDp = 340;
    bool closable = true;
    bool pauseOnHover = true;
    std::vector<NotificationAction> actions;
};

class Notification {
public:
    static std::string show(Window* owner, NotificationOptions options);
    static void dismiss(Window* owner, const std::string& id, bool animated = true);
    static void dismissAll(Window* owner);
    static void setMaxVisible(Window* owner, int maxVisible);
};

}  // namespace nui
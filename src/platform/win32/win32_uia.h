// NakedUI - Win32 UI Automation 窗口入口
#pragma once

#include <windows.h>

#include <memory>

namespace nui {

class Window;

namespace detail {

class AutomationState;

// 私有消息只携带进程内请求号，不接收外部指针。
constexpr UINT kAutomationDispatch = WM_APP + 0x170;
constexpr UINT kAutomationNotify = WM_APP + 0x171;

class Win32Automation {
public:
    Win32Automation(HWND hwnd, Window& owner);
    ~Win32Automation();
    static bool handlesObject(LPARAM lParam);
    LRESULT provider(WPARAM wParam, LPARAM lParam);
    void dispatch(WPARAM request);
    void focusChanged();
    void notify();

private:
    std::shared_ptr<AutomationState> state_;
};

}   // namespace detail
}   // namespace nui

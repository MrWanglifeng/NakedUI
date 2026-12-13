// NakedUI - 应用程序对象
#pragma once

#include "theme.h"

#include <functional>
#include <string>

namespace nui {

class Window;

class Application {
public:
    static Application& instance();

    // 初始化进程级环境（DPI 感知、消息窗口等）
    bool init();
    // 进入消息循环，直到 quit() 或最后一个窗口关闭
    int exec();
    void quit();

    // 定时器（毫秒）。**一次性**：回调触发后条目即被摘除；
    // 需要周期触发就在回调里再次 startTimer（不要忘记旧 id 已失效）。
    int startTimer(int intervalMs, std::function<void()> fn);
    void stopTimer(int id);

    Theme& theme() { return theme_; }
    const Theme& theme() const { return theme_; }
    // 换主题：所有窗口的整棵控件树收到 notifyStyleChanged()，
    // 各自把缓存的 Style 标脏、下一帧按新 token 重新解析（每帧成本不变）。
    void setTheme(const Theme& t);
    // setTheme 的累加版：改密度 / 主色而不重建整张 token 表
    void setThemeDensity(Density d);

    // 主显示器缩放（96 DPI = 1.0）
    double scaleFactor() const;

    // 显示器刷新率（Hz），用于帧节奏参考
    double refreshRate() const;

    // 窗口登记（框架内部使用）
    void registerWindow(Window* w);
    void unregisterWindow(Window* w);
    bool hasVisibleWindow() const;

    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

private:
    Application() = default;
    ~Application() = default;

    Theme theme_;
    bool initialized_ = false;
};

inline const Theme& theme() { return Application::instance().theme(); }

} // namespace nui
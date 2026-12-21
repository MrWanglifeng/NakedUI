// NakedUI - 应用程序对象
#pragma once

#include "nakedui/graphics/geometry.h"
#include "signal.h"
#include "shortcut.h"
#include "language.h"
#include "nakedui/theme/theme.h"

#include <functional>
#include <string>

namespace nui {

class Window;

class Application {
public:
    static Application& instance();
    bool setLanguage(const std::string& locale) { return nui::setLanguage(locale); }
    const std::string& language() const { return nui::language(); }

    // 初始化进程级环境（DPI 感知、消息窗口等）。同时把当前线程登记为 UI 线程
    // （nui::isUiThread / post / invokeSync 的判定基准）。
    bool init();
    // 进入消息循环，直到 quit() 或最后一个窗口关闭。返回进程退出码；
    // 退出前发 aboutToQuit（存布局、flush 配置都挂这里）。
    int exec();
    void quit();
    // 主动泵一轮消息 + 队列任务（模态等待、打印进度这类场合）
    void processEvents();

    // 应用名：配置默认路径（Settings）与窗口默认标题用。不设时用 exe 文件名。
    void setAppName(const std::string& name);
    const std::string& appName() const { return appName_; }

    // exec() 返回前触发一次
    Signal<> aboutToQuit;
    ShortcutRegistry& shortcuts() { return shortcuts_; }

    // 定时器（毫秒）。**一次性**：回调触发后条目即被摘除；
    // 需要周期触发就在回调里再次 startTimer（不要忘记旧 id 已失效）。
    int startTimer(int intervalMs, std::function<void()> fn);
    void stopTimer(int id);

    Theme& theme() { return theme_; }
    const Theme& theme() const { return theme_; }
    // 换主题：所有窗口的整棵控件树收到 notifyStyleChanged()，
    // 各自把缓存的 Style 标脏、下一帧按新 token 重新解析（每帧成本不变）。
    void setTheme(const Theme& t);
    // 仅切换顶层光晕（输入框焦点光晕 + 按钮 hover/按下光晕），等价于改 Theme::glowEnabled 后 setTheme。
    void setGlowEnabled(bool on);
    bool glowEnabled() const { return theme_.glowEnabled; }
    // setTheme 的累加版：改密度 / 主色而不重建整张 token 表
    void setThemeDensity(Density d);

    // ---------------- 动效总闸门 ----------------
    // 关闭后：属性 tween 与控件帧回调都不再推进，进行中的动画当场落到终态
    // （不是加速播完），平台层也不再请求下一帧（CPU 回到 0%）。
    // 用途：像素回归、远程桌面/低端机降级、系统"减少动画"无障碍设置。
    void setAnimationsEnabled(bool on);
    bool animationsEnabled() const { return animationsEnabled_; }
    void setReducedMotion(bool on);
    bool reducedMotion() const { return reducedMotion_; }

    // ---------------- 滚动惯性总开关（默认关闭）----------------
    // 关闭时滚轮行为与"一格一跳到目标"逐字节一致（工业用户要的是精确手感，
    // 所以这是库默认值）；打开后滚轮先记目标，再由 160ms outCubic 滑过去，
    // 连续拨轮是"不断改目的地"而不是叠加。拖条 / ensureVisible / 键盘滚动
    // 一律立刻停滑并到位，不许和手感抢。
    // setAnimationsEnabled(false) 或 setReducedMotion(true) 期间，即使开关打开也立即到位。
    void setScrollInertia(bool on);
    bool scrollInertia() const { return scrollInertia_; }

    // 主显示器缩放（96 DPI = 1.0）
    double scaleFactor() const;

    // ---------------- 显示器 ----------------
    // 多屏环境下的最小查询面（对应 QGuiApplication::screens()）。
    // 序号 0 = 主屏；其余按虚拟桌面左上→右下排序，与系统显示设置一致。
    int screenCount() const;
    double screenScale(int index) const;    // 越界返回主屏缩放
    Rect screenRect(int index) const;       // 物理像素；越界返回空矩形
    int screenAt(const Point& globalPos) const;   // 全局坐标落在哪块屏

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
    ShortcutRegistry shortcuts_;
    bool initialized_ = false;
    bool animationsEnabled_ = true;
    bool reducedMotion_ = false;
    bool scrollInertia_ = false;   // 滚动惯性：库默认关，示例程序自己打开
    std::string appName_;
};

inline const Theme& theme() { return Application::instance().theme(); }

} // namespace nui

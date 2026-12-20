// NakedUI 独立组件示例 —— 公共窗口壳
#pragma once

#include <string>

namespace nui {
class TitleBar;
class Widget;
class Window;
}

namespace demo {

using PageBuilder = nui::Widget* (*)(nui::Window*);

// 启动一个独立组件示例：无边框窗口 + 标题栏（主题选择 / 光晕开关 / FPS）+ 单个滚动展示页。
int runStandalone(const std::string& id, const std::string& title, PageBuilder builder);

// 切换当前示例进程的全局主题（同时同步标题栏里的主题下拉框）。
void applyThemeIndex(int index);

// 把主题选择 / 光晕开关 / FPS 标签挂到指定 TitleBar（共用示例壳与整高窗体示例）。
void attachChromeWidgets(nui::TitleBar* bar);

}   // namespace demo
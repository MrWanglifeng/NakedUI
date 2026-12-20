// NakedUI 组件示例 —— 全部独立示例程序的页面入口
#pragma once

namespace nui {
class Widget;
class Window;
}

namespace demo {

nui::Widget* makeCommonPage(nui::Window* win);
nui::Widget* makeButtonsPage(nui::Window* win);
nui::Widget* makeSelectionPage(nui::Window* win);
nui::Widget* makeTextInputsPage(nui::Window* win);
nui::Widget* makeNumericColorPage(nui::Window* win);
nui::Widget* makeContainersPage(nui::Window* win);
nui::Widget* makeNavigationPage(nui::Window* win);
nui::Widget* makeCommandsPage(nui::Window* win);
nui::Widget* makeDataPage(nui::Window* win);
nui::Widget* makeOverlaysPage(nui::Window* win);
nui::Widget* makeRibbonPage(nui::Window* win);
nui::Widget* makeDockPage(nui::Window* win);
nui::Widget* makeRibbonDockPage(nui::Window* win);
nui::Widget* makeAccordionPage(nui::Window* win);
nui::Widget* makeThemesPage(nui::Window* win);

}   // namespace demo
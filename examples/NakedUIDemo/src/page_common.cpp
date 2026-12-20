// 独立示例：通用组件总览（把全部基础组件按类别做成标签页，一窗全览）
#include "ui_helpers.h"

#include <memory>
#include <string>

using namespace nui;

namespace demo {

Widget* makeCommonPage(Window* win) {
    (void)win;
    auto* page = new Widget();
    page->setLayout(std::unique_ptr<Layout>(new Layout(Layout::Vertical, Margins(0), 0)));

    auto* tabs = new TabWidget(page);
    page->layout()->addWidget(tabs, 1);

    struct Entry {
        const char* title;
        IconId icon;
        Widget* (*builder)(Window*);
    };
    const Entry entries[] = {
        {"按钮与图标", IconId::Play, &makeButtonsPage},
        {"选择与分段", IconId::Check, &makeSelectionPage},
        {"文本与下拉", IconId::Text, &makeTextInputsPage},
        {"数值与取色", IconId::ZoomIn, &makeNumericColorPage},
        {"容器与标签页", IconId::Layers, &makeContainersPage},
        {"导航与状态", IconId::Menu, &makeNavigationPage},
        {"工具条与命令组", IconId::Grid, &makeCommandsPage},
        {"数据视图", IconId::Folder, &makeDataPage},
        {"浮层与对话框", IconId::Info, &makeOverlaysPage},
        {"主题总览", IconId::Settings, &makeThemesPage},
    };

    int idx = 0;
    for (const Entry& e : entries) {
        Widget* pageContent = e.builder(win);
        tabs->addTab(e.title, pageContent);
        tabs->setTabIcon(idx, e.icon);
        ++idx;
    }
    tabs->setCurrentIndex(0);

    return page;
}

}   // namespace demo
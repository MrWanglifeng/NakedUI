#include "nakedui/core/application.h"
#include "nakedui/core/window.h"
#include "nakedui/widgets/menu.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/commandgroup.h"
#include "nakedui/widgets/commandbutton.h"
#include "nakedui/widgets/ribbon.h"
#include "nakedui/widgets/ribbonform.h"
#include "nakedui/widgets/toolbar.h"
#include <cstdio>

using namespace nui;
namespace {
int failures = 0;
#define CHECK(expr) do { if (!(expr)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #expr); } } while (0)

void shared() {
    Window window;
    window.resize(960, 660);
    window.Widget::setVisible(true);
    window.setPopupPanelMode(Window::PopupPanelMode::Overlay);
    auto* bar = new RibbonBar(&window);
    bar->setGeometry(Rect(0, 0, 920, 148));
    auto* page = bar->addPage("Home");
    auto& commands = bar->commands();
    int refreshes = 0, events = 0, last = -1;
    int fullRefreshes = 0;
    bar->commandsRefreshed.connect([&] { ++fullRefreshes; });
    commands.changed.connect([&] { ++refreshes; });
    commands.triggered.connect([&](int id) { ++events; last = id; });
    {
        auto batch = commands.batch();
        for (int id = 1; id <= 1000; ++id) commands.add(id, "Tool " + std::to_string(id));
        commands.setTextKey(9, "common.undo");
        commands.setRoles(9, {"admin"});
        commands.setShortcut(9, "Ctrl+U");
        commands.setGroup({1, {9, 10}});
        commands.setRole("admin");
    }
    CHECK(commands.count() == 1000 && refreshes == 1 && fullRefreshes == 1);
    std::printf("batch=1000 fullRefreshes=%d\n", fullRefreshes);
    const int group = page->addGroup("Tools");
    const int index = page->addCommand(group, 9, RibbonPage::ItemSize::Large, true);
    const int other = page->addCommand(group, 10, RibbonPage::ItemSize::Large, true);
    bar->addQuickAccess(9, IconId::Undo, "Undo");
    Menu menu({});
    menu.setCommands(commands, {9, 10});
    Toolbar tools;
    tools.setCommands(commands, {9, 10});
    CHECK(page->itemTextByIndex(index) == "撤销" && page->itemAccessibleEnabled(index));
    CHECK(bar->quickAccessLabel(0) == "撤销" && bar->matchingCommandIds("撤销") == std::vector<int>{9});
    page->activateIndex(index);
    CHECK(events == 1 && last == 9 && commands.find(9)->checked && menu.items()[0].checked);
    CHECK(tools.isItemChecked(9) && bar->isQuickAccessChecked(9));
    page->activateIndex(other);
    CHECK(events == 2 && last == 10 && !page->isItemChecked(9) && page->isItemChecked(10));
    CHECK(!bar->isQuickAccessChecked(9));
    bar->setRole("viewer");
    CHECK(!page->itemAccessible(index) && menu.items().size() == 1 && tools.count() == 1);
    CHECK(bar->quickAccessCount() == 0 && bar->matchingCommandIds("撤销").empty());
    page->activateIndex(index);
    window.frameKeyPress('U', ControlModifier);
    CHECK(events == 2 && !commands.trigger(9));
    page->setItemHidden(10, true);
    bar->setRole("admin");
    CHECK(page->itemAccessible(index) && !page->itemAccessible(other));
    window.frameKeyPress('U', ControlModifier);
    CHECK(events == 3 && last == 9 && page->isItemChecked(9) && bar->isQuickAccessChecked(9));
    CHECK(setLanguage("en_US"));
    CHECK(page->itemTextByIndex(index) == "Undo" && bar->quickAccessLabel(0) == "Undo");
    CHECK(bar->matchingCommandIds("Undo") == std::vector<int>{9});
    commands.setShortcut(9, "Ctrl+K");
    window.frameKeyPress('U', ControlModifier);
    CHECK(events == 3);
    window.frameKeyPress('K', ControlModifier);
    CHECK(events == 4 && last == 9);
    commands.setEnabled(9, false);
    page->activateIndex(index);
    window.frameKeyPress('K', ControlModifier);
    CHECK(events == 4 && !page->itemAccessibleEnabled(index));
    commands.remove(9);
    CHECK(!page->itemAccessible(index) && !bar->quickAccessCount() && tools.count() == 1);
    CHECK(setLanguage("zh_CN"));
    std::printf("imported=1000 signals=%d triggered=%d\n", refreshes, events);
}

void palette() {
    Window window;
    window.resize(800, 540);
    window.Widget::setVisible(true);
    window.setPopupPanelMode(Window::PopupPanelMode::Overlay);
    auto* bar = new RibbonBar(&window);
    bar->setGeometry(Rect(0, 0, 760, 150));
    auto* page = bar->addPage("Home");
    const int index = page->addLargeToggle(page->addGroup("Group"), 47, "UniqueCommand", IconId::Undo);
    page->setItemCheckBox(47, true);
    page->setItemCheckState(47, RibbonPage::CheckState::Partially);
    auto& registry = bar->commands();
    registry.setRoles(47, {"admin"});
    registry.setRole("admin");
    int calls = 0;
    registry.triggered.connect([&](int id) { if (id == 47) ++calls; });
    page->activateIndex(index);
    CHECK(calls == 1 && page->isItemChecked(47) && registry.find(47)->checked);
    bar->openCommandSearchAt(Rect(240, 30, 80, 22));
    auto* overlay = window.topOverlay();
    auto* query = dynamic_cast<LineEdit*>(window.focusWidget());
    CHECK(overlay && query);
    if (!query || !overlay) return;
    query->setText("UniqueCommand");
    registry.setRole("viewer");
    window.frameKeyPress(Key_Return, 0);
    CHECK(window.topOverlay() == overlay && calls == 1);
    if (window.topOverlay() != overlay) return;
    registry.setRole("admin");
    CHECK(query->text() == "UniqueCommand");
    window.frameKeyPress(Key_Return, 0);
    CHECK(calls == 2 && !registry.find(47)->checked && !window.topOverlay());

    CommandGroup group;
    group.resize(330, 66);
    group.setCommandRegistry(&registry);
    auto* button = group.addButton(47, "Old", IconId::Folder);
    CHECK(button->text() == "UniqueCommand" && button->icon() == IconId::Undo);
    registry.setRole("viewer");
    CHECK(group.buttonRect(0).isEmpty());
    button->clicked.emit();
    CHECK(calls == 2);
    registry.setRole("admin");
    button->clicked.emit();
    CHECK(calls == 3 && registry.find(47)->checked);
}

void externalBar() {
    RibbonForm form;
    auto* bar = form.ribbonBar();
    auto& registry = bar->commands();
    registry.add(31, "A");
    registry.add(32, "B");
    registry.setRoles(31, {"admin"});
    form.setQuickAccessCommands({31, 32});
    registry.setRole("viewer");
    CHECK(form.quickAccessBar()->count() == 1);
    CHECK(form.quickAccessCommands() == std::vector<int>({31, 32}));
    int calls = 0;
    registry.triggered.connect([&](int) { ++calls; });
    form.quickAccessBar()->clicked.emit(31);
    CHECK(calls == 0);
    registry.setRole("admin");
    CHECK(form.quickAccessBar()->count() == 2);
    form.quickAccessBar()->clicked.emit(31);
    CHECK(calls == 1);
}
} // namespace

int main() {
    shared();
    palette();
    externalBar();
    std::printf("ribbon sync failures=%d\n", failures);
    return failures ? 1 : 0;
}

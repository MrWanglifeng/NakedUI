#include "nakedui/core/command.h"
#include "nakedui/core/application.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/core/window.h"
#include "nakedui/model/vector_table_model.h"
#include "nakedui/widgets/menu.h"
#include "nakedui/widgets/tableview.h"
#include "nakedui/widgets/toolbar.h"

#include <cstdio>
#include <memory>

using namespace nui;
namespace {
int failures = 0;
#define CHECK(e) do { if (!(e)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #e); } } while (0)

void click(Toolbar& bar, int index) {
    const auto r = bar.itemRect(index);
    for (MouseAction action : {MousePress, MouseRelease}) {
        MouseEvent e(action, Point(r.x + r.w / 2, r.y + r.h / 2), Point(), MouseButton::Left,
                     action == MousePress ? LeftButton : 0, 0, 0);
        bar.sendEvent(e);
    }
}

void testKeys() {
    CHECK((Shortcut::parse("Shift+F3") == Shortcut{Key_F3, ShiftModifier}));
    CHECK((Shortcut::parse("ctrl+f") == Shortcut{'F', ControlModifier}));
    CHECK(!Shortcut::parse("Ctrl+Ctrl+C") && !Shortcut::parse("Alt+") && !Shortcut::parse("F25"));
    Window a("first"), b("second");
    a.resize(500, 240);
    b.resize(500, 240);
    // 使用框架虚拟输入，显式标为可见；激活由 frameActivation 驱动。
    a.Widget::setVisible(true);
    b.Widget::setVisible(true);
    auto* table = new TableView(&a);
    auto* input = new LineEdit(&a);
    table->setGeometry(Rect(0, 0, 400, 150));
    input->setGeometry(Rect(0, 160, 400, 28));
    CommandRegistry app, window, popup, focused;
    auto& registry = Application::instance().shortcuts();
    std::vector<int> events;
    const auto add = [&](CommandRegistry& commands, int id) {
        commands.add(id, "command", IconId::None, "", "Ctrl+F");
        commands.triggered.connect([&](int key) { events.push_back(key); });
    };
    add(app, 1);
    add(window, 2);
    add(popup, 3);
    add(focused, 4);
    const int global = registry.bind(app, ShortcutScope::Application);
    const int local = registry.bind(window, ShortcutScope::Window, &a);
    CHECK(local == registry.bind(window, ShortcutScope::Window, &a));
    CHECK(registry.bind(app, ShortcutScope::Popup) == 0);
    table->setFocus();
    a.frameKeyPress('F', ControlModifier); // 表格查找默认关闭
    b.frameKeyPress('F', ControlModifier);
    CHECK(events == std::vector<int>({2, 1}));
    a.frameActivation(false);
    a.frameKeyPress('F', ControlModifier);
    CHECK(events.size() == 2);
    a.frameActivation(true);
    auto* overlay = new Widget;
    overlay->setGeometry(Rect(0, 0, 100, 100));
    a.addOverlay(overlay);
    registry.bind(popup, ShortcutScope::Popup, overlay);
    a.frameKeyPress('F', ControlModifier);
    CHECK(events == std::vector<int>({2, 1, 3}));
    a.dismissAllOverlays();
    input->setFocus();
    registry.bind(focused, ShortcutScope::Focus, input);
    a.frameKeyPress('F', ControlModifier);
    CHECK(events.back() == 4 && events.size() == 4);
    input->compositionEvent("拼", false);
    a.frameKeyPress('F', ControlModifier);
    a.frameKeyPress(Key_Escape, NoModifier);
    CHECK(events.size() == 4 && input->isComposing());
    input->compositionEvent("", false);
    for (int c : {'C', 'V', 'Z', 'Y'}) {
        focused.add(c, "text", IconId::None, "", std::string("Ctrl+") + char(c));
    }
    input->setText("元");
    input->setCaret(input->text().size());
    a.frameCharInput("素");
    CHECK(input->text() == "元素");
    a.frameKeyPress('Z', ControlModifier);
    CHECK(input->text() == "元" && events.size() == 4);
    a.frameKeyPress('Y', ControlModifier);
    CHECK(input->text() == "元素" && events.size() == 4);
    table->setFocus();
    int conflicts = 0;
    auto observe = registry.ambiguous.scopedConnect([&](ShortcutConflict conflict) {
        ++conflicts;
        CHECK(conflict.first == 2 && conflict.second == 5);
    });
    window.add(5, "conflict", IconId::None, "", "ctrl+F");
    CHECK(registry.conflicts(a).size() == 1 && registry.conflicts(b).empty());
    a.frameKeyPress('F', ControlModifier);
    CHECK(conflicts == 1 && events.size() == 4);
    window.setEnabled(5, false);
    CHECK(registry.conflicts(a).empty());
    window.setShortcut(2, "Shift+F3");
    a.frameKeyPress(Key_F3, ShiftModifier);
    CHECK(events.size() == 5 && events.back() == 2);
    window.setRoles(2, {"owner"});
    window.setRole("reader");
    a.frameKeyPress(Key_F3, ShiftModifier);
    CHECK(events.size() == 5);
    window.setRole("owner");
    window.setShortcut(2, "F3");
    a.frameKeyPress(Key_F3, NoModifier);
    CHECK(events.size() == 6 && events.back() == 2);
    registry.unbind(local);
    a.frameKeyPress('F', ControlModifier);
    CHECK(events.back() == 1 && events.size() == 7);
    registry.unbind(global);
    a.frameKeyPress('F', ControlModifier);
    CHECK(events.size() == 7);
}

void run() {
    CommandRegistry commands;
    int runs = 0, updates = 0;
    commands.changed.connect([&] { ++updates; });
    {
        auto batch = commands.batch();
        commands.add(10, "打开", IconId::File);
        auto nested = commands.batch();
        commands.add(11, "甲");
        commands.add(12, "乙");
        CHECK(commands.setGroup({1, {11, 12}}));
        CHECK(!commands.setGroup({2, {11, 12}}));
        CHECK(commands.setChecked(11, true));
        CHECK(!updates);
    }
    CHECK(updates == 1);
    VectorTableModel rows;
    rows.setColumnCount(3);
    rows.setRowCount(3);
    Window win("commands");
    win.resize(640, 400);
    win.setPopupPanelMode(Window::PopupPanelMode::Overlay);
    auto& view = *new TableView(&win);
    view.setGeometry(Rect(0, 60, 500, 290));
    view.setModel(&rows);
    view.setSelectionMode(TableView::SelectionMode::Range);
    view.setContextCommands(&commands, {10, 11, 12});
    commands.triggered.connect(view.guard(), [&](int id) {
        ++runs;
        if (id == 10) rows.setCell(view.selection().top, view.selection().left, "ok");
    });
    auto& bar = *new Toolbar(Toolbar::Orientation::Horizontal, &win);
    bar.setGeometry(Rect(0, 0, 500, 48));
    bar.setCommands(commands, {10, 0, 11, 12});
    Menu menu({});
    menu.setCommands(commands, {10, 11, 12});
    CHECK(bar.count() == 4 && menu.items().size() == 3 && bar.isItemChecked(11) && menu.items()[1].checked);
    MouseEvent right(MousePress, Point(145, 32), Point(), MouseButton::Right, RightButton, 0, 0);
    view.sendEvent(right);
    auto* context = dynamic_cast<Menu*>(win.topOverlay());
    CHECK(context && context->items()[0].id == 10 && view.selection().top == 1 && view.selection().left == 1);
    commands.setText(10, "更名");
    commands.setIcon(10, IconId::Layers);
    CHECK(context && context->items()[0].label == "更名" && context->items()[0].icon == IconId::Layers);
    CHECK(menu.items()[0].label == bar.itemText(10) && bar.itemIcon(10) == IconId::Layers);
    if (context) {
        context->setFocus();
        win.frameKeyPress(Key_Return, 0);
    }
    CHECK(runs == 1 && rows.cellText(1, 1) == "ok");
    click(bar, 3);
    CHECK(runs == 2 && bar.isItemChecked(12) && !bar.isItemChecked(11));
    CHECK(menu.items()[2].checked && !menu.items()[1].checked);
    click(bar, 3);
    CHECK(runs == 3 && bar.isItemChecked(12) && commands.find(12)->checked);
    commands.setEnabled(10, false);
    click(bar, 0);
    CHECK(!commands.trigger(10) && !menu.items()[0].enabled && !bar.isItemEnabled(10) && runs == 3);
    commands.setRoles(11, {"设计"});
    commands.setRole("审查");
    CHECK(menu.items().size() == 2 && bar.count() == 3 && !commands.trigger(11));
    commands.setRole("设计");
    CHECK(menu.items().size() == 3 && commands.canTrigger(11));
    commands.remove(11);
    CHECK(!commands.trigger(11) && menu.items().size() == 2 && bar.count() == 3);
    {
        Menu ephemeral({});
        ephemeral.setCommands(commands, {12});
        Toolbar temp;
        temp.setCommands(commands, {12});
    }
    CHECK(commands.setText(12, "修改") && bar.itemText(12) == "修改");
    {
        auto shortLived = std::make_unique<CommandRegistry>();
        shortLived->add(22, "临时");
        bar.setCommands(*shortLived, {22});
        menu.setCommands(*shortLived, {22});
        view.setContextCommands(shortLived.get(), {22});
    }
    CHECK(menu.items().empty() && !bar.count());
    view.sendEvent(right);
    CHECK(!win.topOverlay());
}
}
int main() {
    run();
    testKeys();
    std::printf("shared command test: fails=%d\n", failures);
    return failures ? 1 : 0;
}

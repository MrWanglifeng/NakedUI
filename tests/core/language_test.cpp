#include "nakedui/core/application.h"
#include "nakedui/graphics/font.h"
#ifdef _WIN32
#include "platform/win32/win32_font_catalog.h"
#include "text/ttf_font_engine.h"
#endif
#include "nakedui/core/language.h"
#include "nakedui/core/window.h"
#include "nakedui/model/vector_table_model.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/checkbox.h"
#include "nakedui/widgets/dialog.h"
#include "nakedui/widgets/filterpanel.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/menu.h"
#include "nakedui/widgets/ribbon.h"
#include "nakedui/widgets/tableview.h"
#include <cstdio>

using namespace nui;
namespace {
int failures = 0;
#define CHECK(expr) do { if (!(expr)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #expr); } } while (0)

void switchWhileOpen() {
    CHECK(language() == "zh_CN" && tr("find.title") == "查找和替换");
    addTranslation("zh_CN", "test.fallback", "回退 {0} {1}");
    addTranslation("zh_CN", "test.title", "加载");
    const std::string longName = "Load previous project with all attached files";
    addTranslation("en_US", "test.title", longName);
    int switches = 0;
    auto connection = languageChanged().scopedConnect([&] { ++switches; });
    CHECK(!setLanguage("unsupported") && setLanguage("zh_CN") && switches == 0);
    CHECK(tr("missing") == "missing" && tr("missing", {}, "Default") == "Default");
    CHECK(tr("filter.count", {"1", "3"}) == "已选 1 / 3");

    VectorTableModel source;
    source.setHeaders({"名称"});
    source.setRowCount(1);
    source.setCell(0, 0, "用户数据");
    Window window;
    auto* table = new TableView(&window);
    table->setModel(&source);
    table->setGeometry(Rect(0, 0, 480, 240));
    table->setFindReplaceEnabled(true);
    table->openFindReplace();
    auto* find = table->findReplaceWindow();
    CHECK(find && table->findReplaceOpen());
    if (!find) return;
    std::vector<LineEdit*> edits;
    std::vector<Button*> buttons;
    std::vector<CheckBox*> options;
    for (auto* child : find->children()) {
        if (auto* input = dynamic_cast<LineEdit*>(child)) edits.push_back(input);
        if (auto* button = dynamic_cast<Button*>(child)) buttons.push_back(button);
        if (auto* check = dynamic_cast<CheckBox*>(child)) options.push_back(check);
    }
    CHECK(edits.size() == 2 && buttons.size() == 5 && options.size() == 2);
    if (edits.size() != 2 || buttons.size() != 5 || options.size() != 2) return;
    edits[0]->setText("用户");
    edits[1]->setText("user input {0}");
    edits[1]->setFocus();
    edits[1]->setCaret(4);
    options[1]->setChecked(true);

    FilterPanel filter;
    filter.open(0, "DN", {"a", "abc", "b"}, {"b"});
    filter.setSearchText("ab");
    auto* search = dynamic_cast<LineEdit*>(filter.children().front());
    CHECK(search && filter.visibleCount() == 1 && filter.checkedCount() == 1);
    RibbonBar ribbon;
    RibbonCommandSearchButton searchButton, custom;
    custom.setTooltip("我的按钮");
    auto& commands = ribbon.commands();
    commands.add(11, "original", IconId::None, "", "Ctrl+L");
    commands.setTextKey(11, "test.title");
    Menu menu({});
    menu.setCommands(commands, {11});
    const int chineseWidth = menu.sizeHint().w;
    CHECK(menu.items()[0].label == "加载");
    MenuItem item;
    item.labelKey = "table.column";
    item.labelArgs = {"7"};
    Menu header({item});
    int refreshes = 0;
    commands.changed.connect([&] { ++refreshes; });
    Dialog* dialog = showConfirmDialog(&window, "原始标题", "保留内容", [] {});
    CHECK(dialog->buttonAt(1)->text() == "确定");
    CHECK(Application::instance().setLanguage("en_US"));
    CHECK(refreshes == 1 && switches == 1);
    CHECK(tr("test.fallback", {"{1}", "B"}) == "回退 {1} B");
    CHECK(tr("test.fallback", {"ok"}) == "回退 ok {1}");
    std::printf("menu label=%s width=%d -> %d\n", menu.items()[0].label.c_str(), chineseWidth, menu.sizeHint().w);
    CHECK(menu.items()[0].label == longName);
    CHECK(menu.sizeHint().w > chineseWidth);
    CHECK(header.items()[0].label == "Column 7");
    CHECK(commands.find(11)->shortcut == "Ctrl+L" && custom.tooltip() == "我的按钮");
    CHECK(ribbon.newCommandsGroupTitle() == "New commands" && searchButton.tooltip() == "Search commands");
    CHECK(dialog->title() == "原始标题" && dialog->buttonAt(0)->text() == "Cancel" && dialog->buttonAt(1)->text() == "OK");
    CHECK(find->title() == "Find and replace" && buttons.front()->text() == "Find previous");
    CHECK(search && search->placeholder() == "Search DN…" && filter.searchText() == "ab" && filter.checkedCount() == 1);
    CHECK(edits[1]->hasFocus() && edits[1]->caret() == 4 && edits[1]->text() == "user input {0}");
    CHECK(edits[0]->text() == "用户" && options[1]->isChecked() && source.cellText(0, 0) == "用户数据");
    for (int i = 0; i < 5; ++i) {
        CHECK(buttons[i]->width() >= buttons[i]->sizeHint().w && buttons[i]->geometry().right() <= find->width());
        if (i) CHECK(buttons[i - 1]->geometry().right() < buttons[i]->x());
    }
    CHECK(refreshes == 1 && setLanguage("zh_CN") && refreshes == 2 && switches == 2);
    CHECK(find->title() == "查找和替换" && buttons[1]->text() == "查找下一个");
    CHECK(menu.items()[0].label == "加载" && header.items()[0].label == "列 7");
    CHECK(dialog->buttonAt(0)->text() == "取消" && edits[1]->text() == "user input {0}");
    dialog->close();
    table->closeFindReplace();

    Window menuOwner;
    menuOwner.resize(640, 400);
    menuOwner.setPopupPanelMode(Window::PopupPanelMode::Overlay);
    auto* popup = Menu::popupCommandsAt(&menuOwner, Rect(10, 10, 60, 20), commands, {11});
    CHECK(popup && popup->width() == chineseWidth);
    CHECK(setLanguage("en_US"));
    CHECK(popup && popup->width() > chineseWidth && popup->width() == popup->sizeHint().w);
    CHECK(setLanguage("zh_CN") && popup && popup->width() == chineseWidth);
    menuOwner.dismissAllOverlays();
}
} // namespace

int main() {
#ifdef _WIN32
    TtfFontEngine font(&win32::resolveFontFiles);
    setFontEngine(&font);
#endif
    switchWhileOpen();
    CHECK(setLanguage("en_US"));
    CHECK(setLanguage("zh_CN"));
    std::printf("language failures=%d\n", failures);
    setFontEngine(nullptr);
    return failures ? 1 : 0;
}

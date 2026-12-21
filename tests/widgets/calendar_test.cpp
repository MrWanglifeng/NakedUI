#include "nakedui/core/application.h"
#include "nakedui/core/window.h"
#include "nakedui/model/vector_table_model.h"
#include "nakedui/widgets/dateedit.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/tableview.h"
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <memory>

using namespace nui;
namespace {
int failures = 0;
#define CHECK(...) do { if (!(__VA_ARGS__)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #__VA_ARGS__); } } while (0)

void dates() {
    Date d{2024, 2, 29};
    CHECK(!Date::parse("1900-02-29", d) && d == Date{2024, 2, 29});
    CHECK(Date::parse("2000-02-29", d) && d.weekday() == 1);
    CHECK(d.addMonths(12) == Date{2001, 2, 28});
    CHECK(Date{1900, 2, 28}.addDays(1) == Date{1900, 3, 1});
    CHECK(Date{2023, 12, 31}.addDays(1) == Date{2024, 1, 1});
    CHECK(!Date{1, 1, 1}.addDays(-1).isValid());
    CHECK(!Date{9999, 12, 31}.addDays(1).isValid());
    CHECK(!d.addDays(std::numeric_limits<int>::max()).isValid());
    CHECK(!d.addMonths(std::numeric_limits<int>::min()).isValid());
    for (auto* bad : {"2024-02-30", "2024-04-31", "2024-1-02", "0000-01-01", "2024.12.31", "2024-02-2a"})
        CHECK(!Date::parse(bad, d));
    DateTime dateTime;
    CHECK(DateTime::parse("2024-02-29T23:59:59", dateTime));
    CHECK(dateTime.toString() == "2024-02-29 23:59:59");
    for (auto* bad : {"2024-02-29 24:00:00", "2024-02-29 23:60:00", "2024-02-29 23:59:60",
                      "1900-02-29 12:00:00", "2024-01-01 12:00:00+08:00"})
        CHECK(!DateTime::parse(bad, dateTime));
}

void ranges() {
    Calendar grid;
    grid.resize(293, 271);
    grid.setSelectionMode(Calendar::SelectionMode::Range);
    CHECK(grid.setDateRange({2023,12,25}, {2024,3,5}));
    CHECK(grid.selectRange({2024,1,2}, {2023,12,28}));
    CHECK(grid.rangeStart() == Date{2023,12,28} && grid.rangeEnd() == Date{2024,1,2});
    CHECK(!grid.selectRange({2023,12,24}, {2024,1,1}));
    auto key = [&](int code) { KeyEvent e(code, 0, ""); return grid.keyPressEvent(e); };
    auto click = [&](Date d) {
        const auto rect = grid.dayRect(d);
        const Point point(rect.x + rect.w / 2, rect.y + rect.h / 2);
        CHECK(!rect.isEmpty() && grid.dateAt(point) == d);
        MouseEvent event(MousePress, point, {}, MouseButton::Left, LeftButton, 0, 0);
        grid.mousePressEvent(event);
    };
    int activated = 0;
    grid.activated.connect([&](Date, Date) { ++activated; });
    click({2023,12,31});
    CHECK(grid.awaitingEnd() && key(Key_Right) && grid.cursorDate() == Date{2024,1,1});
    CHECK(key(Key_Escape) && !grid.awaitingEnd() && grid.rangeStart() == Date{2023,12,28});
    click({2023,12,31});
    CHECK(key(Key_Right) && key(Key_Return) && activated == 1);
    CHECK(grid.rangeStart() == Date{2023,12,31} && grid.rangeEnd() == Date{2024,1,1});
    CHECK(grid.setCursorDate({2024,1,31}) && key(Key_PageDown) && grid.cursorDate() == Date{2024,2,29});
    for (int day = 1; day <= 29; ++day) {
        const Date d{2024, 2, day};
        const Rect rect = grid.dayRect(d);
        CHECK(grid.dateAt({rect.x + 1, rect.y + 1}) == d);
        CHECK(grid.dateAt({rect.right() - 1, rect.bottom() - 1}) == d);
    }
    CHECK(key(Key_PageDown) && grid.cursorDate() == Date{2024,3,5});
    CHECK(key(Key_Right) && grid.cursorDate() == grid.maximumDate());
    grid.setEnabled(false);
    CHECK(!key(Key_Left) && grid.cursorDate() == grid.maximumDate());
}

void navigation() {
    Calendar grid;
    const auto size = grid.minimumSizeHint();
    grid.resize(size.w, size.h);
    CHECK(grid.setDate({2024, 2, 29}));
    int changed = 0, activated = 0;
    grid.selectionChanged.connect([&](Date, Date) { ++changed; });
    grid.activated.connect([&](Date, Date) { ++activated; });
    auto click = [&](int offset) {
        const int x = grid.dp(std::abs(offset));
        MouseEvent e(MousePress, {offset < 0 ? x : grid.width() - x, grid.dp(22)},
                     {}, MouseButton::Left, LeftButton, 0, 0);
        CHECK(grid.mousePressEvent(e));
    };
    click(-22);
    CHECK(grid.cursorDate() == Date{2023, 2, 28});
    click(22);
    CHECK(grid.cursorDate() == Date{2024, 2, 28});
    CHECK(grid.setCursorDate({2024, 12, 31}));
    click(52);
    CHECK(grid.cursorDate() == Date{2025, 1, 31});
    click(-52);
    CHECK(grid.cursorDate() == Date{2024, 12, 31});
    KeyEvent back(Key_PageUp, ControlModifier, ""), forward(Key_PageDown, ControlModifier, "");
    CHECK(grid.keyPressEvent(back) && grid.cursorDate() == Date{2023, 12, 31});
    CHECK(grid.keyPressEvent(forward) && grid.cursorDate() == Date{2024, 12, 31});
    CHECK(grid.date() == Date{2024, 2, 29} && changed == 0 && activated == 0);
    grid.setSelectionMode(Calendar::SelectionMode::Range);
    CHECK(grid.setDateRange({2023, 3, 1}, {2025, 2, 7}));
    click(-22);
    CHECK(grid.cursorDate() == Date{2024, 2, 29});
    KeyEvent choose(Key_Return, 0, "");
    CHECK(grid.keyPressEvent(choose) && grid.awaitingEnd());
    click(22);
    CHECK(grid.awaitingEnd() && grid.cursorDate() == Date{2025, 2, 7});
    click(22);
    click(52);
    CHECK(grid.cursorDate() == grid.maximumDate() && changed == 0 && activated == 0);
    CHECK(grid.keyPressEvent(choose) && grid.rangeStart() == Date{2024, 2, 29});
    CHECK(grid.rangeEnd() == grid.maximumDate() && changed == 1 && activated == 1);
}

void editing(Window::PopupPanelMode mode) {
    Window host;
    host.resize(650, 480);
    host.setPopupPanelMode(mode);
    auto* input = new DateTimeEdit(&host);
    input->setGeometry(Rect(20, 20, 260, 32));
    auto* other = new LineEdit(&host);
    other->setGeometry(Rect(300, 20, 180, 32));
    CHECK(input->setDateTimeRange({{2000,1,1}}, {{2024,12,31},23,59,59}));
    CHECK(input->setDateTime({{2024,2,28},23,59,59}));
    CHECK(!input->setDateTime({{2025,1,1}}));
    int changed = 0, invalid = 0;
    input->dateTimeChanged.connect([&](DateTime) { ++changed; });
    input->inputRejected.connect([&] { ++invalid; });
    host.show();
    input->editor()->setFocus();
    host.frameKeyPress(Key_F4, 0);
    auto* calendar = input->calendar();
    CHECK(calendar && calendar->window());
    if (!calendar || !calendar->window()) return;
    auto* popup = calendar->window();
    CHECK((mode == Window::PopupPanelMode::TopLevel) == (popup != &host));
    const auto r = calendar->windowRect();
    const Point prevYear(r.x + calendar->dp(22), r.y + calendar->dp(22));
    popup->framePointer(PointerAction::Press, prevYear, MouseButton::Left, LeftButton, 0, 0);
    popup->framePointer(PointerAction::Release, prevYear, MouseButton::Left, NoButton, 0, 0);
    CHECK(input->isCalendarOpen() && input->calendar() == calendar);
    if (!input->isCalendarOpen()) return;
    CHECK(calendar->cursorDate() == Date{2023,2,28} && changed == 0);
    popup->frameKeyPress(Key_Right, 0);
    popup->frameKeyPress(Key_Escape, 0);
    Application::instance().processEvents();
    CHECK(!input->isCalendarOpen() && input->date() == Date{2024,2,28} && changed == 0);
    CHECK(host.focusWidget() == input->editor());
    input->openCalendar();
    calendar = input->calendar();
    CHECK(calendar && calendar->window());
    if (!calendar || !calendar->window()) return;
    popup = calendar->window();
    popup->frameKeyPress(Key_Right, 0);
    popup->frameKeyPress(Key_Return, 0);
    Application::instance().processEvents();
    CHECK(!input->isCalendarOpen() && input->text() == "2024-02-29 23:59:59" && changed == 1);
    input->editor()->setText("2024-02-30 01:02:03");
    CHECK(!input->commit() && invalid == 1 && changed == 1);
    input->cancel();
    CHECK(input->editor()->text() == "2024-02-29 23:59:59");
    input->editor()->setFocus();
    input->editor()->setText("2024-03-01 00:00:00");
    other->setFocus();
    CHECK(input->text() == "2024-03-01 00:00:00" && changed == 2);
    input->openCalendar();
    input->setEnabled(false);
    CHECK(!input->isCalendarOpen());
    input->openCalendar();
    CHECK(!input->isCalendarOpen() && !input->commit());
    host.close();
    Application::instance().processEvents();
}

void cellEditing() {
    VectorTableModel source;
    source.setHeaders({"检查日期", "结束时间"});
    source.setColumnIds({"day", "end"});
    source.setRowCount(1);
    source.setRow(0, {"2000-02-28", "2024-02-29 23:59:59"});
    Window host;
    host.resize(680, 450);
    host.setPopupPanelMode(Window::PopupPanelMode::Overlay);
    auto* view = new TableView(&host);
    view->setGeometry(host.rect());
    view->setModel(&source);
    view->setColumnWidths({220, 320});
    view->setEditable(true);
    view->setUndoEnabled(true);
    view->setColumnEditor(0, CellEditorFactory::dateEdit({1900,1,1}, {2024,12,31}));
    view->setColumnEditor(1, CellEditorFactory::dateTimeEdit());
    host.show();
    CHECK(view->beginEdit(0, 0));
    auto* date = dynamic_cast<DateEdit*>(view->activeEditor());
    if (!date) { CHECK(false); return; }
    date->editor()->setText("1900-02-29");
    host.frameKeyPress(Key_Return, 0);
    CHECK(view->isEditing() && source.cellText(0, 0) == "2000-02-28");
    date->editor()->setText("2000-02-28");
    host.frameKeyPress(Key_F4, 0);
    CHECK(date->isCalendarOpen() && view->isEditing());
    host.frameKeyPress(Key_Right, 0);
    host.frameKeyPress(Key_Escape, 0);
    CHECK(view->isEditing() && !date->isCalendarOpen() && source.cellText(0, 0) == "2000-02-28");
    host.frameKeyPress(Key_F4, 0);
    host.frameKeyPress(Key_Right, 0);
    host.frameKeyPress(Key_Return, 0);
    CHECK(date->text() == "2000-02-29" && source.cellText(0, 0) == "2000-02-28");
    host.frameKeyPress(Key_Return, 0);
    CHECK(!view->isEditing() && source.cellText(0, 0) == "2000-02-29");
    CHECK(view->undo() && source.cellText(0, 0) == "2000-02-28");
    CHECK(view->beginEdit(0, 1));
    auto* timestamp = dynamic_cast<DateTimeEdit*>(view->activeEditor());
    if (!timestamp) { CHECK(false); return; }
    timestamp->editor()->setText("2024-12-31 23:59:60");
    CHECK(!view->tryCommitEdit() && source.cellText(0, 1) == "2024-02-29 23:59:59");
    timestamp->editor()->setText("2024-12-31 23:59:59");
    CHECK(view->tryCommitEdit() && source.cellText(0, 1) == "2024-12-31 23:59:59");
    for (int i = 0; i < 100; ++i) {
        CHECK(view->beginEdit(0, i % 2));
        auto* field = dynamic_cast<DateEdit*>(view->activeEditor());
        if (!field) { CHECK(false); break; }
        field->openCalendar();
        CHECK(field->isCalendarOpen());
        view->cancelEdit();
        CHECK(!view->isEditing() && !host.topOverlay());
    }
    host.close();
}
} // namespace

int main() {
    if (!Application::instance().init()) return 2;
    dates();
    ranges();
    navigation();
    editing(Window::PopupPanelMode::Overlay);
    editing(Window::PopupPanelMode::TopLevel);
    cellEditing();
    std::printf("calendar and time failures=%d\n", failures);
    return failures ? 1 : 0;
}

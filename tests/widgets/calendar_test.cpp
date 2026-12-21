#include "nakedui/core/application.h"
#include "nakedui/core/window.h"
#include "nakedui/anim/anim.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/model/vector_table_model.h"
#include "nakedui/widgets/dateedit.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/tableview.h"
#include "raster/display_list_canvas.h"
#include <algorithm>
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

// 面板表面回归：悬停底色、光晕、文字必须共用同一矩形与同一档圆角，
// 标题不再铺 hover 底板，年视图年份文字与高亮块同心。
DisplayList snapshot(Calendar& cal) {
    DisplayList list;
    DisplayListCanvas canvas(list, cal.rect(), cal.scaleFactor());
    cal.paint(canvas);
    return list;
}

void settle() {
    for (int i = 0; i < 40; ++i) anim::tickAll(16.0);
}

void hoverAt(Calendar& cal, Point p) {
    MouseEvent e(MouseAction::MouseMove, p, p, MouseButton::None, NoButton, 0, NoModifier);
    cal.mouseMoveEvent(e);
    settle();
}

bool sameRect(const Rect& a, const Rect& b) { return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h; }

bool contains(const Rect& outer, Point p) {
    return p.x >= outer.x && p.x < outer.right() && p.y >= outer.y && p.y < outer.bottom();
}

void surface() {
    Calendar cal;
    cal.resize(320, 300);
    CHECK(cal.setDate({2026, 12, 21}));
    const int themeRadius = cal.theme().radius;

    // ---- 1. 日格悬停：底色 + 统一光晕 + 文字，三者同一矩形、同一圆角 ----
    const Date day{2026, 12, 10};
    const Rect dr = cal.dayRect(day);
    CHECK(!dr.isEmpty());
    if (dr.isEmpty()) return;
    const Rect chip = dr.adjusted(1, 1, -1, -1);
    const int chipRadius = std::min(themeRadius, chip.h / 2);
    hoverAt(cal, Point(dr.x + dr.w / 2, dr.y + dr.h / 2));
    auto list = snapshot(cal);
    const DrawCmd* chipFill = nullptr;
    const DrawCmd* chipGlow = nullptr;
    Rect dayText;
    for (const auto& c : list.cmds) {
        if (c.type == CmdType::FillRoundRect && sameRect(c.rect, chip)) chipFill = &c;
        if (c.type == CmdType::Shadow && sameRect(c.rect, chip)) chipGlow = &c;
        if (c.type == CmdType::Text && c.text == "10" && sameRect(c.rect, chip)) dayText = c.rect;
    }
    CHECK(chipFill != nullptr);
    if (chipFill) CHECK(static_cast<int>(std::lround(chipFill->radius)) == cal.dp(chipRadius));
    // 光晕复用 paintSurfaceGlow：它是画在"同一个矩形、同一个圆角"上的
    CHECK(chipGlow != nullptr);
    if (chipGlow) CHECK(static_cast<int>(std::lround(chipGlow->radius)) == cal.dp(chipRadius));
    // 文字画在 chip 上，位置计算只有一份，不会出现"块和字差半个像素"
    CHECK(sameRect(dayText, chip));

    // ---- 1b. 日格 hover 必须是淡入，不能一帧到终值（换一个干净的面板来取初值）----
    {
        Calendar fade;
        fade.resize(320, 300);
        CHECK(fade.setDate({2026, 12, 21}));
        const Rect fr = fade.dayRect({2026, 12, 11});
        const Rect fchip = fr.adjusted(1, 1, -1, -1);
        auto chipAlpha = [&]() {
            for (const auto& c : snapshot(fade).cmds)
                if (c.type == CmdType::FillRoundRect && sameRect(c.rect, fchip)) return static_cast<int>(c.color.a);
            return 0;
        };
        const Point fp(fr.x + fr.w / 2, fr.y + fr.h / 2);
        MouseEvent start(MouseAction::MouseMove, fp, fp, MouseButton::None, NoButton, 0, NoModifier);
        fade.mouseMoveEvent(start);
        int early = 0;
        int settled = 0;
        int last = 0;
        bool grew = false;   // 至少出现过一次"中间值"，即真的是渐变
        for (int i = 1; i <= 20; ++i) {
            anim::tickAll(16.0);
            const int a = chipAlpha();
            if (i == 2) early = a;
            if (a > last) grew = true;
            last = a;
        }
        settled = last;
        std::printf("fade ramp: 32ms=%d full=%d\n", early, settled);
        CHECK(grew);            // 中途出现过新亮度：确实在渐变
        CHECK(early > 0);       // 已经开始出现，不是"没反应"
        CHECK(early < settled); // 也不是一帧就跳到终值
    }

    // ---- 2. 翻页按钮悬停：底色与光晕同一矩形、圆角取 min(主题圆角, 边长/2) ----
    const Point arrowPoint(cal.dp(22), cal.dp(22));
    hoverAt(cal, arrowPoint);
    list = snapshot(cal);
    const DrawCmd* arrowFill = nullptr;
    for (const auto& c : list.cmds)
        if (c.type == CmdType::FillRoundRect && contains(c.rect, arrowPoint) && c.rect.w == c.rect.h) arrowFill = &c;
    CHECK(arrowFill != nullptr);
    if (arrowFill) {
        const int expect = std::min(themeRadius, arrowFill->rect.w / 2);
        CHECK(static_cast<int>(std::lround(arrowFill->radius)) == cal.dp(expect));
        const DrawCmd* arrowGlow = nullptr;
        for (const auto& c : list.cmds)
            if (c.type == CmdType::Shadow && sameRect(c.rect, arrowFill->rect)) arrowGlow = &c;
        CHECK(arrowGlow != nullptr);
        if (arrowGlow) CHECK(static_cast<int>(std::lround(arrowGlow->radius)) == cal.dp(expect));
    }

    // ---- 3. 年月标题：悬停不再铺底板，文字矩形仍居中，颜色过渡到强调色 ----
    const Point titlePoint(cal.width() / 2, cal.dp(22));
    hoverAt(cal, titlePoint);
    list = snapshot(cal);
    int capsule = 0;
    Rect titleText;
    Color titleColor;
    bool titleInk = false;
    for (const auto& c : list.cmds) {
        if (c.type == CmdType::FillRoundRect && contains(c.rect, titlePoint) && c.rect.w > cal.dp(60) && c.rect.w < cal.width() - cal.dp(4)) ++capsule;
        if (c.type == CmdType::Text && contains(c.rect, titlePoint) && !c.text.empty()) {
            titleText = c.rect;
            titleColor = c.color;
        }
    }
    CHECK(capsule == 0); // 以前这里铺一枚比文字宽很多的胶囊，两侧留白怎么都对不齐
    CHECK(!titleText.isEmpty());
    if (!titleText.isEmpty()) CHECK(std::abs(titleText.x + titleText.w / 2 - cal.width() / 2) <= 1);
    // 悬停改为"文字变主题色"：不再是正文色
    titleInk = titleColor == cal.theme().textPrimary;
    CHECK(!titleInk);

    // ---- 4. 年视图：年份文字与高亮块同心、圆角同口径 ----
    auto click = [&](Point p) {
        MouseEvent press(MouseAction::MousePress, p, p, MouseButton::Left, LeftButton, 0, NoModifier);
        MouseEvent release(MouseAction::MouseRelease, p, p, MouseButton::Left, NoButton, 0, NoModifier);
        cal.mousePressEvent(press);
        cal.mouseReleaseEvent(release);
    };
    click(titlePoint); // 点年月标题切换到年视图
    settle();
    list = snapshot(cal);
    const std::string current = std::to_string(cal.cursorDate().year);
    Rect yearText;
    const DrawCmd* yearFill = nullptr;
    for (const auto& c : list.cmds) {
        if (c.type == CmdType::Text && c.text == current) yearText = c.rect;
        if (c.type == CmdType::FillRoundRect && c.color == cal.theme().accent) yearFill = &c;
    }
    CHECK(!yearText.isEmpty());
    if (yearFill) {
        CHECK(sameRect(yearText, yearFill->rect)); // 文字和高亮块同一个矩形 = 严格同心
        CHECK(static_cast<int>(std::lround(yearFill->radius)) == cal.dp(std::min(themeRadius, yearFill->rect.h / 2)));
    }
    // 年视图里悬停另一个年份：光晕同样与高亮块同矩形
    if (!yearText.isEmpty()) {
        const Point other(yearText.x - yearText.w / 2, yearText.y + yearText.h / 2);
        hoverAt(cal, other);
        list = snapshot(cal);
        int yearGlow = 0;
        for (const auto& c : list.cmds)
            if (c.type == CmdType::Shadow && !sameRect(c.rect, chip) && c.rect.w < cal.width() / 3) ++yearGlow;
        CHECK(yearGlow >= 1);
    }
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
    surface();
    editing(Window::PopupPanelMode::Overlay);
    editing(Window::PopupPanelMode::TopLevel);
    cellEditing();
    std::printf("calendar and time failures=%d\n", failures);
    return failures ? 1 : 0;
}

#include "nakedui/core/window.h"
#include "nakedui/data/json.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/model/filter_table_model.h"
#include "nakedui/model/vector_table_model.h"
#include "nakedui/widgets/menu.h"
#include "nakedui/widgets/tableview.h"
#include "raster/display_list_canvas.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

using namespace nui;
namespace {
int failures = 0;
int checks = 0;
#define CHECK(expr) do { ++checks; if (!(expr)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #expr); } } while (0)

struct Table final : TableView {
    using TableView::TableView;
    float scale = 1;
    float scaleFactor() const override { return scale; }
    void header(int x, MouseAction action = MousePress, MouseButton button = MouseButton::Left) {
        MouseEvent e(action, Point(x, headerHeight() / 2), Point(), action == MouseMove ? MouseButton::None : button,
                     action == MouseRelease ? 0 : button == MouseButton::Left ? LeftButton : RightButton, 0, NoModifier);
        sendEvent(e);
    }
    void key(int k) { KeyEvent e(k, NoModifier, ""); sendEvent(e); }
};

struct Rows final : VectorTableModel {
    std::vector<int> painted;
    Rows() {
        setHeaders({"A", "B", "C", "D"});
        setRowCount(40);
        setRow(0, {"abc", "only here", "abc", "end"});
    }
    void cellPaint(int row, int col, Canvas&, const Rect&, const CellState&) override {
        if (row == 0) painted.push_back(col);
    }
};

void testColumns() {
    Rows m;
    Window host("Header menu");
    host.resize(600, 450);
    host.setPopupPanelMode(Window::PopupPanelMode::Overlay);
    auto& t = *new Table(&host);
    t.setGeometry(Rect(0, 0, 480, 260));
    t.setModel(&m);
    t.setColumnWidths({100, 120, 90, 80});
    t.setSelectionMode(TableView::SelectionMode::Range);
    CHECK(!t.headerMenuEnabled() && !t.columnsMovable());
    t.header(40, MousePress, MouseButton::Right);
    CHECK(!host.topOverlay() && t.sortColumn() == -1);
    t.setHeaderMenuEnabled(true);
    CHECK(t.moveColumn(3, 0));
    t.header(40, MousePress, MouseButton::Right);
    auto* menu = dynamic_cast<Menu*>(host.topOverlay());
    CHECK(menu && t.sortColumn() == -1);
    if (menu) {
        CHECK(menu->items().size() == 7 && menu->items()[0].id == 4);
        menu->triggered.emit(2);
        host.dismissAllOverlays();
    }
    CHECK(t.visibleColumnCount() == 3 && t.visualColumnIndex(1) == -1);
    CHECK(t.columnCount() == 4 && t.cellRect(0, 1).isEmpty());
    CHECK(t.columnIndexAt(180) == 2 && t.columnIndexAt(179) == 0 && t.columnIndexAt(270) == -1);
    for (int i = 0; i < t.visibleColumnCount(); ++i) CHECK(t.visualColumnIndex(t.logicalColumnIndex(i)) == i);
    t.selectRange({0, 1, 0, 1});
    t.key(Key_Right);
    CHECK(t.isCellSelected(0, 2) && t.selection().left == 2);
    t.key(Key_Left);
    CHECK(t.isCellSelected(0, 0));
    CHECK(t.findNext({"only here"}, 0) == -1);
    CHECK(t.replaceAll("only", "bad", true) == 0 && m.cellText(0, 1) == "only here");
    CHECK(t.findNext({"abc", -1, false, false, true}, 0) == 0 && t.isCellSelected(0, 2));
    t.header(188);
    CHECK(t.sortColumn() == 2);
    t.setFilterEnabled(true);
    int filter = -1;
    t.filterClicked.connect([&](int col) { filter = col; });
    t.header(t.cellRect(0, 2).right() - 5 - 16 - 3 - 9);
    CHECK(filter == 2);
    t.header(180);
    t.header(195, MouseMove);
    t.header(195, MouseRelease);
    CHECK(t.columnWidth(0) == 115);
    t.setColumnHidden(1, false);
    CHECK(t.columnWidth(1) == 120 && t.visualColumnIndex(1) == 2);
    for (int c = 0; c < 4; ++c) t.setColumnHidden(c, true);
    CHECK(t.visibleColumnCount() == 1 && t.logicalColumnIndex(0) == 3);
    t.header(45, MousePress, MouseButton::Right);
    menu = dynamic_cast<Menu*>(host.topOverlay());
    CHECK(menu && !menu->items()[0].enabled && menu->items()[1].enabled);
    if (menu) menu->triggered.emit(-1);
    CHECK(t.visibleColumnCount() == 4 && t.visualColumnIndex(3) == 0);
    host.dismissAllOverlays();
    t.resetColumnLayout();
    CHECK(t.columnWidth(0) == 120 && t.visualColumnIndex(0) == 0);
    CHECK(!t.moveColumn(-1, 0) && !t.moveColumn(4, 1));
}

void testState() {
    Rows m;
    CHECK(m.setColumnIds({"a", "b", "c", "d"}));
    m.setHeaders({"重复", "重复", "C", "D"});
    Table t;
    t.setGeometry(Rect(0, 0, 470, 200));
    t.setModel(&m);
    t.setColumnWidths({87, 123, 99, 144});
    t.setColumnResizeMode(0, TableView::ResizeMode::Fixed);
    t.moveColumn(3, 0);
    t.setColumnHidden(1, true);
    t.setFrozenColumnCount(1);
    const auto state = t.saveState();
    CHECK(!state.empty());
    for (float scale : {1.f, 1.25f, 1.5f, 2.f}) {
        Table other;
        other.scale = scale;
        other.setGeometry(Rect(0, 0, 500, 200));
        other.setModel(&m);
        CHECK(other.restoreState(state));
        CHECK(other.frozenColumnCount() == 1 && other.columnResizeMode(0) == TableView::ResizeMode::Fixed);
        CHECK(other.columnWidth(3) == std::lround(scale * 144) && other.isColumnHidden(1));
        CHECK(other.saveState() == state && other.restoreState(state) && other.saveState() == state);
        other.setColumnHidden(1, false);
        CHECK(other.columnWidth(1) == std::lround(scale * 123) && other.visualColumnIndex(1) == 2);
    }
    auto bad = [&](std::string invalid) {
        CHECK(!t.restoreState(invalid));
        CHECK(t.saveState() == state);
    };
    bad(state.substr(0, state.size() / 2));
    for (auto [from, to] : std::vector<std::pair<std::string, std::string>>{
        {"\"version\":1", "\"version\":2"}, {"\"id\":\"a\"", "\"id\":\"d\""},
        {"\"width\":123", "\"width\":-2"}, {"\"mode\":1", "\"mode\":100"},
        {"\"frozen\":1", "\"frozen\":4"}, {"\"index\":1", "\"index\":0"}}) {
        std::string invalid = state;
        const auto pos = invalid.find(from);
        CHECK(pos != std::string::npos);
        if (pos != std::string::npos) bad(invalid.replace(pos, from.size(), to));
    }
    VectorTableModel changed;
    changed.setHeaders({"改名", "重复", "新增"});
    changed.setColumnIds({"b", "d", "e"});
    Table copy;
    copy.setModel(&changed);
    CHECK(copy.restoreState(state));
    CHECK(copy.isColumnHidden(0) && copy.logicalColumnIndex(0) == 1 && copy.columnWidth(2) == 120);
    CHECK(copy.columnWidth(1) == 144 && copy.logicalColumnIndex(1) == 2);
    changed.setColumnIds({"d", "d", "e"});
    CHECK(!copy.restoreState(state) && copy.saveState().empty() && copy.columnWidth(1) == 144);
    changed.setColumnIds({});
    const auto plain = copy.saveState();
    CHECK(copy.restoreState(plain));
    changed.setHeaders({"改名", "结构已变", "新增"});
    CHECK(!copy.restoreState(plain));
    changed.setColumnCount(4);
    CHECK(!copy.restoreState(plain));
}

void testSort() {
    VectorTableModel rows;
    rows.setHeaders({"分组", "数量", "备注", "序号"});
    rows.setRowCount(120);
    const char* nums[] = {"2", "10", "", "3"};
    for (int i = 0; i < 120; ++i)
        rows.setRow(i, {i % 2 ? "B" : "A", nums[(i / 2) % 4], i % 3 == 0 ? "Y" : "X", std::to_string(i)});
    FilterTableModel filtered;
    filtered.setSource(&rows);
    filtered.setColumnFilter(0, {"A"});
    Table t;
    t.setGeometry(Rect(0, 0, 600, 180));
    t.setModel(&filtered);
    t.setColumnsMovable(true);
    t.setMultiSortEnabled(true);
    auto click = [&](int col, bool shift) {
        for (MouseAction action : {MousePress, MouseRelease}) {
            MouseEvent e(action, Point(t.cellRect(0, col).x + 10, 15), Point(), MouseButton::Left,
                         action == MousePress ? LeftButton : 0, 0, shift ? ShiftModifier : NoModifier);
            t.sendEvent(e);
        }
    };
    std::vector<int> reference;
    for (int i = 0; i < rows.rowCount(); ++i) reference.push_back(i);
    NumberComparator number;
    TextComparator text;
    std::stable_sort(reference.begin(), reference.end(), [&](int a, int b) {
        for (int c = 0; c < 3; ++c) {
            const CellComparator& cmp = c == 1 ? static_cast<const CellComparator&>(number)
                                                : static_cast<const CellComparator&>(text);
            int order = cmp.compare(rows.cellText(a, c), rows.cellText(b, c));
            if (order) return c == 1 ? order > 0 : order < 0;
        }
        return false;
    });
    click(0, false);
    click(1, true);
    click(1, true);
    click(2, true);
    const std::vector<TableSortKey> keys{{0, SortOrder::Ascending}, {1, SortOrder::Descending}, {2, SortOrder::Ascending}};
    CHECK(t.sortKeys() == keys);
    CHECK(filtered.rowCount() == 60);
    for (int i = 0; i < rows.rowCount(); ++i) {
        CHECK(rows.cellText(i, 3) == std::to_string(reference[i]));
        CHECK(rows.rowForRecord(rows.recordId(i)) == i);
        if (i < 60) CHECK(filtered.cellText(i, 3) == std::to_string(reference[i]));
    }
    CHECK(!t.sortByColumns({{0}, {0}}) && t.sortKeys() == keys);
    CHECK(!t.sortByColumns({{0}, {400}}) && t.sortKeys() == keys);
    click(2, false);
    CHECK(t.sortKeys().size() == 1 && t.sortColumn() == 2 && t.sortAscending());
    click(2, false);
    click(2, false);
    CHECK(t.sortKeys().empty() && t.sortColumn() == -1 && rows.cellText(0, 3) == "0");

    struct SingleOnly final : TableModel, SortableTableModel {
        int rowCount() const override { return 2; }
        int columnCount() const override { return 2; }
        std::string_view headerText(int) const override { return "旧"; }
        bool sortByColumn(int c, SortOrder, const CellComparator*) override { return c == 0; }
    } single;
    t.setModel(&single);
    click(0, false);
    CHECK(t.sortColumn() == 0);
    click(1, true);
    CHECK(t.sortColumn() == 0 && t.sortKeys().size() == 1);
    click(1, false);
    CHECK(t.sortColumn() == 0 && t.sortAscending());
    t.setModel(nullptr);
}

void testFrozen(float scale) {
    Rows m;
    Table t;
    t.scale = scale;
    t.setGeometry(Rect(0, 0, int(270 * scale), int(170 * scale)));
    t.setModel(&m);
    t.setColumnWidths({90, 90, 90, 90});
    t.setEditable(true);
    t.setColumnsMovable(true);
    const int width = t.columnWidth(0);
    CHECK(t.frozenColumnCount() == 0);
    for (int n : {0, 1, 2, 4, 8, -1}) {
        t.setFrozenColumnCount(n);
        CHECK(t.frozenColumnCount() == std::clamp(n, 0, 4));
        CHECK(t.frozenWidth() == t.frozenColumnCount() * width);
        for (int off : {0, 20, 100000}) {
            t.setScrollOffset(off, off);
            const int sx = t.scrollX();
            const int split = t.frozenWidth();
            std::set<int> hits;
            for (int x = 0; x < t.viewport().w; ++x) {
                const int col = t.columnIndexAt(sx + x);
                const int want = (x < split ? x : x + sx) / width;
                CHECK(col == want);
                if (col < 0) continue;
                const Rect cell = t.cellRect(0, col);
                CHECK(cell.x <= sx + x && cell.right() > sx + x);
                hits.insert(col);
            }
            CHECK(!hits.empty() && t.firstVisibleColumn() == *hits.begin() && t.lastVisibleColumn() == *hits.rbegin());
            t.setScrollOffset(sx, 0);
            m.painted.clear();
            DisplayList list;
            DisplayListCanvas canvas(list, t.rect(), scale);
            t.paintTree(canvas);
            CHECK(m.painted == std::vector<int>(hits.begin(), hits.end()));
        }
    }
    t.setFrozenColumnCount(1);
    CHECK(t.beginEdit(0, 0));
    t.setScrollOffset(100000, 0);
    CHECK(t.liveChildren() == 1 && t.children().front()->geometry().x == t.scrollX());
    t.cancelEdit();
    CHECK(t.beginEdit(0, 1));
    CHECK(t.cellRect(0, 1).x - t.scrollX() >= width);
    t.setColumnHidden(1, true);
    CHECK(!t.isEditing() && t.liveChildren() == 0);
    t.setColumnHidden(1, false);
    t.setScrollOffset(100000, 0);
    int moved = 0;
    t.columnMoved.connect([&](int, int, int) { ++moved; });
    t.header(width / 2);
    t.header(t.viewport().w - 10, MouseMove);
    t.header(t.viewport().w - 10, MouseRelease);
    CHECK(moved == 1 && t.logicalColumnIndex(0) == 1 && t.sortColumn() == -1);
    t.header(width);
    t.header(width + 7, MouseMove);
    t.header(width + 7, MouseRelease);
    CHECK(t.columnWidth(1) == width + 7 && moved == 1);
    t.setGeometry(Rect(0, 0, width / 2, width));
    CHECK(t.firstVisibleColumn() == 1 && t.lastVisibleColumn() == 1);
    t.setColumnHidden(1, true);
    CHECK(t.logicalColumnIndex(0) == 2 && t.frozenColumnCount() == 1);
}
}

int main() {
    testColumns();
    testState();
    testSort();
    for (float scale : {1.f, 1.25f, 1.5f, 2.f}) testFrozen(scale);
    std::printf("table columns: checks=%d fails=%d\n", checks, failures);
    return failures ? 1 : 0;
}

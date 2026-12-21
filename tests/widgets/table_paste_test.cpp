#include "nakedui/core/window.h"
#include "nakedui/model/filter_table_model.h"
#include "nakedui/model/vector_table_model.h"
#include "nakedui/widgets/tableview.h"

#include <cstdio>
#include <string>

using namespace nui;
namespace {
int failures = 0;
#define CHECK(expr) do { if (!(expr)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #expr); } } while (0)

void configure(TableView& t, TableModel& model) {
    t.setGeometry(Rect(0, 0, 260, 200));
    t.setModel(&model);
    t.setSelectionMode(TableView::SelectionMode::Range);
    t.setColumnsMovable(true);
    t.setFilterEnabled(true);
    t.setClipboardEnabled(true);
    t.setEditable(true);
}

void pipes() {
    VectorTableModel m;
    m.setHeaders({"ID", "规格", "状态", "备注"});
    m.setColumnIds({"id", "size", "state", "notes"});
    m.setRowCount(3);
    m.setRow(0, {"1", "DN50", "在用", "甲"});
    m.setRow(1, {"2", "DN80", "停用", "乙"});
    m.setRow(2, {"3", "DN100", "在用", "丙"});
    m.setColumnReadOnly(0, true);
    FilterTableModel a, b;
    a.setSource(&m);
    b.setSource(&m);
    Window first("A"), second("B");
    auto& t = *new TableView(&first);
    auto& u = *new TableView(&second);
    configure(t, a);
    configure(u, b);
    CHECK(!u.undoEnabled());
    t.setUndoEnabled(true);
    u.setUndoEnabled(true);
    CHECK(t.moveColumn(3, 1));
    t.setColumnHidden(1, true);
    t.setFrozenColumnCount(1);
    a.setColumnFilter(2, {"在用"});
    CHECK(u.restoreState(t.saveState()));
    b.setColumnFilter(2, {"在用"});
    for (auto* view : {&t, &u}) {
        view->setScrollOffset(5000, 0);
        CHECK(view->cellRect(0, 0).x == view->scrollX());
        CHECK(view->model()->rowCount() == 2 && view->model()->cellText(0, 0) == "1" &&
              view->model()->cellText(1, 0) == "3");
        CHECK(view->isColumnHidden(1) && view->logicalColumnIndex(1) == 3);
        CHECK(!view->beginEdit(0, 0));
    }
    int ranges = 0, singles = 0, rescans = 0;
    m.dataChanged.connect([&](int top, int bottom, int left, int right) {
        ++ranges;
        CHECK(top == 0 && bottom == 2 && left == 2 && right == 3);
    });
    m.cellChanged.connect([&](int, int) { ++singles; });
    b.changed.connect([&] { ++rescans; });
    u.selectRange({0, 1, 0, 1});
    const auto result = u.pasteText("甲改\t停用\r\n丙改\t在用");
    CHECK(result.ok() && result.written == 3 && result.skipped == 1);
    CHECK(ranges == 1 && singles == 0 && rescans == 1);
    CHECK(b.rowCount() == 1 && b.cellText(0, 0) == "3" && a.rowCount() == 1 && a.cellText(0, 3) == "丙改");
    CHECK(m.cellText(0, 3) == "甲改" && m.cellText(0, 2) == "停用" && m.cellText(2, 3) == "丙改");
    CHECK(u.undoStack().count() == 1 && t.undoStack().count() == 0);
    second.Widget::setVisible(true);
    u.setFocus();
    second.frameKeyPress('Z', ControlModifier);
    CHECK(m.cellText(0, 3) == "甲" && m.cellText(0, 2) == "在用" && m.cellText(2, 3) == "丙");
    CHECK(a.rowCount() == 2 && b.rowCount() == 2 && b.cellText(0, 0) == "1" && b.cellText(1, 0) == "3");
    CHECK(ranges == 2 && singles == 0 && rescans == 2 && u.undoStack().canRedo());
    second.frameKeyPress('Y', ControlModifier);
    CHECK(a.rowCount() == 1 && b.rowCount() == 1 && b.cellText(0, 0) == "3");
    CHECK(ranges == 3 && singles == 0 && rescans == 3 && u.undoStack().canUndo());
    CHECK(m.cellText(0, 3) == "甲改" && m.cellText(0, 2) == "停用" && m.cellText(2, 3) == "丙改");
    CHECK(m.cellText(1, 0) == "2" && m.cellText(1, 1) == "DN80" && m.cellText(1, 2) == "停用" &&
          m.cellText(1, 3) == "乙" && m.cellText(0, 1) == "DN50" && m.cellText(2, 1) == "DN100");
}

void textFormat() {
    VectorTableModel m;
    m.setColumnCount(5);
    m.setRowCount(5);
    m.setRow(0, {" 中文 ", "hidden", "a\tb", "a\"b", ""});
    m.setRow(1, {"", "unchanged", "\n", "\r", "x\r\ny"});
    TableView t;
    CHECK(!t.clipboardEnabled());
    configure(t, m);
    t.setColumnHidden(1, true);
    t.selectRange({0, 0, 1, 3});
    const auto text = t.selectionText();
    CHECK(text == " 中文 \t\"a\tb\"\t\"a\"\"b\"\t\r\n\t\"\n\"\t\"\r\"\t\"x\r\ny\"");
    t.selectRange({2, 0, 2, 0});
    m.setCell(2, 4, "must clear");
    m.setCell(2, 1, "protected");
    int results = 0;
    auto conn = t.pasteFinished.connect([&](TableView::PasteResult) { ++results; });
    auto r = t.pasteText(text + "\r\n");
    CHECK(results == 1 && r.ok() && r.written == 7 && r.skipped == 1);
    CHECK(m.cellText(2, 1) == "protected");
    for (int row = 0; row < 2; ++row)
        for (int col : {0, 2, 3, 4}) CHECK(m.cellText(row, col) == m.cellText(row + 2, col));
    for (const std::string& bad : {std::string("new\t\"unfinished"), std::string("x\n\"a\"trailing"),
                                   std::string("abc\"x"), std::string("abc\0z", 5)}) {
        r = t.pasteText(bad);
        CHECK(!r.ok() && r.error == TableView::PasteError::InvalidText && r.written == 0);
        CHECK(m.cellText(2, 0) == " 中文 ");
    }
    t.selectRange({4, 2, 4, 3});
    r = t.pasteText("new\tlast\toverflow\r\n1\t2");
    CHECK(r.ok() && r.written == 2 && r.skipped == 3 && m.cellText(4, 4) == "last");
    t.selectRange({2, 0, 2, 1});
    r = t.pasteText("x\ty\tz\nother");
    CHECK(r.ok() && r.written == 2 && r.skipped == 2 && m.cellText(2, 3) == "a\"b" && m.cellText(3, 0).empty());
    t.selectRange({2, 0, 2, 0});
    r = t.pasteText("");
    CHECK(r.ok() && r.written == 1 && m.cellText(2, 0).empty());
    t.selectRange({1, 0, 2, 0});
    const auto emptyRows = t.selectionText();
    t.selectRange({0, 0, 0, 0});
    m.setCell(1, 0, "clear");
    CHECK(t.pasteText(emptyRows).written == 2 && m.cellText(1, 0).empty());
    t.setClipboardEnabled(false);
    CHECK(t.pasteText("forbidden").error == TableView::PasteError::Disabled && m.cellText(0, 0).empty());
    t.pasteFinished.disconnect(conn);
}

void rejected() {
    struct Reject : VectorTableModel {
        bool setCellText(int row, int col, std::string text) override {
            if (col == 2) return false;
            return VectorTableModel::setCellText(row, col, std::move(text));
        }
    } m;
    m.setColumnCount(3);
    m.setRowCount(2);
    m.setColumnReadOnly(0, true);
    TableView t;
    configure(t, m);
    t.selectRange({0, 0, 0, 0});
    auto r = t.pasteText("A\tB\tC\r\nD\tE\tF");
    CHECK(r.written == 2 && r.skipped == 2 && r.failed == 2 && !r.ok());
    CHECK(m.cellText(0, 0).empty() && m.cellText(1, 2).empty() && m.cellText(0, 1) == "B");
    const auto id = m.recordId(0);
    CHECK(m.sortByColumn(1, SortOrder::Descending) && m.rowForRecord(id) == 1 && m.recordId(1) == id);
    m.setRowCount(0);
    m.setRowCount(2);
    CHECK(m.rowForRecord(id) == -1);
    struct Switching : VectorTableModel {
        TableView* view = nullptr;
        bool setCellText(int row, int col, std::string text) override {
            const bool written = VectorTableModel::setCellText(row, col, std::move(text));
            view->setModel(nullptr);
            return written;
        }
    } changed;
    changed.setColumnCount(2);
    changed.setRowCount(1);
    changed.view = &t;
    configure(t, changed);
    t.selectRange({0, 0, 0, 0});
    r = t.pasteText("one\ttwo");
    CHECK(r.error == TableView::PasteError::SourceChanged && r.written == 1 && r.failed == 1);
    CHECK(changed.cellText(0, 0) == "one" && changed.cellText(0, 1).empty());
}
} // namespace

int main() {
    pipes();
    textFormat();
    rejected();
    std::printf("table paste: fails=%d\n", failures);
    return failures ? 1 : 0;
}

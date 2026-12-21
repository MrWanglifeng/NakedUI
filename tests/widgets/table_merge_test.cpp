#include "nakedui/core/application.h"
#include "nakedui/core/dispatch.h"
#include "nakedui/core/window.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/model/filter_table_model.h"
#include "nakedui/model/vector_table_model.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/tableview.h"
#include "raster/display_list_canvas.h"

#include <chrono>
#include <cstdio>
#include <memory>
#include <set>
#include <thread>

using namespace nui;
namespace {
int failures = 0, checks = 0;
#define CHECK(...) do { ++checks; if (!(__VA_ARGS__)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #__VA_ARGS__); } } while (0)
using Error = TableView::MergeError;
using Position = TableView::CellPosition;

void populate(VectorTableModel& m) {
    m.setHeaders({"ID", "名称", "型号", "状态", "说明"});
    m.setColumnIds({"id", "name", "type", "state", "memo"});
    m.setRowCount(6);
    m.setRow(0, {"10", "一", "DN100", "B", "z"});
    m.setRow(1, {"20", "主格", "遮住甲", "A", "c"});
    m.setRow(2, {"30", "遮住乙", "遮住丙", "A", "a"});
    m.setRow(3, {"40", "四", "DN50", "B", "b"});
    m.setRow(4, {"50", "五", "DN80", "C", "e"});
    m.setRow(5, {"60", "六", "DN80", "D", "d"});
}

void prepare(TableView& t, TableModel& m) {
    t.setGeometry({0, 0, 520, 280});
    t.setModel(&m);
    t.setColumnWidths({60, 100, 90, 80, 100});
    t.setRowHeight(32);
    t.setColumnsMovable(true);
    t.setSelectionMode(TableView::SelectionMode::Range);
    t.setClipboardEnabled(true);
    t.setUndoEnabled(true);
    t.setEditable(true);
    t.setFrozenColumnCount(1);
}

std::string snapshot(TableView& t, TableModel& model) {
    std::string out = t.saveState() + "/" + std::to_string(t.mergeCount());
    for (int i = 0; i < model.rowCount(); ++i) {
        out += "/" + std::to_string(model.recordId(i));
        for (int j = 0; j < model.columnCount(); ++j) {
            const auto p = t.masterCell(i, j);
            out += "[" + std::to_string(p.row) + "," + std::to_string(p.column) + "]";
            out += model.cellText(i, j);
        }
    }
    return out;
}

void layout() {
    VectorTableModel m;
    populate(m);
    TableView t, other;
    prepare(t, m);
    prepare(other, m);
    int rejected = 0;
    t.mergeRejected.connect([&](Error e) { CHECK(e != Error::None); ++rejected; });
    const auto initial = snapshot(t, m);
    CHECK(!t.mergeCells({-1, 1, 2, 2}) && t.lastMergeError() == Error::InvalidRange);
    CHECK(!t.mergeCells({0, 0, 0, 0}));
    CHECK(!t.mergeCells({0, 1, 6, 2}));
    CHECK(!t.mergeCells({0, 0, 1, 1}) && t.lastMergeError() == Error::FrozenBoundary);
    CHECK(initial == snapshot(t, m) && rejected == 4);
    CHECK(t.mergeCells({1, 1, 2, 2}));
    const auto before = snapshot(t, m);
    CHECK(!t.mergeCells({2, 2, 3, 3}) && t.lastMergeError() == Error::Overlap);
    CHECK(!t.moveColumn(2, 1) && t.lastMergeError() == Error::SplitColumns);
    CHECK(!t.moveColumn(4, 2));
    t.setColumnHidden(2, true);
    CHECK(!t.isColumnHidden(2) && t.lastMergeError() == Error::SplitColumns);
    t.setFrozenColumnCount(2);
    CHECK(t.frozenColumnCount() == 1 && t.lastMergeError() == Error::FrozenBoundary);
    other.setColumnHidden(1, true);
    CHECK(!t.restoreState(other.saveState()));
    CHECK(before == snapshot(t, m) && rejected == 10);
    CHECK(t.moveColumn(4, 1));
    CHECK(t.mergedRange(2, 2).left == 2 && t.masterCell(2, 2) == Position{1, 1});
    t.setColumnHidden(4, true);
    CHECK(t.mergedRange(2, 2).left == 1);
    t.setFrozenColumnCount(3);
    CHECK(t.frozenColumnCount() == 3);
    t.showAllColumns();
    CHECK(t.isColumnHidden(4) && t.lastMergeError() == Error::FrozenBoundary);
    t.setFrozenColumnCount(0);
    t.resetColumnLayout();
    CHECK(!t.isColumnHidden(4) && t.masterCell(2, 2) == Position{1, 1});
    CHECK(t.mergeCells({3, 0, 4, 1}));
    t.selectRange({2, 2, 3, 2});
    const auto r = t.selection();
    CHECK(r.top == 1 && r.left == 0 && r.bottom == 4 && r.right == 2);
    t.clearMerges();
    CHECK(!t.mergeCount() && t.cellText(2, 2) == "遮住丙");
    CHECK(t.moveColumn(2, 1) && t.mergeCells({1, 1, 2, 2}));
    CHECK(t.cellText(2, 1) == "遮住甲" && t.masterCell(2, 1) == Position{1, 2});
    const auto reordered = snapshot(t, m);
    t.resetColumnLayout();
    CHECK(reordered == snapshot(t, m) && t.lastMergeError() == Error::SplitColumns);
    CHECK(t.unmergeCell(2, 1) && t.cellText(2, 1) == "遮住乙");
}

void editing() {
    VectorTableModel m;
    populate(m);
    Window host("merge");
    host.resize(550, 300);
    auto& t = *new TableView(&host);
    prepare(t, m);
    const auto a = t.cellRect(1, 1), b = t.cellRect(2, 2);
    CHECK(t.mergeCells({1, 1, 2, 2}));
    const auto span = a.united(b);
    CHECK(t.cellRect(1, 1) == span && t.cellRect(2, 2) == span);
    const Point point(b.x + 8, b.y + 8);
    CHECK(t.cellAt(point) == Position{1, 1} && !t.cellAt({2, 0}).valid());
    CHECK(t.cellText(2, 2) == "主格" && m.cellText(2, 2) == "遮住丙");
    for (auto action : {MousePress, MouseRelease}) {
        MouseEvent e(action, point, {}, MouseButton::Left, action == MousePress ? LeftButton : 0, 0, NoModifier);
        t.sendEvent(e);
    }
    CHECK(t.selectedRow() == 1 && t.selection().right == 2 && t.selection().bottom == 2);
    CHECK(t.selectionText() == "主格\t主格\r\n主格\t主格");
    KeyEvent right(Key_Right, NoModifier, "");
    t.sendEvent(right);
    CHECK(t.selection().left == 3 && t.selection().top == 1);
    t.selectRange({2, 2, 2, 2});
    KeyEvent down(Key_Down, NoModifier, "");
    t.sendEvent(down);
    CHECK(t.selection().top == 3 && t.selection().left == 1);
    int writes = 0;
    m.cellChanged.connect([&](int row, int col) { ++writes; CHECK(row == 1 && col == 1); });
    m.dataChanged.connect([&](int r0, int r1, int c0, int c1) {
        ++writes;
        CHECK(r0 == 1 && r1 == 1 && c0 == 1 && c1 == 1);
    });
    CHECK(t.beginEdit(2, 2) && t.editRow() == 1 && t.editColumn() == 1);
    CHECK(!t.unmergeCell(2, 2) && t.lastMergeError() == Error::ActiveEditor);
    auto* edit = dynamic_cast<LineEdit*>(t.activeEditor());
    CHECK(edit && edit->geometry() == span);
    if (edit) edit->setText("改");
    CHECK(t.tryCommitEdit() && writes == 1 && t.cellText(2, 2) == "改");
    CHECK(t.undo() && t.cellText(2, 2) == "主格");
    CHECK(t.redo() && t.cellText(2, 2) == "改");
    t.selectRange({1, 0, 2, 2});
    const auto before = snapshot(t, m);
    const auto bad = t.pasteText("先写\t改\t冲突\r\n也不写\t改\t改");
    CHECK(bad.error == TableView::PasteError::MergeConflict && bad.written == 0 && bad.failed == 1);
    CHECK(before == snapshot(t, m) && t.undoStack().count() == 1 && writes == 3);
    t.selectRange({2, 2, 2, 2});
    auto ok = t.pasteText("一致\t一致\r\n一致\t一致");
    CHECK(ok.ok() && ok.written == 1 && ok.skipped == 3 && writes == 4);
    CHECK(m.cellText(2, 2) == "遮住丙" && t.cellText(2, 2) == "一致");
    CHECK(t.undo() && t.cellText(2, 1) == "改");
    CHECK(t.redo() && t.cellText(1, 2) == "一致");
    CHECK(t.findNext({"遮住"}, 0) == -1 && t.replaceAll("遮住", "错误", true) == 0);
    CHECK(t.replaceAt(2, 2, "一致", "成功", true) && m.cellText(1, 1) == "成功");
    CHECK(t.replaceAll("成功", "完成", true) == 1 && writes == 8);
    CHECK(t.unmergeCell(1, 2) && t.cellText(2, 2) == "遮住丙" && m.cellText(1, 1) == "完成");
    CHECK(t.findNext({"遮住"}, 0) == 1);
}

void filtering() {
    VectorTableModel m, replacement;
    populate(m);
    populate(replacement);
    FilterTableModel f;
    f.setSource(&m);
    TableView t;
    prepare(t, f);
    CHECK(t.mergeCells({1, 1, 2, 2}));
    auto before = snapshot(t, m);
    const auto version = f.readSnapshot();
    TableFilter partial;
    partial.setColumn(0, {"20", "50"});
    CHECK(!f.trySetFilter(partial) && t.lastMergeError() == Error::SplitRows);
    CHECK(f.filter().empty() && version->current() && before == snapshot(t, m));
    CHECK(!t.sortByColumns({{4}}) && t.sortKeys().empty());
    CHECK(!m.sortByColumn(0, SortOrder::Descending));
    CHECK(version->current() && before == snapshot(t, m));
    TableQueryResult result;
    int completed = 0;
    t.queryFinished.connect([&](const auto& r) { result = r; ++completed; });
    const auto await = [&](TableQuery ticket) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while ((t.queryPending() || !ticket.workerDone()) && std::chrono::steady_clock::now() < end) {
            processEvents();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        CHECK(ticket && !ticket.cancelled() && ticket.workerDone() && ticket.request() == result.request);
    };
    await(t.applyFilterAsync(partial));
    CHECK(!result.error.empty() && f.filter().empty() && !t.columnFiltered(0));
    CHECK(version->current() && before == snapshot(t, m));
    await(t.findNextAsync({"遮住"}, 0));
    CHECK(result.error.empty() && result.row < 0);
    await(t.findNextAsync({"主格"}, 0));
    CHECK(result.row == 1 && result.column == 1 && completed == 3);
    TableFilter group;
    group.setColumn(3, {"A"});
    await(t.applyFilterAsync(group));
    CHECK(result.error.empty() && f.rowCount() == 2 && t.columnFiltered(3));
    CHECK(t.masterCell(1, 2) == Position{0, 1} && t.cellText(1, 2) == "主格");
    CHECK(!m.setCell(1, 3, "B") && m.cellText(1, 3) == "A");
    CHECK(t.lastMergeError() == Error::SplitRows && f.rowCount() == 2);
    t.selectRange({0, 0, 0, 3});
    const auto filtered = snapshot(t, m);
    const auto fail = t.pasteText("999\t新\t新\tC");
    CHECK(fail.error == TableView::PasteError::MergeConflict && fail.written == 0);
    CHECK(filtered == snapshot(t, m));
    f.setColumnFilter(3, {"B"});
    CHECK(t.mergeCount() == 1 && f.rowCount() == 2 && !t.mergedRange(0, 1).valid());
    f.clearFilters();
    CHECK(t.masterCell(2, 2) == Position{1, 1});
    CHECK(t.sortByColumns({{3}}) && t.masterCell(1, 2) == Position{0, 1});
    CHECK(t.sortByColumns({{3, SortOrder::None}}) && t.masterCell(2, 2) == Position{1, 1});
    f.setSource(&replacement);
    CHECK(!t.mergeCount() && t.lastMergeError() == Error::SourceChanged);
    CHECK(m.sortByColumn(0, SortOrder::Descending));
    CHECK(t.mergeCells({1, 1, 2, 2}));
    t.setModel(nullptr);
    CHECK(!t.mergeCount() && f.trySetFilter(partial));
}

void sharedSource() {
    VectorTableModel source;
    populate(source);
    FilterTableModel filtered;
    filtered.setSource(&source);
    filtered.setColumnFilter(3, {"A"});
    TableView reader, writer;
    prepare(reader, filtered);
    prepare(writer, source);
    CHECK(reader.mergeCells({0, 1, 1, 2}));
    writer.selectRange({1, 0, 1, 3});
    int writes = 0;
    source.dataChanged.connect([&](int, int, int, int) { ++writes; });
    source.cellChanged.connect([&](int, int) { ++writes; });
    const auto original = snapshot(reader, source);
    const auto paste = writer.pasteText("999\t新名\t新规格\tB");
    CHECK(paste.error == TableView::PasteError::MergeConflict && paste.written == 0);
    CHECK(original == snapshot(reader, source) && writes == 0 && writer.undoStack().count() == 0);
    CHECK(reader.lastMergeError() == Error::SplitRows);
    reader.clearMerges();
    CHECK(writer.pasteText("999\t新名\t新规格\tB").written == 4 && filtered.rowCount() == 1);
    CHECK(writer.undo() && filtered.rowCount() == 2 && source.cellText(1, 1) == "主格");
}

void columnIdentity() {
    VectorTableModel source;
    populate(source);
    TableView view;
    prepare(view, source);
    CHECK(view.mergeCells({1, 1, 2, 2}) && view.mergeCells({3, 3, 4, 4}));
    CHECK(source.setColumnIds({"id", "new-name", "type", "state", "memo"}));
    CHECK(view.mergeCount() == 1 && view.lastMergeError() == Error::SourceChanged);
    CHECK(view.masterCell(2, 2) == Position{2, 2} && view.cellText(2, 2) == "遮住丙");
    CHECK(view.masterCell(4, 4) == Position{3, 3});
    source.setColumnCount(3);
    CHECK(!view.mergeCount());
    auto temporary = std::make_unique<TableView>();
    prepare(*temporary, source);
    CHECK(temporary->mergeCells({1, 1, 2, 2}));
    temporary->mergeRejected.connect([&](Error error) {
        CHECK(error == Error::SourceChanged);
        temporary.reset();
    });
    source.setColumnCount(2);
    CHECK(!temporary);
}

void painting() {
    VectorTableModel m;
    populate(m);
    m.setRowCount(100000);
    TableView t;
    prepare(t, m);
    t.setGeometry({0, 0, 245, 150});
    CHECK(t.mergeCells({1, 1, 2, 2}));
    const Color bg = Color::fromHex(0xFCCA27), fg = Color::fromHex(0x173D63);
    std::set<std::pair<int, int>> calls;
    t.setConditionalFormat([&](int row, int col, std::string_view text) {
        CHECK(calls.emplace(row, col).second);
        CHECK(t.masterCell(row, col) == Position{row, col});
        return text == "主格" ? TableView::CellFormat{bg, fg} : TableView::CellFormat{};
    });
    const auto render = [&](int expected) {
        calls.clear();
        DisplayList list;
        DisplayListCanvas canvas(list, t.rect(), 1);
        t.paintTree(canvas);
        CHECK(!calls.empty() && calls.size() < 40 && static_cast<int>(calls.size()) == t.paintedCells());
        int backgrounds = 0, foregrounds = 0;
        for (auto& cmd : list.cmds) {
            if (cmd.type == CmdType::FillRect && cmd.color == bg) ++backgrounds;
            if (cmd.type == CmdType::Text && cmd.color == fg) {
                ++foregrounds;
                CHECK(cmd.text == "主格");
            }
            CHECK(cmd.text.find("遮住") == std::string::npos);
        }
        CHECK(backgrounds == expected && foregrounds == expected);
    };
    render(1);
    t.setScrollOffset(t.columnWidth(1) + 10, t.rowHeightAt(0) + t.rowHeightAt(1) + 2);
    CHECK(t.firstVisibleRow() == 2);
    render(1);
    const auto hit = t.cellAt({t.frozenWidth() + 8, t.headerHeight() + 3});
    std::printf("partial merged cell: scroll=%d,%d frozen=%d header=%d hit=%d,%d\n",
                t.scrollX(), t.scrollY(), t.frozenWidth(), t.headerHeight(), hit.row, hit.column);
    CHECK(calls.count({1, 1}) == 1 && hit == Position{1, 1});
    t.setScrollOffset(0, 200000);
    render(0);
    CHECK(calls.begin()->first >= t.firstVisibleRow());
}
} // namespace

int main() {
    if (!Application::instance().init()) return 2;
    layout();
    editing();
    filtering();
    sharedSource();
    columnIdentity();
    painting();
    std::printf("table merge: checks=%d failures=%d\n", checks, failures);
    return failures ? 1 : 0;
}

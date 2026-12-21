#include "nakedui/core/window.h"
#include "nakedui/model/vector_table_model.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/combobox.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/spinbox.h"
#include "nakedui/widgets/tableview.h"

#include <cstdio>
#include <string>

using namespace nui;
namespace {
int failures = 0;
#define CHECK(expr) do { if (!(expr)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #expr); } } while (0)

struct Rows : VectorTableModel {
    int writes = 0;
    bool setCellText(int row, int col, std::string text) override {
        ++writes;
        return text != "拒绝" && VectorTableModel::setCellText(row, col, std::move(text));
    }
    Rows() {
        setHeaders({"状态", "数量", "备注"});
        setColumnIds({"status", "count", "notes"});
        setRowCount(40);
        setRow(0, {"在用", "5", "未改"});
    }
};

void run() {
    Rows rows;
    VectorTableModel empty;
    Window host("cell editors");
    host.resize(500, 300);
    auto& v = *new TableView(&host);
    auto* other = new Button("other", &host);
    v.setGeometry(Rect(0, 0, 300, 240));
    other->setGeometry(Rect(320, 100, 100, 30));
    v.setModel(&rows);
    v.setSelectionMode(TableView::SelectionMode::Range);
    v.setEditable(true);
    v.setColumnEditor(0, CellEditorFactory::comboBox({"在用", "停用"}));
    v.setColumnEditor(1, CellEditorFactory::spinBox(0, 100, 2));
    int rejected = 0, accepted = 0, cancelled = 0, custom = 0;
    v.editRejected.connect([&](int r, int c, const std::string& message) {
        CHECK(r == 0 && (c == 1 || c == 2) && !message.empty());
        ++rejected;
    });
    v.editCommitted.connect([&](int, int, const std::string&) { ++accepted; });
    v.setCellEditorProvider([&](int row, int col) {
        if (row != 0 || col != 2) return CellEditorFactory{};
        auto f = CellEditorFactory::text();
        f.validate = [](std::string_view value) { return value.empty() ? "必填" : ""; };
        f.cancel = [&](Widget&) { ++cancelled; };
        f.commit = [&](TableModel& model, int r, int c, const std::string& text) {
            ++custom;
            return model.setCellText(r, c, text);
        };
        return f;
    });
    v.setFocus();
    v.selectRange({0, 0, 0, 0});
    host.frameKeyPress(Key_F2, NoModifier);
    auto* combo = dynamic_cast<ComboBox*>(v.activeEditor());
    CHECK(combo && combo->currentIndex() == 0 && host.focusWidget() == combo);
    host.frameKeyPress(Key_Down, NoModifier);
    host.frameKeyPress(Key_Return, NoModifier);
    CHECK(rows.cellText(0, 0) == "停用" && !v.isEditing() && rows.writes == 1 && accepted == 1);
    CHECK(host.focusWidget() == &v);
    MouseEvent dbl(MouseDoubleClick, Point(140, v.headerHeight() + 10), Point(), MouseButton::Left, LeftButton, 0, 0);
    v.sendEvent(dbl);
    auto* spin = dynamic_cast<SpinBox*>(v.activeEditor());
    CHECK(spin && host.focusWidget() == spin->editor() && spin->value() == 5);
    if (spin) spin->editor()->setText("1000");
    host.frameKeyPress(Key_Return, 0);
    CHECK(v.isEditing() && rejected == 1 && rows.writes == 1 && rows.cellText(0, 1) == "5");
    if (auto* box = dynamic_cast<SpinBox*>(v.activeEditor())) box->editor()->setText("42");
    other->setFocus();
    CHECK(!v.isEditing() && host.focusWidget() == other && rows.writes == 2 && rows.cellText(0, 1) == "42");
    CHECK(v.beginEdit(0, 1));
    host.frameKeyPress(Key_Up, NoModifier);
    host.frameKeyPress(Key_Escape, NoModifier);
    CHECK(rows.cellText(0, 1) == "42" && rows.writes == 2 && !v.activeEditor());
    CHECK(v.beginEdit(0, 2));
    auto* line = dynamic_cast<LineEdit*>(v.activeEditor());
    if (line) line->setText("");
    CHECK(!v.tryCommitEdit() && v.editError() == "必填" && rows.writes == 2);
    v.cancelEdit();
    CHECK(cancelled == 1 && custom == 0);
    CHECK(v.beginEdit(0, 2));
    line = dynamic_cast<LineEdit*>(v.activeEditor());
    if (line) line->setText("拒绝");
    CHECK(!v.tryCommitEdit() && rejected == 3 && rows.cellText(0, 2) == "未改" && accepted == 2);
    CHECK(custom == 1 && !v.activeEditor());
    CHECK(v.beginEdit(0, 2));
    line = dynamic_cast<LineEdit*>(v.activeEditor());
    if (line) line->setText("新值");
    rows.setCell(0, 2, "外部改动");
    CHECK(!v.tryCommitEdit() && rows.cellText(0, 2) == "外部改动" && rejected == 4 && custom == 1);
    v.cancelEdit();
    CHECK(v.beginEdit(0, 2));
    v.setScrollOffset(v.maximumScrollX(), v.maximumScrollY());
    CHECK(v.activeEditor() && v.activeEditor()->geometry() == v.cellRect(0, 2));
    v.setModel(&empty);
    CHECK(!v.isEditing() && !v.liveChildren());
    v.setModel(&rows);
    for (int i = 0; i < 1000; ++i) {
        CHECK(v.beginEdit(0, i % 3));
        CHECK(v.liveChildren() == 1 && v.activeEditor() != nullptr);
        if (i % 2) v.commitEdit(); else v.cancelEdit();
        CHECK(!v.liveChildren() && !v.isEditing());
    }
    CHECK(rows.writes == 3 && accepted == 2);
    v.setEnabled(false);
    CHECK(!v.beginEdit(0, 0));
}
} // namespace
int main() {
    run();
    std::printf("Table editors: 1000 cycles, fails=%d\n", failures);
    return failures ? 1 : 0;
}

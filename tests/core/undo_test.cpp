#include "nakedui/core/command.h"
#include "nakedui/core/undo.h"
#include "nakedui/core/window.h"
#include "nakedui/model/filter_table_model.h"
#include "nakedui/model/vector_table_model.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/plaintextedit.h"
#include "nakedui/widgets/tableview.h"
#include "nakedui/widgets/treeview.h"
#include <cstdio>
#include <memory>

using namespace nui;
namespace {
int failures = 0;
#define CHECK(expr) do { if (!(expr)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #expr); } } while (0)
UndoCommand add(int& value, int n) {
    return {"add", [&value, n](bool redo) { value += redo ? n : -n; return UndoResult{}; }};
}

void documents() {
    int a = 0, b = 0;
    CommandRegistry registry;
    registry.add(1, "Undo");
    registry.add(2, "Redo");
    UndoGroup group;
    group.bindActions(registry, 1, 2);
    UndoStack first;
    first.setLimit(2);
    group.setActiveStack(&first);
    CHECK(!registry.trigger(1) && !registry.trigger(2));
    CHECK(first.execute(add(a, 1)));
    CHECK(first.execute(UndoCommand::combine("both", {add(a, 2), add(a, 3)})));
    CHECK(a == 6 && first.count() == 2 && first.undoText() == "both");
    CHECK(registry.trigger(1) && a == 1 && first.redoText() == "both");
    {
        UndoStack second;
        group.setActiveStack(&second);
        CHECK(!registry.trigger(2));
        CHECK(second.execute(add(b, 12)));
        CHECK(registry.trigger(1) && b == 0 && a == 1 && group.canRedo());
    }
    CHECK(!group.canRedo() && !registry.canTrigger(2));
    group.setActiveStack(&first);
    CHECK(registry.trigger(2) && a == 6 && b == 0);
    CHECK(first.execute(add(a, 4)) && first.count() == 2);
    CHECK(first.undo() && first.undo() && !first.canUndo() && a == 1);
    CHECK(first.execute(add(a, 2)) && !first.canRedo() && first.count() == 1);
    std::vector<UndoCommand> steps;
    steps.push_back(add(a, 10));
    steps.push_back({"reject", [](bool) { return UndoResult{UndoError::Rejected}; }});
    const auto result = first.execute(UndoCommand::combine("fail", std::move(steps)));
    CHECK(result.error == UndoError::Rejected && a == 3 && first.count() == 1);
    CHECK(first.execute({"reentrant", [&first](bool) {
        CHECK(first.undo().error == UndoError::Busy);
        first.clear();
        return UndoResult{};
    }}));
    CHECK(!first.canUndo() && !first.canRedo());
    first.setLimit(0);
    CHECK(first.execute(add(a, 1)) && !first.canUndo() && a == 4);
    {
        Window host("editor");
        host.Widget::setVisible(true);
        auto* line = new LineEdit(&host);
        group.setActiveEditor(line);
        line->setFocus();
        host.frameCharInput("文本");
        CHECK(group.canUndo() && registry.trigger(1) && line->text().empty());
        CHECK(registry.trigger(2) && line->text() == "文本");
        PlainTextEdit multiline;
        group.setActiveEditor(&multiline);
        multiline.insertPlainText("a\nb");
        CHECK(group.undo() && multiline.plainText().empty());
        CHECK(group.redo() && multiline.plainText() == "a\nb");
        multiline.setReadOnly(true);
        CHECK(!group.canUndo());
    }
    CHECK(!group.canUndo() && !registry.canTrigger(1));
}

void tree() {
    TreeView view;
    view.setUndoEnabled(true);
    int parent = view.addNode(0, "p");
    int one = view.addNode(parent, "one");
    int two = view.addNode(parent, "two");
    int other = view.addNode(0, "other");
    auto& stack = view.undoStack();
    CHECK(view.moveNode(one, parent, 1) && view.childIdAt(parent, 0) == two);
    CHECK(view.moveNode(one, other, 0) && view.parentOf(one) == other);
    CHECK(stack.undo() && view.childIdAt(parent, 1) == one);
    CHECK(stack.undo() && view.childIdAt(parent, 0) == one);
    CHECK(stack.redo() && stack.redo() && view.parentOf(one) == other);
    CHECK(view.model()->moveNode(one, 0, 0));
    CHECK(stack.undo().error == UndoError::Conflict && view.parentOf(one) == 0);
    CHECK(view.removeNode(one));
    CHECK(stack.undo().error == UndoError::MissingTarget && !stack.canUndo());
    CHECK(view.moveNode(two, 0, 0));
    VectorTreeModel different;
    view.setModel(&different);
    CHECK(!stack.canUndo() && !stack.canRedo());
}

struct Model : VectorTableModel {
    Model() {
        setHeaders({"ID","Note"});
        setColumnIds({"id","note"});
        setRowCount(3);
        setRow(0, {"A", "one"});
        setRow(1, {"B", "one"});
        setRow(2, {"C", "one"});
        setColumnReadOnly(0, true);
    }
    bool setCellText(int row, int col, std::string text) override {
        ++attempts;
        if (recordId(row) == refuse || (refuseRevert && text == "after")) return false;
        if (text == "trim ") text.pop_back();
        return VectorTableModel::setCellText(row, col, std::move(text));
    }
    int attempts = 0;
    std::uint64_t refuse = 0;
    bool refuseRevert = false;
};

void table() {
    Model source, next;
    TableView view;
    FilterTableModel proxy;
    proxy.setSource(&source);
    view.setGeometry(Rect(0, 0, 450, 220));
    view.setModel(&proxy);
    view.setSelectionMode(TableView::SelectionMode::Range);
    view.setEditable(true);
    view.setClipboardEnabled(true);
    view.setUndoEnabled(true);
    auto& stack = view.undoStack();
    CHECK(view.beginEdit(0, 1));
    auto* editor = dynamic_cast<LineEdit*>(view.activeEditor());
    CHECK(editor);
    if (editor) editor->setText("trim ");
    view.commitEdit();
    CHECK(stack.count() == 1 && source.cellText(0, 1) == "trim");
    const auto a = source.recordId(0), b = source.recordId(1), c = source.recordId(2);
    source.sortByColumn(0, SortOrder::Descending);
    proxy.setColumnFilter(0, {"B", "C"});
    CHECK(view.undo() && source.cellText(2, 1) == "one" && proxy.rowCount() == 2);
    CHECK(view.redo() && source.cellText(2, 1) == "trim" && source.cellText(0, 1) == "one");
    CHECK(view.replaceAll("one", "after", true) == 2 && stack.count() == 2);
    source.sortByColumn(0, SortOrder::Ascending);
    source.setCell(1, 1, "external");
    source.attempts = 0;
    UndoResult fail = view.undo();
    CHECK(fail.error == UndoError::Conflict && fail.record == b && fail.column == "note");
    CHECK(source.attempts == 0 && stack.index() == 2 && source.cellText(2, 1) == "after");
    CHECK(source.cellText(1, 1) == "external" && source.recordId(0) == a);
    source.setCell(1, 1, "after");
    source.refuse = b;
    CHECK(view.undo().error == UndoError::Rejected && source.attempts == 3 && stack.index() == 2);
    CHECK(source.cellText(1, 1) == "after" && source.cellText(2, 1) == "after");
    source.refuse = 0;
    CHECK(view.undo() && source.cellText(1, 1) == "one" && source.cellText(2, 1) == "one");
    source.setCell(2, 1, "new");
    fail = view.redo();
    CHECK(fail.error == UndoError::Conflict && fail.record == c && stack.canRedo());
    source.setCell(2, 1, "one");
    view.selectRange({0, 1, 0, 1});
    source.refuse = b;
    auto pasted = view.pasteText("rejected\nok");
    CHECK(pasted.written == 1 && pasted.failed == 1 && !stack.canRedo());
    source.setCell(1, 1, "untouched");
    CHECK(view.undo() && source.cellText(1, 1) == "untouched" && source.cellText(2, 1) == "one");
    CHECK(view.redo() && source.cellText(2, 1) == "ok");
    proxy.setSource(&next);
    CHECK(!stack.count() && next.cellText(2, 1) == "one");
    CHECK(view.replaceAll("one", "after", true) == 2);
    next.setRowCount(1);
    next.setRowCount(3);
    next.setRow(1, {"B", "after"});
    CHECK(view.undo().error == UndoError::MissingTarget && !stack.count() && next.cellText(1, 1) == "after");
    CHECK(view.replaceAt(0, 1, "after", "changed", true));
    next.setColumnIds({"id","other"});
    CHECK(view.undo().error == UndoError::MissingTarget && next.cellText(1, 1) == "changed");
    int missing = 0;
    stack.failed.connect([&](UndoResult r) { if (r.error == UndoError::MissingTarget) ++missing; });
    next.setColumnIds({});
    CHECK(view.replaceAt(0, 1, "changed", "new", true) && missing == 1 && !stack.count());
    {
        Model temporary;
        proxy.setSource(&temporary);
        CHECK(view.replaceAll("one", "after", true) == 2 && stack.canUndo());
    }
    CHECK(!proxy.source() && proxy.rowCount() == 0 && !stack.count());
    {
        Model local;
        view.setModel(&local);
        CHECK(view.replaceAll("one", "after", true) == 3 && stack.canUndo());
        local.refuse = local.recordId(1);
        local.refuseRevert = true;
        CHECK(view.undo().error == UndoError::RollbackFailed && !stack.count());
        CHECK(local.cellText(0, 1) == "one" && local.cellText(1, 1) == "after");
    }
    CHECK(view.model() == nullptr && !stack.count());
}
} // namespace

int main() {
    documents();
    tree();
    table();
    std::printf("undo failures=%d\n", failures);
    return failures ? 1 : 0;
}

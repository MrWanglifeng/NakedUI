#include "nakedui/core/application.h"
#include "nakedui/core/window.h"
#include "nakedui/widgets/propertygrid.h"
#include "nakedui/widgets/tableview.h"
#include "nakedui/widgets/combobox.h"
#include "nakedui/widgets/dateedit.h"
#include "nakedui/widgets/doublespinbox.h"
#include "nakedui/widgets/lineedit.h"
#include <cstdio>
#include <memory>

using namespace nui;
namespace {
int failures = 0;
#define CHECK(...) do { if (!(__VA_ARGS__)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #__VA_ARGS__); } } while (0)

void pipe(PropertyObject& target, std::string diameter) {
    CHECK(target.add({"name", "名称", "管道", PropertyType::Text, "回水", "新管道"}));
    PropertyDescriptor dn{"dn", "口径", "管道/规格", PropertyType::Number, diameter, "80"};
    dn.minimum = 10; dn.maximum = 500; dn.decimals = 0; dn.step = 5;
    dn.validate = [](std::string_view v) { return v == "77" ? "该口径未备货" : ""; };
    CHECK(target.add(dn));
    CHECK(!target.add(dn) && !target.lastError().empty());
    CHECK(target.add({"metal", "材质", "管道/规格", PropertyType::Choice, "碳钢", "不锈钢", false, {"碳钢","不锈钢"}}));
    CHECK(target.add({"check", "复检", "维护", PropertyType::Date, "2024-02-29", "2024-01-01"}));
    CHECK(target.add({"use", "在用", "管道", PropertyType::Boolean, "true", "false"}));
    CHECK(target.add({"id", "编号", "", PropertyType::Text, "A001", "A001", true}));
    CHECK(!target.add({"bad", "故障", "测试", PropertyType::Date, "1900-02-29", "2000-02-29"}));
    CHECK(!target.add({"bad", "故障", "测试", PropertyType::Number, "7", "-2"}));
    CHECK(target.count() == 6);
}

void objects() {
    PropertyGrid grid;
    grid.resize(480, 360);
    PropertyObject a, b;
    pipe(a, "80"); pipe(b, "120");
    grid.setObject(&a);
    auto& table = grid.table();
    const auto key = [&](int key, int mods = 0) { KeyEvent e(key, mods, ""); return table.sendEvent(e); };
    int writes = 0;
    a.valueChanged.connect([&](auto, auto) { ++writes; });
    std::string errorId, errorText;
    grid.rejected.connect([&](auto id, auto error) { errorId = id; errorText = error; });
    CHECK(!grid.editProperty("id") && errorId == "id" && !errorText.empty());
    CHECK(!grid.resetProperty("id") && !a.setValue("id","B002"));
    CHECK(!a.setValue("use", "False") && !a.setValue("metal", "铝"));
    CHECK(!grid.editProperty("unknown") && errorId == "unknown");
    CHECK(table.model()->rowCount() == 9 && table.model()->headerText(1).size() > 0);
    CHECK(!table.beginEdit(0, 1));
    table.selectRow(0);
    CHECK(key(Key_Left) && !grid.isExpanded("管道") && grid.rowForProperty("dn") == -1);
    CHECK(key(Key_Right) && grid.isExpanded("管道"));
    CHECK(grid.setExpanded("管道/规格", false) && grid.rowForProperty("dn") == -1);
    CHECK(grid.setExpanded("管道/规格", true) && grid.rowForProperty("dn") == 3);
    CHECK(grid.editProperty("dn"));
    auto* spin = dynamic_cast<DoubleSpinBox*>(table.activeEditor());
    if (!spin) { CHECK(false); return; }
    CHECK(spin->style().radiusLog == 0);
    spin->editor()->setText("77");
    CHECK(!table.tryCommitEdit() && errorId == "dn" && errorText == "该口径未备货");
    spin->editor()->setText("501");
    CHECK(!table.tryCommitEdit() && table.isEditing() && !grid.undoStack().canUndo());
    spin->editor()->setText("85");
    grid.setObject(&b);
    CHECK(!table.activeEditor() && a.property("dn")->value == "80" && b.property("dn")->value == "120");
    CHECK(writes == 0 && !grid.undoStack().canUndo());
    grid.setObject(&a);
    table.selectRow(grid.rowForProperty("dn"));
    CHECK(key(Key_F2));
    spin = dynamic_cast<DoubleSpinBox*>(table.activeEditor());
    if (!spin) { CHECK(false); return; }
    spin->stepBy(1);
    CHECK(table.tryCommitEdit() && writes == 1 && a.property("dn")->value == "85");
    grid.setObject(&b);
    CHECK(grid.undoStack().undo() && a.property("dn")->value == "80" && b.property("dn")->value == "120");
    CHECK(key('Y', ControlModifier) && a.property("dn")->value == "85");
    CHECK(grid.resetProperty("dn") && b.property("dn")->value == "80");
    CHECK(key('Z', ControlModifier) && b.property("dn")->value == "120");
    CHECK(grid.editProperty("name"));
    auto* field = dynamic_cast<LineEdit*>(table.activeEditor());
    if (!field) { CHECK(false); return; }
    CHECK(field->cornerRadius() == 0);
    field->setText("不保存");
    table.cancelEdit();
    CHECK(b.property("name")->value == "回水");
    for (auto id : {"metal","use"}) {
        CHECK(grid.editProperty(id));
        auto* combo = dynamic_cast<ComboBox*>(table.activeEditor());
        if (!combo) { CHECK(false); return; }
        CHECK(combo->style().radius == 0);
        combo->setCurrentIndex(1);
        CHECK(table.tryCommitEdit());
    }
    CHECK(b.property("metal")->value == "不锈钢" && b.property("use")->value == "false");
    CHECK(a.property("metal")->value == "碳钢" && a.property("use")->value == "true");
    CHECK(grid.editProperty("check"));
    auto* day = dynamic_cast<DateEdit*>(table.activeEditor());
    if (!day) { CHECK(false); return; }
    CHECK(day->editor()->cornerRadius() == 0);
    day->editor()->setText("2023-02-29");
    CHECK(!table.tryCommitEdit() && errorId == "check");
    day->editor()->setText("2025-06-30");
    CHECK(table.tryCommitEdit() && b.property("check")->value == "2025-06-30");
    CHECK(b.setValue("check", "2026-02-28"));
    const auto conflict = grid.undoStack().undo();
    CHECK(conflict.error == UndoError::Conflict && conflict.column == "check");
    CHECK(b.property("check")->value == "2026-02-28");
    {
        PropertyObject temporary;
        pipe(temporary, "125");
        grid.setObject(&temporary);
        CHECK(grid.resetProperty("dn"));
        CHECK(grid.editProperty("check"));
    }
    CHECK(!grid.object() && !table.activeEditor() && table.model()->rowCount() == 0);
    CHECK(grid.undoStack().undo().error == UndoError::MissingTarget);
    grid.setObject(&a);
    grid.setEnabled(false);
    CHECK(!grid.editProperty("metal") && !grid.resetProperty("dn"));
}

// 第 7 项：单元格里的 SpinBox，用鼠标点上下箭头必须能连续调，不能一点就退出编辑。
void spinStepClick() {
    PropertyObject object;
    pipe(object, "80");
    Window host("spin step");
    host.resize(520, 400);
    auto& grid = *new PropertyGrid(&host);
    grid.setGeometry({0, 0, 520, 380});
    grid.setObject(&object);
    auto& table = grid.table();
    int writes = 0;
    object.valueChanged.connect([&](auto, auto) { ++writes; });
    CHECK(grid.editProperty("dn"));
    auto* spin = dynamic_cast<DoubleSpinBox*>(table.activeEditor());
    if (!spin) { CHECK(false); return; }
    const Rect up = spin->upButtonRect();
    const Rect wr = spin->windowRect();
    const Point p(wr.x + up.x + up.w / 2, wr.y + up.y + up.h / 2);
    const auto clickUp = [&](int times) {
        for (int i = 0; i < times; ++i) {
            host.framePointer(PointerAction::Press, p, MouseButton::Left, LeftButton, 0, NoModifier);
            host.framePointer(PointerAction::Release, p, MouseButton::Left, 0, 0, NoModifier);
        }
    };
    clickUp(1);
    CHECK(table.isEditing() && table.activeEditor() == spin);
    CHECK(host.focusWidget() == spin->editor());   // 焦点留在单元格里的编辑框，没被表格抢走
    // 真实平台上连点的第二下是"双击"消息（WM_LBUTTONDBLCLK）。这一下必须同样跳一格，
    // 否则连点会有一次点击被表格的双击处理吞掉，手感就是"点了没反应，得等一下再点"。
    host.framePointer(PointerAction::DoubleClick, p, MouseButton::Left, LeftButton, 0, NoModifier);
    CHECK(spin->value() == 90);                    // 双击那一下也算一次调整
    CHECK(table.isEditing() && table.activeEditor() == spin);
    clickUp(2);
    CHECK(table.isEditing() && table.activeEditor() == spin && spin->value() == 100);
    CHECK(writes == 0);                            // 连续调整期间不提交，属性值不动
    CHECK(object.property("dn")->value == "80");
    // 仍然要能正常收尾：按回车提交后属性值才落地。
    host.frameKeyPress(Key_Return, NoModifier);
    CHECK(!table.isEditing() && writes == 1 && object.property("dn")->value == "100");
    // 下箭头同样连续可用，并且点外部仍会提交（不能因为保住焦点就不再失焦提交）。
    CHECK(grid.editProperty("dn"));
    spin = dynamic_cast<DoubleSpinBox*>(table.activeEditor());
    if (!spin) { CHECK(false); return; }
    clickUp(1);
    CHECK(table.isEditing() && spin->value() == 105);
    grid.table().setFocus();
    CHECK(!table.isEditing() && writes == 2 && object.property("dn")->value == "105");
}

void dpi() {
    PropertyObject object;
    pipe(object, "80");
    for (float scale : {1.f, 1.25f, 1.5f, 2.f}) {
        Window owner;
        owner.simulateDpiChange(scale);
        auto& grid = *new PropertyGrid(&owner);
        grid.setGeometry({0, 0, owner.dp(392), owner.dp(380)});
        grid.setObject(&object);
        auto& table = grid.table();
        const int row = grid.rowForProperty("dn");
        const auto cell = table.cellRect(row, 1);
        std::printf("DPI %.2f name=%d expected=%d valueEnd=%d width=%d\n",
                    scale, table.columnWidth(0), owner.dp(168), cell.right(), grid.width());
        CHECK(std::abs(table.columnWidth(0) - owner.dp(168)) <= 1);
        CHECK(cell.right() <= grid.width() && cell.w >= owner.dp(190));
        CHECK(grid.editProperty("dn") && table.activeEditor() && table.activeEditor()->geometry() == cell);
        table.cancelEdit();
    }
}

void scale() {
    PropertyObject object;
    for (int i = 0; i < 1000; ++i)
        CHECK(object.add({std::to_string(i), "管线号", "管道/" + std::to_string(i / 100),
                          PropertyType::Text, "Z", ""}));
    PropertyGrid grid;
    grid.resize(400, 280);
    grid.setObject(&object);
    auto& table = grid.table();
    const auto fixed = table.children().size();
    CHECK(table.model()->rowCount() == 1011 && !table.activeEditor() && fixed < 10);
    for (int i = 0; i < 1000; ++i) {
        const auto id = std::to_string(i);
        CHECK(grid.editProperty(id) && grid.currentProperty() == id);
        CHECK(table.children().size() == fixed + 1);
        table.cancelEdit();
        CHECK(table.children().size() == fixed);
    }
    CHECK(!grid.undoStack().canUndo());
}
} // namespace

int main() {
    if (!Application::instance().init()) return 2;
    objects();
    spinStepClick();
    dpi();
    scale();
    std::printf("property grid failures=%d\n", failures);
    return failures ? 1 : 0;
}

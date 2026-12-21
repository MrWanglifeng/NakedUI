#include "nakedui/core/window.h"
#include "nakedui/model/vector_table_model.h"
#include "nakedui/widgets/doublespinbox.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/tableview.h"
#include <cstdio>
#include <limits>
#include <memory>

using namespace nui;
namespace {
int failures = 0;
#define CHECK(expr) do { if (!(expr)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #expr); } } while (0)
void decimalSteps() {
    Window host;
    host.Widget::setVisible(true);
    auto* spin = new DoubleSpinBox(&host);
    auto* other = new LineEdit(&host);
    spin->resize(170, 36);
    CHECK(spin->setDecimals(2) && spin->setRange(1.0, -1.0));
    CHECK(spin->setSingleStep(0.01) && spin->setPageStep(0.25));
    int changed = 0, rejected = 0;
    spin->valueChanged.connect([&](double) { ++changed; });
    spin->inputRejected.connect([&] { ++rejected; });
    spin->editor()->setFocus();
    for (int i = 0; i < 100; ++i) host.frameKeyPress(Key_Up, 0);
    CHECK(spin->text() == "1.00" && changed == 100);
    spin->stepBy(1);
    CHECK(changed == 100);
    for (int i = 0; i < 100; ++i) host.frameKeyPress(Key_Down, 0);
    CHECK(spin->text() == "0.00" && changed == 200);
    CHECK(spin->setValue(-0.0) && spin->text() == "0.00" && changed == 200);
    CHECK(spin->setRange(-120.25, 120.25) && spin->setValue(1.005));
    CHECK(spin->text() == "1.01" && changed == 201);
    CHECK(spin->setValue(-1.005) && spin->text() == "-1.01");
    CHECK(!spin->setValue(std::numeric_limits<double>::infinity()));
    CHECK(!spin->setRange(0, std::numeric_limits<double>::quiet_NaN()));
    CHECK(!spin->setDecimals(10) && !spin->setDecimals(-1) && !spin->setSingleStep(0));
    CHECK(spin->minimum() == -120.25 && spin->value() == -1.01 && spin->decimals() == 2);
    spin->setPrefix("P=");
    spin->setSuffix(" MPa");
    spin->setKeyboardTracking(false);
    spin->editor()->setText("P=-3.755 MPa");
    other->setFocus();
    CHECK(spin->text() == "P=-3.76 MPa" && spin->editor()->text() == spin->text());
    spin->editor()->setFocus();
    host.frameKeyPress(Key_PageUp, 0);
    CHECK(spin->value() == -3.51);
    for (const auto* invalid : {"", "P=. MPa", "P=1x MPa", "P=NaN MPa", "P=999.2 MPa", "P=1.2.3 MPa"}) {
        spin->editor()->setText(invalid);
        host.frameKeyPress(Key_Return, 0);
        CHECK(spin->editor()->text() == "P=-3.51 MPa" && spin->value() == -3.51);
    }
    CHECK(rejected == 6);
    spin->setReadOnly(true);
    host.frameKeyPress(Key_Up, 0);
    CHECK(spin->value() == -3.51);
    spin->setReadOnly(false);
    spin->setEnabled(false);
    spin->stepBy(20);
    CHECK(spin->value() == -3.51);
    spin->setEnabled(true);
    spin->stepBy(std::numeric_limits<int>::max());
    CHECK(spin->value() == 120.25);
    spin->setWrapping(true);
    spin->stepBy(1);
    CHECK(spin->value() == -120.25);
    spin->stepBy(-1);
    CHECK(spin->value() == 120.25);
    CHECK(spin->setDecimals(1) && spin->text() == "P=120.3 MPa");
    CHECK(spin->setDecimals(6) && spin->text() == "P=120.300000 MPa");
}

void tableEdit() {
    VectorTableModel model;
    model.setHeaders({"MPa"});
    model.setColumnIds({"pressure"});
    model.setRowCount(1);
    model.setCell(0, 0, "0.00");
    Window host;
    host.Widget::setVisible(true);
    auto* view = new TableView(&host);
    view->setGeometry(Rect(0, 0, 360, 180));
    view->setModel(&model);
    view->setColumnEditor(0, CellEditorFactory::doubleSpinBox(-10, 10));
    view->setEditable(true);
    view->setUndoEnabled(true);
    CHECK(view->beginEdit(0, 0));
    auto* field = dynamic_cast<LineEdit*>(host.focusWidget());
    CHECK(field);
    if (!field) return;
    field->setText("9999");
    host.frameKeyPress(Key_Return, 0);
    CHECK(view->isEditing() && model.cellText(0, 0) == "0.00" && !view->undoStack().canUndo());
    field->setText("2.675");
    host.frameKeyPress(Key_Return, 0);
    CHECK(!view->isEditing() && model.cellText(0, 0) == "2.68");
    CHECK(view->undo() && model.cellText(0, 0) == "0.00");
    const size_t baseline = view->children().size();
    for (int i = 0; i < 100; ++i) {
        CHECK(view->beginEdit(0, 0));
        CHECK(dynamic_cast<DoubleSpinBox*>(view->activeEditor()));
        host.frameKeyPress(Key_Escape, 0);
        CHECK(view->children().size() == baseline);
    }
}
}

int main() {
    decimalSteps();
    tableEdit();
    std::printf("decimal steps 0.00 -> 1.00 -> 0.00, failures=%d\n", failures);
    return failures ? 1 : 0;
}

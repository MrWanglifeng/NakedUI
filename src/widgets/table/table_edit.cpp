#include "nakedui/core/language.h"
#include "nakedui/widgets/tableview.h"
#include "table_history.h"

#include "nakedui/core/window.h"
#include "nakedui/widgets/combobox.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/spinbox.h"
#include "nakedui/widgets/doublespinbox.h"
#include "nakedui/widgets/dateedit.h"

#include <algorithm>
#include <charconv>
#include <utility>

namespace nui {
namespace {
// 保持直接调用 LineEdit::keyPressEvent 的老入口；复合编辑器的子控件由过滤器处理。
class TextCellEditor final : public LineEdit {
public:
    using LineEdit::LineEdit;
    bool keyPressEvent(KeyEvent& event) override {
        if (!isComposing() && (event.key() == Key_Escape || event.key() == Key_Return)) {
            if (auto* table = dynamic_cast<TableView*>(parent())) {
                event.accept();
                if (event.key() == Key_Escape) table->cancelEdit();
                else table->commitEdit();
                return true;
            }
        }
        return LineEdit::keyPressEvent(event);
    }
};

bool parseInt(std::string_view text, int& value) {
    if (text.empty()) return false;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ec == std::errc() && result.ptr == text.data() + text.size();
}
} // namespace

CellEditorFactory CellEditorFactory::text() {
    CellEditorFactory factory;
    factory.create = [](Widget* parent) { return new TextCellEditor(parent); };
    factory.setValue = [](Widget& widget, std::string_view text) {
        auto& input = static_cast<LineEdit&>(widget);
        input.setText(std::string(text));
        input.clearUndoHistory();
        input.selectAll();
    };
    factory.readValue = [](Widget& widget, std::string& value, std::string&) {
        value = static_cast<LineEdit&>(widget).text();
        return true;
    };
    return factory;
}

CellEditorFactory CellEditorFactory::comboBox(std::vector<std::string> items) {
    CellEditorFactory factory;
    factory.create = [items = std::move(items)](Widget* parent) {
        auto* combo = new ComboBox(parent);
        combo->setItems(items);
        return combo;
    };
    factory.setValue = [](Widget& widget, std::string_view text) {
        auto& combo = static_cast<ComboBox&>(widget);
        combo.setCurrentIndex(-1);
        combo.setCurrentText(std::string(text));
    };
    factory.readValue = [](Widget& widget, std::string& value, std::string& error) {
        auto& combo = static_cast<ComboBox&>(widget);
        if (combo.currentIndex() < 0) {
            error = tr("table.chooseValue");
            return false;
        }
        value = combo.currentText();
        return true;
    };
    factory.popupOpen = [](Widget& widget) { return static_cast<ComboBox&>(widget).isPopupOpen(); };
    return factory;
}

CellEditorFactory CellEditorFactory::spinBox(int minimum, int maximum, int step) {
    if (minimum > maximum) std::swap(minimum, maximum);
    CellEditorFactory factory;
    factory.create = [=](Widget* parent) {
        auto* spin = new SpinBox(parent);
        spin->setRange(minimum, maximum);
        spin->setSingleStep(std::max(1, step));
        return spin;
    };
    factory.setValue = [](Widget& widget, std::string_view text) {
        auto& spin = static_cast<SpinBox&>(widget);
        int value = 0;
        if (parseInt(text, value) && value >= spin.minimum() && value <= spin.maximum()) spin.setValue(value);
        else spin.editor()->setText(std::string(text));
        spin.editor()->clearUndoHistory();
    };
    factory.focusTarget = [](Widget& widget) { return static_cast<SpinBox&>(widget).editor(); };
    factory.readValue = [](Widget& widget, std::string& value, std::string& error) {
        auto& spin = static_cast<SpinBox&>(widget);
        int number = 0;
        if (!parseInt(spin.editor()->text(), number) || number < spin.minimum() || number > spin.maximum()) {
            error = tr("table.integer");
            return false;
        }
        value = std::to_string(number);
        return true;
    };
    return factory;
}

CellEditorFactory CellEditorFactory::doubleSpinBox(double minimum, double maximum, int decimals, double step) {
    CellEditorFactory factory;
    factory.create = [=](Widget* parent) -> Widget* {
        auto spin = std::make_unique<DoubleSpinBox>(parent);
        if (!spin->setDecimals(decimals) || !spin->setRange(minimum, maximum) || !spin->setSingleStep(step))
            return nullptr;
        spin->setKeyboardTracking(false);
        return spin.release();
    };
    factory.setValue = [](Widget& widget, std::string_view text) {
        auto& spin = static_cast<DoubleSpinBox&>(widget);
        spin.editor()->setText(std::string(text));
        std::string normalized;
        if (spin.normalizedValue(normalized)) {
            double number = 0;
            const auto parsed = std::from_chars(normalized.data(), normalized.data() + normalized.size(), number);
            if (parsed.ec == std::errc{}) spin.setValue(number);
        }
        spin.editor()->clearUndoHistory();
    };
    factory.focusTarget = [](Widget& widget) { return static_cast<DoubleSpinBox&>(widget).editor(); };
    factory.readValue = [](Widget& widget, std::string& value, std::string& error) {
        if (static_cast<DoubleSpinBox&>(widget).normalizedValue(value)) return true;
        error = tr("table.decimal");
        return false;
    };
    return factory;
}

namespace {
CellEditorFactory dateFactory(bool time) {
    CellEditorFactory factory;
    factory.focusTarget = [](Widget& widget) { return static_cast<DateEdit&>(widget).editor(); };
    factory.popupOpen = [](Widget& widget) { return static_cast<DateEdit&>(widget).isCalendarOpen(); };
    factory.setValue = [time](Widget& widget, std::string_view raw) {
        auto& field = static_cast<DateEdit&>(widget);
        DateTime timestamp;
        Date date;
        const bool valid = time ? DateTime::parse(raw, timestamp) && static_cast<DateTimeEdit&>(field).setDateTime(timestamp)
                                : Date::parse(raw, date) && field.setDate(date);
        if (!valid) field.editor()->setText(std::string(raw));
        field.editor()->clearUndoHistory();
        field.editor()->selectAll();
    };
    factory.readValue = [time](Widget& widget, std::string& value, std::string& error) {
        if (static_cast<DateEdit&>(widget).normalizedValue(value)) return true;
        error = tr(time ? "table.datetime" : "table.date");
        return false;
    };
    return factory;
}
} // namespace

CellEditorFactory CellEditorFactory::dateEdit(Date minimum, Date maximum) {
    auto factory = dateFactory(false);
    factory.create = [=](Widget* parent) -> Widget* {
        auto field = std::make_unique<DateEdit>(parent);
        return field->setDateRange(minimum, maximum) ? field.release() : nullptr;
    };
    return factory;
}

CellEditorFactory CellEditorFactory::dateTimeEdit(DateTime minimum, DateTime maximum) {
    auto factory = dateFactory(true);
    factory.create = [=](Widget* parent) -> Widget* {
        auto field = std::make_unique<DateTimeEdit>(parent);
        return field->setDateTimeRange(minimum, maximum) ? field.release() : nullptr;
    };
    return factory;
}

void TableView::setColumnEditor(int col, CellEditorFactory factory) {
    if (col < 0) return;
    if (factory) columnEditors_[col] = std::move(factory);
    else columnEditors_.erase(col);
}

void TableView::bindEditor(Widget* editor) {
    editor->installEventFilter(this);
    for (auto* child : editor->children()) bindEditor(child);
}

bool TableView::ownsEditorFocus(const Widget* target) const {
    for (; target; target = target->parent()) if (target == editor_) return true;
    return false;
}

bool TableView::eventFilter(Widget& target, Event& event) {
    if (event.type() != EventType::KeyPress || !editor_ || target.isComposing()) return false;
    auto& key = static_cast<KeyEvent&>(event);
    if (key.key() != Key_Return && key.key() != Key_Escape) return false;
    if (factory_.popupOpen && factory_.popupOpen(*editor_)) return false;
    event.accept();
    if (key.key() == Key_Escape) cancelEdit();
    else commitEdit();
    return true;
}

bool TableView::beginEdit(int row, int col) {
    if (const auto* m = mergeAt(row, col)) {
        row = m->range.top;
        col = m->columns.front();
    }
    if (!editable_ || !isEnabled() || !model_ || row < 0 || row >= model_->rowCount() ||
        col < 0 || col >= columnCount() || isColumnHidden(col) || !model_->isCellEditable(row, col)) return false;
    const auto life = guard();
    if (isEditing()) {
        if (editRow_ == row && editCol_ == col) return true;
        const auto version = modelRevision_;
        if (!tryCommitEdit() || life.expired() || version != modelRevision_) return false;
    }
    CellEditorFactory factory = editorProvider_ ? editorProvider_(row, col) : CellEditorFactory{};
    if (!factory) {
        const auto it = columnEditors_.find(col);
        if (it != columnEditors_.end()) factory = it->second;
    }
    if (!factory) {
        // 默认文本编辑器不覆盖包含独立按钮、勾选框等部件的单元格。
        CellLayout layout;
        if (buildCellLayout(row, col, cellRect(row, col), layout)) return false;
        factory = CellEditorFactory::text();
    }
    currentCol_ = col;
    const auto version = modelRevision_;
    ensureColumnVisible(col);
    if (life.expired() || version != modelRevision_) return false;
    setSelectedRow(row, true);
    if (life.expired() || version != modelRevision_) return false;
    editError_.clear();
    editOriginal_ = std::string(model_->cellText(row, col));
    editor_ = factory.create(this);
    if (!editor_) {
        editError_ = tr("table.noEditor");
        editRejected.emit(row, col, editError_);
        return false;
    }
    if (editor_->parent() != this) editor_->setParent(this);
    factory_ = std::move(factory);
    editRow_ = row;
    editCol_ = col;
    factory_.setValue(*editor_, editOriginal_);
    if (auto* field = dynamic_cast<LineEdit*>(editor_)) {
        const int pad = model_->cellEditInnerPadding(row, col);
        field->setInnerPadding(pad >= 0 ? pad : 12);
        field->setCornerRadius(0);
        field->setWrap(wrap_);
        field->setReadOnlySuffix(model_->cellTextReadOnlySuffix(row, col));
        field->selectAll();
    }
    // 单元格本身是直角的：内嵌编辑器一律压成直角。圆角编辑器塞进直角单元格，
    // 四个角会同时出现"圆角外弧"和"单元格直角"，看起来像被切掉一刀；
    // 直角编辑器四边与单元格边缘齐平，缝隙只剩单元格自己的网格线。
    if (auto* combo = dynamic_cast<ComboBox*>(editor_)) {
        ComboStyle cs = combo->style();
        cs.radius = 0;
        combo->setStyle(cs);
    } else if (auto* spin = dynamic_cast<AbstractSpinBox*>(editor_)) {
        SpinBoxStyle ss = spin->style();
        ss.radiusLog = 0;
        spin->setStyle(ss);
        if (LineEdit* inner = spin->editor()) inner->setCornerRadius(0);
    } else if (auto* date = dynamic_cast<DateEdit*>(editor_)) {
        if (LineEdit* inner = date->editor()) inner->setCornerRadius(0);
    }
    editor_->setVisible(true);
    positionEditor();
    bindEditor(editor_);
    if (Window* host = window()) {
        Widget* focus = factory_.focusTarget ? factory_.focusTarget(*editor_) : editor_;
        if (focus) focus->setFocus();
        if (life.expired() || !editor_) return false;
        editorFocus_ = host->focusChanging.scopedConnect(life, [this, life](Widget* to) {
            if (!editor_ || ownsEditorFocus(to) || (factory_.popupOpen && factory_.popupOpen(*editor_))) return;
            if (!tryCommitEdit() && life.alive() && editor_) {
                Widget* input = factory_.focusTarget ? factory_.focusTarget(*editor_) : editor_;
                if (input) input->setFocus();
            }
        });
    }
    update();
    editStarted.emit(row, col);
    return true;
}

void TableView::positionEditor() {
    if (!editor_ || editRow_ < 0) return;
    const Rect cell = cellRect(editRow_, editCol_);
    editor_->setGeometry(model_ ? model_->cellEditRect(editRow_, editCol_, cell) : cell);
}

void TableView::destroyEditor() {
    editorFocus_.disconnect();
    editRow_ = editCol_ = -1;
    const bool restore = window() && ownsEditorFocus(window()->focusWidget());
    Widget* editor = std::exchange(editor_, nullptr);
    factory_ = {};
    editOriginal_.clear();
    if (!editor) return;
    releaseChild(editor);
    delete editor;
    update();
    if (restore) setFocus();
}

void TableView::commitEdit() { tryCommitEdit(); }

bool TableView::tryCommitEdit() {
    if (!editor_) return true;
    const int row = editRow_, col = editCol_;
    const auto life = guard();
    const auto factory = factory_;
    const auto version = modelRevision_;
    std::string value, error;
    if (!factory.readValue(*editor_, value, error)) {
        if (error.empty()) error = tr("table.invalid");
    } else if (factory.validate) {
        error = factory.validate(value);
    }
    if (life.expired() || !editor_ || version != modelRevision_) return false;
    if (error.empty() && (!model_ || !model_->isCellEditable(row, col))) error = tr("table.readOnly");
    if (error.empty() && model_->cellText(row, col) != editOriginal_) error = tr("table.conflict");
    if (!error.empty()) {
        editError_ = error;
        editRejected.emit(row, col, error);
        return false;
    }
    const bool changed = value != editOriginal_;
    destroyEditor();
    if (life.expired() || version != modelRevision_) return false;
    if (!changed) return true;
    TableOperation operation(*this);
    const bool accepted = operation.write(row, col, [&] {
        return factory.commit ? factory.commit(*model_, row, col, value) : model_->setCellText(row, col, value);
    });
    operation.finish("edit");
    if (life.expired()) return accepted;
    if (!accepted) {
        editError_ = tr("table.rejected");
        editRejected.emit(row, col, editError_);
        return false;
    }
    editError_.clear();
    editCommitted.emit(row, col, value);
    return true;
}

void TableView::cancelEdit() {
    if (!editor_) return;
    if (factory_.cancel) factory_.cancel(*editor_);
    destroyEditor();
}
} // namespace nui

#include "nakedui/widgets/propertygrid.h"
#include "nakedui/core/language.h"
#include "nakedui/core/window.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"
#include "raster/render_control.h"
#include <cmath>
#include "nakedui/widgets/doublespinbox.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/combobox.h"
#include "nakedui/widgets/dateedit.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/tableview.h"

#include <algorithm>
#include <unordered_set>

namespace nui {
namespace {
std::string normalize(const PropertyDescriptor& property, std::string& value) {
    switch (property.type) {
    case PropertyType::Text: break;
    case PropertyType::Number:
        if (!DoubleSpinBox::normalize(value, property.minimum, property.maximum,
                                      property.decimals, property.step, value)) return tr("table.decimal");
        break;
    case PropertyType::Boolean:
        if (value != "true" && value != "false") return tr("table.chooseValue");
        break;
    case PropertyType::Choice:
        if (std::find(property.choices.begin(), property.choices.end(), value) == property.choices.end())
            return tr("table.chooseValue");
        break;
    case PropertyType::Date: {
        Date date;
        if (!Date::parse(value, date)) return tr("table.date");
        break;
    }
    }
    return property.validate ? property.validate(value) : std::string{};
}

CellEditorFactory editorFor(const PropertyDescriptor& p) {
    CellEditorFactory editor;
    switch (p.type) {
    case PropertyType::Text: editor = CellEditorFactory::text(); break;
    case PropertyType::Number:
        editor = CellEditorFactory::doubleSpinBox(p.minimum, p.maximum, p.decimals, p.step);
        break;
    case PropertyType::Choice: editor = CellEditorFactory::comboBox(p.choices); break;
    case PropertyType::Boolean: editor = CellEditorFactory::comboBox({"true", "false"}); break;
    case PropertyType::Date: editor = CellEditorFactory::dateEdit(); break;
    }
    // 仅属性单元格使用直角，独立控件仍跟随主题。
    editor.create = [create = std::move(editor.create)](Widget* parent) {
        auto* widget = create(parent);
        if (auto* combo = dynamic_cast<ComboBox*>(widget)) {
            auto style = combo->style();
            style.radius = 0;
            combo->setStyle(style);
        } else if (auto* spin = dynamic_cast<DoubleSpinBox*>(widget)) {
            auto style = spin->style();
            style.radiusLog = 0;
            spin->setStyle(style);
        } else if (auto* date = dynamic_cast<DateEdit*>(widget)) {
            date->editor()->setCornerRadius(0);
            for (auto* child : date->children()) {
                if (auto* button = dynamic_cast<Button*>(child)) {
                    auto style = button->style();
                    style.radius = 0;
                    button->setStyle(style);
                }
            }
        }
        return widget;
    };
    editor.validate = p.validate;
    return editor;
}
} // namespace

const PropertyDescriptor* PropertyObject::property(const std::string& id) const {
    const auto it = indices_.find(id);
    return it == indices_.end() ? nullptr : &values_[it->second];
}

bool PropertyObject::add(PropertyDescriptor p) {
    if (p.id.empty() || indices_.count(p.id)) error_ = tr("property.duplicate");
    else if (p.name.empty() || (!p.group.empty() && (p.group.front() == '/' || p.group.back() == '/' ||
             p.group.find("//") != std::string::npos))) error_ = tr("property.definition");
    else {
        error_ = normalize(p, p.value);
        if (error_.empty()) error_ = normalize(p, p.defaultValue);
    }
    if (!error_.empty()) return false;
    indices_.emplace(p.id, count());
    values_.push_back(std::move(p));
    structureChanged.emit();
    return true;
}

bool PropertyObject::setValue(const std::string& id, std::string value) {
    const auto it = indices_.find(id);
    if (it == indices_.end()) { error_ = tr("property.missing"); return false; }
    auto& p = values_[it->second];
    error_ = p.readOnly ? tr("table.readOnly") : normalize(p, value);
    if (!error_.empty()) return false;
    if (p.value == value) return true;
    p.value = value;
    valueChanged.emit(p.id, value);
    return true;
}

class PropertyGrid::Rows final : public TableModel {
public:
    explicit Rows(PropertyGrid& grid) : grid_(grid) {}
    int rowCount() const override { return static_cast<int>(visible.size()); }
    int columnCount() const override { return 2; }
    std::string_view headerText(int col) const override { return col == 0 ? name : value; }
    const PropertyDescriptor* leaf(int row) const {
        if (row < 0 || row >= rowCount() || visible[row].index < 0 || !grid_.object_) return nullptr;
        return &grid_.object_->at(visible[row].index);
    }
    std::string_view cellText(int row, int col) const override {
        if (row < 0 || row >= rowCount()) return {};
        if (col == 0) return visible[row].label;
        const auto* p = leaf(row);
        return p && col == 1 ? std::string_view(p->value) : std::string_view{};
    }
    bool isCellEditable(int row, int col) const override {
        const auto* p = leaf(row);
        return col == 1 && p && !p->readOnly;
    }
    bool setCellText(int row, int col, std::string text) override {
        return isCellEditable(row, col) && grid_.change(leaf(row)->id, std::move(text));
    }
    struct Row {
        std::string label, group;
        int index = -1;
    };
    std::vector<Row> visible;
    std::unordered_map<std::string, int> positions;
    std::unordered_set<std::string> groups, collapsed;
    std::string name, value;

    void rebuild() {
        visible.clear();
        groups.clear();
        positions.clear();
        // 先按首次出现顺序分桶。输入不必按分组排序，同名子组也能用完整路径区分。
        std::unordered_map<std::string, std::vector<Row>> children;
        for (int i = 0; grid_.object_ && i < grid_.object_->count(); ++i) {
            const auto& p = grid_.object_->at(i);
            std::string parent;
            size_t start = 0;
            while (start < p.group.size()) {
                const auto end = p.group.find('/', start);
                const auto path = p.group.substr(0, end);
                if (groups.insert(path).second)
                    children[parent].push_back({p.group.substr(start, end - start), path});
                parent = path;
                if (end == std::string::npos) break;
                start = end + 1;
            }
            children[parent].push_back({p.name, parent, i});
        }
        auto append = [&](auto& self, const std::string& parent, int depth) -> void {
            const auto it = children.find(parent);
            if (it == children.end()) return;
            for (const auto& child : it->second) {
                auto row = child;
                const bool group = row.index < 0, expanded = !collapsed.count(row.group);
                row.label = std::string(depth * 3, ' ') + (group ? (expanded ? "▾ " : "▸ ") : "  ") + child.label;
                if (!group) positions.emplace(grid_.object_->at(row.index).id, rowCount());
                visible.push_back(std::move(row));
                if (group && expanded) self(self, child.group, depth + 1);
            }
        };
        append(append, {}, 0);
        changed.emit();
    }
private:
    PropertyGrid& grid_;
};

class PropertyGrid::View final : public TableView {
public:
    explicit View(PropertyGrid& grid) : TableView(&grid), grid_(grid) {}
    // 模型在点击时立即更新。仅截取组头下方的一屏旧内容，退场行不再属于模型。
    void stopSlide() {
        if (!old_) return;
        anim::stopTransition(this, &reveal_);
        old_.reset();
    }

    void toggle(const std::string& group, bool open) {
        const int count = grid_.rows_->rowCount();
        const int x = scrollX(), y = scrollY();
        const auto vp = viewport();
        const auto motion = resolveTreeView(theme()).expand;
        int header = -1;
        if (window() && window()->isShown() && motionEnabled() && motion.ms > 0 && !isEditing()) {
            for (int r = firstVisibleRow(); r >= 0 && r < count && r <= lastVisibleRow(); ++r) {
                const auto& row = grid_.rows_->visible[r];
                if (row.index < 0 && row.group == group) { header = r; break; }
            }
        }
        const float from = old_ && group == group_ ? reveal_ : open ? 0.f : 1.f;
        stopSlide();
        ImageRef snapshot;
        const int top = header < 0 ? 0 : rowRect(header).bottom();
        const Rect strip(x, top, vp.w, y + vp.h - top);
        if (header >= 0 && !strip.isEmpty() && int64_t(strip.w) * strip.h <= 4194304) {
            Bitmap bitmap(strip.w, strip.h);
            if (bitmap.valid()) {
                DisplayList list;
                DisplayListCanvas recorder(list, {0, 0, strip.w, strip.h}, scaleFactor());
                recorder.translate(-strip.x, -strip.y);
                TableView::paintContent(recorder, strip);
                auto surface = Surface::fromBuffer(bitmap.mutablePixels(), strip.w, strip.h, strip.w, PixelFormat::BGRA8);
                Renderer renderer;
                renderer.render(surface, list);
                if (!renderStopRequested()) snapshot = bitmap.ref();
            }
        }
        if (open) grid_.rows_->collapsed.erase(group);
        else grid_.rows_->collapsed.insert(group);
        const auto life = guard();
        grid_.rebuild();
        if (!life.alive() || !snapshot || x != scrollX() || y != scrollY() || vp != viewport() ||
            header >= grid_.rows_->rowCount() || grid_.rows_->visible[header].group != group ||
            grid_.isExpanded(group) != open) return;
        const int rows = std::abs(count - grid_.rows_->rowCount());
        if (!rows) return;
        const int last = header + rows;
        offset_ = open ? rowRect(last).bottom() - top : 0;
        extent_ = open ? std::min(strip.h, offset_)
                       : static_cast<int>(std::min<int64_t>(strip.h, int64_t(rows) * rowHeight()));
        if (extent_ <= 0) return;
        strip_ = strip;
        group_ = group;
        old_ = std::move(snapshot);
        opening_ = open;
        reveal_ = from;
        anim::tween(&reveal_, from, open ? 1.f : 0.f, motion.ms, motion.ease)->attach(this)
            ->onFinished([this] { old_.reset(); })->start();
        update();
    }

    int revealed() const {
        return static_cast<int>(std::lround(std::clamp(reveal_, 0.f, 1.f) * extent_));
    }

    void paintContent(Canvas& c, const Rect& view) override {
        if (!old_ || isEditing()) return TableView::paintContent(c, view);
        const int h = revealed();
        const int split = strip_.y + h;
        c.save();
        c.clipRect({view.x, view.y, view.w, std::max(0, (opening_ ? split : strip_.y) - view.y)});
        TableView::paintContent(c, view);
        c.restore();
        // 展开时旧图保存下方兄弟，收起时旧图保存正在退场的子行。
        const int copy = opening_ ? strip_.h - h : h;
        if (copy > 0)
            c.drawImage(old_, {0, 0, strip_.w, copy}, {strip_.x, opening_ ? split : strip_.y, strip_.w, copy},
                        1.f, ImageQuality::Nearest);
        if (!opening_ && h < strip_.h) {
            c.save();
            c.clipRect({strip_.x, split, strip_.w, strip_.h - h});
            c.translate(0, h);
            TableView::paintContent(c, view);
            c.restore();
        }
    }

    void onScrollChanged() override { stopSlide(); TableView::onScrollChanged(); }
    void onViewportResized() override { stopSlide(); TableView::onViewportResized(); }
    void notifyStyleChanged() override { stopSlide(); TableView::notifyStyleChanged(); }
    bool mouseMoveEvent(MouseEvent& e) override {
        if (old_ && viewport().contains(e.pos()) && e.pos().y + scrollY() >= strip_.y) {
            e.accept();
            return true;
        }
        return TableView::mouseMoveEvent(e);
    }
    bool mousePressEvent(MouseEvent& e) override {
        if (!old_ || !viewport().contains(e.pos()) || e.pos().y + scrollY() < strip_.y)
            return TableView::mousePressEvent(e);
        const auto p = e.pos();
        const int h = revealed();
        const bool child = p.y + scrollY() < strip_.y + h;
        if (!opening_ && child) { e.accept(); return true; }
        if (!child) e.setLocalPos({p.x, p.y + offset_ - h});
        stopSlide();
        const bool result = TableView::mousePressEvent(e);
        e.setLocalPos(p);
        return result;
    }

    bool keyPressEvent(KeyEvent& e) override {
        if (!isEnabled() || isEditing()) return TableView::keyPressEvent(e);
        const int row = selectedRow(), key = e.key();
        if (e.modifiers() == ControlModifier && (key == 'Z' || key == 'Y')) {
            e.accept();
            if (key == 'Z') grid_.history_.undo();
            else grid_.history_.redo();
            return true;
        }
        if (!e.modifiers() && row >= 0 && row < grid_.rows_->rowCount()) {
            if (const auto* p = grid_.rows_->leaf(row)) {
                if (key == Key_Delete || key == Key_F2 || key == Key_Return) {
                    e.accept();
                    if (key == Key_Delete) grid_.resetProperty(p->id);
                    else grid_.editProperty(p->id);
                    return true;
                }
            } else if (key == Key_Left || key == Key_Right || key == Key_Return || key == Key_Space) {
                const auto group = grid_.rows_->visible[row].group;
                e.accept();
                grid_.setExpanded(group, key == Key_Right || (key != Key_Left && !grid_.isExpanded(group)));
                return true;
            }
        }
        return TableView::keyPressEvent(e);
    }
private:
    PropertyGrid& grid_;
    ImageRef old_;
    std::string group_;
    Rect strip_;
    float reveal_ = 0;
    int extent_ = 0, offset_ = 0;
    bool opening_ = false;
};

PropertyGrid::PropertyGrid(Widget* parent)
    : Widget(parent), rows_(std::make_unique<Rows>(*this)), table_(new View(*this)) {
    table_->setModel(rows_.get());
    table_->setColumnWidths({168, 200}); // TableView 在布局时统一换算逻辑像素。
    table_->setStretchLastSection(true);
    table_->setEditable(true);
    table_->editStarted.connect(guard(), [this](int, int) { table_->stopSlide(); });
    table_->setCellEditorProvider([this](int row, int) {
        const auto* p = rows_->leaf(row);
        return p ? editorFor(*p) : CellEditorFactory{};
    });
    table_->rowClicked.connect(guard(), [this](int row) {
        if (row < 0 || row >= rows_->rowCount() || rows_->leaf(row)) return;
        const auto path = rows_->visible[row].group;
        setExpanded(path, !isExpanded(path));
    });
    table_->editRejected.connect(guard(), [this](int row, int, const std::string& error) {
        const auto* p = rows_->leaf(row);
        rejected.emit(p ? p->id : std::string{}, error);
    });
    bindLanguage(*this, [this] {
        rows_->name = tr("property.name");
        rows_->value = tr("property.value");
        table_->setHeaderVisible(true);
        table_->update();
    });
}

PropertyGrid::~PropertyGrid() { table_->setModel(nullptr); }
Size PropertyGrid::sizeHint() const { return {dp(380), dp(300)}; }
void PropertyGrid::resizeEvent(const Size&) { table_->setGeometry(rect()); }
TableView& PropertyGrid::table() const { return *table_; }

void PropertyGrid::setObject(PropertyObject* object) {
    if (object == object_) return;
    table_->stopSlide();
    table_->cancelEdit();
    closing_.disconnect();
    structure_.disconnect();
    changed_.disconnect();
    object_ = object;
    rows_->collapsed.clear();
    if (object) {
        closing_ = object->closing.scopedConnect(guard(), [this] { setObject(nullptr); });
        structure_ = object->structureChanged.scopedConnect(guard(), [this] { rebuild(); });
        changed_ = object->valueChanged.scopedConnect(guard(), [this](const std::string& id, const std::string&) {
            table_->stopSlide();
            const int row = rowForProperty(id);
            if (row >= 0) rows_->cellChanged.emit(row, 1);
        });
    }
    table_->selectRow(-1);
    table_->setScrollOffset(0, 0);
    rows_->rebuild();
}

void PropertyGrid::rebuild() {
    table_->stopSlide();
    const auto id = currentProperty();
    const int row = table_->selectedRow();
    std::string group;
    if (id.empty() && row >= 0 && row < rows_->rowCount()) group = rows_->visible[row].group;
    rows_->rebuild();
    int desired = rowForProperty(id);
    if (!group.empty()) {
        for (int i = 0; i < rows_->rowCount(); ++i)
            if (!rows_->leaf(i) && rows_->visible[i].group == group) { desired = i; break; }
    }
    table_->selectRow(desired);
}

int PropertyGrid::rowForProperty(const std::string& id) const {
    const auto it = rows_->positions.find(id);
    return it == rows_->positions.end() ? -1 : it->second;
}

std::string PropertyGrid::currentProperty() const {
    const auto* p = rows_->leaf(table_->selectedRow());
    return p ? p->id : std::string{};
}

bool PropertyGrid::setExpanded(const std::string& group, bool expanded) {
    if (!rows_->groups.count(group)) return false;
    if (expanded == isExpanded(group)) return true;
    table_->toggle(group, expanded);
    return true;
}

bool PropertyGrid::isExpanded(const std::string& group) const {
    return rows_->groups.count(group) && !rows_->collapsed.count(group);
}

bool PropertyGrid::editProperty(const std::string& id) {
    const auto* p = object_ ? object_->property(id) : nullptr;
    if (!p || p->readOnly) {
        rejected.emit(id, tr(p ? "table.readOnly" : "property.missing"));
        return false;
    }
    return table_->beginEdit(rowForProperty(id), 1);
}

bool PropertyGrid::resetProperty(const std::string& id) {
    if (!isEnabled() || table_->isEditing()) return false;
    const auto* p = object_ ? object_->property(id) : nullptr;
    if (!p || p->readOnly) {
        rejected.emit(id, tr(p ? "table.readOnly" : "property.missing"));
        return false;
    }
    return change(id, p->defaultValue);
}

bool PropertyGrid::change(const std::string& id, std::string value) {
    auto* target = object_;
    const auto* p = target ? target->property(id) : nullptr;
    if (!p || p->readOnly || !isEnabled()) return false;
    const auto error = normalize(*p, value);
    if (!error.empty()) { rejected.emit(id, error); return false; }
    if (p->value == value) return true;
    auto action = [target, life = target->guard(), id, before = p->value,
                   after = std::move(value)](bool redo) -> UndoResult {
        if (life.expired()) return {UndoError::MissingTarget, 0, id};
        const auto* current = target->property(id);
        if (!current) return {UndoError::MissingTarget, 0, id};
        if (current->value != (redo ? before : after)) return {UndoError::Conflict, 0, id};
        if (!target->setValue(id, redo ? after : before)) return {UndoError::Rejected, 0, id};
        return {};
    };
    return static_cast<bool>(history_.execute({p->name, std::move(action)}));
}

} // namespace nui

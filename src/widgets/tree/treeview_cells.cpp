// NakedUI - TreeView 单元格浮层宿主
#include "nakedui/widgets/treeview.h"

#include "nakedui/widgets/lineedit.h"
#include "nakedui/core/window.h"

#include <algorithm>
#include <utility>

namespace nui {

namespace {

class CellEdit final : public LineEdit {
public:
    explicit CellEdit(TreeView* tree) : LineEdit(tree), tree_(tree) {
        setCornerRadius(0);
        setInnerPadding(2);
        setVisible(false);
        returnPressed.connect([this] { tree_->commitEdit(); });
    }

    bool keyPressEvent(KeyEvent& event) override {
        if (event.key() != Key_Escape) return LineEdit::keyPressEvent(event);
        event.accept();
        tree_->cancelEdit();
        return true;
    }

    void focusOutEvent() override {
        LineEdit::focusOutEvent();
        tree_->commitEdit();
    }

private:
    TreeView* tree_;
};

void detachIfMounted(TreeView& tree, Widget& widget) {
    if (widget.parent() != &tree) return;
    Window* w = tree.window();
    bool focused = false;
    for (const Widget* p = w ? w->focusWidget() : nullptr; p; p = p->parent()) {
        if (p == &widget) {
            focused = true;
            break;
        }
    }
    widget.setParent(nullptr);
    if (focused) tree.setFocus();
}

}   // namespace

void TreeView::setEditable(bool on) {
    if (editable_ == on) return;
    editable_ = on;
    if (!on) cancelEdit();
}

bool TreeView::editItem(int id, int col) {
    if (!editable_ || !isEnabled() || col < 0 || col >= columnCount() || isColumnHidden(col)) return false;
    if (rowOfId(id) < 0) return false;
    const CellKey key{id, col};
    if (editing_ == key && editor_->isVisible()) {
        editor_->setFocus();
        return true;
    }
    if (editing_.first != 0) commitEdit();

    const int row = rowOfId(id);
    if (row < 0 || col >= columnCount() || isColumnHidden(col)) return false;
    const Rect label = labelRect(geomOfRow(row, columnWidths(), viewport().w), id, col);
    if (label.isEmpty()) return false;
    ensureVisible(label);
    if (rowOfId(id) < 0) return false;
    setCurrentId(id);
    if (rowOfId(id) < 0) return false;

    if (!editor_) editor_ = std::make_unique<CellEdit>(this);
    editor_->setText(std::string(model_->cellText(id, col)));
    editor_->selectAll();
    editing_ = key;
    layoutCellWidgets();
    if (!editor_->isVisible()) {
        closeEditor(false);
        return false;
    }
    editor_->setFocusVisible(true);
    editor_->setFocus();
    return true;
}

void TreeView::closeEditor(bool restoreFocus) {
    if (editing_.first == 0) return;
    editing_ = {};
    if (restoreFocus && editor_->hasFocus()) setFocus();
    editor_->setVisible(false);
    layoutCellWidgets();
    update();
}

bool TreeView::commitEdit() {
    if (editing_.first == 0) return false;
    const auto [id, col] = editing_;
    const std::string value = editor_->text();
    closeEditor(true);
    if (!model_->retainsId(id) || col >= columnCount()) return false;
    if (usingDefaultModel()) owned_->setText(id, value, col);
    editCommitted.emit(id, col, value);
    return true;
}

void TreeView::cancelEdit() { closeEditor(true); }

void TreeView::setCellWidgetFactory(CellWidgetFactory factory, CellWidgetBinder binder) {
    clearFactoryWidgets();
    widgetFactory_ = std::move(factory);
    widgetBinder_ = std::move(binder);
    layoutCellWidgets();
    update();
}

Widget* TreeView::cellWidget(int id, int col) const {
    const CellKey key{id, col};
    const auto direct = explicitWidgets_.find(key);
    if (direct != explicitWidgets_.end() && direct->second->parent() == this) return direct->second.get();
    const auto factory = factoryWidgets_.find(key);
    return factory == factoryWidgets_.end() ? nullptr : factory->second.get();
}

void TreeView::setCellWidget(int id, int col, std::unique_ptr<Widget> widget) {
    if (!widget) {
        removeCellWidget(id, col);
        return;
    }
    if (!model_->retainsId(id) || col < 0 || col >= columnCount()) return;
    widget->setParent(nullptr);
    const CellKey key{id, col};
    factoryExclusions_.erase(key);
    explicitWidgets_.insert_or_assign(key, std::move(widget));
    layoutCellWidgets();
    update();
}

void TreeView::removeCellWidget(int id, int col) {
    const CellKey key{id, col};
    explicitWidgets_.erase(key);
    if (widgetFactory_ && model_->retainsId(id) && col >= 0 && col < columnCount()) factoryExclusions_.insert(key);
    if (auto item = factoryWidgets_.extract(key)) {
        recycleWidget(key, std::move(item.mapped()));
    }
    layoutCellWidgets();
    update();
}

void TreeView::clearFactoryWidgets() {
    factoryWidgets_.clear();
    factoryExclusions_.clear();
    widgetPool_.clear();
}

void TreeView::pruneCellWidgets() {
    std::erase_if(explicitWidgets_, [this](const auto& item) {
        return !model_->retainsId(item.first.first) || item.first.second >= columnCount();
    });
    std::erase_if(factoryExclusions_, [this](const CellKey& key) {
        return !model_->retainsId(key.first) || key.second >= columnCount();
    });
    if (editing_.first != 0 && !model_->retainsId(editing_.first)) cancelEdit();
}

void TreeView::refreshCellWidgets(int id) {
    if (layingOutWidgets_) return;
    for (auto it = factoryWidgets_.lower_bound({id, 0});
         it != factoryWidgets_.end() && it->first.first == id;) {
        const auto key = it->first;
        if (widgetBinder_ && widgetBinder_(*it->second, key.first, key.second)) {
            ++it;
        } else {
            auto retired = factoryWidgets_.extract(it++);
            recycleWidget(key, std::move(retired.mapped()));
        }
    }
    layoutCellWidgets();
}

void TreeView::recycleWidget(CellKey key, std::unique_ptr<Widget> widget) {
    detachIfMounted(*this, *widget);
    if (!widgetBinder_ || key.second >= columnCount()) return;
    auto& pool = widgetPool_[key.second];
    pool.push_back(std::move(widget));
}

std::unique_ptr<Widget> TreeView::acquireWidget(CellKey key) {
    if (widgetBinder_) {
        auto& pool = widgetPool_[key.second];
        for (auto it = pool.begin(); it != pool.end(); ++it) {
            if (!widgetBinder_(**it, key.first, key.second)) continue;
            auto widget = std::move(*it);
            pool.erase(it);
            return widget;
        }
    }
    return std::unique_ptr<Widget>(widgetFactory_(key.first, key.second));
}

void TreeView::layoutCellWidgets() {
    if (layingOutWidgets_ || (!widgetFactory_ && explicitWidgets_.empty() && editing_.first == 0)) return;
    layingOutWidgets_ = true;
    struct ResetFlag {
        bool& flag;
        ~ResetFlag() { flag = false; }
    } reset{layingOutWidgets_};

    if (editing_.first != 0 &&
        (rowOfId(editing_.first) < 0 || editing_.second >= columnCount() || isColumnHidden(editing_.second))) {
        cancelEdit();
    }
    const auto widths = columnWidths();
    const Rect view = contentViewport();
    const auto [first, end] = visibleRows(view);
    std::map<CellKey, Rect> visibleCells;
    Rect editorRect;
    for (int row = first; row < end; ++row) {
        const int id = idAtRow(row);
        const auto geom = geomOfRow(row, widths, view.w);
        for (size_t col = 0; col < widths.size(); ++col) {
            if (widths[col] <= 0) continue;
            const CellKey key{id, static_cast<int>(col)};
            const bool mount = explicitWidgets_.contains(key) || (widgetFactory_ && !factoryExclusions_.contains(key));
            if (key != editing_ && !mount) continue;
            const Rect label = labelRect(geom, id, key.second);
            if (label.intersected(view).isEmpty()) continue;
            if (key == editing_) editorRect = label;
            else visibleCells.emplace(key, label);
        }
    }

    for (auto it = factoryWidgets_.begin(); it != factoryWidgets_.end();) {
        if (visibleCells.contains(it->first) && !explicitWidgets_.contains(it->first)) {
            ++it;
        } else {
            const auto key = it->first;
            auto retired = factoryWidgets_.extract(it++);
            recycleWidget(key, std::move(retired.mapped()));
        }
    }
    for (auto& [key, widget] : explicitWidgets_) {
        if (!visibleCells.contains(key)) detachIfMounted(*this, *widget);
    }

    for (const auto& [key, geometry] : visibleCells) {
        Widget* widget = nullptr;
        if (const auto direct = explicitWidgets_.find(key); direct != explicitWidgets_.end()) {
            widget = direct->second.get();
        } else if (const auto active = factoryWidgets_.find(key); active != factoryWidgets_.end()) {
            widget = active->second.get();
        } else if (widgetFactory_) {
            auto instance = acquireWidget(key);
            if (instance) {
                widget = instance.get();
                factoryWidgets_.emplace(key, std::move(instance));
            }
        }
        if (!widget) continue;
        widget->setGeometry(geometry);
        widget->setParent(this);
        widget->setVisible(true);
    }

    // 工厂可以按行使用不同控件。池最多保留一屏的备用实例，防止沿滚动方向累积类型。
    for (auto& [col, pool] : widgetPool_) {
        const size_t limit = static_cast<size_t>(end - first + 1);
        if (col >= columnCount() || isColumnHidden(col)) pool.clear();
        else if (pool.size() > limit) pool.resize(limit);
    }

    if (editing_.first != 0) {
        if (!editorRect.isEmpty()) editor_->setGeometry(editorRect);
        editor_->setVisible(!editorRect.isEmpty());
    }
}

Widget* TreeView::hitTestContent(const Point& contentPos) const {
    return Widget::childAt(contentPos + childOffset());
}

}   // namespace nui

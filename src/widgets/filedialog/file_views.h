#pragma once
#include "file_preview.h"
#include "file_navigation.h"
#include "nakedui/core/layout.h"
#include "nakedui/graphics/canvas.h"
#include "nakedui/model/vector_tree_model.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/virtuallist.h"
#include "nakedui/data/file.h"

namespace nui::files {
class ViewHost final : public Widget {
public:
    explicit ViewHost(Widget* parent) : Widget(parent) {}
    Color backgroundColor() const override { return theme().windowBackground; }
    void resizeEvent(const Size& old) override {
        Widget::resizeEvent(old);
        for (auto* view : children()) view->setGeometry(rect());
    }
};

// Select the stem initially, while keeping the extension editable afterwards.
inline void selectBaseName(LineEdit& editor, bool directory) {
    const auto& text = editor.text();
    const auto dot = text.rfind('.');
    const bool suffix = !directory && dot != std::string::npos && dot > 0 && dot + 1 < text.size();
    editor.setReadOnlySuffix(suffix ? text.size() - dot : 0);
    editor.selectAll();
    editor.setReadOnlySuffix(0);
}

class TileEditor final : public LineEdit {
public:
    explicit TileEditor(Widget* parent) : LineEdit(parent) {
        setInnerPadding(2);
        returnPressed.connect([this] { finish(true); });
    }
    Signal<std::string> committed;
    bool keyPressEvent(KeyEvent& event) override {
        if (event.key() != Key_Escape) return LineEdit::keyPressEvent(event);
        finish(false);
        return true;
    }
    void focusOutEvent() override {
        LineEdit::focusOutEvent();
        finish(true);
    }
    void finish(bool accept) {
        if (!isVisible()) return;
        const bool restore = hasFocus();
        setVisible(false);
        if (restore) parent()->setFocus();
        if (accept) committed.emit(text());
    }
};

class FileTile final : public Button {
public:
    explicit FileTile(Widget* parent) : Button("", parent) {}
    int id = 0;
    int modifiers = 0;
    bool directory = false;
    FileImages* images = nullptr;
    std::string path;
    std::string name;
    Signal<int> opened;
    Signal<int, Point> contextRequested;
    Signal<int> renameClick;
    Signal<int, std::string> renamed;
    TileEditor* editor = nullptr;
    bool renameCandidate = false;
    bool singleSelection = false;
    Point down;

    Rect caption() const { return rect().adjusted(dp(5), dp(54), -dp(5), 0); }
    void editName() {
        if (!editor) {
            editor = new TileEditor(this);
            editor->committed.connect([this](const std::string& value) { renamed.emit(id, value); });
        }
        editor->setText(name);
        editor->setGeometry(caption());
        editor->setVisible(true);
        editor->setFocus();
        selectBaseName(*editor, directory);
    }
    void resizeEvent(const Size& old) override {
        Button::resizeEvent(old);
        if (editor) editor->setGeometry(caption());
    }
    bool mousePressEvent(MouseEvent& event) override {
        renameClick.emit(0);
        renameCandidate = false;
        if (event.button() == MouseButton::Right && id) {
            contextRequested.emit(id, event.globalPos());
            return true;
        }
        modifiers = event.modifiers();
        if (event.button() == MouseButton::Left) {
            setFocus();
            down = event.pos();
            renameCandidate = false;
            if (isPrimary() && singleSelection && !modifiers && caption().contains(down)) {
                FontSpec font;
                font.family = theme().fontFamily;
                font.pointSize = theme().fontNormal;
                const int textWidth = measureTextStandalone(name, font, scaleFactor()).w;
                renameCandidate = std::abs(down.x - width() / 2) <= textWidth / 2 + dp(3);
            }
        }
        return Button::mousePressEvent(event);
    }
    bool mouseMoveEvent(MouseEvent& event) override {
        if (std::abs(event.pos().x - down.x) > dp(4) || std::abs(event.pos().y - down.y) > dp(4))
            renameCandidate = false;
        return Button::mouseMoveEvent(event);
    }
    bool mouseReleaseEvent(MouseEvent& event) override {
        const bool rename = renameCandidate && caption().contains(event.pos());
        renameCandidate = false;
        const bool used = Button::mouseReleaseEvent(event);
        if (used && rename) renameClick.emit(id);
        return used;
    }

    bool mouseDoubleClickEvent(MouseEvent& event) override {
        if (event.button() != MouseButton::Left || !id) return false;
        renameClick.emit(0);
        renameCandidate = false;
        if (!event.modifiers()) opened.emit(id);
        return true;
    }

    bool keyPressEvent(KeyEvent& event) override {
        if (editor && editor->isVisible()) return false;
        renameClick.emit(0);
        modifiers = event.modifiers();
        if (event.modifiers() & AltModifier) return false;
        if (event.key() == Key_Return && id) {
            opened.emit(id);
            return true;
        }
        return Button::keyPressEvent(event);
    }

    void paint(Canvas& canvas) override {
        Button::paint(canvas);
        const bool drive = isDriveRoot(path);
        const int size = dp(drive ? 32 : 48);
        auto image = images->get(path, directory, true);
        if (image)
            fitImage(canvas, Rect(0, dp(5), width(), size), image);
        else {
            const auto glyph = iconGeometry(directory ? IconId::Folder : IconId::File, size, 1.5f);
            if (glyph) canvas.fillPath(glyph, Point((width() - size) / 2, dp(9)), theme().textPrimary);
        }
        FontSpec font;
        font.family = theme().fontFamily;
        font.pointSize = theme().fontNormal;
        canvas.setFont(font);
        if (editor && editor->isVisible()) return;
        if (drive) {
            const Color fg = isPrimary() ? theme().textOnAccent : theme().textPrimary;
            canvas.drawText(Rect(0, dp(35), width(), dp(20)), name, fg,
                            AlignHCenter | AlignVCenter | TextEllipsis);
            const auto* space = images->spaceFor(path);
            if (!space) return;
            paintUsage(canvas, Rect(dp(8), dp(56), width()-dp(16), dp(4)), *space, theme(), isPrimary());
            font.pointSize = std::max(8, theme().fontNormal - 2);
            canvas.setFont(font);
            canvas.drawText(Rect(dp(3),dp(61),width()-dp(6),dp(22)),
                            space->total ? capacityText(space->available) + " / " + capacityText(space->total)
                                         : "容量不可用", fg,
                            AlignHCenter | AlignVCenter | TextClip | TextEllipsis);
            return;
        }
        canvas.drawText(caption(), name, theme().textPrimary,
                        AlignHCenter | AlignVCenter | TextEllipsis);
    }
};

class FileGrid final : public VirtualList {
public:
    FileGrid(Widget* parent, FileImages& images) : VirtualList(parent), images_(images) {
                setRowHeight(dp(88));
        setItemFactory([this] {
            auto* row = new Widget(nullptr);
            row->setLayout(std::make_unique<Layout>(Layout::Horizontal, Margins(1), 5));
            return row;
        });
        setItemBinder([this](Widget* row, int index) {
            auto* layout = row->layout();
            const bool single = tree_ && tree_->selectedIds().size() == 1;
            while (layout->itemCount() < columns_) {
                auto* tile = new FileTile(row);
                tile->renameClick.connect([this](int id) { renameClick.emit(id); });
                tile->renamed.connect([this](int id, const std::string& value) { renamed.emit(id, value); });
                tile->clicked.connect([this, tile] { picked.emit(tile->id, tile->modifiers); });
                tile->opened.connect([this](int id) { opened.emit(id); });
                tile->contextRequested.connect([this](int id, Point pos) { contextRequested.emit(id, pos); });
                layout->addWidget(tile, 1);
            }
            for (int col = 0; col < layout->itemCount(); ++col) {
                auto* tile = static_cast<FileTile*>(layout->itemWidget(col));
                const int pos = index * columns_ + col;
                if (tile->editor && (col >= columns_ || pos >= static_cast<int>(ids_.size()) || tile->id != ids_[pos]))
                    tile->editor->finish(false);
                tile->setVisible(col < columns_ && pos < static_cast<int>(ids_.size()));
                if (!tile->isVisible()) continue;
                tile->id = ids_[static_cast<size_t>(pos)];
                tile->singleSelection = single;
                tile->directory = model_->nodeIcon(tile->id) == IconId::Folder;
                tile->images = &images_;
                tile->path = model_->data(tile->id);
                tile->name = file::fileName(tile->path);
                if (tile->name.empty() || virtualLocation(tile->path))
                    tile->name = std::string(model_->cellText(tile->id, 0));
                tile->setAccessibleLabel(tile->name);
                tile->setVariant(tree_->isSelected(tile->id) ? ButtonVariant::Primary : ButtonVariant::Ghost);
            }
        });
    }

    void sync(const VectorTreeModel* model, const TreeView* tree) {
        if (model_ != model && editing_) {
            editing_->finish(false);
            editing_ = nullptr;
        }
        model_ = model;
        tree_ = tree;
        ids_.clear();
        for (int row = 0; model && row < tree->visibleRowCount(); ++row) ids_.push_back(tree->idAtRow(row));
        reflow();
    }

    void editName(int id) {
        if (!tree_) return;
        const int index = tree_->rowOfId(id);
        if (index < 0) return;
        ensureVisible(index / columns_);
        for (auto* row : children()) {
            if (!row->isVisible() || !row->layout()) continue;
            auto* tile = static_cast<FileTile*>(row->layout()->itemWidget(index % columns_));
            if (tile && tile->isVisible() && tile->id == id) {
                tile->editName();
                editing_ = tile->editor;
                break;
            }
        }
    }

    int columns() const { return columns_; }
    Signal<int> renameClick;
    Signal<int, std::string> renamed;
    Signal<int, int> picked;
    Signal<int> opened;
    Signal<int, Point> contextRequested;

protected:
    bool mousePressEvent(MouseEvent& event) override {
        renameClick.emit(0);
        if (event.button() == MouseButton::Right) {
            contextRequested.emit(0, event.globalPos());
            return true;
        }
        if (ScrollView::mousePressEvent(event)) return true;
        if (event.button() == MouseButton::Left && viewport().contains(event.pos())) {
            setFocus();
            if (!event.modifiers()) picked.emit(0, 0);
            return true;
        }
        return false;
    }
    bool keyPressEvent(KeyEvent& e) override {
        if (e.modifiers() & AltModifier) return false;
        if (!tree_ || ids_.empty()) return false;
        int index = tree_->rowOfId(tree_->currentId());
        const int end = static_cast<int>(ids_.size()) - 1;
        switch (e.key()) {
        case Key_Left:
            --index;
            break;
        case Key_Right:
            ++index;
            break;
        case Key_Up:
            index -= columns_;
            break;
        case Key_Down:
            index += columns_;
            break;
        case Key_Home:
            index = 0;
            break;
        case Key_End:
            index = end;
            break;
        case Key_Return:
            if (index >= 0) opened.emit(tree_->currentId());
            return true;
        default:
            return VirtualList::keyPressEvent(e);
        }
        index = std::clamp(index, 0, end);
        setFocus();
        ensureVisible(index / columns_);
        picked.emit(ids_[index], e.modifiers());
        return true;
    }
    void onScrollChanged() override {
        renameClick.emit(0);
        if (editing_) editing_->finish(false);
        VirtualList::onScrollChanged();
    }
    void onViewportResized() override {
        VirtualList::onViewportResized();
        reflow();
    }

private:
    void reflow() {
        columns_ = std::max(1, viewport().w / std::max(1, dp(132)));
        setItemCount((static_cast<int>(ids_.size()) + columns_ - 1) / columns_);
        refreshRows(firstVisibleRow(), lastVisibleRow() - 1);
    }

    FileImages& images_;
    TileEditor* editing_ = nullptr;
    const VectorTreeModel* model_ = nullptr;
    const TreeView* tree_ = nullptr;
    std::vector<int> ids_;
    int columns_ = 1;
};

} // namespace nui::files

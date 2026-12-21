// NakedUI - TreeView 交互、菜单、提示与拖拽
#include "nakedui/widgets/treeview.h"

#include "nakedui/widgets/menu.h"
#include "nakedui/core/window.h"
#include "../motion_util.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace nui {

namespace {

char foldAscii(char ch) {
    return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch + ('a' - 'A')) : ch;
}

bool startsWithFolded(std::string_view value, std::string_view prefix) {
    return value.size() >= prefix.size() &&
           std::equal(prefix.begin(), prefix.end(), value.begin(),
                      [](char a, char b) { return foldAscii(a) == foldAscii(b); });
}

bool hasDescendantFocus(const TreeView* tree) {
    const Window* w = tree->window();
    if (!w) return false;
    const Widget* focus = w->focusWidget();
    for (const Widget* p = focus ? focus->parent() : nullptr; p; p = p->parent()) {
        if (p == tree) return true;
    }
    return false;
}

Rect menuAnchor(const Widget& widget, Point local) {
    const Rect wr = widget.windowRect();
    return Rect(wr.x + local.x, wr.y + local.y, 1, 1);
}

}   // namespace

void TreeView::openColumnMenu(const Point& local) {
    std::vector<MenuItem> items;
    for (int col = 0; col < columnCount(); ++col) {
        MenuItem item;
        item.id = col + 1;
        item.label = std::string(columnTitle(col));
        if (item.label.empty()) item.label = "列 " + std::to_string(col + 1);
        item.checked = !isColumnHidden(col);
        items.push_back(std::move(item));
    }
    if (auto* menu = Menu::popupAt(this, menuAnchor(*this, local), std::move(items))) {
        menu->triggered.connect([this](int id) { setColumnHidden(id - 1, !isColumnHidden(id - 1)); });
    }
}

void TreeView::openDefaultContextMenu(int id, int col, const Point& local) {
    enum { ExpandAll = 1, CollapseAll, Rename };
    std::vector<MenuItem> items{
        {"展开全部", ExpandAll, true, false, false, {}, false},
        {"折叠全部", CollapseAll, true, false, false, {}, false},
        {"重命名", Rename, editable_ && id != 0 && col >= 0, false, false, {}, false}
    };
    if (auto* menu = Menu::popupAt(this, menuAnchor(*this, local), std::move(items))) {
        menu->triggered.connect([this, id, col](int action) {
            if (action == ExpandAll) setAllExpanded(true);
            else if (action == CollapseAll) setAllExpanded(false);
            else if (action == Rename) editItem(id, col);
        });
    }
}

bool TreeView::childConsumesAt(const Point& local) const {
    const Widget* child = ScrollView::childAt(local);
    return child && child != this;
}

bool TreeView::mousePressEvent(MouseEvent& e) {
    const Point local = e.pos();
    if (ScrollView::mousePressEvent(e)) return true;
    if (childConsumesAt(local)) return false;
    const bool header = headerContains(local);
    if (!header && !viewport().contains(local)) return false;
    const auto widths = columnWidths();
    const Point content = treePoint(local);
    const int col = columnAtX(content.x, widths);
    const int row = header ? -1 : rowAtContentY(content.y);
    const int id = idAtRow(row);

    if (e.button() == MouseButton::Right) {
        e.accept();
        if (header) {
            openColumnMenu(local);
        } else {
            contextMenuRequested.emit(id, col, e.globalPos());
            if (defaultContextMenuEnabled_) openDefaultContextMenu(id, col, local);
        }
        return true;
    }
    if (e.button() != MouseButton::Left) return false;

    const int boundary = columnBoundaryAt(local);
    if (boundary >= 0) {
        resizedColumn_ = boundary;
        resizeStartX_ = local.x;
        resizeStartWidth_ = widths[static_cast<size_t>(boundary)];
        setCursor(CursorShape::SizeWE);
        e.accept();
        return true;
    }
    if (header) {
        headerPressColumn_ = col;
        update();
        e.accept();
        return true;
    }

    if (id != 0 && col == 0) {
        const auto geom = geomOfRow(row, widths, viewport().w);
        if (geom.chevron.contains(content) && model_->hasChildren(id)) {
            pressPartId_ = lastPressPartId_ = id;
            pressPartKind_ = lastPressPartKind_ = 1;
            detail::animateTo01(this, pressPart01_, 1.f, style().hover);
            update();
            e.accept();
            setExpanded(id, !isExpanded(id));
            return true;
        }
        if (geom.check.contains(content)) {
            pressPartId_ = lastPressPartId_ = id;
            pressPartKind_ = lastPressPartKind_ = 2;
            detail::animateTo01(this, pressPart01_, 1.f, style().hover);
            update();
            e.accept();
            toggleCheck(id);
            return true;
        }
    }
    if (rubberBandEnabled_ && selectionMode_ != SelectionMode::Single &&
        (id == 0 || col < 0 || (e.modifiers() & AltModifier) != 0)) {
        beginRubberBand(local, (e.modifiers() & ControlModifier) != 0);
        e.accept();
        return true;
    }
    if (id == 0) return false;

    e.accept();
    selectRow(row, e.modifiers(), true);
    if (dragDropEnabled_ && col == 0 && contains(id)) {
        dragId_ = id;
        dragStart_ = local;
    }
    if (col >= 0 && contains(id)) {
        currentColumn_ = col;
        cellClicked.emit(id, col);
    }
    return true;
}

bool TreeView::mouseDoubleClickEvent(MouseEvent& e) {
    if (e.button() != MouseButton::Left || childConsumesAt(e.pos())) return false;
    const Point local = e.pos();
    const int boundary = columnBoundaryAt(local);
    if (boundary >= 0) {
        resizedColumn_ = -1;
        resizeColumnToContents(boundary);
        e.accept();
        return true;
    }
    if (!viewport().contains(local)) return false;

    const auto widths = columnWidths();
    const Point content = treePoint(local);
    const int row = rowAtContentY(content.y);
    const int col = columnAtX(content.x, widths);
    const int id = idAtRow(row);
    e.accept();
    if (!id) {
        setAllExpanded(false);
        return true;
    }
    if (col == 0) {
        const auto geom = geomOfRow(row, widths, viewport().w);
        // 快速连点时，系统把第 2、4…次点击合成 WM_LBUTTONDBLCLK，不再发按下消息。
        // 这里必须补上单击语义，否则勾选框/箭头就是「隔一次才响应」。
        if (geom.check.contains(content)) {
            toggleCheck(id);
            return true;
        }
        if (geom.chevron.contains(content) && model_->hasChildren(id)) {
            setExpanded(id, !isExpanded(id));
            return true;
        }
    }
    if (col < 0) return true;
    currentColumn_ = col;
    if (current_ != id) selectRow(row, e.modifiers(), false);
    if (!contains(id)) return true;
    cellDoubleClicked.emit(id, col);
    if (col == 0 && contains(id)) nodeDoubleClicked.emit(id);
    if (!contains(id) || editItem(id, col)) return true;
    if (col == 0) {
        if (model_->hasChildren(id)) setExpanded(id, !isExpanded(id));
        else activated.emit(id);
    }
    return true;
}

bool TreeView::mouseMoveEvent(MouseEvent& e) {
    if (ScrollView::mouseMoveEvent(e)) return true;
    if (resizedColumn_ >= 0) {
        const int px = resizeStartWidth_ + e.pos().x - resizeStartX_;
        const int logical = static_cast<int>(std::lround(static_cast<float>(px) / std::max(0.01f, scaleFactor())));
        setColumnWidth(resizedColumn_, std::max(24, logical));
        e.accept();
        return true;
    }
    if (dragId_ != 0 && (e.buttons() & LeftButton)) {
        updateDrag(e.pos());
        e.accept();
        return true;
    }
    if (rubberBandActive_ && (e.buttons() & LeftButton)) {
        updateRubberBand(e.pos());
        e.accept();
        return true;
    }
    updatePointer(e.pos());
    return hoverRow_ >= 0;
}

bool TreeView::mouseReleaseEvent(MouseEvent& e) {
    if (ScrollView::mouseReleaseEvent(e)) return true;
    if (e.button() != MouseButton::Left) return false;
    if (pressPartId_ != 0 || pressPart01_ > 0.001f) {
        pressPartId_ = 0;
        pressPartKind_ = 0;
        detail::animate01(this, pressPart01_, false, style().hover);
        update();
        e.accept();
        return true;
    }
    if (resizedColumn_ >= 0) {
        resizedColumn_ = -1;
        updatePointer(e.pos());
    } else if (headerPressColumn_ >= 0) {
        const int col = std::exchange(headerPressColumn_, -1);
        update();
        if (sortingEnabled_ && headerContains(e.pos()) &&
            columnAtX(e.pos().x + scrollX(), columnWidths()) == col) {
            ordered_.sortByColumn(col, ordered_.sortColumn() != col || !ordered_.ascending());
        }
    } else if (dragId_ != 0) {
        const int id = dragId_;
        const auto target = draggingNode_ ? dropTargetAt(e.pos(), id) : std::nullopt;
        resetDrag();
        if (target) moveNode(id, target->parent, target->index);
    } else if (rubberBandActive_) {
        updateRubberBand(e.pos());
        rubberBandActive_ = false;
        rubberBaseSelection_.clear();
        rubberRect_ = {};
        update();
    } else {
        return false;
    }
    e.accept();
    return true;
}

void TreeView::observePointerMove(const Point& local) {
    ScrollView::observePointerMove(local);
    updatePointer(local);
}

void TreeView::updatePointer(const Point& local) {
    if (resizedColumn_ >= 0 || draggingNode_ || rubberBandActive_) return;
    const Point content = treePoint(local);
    const int row = viewport().contains(local) ? rowAtContentY(content.y) : -1;
    if (row != hoverRow_) {
        hoverRow_ = row;
        rowHover_.move(this, idAtRow(row), style().hover);
        update();
    }
    auto setPartHover = [this](int id, int kind) {
        if (id == hoverPartId_ && kind == hoverPartKind_) return;
        hoverPartId_ = id;
        hoverPartKind_ = kind;
        if (id != 0) {
            lastHoverPartId_ = id;
            lastHoverPartKind_ = kind;
            detail::fadeIn01(this, hoverPart01_, style().hover);
        } else {
            detail::animate01(this, hoverPart01_, false, style().hover);
        }
        update();
    };
    if (columnBoundaryAt(local) >= 0) setCursor(CursorShape::SizeWE);
    else setCursor(CursorShape::Arrow);

    const int id = idAtRow(row);
    if (id == 0 || childConsumesAt(local)) {
        setPartHover(0, 0);
        clearCellToolTip();
        return;
    }
    const auto widths = columnWidths();
    const int col = columnAtX(content.x, widths);
    {
        int pid = 0;
        int pkind = 0;
        if (col == 0) {
            const auto geom = geomOfRow(row, widths, viewport().w);
            if (geom.check.contains(content)) {
                pid = id;
                pkind = 2;
            } else if (geom.chevron.contains(content) && model_->hasChildren(id)) {
                pid = id;
                pkind = 1;
            }
        }
        setPartHover(pid, pkind);
    }
    if (col < 0 || decorators_.contains(col)) {
        clearCellToolTip();
        return;
    }
    const Rect label = labelRect(geomOfRow(row, widths, viewport().w), id, col);
    if (!label.contains(content)) {
        clearCellToolTip();
        return;
    }
    const std::string text(model_->cellText(id, col));
    const auto font = model_->cellFont(id, col);
    if (text.empty() || measureTextStandalone(text, font ? *font : defaultFont(), scaleFactor()).w <= label.w) {
        clearCellToolTip();
        return;
    }
    if (cellToolTip_ == text && toolTip() == text) return;
    if (cellToolTip_.empty() || toolTip() != cellToolTip_) staticToolTip_ = toolTip();
    cellToolTip_ = text;
    setToolTip(text);
    if (Window* w = window()) w->refreshToolTip();
}

void TreeView::clearCellToolTip() {
    if (cellToolTip_.empty()) return;
    if (toolTip() == cellToolTip_) setToolTip(std::move(staticToolTip_));
    cellToolTip_.clear();
    staticToolTip_.clear();
    if (Window* w = window()) w->refreshToolTip();
}

void TreeView::leaveEvent() {
    ScrollView::leaveEvent();
    clearCellToolTip();
    if (resizedColumn_ < 0 && !draggingNode_) setCursor(CursorShape::Arrow);
    if (hoverRow_ != -1) {
        hoverRow_ = -1;
        rowHover_.move(this, 0, style().hover);
        update();
    }
    if (hoverPartId_ != 0 || hoverPart01_ > 0.001f) {
        hoverPartId_ = 0;
        hoverPartKind_ = 0;
        detail::animate01(this, hoverPart01_, false, style().hover);
        update();
    }
}

Rect TreeView::partGlowRect(int id, int kind) const {
    if (id == 0 || (kind != 1 && kind != 2)) return Rect();
    const auto it = rowIndex_.find(id);
    if (it == rowIndex_.end() || it->second < 0) return Rect();
    const int row = it->second;
    const auto geom = geomOfRow(row, columnWidths(), viewport().w);
    Rect r = kind == 1 ? geom.chevron : geom.check;
    if (r.isEmpty()) return Rect();
    const Point off = childOffset();
    return r.translated(off.x, off.y);
}

bool TreeView::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled()) return false;
    const Color glow = theme().focusRing;
    if (glow.a <= 0) return false;
    struct Cand {
        bool ok = false;
        Rect rect;
        int kind = 0;
        float strength = 0.f;
    };
    auto cand = [&](int id, int kind, float strength) -> Cand {
        Cand c;
        // 展开/折叠箭头只保留 hover/按下视觉反馈，不再绘制顶层光晕。
        if (kind != 2 || strength <= 0.001f) return c;
        Rect r = partGlowRect(id, kind);
        if (r.isEmpty() || r.intersected(rect()).isEmpty()) return c;
        c.ok = true;
        c.rect = r;
        c.kind = kind;
        c.strength = std::min(strength, 0.95f);
        return c;
    };
    const int activePid = pressPartId_ != 0 ? pressPartId_ : lastPressPartId_;
    const int activePkind = pressPartId_ != 0 ? pressPartKind_ : lastPressPartKind_;
    Cand press = cand(activePid, activePkind, pressPart01_ * 0.85f);
    const int activeHid = hoverPartId_ != 0 ? hoverPartId_ : lastHoverPartId_;
    const int activeHkind = hoverPartId_ != 0 ? hoverPartKind_ : lastHoverPartKind_;
    Cand hover = cand(activeHid, activeHkind, hoverPart01_ * 0.45f);
    Cand best = press;
    if (hover.ok && hover.strength > 0.001f &&
        (!best.ok || hover.strength > best.strength || hover.rect == best.rect)) {
        if (best.ok && hover.rect == best.rect) hover.strength = std::max(hover.strength, best.strength);
        best = hover;
    }
    if (!best.ok || best.strength <= 0.001f) return false;
    out.rect = best.rect;
    if (best.kind == 1) {
        const float sc = std::max(0.01f, scaleFactor());
        out.radius = std::max(1, static_cast<int>(std::lround(static_cast<float>(best.rect.w) * 0.5f / sc)));
    } else {
        out.radius = resolveCheck(theme()).radius;
    }
    out.color = glow;
    out.strength = best.strength;
    return true;
}

void TreeView::focusOutEvent() {
    typeAhead_.clear();
    resetDrag();
    resizedColumn_ = headerPressColumn_ = -1;
    if (rubberBandActive_) {
        rubberBandActive_ = false;
        rubberBaseSelection_.clear();
        rubberRect_ = {};
    }
    update();
}

void TreeView::expandSiblings(int id) {
    if (id == 0) return;
    const int parent = parentOf(id);
    std::vector<int> siblings;
    for (int i = 0, count = childCount(parent); i < count; ++i) siblings.push_back(childIdAt(parent, i));
    for (int sibling : siblings) setExpanded(sibling, true);
}

bool TreeView::keyPressEvent(KeyEvent& e) {
    if (e.key() == Key_Escape && (dragId_ != 0 || rubberBandActive_ || hasDescendantFocus(this))) {
        if (editing_.first) cancelEdit();
        resetDrag();
        setRubberBandSelectionEnabled(rubberBandEnabled_);
        setFocus();
        e.accept();
        return true;
    }
    if (rows_.empty() || hasDescendantFocus(this)) return false;
    if (undoEnabled_ && isEnabled() && e.modifiers() == ControlModifier &&
        ((e.key() == 'Z' && history_.canUndo()) || (e.key() == 'Y' && history_.canRedo()))) {
        e.accept();
        if (e.key() == 'Z') history_.undo();
        else history_.redo();
        return true;
    }
    const int id = current_;
    const int modifiers = e.modifiers();
    switch (e.key()) {
    case Key_Down:
        moveCurrent(1, modifiers);
        break;
    case Key_Up:
        moveCurrent(-1, modifiers);
        break;
    case Key_PageDown:
    case Key_PageUp: {
        const int dir = e.key() == Key_PageDown ? 1 : -1;
        const int row = rowOfId(id);
        if (row < 0) {
            selectRow(dir > 0 ? 0 : visibleRowCount() - 1, modifiers, false);
            break;
        }
        const int y = std::clamp(rowTop(row) + dir * viewport().h, 0, rowTop(visibleRowCount()) - 1);
        int target = rowAtContentY(y);
        if (target == row) target = std::clamp(row + dir, 0, visibleRowCount() - 1);
        selectRow(target, modifiers, false);
        break;
    }
    case Key_Home:
        selectRow(0, modifiers, false);
        break;
    case Key_End:
        selectRow(visibleRowCount() - 1, modifiers, false);
        break;
    case Key_Left:
        if (id == 0) return false;
        if (isExpanded(id)) setExpanded(id, false);
        else if (const int row = rowOfId(parentOf(id)); row >= 0) selectRow(row, modifiers, false);
        break;
    case Key_Right:
        if (id == 0) return false;
        if (!isExpanded(id)) setExpanded(id, true);
        else if (const int row = rowOfId(childIdAt(id, 0)); row >= 0) selectRow(row, modifiers, false);
        break;
    case Key_Space:
        if (model_->checkable(id) && (modifiers & ControlModifier) == 0) toggleCheck(id);
        else if (selectionMode_ != SelectionMode::Single) setIdSelected(id, !isSelected(id));
        break;
    case Key_Return:
        if (id != 0) activated.emit(id);
        break;
    case Key_F2: {
        int col = std::clamp(currentColumn_, 0, std::max(0, columnCount() - 1));
        if (isColumnHidden(col)) {
            for (col = 0; col < columnCount() && isColumnHidden(col); ++col) {}
        }
        if (!editItem(id, col)) return false;
        break;
    }
    case 'A':
        if ((modifiers & ControlModifier) == 0 || selectionMode_ == SelectionMode::Single) return false;
        {
            std::set<int> selection;
            for (const Row& row : rows_) selection.insert(row.id);
            setSelection(id, std::move(selection), false);
        }
        break;
    case 0x6A:  // VK_MULTIPLY
        expandSiblings(id);
        break;
    case 0x6B:  // VK_ADD
        setExpanded(id, true);
        break;
    case 0x6D:  // VK_SUBTRACT
        setExpanded(id, false);
        break;
    default:
        return e.text().empty() ? false : charInputEvent(e);
    }
    e.accept();
    return true;
}

bool TreeView::charInputEvent(KeyEvent& e) {
    const auto& text = e.text();
    if (current_ != 0 && text == "*") expandSiblings(current_);
    else if (current_ != 0 && text == "+") setExpanded(current_, true);
    else if (current_ != 0 && text == "-") setExpanded(current_, false);
    else if (!handleTypeAhead(text)) return false;
    e.accept();
    return true;
}

bool TreeView::handleTypeAhead(std::string_view text) {
    const int count = visibleRowCount();
    if (count == 0 || text.empty() || static_cast<unsigned char>(text.front()) < 32 ||
        (text.size() == 1 && static_cast<unsigned char>(text.front()) == 127)) return false;
    const auto now = std::chrono::steady_clock::now();
    if (now - lastTyped_ > std::chrono::milliseconds(500)) typeAhead_.clear();
    lastTyped_ = now;
    if (text == " " && typeAhead_.empty()) return false;
    const bool cycle = typeAhead_.size() == text.size() && startsWithFolded(typeAhead_, text);
    const bool continued = !typeAhead_.empty() && !cycle;
    if (!cycle) typeAhead_.append(text);
    const int row = rowOfId(current_);
    const int start = continued && row >= 0 ? row : row + 1;
    for (int i = 0; i < count; ++i) {
        const int candidate = (start + i) % count;
        if (startsWithFolded(model_->cellText(idAtRow(candidate), 0), typeAhead_)) {
            selectRow(candidate, 0, false);
            break;
        }
    }
    return true;
}

void TreeView::setDragDropEnabled(bool on) {
    dragDropEnabled_ = on;
    if (!on) resetDrag();
}

void TreeView::setDropValidator(DropValidator validator) { dropValidator_ = std::move(validator); }

bool TreeView::canDrop(int id, int parent, int index) const {
    return model_->canMoveNode(id, parent, index) && (!dropValidator_ || dropValidator_(id, parent, index));
}

void TreeView::setUndoEnabled(bool on) {
    if (undoEnabled_ == on) return;
    undoEnabled_ = on;
    history_.clear();
}

bool TreeView::moveNode(int id, int parentId, int index) {
    if (!canDrop(id, parentId, index) || history_.isBusy()) return false;
    const int oldParent = parentOf(id), oldIndex = model_->indexOf(id);
    const auto life = guard();
    const auto* root = historyRoot_;
    if (!model_->moveNode(id, parentId, index)) return false;
    if (life.expired() || root != historyRoot_) return true;
    if (undoEnabled_ && (oldParent != parentId || oldIndex != index)) {
        history_.pushExecuted({"move-node", [this, life, root, id, oldParent, oldIndex, parentId, index](bool redo) -> UndoResult {
            const int expected = redo ? oldParent : parentId, target = redo ? parentId : oldParent;
            const int from = redo ? oldIndex : index, to = redo ? index : oldIndex;
            const auto record = static_cast<std::uint64_t>(id);
            if (life.expired() || root != historyRoot_ || !model_->retainsId(id) ||
                (target && !model_->retainsId(target))) return {UndoError::MissingTarget, record};
            if (!contains(id) || parentOf(id) != expected || model_->indexOf(id) != from)
                return {UndoError::Conflict, record};
            if (!canDrop(id, target, to) || !model_->moveNode(id, target, to))
                return {UndoError::Rejected, record};
            if (life.alive()) nodeMoved.emit(id, target, to);
            return {};
        }});
    }
    if (life.alive()) nodeMoved.emit(id, parentId, index);
    return true;
}

std::optional<TreeView::DropTarget> TreeView::dropTargetAt(const Point& local, int id) const {
    if (!viewport().contains(local) || !contains(id)) return {};
    const int y = treePoint(local).y;
    const int row = rowAtContentY(y);
    DropTarget target;
    target.row = row;
    if (row < 0) {
        target.index = childCount(0);
    } else {
        const int over = idAtRow(row);
        const int pos = y - rowTop(row);
        const int rowHeight = rowHeightAt(row);
        const int edge = std::min(dp(8), std::max(1, rowHeight / 4));
        target.onRow = pos >= edge && pos < rowHeight - edge;
        target.after = pos >= rowHeight - edge;
        target.parent = target.onRow ? over : parentOf(over);
        target.index = target.onRow ? childCount(over) : model_->indexOf(over) + (target.after ? 1 : 0);
    }
    if (parentOf(id) == target.parent && model_->indexOf(id) < target.index) --target.index;
    return canDrop(id, target.parent, target.index) ? std::optional<DropTarget>(target) : std::nullopt;
}

void TreeView::updateDrag(const Point& local) {
    if (!draggingNode_) {
        const Point delta = local - dragStart_;
        if (std::max(std::abs(delta.x), std::abs(delta.y)) < dp(5)) return;
        draggingNode_ = true;
        clearCellToolTip();
    }
    const Rect vp = viewport();
    if (local.x >= vp.x && local.x < vp.right()) {
        const int edge = std::min(dp(18), vp.h / 4);
        if (local.y < vp.y + edge) scrollBy(0, -dp(12));
        else if (local.y >= vp.bottom() - edge) scrollBy(0, dp(12));
    }
    dropTarget_ = dropTargetAt(local, dragId_);
    setCursor(dropTarget_ ? CursorShape::SizeAll : CursorShape::Arrow);
    update();
}

void TreeView::resetDrag() {
    if (dragId_ == 0 && !draggingNode_ && !dropTarget_) return;
    dragId_ = 0;
    draggingNode_ = false;
    dropTarget_.reset();
    setCursor(CursorShape::Arrow);
    update();
}

void TreeView::setRubberBandSelectionEnabled(bool on) {
    rubberBandEnabled_ = on;
    if (!rubberBandActive_) return;
    rubberBandActive_ = false;
    rubberBaseSelection_.clear();
    rubberRect_ = {};
    update();
}

void TreeView::beginRubberBand(const Point& local, bool additive) {
    rubberBandActive_ = true;
    rubberStart_ = treePoint(local);
    rubberRect_ = {};
    rubberBaseSelection_ = additive ? selected_ : std::set<int>{};
    clearCellToolTip();
}

void TreeView::updateRubberBand(const Point& local) {
    const Rect vp = viewport();
    if (local.y < vp.y) scrollBy(0, -dp(12));
    else if (local.y >= vp.bottom()) scrollBy(0, dp(12));
    const Point point = treePoint(local);
    const Rect region = Rect::fromLTRB(std::min(point.x, rubberStart_.x), std::min(point.y, rubberStart_.y),
                                       std::max(point.x, rubberStart_.x) + 1, std::max(point.y, rubberStart_.y) + 1);
    rubberRect_ = region.intersected(Rect(0, 0, std::max(vp.w, contentSize().w), contentSize().h));
    auto selection = rubberBaseSelection_;
    const auto [first, end] = visibleRows(rubberRect_);
    for (int row = first; row < end; ++row) selection.insert(idAtRow(row));
    setSelection(current_, std::move(selection), false);
    update();
}

}   // namespace nui

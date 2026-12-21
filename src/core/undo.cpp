#include "nakedui/core/undo.h"
#include "nakedui/core/command.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/plaintextedit.h"
#include <algorithm>
#include <utility>

namespace nui {
UndoCommand UndoCommand::combine(std::string label, std::vector<UndoCommand> steps) {
    if (steps.empty() || std::any_of(steps.begin(), steps.end(), [](const auto& s) { return !s.apply; }))
        return {};
    return {std::move(label), [steps = std::move(steps)](bool redo) {
        const auto at = [&](size_t i) -> const UndoCommand& {
            return steps[redo ? i : steps.size() - 1 - i];
        };
        for (size_t i = 0; i < steps.size(); ++i) {
            auto result = at(i).apply(redo);
            if (result) continue;
            while (i != 0) {
                if (!at(--i).apply(!redo)) result.error = UndoError::RollbackFailed;
            }
            return result;
        }
        return UndoResult{};
    }};
}

void UndoStack::trim() {
    // 保留与当前位置相邻的连续区间，不能跳过重做所依赖的中间步骤。
    const int front = std::min(cursor_, std::max(0, count() - limit_));
    items_.erase(items_.begin(), items_.begin() + front);
    cursor_ -= front;
    if (count() > limit_) items_.resize(limit_);
}

void UndoStack::setLimit(int limit) {
    limit_ = std::max(0, limit);
    if (busy_) return;
    trim();
    changed.emit();
}

void UndoStack::clear() {
    if (busy_) { clearPending_ = true; return; }
    if (items_.empty()) return;
    items_.clear();
    cursor_ = 0;
    changed.emit();
}

void UndoStack::append(std::shared_ptr<UndoCommand> command) {
    items_.resize(cursor_);
    items_.push_back(std::move(command));
    ++cursor_;
    trim();
}

bool UndoStack::pushExecuted(UndoCommand command) {
    if (busy_ || !command.apply) return false;
    append(std::make_shared<UndoCommand>(std::move(command)));
    changed.emit();
    return true;
}

UndoResult UndoStack::execute(UndoCommand command) {
    if (!command.apply) return {UndoError::Rejected};
    return run(std::make_shared<UndoCommand>(std::move(command)), true, true);
}

UndoResult UndoStack::step(bool redo) {
    if (busy_) return {UndoError::Busy};
    if (!(redo ? canRedo() : canUndo())) return {UndoError::Empty};
    return run(items_[redo ? cursor_ : cursor_ - 1], redo, false);
}

UndoResult UndoStack::run(std::shared_ptr<UndoCommand> command, bool redo, bool inserting) {
    if (busy_) return {UndoError::Busy};
    const auto life = guard();
    busy_ = true;
    UndoResult result;
    try {
        result = command->apply(redo);
    } catch (...) {
        if (life.alive()) {
            busy_ = false;
            clearPending_ = false;
            clear();
        }
        throw;
    }
    if (life.expired()) return result;
    busy_ = false;
    if (std::exchange(clearPending_, false) || result.error == UndoError::MissingTarget ||
        result.error == UndoError::RollbackFailed) {
        items_.clear();
        cursor_ = 0;
    } else if (result) {
        if (inserting) append(std::move(command));
        else cursor_ += redo ? 1 : -1;
    }
    trim();
    if (!result) failed.emit(result);
    if (life.alive()) changed.emit();
    return result;
}

std::string UndoStack::undoText() const { return canUndo() ? items_[cursor_ - 1]->label : std::string{}; }
std::string UndoStack::redoText() const { return canRedo() ? items_[cursor_]->label : std::string{}; }

void UndoGroup::setActiveStack(UndoStack* stack) {
    changedConn_.disconnect();
    closedConn_.disconnect();
    target_ = stack ? stack->guard() : Guard{};
    if (stack) {
        can_ = [stack](bool redo) { return redo ? stack->canRedo() : stack->canUndo(); };
        apply_ = [stack](bool redo) { return redo ? stack->redo() : stack->undo(); };
        changedConn_ = stack->changed.scopedConnect(guard(), [this] { refresh(); });
        closedConn_ = stack->closing.scopedConnect(guard(), [this] { setActiveStack(nullptr); });
    }
    refresh();
}

template<class T> void UndoGroup::activateEditor(T* editor) {
    if (!editor) { setActiveStack(nullptr); return; }
    target_ = editor->guard();
    can_ = [editor](bool redo) {
        return editor->isEnabled() && !editor->isReadOnly() && (redo ? editor->canRedo() : editor->canUndo());
    };
    apply_ = [editor](bool redo) {
        if (redo) editor->redo();
        else editor->undo();
        return UndoResult{};
    };
    changedConn_ = editor->textChanged.scopedConnect(guard(), [this](const std::string&) { refresh(); });
    closedConn_ = editor->destroyed.scopedConnect(guard(), [this] { setActiveStack(nullptr); });
    refresh();
}

void UndoGroup::setActiveEditor(LineEdit* editor) { activateEditor(editor); }
void UndoGroup::setActiveEditor(PlainTextEdit* editor) { activateEditor(editor); }

void UndoGroup::bindActions(CommandRegistry& commands, int undoId, int redoId) {
    registry_ = &commands;
    registryLife_ = commands.guard();
    undoId_ = undoId;
    redoId_ = redoId;
    triggerConn_ = commands.triggered.scopedConnect(guard(), [this](int id) {
        if (id == undoId_) undo();
        else if (id == redoId_) redo();
    });
    refresh();
}

UndoResult UndoGroup::apply(bool redo) {
    if (!can(redo)) return {UndoError::Empty};
    const auto call = apply_;
    return call(redo);
}

void UndoGroup::refresh() {
    const auto life = guard();
    if (registryLife_.alive()) {
        auto batch = registry_->batch();
        registry_->setEnabled(undoId_, canUndo());
        registry_->setEnabled(redoId_, canRedo());
    }
    if (life.alive()) changed.emit();
}
} // namespace nui

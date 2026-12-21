#pragma once
#include "nakedui/core/signal.h"
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace nui {
class LineEdit;
class PlainTextEdit;
class CommandRegistry;

enum class UndoError { None, Empty, Busy, MissingTarget, Conflict, Rejected, RollbackFailed };
struct UndoResult {
    UndoError error = UndoError::None;
    std::uint64_t record = 0;
    std::string column{};
    explicit operator bool() const { return error == UndoError::None; }
};

// redo=true 正向执行，false 反向执行。失败时命令负责恢复现场，不能恢复则报告 RollbackFailed。
struct UndoCommand {
    std::string label;
    std::function<UndoResult(bool redo)> apply;
    static UndoCommand combine(std::string label, std::vector<UndoCommand> steps);
};

class UndoStack : public Trackable {
public:
    ~UndoStack() override { closing.emit(); }
    UndoResult execute(UndoCommand command);
    // 用于模型已完成写入的事件。拒写、空操作不要记入历史。
    bool pushExecuted(UndoCommand command);
    UndoResult undo() { return step(false); }
    UndoResult redo() { return step(true); }
    bool canUndo() const { return cursor_ > 0 && !busy_; }
    bool canRedo() const { return cursor_ < count() && !busy_; }
    bool isBusy() const { return busy_; }
    int count() const { return static_cast<int>(items_.size()); }
    int index() const { return cursor_; }
    int limit() const { return limit_; }
    void setLimit(int limit);
    void clear();
    std::string undoText() const;
    std::string redoText() const;
    Signal<> changed;
    Signal<> closing;
    Signal<UndoResult> failed;
private:
    UndoResult step(bool redo);
    UndoResult run(std::shared_ptr<UndoCommand> command, bool redo, bool inserting);
    void append(std::shared_ptr<UndoCommand> command);
    void trim();
    std::vector<std::shared_ptr<UndoCommand>> items_;
    int cursor_ = 0, limit_ = 100;
    bool busy_ = false, clearPending_ = false;
};

// 不复制文本历史，直接路由至当前文本编辑器或当前文档的栈。
class UndoGroup : public Trackable {
public:
    void setActiveStack(UndoStack* stack);
    void setActiveEditor(LineEdit* editor);
    void setActiveEditor(PlainTextEdit* editor);
    void bindActions(CommandRegistry& commands, int undoId, int redoId);
    bool canUndo() const { return can(false); }
    bool canRedo() const { return can(true); }
    UndoResult undo() { return apply(false); }
    UndoResult redo() { return apply(true); }
    void refresh();
    Signal<> changed;
private:
    template<class T> void activateEditor(T* editor);
    bool can(bool redo) const { return target_.alive() && can_(redo); }
    UndoResult apply(bool redo);
    Guard target_, registryLife_;
    std::function<bool(bool)> can_;
    std::function<UndoResult(bool)> apply_;
    Connection changedConn_, closedConn_, triggerConn_;
    CommandRegistry* registry_ = nullptr;
    int undoId_ = 0, redoId_ = 0;
};
} // namespace nui

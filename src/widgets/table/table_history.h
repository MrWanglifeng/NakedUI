#pragma once
#include "nakedui/widgets/tableview.h"

namespace nui {
// 一次编辑、粘贴或替换共用一份日志。撤销关闭时不额外读取模型。
class TableOperation {
public:
    explicit TableOperation(TableView& view);
    template<class Writer> bool write(int row, int col, Writer&& writer) {
        if (!enabled_) return writer();
        Change cell;
        const bool located = capture(row, col, cell);
        if (!writer()) return false;
        if (!located || !complete(cell)) invalid_ = true;
        else if (cell.before != cell.after) changes_.push_back(std::move(cell));
        return true;
    }
    void finish(const char* label);

private:
    struct Change {
        std::uint64_t record = 0;
        std::string column, before, after;
    };
    bool capture(int row, int col, Change& cell) const;
    bool complete(Change& cell) const;
    static UndoResult replay(TableModel& source, const std::vector<Change>& cells, bool redo);
    TableView& view_;
    Guard viewLife_, modelLife_, sourceLife_;
    TableModel* model_ = nullptr;
    TableModel* source_ = nullptr;
    bool enabled_ = false, invalid_ = false;
    std::vector<Change> changes_;
};
} // namespace nui

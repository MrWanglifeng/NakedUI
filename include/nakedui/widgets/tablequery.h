#pragma once
#include <cstdint>
#include <memory>
#include <string>

namespace nui {

enum class TableQueryKind { Find, Filter };

struct TableQueryResult {
    std::uint64_t request = 0;
    TableQueryKind kind = TableQueryKind::Find;
    int row = -1, column = -1; // 查找无命中时为 -1
    std::uint64_t record = 0;
    int matches = 0;           // 查找为 0 或 1，筛选为可见行数
    std::string error;         // 后台读取失败，保留原结果
};

// 轻量观测句柄，不持有快照、控件或模型。workerDone 不代表 UI 已接收结果。
class TableQuery {
public:
    TableQuery() = default;
    explicit operator bool() const { return state_ != nullptr; }
    std::uint64_t request() const;
    bool cancelled() const;
    bool workerDone() const;
    std::uint64_t scanned() const; // 查找按单元格，筛选按源行
    static int activeTasks();
private:
    struct State;
    friend class TableView;
    std::shared_ptr<State> state_;
};

} // namespace nui

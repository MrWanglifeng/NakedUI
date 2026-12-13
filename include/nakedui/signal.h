// NakedUI - 轻量信号槽（无需 moc，纯 std::function）
#pragma once

#include <functional>
#include <vector>

namespace nui {

template <typename... Args>
class Signal {
public:
    using Slot = std::function<void(Args...)>;

    // 返回连接 ID，用于断开
    int connect(Slot slot) {
        const int id = nextId_++;
        slots_.push_back(Entry{id, std::move(slot)});
        return id;
    }

    void disconnect(int id) {
        for (auto it = slots_.begin(); it != slots_.end(); ++it) {
            if (it->id == id) {
                slots_.erase(it);
                return;
            }
        }
    }

    void clear() { slots_.clear(); }
    bool empty() const { return slots_.empty(); }

    // emit 期间允许槽内断开/连接：遍历副本
    void emit(Args... args) const {
        const std::vector<Entry> snapshot = slots_;
        for (const auto& e : snapshot) {
            if (e.fn) e.fn(args...);
        }
    }

    void operator()(Args... args) const { emit(args...); }

private:
    struct Entry {
        int id = 0;
        Slot fn;
    };

    std::vector<Entry> slots_;
    int nextId_ = 1;
};

} // namespace nui
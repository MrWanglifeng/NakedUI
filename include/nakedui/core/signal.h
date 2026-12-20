// NakedUI - 轻量信号槽（无需 moc，纯 std::function）
//
// 三层能力，按需要的严格程度逐层加：
//   1. connect(slot)                         —— 同步直调，历史行为，零额外成本
//   2. connect(slot, ConnectionType::X)      —— 走 UI 线程队列（见 nakedui/core/dispatch.h）
//   3. connect(guard, slot, ...)             —— 收件对象死了连接自动失效（见 nakedui/core/guard.h）
//
// 为什么默认还是 Direct：库内 46 个控件、几百条连接全在 UI 线程里发，直调最省；
// 跨线程才需要排队，而且排队必须显式写出来——隐式 Auto 会让"到底在哪个线程跑"变成猜。
//
// emit 期间允许槽内断开/连接：遍历的是快照；死掉的守卫连接在 emit 末尾统一剔除。
#pragma once

#include "nakedui/core/dispatch.h"
#include "nakedui/core/guard.h"
#include "nakedui/concurrency/task_queue.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace nui {

template <typename... Args>
class Signal {
public:
    using Slot = std::function<void(Args...)>;

    Signal() : alive_(std::make_shared<std::atomic<bool>>(true)) {}

    // 在模型还原等同步操作中只屏蔽指定信号，不影响其他控件和已有连接。
    class Blocker {
    public:
        explicit Blocker(Signal& signal) : signal_(signal) { ++signal_.blockDepth_; }
        ~Blocker() { --signal_.blockDepth_; }
        Blocker(const Blocker&) = delete;
        Blocker& operator=(const Blocker&) = delete;
    private:
        Signal& signal_;
    };
    [[nodiscard]] Blocker block() { return Blocker(*this); }

    // ---------------- 连接 ----------------

    // 返回连接 ID，用于断开
    int connect(Slot slot) { return connect(Guard{}, std::move(slot), ConnectionType::Direct); }

    int connect(Slot slot, ConnectionType type) { return connect(Guard{}, std::move(slot), type); }

    // 带生命周期守卫：guard 失效后该连接不再触发（下次 emit 时从表里剔除）。
    int connect(const Guard& guard, Slot slot, ConnectionType type = ConnectionType::Direct) {
        return connectTo(nullptr, guard, std::move(slot), type);
    }

    // 定向排队：槽函数排到 target 这条队列上（等价 Qt 的 QueuedConnection + 指定接收者线程）。
    // 不写 type 时默认 Queued —— 指定了队列的意思就是"别在我这个线程上跑"。
    int connect(TaskQueue& target, Slot slot, ConnectionType type = ConnectionType::Queued) {
        return connectTo(&target, Guard{}, std::move(slot), type);
    }
    int connect(TaskQueue& target, const Guard& guard, Slot slot,
                ConnectionType type = ConnectionType::Queued) {
        return connectTo(&target, guard, std::move(slot), type);
    }

    int connectTo(TaskQueue* target, const Guard& guard, Slot slot, ConnectionType type) {
        const int id = nextId_++;
        Entry e;
        e.id = id;
        e.fn = std::move(slot);
        e.guard = guard;
        e.guarded = static_cast<bool>(guard);   // 空守卫 = 不要守卫（而不是"永远失效"）
        e.type = type;
        e.queue = target;
        // Unique / Queued 需要稳定的 key：在连接时分配一次，之后每次 emit 都合并到同一个槽位
        if (type == ConnectionType::Unique || type == ConnectionType::Queued) e.key = nextTaskKey();
        slots_.push_back(std::move(e));
        return id;
    }

    // RAII 版：拿到 Connection 就行，析构自动断开
    Connection scopedConnect(Slot slot, ConnectionType type = ConnectionType::Direct) {
        return scopedConnect(Guard{}, std::move(slot), type);
    }
    Connection scopedConnect(const Guard& guard, Slot slot, ConnectionType type = ConnectionType::Direct) {
        const int id = connect(guard, std::move(slot), type);
        std::weak_ptr<std::atomic<bool>> owner = alive_;
        return Connection(owner, [this, id] { disconnect(id); });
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

    // ---------------- 触发 ----------------
    //
    // emit 是 const 的：守卫剔除只改内部数组，不动"这条信号代表什么"。
    // Queued/Blocking/Unique 需要拷贝实参；实参不可拷贝时自动退化为 Direct（编译期判断）。
    void emit(Args... args) const {
        if (blockDepth_ || slots_.empty()) return;

        const std::vector<Entry> snapshot = slots_;
        bool pruned = false;
        for (const auto& e : snapshot) {
            if (!e.fn) continue;
            if (e.guarded && !e.guard.alive()) {
                pruned = true;
                continue;
            }
            switch (e.type) {
            case ConnectionType::Direct:
                e.fn(args...);
                break;
            case ConnectionType::Queued:
                postQueued(e, args...);
                break;
            case ConnectionType::Unique:
                postQueued(e, args...);   // key 固定的那次 postUnique
                break;
            case ConnectionType::Blocking:
                invokeBlocking(e, args...);
                break;
            }
        }
        if (pruned) pruneDead();
    }

    void operator()(Args... args) const { emit(args...); }

private:
    struct Entry {
        int id = 0;
        Slot fn;
        Guard guard;
        bool guarded = false;
        ConnectionType type = ConnectionType::Direct;
        std::uint64_t key = 0;
        TaskQueue* queue = nullptr;   // 非空 = 定向到这条队列（UI→worker）
    };

    static constexpr bool kCopyable = (std::is_copy_constructible_v<std::decay_t<Args>> && ...);

    void postQueued(const Entry& e, Args... args) const {
        if constexpr (kCopyable) {
            using Pack = std::tuple<std::decay_t<Args>...>;
            Pack pack(args...);
            Slot fn = e.fn;
            Guard g = e.guard;
            const bool guarded = e.guarded;
            auto body = [fn = std::move(fn), pack = std::move(pack), g, guarded]() mutable {
                if (guarded && !g.alive()) return;   // 排队期间对象死了，任务作废
                std::apply(fn, std::move(pack));
            };
            if (e.queue) {
                // 定向队列：Unique 用该队列自己的合并表，Queued 普通入队
                if (e.type == ConnectionType::Unique) {
                    e.queue->postUnique(e.key, std::move(body));
                } else {
                    e.queue->post(std::move(body));
                }
            } else if (e.type == ConnectionType::Unique) {
                postUnique(e.key, std::move(body));
            } else {
                post(std::move(body));
            }
        } else {
            // 实参不可拷贝（引用/独占资源）：只能就地同步调用，语义上等于 Direct
            e.fn(args...);
        }
    }

    void invokeBlocking(const Entry& e, Args... args) const {
        if constexpr (kCopyable) {
            using Pack = std::tuple<std::decay_t<Args>...>;
            Pack pack(args...);
            Slot fn = e.fn;
            Guard g = e.guard;
            const bool guarded = e.guarded;
            auto body = [fn = std::move(fn), pack = std::move(pack), g, guarded]() mutable {
                if (guarded && !g.alive()) return;
                std::apply(fn, std::move(pack));
            };
            if (e.queue) {
                e.queue->postSync(std::move(body));
            } else {
                invokeSync(std::move(body));
            }
        } else {
            e.fn(args...);
        }
    }

    void pruneDead() const {
        auto& slots = slots_;
        for (auto it = slots.begin(); it != slots.end();) {
            if (it->guarded && !it->guard.alive()) {
                it = slots.erase(it);
            } else {
                ++it;
            }
        }
    }

    // emit 是 const，但守卫剔除要写数组：mutable 只服务于这一件事
    mutable std::vector<Entry> slots_;
    unsigned blockDepth_ = 0;
    int nextId_ = 1;
    // 给 Connection 判活用的：Signal 先析构 → weak_ptr 失效 → 不再回调 disconnect
    std::shared_ptr<std::atomic<bool>> alive_;
};

} // namespace nui

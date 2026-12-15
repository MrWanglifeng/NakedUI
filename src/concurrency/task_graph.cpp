#include "nakedui/concurrency/task_graph.h"

#include "nakedui/core/engine.h"

#include <chrono>
#include <condition_variable>
#include <deque>
#include <exception>
#include <mutex>
#include <thread>
#include <utility>

namespace nui {

namespace {

// 节点状态。全部在 m 的保护下读写（不加原子量：wait 的谓词本来就在锁里求值，
// 加原子量只会让 Node 变成"不可移动"，逼着用 deque<unique_ptr<Node>> 多一次分配）。
constexpr std::uint8_t kPending   = 0;   // 等依赖
constexpr std::uint8_t kQueued    = 1;   // 就绪，在桶里等 worker
constexpr std::uint8_t kRunning   = 2;   // 正在跑（取消对它无效）
constexpr std::uint8_t kDone      = 3;
constexpr std::uint8_t kCancelled = 4;

// 当前线程正在为哪张图干活。用于 wait() 判断"我该帮跑还是该睡"。
thread_local const TaskGraphImpl* t_workerGraph = nullptr;

} // namespace

struct TaskGraphImpl {
    struct Node {
        std::function<void()> fn;
        std::vector<std::uint32_t> children;   // 下游（只需要"完成时通知谁"和"取消时连坐谁"）
        int pending = 0;                       // 还没完成的上游数
        std::uint8_t state = kPending;
        bool cancelledDownstream = false;      // 取消只沿下游传播一次
        TaskPriority prio = TaskPriority::Normal;
        bool failed = false;
    };

    mutable std::mutex m;
    std::condition_variable cv;
    std::vector<Node> nodes;
    std::deque<std::uint32_t> ready[4];
    std::size_t unfinished = 0;
    int waiters = 0;
    bool stop = false;
    std::vector<std::thread> threads;

    // ---------------- 需要持锁的辅助 ----------------

    bool isWorker() const { return t_workerGraph == this; }

    bool anyReady() const {
        for (int p = 3; p >= 0; --p)
            if (!ready[p].empty()) return true;
        return false;
    }

    // 取一个就绪节点：高优先级先取；桶里躺着的已取消条目顺手扔掉（否则条件变量
    // 的谓词会一直为真，worker 变成忙转）。
    bool takeReady(std::uint32_t& idx, std::function<void()>& fn) {
        for (int p = 3; p >= 0; --p) {
            auto& q = ready[p];
            while (!q.empty()) {
                const std::uint32_t i = q.front();
                q.pop_front();
                Node& n = nodes[i];
                if (n.state != kQueued) continue;
                n.state = kRunning;
                fn = std::move(n.fn);
                idx = i;
                return true;
            }
        }
        return false;
    }

    // newWork = 这次调用往桶里放了东西。必须唤：空闲 worker 睡在同一个条件变量上，
    // 它们不在 waiters 里。反过来，没有新活、也没人等、图还没空，就一次都不唤 ——
    // 100k 个互不依赖的空任务跑完只在最后 unfinished 归零时唤一次。
    void wake(bool newWork) {
        if (newWork || waiters > 0 || unfinished == 0) cv.notify_all();
    }

    // 正常完成（持锁）：扣未完成数、放就绪的下游、必要时唤醒
    void finish(std::uint32_t idx) {
        Node& n = nodes[idx];
        n.fn = nullptr;
        n.state = kDone;
        if (unfinished > 0) --unfinished;
        bool newWork = false;
        for (const std::uint32_t c : n.children) {
            Node& ch = nodes[c];
            if (ch.state != kPending) continue;      // 已被取消
            if (--ch.pending == 0) {
                ch.state = kQueued;
                ready[static_cast<int>(ch.prio)].push_back(c);
                newWork = true;
            }
        }
        wake(newWork);
    }

    // 取消（持锁）：本节点 + 全部下游，只对"还没开始"的生效。
    // 用显式栈而不是递归：10 万节点的一条链递归会爆栈。
    void cancelNode(std::uint32_t idx) {
        std::vector<std::uint32_t> stack;
        stack.push_back(idx);
        while (!stack.empty()) {
            const std::uint32_t i = stack.back();
            stack.pop_back();
            Node& n = nodes[i];
            if (n.cancelledDownstream) continue;
            n.cancelledDownstream = true;
            if (n.state == kPending || n.state == kQueued) {
                n.state = kCancelled;
                n.fn = nullptr;
                if (unfinished > 0) --unfinished;
            }
            // kRunning：动不了，让它跑完；kDone / kCancelled：已是终态
            for (const std::uint32_t c : n.children) stack.push_back(c);
        }
        wake(false);   // 取消不产生新活，只可能让等待者醒
    }

    bool isTerminal(std::uint32_t idx) const {
        const std::uint8_t s = nodes[idx].state;
        return s == kDone || s == kCancelled;
    }

    // 失败收尾（持锁）：本节点算"跑过"，但下游一律取消 —— 下游的输入永远是坏的，
    // 让它带着垃圾数据继续画比不画更糟。
    void finishFailed(std::uint32_t idx) {
        Node& n = nodes[idx];
        n.fn = nullptr;
        n.state = kDone;
        if (unfinished > 0) --unfinished;
        for (const std::uint32_t c : n.children) cancelNode(c);
        wake(false);
    }

    void runFn(std::uint32_t idx, std::function<void()>& fn) {
        bool failed = false;
        try {
            if (fn) fn();
        } catch (...) {
            // 一个节点抛异常不能炸掉整张图（否则调用方的 wait 永远等不到）
            failed = true;
        }
        fn = nullptr;
        std::lock_guard<std::mutex> lk(m);
        nodes[idx].failed = failed;
        if (failed) finishFailed(idx);
        else finish(idx);
    }

    // ---------------- 线程 ----------------

    void workerLoop() {
        t_workerGraph = this;
        for (;;) {
            std::function<void()> fn;
            std::uint32_t idx = 0;
            {
                std::unique_lock<std::mutex> lk(m);
                cv.wait(lk, [this] { return stop || anyReady(); });
                if (stop) return;                       // 析构：放弃未开始的（析构前已全部取消）
                if (!takeReady(idx, fn)) continue;       // 只可能是被取消的空桶
            }
            runFn(idx, fn);
        }
    }

    // 等某节点到终态。worker 上不干等：先把就绪的活跑掉（help pump），
    // 这样"任务里等另一个任务"在单线程图上也不会死锁。
    void waitNode(std::uint32_t idx) {
        for (;;) {
            std::function<void()> fn;
            std::uint32_t runIdx = 0;
            bool help = false;
            {
                std::unique_lock<std::mutex> lk(m);
                if (isTerminal(idx)) return;
                if (isWorker() && takeReady(runIdx, fn)) {
                    help = true;
                } else {
                    ++waiters;
                    cv.wait(lk, [this, idx] { return isTerminal(idx); });
                    --waiters;
                    return;
                }
            }
            if (help) runFn(runIdx, fn);
        }
    }

    void waitAllNodes() {
        for (;;) {
            std::function<void()> fn;
            std::uint32_t runIdx = 0;
            bool help = false;
            {
                std::unique_lock<std::mutex> lk(m);
                if (unfinished == 0) return;
                if (isWorker() && takeReady(runIdx, fn)) {
                    help = true;
                } else {
                    ++waiters;
                    cv.wait(lk, [this] { return unfinished == 0; });
                    --waiters;
                    return;
                }
            }
            if (help) runFn(runIdx, fn);
        }
    }
};

// ---------------------------------------------------------------- TaskHandle

bool TaskHandle::done() const {
    if (!impl_) return true;
    std::lock_guard<std::mutex> lk(impl_->m);
    if (index_ >= impl_->nodes.size()) return true;
    return impl_->isTerminal(index_);
}

bool TaskHandle::cancelled() const {
    if (!impl_) return true;
    std::lock_guard<std::mutex> lk(impl_->m);
    if (index_ >= impl_->nodes.size()) return true;
    return impl_->nodes[index_].state == kCancelled;
}

bool TaskHandle::failed() const {
    if (!impl_) return false;
    std::lock_guard<std::mutex> lk(impl_->m);
    if (index_ >= impl_->nodes.size()) return false;
    return impl_->nodes[index_].failed;
}

void TaskHandle::wait() const {
    if (!impl_) return;
    impl_->waitNode(index_);
}

void TaskHandle::cancel() const {
    if (!impl_) return;
    std::lock_guard<std::mutex> lk(impl_->m);
    if (index_ >= impl_->nodes.size()) return;
    impl_->cancelNode(index_);
}

// ---------------------------------------------------------------- TaskGraph

TaskGraph::TaskGraph(int threads) : impl_(std::make_shared<TaskGraphImpl>()) {
    int n = threads;
    if (n <= 0) {
        n = hardwareThreadCount() - 1;
        if (n < 1) n = 1;
    }
    if (n > 32) n = 32;
    impl_->threads.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i)
        impl_->threads.emplace_back([p = impl_.get()] { p->workerLoop(); });
}

TaskGraph::~TaskGraph() {
    if (!impl_) return;
    {
        std::lock_guard<std::mutex> lk(impl_->m);
        for (std::uint32_t i = 0; i < impl_->nodes.size(); ++i) impl_->cancelNode(i);
        impl_->stop = true;
    }
    impl_->cv.notify_all();
    for (auto& t : impl_->threads)
        if (t.joinable()) t.join();
}

int TaskGraph::workerCount() const {
    return impl_ ? static_cast<int>(impl_->threads.size()) : 0;
}

TaskHandle TaskGraph::add(std::function<void()> fn, TaskPriority prio) {
    static const std::vector<TaskHandle> kNoDeps;
    return add(std::move(fn), kNoDeps, prio);
}

TaskHandle TaskGraph::add(std::function<void()> fn, const std::vector<TaskHandle>& deps,
                          TaskPriority prio) {
    if (!impl_) return TaskHandle();
    TaskGraphImpl& im = *impl_;
    std::lock_guard<std::mutex> lk(im.m);

    const std::uint32_t idx = static_cast<std::uint32_t>(im.nodes.size());
    im.nodes.emplace_back();
    bool queued = false;
    {
        TaskGraphImpl::Node& n = im.nodes.back();
        n.fn = std::move(fn);
        n.prio = prio;

        bool dead = false;
        for (const TaskHandle& d : deps) {
            if (d.impl_ != impl_) continue;          // 跨图依赖忽略
            if (d.index_ >= idx) continue;           // 只能依赖已添加的节点（保证无环）
            TaskGraphImpl::Node& dn = im.nodes[d.index_];
            if (dn.state == kCancelled) { dead = true; break; }
            if (dn.state == kDone) continue;         // 已完成的上游不占计数
            dn.children.push_back(idx);
            ++n.pending;
        }

        if (dead) {
            // 上游被取消了，这个节点永远不会拿到输入：直接取消，不占未完成数
            n.state = kCancelled;
            n.cancelledDownstream = true;
            n.fn = nullptr;
        } else {
            ++im.unfinished;
            if (n.pending == 0) {
                n.state = kQueued;
                im.ready[static_cast<int>(prio)].push_back(idx);
                queued = true;
            }
        }
    }
    im.wake(queued);
    return TaskHandle(impl_, idx);
}

std::vector<TaskHandle> TaskGraph::addFor(int count, const std::function<void(int)>& fn,
                                          const std::vector<TaskHandle>& deps,
                                          TaskPriority prio) {
    std::vector<TaskHandle> out;
    if (!impl_ || count <= 0) return out;
    if (!fn) count = 0;
    out.reserve(static_cast<std::size_t>(count < 0 ? 0 : count));
    for (int i = 0; i < count; ++i) out.push_back(add([fn, i] { fn(i); }, deps, prio));
    return out;
}

std::size_t TaskGraph::pending() const {
    if (!impl_) return 0;
    std::lock_guard<std::mutex> lk(impl_->m);
    return impl_->unfinished;
}

void TaskGraph::waitIdle() {
    if (!impl_) return;
    impl_->waitAllNodes();
}

void TaskGraph::waitAll(const std::vector<TaskHandle>& handles) {
    for (const TaskHandle& h : handles) h.wait();
}

} // namespace nui
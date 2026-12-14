#include "nakedui/concurrency/task_queue.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <list>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <utility>

namespace nui {

namespace {

struct Task {
    std::uint64_t key = 0;   // 0 = 不合并
    std::function<void()> fn;
};

std::atomic<std::uint64_t> g_queueSeq{1};

} // namespace

struct TaskQueue::Impl {
    std::string name;

    mutable std::mutex mutex;
    std::condition_variable cv;
    std::list<Task> queue;
    // 可合并任务的位置（绝大多数任务没有 key，不进表）
    std::unordered_map<std::uint64_t, std::list<Task>::iterator> keyed;

    std::atomic<std::thread::id> owner{std::thread::id{}};
    std::atomic<bool> stop{false};    // 不再收新任务
    std::atomic<bool> exitNow{false}; // 线程可以退出了（stop 之后队列空了）
    std::thread thread;
    bool ownThread = false;
    std::uint64_t id = 0;

    bool isOwner() const {
        const std::thread::id o = owner.load(std::memory_order_acquire);
        return o != std::thread::id{} && o == std::this_thread::get_id();
    }

    void run() {
        owner.store(std::this_thread::get_id(), std::memory_order_release);
        for (;;) {
            std::function<void()> fn;
            {
                std::unique_lock<std::mutex> lock(mutex);
                if (queue.empty()) {
                    if (stop.load(std::memory_order_acquire)) {
                        exitNow.store(true, std::memory_order_release);
                        cv.notify_all();
                        break;
                    }
                    cv.wait(lock, [this] { return !queue.empty() || stop.load(std::memory_order_acquire); });
                    if (queue.empty() && stop.load(std::memory_order_acquire)) {
                        exitNow.store(true, std::memory_order_release);
                        cv.notify_all();
                        break;
                    }
                }
                Task& t = queue.front();
                // 合并任务出队时要把表里的位置删掉，否则下次同 key 会插到野迭代器上
                if (t.key != 0) keyed.erase(t.key);
                fn = std::move(t.fn);
                queue.pop_front();
            }
            if (fn) fn();
        }
        owner.store(std::thread::id{}, std::memory_order_release);
    }
};

TaskQueue::TaskQueue() : TaskQueue(true, std::string("nui-task")) {}

TaskQueue::TaskQueue(std::string name) : TaskQueue(true, std::move(name)) {}

TaskQueue::TaskQueue(const char* name) : TaskQueue(true, std::string(name ? name : "")) {}

TaskQueue::TaskQueue(bool ownThread, std::string name) : d_(new Impl()) {
    d_->name = name.empty() ? std::string("nui-task") : std::move(name);
    d_->id = g_queueSeq.fetch_add(1, std::memory_order_relaxed);
    d_->ownThread = ownThread;
    if (ownThread) {
        // 线程在构造里就起：投递方不必关心"谁先谁后"，post 天然缓冲
        d_->thread = std::thread([this] { d_->run(); });
    }
}

TaskQueue::~TaskQueue() {
    stop();
    join();
}

void TaskQueue::post(std::function<void()> fn) {
    if (!fn) return;
    {
        std::lock_guard<std::mutex> lock(d_->mutex);
        if (d_->stop.load(std::memory_order_acquire)) return;   // 已停：静默丢弃，不掷异常
        d_->queue.push_back(Task{0, std::move(fn)});
    }
    d_->cv.notify_one();
}

void TaskQueue::postFront(std::function<void()> fn) {
    if (!fn) return;
    {
        std::lock_guard<std::mutex> lock(d_->mutex);
        if (d_->stop.load(std::memory_order_acquire)) return;
        d_->queue.push_front(Task{0, std::move(fn)});
    }
    d_->cv.notify_one();
}

void TaskQueue::postUnique(std::uint64_t key, std::function<void()> fn) {
    if (!fn) return;
    if (key == 0) {
        post(std::move(fn));
        return;
    }
    {
        std::lock_guard<std::mutex> lock(d_->mutex);
        if (d_->stop.load(std::memory_order_acquire)) return;
        const auto it = d_->keyed.find(key);
        if (it != d_->keyed.end()) {
            it->second->fn = std::move(fn);   // 位置与顺序不变，只换函数体
        } else {
            d_->queue.push_back(Task{key, std::move(fn)});
            d_->keyed.emplace(key, std::prev(d_->queue.end()));
        }
    }
    d_->cv.notify_one();
}

void TaskQueue::postSync(std::function<void()> fn) {
    if (!fn) return;
    // 自己等自己 = 死锁；队列已停 = 永远等不到。两种情况都直调（与 dispatch::invokeSync 同口径）
    if (d_->isOwner() || d_->stop.load(std::memory_order_acquire)) {
        fn();
        return;
    }

    struct Sync {
        std::mutex mutex;
        std::condition_variable cv;
        bool done = false;
    };
    auto sync = std::make_shared<Sync>();

    // 入队和"是否已 stop"必须在同一把锁里判定：否则刚投完就被 stop 清掉的窗口里，
    // 调用方会永远等不到 done。
    bool queued = false;
    {
        std::lock_guard<std::mutex> lock(d_->mutex);
        if (!d_->stop.load(std::memory_order_acquire)) {
            d_->queue.push_back(Task{0, [sync, fn = std::move(fn)]() mutable {
                                         fn();
                                         {
                                             std::lock_guard<std::mutex> l(sync->mutex);
                                             sync->done = true;
                                         }
                                         sync->cv.notify_all();
                                     }});
            queued = true;
        }
    }
    if (!queued) {
        fn();
        return;
    }
    d_->cv.notify_one();

    std::unique_lock<std::mutex> lock(sync->mutex);
    sync->cv.wait(lock, [&sync] { return sync->done; });
}

void TaskQueue::attachCurrentThread() {
    d_->owner.store(std::this_thread::get_id(), std::memory_order_release);
}

void TaskQueue::detachCurrentThread() {
    if (d_->isOwner()) d_->owner.store(std::thread::id{}, std::memory_order_release);
}

bool TaskQueue::isQueueThread() const { return d_->isOwner(); }

std::size_t TaskQueue::drain() {
    // 整批换出来再执行：任务里再投递的排到下一轮（与 dispatchDrain 同一条纪律）
    std::list<Task> batch;
    {
        std::lock_guard<std::mutex> lock(d_->mutex);
        if (d_->queue.empty()) return 0;
        batch.swap(d_->queue);
        d_->keyed.clear();   // 全在 batch 里
    }
    std::size_t n = 0;
    for (auto& t : batch) {
        if (!t.fn) continue;
        std::function<void()> fn = std::move(t.fn);
        fn();
        ++n;
    }
    return n;
}

bool TaskQueue::wait(int timeoutMs) {
    std::unique_lock<std::mutex> lock(d_->mutex);
    if (!d_->queue.empty() || d_->stop.load(std::memory_order_acquire)) return true;
    d_->cv.wait_for(lock, std::chrono::milliseconds(timeoutMs < 0 ? 0 : timeoutMs),
                    [this] { return !d_->queue.empty() || d_->stop.load(std::memory_order_acquire); });
    return !d_->queue.empty() || d_->stop.load(std::memory_order_acquire);
}

void TaskQueue::stop() {
    {
        std::lock_guard<std::mutex> lock(d_->mutex);
        d_->stop.store(true, std::memory_order_release);
    }
    d_->cv.notify_all();
}

void TaskQueue::join() {
    if (d_->thread.joinable()) d_->thread.join();
}

bool TaskQueue::stopped() const {
    std::lock_guard<std::mutex> lock(d_->mutex);
    return d_->stop.load(std::memory_order_acquire) && d_->queue.empty();
}

std::size_t TaskQueue::pending() const {
    std::lock_guard<std::mutex> lock(d_->mutex);
    return d_->queue.size();
}

std::uint64_t TaskQueue::id() const { return d_->id; }

const std::string& TaskQueue::name() const { return d_->name; }

} // namespace nui

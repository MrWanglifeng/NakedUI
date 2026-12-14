#include "nakedui/core/dispatch.h"

#include "nakedui/core/application.h"
#include "platform/platform.h"

#include <atomic>
#include <condition_variable>
#include <list>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace nui {

namespace {

struct Task {
    std::uint64_t key = 0;   // 0 = 不合并
    std::function<void()> fn;
};

std::mutex g_mutex;
std::list<Task> g_queue;
// 只保存"可合并任务"的位置，普通任务不进这个表（绝大多数 post 是无 key 的）
std::unordered_map<std::uint64_t, std::list<Task>::iterator> g_keyed;
std::atomic<std::thread::id> g_uiThreadId{};
std::atomic<std::uint64_t> g_keySeq{1};

void wakeUi() {
    // 平台层只知道"把泵踢醒"，不知道队列长什么样（分层：队列在内核，唤醒在平台）
    detail::platformWake();
}

} // namespace

void markUiThread() { g_uiThreadId.store(std::this_thread::get_id(), std::memory_order_release); }

bool isUiThread() {
    const std::thread::id id = g_uiThreadId.load(std::memory_order_acquire);
    // 还没 mark 过（例如纯内核单测）：把"第一次问的人"当成 UI 线程没有意义，
    // 直接回报"是"——单测里所有代码本来就都在一个线程里跑。
    if (id == std::thread::id{}) return true;
    return std::this_thread::get_id() == id;
}

std::uint64_t nextTaskKey() { return g_keySeq.fetch_add(1, std::memory_order_relaxed); }

void post(std::function<void()> fn) {
    if (!fn) return;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_queue.push_back(Task{0, std::move(fn)});
    }
    wakeUi();
}

void postUnique(std::uint64_t key, std::function<void()> fn) {
    if (!fn) return;
    if (key == 0) {   // 0 是"不合并"的哨兵，退化成普通 post
        post(std::move(fn));
        return;
    }
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        const auto it = g_keyed.find(key);
        if (it != g_keyed.end()) {
            it->second->fn = std::move(fn);   // 位置与顺序不变，只换函数体
        } else {
            g_queue.push_back(Task{key, std::move(fn)});
            g_keyed.emplace(key, std::prev(g_queue.end()));
        }
    }
    wakeUi();
}

void invokeSync(std::function<void()> fn) {
    if (!fn) return;
    if (isUiThread()) {   // 自己等自己 = 死锁；UI 线程上直接执行
        fn();
        return;
    }

    struct Sync {
        std::mutex mutex;
        std::condition_variable cv;
        bool done = false;
    };
    auto sync = std::make_shared<Sync>();

    post([sync, fn = std::move(fn)]() mutable {
        fn();
        {
            std::lock_guard<std::mutex> lock(sync->mutex);
            sync->done = true;
        }
        sync->cv.notify_all();
    });

    std::unique_lock<std::mutex> lock(sync->mutex);
    sync->cv.wait(lock, [&sync] { return sync->done; });
}

void processEvents() { Application::instance().processEvents(); }

namespace detail {

void dispatchDrain() {
    if (!isUiThread()) return;   // 消息泵只在 UI 线程跑；防误用

    // 整批换出来再执行：任务里再 post 的排到下一轮，避免"投递—执行"自激把泵饿死。
    std::list<Task> batch;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_queue.empty()) return;
        batch.swap(g_queue);
        g_keyed.clear();          // 全在 batch 里，表可以清空
    }

    for (auto& task : batch) {
        if (!task.fn) continue;
        std::function<void()> fn = std::move(task.fn);
        fn();
    }
}

std::size_t dispatchPending() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_queue.size();
}

} // namespace detail

} // namespace nui

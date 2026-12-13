#include "thread_pool.h"

#include <exception>

namespace nui {

namespace {

// 每做完一项就减一；减到 0 的那一项负责唤醒调用线程。
// 放在析构里，是为了 job(i) 抛异常时计数也能落回 0，不会把调用线程永久挂住。
struct ItemGuard {
    std::atomic<int>& left;
    std::mutex& mutex;
    std::condition_variable& done;

    ~ItemGuard() {
        if (left.fetch_sub(1, std::memory_order_acq_rel) == 1) {
            std::lock_guard<std::mutex> lk(mutex);
            done.notify_all();
        }
    }
};

}  // namespace

ThreadPool::ThreadPool(int threads) {
    if (threads < 1) threads = 1;
    if (threads > 64) threads = 64;
    workers_.reserve(static_cast<size_t>(threads));
    for (int i = 0; i < threads; ++i) workers_.emplace_back([this] { workerLoop(); });
}

ThreadPool::~ThreadPool() {
    {
        std::lock_guard<std::mutex> lk(mutex_);
        stop_ = true;
    }
    work_.notify_all();
    for (auto& t : workers_) {
        if (t.joinable()) t.join();
    }
}

void ThreadPool::runJob(const std::function<void(int)>& job, int count) {
    for (;;) {
        const int i = next_.fetch_add(1, std::memory_order_relaxed);
        if (i >= count) break;
        ItemGuard guard{remaining_, mutex_, done_};
        try {
            job(i);
        } catch (...) {
            // 单项异常就地吞掉：计数已经减了，循环继续领下一项。
            // 让异常逃出去会让调用线程跳过 done_.wait —— 那时 worker 还在写目标
            // 像素，下一次 parallelFor 又会复用同一个 remaining_，正是踩堆的入口。
            // 渲染任务本身不抛异常；真抛了也只是这一块 tile 没画出来。
        }
    }
}

void ThreadPool::parallelFor(int count, const std::function<void(int)>& fn) {
    if (count <= 0) return;
    if (workers_.empty() || count == 1) {
        for (int i = 0; i < count; ++i) fn(i);
        return;
    }

    // 已经在并行区里又调进来（渲染过程中被别的路径重入）：串行做完就走，
    // 绝不覆盖正被 worker 读的那份 job_。
    if (running_.test_and_set(std::memory_order_acquire)) {
        for (int i = 0; i < count; ++i) fn(i);
        return;
    }
    struct RunningGuard {
        std::atomic_flag& flag;
        ~RunningGuard() { flag.clear(std::memory_order_release); }
    } runningGuard{running_};

    std::function<void(int)> job;
    int jobCount = 0;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        job_ = fn;
        jobCount_ = count;
        next_.store(0, std::memory_order_relaxed);
        remaining_.store(count, std::memory_order_release);
        ++generation_;
        job = job_;
        jobCount = jobCount_;
    }
    work_.notify_all();

    // 调用线程自己也领活
    runJob(job, jobCount);

    {
        std::unique_lock<std::mutex> lk(mutex_);
        done_.wait(lk, [this] { return remaining_.load(std::memory_order_acquire) == 0; });
    }
    {
        // job_ 的清理必须在锁里：worker 是在锁里读它的，裸着写就是数据竞争
        std::lock_guard<std::mutex> lk(mutex_);
        job_ = nullptr;
    }
}

void ThreadPool::workerLoop() {
    int seen = 0;
    for (;;) {
        std::function<void(int)> job;
        int count = 0;
        {
            std::unique_lock<std::mutex> lk(mutex_);
            work_.wait(lk, [this, &seen] { return stop_ || generation_ != seen; });
            if (stop_) return;
            seen = generation_;
            job = job_;
            count = jobCount_;
        }
        if (!job || count <= 0) continue;
        runJob(job, count);   // 单项异常已在 runJob 里就地吃掉
    }
}

}  // namespace nui
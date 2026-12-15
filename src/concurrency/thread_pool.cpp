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
    submit(count, fn);
    wait();
}

// M3：只派发，不等待。调用线程不下场领活，立刻返回。
// 这样调用方在 submit 与 wait 之间可以泵窗口消息、开始录下一帧。
void ThreadPool::submit(int count, const std::function<void(int)>& fn) {
    if (count <= 0) return;
    // 没有 worker 或只有一项：没有并行收益，记成内联批次，wait() 里串行做。
    // 不能直接在这里做掉 —— 那样 submit 就退化成 parallelFor，两段式失去意义。
    if (workers_.empty() || count == 1) {
        std::lock_guard<std::mutex> lk(mutex_);
        inline_.push_back(InlineJob{fn, count});
        return;
    }
    // 上一批还没 wait 就又来一批（渲染里被重入）：同样降级成内联，
    // 绝不覆盖正被 worker 读取的 job_ —— 那会让旧批次的 worker 按新 count 领活。
    if (running_.test_and_set(std::memory_order_acquire)) {
        std::lock_guard<std::mutex> lk(mutex_);
        inline_.push_back(InlineJob{fn, count});
        return;
    }
    {
        std::lock_guard<std::mutex> lk(mutex_);
        job_ = fn;
        jobCount_ = count;
        next_.store(0, std::memory_order_relaxed);
        remaining_.store(count, std::memory_order_release);
        ++generation_;
    }
    work_.notify_all();
}

void ThreadPool::wait() {
    // 1) 把真正派发出去的那批做完。
    //    busy() 为 false 时不进这段：job_ 可能已被上一轮 wait 清空。
    if (running_.test(std::memory_order_acquire)) {
        std::function<void(int)> job;
        int count = 0;
        {
            std::lock_guard<std::mutex> lk(mutex_);
            job = job_;
            count = jobCount_;
        }
        // 调用线程自己也领活，否则 N 个 worker + 1 个闲着的调用方白等
        if (job && count > 0) runJob(job, count);
        {
            std::unique_lock<std::mutex> lk(mutex_);
            done_.wait(lk, [this] { return remaining_.load(std::memory_order_acquire) == 0; });
        }
        {
            // job_ 的清理必须在锁里：worker 是在锁里读它的，裸着写就是数据竞争
            std::lock_guard<std::mutex> lk(mutex_);
            job_ = nullptr;
        }
        running_.clear(std::memory_order_release);
    }

    // 2) 再串行做降级进来的内联批次，顺序即提交顺序。
    //    先 swap 出来再跑：fn 里如果又触发 submit，不该看到旧的 inline_。
    std::vector<InlineJob> local;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        local.swap(inline_);
    }
    for (const InlineJob& item : local) {
        for (int i = 0; i < item.count; ++i) {
            try {
                item.fn(i);
            } catch (...) {
                // 与 runJob 同样的取舍：批量里的单项失败不该中断后续项
            }
        }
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
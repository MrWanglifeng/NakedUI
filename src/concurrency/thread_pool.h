// NakedUI 内核：内建线程池（fork-join）
#pragma once

#include "nakedui/core/engine.h"

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace nui {

class ThreadPool : public TaskScheduler {
public:
    explicit ThreadPool(int threads);
    ~ThreadPool() override;

    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    int workerCount() const override { return static_cast<int>(workers_.size()); }
    void parallelFor(int count, const std::function<void(int)>& fn) override;
    // M3：派发与等待分开。submit() 只把活推给 worker 立刻返回，
    // 调用线程不参与领活；wait() 里调用线程才下场帮忙，并等最后一项做完。
    void submit(int count, const std::function<void(int)>& fn) override;
    void wait() override;
    bool busy() const override { return running_.test(std::memory_order_acquire); }

private:
    void workerLoop();
    void runJob(const std::function<void(int)>& job, int count);
    void finishItem();
    // 已有任务在跑时不能再覆盖 job_：把这一批记成"内联队列"，由 wait() 串行做完。
    // 用 vector 而不是单个 std::function，因为 submit 期间可能被再次调用（重入降级）。
    struct InlineJob {
        std::function<void(int)> fn;
        int count = 0;
    };
    std::vector<InlineJob> inline_;

    std::vector<std::thread> workers_;
    std::mutex mutex_;
    std::condition_variable work_;
    std::condition_variable done_;
    std::function<void(int)> job_;
    int jobCount_ = 0;
    // 剩余**任务项**（不是参与者）计数：谁做完一项谁减一，减到 0 唤醒调用线程。
    // 旧实现按"参与者数"计数，只要有一个 worker 没赶上这一代（唤醒晚了、
    // 上一代还没退干净），计数就永远回不到 0 —— 或者反过来提前归零，
    // 调用线程带着还在写的 worker 往下走，那正是"偶发踩堆"的来源。
    std::atomic<int> remaining_{0};
    int generation_ = 0;
    std::atomic<int> next_{0};
    bool stop_ = false;
    // 同一时刻只允许一个 parallelFor 在跑：嵌套调用（渲染里又触发渲染）直接串行降级，
    // 绝不能覆盖正在被 worker 读取的 job_ / jobCount_。
    std::atomic_flag running_ = ATOMIC_FLAG_INIT;
};

} // namespace nui
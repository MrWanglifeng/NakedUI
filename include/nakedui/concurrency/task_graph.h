// NakedUI - 显式任务图（依赖 / 优先级 / 取消）
//
// TaskQueue 解决的是"某一条线程上的串行队列"，ThreadPool 解决的是"一次 fork-join
// 的 parallelFor"。两者都描述不了"这批活里 A 必须在 B 之后、B 和 C 可以并行、D 要等
// 两个都完"，也就是真正的 DAG。PDF 分页光栅（页 -> 瓦片 -> 合成）、缩略图流水、
// 多阶段图像处理都得靠它，否则只能层层 parallelFor 嵌套，而 parallelFor 一嵌套就退化
// 成串行（ThreadPool 里那个 running_ 标志就是为了防踩堆才这么干的）。
//
//   nui::TaskGraph g;                       // 自带线程池（默认 hardware-1 条）
//   auto a = g.add([&]{ load(); });
//   auto b = g.add([&]{ rasterTop(); }, {a});
//   auto c = g.add([&]{ rasterBottom(); }, {a});
//   auto d = g.add([&]{ compose(); }, {b, c});
//   d.wait();                               // 或 g.waitIdle()
//
// 几条语义（写死了，不打算再商量）：
//
//   1. 依赖只能引用**已经添加**的节点，因此图天然无环，不需要运行时环检测。
//      跨图的句柄在 add 时被忽略（不报错），免得把两个图缠在一起。
//   2. add 之后立刻就可能开始执行，不等调用方"提交完"。要"先建图再一起跑"，就把
//      整张图挂在同一个根依赖上，最后再 add 那个根。
//   3. cancel 只对**还没开始**的节点生效；已经开始跑的会跑完（不用 pthread_cancel
//      那一套，也不抛异常打断用户代码）。它的下游一律取消，因为下游的输入永远不齐了。
//   4. 依赖被取消的节点，新加进来时直接是取消态（不是"跑一遍空输入"）。
//      同理，任务抛异常 = 该节点失败，它的下游一律取消（不让下游拿着坏数据继续画）。
//   5. 在 worker 线程里 wait() 不会干等：它先去跑就绪的任务（help pump），所以
//      "任务里等另一个任务"在单线程图上也不会死锁。
//   6. 句柄持有的是图的共享状态，图对象析构后句柄仍然安全（done() 为 true），
//      不会悬空。析构时会取消所有未开始的节点，并等已开始的跑完。
//
// 性能口径：一次 add = 一次互斥量 + 一次就绪队列尾插；一次完成 = 一次互斥量 + 递减
// 子节点计数。空闲时 worker 全部睡在条件变量上，没有轮询。等待者数量为 0 时完成
// 路径不唤醒任何人（notify 有谓词）。
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace nui {

// 优先级只影响"就绪队列的取用顺序"，不做抢占：已经在跑的不会被停。
enum class TaskPriority : int {
    Low = 0,
    Normal = 1,
    High = 2,
    Critical = 3,
};

struct TaskGraphImpl;   // 定义在 src/concurrency/task_graph.cpp

class TaskHandle {
public:
    TaskHandle() = default;

    bool valid() const { return impl_ != nullptr; }
    // 终态：跑完了，或者被取消（永远不会再跑）
    bool done() const;
    bool cancelled() const;
    // 跑完了但抛过异常（此时下游一律被取消，输出不可用）
    bool failed() const;
    // 等到终态。worker 线程上会帮跑就绪任务；图已析构则直接返回
    void wait() const;
    // 取消本节点（未开始则永不执行）及其全部未开始的下游
    void cancel() const;
    // 调试/日志：图内序号（从 0 开始，不复用）
    std::uint64_t id() const { return index_; }

private:
    friend class TaskGraph;
    TaskHandle(const std::shared_ptr<TaskGraphImpl>& impl, std::uint32_t index)
        : impl_(impl), index_(index) {}

    std::shared_ptr<TaskGraphImpl> impl_;
    std::uint32_t index_ = 0;
};

class TaskGraph {
public:
    // threads = 0 表示 hardwareThreadCount() - 1（夹在 [1, 32]），与引擎默认一致
    explicit TaskGraph(int threads = 0);
    ~TaskGraph();

    TaskGraph(const TaskGraph&) = delete;
    TaskGraph& operator=(const TaskGraph&) = delete;

    int workerCount() const;

    TaskHandle add(std::function<void()> fn, TaskPriority prio = TaskPriority::Normal);
    TaskHandle add(std::function<void()> fn, const std::vector<TaskHandle>& deps,
                   TaskPriority prio = TaskPriority::Normal);

    // 便捷式：把 [0, count) 拆成 count 个互不依赖的节点（同一组 deps / 优先级）
    std::vector<TaskHandle> addFor(int count, const std::function<void(int)>& fn,
                                   const std::vector<TaskHandle>& deps = {},
                                   TaskPriority prio = TaskPriority::Normal);

    // 还没到终态的节点数
    std::size_t pending() const;
    // 等到图上没有任何未完成节点
    void waitIdle();

    static void waitAll(const std::vector<TaskHandle>& handles);

private:
    TaskHandle append(std::function<void()>&& fn, const TaskHandle* deps, std::size_t count, TaskPriority prio);
    std::shared_ptr<TaskGraphImpl> impl_;
};

} // namespace nui

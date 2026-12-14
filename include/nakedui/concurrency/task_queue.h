// NakedUI - 每线程任务队列（把"UI → 工作线程"这个方向补齐）
//
// dispatch.h 里的 post/invokeSync 只指向**进程级 UI 队列**，方向是"任意线程 → UI"。
// 反方向（UI → 工作线程）在 Qt 里靠 QObject 线程亲和 + 每线程 QEventLoop 完成，
// 库里没有这层，于是工作线程只能自己写 deque + mutex + condition_variable。
// 本类就是那台"每线程事件循环"：
//
//   // 工作线程自己起
//   nui::TaskQueue q;                 // 自带一条线程，构造函数里就跑起来了
//   q.post([]{ ... });                // 任意线程投递
//   q.postSync([]{ ... });            // 投递并等待（UI 线程调用也不会自锁）
//   q.id();                           // 传给 Signal::connect(q, ...) 做定向排队
//
//   // 已经有一条自己的线程（渲染线程、IO 线程），只想借它的队列
//   nui::TaskQueue q(false);
//   void Worker::run() {
//       q.attachCurrentThread();      // 声明"我就是这条队列的线程"
//       while (alive) {
//           q.drain();                // 把投递进来的活干完（非阻塞）
//           ...干自己的活...
//           if (没活) q.wait(5);      // 睡到有投递或超时
//       }
//   }
//
// 几条纪律（与 dispatch.h 一致）：
//   1. 任务里捕获裸 this 一律套 `guard` / `Guard`：投递者可能比对象活得久。
//   2. postSync 的目标线程 == 当前线程时直调（否则自己等自己）；队列已 stop 也直调，
//      免得调用方在一个死队列上永久挂住。
//   3. stop() 之后不再收新任务，但**已排队**的还会跑完；析构 = stop + join。
//   4. 任务在任何线程都可能执行，队列本身只保证"串行"和"顺序"，不保证线程亲和之外的东西。
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace nui {

class TaskQueue {
public:
    // 自带一条常驻线程（线程名默认 "nui-task"）
    TaskQueue();
    explicit TaskQueue(std::string name);
    // 字面量必须单列：不然 TaskQueue("x") 会命中下面的 (bool, string)，
    // 走"指针转 bool"这条标准转换，名字被静默吞掉
    explicit TaskQueue(const char* name);
    // ownThread = false：只提供队列，由调用方在自己线程里 attachCurrentThread()
    TaskQueue(bool ownThread, std::string name = std::string());

    ~TaskQueue();

    TaskQueue(const TaskQueue&) = delete;
    TaskQueue& operator=(const TaskQueue&) = delete;

    // ---------------- 投递（任意线程） ----------------

    void post(std::function<void()> fn);
    // 插到队首：给"回收页句柄""作废缓存"这类**几十微秒但必须尽快生效**的命令用。
    // 任务本身仍然在队列线程上串行执行，只是抢在尚未开始的渲染前面。
    void postFront(std::function<void()> fn);
    // 同 key 合并：队列里已有该 key 时只换函数体，位置/顺序不变
    void postUnique(std::uint64_t key, std::function<void()> fn);
    // 阻塞等到目标线程跑完；在本队列线程上调用或队列已停时直调
    void postSync(std::function<void()> fn);

    // ---------------- 队列线程侧 ----------------

    void attachCurrentThread();
    void detachCurrentThread();
    bool isQueueThread() const;

    // 跑光当前积压，返回执行条数（非阻塞；任务里再投递的留到下一次 drain，避免饿死外循环）
    std::size_t drain();
    // 至多等 timeoutMs 毫秒，返回 true 表示"有活可干或已 stop"，调用方应继续 drain/退出
    bool wait(int timeoutMs);

    // ---------------- 生命周期 ----------------

    void stop();   // 拒收新任务 + 唤醒线程；已排队的仍会跑完
    void join();   // 等自带线程退出（没起线程时直接返回）
    bool stopped() const;
    std::size_t pending() const;

    // 稳定标识：Signal 的定向排队、调试打印用（进程内唯一，不复用）
    std::uint64_t id() const;
    const std::string& name() const;

private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};

} // namespace nui

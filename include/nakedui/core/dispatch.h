// NakedUI - 跨线程投递（UI 线程任务队列）
//
// 内核里唯一的"回到 UI 线程"入口。语义对齐 Qt 的 QMetaObject::invokeMethod /
// QCoreApplication::postEvent，但不引入对象基类、不引入事件对象：
//
//   nui::post([]{ statusBar->showMessage("done"); });          // 异步，排到当前消息之后
//   nui::postUnique(kRepaintKey, [this]{ repaint(); });        // 合并：同 key 只留最后一份
//   nui::invokeSync([&]{ return worker->size(); });            // 同步等待（BlockingQueuedConnection）
//   if (nui::isUiThread()) { ... }                             // 线程判定
//
// 几条纪律：
//   1. 任务只在 UI 线程执行，从 UI 线程 post 也**不会**立刻跑（等价 QTimer(0)），
//      这样"边遍历边投递"不会把调用栈撑爆，也不会在 paint 中间插进来重入。
//   2. 任务里捕获裸 this 一律要用 `guard` / `Guard`：对象先死了，任务还在队列里，
//      就是一次野指针。见 nakedui/core/guard.h。
//   3. invokeSync 在"UI 循环没跑起来"（还没 exec、或已退出）时会一直等——它只能用在
//      "确定消息泵活着"的时机（PDF/OCR 这类后台线程等主线程取数据就是这种）。
//   4. 队列是进程级的：所有窗口同一条 UI 线程，所以也只有一条队列。
#pragma once

#include <cstdint>
#include <functional>

namespace nui {

// 连接类型（Signal::connect 的第二个参数）。Direct 是历史行为，其余都要过队列。
enum class ConnectionType {
    Direct,    // 同线程直调；跨线程调用时调用方自己保证线程安全（旧行为）
    Queued,    // 投递到 UI 线程队列，异步
    Blocking,  // 投递并阻塞等待执行完（UI 线程调用时退化为 Direct，避免自锁）
    Unique,    // 同一条连接在队列里最多排一个，后到的覆盖先到的（抖动刷新用）
};

// 记录"当前线程就是 UI 线程"。由 Application::init() 调用，业务代码不要碰。
void markUiThread();
bool isUiThread();

// 异步投递。fn 为空时忽略。可从任意线程调用。
void post(std::function<void()> fn);
// 同 key 合并：队列里已有该 key 时只替换它的函数体（位置不变，顺序不被插队）。
void postUnique(std::uint64_t key, std::function<void()> fn);
// 同步执行：已在 UI 线程则直调，否则投递并等到跑完。
void invokeSync(std::function<void()> fn);
// 分配一个进程内唯一的 key（Signal 的 Unique 连接、模块自己的 postUnique 都用它）。
std::uint64_t nextTaskKey();

// 主动泵一轮（消息 + 队列任务）。模态等待、打印进度这类"我要它现在就跑"的场合用。
void processEvents();

namespace detail {
// 平台层消息泵每轮调一次：把队列里积压的任务跑掉。只有 UI 线程会调。
void dispatchDrain();
// 队列里还有多少任务（调试/压测用）
std::size_t dispatchPending();
} // namespace detail

} // namespace nui

// NakedUI - 定时器对象（Application::startTimer 的 RAII 包装）
//
// 平台层的定时器是"id + 全局表"，每个用的人都要自己存 id、自己记得停、析构前
// 还要再停一次。这里把它收成一个对象：构造/start 时挂上，析构、stop 自动摘掉。
//
//   nui::Timer t;
//   t.start(150, [this] { doSomething(); });     // 一次性，到点自动失效
//   t.startRepeating(16, [this] { tick(); });    // 周期，回调里别 stop 就不会停
//   t.stop();                                    // 随时取消，回调保留，可 restart()
//
// 几条纪律（都是平台实现带出来的，不是本类额外限制）：
//   1. 回调在 UI 线程的消息泵里跑，别在里面做重活；精度是"不早于"，不是节拍器。
//   2. 回调里可以 stop()/restart()，但**不要 delete 定时器对象本身**——回调栈上
//      还拿着 this。确实要销毁，先 stop()，把销毁交给外层。
//   3. 不提供拷贝/移动：已挂进平台表的回调捕获了 this，搬走就悬空。要放进容器
//      请用 std::unique_ptr<Timer>。
//   4. 定时器不跟窗口/控件绑定：对象活多久它就活多久，别让回调去碰已经没了的宿主。
#pragma once

#include "nakedui/core/application.h"

#include <functional>
#include <utility>

namespace nui {

class Timer {
public:
    Timer() = default;

    Timer(int intervalMs, std::function<void()> fn) { start(intervalMs, std::move(fn)); }

    ~Timer() { stop(); }

    Timer(const Timer&) = delete;
    Timer& operator=(const Timer&) = delete;
    Timer(Timer&&) = delete;
    Timer& operator=(Timer&&) = delete;

    // 一次性：到点触发一次后自动失效（isActive() 变 false），回调保留给 restart()。
    void start(int intervalMs, std::function<void()> fn) {
        stop();
        intervalMs_ = intervalMs > 0 ? intervalMs : 0;
        repeating_ = false;
        fn_ = std::move(fn);
        arm();
    }

    // 周期：每次触发后自动按同一间隔续上；在回调里 stop() 即停。
    void startRepeating(int intervalMs, std::function<void()> fn) {
        stop();
        intervalMs_ = intervalMs > 0 ? intervalMs : 0;
        repeating_ = true;
        fn_ = std::move(fn);
        arm();
    }

    // 用现有间隔和回调重新计时（已经到点的一次性定时器也能这样再来一次）。
    void restart() {
        if (!fn_ || intervalMs_ <= 0) return;
        stop();
        arm();
    }

    // 改间隔并重新计时；intervalMs <= 0 视为"不改"，仍用原间隔。
    void restart(int intervalMs) {
        if (intervalMs > 0) intervalMs_ = intervalMs;
        restart();
    }

    // 取消计时，保留回调（之后可 restart()）。
    void stop() {
        ++gen_;   // 让已经排队、还没跑到的旧回调失效
        if (id_ != 0) {
            Application::instance().stopTimer(id_);
            id_ = 0;
        }
    }

    // 取消并丢掉回调，对象回到刚构造的状态。
    void clear() {
        stop();
        fn_ = nullptr;
        intervalMs_ = 0;
        repeating_ = false;
    }

    // 一次性延迟触发，不需要持有对象（对齐 QTimer::singleShot）。
    // 注意它同样跑在 UI 线程：捕获的对象可能已经没了，要用 guard 判一下。
    static void singleShot(int intervalMs, std::function<void()> fn) {
        if (!fn) return;
        Application::instance().startTimer(intervalMs, std::move(fn));
    }

    bool isActive() const { return id_ != 0; }
    bool isRepeating() const { return repeating_; }
    int interval() const { return intervalMs_; }

private:
    void arm() {
        if (intervalMs_ <= 0 || !fn_) return;
        const unsigned token = gen_;
        id_ = Application::instance().startTimer(intervalMs_, [this, token] {
            id_ = 0;
            if (gen_ != token) return;   // 已被 stop()/restart() 换代，这次作废
            // 拷一份再调：回调里 stop()/clear()/换回调都不影响正在执行的这一份。
            std::function<void()> fn = fn_;
            if (fn) fn();
            if (gen_ == token && repeating_ && fn_) arm();   // 周期：干完活再续期
        });
    }

    int id_ = 0;
    int intervalMs_ = 0;
    bool repeating_ = false;
    unsigned gen_ = 0;
    std::function<void()> fn_;
};

} // namespace nui
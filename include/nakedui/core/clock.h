// NakedUI - 时间戳与耗时测量
//
// 和 timer.h 的区别（两者不是一回事，别混用）：
//   · nui::Timer        —— "过 N 毫秒叫我一下"，跑在 UI 消息泵里，精度是"不早于"，
//                          会受消息队列拥堵影响。给节拍、防抖、自动滚动用。
//   · nui::nowMs / Stopwatch —— "刚才那段代码花了多久"，直接读 steady_clock，
//                          不经过消息泵、不会被 UI 卡顿污染。给性能统计、bench、
//                          帧预算判断用。
//
// 为什么放在库里而不是各工程自己抄一段 std::chrono：
//   Renderer::stats() 的 prepareMs/rasterMs、bench 的每档计时、调用方的帧预算，
//   三处口径必须一致（都是 steady_clock 毫秒、都是 double），否则数字对不上。
#pragma once

#include <chrono>
#include <cstdint>

namespace nui {

// 单调毫秒（进程启动以来的任意原点，只能相减，不能当墙上时间）
inline double nowMs() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

// 整数版：给"salt/序列号/粗粒度时间戳"用，避免 double 参与哈希
inline int64_t nowMsInt() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

// RAII 计时器：析构时把耗时记到目标变量（默认丢弃）
//
//   double ms = 0;
//   { nui::Stopwatch sw(&ms); doWork(); }
//   // ms 已填好
//
//   if (nui::Stopwatch sw; sw.elapsedMs() > 8.0) skipFrame();
class Stopwatch {
public:
    Stopwatch() : t0_(Clock::now()) {}
    explicit Stopwatch(double* sinkMs) : t0_(Clock::now()), sink_(sinkMs) {}
    ~Stopwatch() {
        if (sink_) *sink_ = elapsedMs();
    }

    Stopwatch(const Stopwatch&) = delete;
    Stopwatch& operator=(const Stopwatch&) = delete;

    double elapsedMs() const {
        return std::chrono::duration<double, std::milli>(Clock::now() - t0_).count();
    }

    // 分段：返回距上次 restart 的毫秒数，并把起点挪到现在（量"每阶段各多久"）
    double lapMs() {
        const auto t = Clock::now();
        const double ms = std::chrono::duration<double, std::milli>(t - t0_).count();
        t0_ = t;
        return ms;
    }

    void restart() { t0_ = Clock::now(); }

private:
    using Clock = std::chrono::steady_clock;
    Clock::time_point t0_;
    double* sink_ = nullptr;
};

} // namespace nui

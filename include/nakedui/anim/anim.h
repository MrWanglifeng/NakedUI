// NakedUI - 动画：属性 tween（值层）
//
// 三条硬规则（都来自实测，不要改）：
//   1. 目标用**指针**取址：没有属性名字符串、没有反射、没有哈希查找。
//   2. 插值走 `anim::lerp` 重载，Color 在**预乘空间**插值（直通 alpha 会中间帧发灰）。
//   3. 动画中的控件**跳过图层缓存**：每帧内容都变，建层等于白付一次 blit 带宽。
//
// 驱动不另建时钟：Application 的帧回调里 tickAll(dtMs)，没人动就返回 false，
// 平台层随即睡在消息队列上（CPU 0%）。
#pragma once

#include "nakedui/core/color.h"
#include "easing.h"
#include "nakedui/graphics/geometry.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace nui {

class Widget;

namespace anim {

// ---------------------------------------------------------------- 插值

template <class T>
inline T lerp(const T& a, const T& b, float t) {
    return static_cast<T>(a + (b - a) * t);
}

inline int lerp(int a, int b, float t) { return static_cast<int>(a + (b - a) * t + (t >= 0.f ? 0.5f : -0.5f)); }
inline float lerp(float a, float b, float t) { return a + (b - a) * t; }

// 预乘空间的颜色插值：半透明过渡时中间帧不会偏灰
Color lerp(const Color& a, const Color& b, float t);
inline Point lerp(const Point& a, const Point& b, float t) {
    return Point(lerp(a.x, b.x, t), lerp(a.y, b.y, t));
}
inline Rect lerp(const Rect& a, const Rect& b, float t) {
    return Rect(lerp(a.x, b.x, t), lerp(a.y, b.y, t), lerp(a.w, b.w, t), lerp(a.h, b.h, t));
}

// ---------------------------------------------------------------- 基类

enum class Loop { Once, Forever };

class Animation {
public:
    Animation() = default;
    virtual ~Animation();

    Animation(const Animation&) = delete;
    Animation& operator=(const Animation&) = delete;

    // 挂到控件上：tick 时自动 update()，并在这段时间内禁用该控件的图层缓存
    Animation* attach(Widget* w);
    Widget* owner() const { return owner_; }

protected:
    // 在 anim.cpp 里定义（那里有完整的 Widget）：头文件只留前置声明
    void repaintOwner();

public:

    Animation* setDelay(int ms) {
        delayMs_ = ms < 0 ? 0 : ms;
        return this;
    }
    Animation* setLoop(Loop loop) {
        loop_ = loop;
        return this;
    }
    Animation* setLoopCount(int times) {  // 1 = 播一次
        loopCount_ = times < 1 ? 1 : times;
        loop_ = Loop::Once;
        return this;
    }
    Animation* setReverse(bool on) {
        reverse_ = on;
        return this;
    }
    Animation* onFinished(std::function<void()> fn) {
        finished_ = std::move(fn);
        return this;
    }

    // 注册到全局列表并开始推进（重复 start 无副作用）
    void start();
    // 立即停止并移出列表（不会触发 onFinished）
    void stop();
    bool isRunning() const { return running_; }
    // 0..1 的播放进度（含 delay）
    float progress() const;

    // 返回 false 表示播完；由全局调度器调用
    virtual bool tick(double dtMs) = 0;

    // ---- 对象池协议（内部用，宿主别碰）----
    // tween() 归还对象复用，避免"一次 hover 一次 new/delete"。
    // pooled() 为真的对象在摘链后走 recycle()（回池）而不是 delete；
    // 宿主自己 new 的 Animation 保持原契约（摘链即销毁）。
    virtual bool pooled() const { return false; }
    virtual void recycle() {}

protected:
    // 一次播放跨度的真实时长（毫秒）
    virtual double durationMs() const = 0;
    virtual const void* targetAddress() const { return nullptr; }

    Widget* owner_ = nullptr;
    int delayMs_ = 0;
    Loop loop_ = Loop::Once;
    int loopCount_ = 1;
    int playedLoops_ = 0;
    bool reverse_ = false;
    bool running_ = false;
    double elapsed_ = 0.0;
    std::function<void()> finished_;

private:
    void advance(double dtMs, bool finish);

    friend bool tickAll(double dtMs);
    friend void finishAll();
    friend void cancelFor(const Widget* w);
    friend void stopTransition(const Widget* owner, const void* target);
};

// ---------------------------------------------------------------- Tween

template <class T>
class Tween;

// 每种目标类型一条复用池：池里的对象已是"擦干净的空壳"，
// tween() 直接从池里捞，播完自动回池 —— 稳态下 0 次堆分配。
template <class T>
std::vector<std::unique_ptr<Tween<T>>>& tweenPool() {
    static std::vector<std::unique_ptr<Tween<T>>> pool;
    return pool;
}

template <class T>
class Tween : public Animation {
public:
    Tween(T* target, T from, T to, int ms, Easing easing = Easing())
        : target_(target), from_(from), to_(to), ms_(ms < 1 ? 1 : ms), easing_(easing) {}

    const Easing& easing() const { return easing_; }
    void setEasing(const Easing& e) { easing_ = e; }

    // 池复用入口：把一条用完的 tween 重置成新的一条（不碰 owner，attach 时再挂）
    void reset(T* target, T from, T to, int ms, Easing easing) {
        target_ = target;
        from_ = from;
        to_ = to;
        ms_ = ms < 1 ? 1 : ms;
        easing_ = easing;
    }

    bool pooled() const override { return true; }

    void recycle() override {
        // 这里要擦得比 reset 更彻底：延迟/循环/回调/计时都不能带进下一条动画。
        // 注意最后才能把自己塞回池，之后 this 可能立刻被别的 tween() 复用。
        target_ = nullptr;
        from_ = T{};
        to_ = T{};
        ms_ = 1;
        easing_ = Easing();
        owner_ = nullptr;
        delayMs_ = 0;
        loop_ = Loop::Once;
        loopCount_ = 1;
        playedLoops_ = 0;
        reverse_ = false;
        running_ = false;
        elapsed_ = 0.0;
        finished_ = nullptr;
        tweenPool<T>().emplace_back(this);
    }

    bool tick(double dtMs) override {
        if (!target_) return false;
        if (delayMs_ > 0) {
            const double afterDelay = elapsed_ + dtMs - delayMs_;
            if (afterDelay < 0.0) {
                elapsed_ += dtMs;
                return true;
            }
            elapsed_ = 0.0;
            dtMs = afterDelay;
            delayMs_ = 0;
        }
        elapsed_ += dtMs;
        double u = elapsed_ / static_cast<double>(ms_);
        if (u >= 1.0) {
            if (loop_ == Loop::Forever || playedLoops_ + 1 < loopCount_) {
                ++playedLoops_;
                elapsed_ = 0.0;
                u = 0.0;
                apply(reverse_ ? 1.f : 0.f);
            } else {
                apply(1.f);
                notifyOwner();
                return false;
            }
        }
        apply(static_cast<float>(u));
        notifyOwner();
        return true;
    }

protected:
    double durationMs() const override { return ms_; }
    const void* targetAddress() const override { return target_; }

private:
    void apply(float raw) {
        const float t = reverse_ ? 1.f - raw : raw;
        if (!target_) return;
        if (t <= 0.f) {
            *target_ = from_;
        } else if (t >= 1.f) {
            *target_ = to_;  // 收尾精确落点：不要靠 lerp(t=1) 的浮点结果
        } else {
            *target_ = lerp(from_, to_, easing_.valid() ? easing_(t) : t);
        }
    }
    // 在 anim.cpp 里定义：这里只留 Widget 前置声明，避免头文件互相包含
    void notifyOwner() { repaintOwner(); }

    T* target_ = nullptr;
    T from_{};
    T to_{};
    int ms_ = 1;
    Easing easing_;
};

// 便捷构造：目标指针 + 起止值 + 时长 + 曲线。
// **返回值只为链式调用**（->attach(w)->start()），不要保存：播完对象会回池被复用。
template <class T>
Tween<T>* tween(T* target, T from, T to, int ms, Easing easing = Easing()) {
    auto& pool = tweenPool<T>();
    if (!pool.empty()) {
        std::unique_ptr<Tween<T>> up = std::move(pool.back());
        pool.pop_back();
        Tween<T>* t = up.release();
        t->reset(target, from, to, ms, easing);
        return t;
    }
    return new Tween<T>(target, from, to, ms, easing);
}

void stopTransition(const Widget* owner, const void* target);
bool allowsMotion(const Widget* owner);

template <class T>
void transition(Widget* owner, T& value, T target, int ms, Easing easing = Easing()) {
    stopTransition(owner, &value);
    if (value == target) return;
    if (ms <= 0 || !allowsMotion(owner)) {
        value = target;
        return;
    }
    tween(&value, value, target, ms, easing)->attach(owner)->start();
}

// ---------------------------------------------------------------- 全局调度

// 推进所有活跃动画；返回 true 表示"还有人要下一帧"
bool tickAll(double dtMs);
// 把所有活跃动画一次推到终点（关闭动画时用）。Loop::Forever 的停在当前帧。
void finishAll();
// 控件析构时调用，摘掉所有指向它的动画（避免悬空指针）
void cancelFor(const Widget* w);
int activeCount();

// dt 上限：卡顿/断点后不要一帧跳完整个动画
// 单帧最多推进 1/30 s：掉帧/卡顿后宁可让动画多走几帧，也不能一个 tick 把短动画直接吞到终态。
constexpr double kMaxFrameDeltaMs = 100.0;

// ---------------------------------------------------------------- 预设

namespace presets {

// 淡入：opacity 0 → 1
Animation* fadeIn(Widget* w, int ms);
// 淡出：结束后回调（典型用法是关浮层）
Animation* fadeOut(Widget* w, int ms, std::function<void()> onDone = {});

} // namespace presets
} // namespace anim
} // namespace nui

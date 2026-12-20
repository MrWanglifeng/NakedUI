// 页面容器切页过渡（TabWidget / RibbonBar / DockArea / Sidebar 共用）。
// 旧页滑出、新页从另一侧推入：两页使用整页尺寸的位移首尾相接、互不重叠，
// 容器按页面区域裁剪，因此不会出现新旧页半透明叠在一起把背景混花的问题。
// 动画由 anim::tween 驱动，尊重「减少动画」开关。
#pragma once

#include "nakedui/anim/anim.h"
#include "nakedui/core/guard.h"
#include "nakedui/core/widget.h"

#include <functional>

namespace nui::detail {

class PageSlide {
public:
    PageSlide() = default;

    bool running() const { return running_; }
    float progress() const { return t_; }

    // direction > 0 表示前进：旧页向左滑出、新页从右侧滑入；< 0 反之。
    // apply(t) 每帧由容器根据 t 摆放页面；onDone 在动画收尾时把页面落到终态。
    void start(Widget* owner, Widget* oldPage, Widget* newPage, int direction, int distance, int ms,
               Easing ease, std::function<void(float)> apply, std::function<void()> onDone) {
        if (running_) finish();
        if (!owner) return;
        ownerG_ = owner->guard();
        ownerPtr_ = owner;
        oldG_ = oldPage ? oldPage->guard() : Guard();
        newG_ = newPage ? newPage->guard() : Guard();
        apply_ = std::move(apply);
        done_ = std::move(onDone);
        distance_ = distance;
        // 旧页在动画中保留自身启用态/绘制外观，不做置灰处理（置灰会破坏滑出画面的观感）。
        if (ms <= 0 || !anim::allowsMotion(owner) || !oldPage || !newPage) {
            t_ = 1.f;
            running_ = false;
            if (apply_ && ownerG_.alive()) apply_(1.f);
            if (done_) {
                auto fn = std::move(done_);
                fn();
            }
            apply_ = nullptr;
            return;
        }
        t_ = 0.f;
        running_ = true;
        if (apply_) apply_(0.f);
        anim::stopTransition(owner, &t_);
        anim::tween(&t_, 0.f, 1.f, ms, ease)
            ->attach(owner)
            ->onFinished([this] {
                t_ = 1.f;
                running_ = false;
                if (apply_ && ownerG_.alive()) apply_(1.f);
                if (done_) {
                    auto fn = std::move(done_);
                    fn();
                }
                apply_ = nullptr;
            })
            ->start();
    }

    // 立即收尾（连点切页或被外部打断时）：停掉 tween 并把页面落到终态。
    void finish() {
        if (running_ && ownerG_.alive() && ownerPtr_) {
            anim::stopTransition(ownerPtr_, &t_);
        }
        if (!running_) return;
        running_ = false;
        t_ = 1.f;
        if (apply_ && ownerG_.alive()) apply_(1.f);
        if (done_) {
            auto fn = std::move(done_);
            fn();
        }
        apply_ = nullptr;
    }

    // 每帧调用（可在容器 paint() 开头）：按当前进度摆放页面。
    void update() {
        if (running_ && apply_ && ownerG_.alive()) apply_(t_);
    }

    int distance() const { return distance_; }

private:
    Guard ownerG_;
    Widget* ownerPtr_ = nullptr;
    Guard oldG_;
    Guard newG_;
    std::function<void(float)> apply_;
    std::function<void()> done_;
    float t_ = 1.f;
    int distance_ = 0;
    bool running_ = false;
};

// 计算滑动偏移（逻辑 dp）。
inline int pageSlideOffset(const PageSlide& s, float t, int direction) {
    const float remain = 1.f - t;
    return static_cast<int>((direction >= 0 ? -1.f : 1.f) * remain * static_cast<float>(s.distance()));
}

} // namespace nui::detail
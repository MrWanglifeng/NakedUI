#include "nakedui/anim/anim.h"

#include "nakedui/core/widget.h"

#include <algorithm>

namespace nui {
namespace anim {

namespace {

// 全局活跃动画表。用 unique_ptr 持有，保证"动画自己 stop 自己"时对象也不会当场销毁。
std::vector<std::unique_ptr<Animation>>& registry() {
    static std::vector<std::unique_ptr<Animation>> list;
    return list;
}

double& lastDeltaMs() {
    static double v = 0.0;
    return v;
}

// 从活跃表里摘出并释放一个动画。调用前必须已完成 endAnimating 等副作用。
// pooled() 的对象不销毁，回池复用；宿主自己 new 的仍按原契约 delete。
void releaseOne(std::vector<std::unique_ptr<Animation>>& list, Animation* a) {
    if (!a) return;
    std::unique_ptr<Animation> keep;
    for (size_t i = 0; i < list.size(); ++i) {
        if (list[i].get() == a) {
            keep = std::move(list[i]);
            list.erase(list.begin() + static_cast<std::ptrdiff_t>(i));
            break;
        }
    }
    if (keep && keep->pooled()) {
        Animation* raw = keep.release();
        raw->recycle();   // 之后 raw 可能立刻被 tween() 复用，不能再碰
    }
}

} // namespace

Color lerp(const Color& a, const Color& b, float t) {
    if (t <= 0.f) return a;
    if (t >= 1.f) return b;
    // 预乘空间插值：半透明 → 不透明的过渡不会在中间帧"透出底色"
    const float aa = static_cast<float>(a.a) / 255.f;
    const float ba = static_cast<float>(b.a) / 255.f;
    const float oa = aa + (ba - aa) * t;
    const auto mix = [&](uint8_t ca, uint8_t cb) {
        const float pa = static_cast<float>(ca) * aa;
        const float pb = static_cast<float>(cb) * ba;
        const float pv = pa + (pb - pa) * t;
        const float v = oa <= 1e-6f ? 0.f : pv / oa;
        return static_cast<uint8_t>(v + 0.5f);
    };
    return Color(mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b),
                 static_cast<uint8_t>(oa * 255.f + 0.5f));
}

Animation::~Animation() = default;

Animation* Animation::attach(Widget* w) {
    owner_ = w;
    if (w) w->beginAnimating();
    return this;
}

void Animation::repaintOwner() {
    if (owner_) owner_->update();
}

float Animation::progress() const {
    const double d = durationMs();
    if (d <= 0.0) return 1.f;
    const double u = elapsed_ / d;
    return static_cast<float>(u < 0.0 ? 0.0 : (u > 1.0 ? 1.0 : u));
}

void Animation::start() {
    if (running_) return;
    running_ = true;
    auto& list = registry();
    for (const auto& a : list) {
        if (a.get() == this) return;  // 已经在表里
    }
    list.emplace_back(this);
}

void Animation::stop() {
    if (!running_) return;
    running_ = false;
    Widget* o = owner_;
    owner_ = nullptr;
    if (o) o->endAnimating();
    // 先摘链再回收：回收后 this 可能被别人复用，不能再碰成员
    releaseOne(registry(), this);
}

bool tickAll(double dtMs) {
    if (dtMs <= 0.0) return !registry().empty();
    // 掉帧/断点保护：一帧最多推进 100 ms，否则动画会"瞬移"
    if (dtMs > kMaxFrameDeltaMs) dtMs = kMaxFrameDeltaMs;
    lastDeltaMs() = dtMs;

    auto& list = registry();
    if (list.empty()) return false;

    // 先推进（可能有人在 tick 里 start 新动画，所以不缓存 size）
    std::vector<Animation*> done;
    const size_t n = list.size();
    for (size_t i = 0; i < n && i < list.size(); ++i) {
        Animation* a = list[i].get();
        if (!a || !a->running_) continue;
        if (!a->tick(dtMs)) done.push_back(a);
    }

    // 收尾统一在遍历之后做：回调里可能 again start/stop，不能边遍历边改表
    for (Animation* a : done) {
        a->running_ = false;
        if (a->owner_) a->owner_->endAnimating();
        auto fn = a->finished_;
        // 回调放在回收之前：fn 里若再发起 tween，不该复用"刚死、fn 还闭着它状态"的对象
        if (fn) fn();
        releaseOne(list, a);
    }
    return !registry().empty();
}

void cancelFor(const Widget* w) {
    auto& list = registry();
    for (size_t i = 0; i < list.size();) {
        Animation* a = list[i].get();
        if (a && a->owner_ == w) {
            a->running_ = false;
            a->owner_ = nullptr;  // 不再回调 endAnimating：控件正在析构
            releaseOne(list, a);  // 摘链 + 池化（不会碰 owner_）
            continue;
        }
        ++i;
    }
}

int activeCount() { return static_cast<int>(registry().size()); }

// 一次性把所有 tween 推到终点（关动画时用）。
// 这里的 dt 刻意不走 tickAll 的 100ms 夹取：关闭动画的语义是"直接到终态"，
// 不是"快进播放"。无限循环的动画停在当前帧，否则会永远推不完。
void finishAll() {
    auto& list = registry();
    if (list.empty()) return;
    std::vector<Animation*> snapshot;
    snapshot.reserve(list.size());
    for (const auto& a : list) snapshot.push_back(a.get());

    std::vector<Animation*> done;
    for (Animation* a : snapshot) {
        if (!a || !a->running_) continue;
        if (!a->tick(1e6)) done.push_back(a);
        else a->stop();   // Loop::Forever：停在这里，不再循环
    }
    for (Animation* a : done) {
        a->running_ = false;
        if (a->owner_) a->owner_->endAnimating();
        auto fn = a->finished_;
        if (fn) fn();
        releaseOne(list, a);
    }
}

namespace presets {

namespace {

class FadeAnim : public Animation {
public:
    FadeAnim(float from, float to, int ms, std::function<void()> onDone) : from_(from), to_(to), ms_(ms) {
        if (onDone) onFinished(std::move(onDone));
    }
    bool tick(double dtMs) override {
        elapsed_ += dtMs;
        const double u = elapsed_ / static_cast<double>(ms_);
        if (!owner_) return false;
        if (u >= 1.0) {
            owner_->setOpacity(to_);
            return false;
        }
        owner_->setOpacity(from_ + (to_ - from_) * static_cast<float>(u));
        return true;
    }

protected:
    double durationMs() const override { return ms_; }

private:
    float from_ = 0.f;
    float to_ = 1.f;
    int ms_ = 150;
};

} // namespace

Animation* fadeIn(Widget* w, int ms) {
    if (!w) return nullptr;
    w->setOpacity(0.f);
    auto* a = new FadeAnim(0.f, 1.f, ms, {});
    a->attach(w)->start();
    return a;
}

Animation* fadeOut(Widget* w, int ms, std::function<void()> onDone) {
    if (!w) return nullptr;
    auto* a = new FadeAnim(w->opacity(), 0.f, ms, std::move(onDone));
    a->attach(w)->start();
    return a;
}

} // namespace presets
} // namespace anim
} // namespace nui
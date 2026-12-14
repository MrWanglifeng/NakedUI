// NakedUI - 缓动曲线
//
// 轻量结构：一个函数指针 + 4 个参数。可拷贝、可比较、可存进 token 表，
// 不引入虚函数、不引入 std::function（每帧每条动画都要调用，这里省的是内联机会）。
//
// 内置曲线只用初等函数；cubicBezier 用牛顿迭代求根，最多 8 次，失败退回三分法。
#pragma once

namespace nui {

struct Easing {
    using Fn = float (*)(float t, const float* p);

    Fn fn = nullptr;
    float p[4] = {0.f, 0.f, 0.f, 0.f};

    Easing() = default;
    Easing(Fn f, float a = 0.f, float b = 0.f, float c = 0.f, float d = 0.f) {
        fn = f;
        p[0] = a;
        p[1] = b;
        p[2] = c;
        p[3] = d;
    }

    bool valid() const { return fn != nullptr; }

    // 值比较：Style 是纯值类型、按值比较来决定要不要重新解析，
    // 曲线作为 Style 字段就必须可比（否则换曲线不刷新）。
    bool operator==(const Easing& o) const {
        return fn == o.fn && p[0] == o.p[0] && p[1] == o.p[1] && p[2] == o.p[2] && p[3] == o.p[3];
    }
    bool operator!=(const Easing& o) const { return !(*this == o); }

    float operator()(float t) const {
        if (!fn) return t;
        if (t <= 0.f) t = 0.f;
        if (t >= 1.f) t = 1.f;
        return fn(t, p);
    }
};

// 内置曲线。全部满足 f(0)=0、f(1)=1（弹性/回弹会短暂越界，这是有意的）。
namespace ease {

Easing linear();
Easing inQuad();
Easing outQuad();
Easing inOutQuad();
Easing inCubic();
Easing outCubic();
Easing inOutCubic();
Easing outQuart();
Easing outExpo();
Easing inExpo();
Easing outBack();     // 略过冲，用于"弹出"
Easing outBack(float overshoot);  // 自定义过冲幅度（1.70158 是默认值）
Easing outElastic();  // 明显回弹，用于强调
Easing outBounce();
Easing stepEnd();     // 离散：t<1 保持 0，到点直接跳 1（对应"布局属性用 step 过渡"）

// CSS 风格的四参数贝塞尔：cubicBezier(0.4, 0, 0.2, 1) 之类
Easing cubicBezier(float x1, float y1, float x2, float y2);

} // namespace ease
} // namespace nui
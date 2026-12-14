#include "nakedui/anim/easing.h"

#include <cmath>

namespace nui {
namespace ease {

namespace {

constexpr float kPi = 3.14159265358979323846f;

float fLinear(float t, const float*) { return t; }

float fInQuad(float t, const float*) { return t * t; }
float fOutQuad(float t, const float*) { return t * (2.f - t); }
float fInOutQuad(float t, const float*) {
    return t < 0.5f ? 2.f * t * t : -1.f + (4.f - 2.f * t) * t;
}

float fInCubic(float t, const float*) { return t * t * t; }
float fOutCubic(float t, const float*) {
    const float u = t - 1.f;
    return u * u * u + 1.f;
}
float fInOutCubic(float t, const float*) {
    return t < 0.5f ? 4.f * t * t * t : 1.f - std::pow(-2.f * t + 2.f, 3.f) * 0.5f;
}

float fOutQuart(float t, const float*) {
    const float u = 1.f - t;
    return 1.f - u * u * u * u;
}

float fOutExpo(float t, const float*) {
    if (t >= 1.f) return 1.f;
    return 1.f - std::pow(2.f, -10.f * t);
}
float fInExpo(float t, const float*) {
    if (t <= 0.f) return 0.f;
    return std::pow(2.f, 10.f * (t - 1.f));
}

float fOutBack(float t, const float* p) {
    const float c1 = p[0] > 0.f ? p[0] : 1.70158f;  // 过冲幅度
    const float u = t - 1.f;
    return 1.f + (c1 + 1.f) * u * u * u + c1 * u * u;
}

float fOutElastic(float t, const float* p) {
    const float amp = p[0] > 0.f ? p[0] : 1.f;
    if (t <= 0.f) return 0.f;
    if (t >= 1.f) return 1.f;
    const float c4 = (2.f * kPi) / 3.f;
    return std::pow(2.f, -10.f * t) * std::sin((t * 10.f - 0.75f) * c4) * amp + 1.f * amp;
}

float fOutBounce(float t, const float*) {
    const float n1 = 7.5625f;
    const float d1 = 2.75f;
    if (t < 1.f / d1) return n1 * t * t;
    if (t < 2.f / d1) {
        t -= 1.5f / d1;
        return n1 * t * t + 0.75f;
    }
    if (t < 2.5f / d1) {
        t -= 2.25f / d1;
        return n1 * t * t + 0.9375f;
    }
    t -= 2.625f / d1;
    return n1 * t * t + 0.984375f;
}

float fStepEnd(float t, const float*) { return t >= 1.f ? 1.f : 0.f; }

// ---- 三次贝塞尔：x(u) 反解 u，再求 y(u) ----

float bezierAxis(float u, float p1, float p2) {
    const float v = 1.f - u;
    // P0 = 0, P3 = 1
    return 3.f * v * v * u * p1 + 3.f * v * u * u * p2 + u * u * u;
}

float fBezier(float x, const float* p) {
    const float x1 = p[0], y1 = p[1], x2 = p[2], y2 = p[3];
    if (x <= 0.f) return 0.f;
    if (x >= 1.f) return 1.f;
    // 牛顿迭代：x 对 u 的导数用解析式
    float u = x;
    for (int i = 0; i < 8; ++i) {
        const float v = 1.f - u;
        const float cur = 3.f * v * v * u * x1 + 3.f * v * u * u * x2 + u * u * u;
        const float err = cur - x;
        if (std::fabs(err) < 1e-4f) break;
        const float d = 3.f * v * v * x1 + 6.f * v * u * (x2 - x1) + 3.f * u * u * (1.f - x2);
        if (std::fabs(d) < 1e-6f) break;
        u -= err / d;
        if (u < 0.f) u = 0.f;
        if (u > 1.f) u = 1.f;
    }
    return bezierAxis(u, y1, y2);
}

} // namespace

Easing linear() { return Easing(fLinear); }
Easing inQuad() { return Easing(fInQuad); }
Easing outQuad() { return Easing(fOutQuad); }
Easing inOutQuad() { return Easing(fInOutQuad); }
Easing inCubic() { return Easing(fInCubic); }
Easing outCubic() { return Easing(fOutCubic); }
Easing inOutCubic() { return Easing(fInOutCubic); }
Easing outQuart() { return Easing(fOutQuart); }
Easing outExpo() { return Easing(fOutExpo); }
Easing inExpo() { return Easing(fInExpo); }
Easing stepEnd() { return Easing(fStepEnd); }

Easing outBack() { return Easing(fOutBack, 1.70158f); }
Easing outBack(float overshoot) { return Easing(fOutBack, overshoot); }
Easing outElastic() { return Easing(fOutElastic, 1.f); }
Easing outBounce() { return Easing(fOutBounce); }

Easing cubicBezier(float x1, float y1, float x2, float y2) { return Easing(fBezier, x1, y1, x2, y2); }

} // namespace ease
} // namespace nui
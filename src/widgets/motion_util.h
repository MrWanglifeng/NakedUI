// 内部动效小工具：统一走 anim::transition，自动尊重「减少动画」开关。
#pragma once

#include "nakedui/anim/anim.h"
#include "nakedui/core/color_util.h"
#include "nakedui/theme/style.h"

namespace nui::detail {

inline void animate01(Widget* owner, float& value, bool on, const Motion& m) {
    anim::transition(owner, value, on ? 1.f : 0.f, m.ms, m.ease);
}

inline void animateTo01(Widget* owner, float& value, float target, const Motion& m) {
    anim::transition(owner, value, target, m.ms, m.ease);
}

// 进入一个新项（或从另一项滑过来）时强制从 0 开始淡入：
// 多个项共用同一个 hover01_ 时，从 A 滑到 B 的目标同样是 1，直接走 transition
// 会因为 value == target 早退，B 一出现就是全亮 —— 看起来完全没有淡入。
inline void fadeIn01(Widget* owner, float& value, const Motion& m) {
    anim::stopTransition(owner, &value);
    if (m.ms <= 0 || !anim::allowsMotion(owner)) {
        value = 1.f;
        return;
    }
    value = 0.f;
    anim::tween(&value, 0.f, 1.f, m.ms, m.ease)->attach(owner)->start();
}

inline Color mix01(Color from, Color to, float t) {
    if (t <= 0.001f) return from;
    if (t >= 0.999f) return to;
    return mixColor(from, to, t);
}

} // namespace nui::detail
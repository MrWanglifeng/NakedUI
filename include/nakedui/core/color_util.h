// NakedUI - 颜色派生与对比度（样式系统的工具函数）
//
// 设计取舍：派生色一律在**直通 alpha 的 sRGB 空间**里算，不做线性化。
// 理由和渐变插值一致——视觉工具（Figma / PS）的 lighten/darken 都是这么算的，
// 设计师给的色板也是按这个预期挑的。真正的线性合成只发生在光栅器的混合阶段。
#pragma once

#include "color.h"

#include <cmath>

namespace nui {

// 与白混合：k=0 原色，k=1 纯白
inline Color lighten(const Color& c, float k) {
    if (k <= 0.f) return c;
    if (k > 1.f) k = 1.f;
    const auto mix = [k](uint8_t v) { return static_cast<uint8_t>(v + (255 - v) * k + 0.5f); };
    return Color(mix(c.r), mix(c.g), mix(c.b), c.a);
}

// 与黑混合：k=0 原色，k=1 纯黑
inline Color darken(const Color& c, float k) {
    if (k <= 0.f) return c;
    if (k > 1.f) k = 1.f;
    const auto mix = [k](uint8_t v) { return static_cast<uint8_t>(v * (1.f - k) + 0.5f); };
    return Color(mix(c.r), mix(c.g), mix(c.b), c.a);
}

// 两色按 t 混合（含 alpha 通道），等价于 Color::lerp 的命名版
inline Color mixColor(const Color& a, const Color& b, float t) { return Color::lerp(a, b, t); }

// 前景叠在背景上（直通 alpha 合成），用于"半透明色算出一个实色"
inline Color blendOver(const Color& fg, const Color& bg) {
    const int fa = fg.a;
    if (fa >= 255) return fg;
    if (fa <= 0) return bg;
    const int ba = bg.a;
    const int outA = fa + ba * (255 - fa) / 255;
    const auto mix = [&](uint8_t f, uint8_t b) {
        const int num = f * fa * 255 + b * ba * (255 - fa);
        return static_cast<uint8_t>(num / (255 * (outA > 0 ? outA : 1)));
    };
    return Color(mix(fg.r, bg.r), mix(fg.g, bg.g), mix(fg.b, bg.b), static_cast<uint8_t>(outA));
}

inline Color withAlpha(const Color& c, int alpha) {
    const int v = alpha < 0 ? 0 : (alpha > 255 ? 255 : alpha);
    return Color(c.r, c.g, c.b, static_cast<uint8_t>(v));
}

// ---- WCAG 对比度（只用于调试自检，不进帧循环）----

inline float srgbToLinearChannel(float v) {
    return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
}

inline float relativeLuminance(const Color& c) {
    const float r = srgbToLinearChannel(static_cast<float>(c.r) / 255.f);
    const float g = srgbToLinearChannel(static_cast<float>(c.g) / 255.f);
    const float b = srgbToLinearChannel(static_cast<float>(c.b) / 255.f);
    return 0.2126f * r + 0.7152f * g + 0.0722f * b;
}

// 1.0 = 完全同色，21.0 = 纯黑对纯白。正文建议 >= 4.5，大字 >= 3.0
inline float contrastRatio(const Color& fg, const Color& bg) {
    const float l1 = relativeLuminance(fg);
    const float l2 = relativeLuminance(bg);
    const float hi = l1 > l2 ? l1 : l2;
    const float lo = l1 > l2 ? l2 : l1;
    return (hi + 0.05f) / (lo + 0.05f);
}

// 品牌色上的文字/记号该用白还是黑。
//
// 这里**不是**单纯比对比度取高的那个：中蓝色（如 0x4C8DFF）上白字的对比度是 3.2:1、
// 黑字是 6.6:1，按 WCAG 纯算术会选黑——但界面上"蓝底 + 黑勾"会读成"没勾上"，
// 视觉上也发脏；Office / WPS / Fluent 在强调色上用的是白勾白字。
// 所以规则改成"白优先"：白字对比度只要不低于 minWhiteContrast（默认 2:1）就用白，
// 只有浅黄、浅青这类亮底让白字彻底看不清时才退成黑。
inline Color readableOn(const Color& bg, float minWhiteContrast = 2.0f) {
    const Color white(255, 255, 255, 255);
    const Color black(0, 0, 0, 255);
    return contrastRatio(white, bg) >= minWhiteContrast ? white : black;
}

} // namespace nui
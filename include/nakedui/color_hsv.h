// NakedUI - HSV 颜色模型（取色系的公共口径）
//
// 只做"颜色空间换算"这一件事，不依赖窗口/画布：单测、宿主脚本、面板都能用。
// 口径：
//   · h ∈ [0, 360)，s / v ∈ [0, 1]；
//   · 换算是无损近似：hsvToRgb(rgbToHsv(c)) 每个通道误差不超过 1（见 colorpicker_test）；
//   · alpha 不进 HSV，自己单独带着走 —— 半透明色在取色器里是"色相/明度 + 一个 A"。
#pragma once

#include "color.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace nui {

struct Hsv {
    float h = 0.f;  // 色相，度
    float s = 0.f;  // 饱和度 0..1
    float v = 0.f;  // 明度 0..1

    constexpr Hsv() = default;
    constexpr Hsv(float hh, float ss, float vv) : h(hh), s(ss), v(vv) {}
};

inline Hsv rgbToHsv(const Color& c) {
    const float r = static_cast<float>(c.r) / 255.f;
    const float g = static_cast<float>(c.g) / 255.f;
    const float b = static_cast<float>(c.b) / 255.f;
    const float mx = std::max(r, std::max(g, b));
    const float mn = std::min(r, std::min(g, b));
    const float d = mx - mn;

    Hsv o;
    o.v = mx;
    o.s = mx <= 0.f ? 0.f : d / mx;
    if (d <= 0.f) {
        o.h = 0.f;  // 灰阶没有色相，取 0 由调用方决定"保留上一次的 h"
        return o;
    }
    float h;
    if (mx == r) {
        h = 60.f * ((g - b) / d);
        if (h < 0.f) h += 360.f;
    } else if (mx == g) {
        h = 60.f * ((b - r) / d + 2.f);
    } else {
        h = 60.f * ((r - g) / d + 4.f);
    }
    o.h = h;
    return o;
}

inline Color hsvToRgb(const Hsv& hsv, int alpha = 255) {
    float h = std::fmod(hsv.h, 360.f);
    if (h < 0.f) h += 360.f;
    const float s = std::clamp(hsv.s, 0.f, 1.f);
    const float v = std::clamp(hsv.v, 0.f, 1.f);

    const float c = v * s;
    const float x = c * (1.f - std::fabs(std::fmod(h / 60.f, 2.f) - 1.f));
    const float m = v - c;
    float r = 0.f, g = 0.f, b = 0.f;
    const int seg = static_cast<int>(h / 60.f) % 6;
    switch (seg) {
    case 0: r = c; g = x; break;
    case 1: r = x; g = c; break;
    case 2: g = c; b = x; break;
    case 3: g = x; b = c; break;
    case 4: r = x; b = c; break;
    default: r = c; b = x; break;
    }
    const auto to8 = [m](float f) {
        const float t = (f + m) * 255.f;
        const int i = static_cast<int>(t + 0.5f);
        return static_cast<uint8_t>(std::clamp(i, 0, 255));
    };
    return Color(to8(r), to8(g), to8(b), static_cast<uint8_t>(std::clamp(alpha, 0, 255)));
}

// "#RRGGBB" / "RRGGBB" / "#RRGGBBAA" / "RRGGBBAA" —— 取色器的 Hex 输入用。
// 解析失败返回 false，并且不动 out（调用方可以"错了就保留原色"）。
inline bool parseHexColor(const std::string& s, Color* out) {
    std::string t;
    t.reserve(8);
    for (char ch : s) {
        if (ch == '#' || ch == ' ' || ch == '\t') continue;
        t.push_back(ch);
    }
    if (t.size() != 6 && t.size() != 8) return false;
    unsigned v = 0;
    for (char ch : t) {
        int d;
        if (ch >= '0' && ch <= '9') d = ch - '0';
        else if (ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
        else if (ch >= 'A' && ch <= 'F') d = ch - 'A' + 10;
        else return false;
        v = (v << 4) | static_cast<unsigned>(d);
    }
    if (t.size() == 6) {
        if (out) *out = Color::fromHex(v);
    } else {
        if (out) *out = Color(static_cast<uint8_t>((v >> 24) & 0xFF), static_cast<uint8_t>((v >> 16) & 0xFF),
                              static_cast<uint8_t>((v >> 8) & 0xFF), static_cast<uint8_t>(v & 0xFF));
    }
    return true;
}

// 反向：ABGR 无关，输出 "#RRGGBB"（includeAlpha 时 "#RRGGBBAA"，全大写）
inline std::string formatHexColor(const Color& c, bool includeAlpha = false) {
    static const char* kDigits = "0123456789ABCDEF";
    std::string s = "#";
    const uint8_t ch[4] = {c.r, c.g, c.b, c.a};
    const int n = includeAlpha ? 4 : 3;
    for (int i = 0; i < n; ++i) {
        s.push_back(kDigits[ch[i] >> 4]);
        s.push_back(kDigits[ch[i] & 0x0F]);
    }
    return s;
}

} // namespace nui

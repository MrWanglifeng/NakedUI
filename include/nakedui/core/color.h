// NakedUI - 颜色
#pragma once

#include <cstdint>

namespace nui {

struct Color {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t a = 255;

    constexpr Color() = default;
    constexpr Color(uint8_t rr, uint8_t gg, uint8_t bb, uint8_t aa = 255) : r(rr), g(gg), b(bb), a(aa) {}

    static constexpr Color rgb(int rr, int gg, int bb) {
        return Color(static_cast<uint8_t>(rr), static_cast<uint8_t>(gg), static_cast<uint8_t>(bb), 255);
    }
    static constexpr Color rgba(int rr, int gg, int bb, int aa) {
        return Color(static_cast<uint8_t>(rr), static_cast<uint8_t>(gg), static_cast<uint8_t>(bb),
                     static_cast<uint8_t>(aa));
    }
    // 0xRRGGBB
    static constexpr Color fromHex(uint32_t v, int alpha = 255) {
        return Color(static_cast<uint8_t>((v >> 16) & 0xFF), static_cast<uint8_t>((v >> 8) & 0xFF),
                     static_cast<uint8_t>(v & 0xFF), static_cast<uint8_t>(alpha));
    }

    uint32_t rgbValue() const {
        return (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
    }
    uint32_t argbValue() const {
        return (static_cast<uint32_t>(a) << 24) | rgbValue();
    }

    Color withAlpha(int alpha) const { return Color(r, g, b, static_cast<uint8_t>(alpha)); }

    static Color lerp(const Color& c1, const Color& c2, float t);
};

inline bool operator==(const Color& a, const Color& b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

inline Color Color::lerp(const Color& c1, const Color& c2, float t) {
    if (t <= 0.f) return c1;
    if (t >= 1.f) return c2;
    auto mix = [t](int a, int b) { return static_cast<uint8_t>(a + (b - a) * t + 0.5f); };
    return Color(mix(c1.r, c2.r), mix(c1.g, c2.g), mix(c1.b, c2.b), mix(c1.a, c2.a));
}

} // namespace nui
#include "nakedui/graphics/image.h"

namespace nui {

Color pixelColor(const ImageData& img, int x, int y) {
    if (x < 0 || y < 0 || x >= img.width || y >= img.height) return Color(0, 0, 0, 0);
    const uint32_t p = img.at(x, y);
    const uint32_t a = (p >> 24) & 0xFFu;
    if (a == 0) return Color(0, 0, 0, 0);
    // 解预乘（四舍五入，避免 255 变成 254 的累积误差）
    const auto un = [a](uint32_t v) { return static_cast<uint8_t>((v * 255u + a / 2u) / a); };
    return Color(un((p >> 16) & 0xFFu), un((p >> 8) & 0xFFu), un(p & 0xFFu), static_cast<uint8_t>(a));
}

ImageRef makeSolidImage(int w, int h, const Color& c) {
    if (w <= 0 || h <= 0) return nullptr;
    auto img = std::make_shared<ImageData>();
    img->width = w;
    img->height = h;
    const uint32_t a = c.a;
    const uint32_t r = (static_cast<uint32_t>(c.r) * a + 127u) / 255u;
    const uint32_t g = (static_cast<uint32_t>(c.g) * a + 127u) / 255u;
    const uint32_t b = (static_cast<uint32_t>(c.b) * a + 127u) / 255u;
    img->pixels.assign(static_cast<size_t>(w) * static_cast<size_t>(h), (a << 24) | (r << 16) | (g << 8) | b);
    return img;
}

} // namespace nui
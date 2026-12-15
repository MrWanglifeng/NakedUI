#include "nakedui/graphics/image.h"

#include <algorithm>
#include <mutex>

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

namespace {

// 只在"真的要新建一级"时争用；量级是一张缩略图一次，不在每帧路径上
std::mutex& mipMutex() {
    static std::mutex m;
    return m;
}

// 2×2 面积平均（预乘空间）。奇数尺寸时最后一列/行被 clamp 复用 ——
// 与"边缘按 clamp-to-edge 外延再取 2×2"等价，不会把边上的像素权重砍半变暗。
ImageRef buildHalf(const ImageData& src) {
    const int w = (src.width + 1) / 2;
    const int h = (src.height + 1) / 2;
    if (w <= 0 || h <= 0) return nullptr;
    auto out = std::make_shared<ImageData>();
    out->width = w;
    out->height = h;
    out->mipLevel = src.mipLevel + 1;
    out->pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h));

    const int xMax = src.width - 1;
    const int yMax = src.height - 1;
    for (int y = 0; y < h; ++y) {
        const int y0 = y * 2;
        const int y1 = std::min(y0 + 1, yMax);
        const uint32_t* r0 = src.pixels.data() + static_cast<size_t>(y0) * src.width;
        const uint32_t* r1 = src.pixels.data() + static_cast<size_t>(y1) * src.width;
        uint32_t* drow = out->pixels.data() + static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x) {
            const int x0 = x * 2;
            const int x1 = std::min(x0 + 1, xMax);
            const uint32_t p00 = r0[x0], p01 = r0[x1], p10 = r1[x0], p11 = r1[x1];
            // 每通道各加 2 再 /4 = 四舍五入；预乘下 R,G,B ≤ A 不变（平均不越界）
            const uint32_t a = ((p00 >> 24 & 0xFFu) + (p01 >> 24 & 0xFFu) + (p10 >> 24 & 0xFFu) +
                                (p11 >> 24 & 0xFFu) + 2u) >> 2;
            const uint32_t r = ((p00 >> 16 & 0xFFu) + (p01 >> 16 & 0xFFu) + (p10 >> 16 & 0xFFu) +
                                (p11 >> 16 & 0xFFu) + 2u) >> 2;
            const uint32_t g = ((p00 >> 8 & 0xFFu) + (p01 >> 8 & 0xFFu) + (p10 >> 8 & 0xFFu) +
                                (p11 >> 8 & 0xFFu) + 2u) >> 2;
            const uint32_t b = ((p00 & 0xFFu) + (p01 & 0xFFu) + (p10 & 0xFFu) + (p11 & 0xFFu) + 2u) >> 2;
            drow[x] = (a << 24) | (r << 16) | (g << 8) | b;
        }
    }
    return out;
}

} // namespace

ImageRef mipNext(const ImageData& img) {
    if (img.width <= 1 && img.height <= 1) return nullptr;
    std::lock_guard<std::mutex> lock(mipMutex());
    if (!img.mipNext) img.mipNext = buildHalf(img);
    return img.mipNext;
}

ImageRef mipAt(const ImageRef& img, int level) {
    if (!img || level <= 0) return img;
    ImageRef cur = img;
    for (int i = 0; i < level; ++i) {
        ImageRef nx = mipNext(*cur);
        if (!nx) break;
        cur = nx;
    }
    return cur;
}

} // namespace nui
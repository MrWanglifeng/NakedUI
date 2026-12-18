#include "nakedui/graphics/image.h"

#include <algorithm>
#include <atomic>
#include <mutex>

namespace nui {

uint64_t nextImageUid() {
    // 从 1 开始，0 保留给"没有图"。relaxed 够用：只需要"互不相同"，
    // 不需要与别处的内存操作建立顺序。
    static std::atomic<uint64_t> counter{1};
    return counter.fetch_add(1, std::memory_order_relaxed);
}

// 内容指纹：FNV-1a 64 位，一次吃 8 字节（= 2 个预乘像素）。
// 为什么不 SIMD：全库最小的图标 16×16 只有 256 像素，算一次约 0.1 µs，
// 而且**一张图一辈子只算一次**（结果缓存在 contentTag 里）。给这条路铺 AVX-512
// 换不回任何可观测量，只会多一份需要维护的分发代码。
// 展开 4 路是为了打断 xor/mul 的串行依赖（FNV 的乘法链是延迟瓶颈）。
uint64_t ImageData::computeContentTag() const {
    const uint32_t* p = pixels.data();
    const size_t n = pixels.size();
    uint64_t h[4] = {1469598103934665603ull, 14695981039346656037ull, 0x9E3779B97F4A7C15ull,
                     0xC2B2AE3D27D4EB4Full};
    size_t i = 0;
    const size_t n8 = n & ~size_t(3);
    for (; i < n8; i += 4) {
        for (int k = 0; k < 4; ++k) {
            h[k] ^= p[i + k];
            h[k] *= 1099511628211ull;
        }
    }
    uint64_t t = h[0] ^ h[1] ^ h[2] ^ h[3];
    for (; i < n; ++i) {
        t ^= p[i];
        t *= 1099511628211ull;
    }
    // 尺寸必须进来：不同尺寸的同像素序列采样结果不同
    t ^= static_cast<uint64_t>(static_cast<uint32_t>(width)) << 32;
    t ^= static_cast<uint64_t>(static_cast<uint32_t>(height)) * 0x9E3779B97F4A7C15ull;
    t *= 1099511628211ull;
    return t == 0 ? 1 : t;  // 0 是"未计算"哨兵
}

Color pixelColor(const ImageData& img, int x, int y) {
    if (x < 0 || y < 0 || x >= img.width || y >= img.height) return Color(0, 0, 0, 0);
    const uint32_t p = img.at(x, y);
    const uint32_t a = (p >> 24) & 0xFFu;
    if (a == 0) return Color(0, 0, 0, 0);
    // 解预乘（四舍五入，避免 255 变成 254 的累积误差）
    const auto un = [a](uint32_t v) { return static_cast<uint8_t>((v * 255u + a / 2u) / a); };
    return Color(un((p >> 16) & 0xFFu), un((p >> 8) & 0xFFu), un(p & 0xFFu), static_cast<uint8_t>(a));
}

ImageRef grayscaleImage(const ImageRef& img) {
    if (!img || img->empty()) return nullptr;
    auto out = std::make_shared<ImageData>();
    out->width = img->width;
    out->height = img->height;
    const size_t n = img->pixels.size();
    out->pixels.resize(n);
    for (size_t i = 0; i < n; ++i) {
        const uint32_t p = img->pixels[i];
        const uint32_t a = (p >> 24) & 0xFFu;
        if (a == 0) {
            out->pixels[i] = 0;
            continue;
        }
        // 解预乘到直通
        const auto un = [a](uint32_t v) { return (v * 255u + a / 2u) / a; };
        const uint32_t r = un((p >> 16) & 0xFFu);
        const uint32_t g = un((p >> 8) & 0xFFu);
        const uint32_t b = un(p & 0xFFu);
        // 亮度（Rec.601）
        const uint32_t y = (299u * r + 587u * g + 114u * b) / 1000u;
        // 重新预乘：三通道取同一灰度
        const uint32_t pm = (y * a + 127u) / 255u;
        out->pixels[i] = (a << 24) | (pm << 16) | (pm << 8) | pm;
    }
    return out;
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
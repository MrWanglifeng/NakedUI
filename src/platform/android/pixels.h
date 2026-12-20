#pragma once
#include "nakedui/graphics/surface.h"
#include <cstring>

namespace nui::android {
// 光栅器持有预乘 BGRA。AndroidBitmapInfo::stride 是字节数，不能按 width 推算。
inline bool copyRgba(const Surface& src, void* dst, std::size_t strideBytes, Rect region) {
    if (!dst || src.isEmpty() || src.stride < src.width || src.format != PixelFormat::BGRA8 ||
        strideBytes < static_cast<std::size_t>(src.width) * 4) return false;
    const Rect r = region.intersected(src.bounds());
    for (int y = r.y; y < r.bottom(); ++y) {
        const auto* in = src.row(y) + r.x;
        auto* row = static_cast<unsigned char*>(dst) + static_cast<std::size_t>(y - src.oy) * strideBytes +
                    static_cast<std::size_t>(r.x - src.ox) * 4;
        for (int x = 0; x < r.w; ++x) {
            const auto p = in[x];
            const uint32_t rgba = (p & 0xff00ff00u) | ((p & 0xffu) << 16) | ((p >> 16) & 0xffu);
            std::memcpy(row + x * 4, &rgba, 4);
        }
    }
    return true;
}
}

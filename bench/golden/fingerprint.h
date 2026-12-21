#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

namespace golden {
inline uint64_t fnv1a(const uint32_t* p, size_t n) {
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; ++i) {
        const uint32_t v = p[i];
        for (int b = 0; b < 4; ++b) {
            h ^= (v >> (b * 8)) & 0xFFu;
            h *= 1099511628211ull;
        }
    }
    return h;
}

inline void tileHashes(const std::vector<uint32_t>& px, int width, int height, std::vector<uint64_t>& out) {
    const int cols = (width + 255) / 256;
    const int rows = (height + 255) / 256;
    out.assign(static_cast<size_t>(cols) * rows, 0);
    for (int ty = 0; ty < rows; ++ty) {
        for (int tx = 0; tx < cols; ++tx) {
            const int x0 = tx * 256, y0 = ty * 256;
            const int x1 = std::min(x0 + 256, width), y1 = std::min(y0 + 256, height);
            uint64_t h = 1469598103934665603ull;
            for (int y = y0; y < y1; ++y) {
                h = fnv1a(px.data() + static_cast<size_t>(y) * width + x0, static_cast<size_t>(x1 - x0)) ^ h;
                h *= 1099511628211ull;
            }
            out[static_cast<size_t>(ty) * cols + tx] = h;
        }
    }
}
} // namespace golden

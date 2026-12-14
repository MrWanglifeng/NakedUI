// NakedUI - BMP 解码（自研，零第三方）
//
// 只覆盖"从资源管理器里拖进来 / 截图工具存出来的"那一档：
//   · BITMAPINFOHEADER（40 字节）及更大；
//   · 24 位 BI_RGB、32 位 BI_RGB（无 alpha 时按不透明处理）、8 位调色板；
//   · 自下而上（height > 0）与自上而下（height < 0）；
//   · BI_BITFIELDS 的 32 位（按掩码取通道）。
// 压缩格式（RLE4/RLE8/JPEG/PNG 内嵌）一律不支持 —— 遇到了返回 nullptr，
// 让上层换一张图，而不是解出错色。
#include "nakedui/graphics/image.h"

#include <cstring>
#include <memory>
#include <vector>

namespace nui::bmp {

namespace {

const char* g_lastError = "";

inline uint16_t rd16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
inline uint32_t rd32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

// 从掩码里取通道：先算右移位数与位宽，再归一到 0..255
struct MaskShift {
    int shift = 0;
    int bits = 0;
    bool valid() const { return bits > 0; }
    uint8_t apply(uint32_t v) const {
        if (bits <= 0) return 0;
        uint32_t out = (v >> shift) & ((bits >= 32) ? 0xFFFFFFFFu : ((1u << bits) - 1u));
        if (bits == 8) return static_cast<uint8_t>(out);
        // 位宽不足/超过 8 位时做一次线性拉伸
        const uint32_t maxIn = (bits >= 32) ? 0xFFFFFFFFu : ((1u << bits) - 1u);
        return static_cast<uint8_t>((out * 255u + maxIn / 2u) / maxIn);
    }
};

MaskShift maskShift(uint32_t mask) {
    MaskShift m;
    if (mask == 0) return m;
    while (((mask >> m.shift) & 1u) == 0u) ++m.shift;
    uint32_t v = mask >> m.shift;
    while ((v & 1u) != 0u) {
        ++m.bits;
        v >>= 1;
    }
    return m;
}

} // namespace

ImageRef decodeBmp(const uint8_t* data, size_t size) {
    g_lastError = "";
    if (!data || size < 26 || data[0] != 'B' || data[1] != 'M') {
        g_lastError = "not a BMP";
        return nullptr;
    }
    const uint32_t pixelOffset = rd32(data + 10);
    const uint32_t headerSize = rd32(data + 14);
    if (headerSize < 40) {
        g_lastError = "unsupported BMP header (BITMAPCOREHEADER)";
        return nullptr;
    }
    if (size < 14u + headerSize) {
        g_lastError = "truncated BMP header";
        return nullptr;
    }
    const int32_t w = static_cast<int32_t>(rd32(data + 18));
    const int32_t hRaw = static_cast<int32_t>(rd32(data + 22));
    const uint16_t planes = rd16(data + 26);
    const uint16_t bpp = rd16(data + 28);
    const uint32_t compression = rd32(data + 30);
    if (planes != 1 || w <= 0 || hRaw == 0) {
        g_lastError = "bad BMP geometry";
        return nullptr;
    }
    if (compression != 0 && compression != 3) {
        g_lastError = "compressed BMP not supported";
        return nullptr;
    }
    const bool topDown = hRaw < 0;
    const int h = topDown ? -hRaw : hRaw;
    if (bpp != 8 && bpp != 24 && bpp != 32) {
        g_lastError = "unsupported BMP bit depth";
        return nullptr;
    }

    // 调色板（8 位）
    std::vector<uint32_t> palette;
    if (bpp == 8) {
        const uint32_t colorsUsed = rd32(data + 46);
        const uint32_t count = colorsUsed ? colorsUsed : 256u;
        const size_t palOff = 14u + headerSize;
        if (size < palOff + static_cast<size_t>(count) * 4u) {
            g_lastError = "truncated BMP palette";
            return nullptr;
        }
        palette.resize(count);
        for (uint32_t i = 0; i < count; ++i) {
            const uint8_t* e = data + palOff + static_cast<size_t>(i) * 4u;
            palette[i] = (static_cast<uint32_t>(e[2]) << 16) | (static_cast<uint32_t>(e[1]) << 8) | e[0];
        }
    }

    // 通道掩码：32 位 BI_BITFIELDS 走头里的掩码，其余按 BGR(A) 顺序
    MaskShift mr, mg, mb, ma;
    bool hasAlphaMask = false;
    if (bpp == 32) {
        if (compression == 3) {
            if (headerSize >= 56) {
                mr = maskShift(rd32(data + 54));
                mg = maskShift(rd32(data + 58));
                mb = maskShift(rd32(data + 62));
                ma = maskShift(rd32(data + 66));
                hasAlphaMask = ma.valid();
            } else {
                const size_t mOff = 14u + headerSize;
                if (size < mOff + 12u) {
                    g_lastError = "truncated BMP masks";
                    return nullptr;
                }
                mr = maskShift(rd32(data + mOff));
                mg = maskShift(rd32(data + mOff + 4));
                mb = maskShift(rd32(data + mOff + 8));
                hasAlphaMask = false;
            }
        } else {
            mr = maskShift(0x00FF0000u);
            mg = maskShift(0x0000FF00u);
            mb = maskShift(0x000000FFu);
            // 常见误解：32 位 BI_RGB 的第 4 字节"通常是"alpha，但资源管理器/画图存出来的
            // 是 0。全 0 说明没有 alpha，按不透明处理（下面扫一遍确认）。
            ma = maskShift(0xFF000000u);
            hasAlphaMask = true;
        }
    }

    const size_t stride = ((static_cast<size_t>(w) * bpp + 31u) / 32u) * 4u;
    if (size < pixelOffset || size - pixelOffset < stride * static_cast<size_t>(h)) {
        g_lastError = "truncated BMP pixels";
        return nullptr;
    }

    auto img = std::make_shared<ImageData>();
    img->width = w;
    img->height = h;
    img->pixels.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0u);

    // 32 位 BI_RGB 且 alpha 全 0：当成不透明（否则整张图会全透明，是这类 BMP 的头号坑）
    bool alphaAllZero = true;
    if (bpp == 32 && compression == 0) {
        for (int y = 0; y < h && alphaAllZero; ++y) {
            const uint8_t* row = data + pixelOffset + static_cast<size_t>(y) * stride;
            for (int x = 0; x < w; ++x) {
                if (row[static_cast<size_t>(x) * 4u + 3u] != 0) {
                    alphaAllZero = false;
                    break;
                }
            }
        }
    }

    for (int y = 0; y < h; ++y) {
        const int srcY = topDown ? y : (h - 1 - y);
        const uint8_t* row = data + pixelOffset + static_cast<size_t>(srcY) * stride;
        uint32_t* dst = img->pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(w);
        for (int x = 0; x < w; ++x) {
            uint8_t r = 0, g = 0, b = 0, a = 255;
            if (bpp == 8) {
                const uint8_t idx = row[x];
                const uint32_t rgb = idx < palette.size() ? palette[idx] : 0u;
                r = static_cast<uint8_t>((rgb >> 16) & 0xFFu);
                g = static_cast<uint8_t>((rgb >> 8) & 0xFFu);
                b = static_cast<uint8_t>(rgb & 0xFFu);
            } else if (bpp == 24) {
                b = row[static_cast<size_t>(x) * 3u + 0u];
                g = row[static_cast<size_t>(x) * 3u + 1u];
                r = row[static_cast<size_t>(x) * 3u + 2u];
            } else {
                const uint32_t v = rd32(row + static_cast<size_t>(x) * 4u);
                if (compression == 3) {
                    r = mr.apply(v);
                    g = mg.apply(v);
                    b = mb.apply(v);
                    a = hasAlphaMask ? ma.apply(v) : 255;
                } else {
                    b = static_cast<uint8_t>(v & 0xFFu);
                    g = static_cast<uint8_t>((v >> 8) & 0xFFu);
                    r = static_cast<uint8_t>((v >> 16) & 0xFFu);
                    a = alphaAllZero ? 255 : static_cast<uint8_t>((v >> 24) & 0xFFu);
                }
            }
            // 预乘：内部一律预乘 BGRA
            const uint32_t av = a;
            const uint32_t rp = (static_cast<uint32_t>(r) * av + 127u) / 255u;
            const uint32_t gp = (static_cast<uint32_t>(g) * av + 127u) / 255u;
            const uint32_t bp = (static_cast<uint32_t>(b) * av + 127u) / 255u;
            dst[x] = (av << 24) | (rp << 16) | (gp << 8) | bp;
        }
    }
    return img;
}

const char* lastError() { return g_lastError; }

} // namespace nui::bmp

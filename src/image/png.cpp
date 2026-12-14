// NakedUI - PNG 解码（内核自带，不依赖 zlib/libpng）
//
// 覆盖范围：8/16 位、灰度 / 灰度+alpha / RGB / RGBA / 调色板、tRNS 透明、非隔行。
// 不支持：Adam7 隔行、1/2/4 位低位深。这两类在现代 UI 素材里几乎不出现，
// 真遇到就返回失败并留错误原因，界面按"图片缺失"降级，而不是画错像素。
//
// 输出是预乘 BGRA：解码时顺手做完预乘，渲染阶段就只做混合，不再逐像素换算。
#include "nakedui/graphics/image.h"

#include "image/inflate.h"

#include <cstring>

namespace nui {
namespace png {

namespace {

const char* g_error = "";

uint32_t rd32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

inline int paeth(int a, int b, int c) {
    const int p = a + b - c;
    const int pa = p > a ? p - a : a - p;
    const int pb = p > b ? p - b : b - p;
    const int pc = p > c ? p - c : c - p;
    if (pa <= pb && pa <= pc) return a;
    if (pb <= pc) return b;
    return c;
}

// 逐行反滤波（就地，在 raw 上操作）
bool unfilter(uint8_t* raw, size_t stride, size_t rows, int bpp) {
    std::vector<uint8_t> prev(stride, 0);
    for (size_t y = 0; y < rows; ++y) {
        uint8_t* line = raw + y * (stride + 1);
        const uint8_t filter = line[0];
        uint8_t* cur = line + 1;
        switch (filter) {
        case 0:
            break;
        case 1:  // Sub
            for (size_t i = static_cast<size_t>(bpp); i < stride; ++i) cur[i] = static_cast<uint8_t>(cur[i] + cur[i - bpp]);
            break;
        case 2:  // Up
            for (size_t i = 0; i < stride; ++i) cur[i] = static_cast<uint8_t>(cur[i] + prev[i]);
            break;
        case 3:  // Average
            for (size_t i = 0; i < stride; ++i) {
                const int a = i >= static_cast<size_t>(bpp) ? cur[i - bpp] : 0;
                cur[i] = static_cast<uint8_t>(cur[i] + ((a + prev[i]) >> 1));
            }
            break;
        case 4:  // Paeth
            for (size_t i = 0; i < stride; ++i) {
                const int a = i >= static_cast<size_t>(bpp) ? cur[i - bpp] : 0;
                const int c = i >= static_cast<size_t>(bpp) ? prev[i - bpp] : 0;
                cur[i] = static_cast<uint8_t>(cur[i] + paeth(a, prev[i], c));
            }
            break;
        default:
            return false;
        }
        std::memcpy(prev.data(), cur, stride);
    }
    return true;
}

} // namespace

const char* lastError() { return g_error; }

ImageRef decodePng(const uint8_t* data, size_t size) {
    g_error = "";
    static const uint8_t kSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (!data || size < 8 || std::memcmp(data, kSig, 8) != 0) {
        g_error = "not a PNG";
        return nullptr;
    }

    int w = 0, h = 0, bitDepth = 0, colorType = 0, interlace = 0;
    std::vector<uint8_t> idat;
    std::vector<uint8_t> palette;   // RGB 三元组
    std::vector<uint8_t> trns;      // 调色板 alpha 或单个颜色键
    bool hasTrns = false;
    bool seenIhdr = false;

    size_t pos = 8;
    while (pos + 8 <= size) {
        const uint32_t len = rd32(data + pos);
        const char* type = reinterpret_cast<const char*>(data + pos + 4);
        const uint8_t* body = data + pos + 8;
        if (pos + 8 + len + 4 > size) {
            g_error = "truncated chunk";
            return nullptr;
        }
        if (std::memcmp(type, "IHDR", 4) == 0) {
            if (len < 13) {
                g_error = "bad IHDR";
                return nullptr;
            }
            w = static_cast<int>(rd32(body));
            h = static_cast<int>(rd32(body + 4));
            bitDepth = body[8];
            colorType = body[9];
            if (body[10] != 0 || body[11] != 0) {
                g_error = "bad compression/filter method";
                return nullptr;
            }
            interlace = body[12];
            seenIhdr = true;
            if (w <= 0 || h <= 0 || w > 32768 || h > 32768) {
                g_error = "bad size";
                return nullptr;
            }
            if (interlace != 0) {
                g_error = "Adam7 interlace not supported";
                return nullptr;
            }
            if (bitDepth != 8 && bitDepth != 16) {
                g_error = "bit depth 1/2/4 not supported";
                return nullptr;
            }
        } else if (std::memcmp(type, "PLTE", 4) == 0) {
            palette.assign(body, body + len);
        } else if (std::memcmp(type, "tRNS", 4) == 0) {
            trns.assign(body, body + len);
            hasTrns = true;
        } else if (std::memcmp(type, "IDAT", 4) == 0) {
            idat.insert(idat.end(), body, body + len);
        } else if (std::memcmp(type, "IEND", 4) == 0) {
            break;
        }
        pos += 8 + len + 4;
    }

    if (!seenIhdr || idat.empty()) {
        g_error = "missing IHDR/IDAT";
        return nullptr;
    }

    int channels = 0;
    switch (colorType) {
        case 0: channels = 1; break;  // 灰度
        case 2: channels = 3; break;  // RGB
        case 3: channels = 1; break;  // 调色板索引
        case 4: channels = 2; break;  // 灰度 + alpha
        case 6: channels = 4; break;  // RGBA
        default:
            g_error = "unsupported color type";
            return nullptr;
    }
    if (colorType == 3 && palette.empty()) {
        g_error = "palette missing";
        return nullptr;
    }

    const int bytesPerSample = bitDepth / 8;
    const int bpp = channels * bytesPerSample;  // 滤子用的"每像素字节数"
    const size_t stride = static_cast<size_t>(w) * static_cast<size_t>(bpp);
    const size_t rawNeed = (stride + 1) * static_cast<size_t>(h);

    std::vector<uint8_t> raw;
    if (!zlib::inflate(idat.data(), idat.size(), raw, rawNeed)) {
        g_error = "inflate failed";
        return nullptr;
    }
    if (raw.size() < rawNeed) {
        g_error = "not enough pixel data";
        return nullptr;
    }

    if (!unfilter(raw.data(), stride, static_cast<size_t>(h), bpp)) {
        g_error = "bad filter type";
        return nullptr;
    }

    auto img = std::make_shared<ImageData>();
    img->width = w;
    img->height = h;
    img->pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h));

    // 颜色键（tRNS）：灰度 / RGB 用的是"某个具体颜色透明"
    bool keyGray = false, keyRgb = false;
    uint8_t keyG = 0, keyR = 0, keyB = 0;
    if (hasTrns && colorType == 0 && trns.size() >= 2) {
        keyGray = true;
        keyG = static_cast<uint8_t>(bitDepth == 8 ? trns[1] : trns[0]);
    }
    if (hasTrns && colorType == 2 && trns.size() >= 6) {
        keyRgb = true;
        keyR = static_cast<uint8_t>(bitDepth == 8 ? trns[1] : trns[0]);
        keyG = static_cast<uint8_t>(bitDepth == 8 ? trns[3] : trns[2]);
        keyB = static_cast<uint8_t>(bitDepth == 8 ? trns[5] : trns[4]);
    }
    const int paletteCount = static_cast<int>(palette.size() / 3);

    for (int y = 0; y < h; ++y) {
        const uint8_t* line = raw.data() + static_cast<size_t>(y) * (stride + 1) + 1;
        uint32_t* dst = img->pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(w);
        for (int x = 0; x < w; ++x) {
            uint8_t r = 0, g = 0, b = 0, a = 255;
            const uint8_t* px = line + static_cast<size_t>(x) * static_cast<size_t>(bpp);
            switch (colorType) {
            case 0: {
                const uint8_t v = px[0];  // 16 位时 px[0] 就是高字节
                r = g = b = v;
                if (keyGray && v == keyG) a = 0;
                break;
            }
            case 2: {
                r = px[0];
                g = px[bytesPerSample];
                b = px[2 * bytesPerSample];
                if (keyRgb && r == keyR && g == keyG && b == keyB) a = 0;
                break;
            }
            case 3: {
                const int idx = px[0];
                if (idx < paletteCount) {
                    r = palette[static_cast<size_t>(idx) * 3];
                    g = palette[static_cast<size_t>(idx) * 3 + 1];
                    b = palette[static_cast<size_t>(idx) * 3 + 2];
                    if (hasTrns && idx < static_cast<int>(trns.size())) a = trns[static_cast<size_t>(idx)];
                }
                break;
            }
            case 4: {
                const uint8_t v = px[0];
                r = g = b = v;
                a = px[bytesPerSample];
                break;
            }
            case 6: {
                r = px[0];
                g = px[bytesPerSample];
                b = px[2 * bytesPerSample];
                a = px[3 * bytesPerSample];
                break;
            }
            default:
                break;
            }

            // 预乘 BGRA（0xAARRGGBB）
            const uint32_t aa = a;
            const uint32_t rr = (static_cast<uint32_t>(r) * aa + 127u) / 255u;
            const uint32_t gg = (static_cast<uint32_t>(g) * aa + 127u) / 255u;
            const uint32_t bb = (static_cast<uint32_t>(b) * aa + 127u) / 255u;
            dst[x] = (aa << 24) | (rr << 16) | (gg << 8) | bb;
        }
    }
    return img;
}

} // namespace png
} // namespace nui
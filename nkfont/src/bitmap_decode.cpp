// NakedFont - 位图字形解码
//
// 和 bitmap.cpp 分开的原因：那边只认二进制结构、一字节不碰像素，这层要出像素，
// 需要 PNG 解码器——而解码器不归本库所有（库零依赖），所以走钩子注入。
#include "nfont/color.h"
#include "nfont/face.h"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace nfont {

namespace {

PngDecodeFn g_pngDecoder = nullptr;

// 预乘：和 NakedUI 的 Surface 保持同一套表示，渲染阶段只做混合
inline uint32_t premultiplyBgra(uint8_t b, uint8_t g, uint8_t r, uint8_t a) {
    const uint32_t al = a;
    const uint32_t pb = (uint32_t(b) * al + 127u) / 255u;
    const uint32_t pg = (uint32_t(g) * al + 127u) / 255u;
    const uint32_t pr = (uint32_t(r) * al + 127u) / 255u;
    return (al << 24) | (pr << 16) | (pg << 8) | pb;
}

void fillMetrics(const BitmapGlyph& raw, BitmapImage& out) {
    out.ppem = raw.ppem;
    out.bearingX = raw.bearingX;
    out.bearingY = raw.bearingY;
    out.advance = raw.advance;
    out.fromSbix = raw.fromSbix;
}

bool decodePngBytes(const BitmapGlyph& raw, BitmapImage& out, std::string* detail) {
    if (g_pngDecoder == nullptr) {
        if (detail) *detail = "未注入 PNG 解码器（nfont::setPngDecoder）";
        return false;
    }
    int w = 0;
    int h = 0;
    std::vector<uint32_t> pixels;
    std::string err;
    if (!g_pngDecoder(raw.data.data(), raw.data.size(), w, h, pixels, &err)) {
        if (detail) *detail = err.empty() ? "PNG 解码失败" : ("PNG 解码失败：" + err);
        return false;
    }
    if (w <= 0 || h <= 0 || pixels.size() < static_cast<size_t>(w) * static_cast<size_t>(h)) {
        if (detail) *detail = "PNG 解码器返回的尺寸与像素数不一致";
        return false;
    }
    pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
    out.width = w;
    out.height = h;
    out.pixels = std::move(pixels);
    return true;
}

// CBDT imageFormat 19：未压缩 BGRA，行紧凑无 padding
bool decodeRawBgra(const BitmapGlyph& raw, BitmapImage& out, std::string* detail) {
    const int w = raw.width;
    const int h = raw.height;
    if (w <= 0 || h <= 0) {
        if (detail) *detail = "裸 BGRA 位图缺少尺寸";
        return false;
    }
    const size_t count = static_cast<size_t>(w) * static_cast<size_t>(h);
    if (raw.data.size() < count * 4) {
        if (detail) *detail = "裸 BGRA 位图数据不足";
        return false;
    }
    out.width = w;
    out.height = h;
    out.pixels.resize(count);
    const uint8_t* p = raw.data.data();
    for (size_t i = 0; i < count; ++i, p += 4) {
        out.pixels[i] = premultiplyBgra(p[0], p[1], p[2], p[3]);
    }
    return true;
}

} // namespace

void setPngDecoder(PngDecodeFn fn) { g_pngDecoder = fn; }

PngDecodeFn pngDecoder() { return g_pngDecoder; }

bool bitmapImage(const Face& face, uint16_t gid, uint16_t preferPpem, BitmapImage& out,
                 std::string* detail) {
    BitmapGlyph raw;
    if (!bitmapGlyph(face, gid, preferPpem, raw, detail)) return false;
    return decodeBitmap(raw, out, detail);
}

bool decodeBitmap(const BitmapGlyph& raw, BitmapImage& out, std::string* detail) {
    out = BitmapImage{};
    fillMetrics(raw, out);

    switch (raw.format) {
    case BitmapFormat::Png:
        return decodePngBytes(raw, out, detail);
    case BitmapFormat::Bgra:
        return decodeRawBgra(raw, out, detail);
    case BitmapFormat::Jpeg:
    case BitmapFormat::Tiff:
        if (detail) *detail = "JPEG/TIFF 位图字形不受支持（只解 PNG 与裸 BGRA）";
        return false;
    default:
        if (detail) *detail = "位图字形格式未知";
        return false;
    }
}

} // namespace nfont
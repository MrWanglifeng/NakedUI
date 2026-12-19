// NakedUI - 值语义位图：造图的那一层（解码在 codec_registry.cpp 与各平台后端）
//
// 全部在预乘 BGRA 空间里做：缩放/翻转/裁剪/旋转都不解预乘，只有
// unpremultiplied()/colorAt() 这种"对外直通"的出口才换算。
#include "nakedui/graphics/image.h"

#include "nakedui/core/dispatch.h"
#include "nakedui/core/engine.h"
#include "nakedui/data/file.h"
#include "nakedui/graphics/image_codec.h"
#include "nakedui/graphics/surface.h"

#include "raster/resample.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace nui {

namespace {

// 预乘空间的双线性：四个邻点按权重加权。alpha=0 的点颜色贡献天然是 0。
inline uint32_t bilerpPremul(uint32_t p00, uint32_t p01, uint32_t p10, uint32_t p11, float fx, float fy) {
    const auto mix2 = [fx, fy](uint32_t a, uint32_t b, uint32_t c, uint32_t d, int shift) {
        const float top = static_cast<float>((a >> shift) & 0xFFu) * (1.f - fx) +
                          static_cast<float>((b >> shift) & 0xFFu) * fx;
        const float bot = static_cast<float>((c >> shift) & 0xFFu) * (1.f - fx) +
                          static_cast<float>((d >> shift) & 0xFFu) * fx;
        const float v = top * (1.f - fy) + bot * fy;
        return static_cast<uint32_t>(v + 0.5f) & 0xFFu;
    };
    return (mix2(p00, p01, p10, p11, 24) << 24) | (mix2(p00, p01, p10, p11, 16) << 16) |
           (mix2(p00, p01, p10, p11, 8) << 8) | mix2(p00, p01, p10, p11, 0);
}

// 面积平均：把源图上 [x0,x1)×[y0,y1) 这块（浮点边界）按覆盖面积加权平均。
// 缩小时只有这个核能把细节真正融掉，最近邻/双线性都会产生摩尔纹。
uint32_t areaAverage(const ImageData& src, float x0, float y0, float x1, float y1) {
    const int ix0 = static_cast<int>(std::floor(x0));
    const int iy0 = static_cast<int>(std::floor(y0));
    const int ix1 = static_cast<int>(std::ceil(x1));
    const int iy1 = static_cast<int>(std::ceil(y1));
    float acc[4] = {0.f, 0.f, 0.f, 0.f};
    float total = 0.f;
    for (int y = iy0; y < iy1; ++y) {
        const float wy = std::min(y1, static_cast<float>(y + 1)) - std::max(y0, static_cast<float>(y));
        if (wy <= 0.f) continue;
        const int cy = std::clamp(y, 0, src.height - 1);
        for (int x = ix0; x < ix1; ++x) {
            const float wx = std::min(x1, static_cast<float>(x + 1)) - std::max(x0, static_cast<float>(x));
            if (wx <= 0.f) continue;
            const int cx = std::clamp(x, 0, src.width - 1);
            const float w = wx * wy;
            const uint32_t p = src.at(cx, cy);
            acc[0] += static_cast<float>((p >> 24) & 0xFFu) * w;
            acc[1] += static_cast<float>((p >> 16) & 0xFFu) * w;
            acc[2] += static_cast<float>((p >> 8) & 0xFFu) * w;
            acc[3] += static_cast<float>(p & 0xFFu) * w;
            total += w;
        }
    }
    if (total <= 0.f) return 0u;
    const auto q = [total](float v) { return static_cast<uint32_t>(v / total + 0.5f) & 0xFFu; };
    return (q(acc[0]) << 24) | (q(acc[1]) << 16) | (q(acc[2]) << 8) | q(acc[3]);
}

inline uint32_t demul(uint32_t p) {
    const uint32_t a = (p >> 24) & 0xFFu;
    if (a == 0u) return 0u;
    if (a == 255u) return p;
    const auto un = [a](uint32_t v) { return std::min(255u, (v * 255u + a / 2u) / a); };
    return (a << 24) | (un((p >> 16) & 0xFFu) << 16) | (un((p >> 8) & 0xFFu) << 8) | un(p & 0xFFu);
}

inline uint32_t premul(uint32_t p) {
    const uint32_t a = (p >> 24) & 0xFFu;
    if (a == 255u) return p;
    const auto mul = [a](uint32_t v) { return (v * a + 127u) / 255u; };
    return (a << 24) | (mul((p >> 16) & 0xFFu) << 16) | (mul((p >> 8) & 0xFFu) << 8) | mul(p & 0xFFu);
}

// ---- PNG 写盘需要的三件小工具（自研，不引 zlib）----
uint32_t crc32Of(const uint8_t* data, size_t n, uint32_t crc = 0xFFFFFFFFu) {
    static uint32_t table[256];
    static bool ready = false;
    if (!ready) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            table[i] = c;
        }
        ready = true;
    }
    for (size_t i = 0; i < n; ++i) crc = table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    return crc;
}

void putBE32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v >> 24));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
}

void putChunk(std::vector<uint8_t>& out, const char tag[4], const std::vector<uint8_t>& body) {
    putBE32(out, static_cast<uint32_t>(body.size()));
    const size_t crcStart = out.size();
    out.insert(out.end(), tag, tag + 4);
    out.insert(out.end(), body.begin(), body.end());
    const uint32_t crc = crc32Of(out.data() + crcStart, out.size() - crcStart) ^ 0xFFFFFFFFu;
    putBE32(out, crc);
}

} // namespace

Bitmap::Bitmap(int w, int h) {
    if (w <= 0 || h <= 0) return;
    data_ = std::make_shared<ImageData>();
    data_->width = w;
    data_->height = h;
    data_->pixels.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0u);
}

Bitmap Bitmap::fromBuffer(int w, int h, int strideBytes, const void* pixels) {
    Bitmap out;
    if (w <= 0 || h <= 0 || !pixels) return out;
    const int stride = strideBytes > 0 ? strideBytes : w * 4;
    if (stride < w * 4) return out;
    out.data_ = std::make_shared<ImageData>();
    out.data_->width = w;
    out.data_->height = h;
    out.data_->pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
    const auto* src = static_cast<const uint8_t*>(pixels);
    for (int y = 0; y < h; ++y) {
        std::memcpy(out.data_->pixels.data() + static_cast<size_t>(y) * w,
                    src + static_cast<size_t>(y) * stride, static_cast<size_t>(w) * 4);
    }
    return out;
}

Bitmap Bitmap::fromImage(const ImageRef& img) {
    Bitmap out;
    // 共享同一份只读像素；任何写操作前 mutablePixels/detach 都会因 use_count>1 而复制。
    out.data_ = std::const_pointer_cast<ImageData>(img);
    return out;
}

Bitmap Bitmap::load(const std::string& path) {
    const std::string blob = file::readAll(path);
    if (blob.empty()) return Bitmap();
    return loadMemory(reinterpret_cast<const uint8_t*>(blob.data()), blob.size());
}

Bitmap Bitmap::loadMemory(const uint8_t* data, size_t size) {
    if (!data || size < 8) return Bitmap();
    // 走注册表而不是魔数 if-else：png/bmp 是内核内置后端，JPEG/GIF/TIFF 由平台后端提供
    // （Windows 是 WIC，macOS 会是 ImageIO）。否则每加一种格式都要改这个函数。
    const ImageRef ref = decodeImage(data, size);
    if (!ref) return Bitmap();
    Bitmap out;
    out.data_ = std::make_shared<ImageData>(*ref);  // 解码器返回 const 视图，这里拷成可写句柄
    return out;
}

bool Bitmap::savePng(const std::string& path) const {
    if (!valid()) return false;
    // 颜色类型 6（RGBA8），逐行 filter=0（None）。压缩用 zlib 的 stored 块：
    // 不引 zlib 也能产出标准 PNG，代价是文件大（对截图/图标这种量级无所谓）。
    std::vector<uint8_t> idat;
    idat.reserve(static_cast<size_t>(width()) * (height() * 4 + 1) + 64);
    for (int y = 0; y < height(); ++y) {
        idat.push_back(0);  // filter: None
        for (int x = 0; x < width(); ++x) {
            const Color c = pixelColor(*data_, x, y);
            idat.push_back(c.r);
            idat.push_back(c.g);
            idat.push_back(c.b);
            idat.push_back(c.a);
        }
    }
    // zlib 头 + stored 块（每块 <= 65535）+ adler32
    std::vector<uint8_t> z;
    z.reserve(idat.size() + 64);
    z.push_back(0x78);
    z.push_back(0x01);
    size_t off = 0;
    while (off < idat.size()) {
        const size_t chunkLen = std::min<size_t>(65535, idat.size() - off);
        const bool last = off + chunkLen >= idat.size();
        z.push_back(static_cast<uint8_t>(last ? 1 : 0));
        z.push_back(static_cast<uint8_t>(chunkLen & 0xFFu));
        z.push_back(static_cast<uint8_t>((chunkLen >> 8) & 0xFFu));
        const uint16_t inv = static_cast<uint16_t>(~chunkLen & 0xFFFFu);
        z.push_back(static_cast<uint8_t>(inv & 0xFFu));
        z.push_back(static_cast<uint8_t>((inv >> 8) & 0xFFu));
        z.insert(z.end(), idat.begin() + static_cast<long>(off), idat.begin() + static_cast<long>(off + chunkLen));
        off += chunkLen;
    }
    uint32_t s1 = 1, s2 = 0;
    for (uint8_t b : idat) {
        s1 = (s1 + b) % 65521u;
        s2 = (s2 + s1) % 65521u;
    }
    putBE32(z, (s2 << 16) | s1);

    std::vector<uint8_t> out = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::vector<uint8_t> ihdr;
    putBE32(ihdr, static_cast<uint32_t>(width()));
    putBE32(ihdr, static_cast<uint32_t>(height()));
    ihdr.push_back(8);  // bit depth
    ihdr.push_back(6);  // color type RGBA
    ihdr.push_back(0);  // compression
    ihdr.push_back(0);  // filter
    ihdr.push_back(0);  // interlace
    putChunk(out, "IHDR", ihdr);
    putChunk(out, "IDAT", z);
    putChunk(out, "IEND", {});
    return file::writeAll(path, out.data(), out.size());
}

uint32_t* Bitmap::mutablePixels() {
    if (!valid()) return nullptr;
    detach();
    // I5：拿到写指针就意味着"内容即将改变"，必须让所有按内容做的缓存失效：
    //   · version 参与 identity()，大图的身份立刻变；
    //   · contentTag 清零，小图下次取身份时重算指纹；
    //   · mip 链丢掉 —— 链里存的是**旧像素**，留着会让缩略图显示上一版。
    // 即便调用方拿指针后什么都不改，代价也只是多一次缓存重建（宁失效，不误命中）。
    ++data_->version;
    data_->contentTag.store(0, std::memory_order_relaxed);
    data_->mipNext.reset();
    return data_->pixels.data();
}

void Bitmap::detach() {
    if (data_ && data_.use_count() > 1) data_ = std::make_shared<ImageData>(*data_);
}

Color Bitmap::colorAt(int x, int y) const {
    if (!valid()) return Color(0, 0, 0, 0);
    return pixelColor(*data_, x, y);
}

// 五档重载（I4）：Nearest/Bilinear 直接复用上面那条循环（逐位相同），
// 三档高质量交给 raster/resample.cpp —— 与渲染器同一份代码，避免两套滤波各自漂移。
Bitmap Bitmap::scaled(int w, int h, ImageQuality q) const {
    if (!valid() || w <= 0 || h <= 0) return Bitmap();
    if (w == width() && h == height()) return *this;
    switch (q) {
        case ImageQuality::Nearest:
            return scaled(w, h, Sampling::Nearest);
        case ImageQuality::Bilinear:
            return scaled(w, h, Sampling::Bilinear);
        // Anisotropic 需要"一个设备像素在源空间里的形状"，而 scaled 只给一个轴对齐目标尺寸，
        // 没有变换可依据 —— 那就是各向同性，等价于 Lanczos3。
        // 要真正的各向异性得走 Canvas::drawImage(带变换) 这条路。
        default:
            break;
    }
    Bitmap out(w, h);
    if (!out.valid()) return out;
    // 目标缓冲包成 Surface（行紧凑 BGRA），1:1 已在上面的早退里处理
    Surface dst = Surface::fromBuffer(out.data_->pixels.data(), w, h, w, PixelFormat::BGRA8);
    dst.clip = Rect(0, 0, w, h);
    // 后台缩略图解码与 UI 绘制可同时发生。只有 UI 线程可提交到共享渲染调度器。
    resampleImage(dst, *data_, Rect(0, 0, data_->width, data_->height), Rect(0, 0, w, h), 1.f, nullptr, q,
                  false, engineConfig().mipmapDownscale, isUiThread());
    return out;
}

Bitmap Bitmap::scaled(int w, int h, Sampling s) const {
    if (!valid() || w <= 0 || h <= 0) return Bitmap();
    if (w == width() && h == height()) return *this;
    Bitmap out(w, h);
    const float sx = static_cast<float>(width()) / static_cast<float>(w);
    const float sy = static_cast<float>(height()) / static_cast<float>(h);
    const bool shrinking = sx > 1.0001f || sy > 1.0001f;
    // Box 只在缩小时成立；放大时面积退化成"复制最近点"，改用双线性
    Sampling mode = s == Sampling::Box && !shrinking ? Sampling::Bilinear : s;

    for (int y = 0; y < h; ++y) {
        uint32_t* dst = out.data_->pixels.data() + static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x) {
            switch (mode) {
                case Sampling::Nearest: {
                    const int cx = std::clamp(static_cast<int>((x + 0.5f) * sx), 0, width() - 1);
                    const int cy = std::clamp(static_cast<int>((y + 0.5f) * sy), 0, height() - 1);
                    dst[x] = data_->at(cx, cy);
                    break;
                }
                case Sampling::Box: {
                    dst[x] = areaAverage(*data_, x * sx, y * sy, (x + 1) * sx, (y + 1) * sy);
                    break;
                }
                case Sampling::Bilinear:
                default: {
                    const float fx = (x + 0.5f) * sx - 0.5f;
                    const float fy = (y + 0.5f) * sy - 0.5f;
                    const int x0 = static_cast<int>(std::floor(fx));
                    const int y0 = static_cast<int>(std::floor(fy));
                    const float tx = fx - static_cast<float>(x0);
                    const float ty = fy - static_cast<float>(y0);
                    const int xa = std::clamp(x0, 0, width() - 1);
                    const int xb = std::clamp(x0 + 1, 0, width() - 1);
                    const int ya = std::clamp(y0, 0, height() - 1);
                    const int yb = std::clamp(y0 + 1, 0, height() - 1);
                    dst[x] = bilerpPremul(data_->at(xa, ya), data_->at(xb, ya), data_->at(xa, yb),
                                          data_->at(xb, yb), tx, ty);
                    break;
                }
            }
        }
    }
    return out;
}

Bitmap Bitmap::mirrored(bool horizontal, bool vertical) const {
    if (!valid()) return Bitmap();
    Bitmap out(width(), height());
    if (!out.valid()) return out;
    for (int y = 0; y < height(); ++y) {
        const int sy = vertical ? height() - 1 - y : y;
        const uint32_t* srcRow = data_->pixels.data() + static_cast<size_t>(sy) * width();
        uint32_t* dstRow = out.data_->pixels.data() + static_cast<size_t>(y) * width();
        for (int x = 0; x < width(); ++x) {
            const int sxp = horizontal ? width() - 1 - x : x;
            dstRow[x] = srcRow[sxp];
        }
    }
    return out;
}

Bitmap Bitmap::cropped(const Rect& r) const {
    if (!valid()) return Bitmap();
    const Rect box = r.intersected(Rect(0, 0, width(), height()));
    if (box.isEmpty()) return Bitmap();
    Bitmap out(box.w, box.h);
    if (!out.valid()) return out;
    for (int y = 0; y < box.h; ++y) {
        const uint32_t* src = data_->pixels.data() + static_cast<size_t>(box.y + y) * width() + box.x;
        uint32_t* dst = out.data_->pixels.data() + static_cast<size_t>(y) * box.w;
        std::memcpy(dst, src, static_cast<size_t>(box.w) * 4);
    }
    return out;
}

Bitmap Bitmap::rotated90(int degrees) const {
    if (!valid()) return Bitmap();
    int norm = ((degrees % 360) + 360) % 360;
    // 只认 90 的倍数：先归到最近的一档，避免"89° 静默变成 0°"
    if (norm % 90 != 0) norm = ((norm + 45) / 90) * 90 % 360;
    if (norm == 0) return *this;

    const bool swap = norm != 180;
    Bitmap out(swap ? height() : width(), swap ? width() : height());
    if (!out.valid()) return out;
    const int w = width();
    const int h = height();
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const uint32_t p = data_->at(x, y);
            int dx = 0, dy = 0;
            switch (norm) {
                case 90:  dx = h - 1 - y; dy = x; break;               // 顺时针
                case 180: dx = w - 1 - x; dy = h - 1 - y; break;
                default:  dx = y; dy = w - 1 - x; break;               // 270
            }
            out.data_->pixels[static_cast<size_t>(dy) * out.width() + dx] = p;
        }
    }
    return out;
}

Bitmap Bitmap::unpremultiplied() const {
    if (!valid()) return Bitmap();
    Bitmap out = *this;
    out.detach();
    for (uint32_t& p : out.data_->pixels) p = demul(p);
    return out;
}

Bitmap Bitmap::premultiplied() const {
    if (!valid()) return Bitmap();
    Bitmap out = *this;
    out.detach();
    for (uint32_t& p : out.data_->pixels) p = premul(p);
    return out;
}

} // namespace nui

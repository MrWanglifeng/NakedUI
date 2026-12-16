// NakedUI - 图像解码器注册表（内核内置后端 + 平台后端）
//
// 内置的只有 png / bmp：它们由内核自己实现，不依赖任何平台 API，跨端一致。
// 其余格式（JPEG/GIF/TIFF…）全部由平台后端注册进来 —— Windows 是 WIC，
// macOS 会是 ImageIO，Linux 会是 libjpeg-turbo 之类。这里不做任何平台判断。
#include "nakedui/graphics/image_codec.h"

#include <algorithm>
#include <mutex>

namespace nui {

const char* decodeErrorName(DecodeError e) {
    switch (e) {
    case DecodeError::Ok: return "ok";
    case DecodeError::Unsupported: return "unsupported";
    case DecodeError::Corrupt: return "corrupt";
    case DecodeError::TooLarge: return "too-large";
    case DecodeError::IoError: return "io-error";
    }
    return "unknown";
}

namespace {

struct Entry {
    int priority = 0;
    std::shared_ptr<const IImageCodec> codec;
};

std::vector<Entry>& table() {
    static std::vector<Entry> v;
    return v;
}

std::mutex& tableMutex() {
    static std::mutex m;
    return m;
}

// 把图等比缩进"不超过 box"的框里。
// 为什么还要这一层：后端只承诺"尽量在解码阶段缩"（WIC 的 DCT 缩放只能给 2 的幂），
// 最终尺寸由这里收口，调用方拿到的图一定满足 targetWidth/Height 的约束。
// 用 Box（面积平均）：缩小场景下它不会出摩尔纹，也和 Bitmap::scaled 的旧行为一致。
ImageRef fitIntoBox(const ImageRef& img, const DecodeOptions& opt) {
    if (!img || opt.targetWidth <= 0 || opt.targetHeight <= 0) return img;
    const double sx = static_cast<double>(opt.targetWidth) / static_cast<double>(img->width);
    const double sy = static_cast<double>(opt.targetHeight) / static_cast<double>(img->height);
    const double s = std::min(1.0, std::min(sx, sy));
    if (s >= 1.0) return img;  // 目标比原图大：不放大，交给绘制期采样

    const int tw = std::max(1, static_cast<int>(img->width * s + 0.5));
    const int th = std::max(1, static_cast<int>(img->height * s + 0.5));
    if (tw == img->width && th == img->height) return img;

    const Bitmap bm = Bitmap::fromBuffer(img->width, img->height, 0, img->pixels.data());
    const Bitmap small = bm.scaled(tw, th, ImageQuality::Box);
    return small.ref();
}

class PngCodec final : public IImageCodec {
public:
    const char* name() const override { return "png"; }

    bool canDecode(const uint8_t* d, size_t n) const override {
        return n >= 8 && d[0] == 0x89 && d[1] == 0x50 && d[2] == 0x4E && d[3] == 0x47;
    }

    ImageRef decode(const uint8_t* data, size_t size, const DecodeOptions& opt,
                    DecodeError* err) const override {
        ImageRef img = png::decodePng(data, size);
        if (!img) {
            if (err) *err = DecodeError::Corrupt;
            return nullptr;
        }
        // 自研 PNG 解码器在 IHDR 阶段就已经按实际尺寸分配，这里只能做事后核算：
        // 真正的"解码前拦截"要等它把 header 解析单独暴露出来（下一步）。
        if (opt.maxPixels != 0 &&
            static_cast<size_t>(img->width) * static_cast<size_t>(img->height) > opt.maxPixels) {
            if (err) *err = DecodeError::TooLarge;
            return nullptr;
        }
        if (err) *err = DecodeError::Ok;
        return fitIntoBox(img, opt);
    }
};

class BmpCodec final : public IImageCodec {
public:
    const char* name() const override { return "bmp"; }

    bool canDecode(const uint8_t* d, size_t n) const override {
        return n >= 2 && d[0] == 'B' && d[1] == 'M';
    }

    ImageRef decode(const uint8_t* data, size_t size, const DecodeOptions& opt,
                    DecodeError* err) const override {
        ImageRef img = bmp::decodeBmp(data, size);
        if (!img) {
            if (err) *err = DecodeError::Corrupt;
            return nullptr;
        }
        if (opt.maxPixels != 0 &&
            static_cast<size_t>(img->width) * static_cast<size_t>(img->height) > opt.maxPixels) {
            if (err) *err = DecodeError::TooLarge;
            return nullptr;
        }
        if (err) *err = DecodeError::Ok;
        return fitIntoBox(img, opt);
    }
};

// 懒初始化：内置后端 + 平台后端。
// 用 call_once 而不是全局对象，是为了不踩静态初始化顺序 ——
// 平台后端里可能要 CoInitialize（WIC），不能在地毯式静态构造里跑。
void ensureInit() {
    static std::once_flag once;
    std::call_once(once, [] {
        {
            std::lock_guard<std::mutex> lock(tableMutex());
            table().push_back({0, std::make_shared<PngCodec>()});
            table().push_back({0, std::make_shared<BmpCodec>()});
        }
        detail::registerPlatformImageCodecs();
    });
}

} // namespace

#if !defined(NAKEDUI_WITH_PLATFORM_CODECS)
namespace detail {
// 没有平台图像后端（或宿主用 -DNAKEDUI_WITH_WIC=OFF 关掉了）：
// 注册表只认内核自研的 png/bmp，JPEG 之类一律 Unsupported。
// 这个空实现是必须的 —— 否则链接期会缺符号，而报错点离真正原因很远。
void registerPlatformImageCodecs() {}
} // namespace detail
#endif

void registerImageCodec(std::shared_ptr<const IImageCodec> codec, int priority) {
    if (!codec) return;
    std::lock_guard<std::mutex> lock(tableMutex());
    table().push_back({priority, std::move(codec)});
}

std::vector<std::string> imageCodecNames() {
    ensureInit();
    std::lock_guard<std::mutex> lock(tableMutex());
    std::vector<std::string> out;
    out.reserve(table().size());
    for (const Entry& e : table()) out.emplace_back(e.codec->name());
    return out;
}

ImageRef decodeImage(const uint8_t* data, size_t size, const DecodeOptions& opt, DecodeError* err) {
    if (!data || size < 4) {
        if (err) *err = DecodeError::Unsupported;
        return nullptr;
    }
    ensureInit();

    // 拷一份再排序：解码可能很慢，不能持着锁跑
    std::vector<Entry> snapshot;
    {
        std::lock_guard<std::mutex> lock(tableMutex());
        snapshot = table();
    }
    std::stable_sort(snapshot.begin(), snapshot.end(),
                     [](const Entry& a, const Entry& b) { return a.priority > b.priority; });

    for (const Entry& e : snapshot) {
        if (!e.codec->canDecode(data, size)) continue;
        // 命中即终结：后端认了魔数就该它负责到底。
        // 换下一个后端兜底会把"坏图"变成"换个库试试"，行为不可预测，也很难复现。
        DecodeError local = DecodeError::Ok;
        ImageRef img = e.codec->decode(data, size, opt, &local);
        if (!img) {
            if (err) *err = local;
            return nullptr;
        }
        if (err) *err = DecodeError::Ok;
        // 后端只承诺"尽量在解码阶段缩"（WIC 的 DCT 缩放只能给 2 的幂），
        // 最终尺寸在这收口：出了这个函数就一定满足 targetWidth/Height。
        return fitIntoBox(img, opt);
    }

    if (err) *err = DecodeError::Unsupported;
    return nullptr;
}

} // namespace nui

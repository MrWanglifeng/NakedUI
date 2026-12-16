// NakedUI - Windows 图像后端（WIC / Windows Imaging Component）
//
// 为什么用 WIC 而不是 vendored libjpeg-turbo：
//   * WIC 的 JPEG codec 支持 IWICBitmapSourceTransform —— 在 **DCT 域**做 2 的幂降采样，
//     解一张 6000×4000 的缩略图不用把 14 MB 全解出来。libjpeg-turbo 也能做到（scale_num/denom），
//     但它多背一份 .lib 和一份 BSD 许可，而 WIC 是系统自带。
//   * 顺带白拿 GIF / TIFF / 多帧能力，将来做压缩包内图片预览不用再加库。
//   * 失败是 HRESULT，不是 abort()，坏图能干净地退化。
//
// 只放行 JPEG / GIF / TIFF：HEIF / AVIF / WebP 靠系统扩展（HEIF Image Extensions 之类），
// 装没装看用户机器 —— 同一个压缩包在不同机器上表现不一致，解压软件不该赌这个。
// 真要支持，走"自带解码器注册进来"的路，不在这里开洞。
#include "nakedui/graphics/image_codec.h"

#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <wincodec.h>

// ---------------------------------------------------------------- MinGW 缺口
// MinGW-w64 的 wincodec.h 里没有 IWICBitmapSourceTransform（微软 SDK 的
// <um/wincodec.h> 有）。而它正是 WIC 能在 DCT 域缩图的关键 —— 缺了它，JPEG 大图
// 只能先解全尺寸再缩，等于放弃选 WIC 的主要理由。
//
// 按 SDK 10.0.26100 原定义补一份。两条铁律：
//   * vtable 顺序逐字照抄（CopyPixels / GetClosestSize / GetClosestPixelFormat /
//     DoesSupportTransform）。顺序错了编译器不会报，只在运行时调错槽位崩；
//   * IID 必须精确。错了表现为 QueryInterface 静默失败、DCT 缩放悄悄失效，
//     而且测不出错 —— 只会觉得"怎么比 Bandizip 慢"。
// 走 MSVC / clang-cl 时用 SDK 头，不需要这段。
#if defined(__MINGW32__) && !defined(__IWICBitmapSourceTransform_INTERFACE_DEFINED__)

static const GUID kNuiIID_WICBitmapSourceTransform = {
    0x3B16811B, 0x6A43, 0x4EC9, {0xB7, 0x13, 0x3D, 0x5A, 0x0C, 0x13, 0xB9, 0x40}};

struct IWICBitmapSourceTransform : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE CopyPixels(const WICRect* prc, UINT uiWidth, UINT uiHeight,
                                                 WICPixelFormatGUID* pguidDstFormat,
                                                 WICBitmapTransformOptions dstTransform,
                                                 UINT nStride, UINT cbBufferSize,
                                                 BYTE* pbBuffer) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetClosestSize(UINT* puiWidth, UINT* puiHeight) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetClosestPixelFormat(WICPixelFormatGUID* pguidDstFormat) = 0;
    virtual HRESULT STDMETHODCALLTYPE DoesSupportTransform(WICBitmapTransformOptions dstTransform,
                                                           BOOL* pfIsSupported) = 0;
};

#define NUI_IID_WIC_SOURCE_TRANSFORM kNuiIID_WICBitmapSourceTransform
#else
#define NUI_IID_WIC_SOURCE_TRANSFORM IID_IWICBitmapSourceTransform
#endif

#include <algorithm>
#include <cstring>
#include <mutex>
#include <vector>

namespace nui {
namespace {

// 手写 ComPtr 而不是 Microsoft::WRL::ComPtr：MinGW 的 wrl/client.h 版本参差，
// 而这里只需要不到 20 行。少一个工具链差异点。
template <typename T>
class ComPtr {
public:
    ComPtr() = default;
    ~ComPtr() { reset(); }
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    T* get() const { return p_; }
    T** put() {
        reset();
        return &p_;
    }
    T* operator->() const { return p_; }
    explicit operator bool() const { return p_ != nullptr; }
    void reset() {
        if (p_) {
            p_->Release();
            p_ = nullptr;
        }
    }

private:
    T* p_ = nullptr;
};

// 解码会跑在解压工作线程上（不是 UI 线程），COM 必须每线程初始化。
// 用 MTA：这些线程没有消息泵，STA 会把跨套间调用变成消息投递，直接死等。
// RPC_E_CHANGED_MODE 表示线程已被别人初始化为别的模型 —— 那就借用，不能 CoUninitialize，
// 否则会把主人的引用计数打乱。
class ComScope {
public:
    ComScope() : hr_(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}
    ~ComScope() {
        if (hr_ == S_OK || hr_ == S_FALSE) CoUninitialize();
    }
    bool usable() const { return hr_ == S_OK || hr_ == S_FALSE || hr_ == RPC_E_CHANGED_MODE; }

private:
    HRESULT hr_;
};

// 进程级单例。IWICImagingFactory 是线程安全的（文档明确），可以跨线程共享；
// 但**创建**它要求调用线程已初始化 COM，所以放在 ComScope 之后。
IWICImagingFactory* wicFactory() {
    static IWICImagingFactory* instance = nullptr;
    static std::once_flag once;
    std::call_once(once, [] {
        IWICImagingFactory* raw = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(&raw)))) {
            instance = raw;
        }
    });
    return instance;
}

// EXIF Orientation(1..8) 的像素重排。
// 不用 WICBitmapTransformRotate90：那要额外一张 WIC 位图 + 一次拷贝，而且它只表达 4 种旋转，
// 表达不了 8 种镜像组合。一次 O(n) 重排便宜得多。
void applyOrientation(std::vector<uint32_t>& px, UINT& w, UINT& h, UINT o) {
    if (o < 2 || o > 8) return;
    const UINT sw = w;
    const UINT sh = h;
    const bool swap = (o >= 5);  // 5..8 都要转置，宽高互换
    const UINT dw = swap ? sh : sw;
    const UINT dh = swap ? sw : sh;

    std::vector<uint32_t> dst(static_cast<size_t>(dw) * dh);
    for (UINT y = 0; y < dh; ++y) {
        for (UINT x = 0; x < dw; ++x) {
            UINT sx = x, sy = y;
            switch (o) {
            case 2: sx = sw - 1 - x; break;                   // 水平镜像
            case 3: sx = sw - 1 - x; sy = sh - 1 - y; break;  // 180°
            case 4: sy = sh - 1 - y; break;                   // 垂直镜像
            case 5: sx = y; sy = x; break;                    // 主对角线
            case 6: sx = y; sy = sh - 1 - x; break;           // 顺时针 90°
            case 7: sx = sw - 1 - y; sy = sh - 1 - x; break;  // 副对角线
            case 8: sx = sw - 1 - y; sy = x; break;           // 逆时针 90°
            default: break;
            }
            dst[static_cast<size_t>(y) * dw + x] = px[static_cast<size_t>(sy) * sw + sx];
        }
    }
    px.swap(dst);
    w = dw;
    h = dh;
}

// 读 /app1/ifd/{ushort=274}（TIFF Orientation tag）。读不到就当 1（正常）。
UINT readOrientation(IWICBitmapFrameDecode* frame) {
    ComPtr<IWICMetadataQueryReader> reader;
    if (FAILED(frame->GetMetadataQueryReader(reader.put()))) return 1;

    PROPVARIANT v;
    PropVariantInit(&v);
    UINT o = 1;
    if (SUCCEEDED(reader->GetMetadataByName(L"/app1/ifd/{ushort=274}", &v))) {
        if (v.vt == VT_UI2) {
            o = v.uiVal;
        } else if (v.vt == VT_UI4) {
            o = static_cast<UINT>(v.ulVal);
        }
    }
    PropVariantClear(&v);
    return (o >= 1 && o <= 8) ? o : 1;
}

class WicCodec final : public IImageCodec {
public:
    const char* name() const override { return "wic"; }

    bool canDecode(const uint8_t* d, size_t n) const override {
        if (!d) return false;
        if (n >= 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF) return true;  // JPEG
        if (n >= 6 && std::memcmp(d, "GIF8", 4) == 0) return true;                // GIF87a/89a
        if (n >= 4 && ((d[0] == 'I' && d[1] == 'I' && d[2] == 0x2A && d[3] == 0x00) ||
                       (d[0] == 'M' && d[1] == 'M' && d[2] == 0x00 && d[3] == 0x2A))) {
            return true;  // TIFF 小端/大端
        }
        return false;
    }

    ImageRef decode(const uint8_t* data, size_t size, const DecodeOptions& opt,
                    DecodeError* err) const override {
        auto fail = [err](DecodeError e) -> ImageRef {
            if (err) *err = e;
            return nullptr;
        };

        if (!data || size < 4) return fail(DecodeError::Corrupt);
        // IWICStream::InitializeFromMemory 的长度是 DWORD；超过 4 GB 的图本来也不该走预览
        if (size > 0xFFFFFFFFull) return fail(DecodeError::TooLarge);

        ComScope com;
        if (!com.usable()) return fail(DecodeError::IoError);

        IWICImagingFactory* factory = wicFactory();
        if (!factory) return fail(DecodeError::Unsupported);

        ComPtr<IWICStream> stream;
        if (FAILED(factory->CreateStream(stream.put()))) return fail(DecodeError::IoError);
        // WIC 只读这段内存，不会改写；const_cast 是为了贴合它的签名
        if (FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(data),
                                                static_cast<DWORD>(size)))) {
            return fail(DecodeError::Corrupt);
        }

        ComPtr<IWICBitmapDecoder> decoder;
        if (FAILED(factory->CreateDecoderFromStream(stream.get(), nullptr,
                                                    WICDecodeMetadataCacheOnDemand, decoder.put()))) {
            return fail(DecodeError::Corrupt);
        }

        ComPtr<IWICBitmapFrameDecode> frame;
        if (FAILED(decoder->GetFrame(0, frame.put()))) return fail(DecodeError::Corrupt);

        UINT w = 0, h = 0;
        if (FAILED(frame->GetSize(&w, &h)) || w == 0 || h == 0) return fail(DecodeError::Corrupt);

        // 解压炸弹：必须在分配之前。压缩包里的 header 是不可信输入，
        // 200 字节声称 60000×60000 是最典型的一类。
        if (opt.maxPixels != 0 &&
            static_cast<size_t>(w) * static_cast<size_t>(h) > opt.maxPixels) {
            return fail(DecodeError::TooLarge);
        }

        // 目标尺寸：先算等比缩小后的期望值，再问 codec 能给多接近（JPEG 只给 2 的幂）。
        UINT cw = w, ch = h;
        if (opt.targetWidth > 0 && opt.targetHeight > 0) {
            const double s = std::min({1.0, static_cast<double>(opt.targetWidth) / w,
                                       static_cast<double>(opt.targetHeight) / h});
            UINT rw = std::max<UINT>(1, static_cast<UINT>(w * s + 0.5));
            UINT rh = std::max<UINT>(1, static_cast<UINT>(h * s + 0.5));
            ComPtr<IWICBitmapSourceTransform> xform;
            // 不用 IID_PPV_ARGS：MinGW 没有 WIC 接口的 __uuidof 特化
            const HRESULT hr = frame->QueryInterface(
                NUI_IID_WIC_SOURCE_TRANSFORM, reinterpret_cast<void**>(xform.put()));
            if (SUCCEEDED(hr) && SUCCEEDED(xform->GetClosestSize(&rw, &rh)) && rw > 0 && rh > 0) {
                cw = rw;
                ch = rh;
            } else {
                cw = std::max<UINT>(1, static_cast<UINT>(w * s + 0.5));
                ch = std::max<UINT>(1, static_cast<UINT>(h * s + 0.5));
            }
        }

        const UINT stride = cw * 4;
        std::vector<uint8_t> buf(static_cast<size_t>(stride) * ch);
        bool got = false;

        // 首选 DCT/原生域缩放：这是走 WIC 的主要理由，别把它绕过去
        if (cw != w || ch != h) {
            ComPtr<IWICBitmapSourceTransform> xform;
            if (SUCCEEDED(frame->QueryInterface(NUI_IID_WIC_SOURCE_TRANSFORM,
                                                reinterpret_cast<void**>(xform.put())))) {
                WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
                WICRect rc{0, 0, static_cast<INT>(cw), static_cast<INT>(ch)};
                got = SUCCEEDED(xform->CopyPixels(&rc, cw, ch, &fmt, WICBitmapTransformRotate0,
                                                  stride, static_cast<UINT>(buf.size()),
                                                  buf.data()));
            }
        }

        if (!got) {
            // 通用路径：codec 不支持 transform，或它给不了这个尺寸。解码 → 转格式 → 缩放。
            ComPtr<IWICFormatConverter> conv;
            if (FAILED(factory->CreateFormatConverter(conv.put()))) return fail(DecodeError::IoError);
            if (FAILED(conv->Initialize(frame.get(), GUID_WICPixelFormat32bppBGRA,
                                        WICBitmapDitherTypeNone, nullptr, 0.0,
                                        WICBitmapPaletteTypeCustom))) {
                return fail(DecodeError::Corrupt);
            }
            if (cw != w || ch != h) {
                ComPtr<IWICBitmapScaler> scaler;
                if (FAILED(factory->CreateBitmapScaler(scaler.put()))) return fail(DecodeError::IoError);
                // Fant：缩略图场景下比 Linear 干净一档，代价可忽略
                if (FAILED(scaler->Initialize(conv.get(), cw, ch, WICBitmapInterpolationModeFant))) {
                    return fail(DecodeError::IoError);
                }
                if (FAILED(scaler->CopyPixels(nullptr, stride, static_cast<UINT>(buf.size()),
                                              buf.data()))) {
                    return fail(DecodeError::Corrupt);
                }
            } else if (FAILED(conv->CopyPixels(nullptr, stride, static_cast<UINT>(buf.size()),
                                               buf.data()))) {
                return fail(DecodeError::Corrupt);
            }
        }

        // stride == cw*4 且无行填充，可以直接整体搬进 uint32 数组
        std::vector<uint32_t> px(static_cast<size_t>(cw) * ch);
        std::memcpy(px.data(), buf.data(), static_cast<size_t>(stride) * ch);

        UINT ow = cw, oh = ch;
        if (opt.applyExifOrientation) {
            applyOrientation(px, ow, oh, readOrientation(frame.get()));
        }

        // WIC 给的是直通 BGRA，绘制路径要预乘
        if (opt.premultiply) {
            for (uint32_t& p : px) {
                const uint32_t a = p >> 24;
                if (a == 255) continue;
                if (a == 0) {
                    p = 0;
                    continue;
                }
                const uint32_t r = (((p >> 16) & 0xFF) * a + 127) / 255;
                const uint32_t g = (((p >> 8) & 0xFF) * a + 127) / 255;
                const uint32_t b = ((p & 0xFF) * a + 127) / 255;
                p = (a << 24) | (r << 16) | (g << 8) | b;
            }
        }

        auto out = std::make_shared<ImageData>();
        out->width = static_cast<int>(ow);
        out->height = static_cast<int>(oh);
        out->pixels = std::move(px);

        if (err) *err = DecodeError::Ok;
        return ImageRef(out);
    }

    // frameCount 暂不实现：要为 GIF 每帧都建一次 decoder 才能数帧，成本高于收益。
    // 接口留着（IImageCodec::frameCount 有单帧默认实现），将来做动画预览时补。
};

} // namespace

namespace detail {

void registerPlatformImageCodecs() {
    // 优先级低于内置 png/bmp（它们魔数互斥，实际不冲突）；
    // 留成 -10 是为了将来有第三方后端时能明确排在 WIC 前面而不必改这里。
    registerImageCodec(std::make_shared<WicCodec>(), -10);
}

} // namespace detail
} // namespace nui

#endif // _WIN32

// NakedUI - 图像解码注册表 + Windows WIC 后端验收
//
// 这条路的失败模式都是"静默"的：坏图返回空、尺寸算错一格、炸弹没拦住变成 OOM，
// 界面上只表现为"缩略图不出来"，没有堆栈可看。所以每个断言都钉具体数值。
//
// 素材策略：不往仓库里塞二进制图。JPEG 用例在运行时用 WIC **编码器**当场造一张，
// 再交给 decodeImage 解回来 —— 编码→解码闭环是真跑过的，而不是拿假数据骗过 canDecode。
#include "nakedui/graphics/image.h"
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
#endif

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const char* what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what, detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

bool hasName(const std::vector<std::string>& names, const char* want) {
    for (const std::string& n : names) {
        if (n == want) return true;
    }
    return false;
}

// 左半红、右半蓝的纯色图（不透明 → 预乘即直通，方便比对）
std::vector<uint32_t> makeHalfRedBlue(int w, int h) {
    std::vector<uint32_t> px(static_cast<size_t>(w) * h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            px[static_cast<size_t>(y) * w + x] = (x < w / 2) ? 0xFFE03030u : 0xFF3030E0u;
        }
    }
    return px;
}

#if defined(_WIN32)

// 用 WIC 编码一张 JPEG 到内存
bool encodeJpeg(const std::vector<uint32_t>& bgra, int w, int h, std::vector<uint8_t>& out) {
    IWICImagingFactory* factory = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory)))) {
        return false;
    }

    IStream* stream = nullptr;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream))) {
        factory->Release();
        return false;
    }

    IWICBitmapEncoder* encoder = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    IPropertyBag2* props = nullptr;

    bool ok = SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &encoder));
    if (ok) ok = SUCCEEDED(encoder->Initialize(stream, WICBitmapEncoderNoCache));
    if (ok) ok = SUCCEEDED(encoder->CreateNewFrame(&frame, &props));
    if (ok) ok = SUCCEEDED(frame->Initialize(props));
    if (ok) ok = SUCCEEDED(frame->SetSize(static_cast<UINT>(w), static_cast<UINT>(h)));
    if (ok) {
        WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
        ok = SUCCEEDED(frame->SetPixelFormat(&fmt));
    }
    if (ok) {
        // 必须走 WriteSource，不能 WritePixels：
        // JPEG 帧不支持 32bppBGRA，SetPixelFormat 会把格式改成 24bppBGR，
        // 此时再按 4 字节/像素塞 BGRA 数据就是整幅错位（表现为颜色全乱、尺寸却不变）。
        // WriteSource 会自己做格式转换。
        IWICBitmap* srcbmp = nullptr;
        if (SUCCEEDED(factory->CreateBitmapFromMemory(
                static_cast<UINT>(w), static_cast<UINT>(h), GUID_WICPixelFormat32bppBGRA,
                static_cast<UINT>(w) * 4, static_cast<UINT>(w) * static_cast<UINT>(h) * 4,
                const_cast<BYTE*>(reinterpret_cast<const BYTE*>(bgra.data())), &srcbmp))) {
            ok = SUCCEEDED(frame->WriteSource(srcbmp, nullptr));
            srcbmp->Release();
        } else {
            ok = false;
        }
    }
    if (ok) ok = SUCCEEDED(frame->Commit());
    if (ok) ok = SUCCEEDED(encoder->Commit());

    if (ok) {
        STATSTG st{};
        HGLOBAL hg = nullptr;
        if (SUCCEEDED(stream->Stat(&st, STATFLAG_NONAME)) && st.cbSize.QuadPart > 0 &&
            SUCCEEDED(GetHGlobalFromStream(stream, &hg))) {
            const void* p = GlobalLock(hg);
            if (p) {
                const uint8_t* b = static_cast<const uint8_t*>(p);
                out.assign(b, b + static_cast<size_t>(st.cbSize.QuadPart));
            }
            GlobalUnlock(hg);
        }
    }

    if (props) props->Release();
    if (frame) frame->Release();
    if (encoder) encoder->Release();
    stream->Release();
    factory->Release();
    return !out.empty();
}

#endif // _WIN32

} // namespace

int main() {
#if defined(_WIN32)
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
#endif

    // ---- 1. 后端清单：内置必须有 png/bmp，Windows 上还应多出 wic ----
    {
        const std::vector<std::string> names = imageCodecNames();
        std::string joined;
        for (const std::string& n : names) joined += n + " ";
        check(hasName(names, "png"), "registry has png", joined);
        check(hasName(names, "bmp"), "registry has bmp", joined);
#if defined(_WIN32)
        check(hasName(names, "wic"), "registry has wic", joined);
#endif
    }

    // ---- 2. 认不出的数据：Unsupported，不是崩溃 ----
    {
        const uint8_t garbage[16] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
                                     0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10};
        DecodeError e = DecodeError::Ok;
        const ImageRef img = decodeImage(garbage, sizeof(garbage), {}, &e);
        check(!img && e == DecodeError::Unsupported, "garbage -> unsupported", decodeErrorName(e));
    }

    // ---- 3. 极小输入：不能越界读魔数 ----
    {
        const uint8_t one = 0xFF;
        DecodeError e = DecodeError::Ok;
        const ImageRef img = decodeImage(&one, 1, {}, &e);
        check(!img && e == DecodeError::Unsupported, "1 byte -> unsupported", decodeErrorName(e));
    }

#if defined(_WIN32)
    // ---- 4. 截断的 JPEG：认得出魔数，但数据不完整 → Corrupt ----
    {
        const uint8_t truncated[8] = {0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 0x4A, 0x46};
        DecodeError e = DecodeError::Ok;
        const ImageRef img = decodeImage(truncated, sizeof(truncated), {}, &e);
        check(!img && e == DecodeError::Corrupt, "truncated jpeg -> corrupt", decodeErrorName(e));
    }

    const int W = 64, H = 48;
    const std::vector<uint32_t> src = makeHalfRedBlue(W, H);
    std::vector<uint8_t> jpeg;
    if (!encodeJpeg(src, W, H, jpeg)) {
        std::printf("SKIP wic 后端不可用（系统缺 JPEG 编码器），跳过 WIC 用例\n");
    } else {
        check(static_cast<int>(jpeg.size()) > 128, "jpeg encoded",
              std::to_string(jpeg.size()) + " bytes");

        // ---- 5. 原尺寸解码：尺寸与颜色都要对 ----
        {
            DecodeOptions opt;
            DecodeError e = DecodeError::Ok;
            const ImageRef img = decodeImage(jpeg.data(), jpeg.size(), opt, &e);
            check(img != nullptr, "jpeg decode ok", decodeErrorName(e));
            if (img) {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "%dx%d", img->width, img->height);
                check(img->width == W && img->height == H, "jpeg size", buf);

                // JPEG 有损 + 4:2:0 色度下采样，取块中心、容差放宽
                const Color left = pixelColor(*img, 4, H / 2);
                const Color right = pixelColor(*img, W - 5, H / 2);
                std::snprintf(buf, sizeof(buf), "left(%d,%d,%d) right(%d,%d,%d)", left.r, left.g,
                              left.b, right.r, right.g, right.b);
                check(left.r > 150 && left.b < 110 && right.b > 150 && right.r < 110,
                      "jpeg colors", buf);
            }
        }

        // ---- 6. 目标尺寸：契约是"不超过这个框"，且保持长宽比 ----
        {
            DecodeOptions opt;
            opt.targetWidth = 16;
            opt.targetHeight = 16;
            DecodeError e = DecodeError::Ok;
            const ImageRef img = decodeImage(jpeg.data(), jpeg.size(), opt, &e);
            check(img != nullptr, "jpeg scaled ok", decodeErrorName(e));
            if (img) {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "%dx%d", img->width, img->height);
                check(img->width <= 16 && img->height <= 16, "scaled within box", buf);
                // 64:48 = 4:3，缩进 16×16 后应是 16×12
                check(img->width == 16 && img->height == 12, "scaled keeps aspect", buf);
            }
        }

        // ---- 7. 解压炸弹拦截：必须在分配之前返回 TooLarge ----
        {
            DecodeOptions opt;
            opt.maxPixels = 100;  // 64×48 = 3072 > 100
            DecodeError e = DecodeError::Ok;
            const ImageRef img = decodeImage(jpeg.data(), jpeg.size(), opt, &e);
            check(!img && e == DecodeError::TooLarge, "oversize -> too-large", decodeErrorName(e));
        }

        // ---- 8. 关掉预乘：不透明图的直通值应与预乘值一致 ----
        {
            DecodeOptions opt;
            opt.premultiply = false;
            DecodeError e = DecodeError::Ok;
            const ImageRef img = decodeImage(jpeg.data(), jpeg.size(), opt, &e);
            check(img != nullptr, "jpeg no-premultiply ok", decodeErrorName(e));
            if (img) {
                const Color c = pixelColor(*img, 4, H / 2);
                check(c.a == 255, "opaque alpha preserved", std::to_string(c.a));
            }
        }
    }
#endif // _WIN32

    std::printf(g_fails == 0 ? "\nALL PASS\n" : "\n%d FAILED\n", g_fails);
#if defined(_WIN32)
    CoUninitialize();
#endif
    return g_fails == 0 ? 0 : 1;
}

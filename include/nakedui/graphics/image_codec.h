// NakedUI - 图像解码器接口（内核与平台后端之间的唯一契约）
//
// 为什么要这层：解码实现随平台而变 —— Windows 用 WIC，macOS 用 ImageIO，
// Linux 没有系统 API，只能引第三方（libjpeg-turbo 之类）。调用方（Bitmap::loadMemory、
// 预览面板、缩略图网格）不该知道这些差异，所以只在"内存块 → ImageRef"这一层抽象。
//
// 三条设计约束都会影响将来加后端，别随手改：
//   1. 尺寸语义统一用**目标像素尺寸**，不是缩放下标。WIC 内部换算成 2 的幂 + scaler，
//      ImageIO 直接收 ThumbnailMaxPixelSize，libjpeg 换算 scale_num/denom。
//      用"分母"表达会把接口绑死在某一个库上。
//   2. 错误码归一化，绝不把 HRESULT / OSStatus 透到接口外。
//   3. 预留多帧（frameCount）。GIF 与多帧 TIFF 在 WIC 和 ImageIO 都是现成能力，
//      接口锁死成单帧的话，将来做动画预览要改签名。
#pragma once

#include "image.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace nui {

enum class DecodeError {
    Ok = 0,
    Unsupported,  // 没有后端认这段魔数
    Corrupt,      // 认出来了，但数据坏了
    TooLarge,     // 超过 DecodeOptions::maxPixels
    IoError,      // 后端内部失败（COM / 内存 / 流）
};

const char* decodeErrorName(DecodeError e);

struct DecodeOptions {
    // 目标像素尺寸：等比缩放到"不超过这个框"。0 表示要原尺寸。
    // 后端应尽量在**解码阶段**完成缩放（WIC/ImageIO 的 DCT 缩放），不要解完再缩。
    int targetWidth = 0;
    int targetHeight = 0;

    // 像素总数上限。解压软件面对的是不可信输入：200 字节的 header 就能声称
    // 60000×60000（14.4 GB），必须在分配之前拦住，而不是等 OOM 或等用户等到死。
    size_t maxPixels = 64u * 1024 * 1024;

    // 应用 EXIF Orientation。压缩包里的手机照片躺平是横的，预览得是正的。
    bool applyExifOrientation = true;

    // true：输出预乘 BGRA（绘制路径要的就是这个）；false：输出直通 RGBA（导出用）。
    bool premultiply = true;
};

class IImageCodec {
public:
    virtual ~IImageCodec() = default;

    // 稳定短名，用于日志、关于窗口、imageCodecNames()
    virtual const char* name() const = 0;

    // 只嗅魔数，不解码。必须能在几十字节上给出答案，且对任意输入不崩。
    virtual bool canDecode(const uint8_t* data, size_t size) const = 0;

    // 失败返回 nullptr 并填 err。实现不抛异常、不打日志 ——
    // 坏图应该让界面退化，而不是把异常甩到渲染线程上。
    virtual ImageRef decode(const uint8_t* data, size_t size, const DecodeOptions& opt,
                            DecodeError* err) const = 0;

    // 多帧探测（GIF / 多帧 TIFF）。默认单帧。
    virtual int frameCount(const uint8_t* data, size_t size) const {
        (void)data;
        (void)size;
        return 1;
    }
};

// 注册一个后端。priority 大的先试；同优先级按注册顺序。
// 线程安全：可在任意线程调用（注册表用函数内静态 + call_once，不用全局对象，
// 避免静态初始化顺序问题）。
void registerImageCodec(std::shared_ptr<const IImageCodec> codec, int priority = 0);

// 当前可用的后端名（调试 / 关于窗口）
std::vector<std::string> imageCodecNames();

// 统一入口：按优先级逐个问 canDecode，命中就 decode。
ImageRef decodeImage(const uint8_t* data, size_t size, const DecodeOptions& opt = {},
                     DecodeError* err = nullptr);

// ---------------------------------------------------------------- 平台钩子
//
// 由 src/platform/<platform>/ 下的 *_image_codec.cpp 实现，内部调 registerImageCodec()。
// 用显式钩子而不是静态对象注册：静态初始化顺序在跨 TU 时不可控，
// 这条路上出问题表现为"偶发第一次解码拿不到后端"，极难查。
namespace detail {
void registerPlatformImageCodecs();
} // namespace detail

} // namespace nui

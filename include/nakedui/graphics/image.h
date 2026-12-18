// NakedUI - 位图（内核自有，零第三方）
//
// 存储格式与 Surface 一致：预乘 BGRA（0xAARRGGBB），行紧凑无 padding。
// 选预乘不是随手决定的：纹理采样要在"预乘空间"插值才正确（否则透明像素的
// 颜色会渗进边缘），而混合公式本来就用预乘，解码时一次乘法换掉每帧的换算。
//
// 对外 API（pixelColor）给出的是直通 RGBA —— 与"内部预乘、对外直通"的全局约定一致。
#pragma once

#include "nakedui/core/color.h"
#include "geometry.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace nui {

// 图像内容指纹的体积门槛（I5）。
// 低于它的图（图标、九宫格底、头像、位图遮罩）**按内容**标识身份：同一张 PNG 重新解码、
// 主题切换重载资源、cropped/scaled 出新对象，都还能命中图层与遮罩缓存。
// 高于它的图（PDF 页面、照片、截图）只按 (uid,version) 标识：算指纹要扫全部像素，
// 而那类图本来就按对象持有，没有"同内容多对象"的常态。
inline constexpr size_t kIdentityByContentMaxBytes = 64 * 1024;

// 进程内唯一图像号。0 保留给"没有图"。
uint64_t nextImageUid();

struct ImageData {
    int width = 0;
    int height = 0;
    std::vector<uint32_t> pixels;  // 预乘 BGRA

    // ---- 身份（I5）----
    // 为什么不能拿裸指针当身份：
    //   1. 地址会复用。一张图释放后新图可能落在同一地址 —— 只存 bits 的缓存
    //      （软遮罩 specMasks）就会把新图的遮罩认成旧图的，画面出现"幽灵内容"；
    //   2. 指针不能表达"同一张图改过内容"，也不能表达"两张图内容一样"。
    // uid 回答"是哪张图"，version 回答"第几版"，contentTag 回答"像素是什么"。
    // 拷贝构造分配**新** uid：副本是另一张图（COW 之后两者会分叉）。
    uint64_t uid = nextImageUid();
    uint32_t version = 1;

    // 内容指纹（懒算，0 = 还没算）。只对小图有意义，见 identity()。
    // 用 atomic 是为了"渲染准备阶段单线程懒算、别的线程只读"这条路径上无 UB；
    // x86-64 上 relaxed 读写就是一条 mov，代价为零。
    mutable std::atomic<uint64_t> contentTag{0};

    // ---- mip 链（I1）----
    // 下一级 = 本级 2×2 面积平均（预乘空间平均就是面积平均，无需解预乘）。
    // **懒建**：只有真的被大比例缩小时才生成，生成后按 shared_ptr 挂在父级上，
    // 父级活着它就不会被回收。用 mutex 保护（见 mipNext 的注释），
    // 所以 ImageData 不要按值拷贝（Bitmap 本来就是 shared_ptr 语义）。
    mutable std::shared_ptr<const ImageData> mipNext;
    int mipLevel = 0;  // 0 = 原图

    ImageData() = default;
    // 拷贝 = 造一张**新图**：新 uid、version 归 1、指纹重算、mip 链不继承
    // （继承旧 mip 是错的：mip 里是旧像素，改内容后缩略图会显示上一版）。
    ImageData(const ImageData& o)
        : width(o.width), height(o.height), pixels(o.pixels), mipLevel(o.mipLevel) {}
    ImageData& operator=(const ImageData& o) {
        if (this == &o) return *this;
        width = o.width;
        height = o.height;
        pixels = o.pixels;
        mipLevel = o.mipLevel;
        uid = nextImageUid();  // 内容换了就是另一张图
        ++version;
        contentTag.store(0, std::memory_order_relaxed);
        mipNext.reset();
        return *this;
    }

    bool empty() const { return width <= 0 || height <= 0 || pixels.empty(); }
    size_t bytes() const { return pixels.size() * sizeof(uint32_t); }
    // 预乘值（内部用）
    uint32_t at(int x, int y) const { return pixels[static_cast<size_t>(y) * width + x]; }

    // 哈希用的身份。**这是渲染器唯一该用的图像标识**，别再用 image.get()。
    //   小图：内容指纹（同内容 ⇒ 同身份 ⇒ 缓存可命中）
    //   大图：uid 与 version 的混合（O(1)，不扫像素）
    // 尺寸永远参与：2×2 全红与 1×4 全红像素相同，但采样结果不同。
    uint64_t identity() const {
        if (bytes() <= kIdentityByContentMaxBytes) {
            const uint64_t tag = contentTag.load(std::memory_order_relaxed);
            if (tag != 0) return tag;
            uint64_t t = computeContentTag();
            contentTag.store(t, std::memory_order_relaxed);
            return t;
        }
        return (uid * 0x9E3779B97F4A7C15ull) ^ (static_cast<uint64_t>(version) << 1);
    }

    // 强制算/重算内容指纹（大图也可以要，用于资源去重这类低频判断）
    uint64_t computeContentTag() const;
};

using ImageRef = std::shared_ptr<const ImageData>;

// 直通 RGBA（解预乘），用于取色、灰化、调试
Color pixelColor(const ImageData& img, int x, int y);
// 去饱和（灰度）副本：保留原 alpha，尺寸不变。用于禁用态位图。空图返回 nullptr。
ImageRef grayscaleImage(const ImageRef& img);
// 生成一张纯色图（占位符 / 单测素材）
ImageRef makeSolidImage(int w, int h, const Color& c);

// ---- mip 链（I1）----
// 下一级：宽高各减半（奇数向上取整，边缘 clamp 复用最后一列/行），
// 4 个像素在**预乘空间**取平均 —— 预乘值的平均就是面积平均，不会像解预乘再平均那样
// 让透明边缘渗进黑。首次调用生成并挂到 img.mipNext 上，之后直接返回（幂等）。
// 线程安全：内部用一把全局 mutex（只在"还没建"时争用，实测 ~20ns）；
// 渲染线程与 UI 线程同时首次画同一张图的缩略图时不会重复建出两份。
ImageRef mipNext(const ImageData& img);
// 沿链取第 level 级：level 超过链长时返回最末一级（链到 1×1 为止），空图返回 nullptr。
// 收 ImageRef 而不是 ImageData&：level=0 要能原样把这张图还回去（拥有权语义）。
ImageRef mipAt(const ImageRef& img, int level);

// ---------------------------------------------------------------- 绘制期采样档位
//
// 只管"画的时候怎么取源像素"，与 Bitmap::Sampling（CPU 侧造图工具）分开，互不牵动。
// Nearest / Bilinear 就是原来的两条路，逐位不变；另外三档走核加权的重采样：
//   · 缩小时核按 1/scale 自动加宽 —— Box 退化成面积平均，CatmullRom/Lanczos3 退化成
//     "带抗锯齿的低通"，这才是消除摩尔纹的关键（只取 4 邻点的双线性做不到）；
//   · 放大时 CatmullRom 无过冲、边缘干净，Lanczos3 更锐但会 ring。
// UI 资源（九宫格底、装饰图、图标底图）尺寸都很小，质量优先；大图（PDF 页面）
// 仍建议 Nearest/Bilinear，或者走 Bitmap 预缩放 + 1:1 贴。
enum class ImageQuality : uint8_t {
    Nearest,
    Bilinear,
    Box,
    CatmullRom,
    Lanczos3,
    // 各向异性（I2）：斜看（旋转/斜切/3D 变换）时按足迹的椭圆形状采样，
    // 而不是退化成 4 邻点双线性。轴对齐（无变换）时与 Lanczos3 完全等价。
    // 成本随"椭圆长短轴比"增长，上限由 EngineConfig::maxAnisotropy 控制（默认 8）。
    // 用途：旋转的图纸/表格截图、斜切的卡片封面、透视缩略图。
    Anisotropic,
};

// ---------------------------------------------------------------- 值语义位图
//
// 三层分工，别混：
//   ImageData  预乘 BGRA 的像素块（纯数据，谁都不拥有）
//   ImageRef   shared_ptr<const ImageData>，绘制接口收的就是它（零拷贝共享）
//   Bitmap     带值语义的位图句柄（内部 shared_ptr + COW），负责"造图"：
//              解码 / 缩放 / 旋转 / 翻转 / 裁剪 / 存盘
//
// 名字不叫 Image 是因为 nui::Image 已经是贴图控件（widgets/image.h）；这层是给
// 内核与宿主用的像素工具，和控件无关。
class Bitmap {
public:
    Bitmap() = default;
    // 空白画布（全透明），w/h 非正数时得到空图
    Bitmap(int w, int h);

    // 从一段"预乘 BGRA"内存拷一份。strideBytes <= 0 表示行紧凑（w*4）。
    // pdfium 的 FPDFBitmap_BGRA 缓冲区直接喂进来即可（它已经是预乘）。
    static Bitmap fromBuffer(int w, int h, int strideBytes, const void* pixels);

    // 从共享只读视图构造：内部共享同一份像素（不拷贝），首次写操作前自动 detach，
    // 不会改动原 ImageRef。用来把手上的 ImageRef 接进 scaled/cropped 等造图流程。
    static Bitmap fromImage(const ImageRef& img);

    // 按内容（魔数）识别 PNG / BMP，失败返回空图。解码器不抛异常、不打日志。
    static Bitmap load(const std::string& path);
    static Bitmap loadMemory(const uint8_t* data, size_t size);

    bool savePng(const std::string& path) const;

    bool valid() const { return data_ && !data_->empty(); }
    int width() const { return data_ ? data_->width : 0; }
    int height() const { return data_ ? data_->height : 0; }
    size_t bytes() const { return data_ ? data_->bytes() : 0; }
    bool empty() const { return !valid(); }

    // 预乘 BGRA，行紧凑
    const uint32_t* pixels() const { return valid() ? data_->pixels.data() : nullptr; }
    // 写指针：内部先 detach（COW），拿到的缓冲归调用方独占
    uint32_t* mutablePixels();
    // 直通 RGBA（解预乘），越界返回透明
    Color colorAt(int x, int y) const;

    // 共享只读视图：不拷贝，交给 Canvas::drawImage 用
    ImageRef ref() const { return data_; }

    // ---- 变换 ----
    // 历史三档（解析式实现，只在 CPU 造图用；行为已冻结，勿改）：
    // Box = 面积平均（缩小时唯一正确的档，放大退化为 Bilinear）
    enum class Sampling : uint8_t { Nearest, Bilinear, Box };
    Bitmap scaled(int w, int h, Sampling s = Sampling::Box) const;

    // 五档（I4）：**和渲染器里的 drawImage 走完全同一套实现**（raster/resample.cpp），
    // 所以"先 CPU 缩好再 1:1 贴"与"直接缩着贴"结果一致。新代码请用这一版。
    //  - Nearest / Bilinear：与上面 Sampling 两档逐位相同（同一循环）；
    //  - Box / CatmullRom / Lanczos3：核加权两遍可分离，缩小时核自动加宽；
    //    比例 < 1/2 且源是整张图时自动沿 mip 链降级（EngineConfig::mipmapDownscale）。
    //  - 与 Sampling::Box（解析面积平均）差 ≤1 灰阶，那是"离散抽头 vs 解析积分"的固有差别。
    // 同尺寸仍直接共享像素（不拷贝）。
    Bitmap scaled(int w, int h, ImageQuality q) const;
    Bitmap mirrored(bool horizontal, bool vertical = false) const;
    Bitmap cropped(const Rect& r) const;
    // 顺时针旋转，只认 90 的整数倍（其余按最近的 90 倍处理）。
    // 页面旋转、竖排前处理这类场景一律走这条，不碰重采样。
    Bitmap rotated90(int degrees) const;

    // 通道换算：预乘 ↔ 直通（导出、交给外部工具时用）
    Bitmap unpremultiplied() const;
    Bitmap premultiplied() const;

private:
    std::shared_ptr<ImageData> data_;
    void detach();
};

// ---------------------------------------------------------------- 解码
namespace png {

// 解 PNG（8/16 位；灰度 / RGB / 调色板 / 带 alpha 五种颜色类型；非隔行）。
// 失败返回 nullptr —— 解码器不抛异常，也不打印：坏图应该让界面退化，而不是崩。
ImageRef decodePng(const uint8_t* data, size_t size);
// 最近一次失败原因（调试 / 界面提示用，静态字符串）
const char* lastError();

} // namespace png

namespace bmp {

// 解 BMP（未压缩：24/32 位 BI_RGB，8 位调色板）。其余格式返回 nullptr。
ImageRef decodeBmp(const uint8_t* data, size_t size);
const char* lastError();

} // namespace bmp

} // namespace nui
// NakedUI 内核：软件光栅器（与平台无关、无状态、可多线程并发调用）
#pragma once

#include "nakedui/brush.h"
#include "nakedui/image.h"
#include "nakedui/surface.h"

#include <cstdint>
#include <vector>

namespace nui {

using Contours = std::vector<std::vector<PointF>>;

// 纯色画刷：同时准备"预乘 sRGB"（不透明快路径）与"线性预乘"（gamma 路径）两套值。
// 注意：这是内核内部给光栅器用的定值化结构，对外的用户级画刷是 nakedui/brush.h 的 Brush。
struct RasterBrush {
    uint32_t srgb = 0;   // 预乘 sRGB
    float l0 = 0.f;      // 预乘线性, bit0..7
    float l1 = 0.f;      // bit8..15
    float l2 = 0.f;      // bit16..23
    float alpha = 1.f;   // 直通 alpha（0..1），半透明源要靠它算 source-over 的 dst 权重
    bool gamma = false;
};

RasterBrush makeBrush(const Color& c, PixelFormat format, bool gamma);

// 圆角裁剪遮罩：最多两层，坐标为设备坐标，值是 0..255 的覆盖率
struct ClipMask {
    const uint8_t* bits[2] = {nullptr, nullptr};
    int stride[2] = {0, 0};
    int ox[2] = {0, 0};
    int oy[2] = {0, 0};
    int count = 0;

    bool empty() const { return count == 0; }
    // 像素 (x,y) 处的裁剪覆盖率（两层相乘）
    inline uint32_t at(int x, int y) const {
        if (count == 0) return 255u;
        uint32_t v = bits[0][static_cast<size_t>(y - oy[0]) * static_cast<size_t>(stride[0]) + (x - ox[0])];
        if (count > 1) {
            const uint32_t v2 =
                bits[1][static_cast<size_t>(y - oy[1]) * static_cast<size_t>(stride[1]) + (x - ox[1])];
            v = (v * v2) / 255u;
        }
        return v;
    }
};

class Rasterizer {
public:
    // 填充多边形（非零环绕规则，可含多个子路径）
    void fill(Surface& s, const Contours& contours, const RasterBrush& brush, const ClipMask* cm = nullptr) const;
    // 同一填充，但外部已知轮廓包围盒：免去每 tile 重算包围盒（O(点数) × tile 数）
    void fill(Surface& s, const Contours& contours, const Rect& boundsHint, const RasterBrush& brush,
              const ClipMask* cm = nullptr) const;

    // 轴对齐矩形快速路径
    void fillRectFast(Surface& s, const Rect& r, const RasterBrush& brush, const ClipMask* cm = nullptr) const;

    // 用 8 位覆盖图着色
    void blitCoverage(Surface& s, int x, int y, const uint8_t* cov, int cw, int ch, int covStride,
                      const RasterBrush& brush, const ClipMask* cm = nullptr) const;
    // 同上，但逆时针转 90° 落笔：目标尺寸 = (ch, cw)。竖排/旋转文字用。
    void blitCoverageRot90(Surface& s, int x, int y, const uint8_t* cov, int cw, int ch, int covStride,
                           const RasterBrush& brush, const ClipMask* cm = nullptr) const;

    // ---- 渐变 ----
    // 逐像素采样的填充（线性/径向）。t 由几何直接算出，无纹理、无查找表。
    void fillGradient(Surface& s, const Contours& contours, const Rect& boundsHint, const Brush& g, PixelFormat fmt,
                      bool gamma, const ClipMask* cm = nullptr) const;
    void fillRectGradient(Surface& s, const Rect& r, const Brush& g, PixelFormat fmt, bool gamma,
                          const ClipMask* cm = nullptr) const;

    // 轮廓 -> 8 位覆盖图（用于字形图集）
    static void coverage(const Contours& contours, int w, int h, std::vector<uint8_t>& out);
};

// 采样渐变在设备坐标 (x,y) 处的直通色（sRGB）
Color sampleGradient(const Brush& g, float x, float y);

Rect contoursBounds(const Contours& cs);

// 预乘像素块 alpha 上屏（图层缓存用）：src 是预乘 BGRA/RGBA，at 为目标表面里的左上角
void blitPremul(Surface& dst, const uint32_t* src, int sw, int sh, const Point& at, bool gamma = false);
// 同上，但已知块内 alpha 全 255：逐行 memcpy，省掉逐像素混合
void blitOpaque(Surface& dst, const uint32_t* src, int sw, int sh, const Point& at);
// 同上，但走圆角裁剪遮罩（每像素再乘一次覆盖率）
void blitPremulMasked(Surface& dst, const uint32_t* src, int sw, int sh, const Point& at, bool gamma,
                      const ClipMask& cm);

// 位图 blit（可缩放）：src 是图片像素矩形，dstRect 是设备像素目标矩形。
// smooth=false 走最近邻；true 在预乘空间做双线性 —— 预乘插值才不会让透明边缘渗出黑边。
void blitImage(Surface& dst, const ImageData& img, const Rect& src, const Rect& dstRect, float alpha,
               const ClipMask* cm, bool smooth, bool gamma);

// 生成一张圆角矩形的 8 位覆盖率遮罩（渲染器按尺寸缓存它）
void makeRoundRectMask(int w, int h, float radius, std::vector<uint8_t>& out);

// gamma 模式下的预乘 source-over（线性空间合成）。
// 组透明合成、图层 blit 都必须走它，否则"先离屏再叠加"和"直接画"会对不上。
uint32_t blendPremulLinear(uint32_t dst, uint32_t src, uint32_t cov);

} // namespace nui
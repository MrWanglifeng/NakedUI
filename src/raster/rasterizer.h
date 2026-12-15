// NakedUI 内核：软件光栅器（与平台无关、无状态、可多线程并发调用）
#pragma once
#include <span>

#include "nakedui/graphics/brush.h"
#include "nakedui/graphics/image.h"
#include "nakedui/graphics/path.h"
#include "nakedui/graphics/surface.h"
#include "nakedui/graphics/transform.h"

#include <cstdint>
#include <vector>

namespace nui {

using Contours = std::vector<std::vector<PointF>>;

// 纯色画刷：同时准备"预乘 sRGB"（不透明快路径）与"线性预乘"（gamma 路径）两套值。
// 注意：这是内核内部给光栅器用的定值化结构，对外的用户级画刷是 nakedui/graphics/brush.h 的 Brush。
struct RasterBrush {
    uint32_t srgb = 0;   // 预乘 sRGB
    float l0 = 0.f;      // 预乘线性, bit0..7
    float l1 = 0.f;      // bit8..15
    float l2 = 0.f;      // bit16..23
    float alpha = 1.f;   // 直通 alpha（0..1），半透明源要靠它算 source-over 的 dst 权重
    bool gamma = false;
};

RasterBrush makeBrush(const Color& c, PixelFormat format, bool gamma);

// 裁剪遮罩：最多四层，坐标为设备坐标，值是 0..255 的覆盖率。
// 层 0/1 是圆角矩形（按尺寸缓存），层 2 是任意路径（按几何+落点缓存），
// 层 3 是软遮罩（S5：渐变/图像 alpha，按 spec 缓存）。
// 全乘起来就是最终覆盖率 —— 单一机制，不再为"路径裁剪""软遮罩"各开一条合成路径。
struct ClipMask {
    static constexpr int kMaxLayers = 4;
    const uint8_t* bits[kMaxLayers] = {nullptr, nullptr, nullptr, nullptr};
    int stride[kMaxLayers] = {0, 0, 0, 0};
    int ox[kMaxLayers] = {0, 0, 0, 0};
    int oy[kMaxLayers] = {0, 0, 0, 0};
    int count = 0;

    bool empty() const { return count == 0; }
    // 整行取基址：p[x] 就等于 at(x,y) 里该层的取值。热路径每行只算一次，
    // 避免 at() 逐像素重算 (y-oy)*stride。
    inline const uint8_t* rowBase(int y, int layer) const {
        return bits[layer] + static_cast<ptrdiff_t>(y - oy[layer]) * stride[layer] - ox[layer];
    }
    // 像素 (x,y) 处的裁剪覆盖率（各层相乘）
    inline uint32_t at(int x, int y) const {
        if (count == 0) return 255u;
        uint32_t v = bits[0][static_cast<size_t>(y - oy[0]) * static_cast<size_t>(stride[0]) + (x - ox[0])];
        for (int i = 1; i < count; ++i) {
            const uint32_t v2 =
                bits[i][static_cast<size_t>(y - oy[i]) * static_cast<size_t>(stride[i]) + (x - ox[i])];
            v = (v * v2) / 255u;
        }
        return v;
    }
    // 热路径省一次除法：x*y/255 的整数近似（误差 < 1/255，肉眼不可见）
    static inline uint32_t mulCoverage(uint32_t a, uint32_t b) {
        const uint32_t t = a * b + 0x80u;
        return (t + (t >> 8)) >> 8;
    }
};

class Rasterizer {
public:
    // 填充多边形（可含多个子路径）。rule 决定内外（G7）：
    //   NonZero 默认，与历史行为逐位相同；EvenOdd 用于自交轮廓（星形/镂空图标/PDF 的 f*）。
    void fillBatch(Surface& s, const Contours& cs, const RasterBrush& brush, const ClipMask* cm) const;
    void fill(Surface& s, const Contours& contours, const RasterBrush& brush, const ClipMask* cm = nullptr,
              FillRule rule = FillRule::NonZero) const;
    // 同一填充，但外部已知轮廓包围盒：免去每 tile 重算包围盒（O(点数) × tile 数）
    void fill(Surface& s, const Contours& contours, const Rect& boundsHint, const RasterBrush& brush,
              const ClipMask* cm = nullptr, FillRule rule = FillRule::NonZero) const;

    // 轮廓 → 8 位覆盖率块（T3 旋转文字缓存用）。
    //
    // 与 fill 的关系是"同一趟扫描、少一步合成"：同样的 area、同样的 shapeSubSamples +
    // allowInterior，内部整段写 255，边缘写 round(v*255)，与 fill 的 sink 一一对应。
    // 之后调用方拿这张图走 blitCoverage，合成落到 blendPremultiplied(dst, src, a) ——
    // 正是 fill 内部用的那个函数（sa==255 且 a==255 时它就是 `return src`，与 fill 的
    // 整段覆写逐位相同）。所以"缓存覆盖率 + blit"与"每次都 fill"的输出逐字节相同。
    //
    // area 用**世界坐标**，和 fill 的 boundsHint 完全一致；out 里按 (x-area.x, y-area.y)
    // 落位。之所以不先平移轮廓再栅格化：把 105.00001 变成 1.00001 会改变 float 的舍入，
    // 扫描线算出的交点 x 会有末位差，边缘覆盖率就差 1（pt=28 的斜排实测 4 个像素 ±1）。
    // 世界坐标入、索引偏移出，浮点运算序列与 fill 逐条相同。
    void fillToCoverage(const Contours& contours, const Rect& area, std::vector<uint8_t>& out,
                        FillRule rule = FillRule::NonZero) const;

    // 轴对齐矩形快速路径
    void fillRectFast(Surface& s, const Rect& r, const RasterBrush& brush, const ClipMask* cm = nullptr) const;

    // 亚像素轴对齐矩形（G3）：四条边可以是小数。
    //
    // 为什么单独开一条而不是让它走通用扫描线：矩形是"覆盖率可分离"的形状 ——
    // cov(x,y) = cx(x) · cy(y)，最多只有 2 行和 2 列是残的，内部整块覆盖率恒 255。
    // 于是内部直接复用 fillRectFast（含遮罩/半透明/gamma 的全部既有处理），
    // 四条残边只算一次覆盖率再 blitCoverage。比轮廓扫描快一个量级，结果还更准
    // （没有子采样近似：矩形边界与像素的相交面积是解析解）。
    void fillRectSub(Surface& s, const RectF& r, const RasterBrush& brush, const ClipMask* cm = nullptr) const;

    // 用 8 位覆盖图着色
    void blitCoverage(Surface& s, int x, int y, const uint8_t* cov, int cw, int ch, int covStride,
                      const RasterBrush& brush, const ClipMask* cm = nullptr) const;
    // 同上，但逆时针转 90° 落笔：目标尺寸 = (ch, cw)。竖排/旋转文字用。
    void blitCoverageRot90(Surface& s, int x, int y, const uint8_t* cov, int cw, int ch, int covStride,
                           const RasterBrush& brush, const ClipMask* cm = nullptr) const;

    // ---- 渐变 ----
    // 逐像素采样的填充（线性/径向）。t 由几何直接算出，无纹理、无查找表。
    void fillGradient(Surface& s, const Contours& contours, const Rect& boundsHint, const Brush& g, PixelFormat fmt,
                      bool gamma, const ClipMask* cm = nullptr, FillRule rule = FillRule::NonZero) const;
    void fillRectGradient(Surface& s, const Rect& r, const Brush& g, PixelFormat fmt, bool gamma,
                          const ClipMask* cm = nullptr) const;

    // 轮廓 -> 8 位覆盖图（用于字形图集、路径裁剪遮罩）
    static void coverage(const Contours& contours, int w, int h, std::vector<uint8_t>& out,
                         FillRule rule = FillRule::NonZero);
};

// Deterministic fixed-point area coverage used by PDF evaluation. Coordinates
// remain in world space so tile and band rendering produce identical edges.
void areaCoverage(std::span<const std::vector<PointF>> contours, const Rect& area,
                  std::vector<uint8_t>& out, FillRule rule);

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

// 同上，但目标被任意仿射变换（旋转/斜切）摆过：localDst 是本地目标矩形，
// xform 是本地→设备的矩阵。内部逐像素逆向映射 + 双线性（预乘空间）。
void blitImageQuad(Surface& dst, const ImageData& img, const Rect& src, const Rect& localDst, const Mat2x3& xform,
                   float alpha, const ClipMask* cm, bool smooth, bool gamma);

// 生成一张圆角矩形的 8 位覆盖率遮罩（渲染器按尺寸缓存它）
void makeRoundRectMask(int w, int h, float radius, std::vector<uint8_t>& out);
// 四角独立：uniform 时转调上一个（逐位相同），否则按轮廓扫覆盖率（每尺寸只建一次）
void makeRoundRectMask(int w, int h, const Corners& corners, std::vector<uint8_t>& out);

// gamma 模式下的预乘 source-over（线性空间合成）。
// 组透明合成、图层 blit 都必须走它，否则"先离屏再叠加"和"直接画"会对不上。
uint32_t blendPremulLinear(uint32_t dst, uint32_t src, uint32_t cov);

} // namespace nui

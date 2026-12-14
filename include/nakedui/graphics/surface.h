// NakedUI - 像素表面（内核，与平台无关）
// 像素语义：32 位，alpha 在最高字节，内部一律预乘（premultiplied）。
#pragma once

#include "nakedui/core/color.h"
#include "geometry.h"

#include <cstdint>
#include <cstddef>

namespace nui {

enum class PixelFormat {
    BGRA8,  // Windows DIB：内存顺序 B,G,R,A
    RGBA8,  // Android RGBA_8888：内存顺序 R,G,B,A
};

struct Surface {
    int width = 0;
    int height = 0;
    int stride = 0;  // 单位：像素（不等于 width，Android 上常见）
    PixelFormat format = PixelFormat::BGRA8;
    uint32_t* pixels = nullptr;
    Rect clip;  // 设备坐标裁剪区，与像素缓冲同坐标系
    // 像素 (0,0) 对应的设备坐标。正常表面是 (0,0)；
    // 组透明的 tile 级离屏缓冲会把它设成 tile 左上角，这样"设备坐标的绘制指令"
    // 可以直接画进去，不用给每条指令的轮廓/字形做平移（那种平移等于每帧重建几何）。
    int ox = 0;
    int oy = 0;

    bool isEmpty() const { return width <= 0 || height <= 0 || pixels == nullptr; }

    // 像素缓冲覆盖的设备坐标区间
    Rect bounds() const { return Rect(ox, oy, width > 0 ? width : 0, height > 0 ? height : 0); }
    // 真正可以写的区间：clip 再和缓冲范围求交。
    // clip 万一被算歪（区域几何为负/被回收后残留），这里兜住，绝不越界读写缓冲。
    Rect safeClip() const { return clip.intersected(bounds()); }

    // 注意：row() 已经扣掉了 ox，所以 row(y)[x] 就是设备坐标 (x,y) 的像素
    uint32_t* row(int y) { return pixels + static_cast<size_t>(y - oy) * stride - ox; }
    const uint32_t* row(int y) const { return pixels + static_cast<size_t>(y - oy) * stride - ox; }

    static Surface fromBuffer(void* data, int w, int h, int stridePixels, PixelFormat fmt) {
        Surface s;
        s.width = w;
        s.height = h;
        s.stride = stridePixels > 0 ? stridePixels : w;
        s.format = fmt;
        s.pixels = static_cast<uint32_t*>(data);
        s.clip = Rect(0, 0, w, h);
        return s;
    }
};

// 直通 alpha -> 预乘后打包（格式相关，只做一次）
inline uint32_t packPremultiplied(const Color& c, PixelFormat f) {
    const uint32_t a = c.a;
    if (a == 0) return 0;
    const uint32_t r = (static_cast<uint32_t>(c.r) * a + 127u) / 255u;
    const uint32_t g = (static_cast<uint32_t>(c.g) * a + 127u) / 255u;
    const uint32_t b = (static_cast<uint32_t>(c.b) * a + 127u) / 255u;
    if (f == PixelFormat::BGRA8) return (a << 24) | (r << 16) | (g << 8) | b;
    return (a << 24) | (b << 16) | (g << 8) | r;
}

// 预乘 over 混合：dst 为目标像素，src 为预乘源色，cov 为覆盖率 0..255
// 三种通道顺序共用同一段数学（alpha 恒在 bit24..31）
//
// 正确的预乘 source-over 是  out = src*cov + dst*(1 - src.a*cov)
// 而不是简单的 lerp(dst, src, cov)——后者只在 src.a == 255（不透明笔刷 + 覆盖率）
// 时才成立。半透明填充（比如 alpha 40 的高亮底、alpha 200 的强调条）必须走前一条，
// 否则画进缓冲的是一份"没跟底色合成过的预乘色"，再叠任何东西都会偏暗。
// src.a == 255 时两条式子完全等价，所以不透明图元的结果一个 bit 都不变。
inline uint32_t blendPremultiplied(uint32_t dst, uint32_t src, uint32_t cov) {
    if (cov == 0) return dst;
    const uint32_t sa = (src >> 24) & 0xFFu;
    if (sa == 255) {
        if (cov >= 255) return src;  // 全不透明全遮盖：直接覆盖
        const uint32_t ia = 255u - cov;
        const uint32_t r = (((src >> 16) & 0xFFu) * cov + ((dst >> 16) & 0xFFu) * ia) / 255u;
        const uint32_t g = (((src >> 8) & 0xFFu) * cov + ((dst >> 8) & 0xFFu) * ia) / 255u;
        const uint32_t b = ((src & 0xFFu) * cov + (dst & 0xFFu) * ia) / 255u;
        const uint32_t a = (255u * cov + ((dst >> 24) & 0xFFu) * ia) / 255u;
        return (a << 24) | (r << 16) | (g << 8) | b;
    }
    // 半透明源：有效 alpha 先乘覆盖率，再按预乘 over 展开
    const uint32_t a = (sa * cov) / 255u;
    if (a == 0) return dst;
    const uint32_t ia = 255u - a;
    const uint32_t sr = ((src >> 16) & 0xFFu) * cov / 255u;
    const uint32_t sg = ((src >> 8) & 0xFFu) * cov / 255u;
    const uint32_t sb = (src & 0xFFu) * cov / 255u;
    const uint32_t r = sr + ((dst >> 16) & 0xFFu) * ia / 255u;
    const uint32_t g = sg + ((dst >> 8) & 0xFFu) * ia / 255u;
    const uint32_t b = sb + (dst & 0xFFu) * ia / 255u;
    const uint32_t da = a + ((dst >> 24) & 0xFFu) * ia / 255u;
    const uint32_t rr = r > 255u ? 255u : r;
    const uint32_t gg = g > 255u ? 255u : g;
    const uint32_t bb = b > 255u ? 255u : b;
    const uint32_t aa = da > 255u ? 255u : da;
    return (aa << 24) | (rr << 16) | (gg << 8) | bb;
}

// 覆盖率恒为 255 的快捷版本：over 的 8 条除法里能省掉 4 条。
// 组透明合成、图层 blit 每像素都要走一次，这条路径的热度配得上一个独立函数。
// 结果与 blendPremultiplied(dst, src, 255) 逐位一致（测试里逐像素比对过）。
inline uint32_t overPremultiplied(uint32_t dst, uint32_t src) {
    const uint32_t sa = src >> 24;
    if (sa == 0) return dst;
    if (sa == 255) return src;
    const uint32_t ia = 255u - sa;
    const uint32_t r = ((src >> 16) & 0xFFu) + ((dst >> 16) & 0xFFu) * ia / 255u;
    const uint32_t g = ((src >> 8) & 0xFFu) + ((dst >> 8) & 0xFFu) * ia / 255u;
    const uint32_t b = (src & 0xFFu) + (dst & 0xFFu) * ia / 255u;
    const uint32_t a = sa + (dst >> 24) * ia / 255u;
    return (a << 24) | ((r > 255u ? 255u : r) << 16) | ((g > 255u ? 255u : g) << 8) | (b > 255u ? 255u : b);
}

} // namespace nui
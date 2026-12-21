// NakedUI 内核：小字灰度渲染微调（覆盖率 gamma 校正 + 竖笔/横笔对齐）
//
// 这套东西是"没有 hinting 指令的轻量替代"：字体字节码 hinting 我们不做，
// 但小字号下仍然要让笔画落在像素边界上、让半覆盖像素的灰度符合视觉预期。
#pragma once

#include "nakedui/graphics/geometry.h"

#include <cstdint>
#include <vector>

namespace nui {

using Contours = std::vector<std::vector<PointF>>;

// 全局（进程内）文字栅格化调参。只影响字形覆盖率，不影响图形/图片。
struct TextTuning {
    bool operator==(const TextTuning&) const = default;
    // 覆盖率 gamma：<1 让笔画更实（半覆盖像素更黑），>1 更细。1.0 = 关闭。
    float coverageGamma = 0.85f;
    // 竖笔对齐：把接近整数像素的细竖笔整体吸附到像素网格
    bool stemAlign = true;
    // 横笔对齐：横画（中文的"一"、拉丁的 e/a 横）按 y 吸附。
    // 小字号下横向笔画压在两行像素之间，是"糊"的主要来源，所以默认开。
    bool hStemAlign = true;
    // 吸附位移上限（像素），超过就认为这笔画本来就不该在网格上
    float stemSnapLimit = 0.35f;
    // 笔画宽度量化：把 1.3px 这类非整数笔画压成 1px / 2px，再把两侧对齐。
    // 最锐利，但小字会明显变细，默认关。
    bool stemWidthQuantize = false;
    // 亚像素定位（1/4px 四档）。关掉后每个字形都落在整数像素上，边缘最干净，
    // 代价是字距在 0.5px 内抖动（125%/150% 这类非整数 DPI 缩放下更明显）。
    bool subpixel = true;
};

const TextTuning& textTuning();
void setTextTuning(const TextTuning& t);

// 256 项覆盖率查找表（含 gamma 校正）。coverage() 逐像素查它。
const uint8_t* coverageLut();

// 把一个轮廓里"接近整数像素的细竖笔/横笔"整体吸附到像素网格。
// 轮廓必须是像素坐标（glyph_atlas 缩放后、平移到掩码局部坐标前）。
// 同一笔画的两条边按同一位移移动，宽度精确不变（量化开启时宽度取整）。
void alignVerticalStems(Contours& contours, float pixelSize);
void alignHorizontalStems(Contours& contours, float pixelSize);

} // namespace nui
// NakedUI 内核：阴影遮罩生成（圆角覆盖率 -> 三次盒式模糊 ≈ 高斯）
//
// 这是 S1 的核心：一条 `drawShadow` 指令要的东西只有一张 8 位 alpha 图，
// 之后合成走现成的 `Rasterizer::blitCoverage`（它已经把"覆盖率 × 笔刷 alpha"算好了）。
// 所以这里只做两件事：把形状化成覆盖率，再模糊；缓存由渲染器按尺寸/圆角/模糊做。
//
// 模糊为什么用三次盒式：一次盒式 = 矩形窗，三次卷积后已很接近高斯（二阶矩相同），
// 而且是整数滑动和，逐位确定、不需要查表、不需要浮点，多线程也天然安全。
#pragma once

#include <cstdint>
#include <vector>

namespace nui {

// 阴影遮罩（8 位 alpha）。坐标系是"形状左上角再向外扩 pad"：
// 遮罩像素 (i,j) 对应设备坐标 (shapeX + i - pad, shapeY + j - pad)。
// 内阴影不向外扩，pad 恒为 0、尺寸等于形状。
struct ShadowMask {
    std::vector<uint8_t> alpha;
    int w = 0;
    int h = 0;
    int pad = 0;
};

// 给定的模糊量要多大的外扩：内部把 sigma 取整成盒半径 r，支撑半径 = 3r。
int shadowPadFor(float blur);

// 外阴影：形状（含 spread 之后的尺寸）+ 圆角 -> 模糊后的 alpha，四周多出 pad 像素。
ShadowMask makeOuterShadowMask(int shapeW, int shapeH, float radius, float blur);

// 内阴影：输出与形状同尺寸，alpha = 形状覆盖率 × (255 - 模糊覆盖率(x-dx, y-dy)) / 255。
// 也就是"离光源那一侧的内壁"变暗，dx>0 时暗边在左侧，跟直觉一致。
ShadowMask makeInnerShadowMask(int shapeW, int shapeH, float radius, float blur, int dx, int dy);

} // namespace nui

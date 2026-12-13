// NakedFont - 合成粗体（fake bold）
//
// 本库不做 hinting，也不带多字重字体家族；当调用方要 bold 而系统里只有 regular 时，
// 常规做法是对轮廓做"沿法线外扩"的几何加粗。这里给出一个不依赖渲染器的实现：
//   * 外轮廓（TrueType 顺时针）向外扩，内轮廓（孔，逆时针）向内缩，靠轮廓绕向自动判定；
//   * 顶点法线取相邻两条边法线的角平分线，按 1/cos(θ/2) 修正，超过 3 倍就钳住（尖角不外翻）；
//   * 二次/三次曲线的控制点按所在段法线平移，曲线形状基本保持，只整体变胖。
// 强度用字体单位传入；suggestEmboldenStrength() 按像素字号给建议值。
#pragma once

#include "types.h"

namespace nfont {

// strength <= 0 时原样返回（不改 out）
void emboldenOutline(GlyphOutline& out, float strengthUnits);

// 建议强度（字体单位）：px 为实际渲染像素，upem 为字体 unitsPerEm。
// 经验值约为字号的 3.5%，并限制在 [0.5px, 2.5px] 之间——比这更粗就该找真实粗体了。
float suggestEmboldenStrength(float pixelSize, float upem);

} // namespace nfont
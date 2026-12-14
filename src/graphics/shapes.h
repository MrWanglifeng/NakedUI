// NakedUI 内核：图元 -> 多边形轮廓
#pragma once

#include "raster/rasterizer.h"

namespace nui {

Contours makeRectContour(const Rect& r);
Contours makeRoundRectContour(const Rect& r, float radius);
Contours makeEllipseContour(const Rect& r, int segments = 48);
Contours makeLineContour(const Point& p0, const Point& p1, float thickness);
// 空心环：外轮廓 + 反向内轮廓（非零环绕留洞）
Contours makeRing(Contours outer, Contours inner);

} // namespace nui
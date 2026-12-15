// NakedUI 内核：图元 -> 多边形轮廓
#pragma once

#include "raster/rasterizer.h"

namespace nui {

Contours makeRectContour(const Rect& r);
Contours makeRoundRectContour(const Rect& r, float radius);
// 四角独立圆角。uniform() 时与上一个重载逐位相同（内部直接转调）。
Contours makeRoundRectContour(const Rect& r, const Corners& corners);
Contours makeEllipseContour(const Rect& r, int segments = 48);
Contours makeLineContour(const Point& p0, const Point& p1, float thickness);
// 空心环：外轮廓 + 反向内轮廓（非零环绕留洞）
Contours makeRing(Contours outer, Contours inner);

// ---- 亚像素版本（G3）----
// 只做几何，不取整：周长/弧段数/夹取规则与整数版一一对应，所以"整数 RectF 走这里"
// 与"整数 Rect 走上面"给出的轮廓是同一条（浮点位而是同一点）。
// 线段这里的坐标是**边**而不是像素索引（整数版内部 +0.5 是"以像素中心为线心"的历史约定，
// 浮点版不做这个偏置，否则调用方传 10.0 会得到 10.5 的线）。
Contours makeRectContour(const RectF& r);
Contours makeRoundRectContour(const RectF& r, const Corners& corners);
Contours makeEllipseContour(const RectF& r, int segments = 48);
Contours makeLineContour(const PointF& p0, const PointF& p1, float thickness);
// 椭圆/圆角矩形按尺寸挑弧段数：弦高误差 < 0.25px（与整数版同一准则，只是浮点下半径可变）
int arcSegmentsFor(float radius);

} // namespace nui
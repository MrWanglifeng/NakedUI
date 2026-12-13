// NakedFont - 轮廓展开与设备坐标换算
//
// 解析层给的是「顶点 + on/off-curve」；这里负责：
//   * 补出相邻控制点之间的隐含中点，展开成 Move/Line/Quad/Close 段；
//   * 按需要折线化（自适应细分，误差由调用方指定）；
//   * 换算到设备像素（缩放 + y 翻转）。
#pragma once

#include "types.h"

#include <string>
#include <vector>

namespace nfont {

// 顶点序列 → 路径段。曲线不会被丢掉，调用方自己决定细分精度。
std::vector<Segment> buildSegments(const Contour& contour);
std::vector<Segment> buildSegments(const GlyphOutline& outline);

struct Transform {
    float scale = 1.f;  // 字体单位 → 设备像素
    bool flipY = true;  // TrueType 是 y 向上，屏幕是 y 向下
    float dx = 0.f;
    float dy = 0.f;

    Point apply(Point p) const {
        Point q;
        q.x = p.x * scale + dx;
        q.y = (flipY ? -p.y : p.y) * scale + dy;
        return q;
    }
};

// 折线化：tolerancePx 是允许的最大弦高误差（设备像素）。
// 输出每个子路径一条折线，首点即起点，不重复首点作为终点。
std::vector<std::vector<Point>> flatten(const GlyphOutline& outline, const Transform& t, float tolerancePx = 0.2f);

// 直接给 SVG path 的 d 属性（调试、与 GDI 轮廓比对时用）。
std::string svgPath(const GlyphOutline& outline, float scale, bool flipY);

} // namespace nfont
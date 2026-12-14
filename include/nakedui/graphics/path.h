// NakedUI - 多边形几何（内核原生，与 SVG/图标解耦）
//
// 一条 FillPath 指令只持有一个 shared_ptr 指向 PathData：几何在控件里缓存一份，
// 录制时只拷指针，不做任何点变换。落点由指令自带的偏移决定，所以同一份几何
// 可以被任意多个控件、任意位置共享（图标集就是典型场景）。
//
// 坐标是"形状局部坐标"，单位是设备像素；非零环绕规则，子轮廓绕向必须一致
// （不一致会互相抵消出空洞 —— svg::strokeToFill 已统一绕向）。
#pragma once

#include "geometry.h"

#include <memory>
#include <vector>

namespace nui {

struct PathData {
    std::vector<PointF> pts;   // 所有子轮廓的点首尾相连存放
    std::vector<int> counts;   // 每个子轮廓的点数
    Rect bounds;               // 形状局部包围盒（已含抗锯齿余量）

    bool empty() const { return counts.empty(); }
    int contourCount() const { return static_cast<int>(counts.size()); }
    size_t pointCount() const { return pts.size(); }

    void clear() {
        pts.clear();
        counts.clear();
        bounds = Rect();
    }

    void beginContour() { counts.push_back(0); }
    void addPoint(float x, float y) {
        if (counts.empty()) counts.push_back(0);
        pts.push_back(PointF{x, y});
        counts.back() += 1;
    }
    // 包围盒由点的极值 + pad 得出（pad 用来覆盖描边外扩与抗锯齿）
    void computeBounds(int pad = 1);
    void translate(float dx, float dy);
};

using PathRef = std::shared_ptr<const PathData>;
using MutablePathRef = std::shared_ptr<PathData>;

} // namespace nui
// NakedFont - TrueType 解析模块（NakedUI 字体子系统的独立实现）
//
// 设计约束：
//   1. 只依赖 C++ 标准库，不含任何平台头文件，任何平台都能编译；
//   2. 解析层只输出「顶点 + on/off-curve 标志」，二次贝塞尔不在这里拍平
//      （拍平策略属于渲染端，换渲染器时曲线信息不能已经丢了）；
//   3. 字体文件视为不可信输入，所有读取都做边界检查，不用异常。
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace nfont {

struct Point {
    float x = 0.f;
    float y = 0.f;
    Point() = default;
    Point(float px, float py) : x(px), y(py) {}
};

// TrueType 风格顶点。控制点用 onCurve=false 表示；
// 相邻两个控制点之间的隐含中点由展开阶段（outline.h）补出，解析层不做插值。
struct Vertex {
    float x = 0.f;
    float y = 0.f;
    bool onCurve = true;
};

struct Contour {
    std::vector<Vertex> vertices;
    bool empty() const { return vertices.empty(); }
    std::size_t size() const { return vertices.size(); }
};

// 展开后的路径段（仍然是字体单位，转换到设备像素由调用方做）。
// Cubic 用 p0(起点) / p1(控制点1) / p2(控制点2) / p3(终点)。
struct Segment {
    enum class Kind : uint8_t { Move, Line, Quad, Cubic, Close };
    Kind kind = Kind::Move;
    Point p0;  // 起点
    Point p1;  // Line 终点 / Quad 控制点 / Cubic 控制点 1
    Point p2;  // Quad 终点 / Cubic 控制点 2
    Point p3;  // Cubic 终点
};
// 字形轮廓：字体单位（unitsPerEm），y 向上，原点在字形原点（基线左端）。
//
// 两种来源并存：
//   * glyf（TrueType）走 contours（顶点 + on/off 标志，二次曲线）；
//   * CFF（OpenType/PostScript）走 segments（三次曲线，段序列）。
// 谁非空就用谁：解析层不把三次曲线强行降成二次，换渲染器时曲线信息不丢。
struct GlyphOutline {
    std::vector<Contour> contours;
    std::vector<Segment> segments;
    int16_t xMin = 0;
    int16_t yMin = 0;
    int16_t xMax = 0;
    int16_t yMax = 0;
    uint16_t advanceWidth = 0;
    int16_t leftSideBearing = 0;

    bool empty() const { return contours.empty() && segments.empty(); }

    std::size_t pointCount() const {
        std::size_t n = 0;
        for (const Contour& c : contours) n += c.vertices.size();
        return n + segments.size();
    }

    void clear() {
        contours.clear();
        segments.clear();
        xMin = yMin = xMax = yMax = 0;
        advanceWidth = 0;
        leftSideBearing = 0;
    }
};

} // namespace nfont
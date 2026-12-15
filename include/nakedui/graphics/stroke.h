// NakedUI - 描边几何（纯几何，不碰像素）
//
// 为什么要单独一层：本库的描边最终都变成"填充"（渲染器只认轮廓，没有专门的
// 描边光栅器）。于是"虚线 / 线帽 / 拐角"这些东西必须在**录制阶段**就把轮廓算出来，
// 否则渲染端要么再加一套笔画器，要么就是画不出来。
//
// 这套算法是通用的（不依赖 Canvas），三方共用：
//   · DisplayListCanvas 的 strokeRect/strokeRoundRect/strokeEllipse/drawLine；
//   · 变换后（旋转）的描边——轮廓先算好，再整体过矩阵，天然正确；
//   · 宿主自己要画点划线（PDF 注释引线、CAD 标注）直接调 strokePolyline。
#pragma once

#include "path.h"

#include <cstdint>
#include <utility>
#include <vector>

namespace nui {

enum class StrokeCap : std::uint8_t {
    Butt,    // 平头（默认，和 GDI/Qt 一致）
    Round,   // 圆头
    Square,  // 方头（向外伸出半个线宽）
};

enum class StrokeJoin : std::uint8_t {
    Miter,   // 尖角（默认）
    Round,   // 圆角
    Bevel,   // 斜切
};

// 描边样式。dashes 是**设备像素**的实/虚长度交替表（空 = 实线）：
//   {4,4}      虚线
//   {6,3,2,3}  点划线（长划、空、点、空）
// 奇数个元素时按 SVG/Canvas 约定自动重复一遍变成偶数（{5} == {5,5}）。
// 描边相对路径的落位（对齐 CSS/SVG 的 stroke-alignment、Qt 无此概念）：
//   Center 中心线压在边界上（本库历史行为，也是 Qt/Skia 默认）
//   Inner  描边整体落在边界内侧，外沿正好贴住边界（控件边框最常用的"不吃尺寸"写法）
//   Outer  描边整体落在边界外侧，内沿正好贴住边界
// 只影响"方形/圆角矩形"这类带明确边界的描边；任意路径描边仍以中心线为准。
enum class StrokeAlign : std::uint8_t {
    Center = 0,
    Inner = 1,
    Outer = 2,
};

// 中心线相对矩形边缘的内缩量（负值 = 往外挪）。stroke 内部与调用方共用同一口径。
inline float strokeCenterInset(float width, StrokeAlign align) {
    switch (align) {
    case StrokeAlign::Inner: return width;
    case StrokeAlign::Outer: return -0.5f * width;
    default: return 0.5f * width;
    }
}

struct StrokeStyle {
    StrokeCap cap = StrokeCap::Butt;
    StrokeJoin join = StrokeJoin::Miter;
    float miterLimit = 4.f;
    std::vector<float> dashes;
    // 虚线相位（设备像素），语义同 SVG stroke-dashoffset / CGContextSetLineDash 的 phase：
    // 正值 = 图案整体沿路径**回退** offset（线头从图案中间开始），负值按图案总长取模后等价。
    // 跑马灯边框就是每帧把 offset 加一点；PDF 的 `d` 数组 + `d0` 也是这个相位。
    float offset = 0.f;

    bool dashed() const { return !dashes.empty(); }
    static StrokeStyle dashedLine(float on, float off, float width = 1.f);
    static StrokeStyle dashDot(float width = 1.f);
};

// 折线 → 轮廓（每个子轮廓首尾相连）。width 是设备像素总宽度，
// 轮廓按 width 外扩；点数组的每个点都是中心线。
// closed=true 表示首尾相接（描矩形/椭圆走这条）。
void strokeOutline(const PointF* pts, int count, float width, const StrokeStyle& style, bool closed,
                   PathData& out);

// 常用形状 → 中心线点集（设备像素）
void roundRectOutline(const Rect& r, float radius, std::vector<PointF>& out, int arcSteps = 8);
// 四角独立圆角（每角自己的半径；uniform 时与上一个重载逐位相同）
void roundRectOutline(const Rect& r, const Corners& corners, std::vector<PointF>& out, int arcSteps = 8);
void ellipseOutline(const Rect& r, std::vector<PointF>& out, int steps = 48);

// 便捷入口：直接把描边结果写进 out（内部先求中心线再 strokeOutline）
void strokeRectOutline(const Rect& r, float width, const StrokeStyle& style, PathData& out,
                        StrokeAlign align = StrokeAlign::Center);
void strokeRoundRectPath(const Rect& r, float radius, float width, const StrokeStyle& style, PathData& out,
                            StrokeAlign align = StrokeAlign::Center);
void strokeRoundRectPath(const Rect& r, const Corners& corners, float width, const StrokeStyle& style, PathData& out,
                            StrokeAlign align = StrokeAlign::Center);
void strokeEllipsePath(const Rect& r, float width, const StrokeStyle& style, PathData& out);

// 填充用的形状轮廓（旋转后矩形/圆角矩形/椭圆不能再用轴对齐快路，走这条）
void fillRectPath(const Rect& r, PathData& out);
void fillRoundRectPath(const Rect& r, float radius, PathData& out);
void fillRoundRectPath(const Rect& r, const Corners& corners, PathData& out);
void fillEllipsePath(const Rect& r, PathData& out);

} // namespace nui

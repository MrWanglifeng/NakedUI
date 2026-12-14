// NakedUI - 极简 SVG 路径（只做图标需要的那部分）
//
// 支持：M/L/H/V/C/S/Q/T/A/Z（大小写，即绝对/相对），隐式重复参数。
// 不支持：样式表、<use>、渐变、transform 属性、文本、滤镜 —— 图标层不需要，
// 也不打算做成通用 SVG 渲染器（那是另一个项目的工作量）。
//
// 输出是"折线"（已扁平化的贝塞尔/圆弧），随后由 strokeToFill 转成填充轮廓。
// 这条链路的意义：内核只有多边形填充能力，而描边图标是 UI 里 90% 的图标形态，
// 用"描边转轮廓 + 一次填充"实现，能拿到圆头圆角 + 正确的半透明叠加。
#pragma once

#include "nakedui/graphics/path.h"

#include <cstdint>
#include <string>
#include <vector>

namespace nui {
namespace svg {

// 绝对化之后的命令序列
enum class Cmd : std::uint8_t { Move, Line, Cubic, Quad, Close };

struct Path {
    std::vector<Cmd> cmds;
    std::vector<PointF> pts;  // Move:1  Line:1  Cubic:3  Quad:2

    bool empty() const { return cmds.empty(); }
    void clear() {
        cmds.clear();
        pts.clear();
    }
};

// 解析 path 的 d 属性。解析失败的段会被跳过（不会抛异常，也不会让图标消失）
Path parse(const std::string& d);

// 扁平化成折线：每条子路径一串点，闭合路径已补上首点
std::vector<std::vector<PointF>> flatten(const Path& p, float tolerance = 0.12f);

// 描边 → 填充轮廓（圆头 + 圆角连接，绕向统一，非零环绕下不会互相抵消）
void strokeToFill(const std::vector<std::vector<PointF>>& polylines, float widthPx, PathData& out);

// 便捷：把折线按 uniform scale 缩放（图标 viewBox → 设备像素）
void scalePolylines(std::vector<std::vector<PointF>>& polys, float scale);

} // namespace svg
} // namespace nui
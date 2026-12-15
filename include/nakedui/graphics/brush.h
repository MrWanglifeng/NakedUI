// NakedUI - 画刷（纯色 / 线性渐变 / 径向渐变）
//
// 坐标是"当前画布局部坐标"（和 fillRect 的矩形同一坐标系），
// 录制指令时由 DisplayListCanvas 换算成设备坐标，光栅器只认设备坐标。
//
// 设计取舍：
//   · 只做渐变，不做图片/图案填充——图片要先有解码器，那是另一件事；
//   · 最多 kMaxGradientStops 个色标，但**不内联在 Brush 里**（见 GradientRamp）；
//   · 渐变按 sRGB 直通色插值（和 Photoshop/Figma 默认一致），
//     混合阶段仍走引擎统一的预乘 + 可选线性空间 over。
#pragma once

#include "nakedui/core/color.h"
#include "geometry.h"
#include "transform.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>

namespace nui {

// 色标上限。16 个够 COLR v1 字体渐变与"金属/玻璃/分层阴影"这类现代渐变；
// 超出部分按老规矩丢弃（不会画错，只是看不到）。
inline constexpr int kMaxGradientStops = 16;

struct GradientStop {
    float pos = 0.f;  // 0..1
    Color color;
    // 本段（到下一个色标）的 50% 混合点，0..1。0.5 = 线性插值，与 C4 之前逐位相同。
    // 语义与 Photoshop / AGG 的 gradient midpoint 一致：色标归"它右边那一段"。
    float mid = 0.5f;

    GradientStop() = default;
    GradientStop(float p, const Color& c, float m = 0.5f) : pos(p), color(c), mid(m) {}
};

// mid 的幂曲线：把线性插值 f 弯成"f(mid) == 0.5"。
//   左段 f < m : 0.5 · (f/m)^(ln0.5 / ln m)
//   右段 f >= m: 1 − 0.5 · ((1−f)/(1−m))^(ln0.5 / ln(1−m))
// m == 0.5 时两式在数学上恒等于 f，这里直接短路保证**逐位**相同（不进 pow）。
inline float gradientMidCurve(float f, float m) {
    if (!(m > 0.02f) || m > 0.98f) return f;  // 越界（含 NaN）按线性，别让 log 爆
    if (m == 0.5f) return f;
    if (f <= 0.f) return 0.f;
    if (f >= 1.f) return 1.f;
    if (f < m) return 0.5f * std::pow(f / m, std::log(0.5f) / std::log(m));
    return 1.f - 0.5f * std::pow((1.f - f) / (1.f - m), std::log(0.5f) / std::log(1.f - m));
}

// 色标表本体：独立分配，Brush 只持有引用。
// 为什么不内联：Brush 跟着**每一条** DrawCmd 一起被复制（还带一份在 MaskSpec 里），
// 16 个色标 = 192 字节，内联会让每条指令都多背 192 B；而 UI 里 99% 的渐变只有 2~3 个色标。
// 用"写时复制"之后：渐变画刷构造时一次分配，之后复制只加引用，DrawCmd 反而比 C4 之前小。
struct GradientRamp {
    GradientStop stops[kMaxGradientStops];
    int count = 0;
};

// 按 t 取色（含 midpoint 弯曲）。t 由几何算出，这里只管"色标 → 颜色"。
// 放在头文件是因为 Brush::representativeColor 与光栅器必须走**同一套**插值，
// 一旦分成两份实现，"降级取的代表色"和"真画出来的色"就会不一致。
inline Color gradientRampColor(const GradientRamp& r, float t) {
    if (r.count <= 0) return Color(0, 0, 0, 0);
    if (r.count == 1) return r.stops[0].color;
    if (t <= r.stops[0].pos) return r.stops[0].color;
    for (int i = 1; i < r.count; ++i) {
        if (t <= r.stops[i].pos) {
            const GradientStop& lo = r.stops[i - 1];
            const float p0 = lo.pos;
            const float p1 = r.stops[i].pos;
            if ((p1 - p0) <= 1e-6f) return r.stops[i].color;
            const float f = gradientMidCurve((t - p0) / (p1 - p0), lo.mid);
            return Color::lerp(lo.color, r.stops[i].color, f);
        }
    }
    return r.stops[r.count - 1].color;
}

enum class BrushKind : uint8_t {
    Solid = 0,
    LinearGradient = 1,
    RadialGradient = 2,
    SweepGradient = 3,  // 角度渐变（COLR v1 的 PaintSweepGradient 会走到这里）
};

struct Brush {
    BrushKind kind = BrushKind::Solid;
    Color color;               // Solid
    PointF from, to;           // LinearGradient：起点 → 终点
    PointF center;             // RadialGradient / SweepGradient：圆心
    float radius = 1.f;        // RadialGradient：半径
    float startAngle = 0.f;    // SweepGradient：起始角（弧度，0 = +x 方向）
    float endAngle = 6.2831853f;  // SweepGradient：结束角；<= startAngle 时按整圈
    // 色标表：nullptr / count==0 表示"没有色标可用"（纯色或非法渐变）。
    // 复制 Brush 只加一次引用；要改色标时 stop() 会做写时复制。
    std::shared_ptr<GradientRamp> ramp;

    int stopCount() const { return ramp ? ramp->count : 0; }
    const GradientStop& stopAt(int i) const { return ramp->stops[i]; }

    bool isGradient() const { return kind != BrushKind::Solid; }

    static Brush solid(const Color& c) {
        Brush b;
        b.kind = BrushKind::Solid;
        b.color = c;
        return b;
    }

    // 线性渐变：两点定义方向与范围（t=0 在 a，t=1 在 b）。色标按添加顺序即可，内部会排序。
    static Brush linear(const PointF& a, const PointF& b) {
        Brush br;
        br.kind = BrushKind::LinearGradient;
        br.from = a;
        br.to = b;
        return br;
    }

    // 常用简写：把矩形整个包住，vertical=true 从上到下，false 从左到右
    static Brush linear(const Rect& r, bool vertical) {
        if (vertical) {
            return linear(PointF(static_cast<float>(r.x), static_cast<float>(r.y)),
                          PointF(static_cast<float>(r.x), static_cast<float>(r.bottom())));
        }
        return linear(PointF(static_cast<float>(r.x), static_cast<float>(r.y)),
                      PointF(static_cast<float>(r.right()), static_cast<float>(r.y)));
    }

    static Brush sweep(const PointF& c, float start, float end) {
        Brush br;
        br.kind = BrushKind::SweepGradient;
        br.center = c;
        br.startAngle = start;
        br.endAngle = end;
        return br;
    }

    static Brush radial(const PointF& c, float r) {
        Brush br;
        br.kind = BrushKind::RadialGradient;
        br.center = c;
        br.radius = r <= 0.f ? 1.f : r;
        return br;
    }

    // 加色标（最多 kMaxGradientStops 个，超出丢弃）；返回自身便于链式书写。
    // 写时复制的唯一入口：ramp 被别人共享时先克隆，绝不改动别人的表。
    Brush& stop(float pos, const Color& c, float mid = 0.5f) {
        if (!ramp) {
            ramp = std::make_shared<GradientRamp>();
        } else if (ramp.use_count() > 1) {
            ramp = std::make_shared<GradientRamp>(*ramp);
        }
        GradientRamp& r = *ramp;
        if (r.count >= kMaxGradientStops) return *this;
        // 按 pos 插入，保持有序（采样时只做一次线性扫描）
        int at = r.count;
        while (at > 0 && r.stops[at - 1].pos > pos) {
            r.stops[at] = r.stops[at - 1];
            --at;
        }
        r.stops[at].pos = pos < 0.f ? 0.f : (pos > 1.f ? 1.f : pos);
        r.stops[at].color = c;
        r.stops[at].mid = mid < 0.02f ? 0.02f : (mid > 0.98f ? 0.98f : mid);
        ++r.count;
        return *this;
    }

    // 单色标 / 空色标时的兜底：返回 false 表示这不是一个能采样的渐变
    bool valid() const { return kind == BrushKind::Solid || stopCount() > 0; }

    // 代表色：纯色返回自身，渐变返回**跨越中点 t=0.5** 处的颜色（与光栅器
    // 同一套 sRGB 直通插值 + 同一套 midpoint 弯曲）。只有一个用途——后端不支持
    // 渐变时的降级落笔。
    // 别拿 color 字段当代表色：渐变里它是未赋值的默认值（不透明黑），
    // 于是"降级"会变成"整块涂黑"，这在 C6 之前是旋转渐变填充的真实表现。
    Color representativeColor() const {
        if (kind == BrushKind::Solid || !ramp) return color;
        return gradientRampColor(*ramp, 0.5f);
    }

    // 值比较：Style 的 operator== 要靠它判断「画刷变了没」，进而决定是否重绘
    bool operator==(const Brush& o) const {
        if (kind != o.kind || stopCount() != o.stopCount() || radius != o.radius) return false;
        if (startAngle != o.startAngle || endAngle != o.endAngle) return false;
        if (kind == BrushKind::Solid) return color == o.color;
        if (from.x != o.from.x || from.y != o.from.y) return false;
        if (to.x != o.to.x || to.y != o.to.y) return false;
        if (center.x != o.center.x || center.y != o.center.y) return false;
        if (ramp == o.ramp) return true;  // 同一张表（复制出来的 Brush 绝大多数走这里）
        for (int i = 0; i < stopCount(); ++i) {
            const GradientStop& a = stopAt(i);
            const GradientStop& b = o.stopAt(i);
            if (a.pos != b.pos || !(a.color == b.color) || a.mid != b.mid) return false;
        }
        return true;
    }
    bool operator!=(const Brush& o) const { return !(*this == o); }

    // 从"当前画布局部坐标"换算到设备坐标（录制指令时调用，光栅器只认设备坐标）
    Brush toDevice(const Point& origin) const {
        if (kind == BrushKind::Solid) return *this;
        Brush out = *this;
        const float dx = static_cast<float>(origin.x);
        const float dy = static_cast<float>(origin.y);
        out.from.x += dx;
        out.from.y += dy;
        out.to.x += dx;
        out.to.y += dy;
        out.center.x += dx;
        out.center.y += dy;
        return out;
    }

    // 同上，但走完整的仿射（旋转/缩放下的渐变方向必须跟着一起转，否则
    // "转 45° 的卡片"里渐变仍然是竖直的 —— 这是 Qt 里天然对的东西）。
    // 径向圆在非等比缩放下会变成椭圆，这里按两轴缩放的几何平均取半径，
    // 不引入椭圆渐变（那是 C4/midpoint 级别的事，先保证方向和位置对）。
    Brush toDevice(const Mat2x3& m) const {
        if (kind == BrushKind::Solid) return *this;
        Brush out = *this;
        const PointF f = m.apply(from);
        const PointF t = m.apply(to);
        const PointF c = m.apply(center);
        out.from = f;
        out.to = t;
        out.center = c;
        if (kind == BrushKind::RadialGradient) {
            const float sx = m.scaleX();
            const float sy = m.scaleY();
            out.radius = radius * std::sqrt(std::max(0.f, sx * sy));
        }
        if (kind == BrushKind::SweepGradient) {
            // 扫描角是"屏幕角度"，旋转后要一起转；缩放不影响角度
            const float rot = m.angleDegrees();
            out.startAngle = startAngle + rot * 0.017453292519943295f;
            out.endAngle = endAngle + rot * 0.017453292519943295f;
        }
        return out;
    }
};

} // namespace nui
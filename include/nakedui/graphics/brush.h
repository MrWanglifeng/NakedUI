// NakedUI - 画刷（纯色 / 线性渐变 / 径向渐变）
//
// 坐标是"当前画布局部坐标"（和 fillRect 的矩形同一坐标系），
// 录制指令时由 DisplayListCanvas 换算成设备坐标，光栅器只认设备坐标。
//
// 设计取舍：
//   · 只做渐变，不做图片/图案填充——图片要先有解码器，那是另一件事；
//   · 最多 4 个色标：UI 里 99% 是"两三个色标"，4 个够用且让 DrawCmd 保持可 memcpy；
//   · 渐变按 sRGB 直通色插值（和 Photoshop/Figma 默认一致），
//     混合阶段仍走引擎统一的预乘 + 可选线性空间 over。
#pragma once

#include "nakedui/core/color.h"
#include "geometry.h"
#include "transform.h"

#include <cmath>
#include <cstdint>

namespace nui {

struct GradientStop {
    float pos = 0.f;  // 0..1
    Color color;

    GradientStop() = default;
    GradientStop(float p, const Color& c) : pos(p), color(c) {}
};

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
    GradientStop stops[4];
    int stopCount = 0;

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

    // 加色标（最多 4 个，超出丢弃）；返回自身便于链式书写
    Brush& stop(float pos, const Color& c) {
        if (stopCount >= 4) return *this;
        // 按 pos 插入，保持有序（采样时只做一次线性扫描）
        int at = stopCount;
        while (at > 0 && stops[at - 1].pos > pos) {
            stops[at] = stops[at - 1];
            --at;
        }
        stops[at].pos = pos < 0.f ? 0.f : (pos > 1.f ? 1.f : pos);
        stops[at].color = c;
        ++stopCount;
        return *this;
    }

    // 单色标 / 空色标时的兜底：返回 false 表示这不是一个能采样的渐变
    bool valid() const { return kind == BrushKind::Solid || stopCount > 0; }

    // 代表色：纯色返回自身，渐变返回**跨越中点 t=0.5** 处的颜色（与 sampleGradient
    // 同一套 sRGB 直通插值）。只有一个用途——后端不支持渐变时的降级落笔。
    // 别拿 color 字段当代表色：渐变里它是未赋值的默认值（不透明黑），
    // 于是"降级"会变成"整块涂黑"，这在 C6 之前是旋转渐变填充的真实表现。
    Color representativeColor() const {
        if (kind == BrushKind::Solid || stopCount == 0) return color;
        if (stopCount == 1) return stops[0].color;
        const float t = 0.5f;
        if (t <= stops[0].pos) return stops[0].color;
        for (int i = 1; i < stopCount; ++i) {
            if (t <= stops[i].pos) {
                const float p0 = stops[i - 1].pos;
                const float p1 = stops[i].pos;
                const float f = (p1 - p0) <= 1e-6f ? 0.f : (t - p0) / (p1 - p0);
                return Color::lerp(stops[i - 1].color, stops[i].color, f);
            }
        }
        return stops[stopCount - 1].color;
    }

    // 值比较：Style 的 operator== 要靠它判断「画刷变了没」，进而决定是否重绘
    bool operator==(const Brush& o) const {
        if (kind != o.kind || stopCount != o.stopCount || radius != o.radius) return false;
        if (startAngle != o.startAngle || endAngle != o.endAngle) return false;
        if (kind == BrushKind::Solid) return color == o.color;
        if (from.x != o.from.x || from.y != o.from.y) return false;
        if (to.x != o.to.x || to.y != o.to.y) return false;
        if (center.x != o.center.x || center.y != o.center.y) return false;
        for (int i = 0; i < stopCount; ++i) {
            if (stops[i].pos != o.stops[i].pos || stops[i].color != o.stops[i].color) return false;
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
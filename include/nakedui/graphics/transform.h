// NakedUI - 2D 仿射变换（内核，无平台依赖）
//
// 只有 6 个数，够表达平移/缩放/旋转/错切。为什么不用 3x3：
// 2D 仿射永远最后一行是 (0,0,1)，多出来的一行只是让每次乘法多做 3 次无用的加零。
//
// 语义按 Qt 的 QPainter 来（宿主最熟，也最不容易写错）：
//     translate 之后 rotate   → 先转再平移（"在已经转过的坐标系里再挪"）
//     rotate 之后 translate   → 平移量会被旋转
// 也就是 compose 一律是 m = m * T，T 先作用于点。
//
// 坐标约定：本库的绘制命令最终都是**设备像素**，所以这里不做 dp 换算——
// 谁调用谁负责（控件层 dp() 一次，然后进变换）。
#pragma once

#include "geometry.h"

#include <cmath>

namespace nui {

struct Mat2x3 {
    // x' = a*x + c*y + e
    // y' = b*x + d*y + f
    float a = 1.f, b = 0.f, c = 0.f, d = 1.f, e = 0.f, f = 0.f;

    static Mat2x3 identity() { return Mat2x3(); }
    static Mat2x3 translation(float dx, float dy) {
        Mat2x3 m;
        m.e = dx;
        m.f = dy;
        return m;
    }
    static Mat2x3 scaling(float sx, float sy) {
        Mat2x3 m;
        m.a = sx;
        m.d = sy;
        return m;
    }
    // 顺时针为正（屏幕坐标 y 向下），与 Canvas::drawTextRotated 的角度口径一致
    static Mat2x3 rotation(float degrees) {
        const float r = degrees * 3.14159265358979323846f / 180.f;
        // 90° 整数倍要**精确**落到 0/±1：否则 sin(90°) 出来的 1e-8 会让
        // 轴对齐判定失效，本来一张矩形被烘成路径（慢且边缘发毛）
        const auto snap = [](float v) {
            if (std::fabs(v) < 1e-6f) return 0.f;
            if (std::fabs(v - 1.f) < 1e-6f) return 1.f;
            if (std::fabs(v + 1.f) < 1e-6f) return -1.f;
            return v;
        };
        const float cs = snap(std::cos(r));
        const float sn = snap(std::sin(r));
        Mat2x3 m;
        m.a = cs;
        m.b = sn;
        m.c = -sn;
        m.d = cs;
        return m;
    }

    // A*B：对点先 B 后 A
    Mat2x3 operator*(const Mat2x3& o) const {
        Mat2x3 m;
        m.a = a * o.a + c * o.b;
        m.b = b * o.a + d * o.b;
        m.c = a * o.c + c * o.d;
        m.d = b * o.c + d * o.d;
        m.e = a * o.e + c * o.f + e;
        m.f = b * o.e + d * o.f + f;
        return m;
    }

    PointF apply(const PointF& p) const { return PointF{a * p.x + c * p.y + e, b * p.x + d * p.y + f}; }
    Point apply(const Point& p) const {
        return Point(static_cast<int>(std::lround(a * p.x + c * p.y + e)),
                     static_cast<int>(std::lround(b * p.x + d * p.y + f)));
    }
    // 方向（不含平移）变换：长度会随缩放变，用于"线宽/字号跟着缩放"
    PointF applyVector(float x, float y) const { return PointF{a * x + c * y, b * x + d * y}; }

    // 四角变换后的轴对齐包围盒（浮点，不外扩）
    RectF mapRectF(const Rect& r) const {
        const float x0 = static_cast<float>(r.x);
        const float y0 = static_cast<float>(r.y);
        const float x1 = static_cast<float>(r.x + r.w);
        const float y1 = static_cast<float>(r.y + r.h);
        const PointF p0 = apply(PointF{x0, y0});
        const PointF p1 = apply(PointF{x1, y0});
        const PointF p2 = apply(PointF{x1, y1});
        const PointF p3 = apply(PointF{x0, y1});
        const float minX = std::fmin(std::fmin(p0.x, p1.x), std::fmin(p2.x, p3.x));
        const float minY = std::fmin(std::fmin(p0.y, p1.y), std::fmin(p2.y, p3.y));
        const float maxX = std::fmax(std::fmax(p0.x, p1.x), std::fmax(p2.x, p3.x));
        const float maxY = std::fmax(std::fmax(p0.y, p1.y), std::fmax(p2.y, p3.y));
        return RectF{minX, minY, maxX - minX, maxY - minY};
    }

    bool isIdentity() const {
        return std::fabs(a - 1.f) < 1e-6f && std::fabs(b) < 1e-6f && std::fabs(c) < 1e-6f &&
               std::fabs(d - 1.f) < 1e-6f && std::fabs(e) < 1e-6f && std::fabs(f) < 1e-6f;
    }
    // 纯平移：矩形命令可以原样走整数快路（控件树 99% 的时刻都是这种）
    bool isTranslation() const {
        return std::fabs(a - 1.f) < 1e-6f && std::fabs(b) < 1e-6f && std::fabs(c) < 1e-6f &&
               std::fabs(d - 1.f) < 1e-6f;
    }
    // 轴不交换：x 仍映射到 x 方向（纯缩放/翻转，不含 90° 旋转）
    bool isAxisAligned() const { return std::fabs(b) < 1e-6f && std::fabs(c) < 1e-6f; }
    // 轴交换：90° 整数倍旋转（含 flip+90°）——矩形仍是矩形，只是长宽对调
    bool isAxisSwap() const {
        return std::fabs(a) < 1e-6f && std::fabs(d) < 1e-6f &&
               std::fabs(std::fabs(b) - 1.f) < 1e-6f && std::fabs(std::fabs(c) - 1.f) < 1e-6f;
    }
    // 保持"矩形还是矩形"的变换：轴对齐 + 轴交换。这类命令不必烘成路径
    bool isManhattan() const { return isAxisAligned() || isAxisSwap(); }
    // 真正需要烘路径/带矩阵采样的：任意角度、斜切
    bool hasRotation() const { return !isManhattan(); }

    float scaleX() const { return std::sqrt(a * a + b * b); }
    float scaleY() const { return std::sqrt(c * c + d * d); }
    float scaleAvg() const { return (scaleX() + scaleY()) * 0.5f; }

    // 旋转角（度，顺时针为正）：取 +x 轴方向角
    float angleDegrees() const {
        if (isAxisAligned()) {
            // 90° 整数倍：x 轴落在 ±x/±y 上
            if (a > 0.f) return 0.f;
            if (a < 0.f) return 180.f;
            return b > 0.f ? 90.f : -90.f;
        }
        return std::atan2(b, a) * 180.f / 3.14159265358979323846f;
    }

    bool invert(Mat2x3& out) const {
        const float det = a * d - b * c;
        if (std::fabs(det) < 1e-9f) return false;
        const float inv = 1.f / det;
        out.a = d * inv;
        out.b = -b * inv;
        out.c = -c * inv;
        out.d = a * inv;
        out.e = (c * f - d * e) * inv;
        out.f = (b * e - a * f) * inv;
        return true;
    }

    // 只保留线性部分（取"旋转+缩放"用来推字号/线宽）
    Mat2x3 linearPart() const {
        Mat2x3 m = *this;
        m.e = 0.f;
        m.f = 0.f;
        return m;
    }
};

} // namespace nui

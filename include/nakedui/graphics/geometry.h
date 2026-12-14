// NakedUI - 零第三方依赖的 C++ UI 库
// 基础几何类型（与平台无关）
#pragma once

#include <algorithm>

namespace nui {

struct Point {
    int x = 0;
    int y = 0;

    Point() = default;
    Point(int xx, int yy) : x(xx), y(yy) {}
};

// 浮点坐标：光栅化、字形轮廓使用
struct PointF {
    float x = 0.f;
    float y = 0.f;

    PointF() = default;
    PointF(float xx, float yy) : x(xx), y(yy) {}
};

inline bool operator==(const Point& a, const Point& b) { return a.x == b.x && a.y == b.y; }
inline bool operator!=(const Point& a, const Point& b) { return !(a == b); }
inline Point operator+(const Point& a, const Point& b) { return Point(a.x + b.x, a.y + b.y); }
inline Point operator-(const Point& a, const Point& b) { return Point(a.x - b.x, a.y - b.y); }

struct Size {
    int w = 0;
    int h = 0;

    Size() = default;
    Size(int ww, int hh) : w(ww), h(hh) {}

    bool isEmpty() const { return w <= 0 || h <= 0; }
    Size expandedTo(const Size& o) const { return Size(std::max(w, o.w), std::max(h, o.h)); }
    Size boundedTo(const Size& o) const { return Size(std::min(w, o.w), std::min(h, o.h)); }
};

inline bool operator==(const Size& a, const Size& b) { return a.w == b.w && a.h == b.h; }
inline bool operator!=(const Size& a, const Size& b) { return !(a == b); }

struct Rect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;

    Rect() = default;
    Rect(int xx, int yy, int ww, int hh) : x(xx), y(yy), w(ww), h(hh) {}

    static Rect fromLTRB(int l, int t, int r, int b) { return Rect(l, t, r - l, b - t); }

    int left() const { return x; }
    int top() const { return y; }
    int right() const { return x + w; }
    int bottom() const { return y + h; }
    int width() const { return w; }
    int height() const { return h; }

    bool isEmpty() const { return w <= 0 || h <= 0; }

    bool contains(const Point& p) const {
        return p.x >= x && p.y >= y && p.x < right() && p.y < bottom();
    }

    bool contains(const Rect& r) const {
        return r.x >= x && r.y >= y && r.right() <= right() && r.bottom() <= bottom();
    }

    Rect translated(int dx, int dy) const { return Rect(x + dx, y + dy, w, h); }
    Rect translated(const Point& d) const { return Rect(x + d.x, y + d.y, w, h); }

    Rect adjusted(int l, int t, int r, int b) const {
        return Rect::fromLTRB(x + l, y + t, right() - r, bottom() - b);
    }

    Rect intersected(const Rect& o) const {
        const int l = std::max(x, o.x);
        const int t = std::max(y, o.y);
        const int r = std::min(right(), o.right());
        const int b = std::min(bottom(), o.bottom());
        if (r <= l || b <= t) return Rect();
        return Rect::fromLTRB(l, t, r, b);
    }

    Rect united(const Rect& o) const {
        if (isEmpty()) return o;
        if (o.isEmpty()) return *this;
        const int l = std::min(x, o.x);
        const int t = std::min(y, o.y);
        const int r = std::max(right(), o.right());
        const int b = std::max(bottom(), o.bottom());
        return Rect::fromLTRB(l, t, r, b);
    }
};

inline bool operator==(const Rect& a, const Rect& b) {
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

// 浮点矩形：变换后的包围盒、几何求交用。整像素的 Rect 仍然是主流，
// 这个只出现在"旋转/缩放中间结果"里，绝不进绘制命令。
struct RectF {
    float x = 0.f;
    float y = 0.f;
    float w = 0.f;
    float h = 0.f;

    RectF() = default;
    RectF(float xx, float yy, float ww, float hh) : x(xx), y(yy), w(ww), h(hh) {}

    float right() const { return x + w; }
    float bottom() const { return y + h; }
    bool isEmpty() const { return w <= 0.f || h <= 0.f; }
};

struct Margins {
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;

    Margins() = default;
    explicit Margins(int all) : left(all), top(all), right(all), bottom(all) {}
    Margins(int l, int t, int r, int b) : left(l), top(t), right(r), bottom(b) {}

    int horizontal() const { return left + right; }
    int vertical() const { return top + bottom; }
};

// ---- 双精度几何 ----
// PointF/RectF 的 float 精度是给光栅化与字形轮廓用的（那里本来就是亚像素近似）。
// 但"逻辑坐标 → 设备像素"的换算链（版面、世界坐标、CAD 图纸、4000% 倍数）
// 会累积小数，float 在 10^5 量级只剩 ~0.01px 的分辨率，滚动时会看见 1px 抖动。
// 所以凡是"坐标换算/版面"这一类，用下面这套 double 版本（对应 Qt 的 QPointF/QSizeF）。
struct PointD {
    double x = 0.0;
    double y = 0.0;

    PointD() = default;
    PointD(double xx, double yy) : x(xx), y(yy) {}

    bool isNull() const { return x == 0.0 && y == 0.0; }
};

struct SizeD {
    double w = 0.0;
    double h = 0.0;

    SizeD() = default;
    SizeD(double ww, double hh) : w(ww), h(hh) {}

    bool isEmpty() const { return w <= 0.0 || h <= 0.0; }
};

inline bool operator==(const PointD& a, const PointD& b) { return a.x == b.x && a.y == b.y; }
inline bool operator!=(const PointD& a, const PointD& b) { return !(a == b); }
inline PointD operator+(const PointD& a, const PointD& b) { return PointD(a.x + b.x, a.y + b.y); }
inline PointD operator-(const PointD& a, const PointD& b) { return PointD(a.x - b.x, a.y - b.y); }
inline PointD operator*(const PointD& a, double k) { return PointD(a.x * k, a.y * k); }
inline bool operator==(const SizeD& a, const SizeD& b) { return a.w == b.w && a.h == b.h; }
inline bool operator!=(const SizeD& a, const SizeD& b) { return !(a == b); }

// 浮点 ↔ 双精度：只在"进光栅化之前"显式收窄，别让它隐式发生
inline PointF toPointF(const PointD& p) {
    return PointF(static_cast<float>(p.x), static_cast<float>(p.y));
}
inline PointD toPointD(const PointF& p) {
    return PointD(static_cast<double>(p.x), static_cast<double>(p.y));
}

// 光标形状（后端映射到系统光标）
enum class CursorShape {
    Arrow,
    IBeam,
    Hand,
    SizeWE,
    SizeNS,
    SizeAll,
    SizeNWSE,   // 右下角缩放柄（\ 方向箭头）
};

} // namespace nui
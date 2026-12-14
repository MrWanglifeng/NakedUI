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
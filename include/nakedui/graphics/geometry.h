// NakedUI - 零第三方依赖的 C++ UI 库
// 基础几何类型（与平台无关）
#pragma once

#include <algorithm>
#include <cmath>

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

// 浮点矩形：变换后的包围盒、几何求交用。整像素的 Rect 仍然是主流。
// 从 G3 起它也会进绘制命令（亚像素几何），但只走显式的 RectF 重载；
// 老接口传 Rect 时录下来的仍是整数，逐位不变。
struct RectF {
    float x = 0.f;
    float y = 0.f;
    float w = 0.f;
    float h = 0.f;

    RectF() = default;
    RectF(float xx, float yy, float ww, float hh) : x(xx), y(yy), w(ww), h(hh) {}
    // 整像素矩形 → 浮点矩形：**显式**。隐式的话 `fillRoundRect(rect, 8.f, c)` 会在
    // (Rect,int,Color) 与 (RectF,float,Color) 之间二义（编译器给个"更优"的警告然后
    // 静默选一个）—— 位置和"是不是亚像素"这种语义不该由重载解析猜。
    explicit RectF(const Rect& r)
        : x(static_cast<float>(r.x)), y(static_cast<float>(r.y)), w(static_cast<float>(r.w)),
          h(static_cast<float>(r.h)) {}

    float left() const { return x; }
    float top() const { return y; }
    float right() const { return x + w; }
    float bottom() const { return y + h; }
    float width() const { return w; }
    float height() const { return h; }
    bool isEmpty() const { return w <= 0.f || h <= 0.f; }

    PointF topLeft() const { return PointF(x, y); }
    PointF center() const { return PointF(x + w * 0.5f, y + h * 0.5f); }

    RectF translated(float dx, float dy) const { return RectF(x + dx, y + dy, w, h); }
    RectF adjusted(float l, float t, float r, float b) const {
        return RectF(x + l, y + t, w - l - r, h - t - b);
    }
    RectF inflated(float d) const { return RectF(x - d, y - d, w + 2.f * d, h + 2.f * d); }

    RectF intersected(const RectF& o) const {
        const float l = std::max(x, o.x);
        const float t = std::max(y, o.y);
        const float r = std::min(right(), o.right());
        const float b = std::min(bottom(), o.bottom());
        if (r <= l || b <= t) return RectF();
        return RectF(l, t, r - l, b - t);
    }
    RectF intersected(const Rect& o) const { return intersected(RectF(o)); }
};

inline bool operator==(const RectF& a, const RectF& b) {
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}
inline bool operator!=(const RectF& a, const RectF& b) { return !(a == b); }

// ---- 亚像素几何（G3）的两把尺子 ----
//
// coveringRect：把浮点矩形包成最小的整数矩形（左/上取 floor，右/下取 ceil）。
// 它是**所有既有判据**（裁剪求交、tile 剔除、图层包围盒、缓存键）读的那份几何 ——
// 只会更宽、不会更窄，所以亚像素几何不会让任何剔除逻辑漏画。
inline Rect coveringRect(const RectF& r) {
    const int x0 = static_cast<int>(std::floor(r.x));
    const int y0 = static_cast<int>(std::floor(r.y));
    const int x1 = static_cast<int>(std::ceil(r.right()));
    const int y1 = static_cast<int>(std::ceil(r.bottom()));
    if (x1 <= x0 || y1 <= y0) return Rect();
    return Rect(x0, y0, x1 - x0, y1 - y0);
}

// isIntegralRect：四条边都落在整像素上（容差 1e-4，容忍 1.25 倍屏上 0.9999999 这种
// 浮点毛刺）。为真时亚像素重载会直接转调整数重载 —— 于是"DPI=1、整数版面"这条
// 绝大多数路径的输出一个字节都不会变，golden 基线因此不用重刷。
inline bool isIntegralRect(const RectF& r) {
    constexpr float kEps = 1e-4f;
    return std::fabs(r.x - std::round(r.x)) < kEps && std::fabs(r.y - std::round(r.y)) < kEps &&
           std::fabs(r.right() - std::round(r.right())) < kEps &&
           std::fabs(r.bottom() - std::round(r.bottom())) < kEps;
}
inline bool isIntegralPoint(const PointF& p) {
    constexpr float kEps = 1e-4f;
    return std::fabs(p.x - std::round(p.x)) < kEps && std::fabs(p.y - std::round(p.y)) < kEps;
}
// 浮点 -> 整数的四舍五入（唯一允许的"抹掉小数"入口，语义显式）
inline Rect roundedRect(const RectF& r) {
    const int x0 = static_cast<int>(std::lround(r.x));
    const int y0 = static_cast<int>(std::lround(r.y));
    const int x1 = static_cast<int>(std::lround(r.right()));
    const int y1 = static_cast<int>(std::lround(r.bottom()));
    return Rect::fromLTRB(x0, y0, std::max(x0, x1), std::max(y0, y1));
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
// 四个角的圆角半径（设备像素，各自独立）。0 = 直角。
//
// 为什么要分四个：卡片常有"贴住工具栏的一侧是直角、另一侧圆角"这种形态；
// 气泡/标签页/分段按钮的第二段也是"只有外侧两角是圆的"。以前一个 radius 表达不了，
// 上层只能拿路径拼，拼出来的圆角和 fillRoundRect 的弧段数/取整口径都对不上，接缝会露。
//
// 用 float 是为了和描边内缩（radius - width/2）对齐：整数半径在 1.5 倍屏上取整两次会跳。
struct Corners {
    float tl = 0.f;  // top-left
    float tr = 0.f;  // top-right
    float br = 0.f;  // bottom-right
    float bl = 0.f;  // bottom-left

    Corners() = default;
    explicit Corners(float all) : tl(all), tr(all), br(all), bl(all) {}
    Corners(float tl_, float tr_, float br_, float bl_) : tl(tl_), tr(tr_), br(br_), bl(bl_) {}

    bool uniform() const { return tl == tr && tr == br && br == bl; }
    float maxRadius() const { return std::max(std::max(tl, tr), std::max(br, bl)); }
    bool empty() const { return tl <= 0.f && tr <= 0.f && br <= 0.f && bl <= 0.f; }

    // 整体向内缩 d（描边内缩用）：每个角减 d，不小于 0
    Corners shrunk(float d) const {
        return Corners(std::max(0.f, tl - d), std::max(0.f, tr - d), std::max(0.f, br - d),
                       std::max(0.f, bl - d));
    }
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

struct RectD {
    double x = 0, y = 0, w = 0, h = 0;
    double left() const { return x; }
    double top() const { return y; }
    double right() const { return x + w; }
    double bottom() const { return y + h; }
    bool isEmpty() const { return w <= 0 || h <= 0; }
    static RectD fromPoints(PointD a, PointD b) {
        return {std::min(a.x, b.x), std::min(a.y, b.y), std::abs(b.x - a.x), std::abs(b.y - a.y)};
    }
    RectD translated(PointD d) const { return {x + d.x, y + d.y, w, h}; }
    bool operator==(const RectD&) const = default;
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

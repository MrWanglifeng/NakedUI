#include "shapes.h"

#include <algorithm>
#include <cmath>

namespace nui {

namespace {
constexpr float kPi = 3.14159265358979323846f;
} // namespace

Contours makeRectContour(const Rect& r) {
    Contours cs;
    std::vector<PointF> c;
    c.push_back(PointF(static_cast<float>(r.x), static_cast<float>(r.y)));
    c.push_back(PointF(static_cast<float>(r.x + r.w), static_cast<float>(r.y)));
    c.push_back(PointF(static_cast<float>(r.x + r.w), static_cast<float>(r.y + r.h)));
    c.push_back(PointF(static_cast<float>(r.x), static_cast<float>(r.y + r.h)));
    cs.push_back(std::move(c));
    return cs;
}

Contours makeRoundRectContour(const Rect& r, float radius) {
    const float w = static_cast<float>(r.w);
    const float h = static_cast<float>(r.h);
    float rad = radius;
    rad = std::min(rad, std::min(w, h) * 0.5f);
    if (rad <= 0.01f) return makeRectContour(r);

    const float x = static_cast<float>(r.x);
    const float y = static_cast<float>(r.y);
    const float x1 = x + w;
    const float y1 = y + h;

    // 弦高误差 < 0.25px 即可：n ≈ ceil(r/2)，最多 16 段
    int seg = static_cast<int>(std::ceil(rad * 0.5f));
    if (seg < 4) seg = 4;
    if (seg > 16) seg = 16;

    std::vector<PointF> c;
    c.reserve(static_cast<size_t>(seg) * 4 + 8);

    // TL 弧：90 -> 0
    auto arcTL = [&](int n) {
        for (int i = 0; i <= n; ++i) {
            const float a = static_cast<float>(i) / n * kPi * 0.5f;
            c.push_back(PointF(x + rad - rad * std::sin(a), y + rad - rad * std::cos(a)));
        }
    };
    // BL 弧：90 -> 0（左 -> 下）
    auto arcBL = [&](int n) {
        for (int i = 0; i <= n; ++i) {
            const float a = static_cast<float>(i) / n * kPi * 0.5f;
            c.push_back(PointF(x + rad - rad * std::cos(a), y1 - rad + rad * std::sin(a)));
        }
    };
    // BR 弧：90 -> 0（下 -> 右）
    auto arcBR = [&](int n) {
        for (int i = 0; i <= n; ++i) {
            const float a = static_cast<float>(i) / n * kPi * 0.5f;
            c.push_back(PointF(x1 - rad + rad * std::sin(a), y1 - rad + rad * std::cos(a)));
        }
    };
    // TR 弧：90 -> 0（右 -> 上）
    auto arcTR = [&](int n) {
        for (int i = 0; i <= n; ++i) {
            const float a = static_cast<float>(i) / n * kPi * 0.5f;
            c.push_back(PointF(x1 - rad + rad * std::cos(a), y + rad - rad * std::sin(a)));
        }
    };

    arcTL(seg);                 // (x+rad, y) -> (x, y+rad)
    c.push_back(PointF(x, y1 - rad));
    arcBL(seg);                 // (x, y1-rad) -> (x+rad, y1)
    c.push_back(PointF(x1 - rad, y1));
    arcBR(seg);                 // (x1-rad, y1) -> (x1, y1-rad)
    c.push_back(PointF(x1, y + rad));
    arcTR(seg);                 // (x1, y+rad) -> (x1-rad, y)

    Contours cs;
    cs.push_back(std::move(c));
    return cs;
}

Contours makeEllipseContour(const Rect& r, int segments) {
    Contours cs;
    if (segments < 8) segments = 8;
    const float cx = static_cast<float>(r.x) + static_cast<float>(r.w) * 0.5f;
    const float cy = static_cast<float>(r.y) + static_cast<float>(r.h) * 0.5f;
    const float rx = static_cast<float>(r.w) * 0.5f;
    const float ry = static_cast<float>(r.h) * 0.5f;
    std::vector<PointF> c;
    c.reserve(static_cast<size_t>(segments));
    for (int i = 0; i < segments; ++i) {
        const float a = 2.f * kPi * static_cast<float>(i) / static_cast<float>(segments);
        c.push_back(PointF(cx + rx * std::cos(a), cy + ry * std::sin(a)));
    }
    cs.push_back(std::move(c));
    return cs;
}

Contours makeLineContour(const Point& p0, const Point& p1, float thickness) {
    const float x0 = static_cast<float>(p0.x) + 0.5f;
    const float y0 = static_cast<float>(p0.y) + 0.5f;
    const float x1 = static_cast<float>(p1.x) + 0.5f;
    const float y1 = static_cast<float>(p1.y) + 0.5f;
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float len = std::sqrt(dx * dx + dy * dy);
    Contours cs;

    if (len < 0.001f) return cs;

    // 轴向 1px 线走矩形快路径由调用方处理，这里只做通用斜线
    const float half = std::max(0.35f, thickness * 0.5f);
    const float nx = -dy / len * half;
    const float ny = dx / len * half;

    std::vector<PointF> c;
    c.push_back(PointF(x0 + nx, y0 + ny));
    c.push_back(PointF(x1 + nx, y1 + ny));
    c.push_back(PointF(x1 - nx, y1 - ny));
    c.push_back(PointF(x0 - nx, y0 - ny));
    cs.push_back(std::move(c));
    return cs;
}

Contours makeRing(Contours outer, Contours inner) {
    Contours cs = std::move(outer);
    for (auto& c : inner) {
        std::reverse(c.begin(), c.end());
        cs.push_back(std::move(c));
    }
    return cs;
}

} // namespace nui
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

Contours makeRoundRectContour(const Rect& r, const Corners& corners) {
    // 四角相同就直接走老路径：老路径的弧段数/取整/夹取规则一个字节都不动
    if (corners.uniform()) return makeRoundRectContour(r, corners.tl);

    const float w = static_cast<float>(r.w);
    const float h = static_cast<float>(r.h);
    const float limit = std::min(w, h) * 0.5f;
    const float rad[4] = {
        std::min(std::max(0.f, corners.tl), limit),  // TL
        std::min(std::max(0.f, corners.tr), limit),  // TR
        std::min(std::max(0.f, corners.br), limit),  // BR
        std::min(std::max(0.f, corners.bl), limit),  // BL
    };
    if (rad[0] <= 0.01f && rad[1] <= 0.01f && rad[2] <= 0.01f && rad[3] <= 0.01f) return makeRectContour(r);

    const float x = static_cast<float>(r.x);
    const float y = static_cast<float>(r.y);
    const float x1 = x + w;
    const float y1 = y + h;

    // 每角自己的弧段数（与单半径路径同一公式），半径为 0 的角只出一个点
    auto segFor = [](float radius) {
        if (radius <= 0.01f) return 1;
        int seg = static_cast<int>(std::ceil(radius * 0.5f));
        if (seg < 4) seg = 4;
        if (seg > 16) seg = 16;
        return seg;
    };

    std::vector<PointF> c;
    c.reserve(80);

    // 遍历方向与单半径路径一致：TL -> (左) BL -> (下) BR -> (右) TR
    const int segTL = segFor(rad[0]);
    for (int i = 0; i <= segTL; ++i) {
        const float a = static_cast<float>(i) / segTL * kPi * 0.5f;
        c.push_back(PointF(x + rad[0] - rad[0] * std::sin(a), y + rad[0] - rad[0] * std::cos(a)));
    }
    c.push_back(PointF(x, y1 - rad[3]));

    const int segBL = segFor(rad[3]);
    for (int i = 0; i <= segBL; ++i) {
        const float a = static_cast<float>(i) / segBL * kPi * 0.5f;
        c.push_back(PointF(x + rad[3] - rad[3] * std::cos(a), y1 - rad[3] + rad[3] * std::sin(a)));
    }
    c.push_back(PointF(x1 - rad[2], y1));

    const int segBR = segFor(rad[2]);
    for (int i = 0; i <= segBR; ++i) {
        const float a = static_cast<float>(i) / segBR * kPi * 0.5f;
        c.push_back(PointF(x1 - rad[2] + rad[2] * std::sin(a), y1 - rad[2] + rad[2] * std::cos(a)));
    }
    c.push_back(PointF(x1, y + rad[1]));

    const int segTR = segFor(rad[1]);
    for (int i = 0; i <= segTR; ++i) {
        const float a = static_cast<float>(i) / segTR * kPi * 0.5f;
        c.push_back(PointF(x1 - rad[1] + rad[1] * std::cos(a), y + rad[1] - rad[1] * std::sin(a)));
    }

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
    // 半宽下限 0.125 = 总宽 0.25px：0.5px 的分隔线必须真的画出 50% 覆盖，
    // 不能像以前那样被 0.35 抬成 0.7px（G8）。整数线宽 ≥1 时这条钳位不生效，
    // 所以 golden 基线逐位不变。
    const float half = std::max(0.125f, thickness * 0.5f);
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


// ---------------------------------------------------------------- 亚像素版本（G3）
//
// 这里刻意**不**复用整数版再逐个点平移：那会让弧段数、夹取、遍历方向跟着整数版的
// 半径取整走一遍，浮点半径 3.4 会先被抹成 3。所以浮点版自己算，但公式与整数版一一对应
// （同样的 segFor、同样的 TL/左/BL/下/BR/右/TR 顺序），整数进整数出时点集完全重合。

int arcSegmentsFor(float radius) {
    if (radius <= 0.01f) return 1;
    int seg = static_cast<int>(std::ceil(radius * 0.5f));
    if (seg < 4) seg = 4;
    if (seg > 16) seg = 16;
    return seg;
}

Contours makeRectContour(const RectF& r) {
    Contours cs;
    std::vector<PointF> c;
    c.reserve(4);
    c.push_back(PointF(r.x, r.y));
    c.push_back(PointF(r.right(), r.y));
    c.push_back(PointF(r.right(), r.bottom()));
    c.push_back(PointF(r.x, r.bottom()));
    cs.push_back(std::move(c));
    return cs;
}

Contours makeRoundRectContour(const RectF& r, const Corners& corners) {
    const float w = r.w;
    const float h = r.h;
    const float limit = std::min(w, h) * 0.5f;
    const float rad[4] = {
        std::min(std::max(0.f, corners.tl), limit),  // TL
        std::min(std::max(0.f, corners.tr), limit),  // TR
        std::min(std::max(0.f, corners.br), limit),  // BR
        std::min(std::max(0.f, corners.bl), limit),  // BL
    };
    if (rad[0] <= 0.01f && rad[1] <= 0.01f && rad[2] <= 0.01f && rad[3] <= 0.01f) return makeRectContour(r);

    const float x = r.x;
    const float y = r.y;
    const float x1 = r.right();
    const float y1 = r.bottom();

    std::vector<PointF> c;
    c.reserve(80);

    // 遍历方向与整数版一致：TL -> (左) BL -> (下) BR -> (右) TR
    const int segTL = arcSegmentsFor(rad[0]);
    for (int i = 0; i <= segTL; ++i) {
        const float a = static_cast<float>(i) / static_cast<float>(segTL) * kPi * 0.5f;
        c.push_back(PointF(x + rad[0] - rad[0] * std::sin(a), y + rad[0] - rad[0] * std::cos(a)));
    }
    c.push_back(PointF(x, y1 - rad[3]));

    const int segBL = arcSegmentsFor(rad[3]);
    for (int i = 0; i <= segBL; ++i) {
        const float a = static_cast<float>(i) / static_cast<float>(segBL) * kPi * 0.5f;
        c.push_back(PointF(x + rad[3] - rad[3] * std::cos(a), y1 - rad[3] + rad[3] * std::sin(a)));
    }
    c.push_back(PointF(x1 - rad[2], y1));

    const int segBR = arcSegmentsFor(rad[2]);
    for (int i = 0; i <= segBR; ++i) {
        const float a = static_cast<float>(i) / static_cast<float>(segBR) * kPi * 0.5f;
        c.push_back(PointF(x1 - rad[2] + rad[2] * std::sin(a), y1 - rad[2] + rad[2] * std::cos(a)));
    }
    c.push_back(PointF(x1, y + rad[1]));

    const int segTR = arcSegmentsFor(rad[1]);
    for (int i = 0; i <= segTR; ++i) {
        const float a = static_cast<float>(i) / static_cast<float>(segTR) * kPi * 0.5f;
        c.push_back(PointF(x1 - rad[1] + rad[1] * std::cos(a), y + rad[1] - rad[1] * std::sin(a)));
    }

    Contours cs;
    cs.push_back(std::move(c));
    return cs;
}

Contours makeEllipseContour(const RectF& r, int segments) {
    Contours cs;
    if (segments < 8) segments = 8;
    const float cx = r.x + r.w * 0.5f;
    const float cy = r.y + r.h * 0.5f;
    const float rx = r.w * 0.5f;
    const float ry = r.h * 0.5f;
    std::vector<PointF> c;
    c.reserve(static_cast<size_t>(segments));
    for (int i = 0; i < segments; ++i) {
        const float a = 2.f * kPi * static_cast<float>(i) / static_cast<float>(segments);
        c.push_back(PointF(cx + rx * std::cos(a), cy + ry * std::sin(a)));
    }
    cs.push_back(std::move(c));
    return cs;
}

Contours makeLineContour(const PointF& p0, const PointF& p1, float thickness) {
    const float dx = p1.x - p0.x;
    const float dy = p1.y - p0.y;
    const float len = std::sqrt(dx * dx + dy * dy);
    Contours cs;
    if (len < 0.001f) return cs;

    // 半宽下限 0.125 = 总宽 0.25px：0.5px 的分隔线必须真的画出 50% 覆盖，
    // 不能像以前那样被 0.35 抬成 0.7px（G8）。整数线宽 ≥1 时这条钳位不生效，
    // 所以 golden 基线逐位不变。
    const float half = std::max(0.125f, thickness * 0.5f);
    const float nx = -dy / len * half;
    const float ny = dx / len * half;

    std::vector<PointF> c;
    c.reserve(4);
    c.push_back(PointF(p0.x + nx, p0.y + ny));
    c.push_back(PointF(p1.x + nx, p1.y + ny));
    c.push_back(PointF(p1.x - nx, p1.y - ny));
    c.push_back(PointF(p0.x - nx, p0.y - ny));
    cs.push_back(std::move(c));
    return cs;
}
} // namespace nui

#include "nfont/embolden.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace nfont {

namespace {

struct Vec2 {
    float x = 0.f;
    float y = 0.f;
};

float signedArea(const std::vector<Vec2>& pts) {
    float a = 0.f;
    const size_t n = pts.size();
    for (size_t i = 0; i < n; ++i) {
        const Vec2& p = pts[i];
        const Vec2& q = pts[(i + 1) % n];
        a += p.x * q.y - q.x * p.y;
    }
    return a * 0.5f;
}

// 每个顶点的外扩偏移量。sign 由轮廓绕向决定：顺时针（area<0，y 向上）为正向外。
std::vector<Vec2> offsetPolygon(const std::vector<Vec2>& pts, float strength) {
    std::vector<Vec2> out(pts.size());
    const size_t n = pts.size();
    if (n < 3) return out;
    const float area = signedArea(pts);
    if (std::fabs(area) < 1e-4f) return out;
    // (-dy, dx) 这套法线对顺时针外轮廓指向外侧、对逆时针孔指向孔内，
    // 正好就是加粗想要的方向：外轮廓变大、孔变小。所以两个方向都不用取反。
    const float s = strength;

    for (size_t i = 0; i < n; ++i) {
        const Vec2& prev = pts[(i + n - 1) % n];
        const Vec2& cur = pts[i];
        const Vec2& next = pts[(i + 1) % n];

        Vec2 e1{cur.x - prev.x, cur.y - prev.y};
        Vec2 e2{next.x - cur.x, next.y - cur.y};
        const float l1 = std::sqrt(e1.x * e1.x + e1.y * e1.y);
        const float l2 = std::sqrt(e2.x * e2.x + e2.y * e2.y);
        if (l1 < 1e-5f || l2 < 1e-5f) continue;
        e1.x /= l1;
        e1.y /= l1;
        e2.x /= l2;
        e2.y /= l2;

        // 两条边的外法线（(-dy, dx) 在 y 向上坐标系里指向行进方向左侧，
        // 顺时针轮廓的左法线就是外侧）
        Vec2 n1{-e1.y, e1.x};
        Vec2 n2{-e2.y, e2.x};
        Vec2 m{n1.x + n2.x, n1.y + n2.y};
        float lm = std::sqrt(m.x * m.x + m.y * m.y);
        if (lm < 1e-5f) {
            // 180° 折返（退化尖点）：用其中一条边的法线，别放大
            m = n1;
            lm = 1.f;
        }
        m.x /= lm;
        m.y /= lm;
        // 角平分线长度不足：尖角处按 1/cos 补偿，最多 3 倍
        float scale = 1.f / std::max(0.33f, (m.x * n1.x + m.y * n1.y));
        scale = std::min(scale, 3.f);
        out[i].x = m.x * s * scale;
        out[i].y = m.y * s * scale;
    }
    return out;
}

void recomputeBounds(GlyphOutline& o) {
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    bool any = false;
    auto take = [&](float x, float y) {
        x0 = std::min(x0, x);
        y0 = std::min(y0, y);
        x1 = std::max(x1, x);
        y1 = std::max(y1, y);
        any = true;
    };
    for (const Contour& c : o.contours) {
        for (const Vertex& v : c.vertices) take(v.x, v.y);
    }
    for (const Segment& s : o.segments) {
        take(s.p0.x, s.p0.y);
        take(s.p1.x, s.p1.y);
        take(s.p2.x, s.p2.y);
        take(s.p3.x, s.p3.y);
    }
    if (!any) return;
    o.xMin = static_cast<int16_t>(std::lround(x0));
    o.yMin = static_cast<int16_t>(std::lround(y0));
    o.xMax = static_cast<int16_t>(std::lround(x1));
    o.yMax = static_cast<int16_t>(std::lround(y1));
}

} // namespace

void emboldenOutline(GlyphOutline& out, float strengthUnits) {
    if (!(strengthUnits > 0.f)) return;

    // ---- glyf 顶点路径
    for (Contour& c : out.contours) {
        const size_t n = c.vertices.size();
        if (n < 3) continue;
        std::vector<Vec2> pts(n);
        for (size_t i = 0; i < n; ++i) pts[i] = Vec2{c.vertices[i].x, c.vertices[i].y};
        const std::vector<Vec2> off = offsetPolygon(pts, strengthUnits);
        for (size_t i = 0; i < n; ++i) {
            c.vertices[i].x += off[i].x;
            c.vertices[i].y += off[i].y;
        }
    }

    // ---- CFF 三次曲线路径：端点按多边形外扩，控制点按所在段法线平移
    if (!out.segments.empty()) {
        // 收集每个子路径的端点序列
        std::vector<Vec2> sub;
        std::vector<size_t> segIndex;  // 端点对应的 segment 下标（-1 表示 Move 起点）
        auto flush = [&]() {
            if (sub.size() >= 3) {
                const std::vector<Vec2> off = offsetPolygon(sub, strengthUnits);
                for (size_t i = 0; i < sub.size() && i < off.size(); ++i) {
                    const size_t si = segIndex[i];
                    if (si == static_cast<size_t>(-1)) continue;
                    Segment& sg = out.segments[si];
                    sg.p3.x += off[i].x;
                    sg.p3.y += off[i].y;
                }
                // 起点同步：子路径第一段的 p0
                const size_t first = segIndex[0];
                if (first != static_cast<size_t>(-1)) {
                    out.segments[first].p0.x += off[0].x;
                    out.segments[first].p0.y += off[0].y;
                }
            }
            sub.clear();
            segIndex.clear();
        };

        for (size_t i = 0; i < out.segments.size(); ++i) {
            const Segment& s = out.segments[i];
            if (s.kind == Segment::Kind::Move) {
                flush();
                sub.push_back(Vec2{s.p0.x, s.p0.y});
                segIndex.push_back(static_cast<size_t>(-1));
                continue;
            }
            if (s.kind == Segment::Kind::Close) {
                continue;
            }
            // 控制点：按本段弦的法线平移（曲线整体变胖，形状不变形）
            const float dx = s.p3.x - s.p0.x;
            const float dy = s.p3.y - s.p0.y;
            const float len = std::sqrt(dx * dx + dy * dy);
            if (len > 1e-5f) {
                const float nx = -dy / len * strengthUnits;
                const float ny = dx / len * strengthUnits;
                out.segments[i].p1.x += nx;
                out.segments[i].p1.y += ny;
                out.segments[i].p2.x += nx;
                out.segments[i].p2.y += ny;
            }
            sub.push_back(Vec2{s.p3.x, s.p3.y});
            segIndex.push_back(i);
        }
        flush();
    }

    recomputeBounds(out);
    out.leftSideBearing = static_cast<int16_t>(out.leftSideBearing - std::lround(strengthUnits));
}

float suggestEmboldenStrength(float pixelSize, float upem) {
    if (!(pixelSize > 0.f) || !(upem > 0.f)) return 0.f;
    float px = pixelSize * 0.035f;
    px = std::min(std::max(px, 0.5f), 2.5f);
    return px * upem / pixelSize;
}

} // namespace nfont
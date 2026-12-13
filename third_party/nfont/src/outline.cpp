#include "nfont/outline.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace nfont {

namespace {

std::vector<Vertex> withImpliedPoints(const std::vector<Vertex>& v) {
    std::vector<Vertex> pts;
    pts.reserve(v.size() * 2);
    const std::size_t n = v.size();
    for (std::size_t i = 0; i < n; ++i) {
        pts.push_back(v[i]);
        const Vertex& a = v[i];
        const Vertex& b = v[(i + 1) % n];
        // 两个相邻控制点之间一定有一个隐含的 on-curve 中点
        if (!a.onCurve && !b.onCurve) {
            Vertex mid;
            mid.x = (a.x + b.x) * 0.5f;
            mid.y = (a.y + b.y) * 0.5f;
            mid.onCurve = true;
            pts.push_back(mid);
        }
    }
    return pts;
}

void flattenQuad(std::vector<Point>& out, Point p0, Point c, Point p1, float tol, int depth) {
    if (depth >= 12) {
        out.push_back(p1);
        return;
    }
    const float dx = p1.x - p0.x;
    const float dy = p1.y - p0.y;
    const float len2 = dx * dx + dy * dy;
    // 控制点到弦的距离 = |cross| / |p1-p0|
    const float cross = (c.x - p0.x) * dy - (c.y - p0.y) * dx;
    if (len2 <= 1e-12f || cross * cross <= tol * tol * len2) {
        out.push_back(p1);
        return;
    }
    const Point p01((p0.x + c.x) * 0.5f, (p0.y + c.y) * 0.5f);
    const Point p12((c.x + p1.x) * 0.5f, (c.y + p1.y) * 0.5f);
    const Point mid((p01.x + p12.x) * 0.5f, (p01.y + p12.y) * 0.5f);
    flattenQuad(out, p0, p01, mid, tol, depth + 1);
    flattenQuad(out, mid, p12, p1, tol, depth + 1);
}

// 三次曲线（CFF）二分折线化：控制点到弦的距离作为误差上界
void flattenCubic(std::vector<Point>& out, Point p0, Point c1, Point c2, Point p1, float tol, int depth) {
    if (depth >= 14) {
        out.push_back(p1);
        return;
    }
    const float dx = p1.x - p0.x;
    const float dy = p1.y - p0.y;
    const float len = std::sqrt(dx * dx + dy * dy);
    const float d1 = std::fabs((c1.x - p0.x) * dy - (c1.y - p0.y) * dx);
    const float d2 = std::fabs((c2.x - p0.x) * dy - (c2.y - p0.y) * dx);
    const float limit = tol * (len > 1e-6f ? len : 1.f);
    if (len <= 1e-6f || (d1 <= limit && d2 <= limit)) {
        out.push_back(p1);
        return;
    }
    const Point p01((p0.x + c1.x) * 0.5f, (p0.y + c1.y) * 0.5f);
    const Point p12((c1.x + c2.x) * 0.5f, (c1.y + c2.y) * 0.5f);
    const Point p23((c2.x + p1.x) * 0.5f, (c2.y + p1.y) * 0.5f);
    const Point p012((p01.x + p12.x) * 0.5f, (p01.y + p12.y) * 0.5f);
    const Point p123((p12.x + p23.x) * 0.5f, (p12.y + p23.y) * 0.5f);
    const Point mid((p012.x + p123.x) * 0.5f, (p012.y + p123.y) * 0.5f);
    flattenCubic(out, p0, p01, p012, mid, tol, depth + 1);
    flattenCubic(out, mid, p123, p23, p1, tol, depth + 1);
}

} // namespace

std::vector<Segment> buildSegments(const Contour& contour) {
    std::vector<Segment> segs;
    const std::vector<Vertex>& raw = contour.vertices;
    if (raw.empty()) return segs;

    if (raw.size() == 1) {
        Segment mv;
        mv.kind = Segment::Kind::Move;
        mv.p0 = Point(raw[0].x, raw[0].y);
        segs.push_back(mv);
        return segs;
    }

    std::vector<Vertex> pts = withImpliedPoints(raw);

    // 起点必须是 on-curve；全控制点的轮廓在补点后不可能再出现
    std::size_t startIdx = pts.size();
    for (std::size_t i = 0; i < pts.size(); ++i) {
        if (pts[i].onCurve) {
            startIdx = i;
            break;
        }
    }
    if (startIdx == pts.size()) return segs;
    if (startIdx != 0) std::rotate(pts.begin(), pts.begin() + static_cast<std::ptrdiff_t>(startIdx), pts.end());

    Segment mv;
    mv.kind = Segment::Kind::Move;
    mv.p0 = Point(pts[0].x, pts[0].y);
    segs.push_back(mv);

    Point prev = mv.p0;
    const std::size_t n = pts.size();
    std::size_t i = 1;
    while (i < n) {
        const Vertex& v = pts[i];
        if (v.onCurve) {
            Segment ln;
            ln.kind = Segment::Kind::Line;
            ln.p0 = prev;
            ln.p1 = Point(v.x, v.y);
            segs.push_back(ln);
            prev = ln.p1;
            ++i;
        } else {
            const Vertex& e = pts[(i + 1) % n];
            Segment q;
            q.kind = Segment::Kind::Quad;
            q.p0 = prev;
            q.p1 = Point(v.x, v.y);
            q.p2 = Point(e.x, e.y);
            segs.push_back(q);
            prev = q.p2;
            i += 2;
        }
    }

    // 收口：末点没落回起点时补一段
    if (prev.x != pts[0].x || prev.y != pts[0].y) {
        Segment ln;
        ln.kind = Segment::Kind::Line;
        ln.p0 = prev;
        ln.p1 = Point(pts[0].x, pts[0].y);
        segs.push_back(ln);
    }

    Segment cl;
    cl.kind = Segment::Kind::Close;
    cl.p0 = Point(pts[0].x, pts[0].y);
    segs.push_back(cl);
    return segs;
}

std::vector<Segment> buildSegments(const GlyphOutline& outline) {
    // CFF 来的轮廓本身就是段序列（含三次曲线），原样给出
    if (!outline.segments.empty()) return outline.segments;
    std::vector<Segment> all;
    for (const Contour& c : outline.contours) {
        const std::vector<Segment> s = buildSegments(c);
        all.insert(all.end(), s.begin(), s.end());
    }
    return all;
}

namespace {

void flattenSegments(const std::vector<Segment>& segs, const Transform& t, float tolerancePx,
                     std::vector<std::vector<Point>>& paths) {
    std::vector<Point> cur;
    for (const Segment& s : segs) {
        switch (s.kind) {
            case Segment::Kind::Move:
                if (cur.size() >= 2) paths.push_back(cur);
                cur.clear();
                cur.push_back(t.apply(s.p0));
                break;
            case Segment::Kind::Line:
                if (cur.empty()) cur.push_back(t.apply(s.p0));
                cur.push_back(t.apply(s.p1));
                break;
            case Segment::Kind::Quad:
                if (cur.empty()) cur.push_back(t.apply(s.p0));
                flattenQuad(cur, t.apply(s.p0), t.apply(s.p1), t.apply(s.p2), tolerancePx, 0);
                break;
            case Segment::Kind::Cubic:
                if (cur.empty()) cur.push_back(t.apply(s.p0));
                flattenCubic(cur, t.apply(s.p0), t.apply(s.p1), t.apply(s.p2), t.apply(s.p3), tolerancePx, 0);
                break;
            case Segment::Kind::Close:
                if (cur.size() >= 2) paths.push_back(cur);
                cur.clear();
                break;
        }
    }
    if (cur.size() >= 2) paths.push_back(cur);
}

} // namespace

std::vector<std::vector<Point>> flatten(const GlyphOutline& outline, const Transform& t, float tolerancePx) {
    std::vector<std::vector<Point>> paths;
    if (tolerancePx <= 0.f) tolerancePx = 0.2f;

    if (!outline.segments.empty()) {
        flattenSegments(outline.segments, t, tolerancePx, paths);
        return paths;
    }

    for (const Contour& c : outline.contours) {
        flattenSegments(buildSegments(c), t, tolerancePx, paths);
    }
    return paths;
}

std::string svgPath(const GlyphOutline& outline, float scale, bool flipY) {
    std::string d;
    d.reserve(outline.pointCount() * 12 + 32);
    char buf[64];

    auto pt = [&](Point p) {
        const float x = p.x * scale;
        const float y = (flipY ? -p.y : p.y) * scale;
        std::snprintf(buf, sizeof(buf), "%.3f %.3f ", x, y);
        return std::string(buf);
    };

    for (const Segment& s : buildSegments(outline)) {
        switch (s.kind) {
            case Segment::Kind::Move:
                d += "M ";
                d += pt(s.p0);
                break;
            case Segment::Kind::Line:
                d += "L ";
                d += pt(s.p1);
                break;
            case Segment::Kind::Quad:
                d += "Q ";
                d += pt(s.p1);
                d += pt(s.p2);
                break;
            case Segment::Kind::Cubic:
                d += "C ";
                d += pt(s.p1);
                d += pt(s.p2);
                d += pt(s.p3);
                break;
            case Segment::Kind::Close:
                d += "Z ";
                break;
        }
    }
    return d;
}

} // namespace nfont
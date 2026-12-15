#include "nakedui/graphics/stroke.h"

#include <algorithm>
#include <cmath>

namespace nui {

namespace {

constexpr float kPi = 3.14159265358979323846f;

inline PointF lerp(const PointF& a, const PointF& b, float t) {
    return PointF{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
}
inline float length(const PointF& v) { return std::sqrt(v.x * v.x + v.y * v.y); }
inline PointF normalize(const PointF& v) {
    const float l = length(v);
    return l > 1e-6f ? PointF{v.x / l, v.y / l} : PointF{0.f, 0.f};
}
// 左法线
inline PointF normal(const PointF& d) { return PointF{-d.y, d.x}; }

// 一条"胶囊"：中心线 a→b、半宽 hw，用四边形表示（round cap 另加圆）
void appendSegment(PathData& out, const PointF& a, const PointF& b, float hw) {
    const PointF d = normalize(PointF{b.x - a.x, b.y - a.y});
    if (d.x == 0.f && d.y == 0.f) return;
    const PointF n{-d.y * hw, d.x * hw};   // 左法线 × 半宽
    out.beginContour();
    out.addPoint(a.x - n.x, a.y - n.y);
    out.addPoint(b.x - n.x, b.y - n.y);
    out.addPoint(b.x + n.x, b.y + n.y);
    out.addPoint(a.x + n.x, a.y + n.y);
}

void appendRoundCap(PathData& out, const PointF& at, const PointF& dir, float hw, int steps = 10) {
    // dir 是"从线段指向外"的方向
    const float base = std::atan2(dir.y, dir.x);
    out.beginContour();
    for (int i = 0; i <= steps; ++i) {
        const float a = base - kPi * 0.5f + kPi * static_cast<float>(i) / static_cast<float>(steps);
        out.addPoint(at.x + std::cos(a) * hw, at.y + std::sin(a) * hw);
    }
}

void appendSquareCap(PathData& out, const PointF& at, const PointF& dir, float hw) {
    const PointF n = normal(dir);
    const PointF tip{at.x + dir.x * hw, at.y + dir.y * hw};
    out.beginContour();
    out.addPoint(at.x - n.x, at.y - n.y);
    out.addPoint(tip.x - n.x, tip.y - n.y);
    out.addPoint(tip.x + n.x, tip.y + n.y);
    out.addPoint(at.x + n.x, at.y + n.y);
}


// 拐角补丁：miter 尖角 / bevel 斜切 / round 圆弧。p0、p1 是拐点前后方向
void appendJoin(PathData& out, const PointF& at, const PointF& d0, const PointF& d1, float hw,
                const StrokeStyle& style) {
    const float cross = d0.x * d1.y - d0.y * d1.x;
    if (std::fabs(cross) < 1e-5f) return;  // 共线/折返：不用补
    const int sign = cross > 0.f ? 1 : -1;
    // 外侧两条边
    const PointF n0{-d0.y * static_cast<float>(sign) * hw, d0.x * static_cast<float>(sign) * hw};
    const PointF n1{-d1.y * static_cast<float>(sign) * hw, d1.x * static_cast<float>(sign) * hw};
    const PointF o0{at.x + n0.x, at.y + n0.y};
    const PointF o1{at.x + n1.x, at.y + n1.y};

    switch (style.join) {
    case StrokeJoin::Round: {
        const float a0 = std::atan2(n0.y, n0.x);
        float a1 = std::atan2(n1.y, n1.x);
        float sweep = a1 - a0;
        while (sweep > kPi) sweep -= 2.f * kPi;
        while (sweep < -kPi) sweep += 2.f * kPi;
        const int steps = 8;
        out.beginContour();
        out.addPoint(at.x, at.y);
        for (int i = 0; i <= steps; ++i) {
            const float a = a0 + sweep * static_cast<float>(i) / static_cast<float>(steps);
            out.addPoint(at.x + std::cos(a) * hw, at.y + std::sin(a) * hw);
        }
        break;
    }
    case StrokeJoin::Bevel:
        out.beginContour();
        out.addPoint(at.x, at.y);
        out.addPoint(o0.x, o0.y);
        out.addPoint(o1.x, o1.y);
        break;
    case StrokeJoin::Miter:
    default: {
        // 尖角长度 = hw / sin(θ/2)，θ 是夹角；超过 miterLimit 退化 bevel（与 Canvas 一致）
        const float dot = std::max(-1.f, std::min(1.f, d0.x * d1.x + d0.y * d1.y));
        const float halfCos = std::sqrt(std::max(0.f, (1.f + dot) * 0.5f));  // cos(θ/2)
        if (halfCos < 1e-3f) {
            out.beginContour();
            out.addPoint(at.x, at.y);
            out.addPoint(o0.x, o0.y);
            out.addPoint(o1.x, o1.y);
            break;
        }
        const float len = hw / halfCos;
        if (len > style.miterLimit * hw) {
            out.beginContour();
            out.addPoint(at.x, at.y);
            out.addPoint(o0.x, o0.y);
            out.addPoint(o1.x, o1.y);
            break;
        }
        const PointF bis = normalize(PointF{d0.x + d1.x, d0.y + d1.y});
        const PointF tip{at.x + bis.x * len, at.y + bis.y * len};
        out.beginContour();
        out.addPoint(at.x, at.y);
        out.addPoint(o0.x, o0.y);
        out.addPoint(tip.x, tip.y);
        out.addPoint(o1.x, o1.y);
        break;
    }
    }
}

// 把点数组按 dash 表切成若干"可见段"（每段是沿线的一对端点）
//
// phase（G9）：进循环之前先把图案"预走" phase 像素，语义与 SVG stroke-dashoffset /
// CGContextSetLineDash 的 phase 一致 —— 正值 = 图案向起点方向回退，线头从图案中间开始。
// 每条子轮廓都从同一个相位起算（与 SVG 一致：dashoffset 是整条路径的，但每段子路径
// 各自重新起算，见 SVG 2 §13.5.5"stroke-dasharray 在每个子路径起点重置"）。
//
// 表项先夹到 ≥ 1e-3：{0,4} 这种退化表在老代码里会让 `remaining == 0` 的 while 循环
// 原地打转（segLen 不减、remaining 也不减），相位推进又更容易把 remaining 归零，
// 所以这里一次性把退化值挡掉。
void splitByDash(const PointF* pts, int count, bool closed, const std::vector<float>& dashes, float phase,
                 std::vector<std::pair<PointF, PointF>>& out) {
    if (dashes.empty()) return;

    std::vector<float> table(dashes.size());
    float total = 0.f;
    for (size_t i = 0; i < dashes.size(); ++i) {
        table[i] = std::max(1e-3f, dashes[i]);
        total += table[i];
    }

    std::size_t idx = 0;
    bool on = true;
    float remaining = table[0];
    // 相位推进：整圈取模后逐个减，落在哪一格就从哪一格的剩余量起算
    float ph = std::fmod(phase, total);
    if (ph < 0.f) ph += total;
    while (ph > 0.f) {
        if (ph >= table[idx]) {
            ph -= table[idx];
            idx = (idx + 1) % table.size();
            on = !on;
        } else {
            remaining = table[idx] - ph;
            ph = 0.f;
        }
    }

    const int segs = closed ? count : count - 1;
    for (int i = 0; i < segs; ++i) {
        PointF a = pts[i];
        const PointF b = pts[(i + 1) % count];
        float segLen = length(PointF{b.x - a.x, b.y - a.y});
        while (segLen > 1e-5f) {
            if (remaining >= segLen) {
                remaining -= segLen;
                if (on) out.emplace_back(a, b);
                segLen = 0.f;
            } else {
                const float t = remaining / segLen;
                const PointF mid = lerp(a, b, t);
                if (on) out.emplace_back(a, mid);
                on = !on;
                segLen -= remaining;
                a = mid;
                idx = (idx + 1) % table.size();
                remaining = table[idx];
            }
        }
    }
}

} // namespace

StrokeStyle StrokeStyle::dashedLine(float on, float off, float width) {
    StrokeStyle s;
    s.dashes = {std::max(1.f, on), std::max(1.f, off)};
    (void)width;
    return s;
}

StrokeStyle StrokeStyle::dashDot(float width) {
    // 点划线：长划 6w、空 3w、点 1w、空 3w（工程图上最普遍的比例）
    const float w = std::max(1.f, width);
    StrokeStyle s;
    s.dashes = {6.f * w, 3.f * w, 1.f * w, 3.f * w};
    return s;
}

void strokeOutline(const PointF* pts, int count, float width, const StrokeStyle& style, bool closed,
                   PathData& out) {
    if (!pts || count < 2) return;
    // 半宽下限 0.125 = 总宽 0.25px（G8）：0.5px 描边要能真的画出半覆盖。
    // 整数调用方传进来的 width 都 ≥1，这条钳位对它们不生效。
    const float hw = std::max(0.125f, width * 0.5f);

    // 奇数个 dash 自动补成偶数（SVG 约定）
    StrokeStyle st = style;
    if (st.dashes.size() % 2 == 1) {
        const std::vector<float> one = st.dashes;
        st.dashes.insert(st.dashes.end(), one.begin(), one.end());
    }

    if (st.dashed()) {
        std::vector<std::pair<PointF, PointF>> dashes;
        splitByDash(pts, count, closed, st.dashes, st.offset, dashes);
        for (const auto& d : dashes) {
            appendSegment(out, d.first, d.second, hw);
            // 虚线的每一小段都是独立线段：cap 规则按单段算
            if (st.cap != StrokeCap::Butt) {
                const PointF dir = normalize(PointF{d.second.x - d.first.x, d.second.y - d.first.y});
                if (st.cap == StrokeCap::Round) {
                    appendRoundCap(out, d.second, dir, hw);
                    appendRoundCap(out, d.first, PointF{-dir.x, -dir.y}, hw);
                } else {
                    appendSquareCap(out, d.second, dir, hw);
                    appendSquareCap(out, d.first, PointF{-dir.x, -dir.y}, hw);
                }
            }
        }
        return;
    }

    for (int i = 0; i < count - 1; ++i) appendSegment(out, pts[i], pts[i + 1], hw);
    if (closed) appendSegment(out, pts[count - 1], pts[0], hw);

    // 拐角补丁（只对外拐补；共线不用补，appendJoin 自己判）
    const int segCount = closed ? count : count - 1;
    for (int i = 0; i < segCount; ++i) {
        const PointF &a = pts[i], &b = pts[(i + 1) % count];
        PointF d0{b.x - a.x, b.y - a.y};
        if (length(d0) < 1e-5f) continue;
        d0 = normalize(d0);
        const PointF c = pts[(i + 1) % count];
        const PointF d = pts[(i + 2) % count];
        if (!closed && i + 2 >= count) break;
        PointF d1{d.x - c.x, d.y - c.y};
        if (length(d1) < 1e-5f) continue;
        d1 = normalize(d1);
        appendJoin(out, c, d0, d1, hw, st);
    }

    if (!closed && st.cap != StrokeCap::Butt) {
        const PointF d0 = normalize(PointF{pts[0].x - pts[1].x, pts[0].y - pts[1].y});
        const PointF d1 = normalize(PointF{pts[count - 1].x - pts[count - 2].x,
                                           pts[count - 1].y - pts[count - 2].y});
        if (st.cap == StrokeCap::Round) {
            appendRoundCap(out, pts[0], d0, hw);
            appendRoundCap(out, pts[count - 1], d1, hw);
        } else {
            appendSquareCap(out, pts[0], d0, hw);
            appendSquareCap(out, pts[count - 1], d1, hw);
        }
    }
}

void roundRectOutline(const Rect& r, float radius, std::vector<PointF>& out, int arcSteps) {
    out.clear();
    const float rad = std::min({std::max(0.f, radius), static_cast<float>(r.w) * 0.5f,
                                static_cast<float>(r.h) * 0.5f});
    const float x0 = static_cast<float>(r.x), y0 = static_cast<float>(r.y);
    const float x1 = static_cast<float>(r.x + r.w), y1 = static_cast<float>(r.y + r.h);
    if (rad <= 0.01f) {
        out = {PointF{x0, y0}, PointF{x1, y0}, PointF{x1, y1}, PointF{x0, y1}};
        return;
    }
    const int steps = std::max(2, arcSteps);
    // 顺时针四个角：右上、右下、左下、左上
    struct Corner { float cx, cy, base; };
    const Corner corners[4] = {{x1 - rad, y0 + rad, -90.f}, {x1 - rad, y1 - rad, 0.f},
                               {x0 + rad, y1 - rad, 90.f},  {x0 + rad, y0 + rad, 180.f}};
    for (const Corner& c : corners) {
        for (int i = 0; i <= steps; ++i) {
            const float a = (c.base + 90.f * static_cast<float>(i) / static_cast<float>(steps)) * kPi / 180.f;
            out.push_back(PointF{c.cx + std::cos(a) * rad, c.cy + std::sin(a) * rad});
        }
    }
}

void roundRectOutline(const Rect& r, const Corners& corners, std::vector<PointF>& out, int arcSteps) {
    if (corners.uniform()) {
        roundRectOutline(r, corners.tl, out, arcSteps);
        return;
    }
    out.clear();
    const float limit = std::min(static_cast<float>(r.w), static_cast<float>(r.h)) * 0.5f;
    const float tl = std::min(std::max(0.f, corners.tl), limit);
    const float tr = std::min(std::max(0.f, corners.tr), limit);
    const float br = std::min(std::max(0.f, corners.br), limit);
    const float bl = std::min(std::max(0.f, corners.bl), limit);
    const float x0 = static_cast<float>(r.x), y0 = static_cast<float>(r.y);
    const float x1 = static_cast<float>(r.x + r.w), y1 = static_cast<float>(r.y + r.h);
    if (tl <= 0.01f && tr <= 0.01f && br <= 0.01f && bl <= 0.01f) {
        out = {PointF{x0, y0}, PointF{x1, y0}, PointF{x1, y1}, PointF{x0, y1}};
        return;
    }
    const int steps = std::max(2, arcSteps);
    struct Arc {
        float cx, cy, base, rad;
    };
    const Arc arcs[4] = {{x1 - tr, y0 + tr, -90.f, tr},
                         {x1 - br, y1 - br, 0.f, br},
                         {x0 + bl, y1 - bl, 90.f, bl},
                         {x0 + tl, y0 + tl, 180.f, tl}};
    for (const Arc& a : arcs) {
        if (a.rad <= 0.01f) continue;  // 直角：让相邻弧段的端点自己连线（点已在其上）
        for (int i = 0; i <= steps; ++i) {
            const float ang = (a.base + 90.f * static_cast<float>(i) / static_cast<float>(steps)) * kPi / 180.f;
            out.push_back(PointF{a.cx + std::cos(ang) * a.rad, a.cy + std::sin(ang) * a.rad});
        }
    }
}
void ellipseOutline(const Rect& r, std::vector<PointF>& out, int steps) {
    out.clear();
    const float cx = static_cast<float>(r.x) + static_cast<float>(r.w) * 0.5f;
    const float cy = static_cast<float>(r.y) + static_cast<float>(r.h) * 0.5f;
    const float rx = static_cast<float>(r.w) * 0.5f;
    const float ry = static_cast<float>(r.h) * 0.5f;
    const int n = std::max(8, steps);
    out.reserve(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        const float a = 2.f * kPi * static_cast<float>(i) / static_cast<float>(n);
        out.push_back(PointF{cx + std::cos(a) * rx, cy + std::sin(a) * ry});
    }
}

void strokeRectOutline(const Rect& r, float width, const StrokeStyle& style, PathData& out, StrokeAlign align) {
    const float in = strokeCenterInset(width, align);
    const float x0 = static_cast<float>(r.x) + in;
    const float y0 = static_cast<float>(r.y) + in;
    const float x1 = static_cast<float>(r.x + r.w) - in;
    const float y1 = static_cast<float>(r.y + r.h) - in;
    const PointF pts[4] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
    strokeOutline(pts, 4, width, style, true, out);
}

void strokeRoundRectPath(const Rect& r, float radius, float width, const StrokeStyle& style, PathData& out,
                         StrokeAlign align) {
    if (align == StrokeAlign::Center) {
        // 中心线按半个线宽内缩，让描边整体落在矩形内（与 Qt 的 drawRoundedRect 一致）
        const float inset = 0.5f * width;
        const Rect inner(r.x + static_cast<int>(std::lround(inset)), r.y + static_cast<int>(std::lround(inset)),
                         std::max(1, r.w - static_cast<int>(std::lround(inset * 2.f))),
                         std::max(1, r.h - static_cast<int>(std::lround(inset * 2.f))));
        std::vector<PointF> pts;
        roundRectOutline(inner, std::max(0.f, radius - inset), pts, 6);
        strokeOutline(pts.data(), static_cast<int>(pts.size()), width, style, true, out);
        return;
    }
    // Inner / Outer：中心线内缩（外移到）整数像素口径，半径同步伸缩，避免两个方向的取整不一致
    const float inset = strokeCenterInset(width, align);
    const int di = static_cast<int>(std::lround(inset));
    const Rect inner(r.x + di, r.y + di, std::max(1, r.w - 2 * di), std::max(1, r.h - 2 * di));
    std::vector<PointF> pts;
    roundRectOutline(inner, std::max(0.f, radius - inset), pts, 6);
    strokeOutline(pts.data(), static_cast<int>(pts.size()), width, style, true, out);
}

void strokeRoundRectPath(const Rect& r, const Corners& corners, float width, const StrokeStyle& style, PathData& out,
                         StrokeAlign align) {
    if (corners.uniform()) {
        strokeRoundRectPath(r, corners.tl, width, style, out, align);
        return;
    }
    const float inset = strokeCenterInset(width, align);
    const int di = static_cast<int>(std::lround(inset));
    const Rect inner(r.x + di, r.y + di, std::max(1, r.w - 2 * di), std::max(1, r.h - 2 * di));
    std::vector<PointF> pts;
    roundRectOutline(inner, corners.shrunk(inset), pts, 6);
    strokeOutline(pts.data(), static_cast<int>(pts.size()), width, style, true, out);
}
void strokeEllipsePath(const Rect& r, float width, const StrokeStyle& style, PathData& out) {
    const float inset = 0.5f * width;
    const Rect inner(r.x + static_cast<int>(std::lround(inset)), r.y + static_cast<int>(std::lround(inset)),
                     std::max(1, r.w - static_cast<int>(std::lround(inset * 2.f))),
                     std::max(1, r.h - static_cast<int>(std::lround(inset * 2.f))));
    std::vector<PointF> pts;
    ellipseOutline(inner, pts, 48);
    strokeOutline(pts.data(), static_cast<int>(pts.size()), width, style, true, out);
}

void fillRectPath(const Rect& r, PathData& out) {
    const float x0 = static_cast<float>(r.x), y0 = static_cast<float>(r.y);
    const float x1 = static_cast<float>(r.x + r.w), y1 = static_cast<float>(r.y + r.h);
    out.beginContour();
    out.addPoint(x0, y0);
    out.addPoint(x1, y0);
    out.addPoint(x1, y1);
    out.addPoint(x0, y1);
}

void fillRoundRectPath(const Rect& r, float radius, PathData& out) {
    std::vector<PointF> pts;
    roundRectOutline(r, radius, pts, 8);
    out.beginContour();
    for (const PointF& p : pts) out.addPoint(p.x, p.y);
}

void fillRoundRectPath(const Rect& r, const Corners& corners, PathData& out) {
    std::vector<PointF> pts;
    roundRectOutline(r, corners, pts, 8);
    out.beginContour();
    for (const PointF& p : pts) out.addPoint(p.x, p.y);
}
void fillEllipsePath(const Rect& r, PathData& out) {
    std::vector<PointF> pts;
    ellipseOutline(r, pts, 48);
    out.beginContour();
    for (const PointF& p : pts) out.addPoint(p.x, p.y);
}

} // namespace nui

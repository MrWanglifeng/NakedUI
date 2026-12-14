#include "nakedui/graphics/svg.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace nui {
namespace svg {

namespace {

struct Scanner {
    const char* p;
    const char* end;

    void skipSep() {
        while (p < end) {
            const char c = *p;
            if (c == ' ' || c == ',' || c == '\t' || c == '\n' || c == '\r' || c == '\f') {
                ++p;
            } else {
                break;
            }
        }
    }
    bool atNumber() const {
        if (p >= end) return false;
        const char c = *p;
        return (c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.';
    }
    float number() {
        skipSep();
        char* stop = nullptr;
        const float v = std::strtof(p, &stop);
        if (stop == p) {
            p = end;  // 防死循环
            return 0.f;
        }
        p = stop;
        return v;
    }
    bool flag() {  // 弧命令的 large-arc / sweep，只允许 0/1，但也容忍 "0.0"
        const float v = number();
        return v != 0.f;
    }
};

bool isCmdChar(char c) {
    switch (c) {
    case 'M': case 'm': case 'L': case 'l': case 'H': case 'h': case 'V': case 'v':
    case 'C': case 'c': case 'S': case 's': case 'Q': case 'q': case 'T': case 't':
    case 'A': case 'a': case 'Z': case 'z':
        return true;
    default:
        return false;
    }
}

// 三次贝塞尔细分段数：按控制多边形的长度定，长曲线多切几刀
int cubicSegments(const PointF& p0, const PointF& p1, const PointF& p2, const PointF& p3) {
    const float len = std::hypot(p1.x - p0.x, p1.y - p0.y) + std::hypot(p2.x - p1.x, p2.y - p1.y) +
                      std::hypot(p3.x - p2.x, p3.y - p2.y);
    const int n = static_cast<int>(std::ceil(len * 1.2f));
    return std::clamp(n, 6, 64);
}

int arcSegments(float radius, float sweepRad) {
    const float arcLen = std::fabs(sweepRad) * radius;
    const int n = static_cast<int>(std::ceil(arcLen * 1.2f));
    return std::clamp(n, 8, 96);
}

// SVG 端点参数化 → 中心参数化，再采样。r 为椭圆两轴半径，phi 为 x 轴旋转。
void appendArc(std::vector<PointF>& out, const PointF& from, float rx, float ry, float phiDeg, bool largeArc,
               bool sweep, const PointF& to) {
    if (rx == 0.f || ry == 0.f) {
        out.push_back(to);
        return;
    }
    rx = std::fabs(rx);
    ry = std::fabs(ry);
    const float phi = phiDeg * 3.14159265358979323846f / 180.f;
    const float cosPhi = std::cos(phi), sinPhi = std::sin(phi);

    const float dx2 = (from.x - to.x) * 0.5f;
    const float dy2 = (from.y - to.y) * 0.5f;
    const float x1p = cosPhi * dx2 + sinPhi * dy2;
    const float y1p = -sinPhi * dx2 + cosPhi * dy2;

    // 半径过小则按规范放大
    const float lambda = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry);
    if (lambda > 1.f) {
        const float s = std::sqrt(lambda);
        rx *= s;
        ry *= s;
    }

    const float rx2 = rx * rx, ry2 = ry * ry;
    float num = rx2 * ry2 - rx2 * y1p * y1p - ry2 * x1p * x1p;
    if (num < 0.f) num = 0.f;
    const float den = rx2 * y1p * y1p + ry2 * x1p * x1p;
    float coef = den <= 0.f ? 0.f : std::sqrt(num / den);
    if (largeArc == sweep) coef = -coef;

    const float cxp = coef * (rx * y1p / ry);
    const float cyp = coef * -(ry * x1p / rx);

    const float cx = cosPhi * cxp - sinPhi * cyp + (from.x + to.x) * 0.5f;
    const float cy = sinPhi * cxp + cosPhi * cyp + (from.y + to.y) * 0.5f;

    const auto angle = [](float ux, float uy, float vx, float vy) {
        const float dot = ux * vx + uy * vy;
        const float len = std::sqrt((ux * ux + uy * uy) * (vx * vx + vy * vy));
        if (len <= 1e-9f) return 0.f;
        float a = std::acos(std::clamp(dot / len, -1.f, 1.f));
        if (ux * vy - uy * vx < 0.f) a = -a;
        return a;
    };

    const float ux = (x1p - cxp) / rx, uy = (y1p - cyp) / ry;
    const float vx = (-x1p - cxp) / rx, vy = (-y1p - cyp) / ry;
    const float theta1 = angle(1.f, 0.f, ux, uy);
    float dTheta = angle(ux, uy, vx, vy);
    if (!sweep && dTheta > 0.f) dTheta -= 2.f * 3.14159265358979323846f;
    if (sweep && dTheta < 0.f) dTheta += 2.f * 3.14159265358979323846f;

    const int n = arcSegments(std::max(rx, ry), dTheta);
    for (int i = 1; i <= n; ++i) {
        const float t = theta1 + dTheta * static_cast<float>(i) / static_cast<float>(n);
        const float ct = std::cos(t), st = std::sin(t);
        out.push_back(PointF{cx + rx * cosPhi * ct - ry * sinPhi * st, cy + rx * sinPhi * ct + ry * cosPhi * st});
    }
}

} // namespace

// 状态机：命令字符只切换"当前命令"，参数组按数字流反复消费。
// 这样 "l7 7 7-7" 会正确展开成两条 Line —— 隐式重复参数是 SVG 里最常见的坑。
Path parse(const std::string& d) {
    Path out;
    Scanner sc{d.data(), d.data() + d.size()};

    PointF cur{0.f, 0.f};
    PointF start{0.f, 0.f};
    PointF lastCtrl{0.f, 0.f};
    char prevCmd = 0;  // 上一条生效命令（大写），S/T 求反射控制点要用
    char cmd = 0;      // 当前命令字符（保留大小写）

    while (true) {
        sc.skipSep();
        if (sc.p >= sc.end) break;

        if (isCmdChar(*sc.p)) {
            cmd = *sc.p++;
            if (cmd == 'Z' || cmd == 'z') {
                out.cmds.push_back(Cmd::Close);
                cur = start;
                prevCmd = 'Z';
                cmd = 0;  // Z 没有参数，防止后面的裸数字被当成 Close 的参数
                continue;
            }
            continue;
        }
        if (cmd == 0) {  // 没有前置命令的裸数字：跳过
            ++sc.p;
            continue;
        }
        if (!sc.atNumber()) {
            ++sc.p;
            continue;
        }

        const bool rel = (cmd >= 'a' && cmd <= 'z');
        const char upper = static_cast<char>(rel ? (cmd - 'a' + 'A') : cmd);

        switch (upper) {
        case 'M': {
            PointF p{sc.number(), sc.number()};
            if (rel) p = PointF{cur.x + p.x, cur.y + p.y};
            out.cmds.push_back(Cmd::Move);
            out.pts.push_back(p);
            cur = p;
            start = p;
            // 后续参数组按 L 处理（SVG 规范）
            cmd = rel ? 'l' : 'L';
            prevCmd = 'M';
            break;
        }
        case 'L': {
            PointF p{sc.number(), sc.number()};
            if (rel) p = PointF{cur.x + p.x, cur.y + p.y};
            out.cmds.push_back(Cmd::Line);
            out.pts.push_back(p);
            cur = p;
            prevCmd = 'L';
            break;
        }
        case 'H': {
            float x = sc.number();
            if (rel) x += cur.x;
            out.cmds.push_back(Cmd::Line);
            out.pts.push_back(PointF{x, cur.y});
            cur.x = x;
            prevCmd = 'H';
            break;
        }
        case 'V': {
            float y = sc.number();
            if (rel) y += cur.y;
            out.cmds.push_back(Cmd::Line);
            out.pts.push_back(PointF{cur.x, y});
            cur.y = y;
            prevCmd = 'V';
            break;
        }
        case 'C': {
            PointF c1{sc.number(), sc.number()};
            PointF c2{sc.number(), sc.number()};
            PointF p{sc.number(), sc.number()};
            if (rel) {
                c1 = PointF{cur.x + c1.x, cur.y + c1.y};
                c2 = PointF{cur.x + c2.x, cur.y + c2.y};
                p = PointF{cur.x + p.x, cur.y + p.y};
            }
            out.cmds.push_back(Cmd::Cubic);
            out.pts.push_back(c1);
            out.pts.push_back(c2);
            out.pts.push_back(p);
            lastCtrl = c2;
            cur = p;
            prevCmd = 'C';
            break;
        }
        case 'S': {
            PointF c2{sc.number(), sc.number()};
            PointF p{sc.number(), sc.number()};
            if (rel) {
                c2 = PointF{cur.x + c2.x, cur.y + c2.y};
                p = PointF{cur.x + p.x, cur.y + p.y};
            }
            PointF c1 = cur;
            if (prevCmd == 'C' || prevCmd == 'S') c1 = PointF{2.f * cur.x - lastCtrl.x, 2.f * cur.y - lastCtrl.y};
            out.cmds.push_back(Cmd::Cubic);
            out.pts.push_back(c1);
            out.pts.push_back(c2);
            out.pts.push_back(p);
            lastCtrl = c2;
            cur = p;
            prevCmd = 'S';
            break;
        }
        case 'Q': {
            PointF c1{sc.number(), sc.number()};
            PointF p{sc.number(), sc.number()};
            if (rel) {
                c1 = PointF{cur.x + c1.x, cur.y + c1.y};
                p = PointF{cur.x + p.x, cur.y + p.y};
            }
            out.cmds.push_back(Cmd::Quad);
            out.pts.push_back(c1);
            out.pts.push_back(p);
            lastCtrl = c1;
            cur = p;
            prevCmd = 'Q';
            break;
        }
        case 'T': {
            PointF p{sc.number(), sc.number()};
            if (rel) p = PointF{cur.x + p.x, cur.y + p.y};
            PointF c1 = cur;
            if (prevCmd == 'Q' || prevCmd == 'T') c1 = PointF{2.f * cur.x - lastCtrl.x, 2.f * cur.y - lastCtrl.y};
            out.cmds.push_back(Cmd::Quad);
            out.pts.push_back(c1);
            out.pts.push_back(p);
            lastCtrl = c1;
            cur = p;
            prevCmd = 'T';
            break;
        }
        case 'A': {
            const float rx = sc.number();
            const float ry = sc.number();
            const float rot = sc.number();
            const bool large = sc.flag();
            const bool sweep = sc.flag();
            PointF p{sc.number(), sc.number()};
            if (rel) p = PointF{cur.x + p.x, cur.y + p.y};
            // 弧直接展开成多段 Line：图标里几乎用不到，不值得再走一遍贝塞尔
            std::vector<PointF> arcPts;
            appendArc(arcPts, cur, rx, ry, rot, large, sweep, p);
            for (const PointF& q : arcPts) {
                out.cmds.push_back(Cmd::Line);
                out.pts.push_back(q);
            }
            cur = p;
            prevCmd = 'A';
            break;
        }
        default:
            ++sc.p;
            break;
        }
    }
    return out;
}

std::vector<std::vector<PointF>> flatten(const Path& p, float tolerance) {
    (void)tolerance;  // 段数按长度自适应，容差参数留给将来
    std::vector<std::vector<PointF>> out;
    std::vector<PointF> cur;
    PointF pen{0.f, 0.f};
    PointF start{0.f, 0.f};
    size_t i = 0;

    const auto flush = [&](bool close) {
        if (cur.size() >= 2) {
            if (close) cur.push_back(cur.front());
            out.push_back(cur);
        }
        cur.clear();
    };

    for (size_t k = 0; k < p.cmds.size(); ++k) {
        switch (p.cmds[k]) {
        case Cmd::Move:
            flush(false);
            pen = p.pts[i++];
            start = pen;
            cur.push_back(pen);
            break;
        case Cmd::Line: {
            const PointF q = p.pts[i++];
            if (cur.empty()) cur.push_back(pen);
            cur.push_back(q);
            pen = q;
            break;
        }
        case Cmd::Cubic: {
            const PointF c1 = p.pts[i++];
            const PointF c2 = p.pts[i++];
            const PointF q = p.pts[i++];
            if (cur.empty()) cur.push_back(pen);
            const int n = cubicSegments(pen, c1, c2, q);
            for (int s = 1; s <= n; ++s) {
                const float t = static_cast<float>(s) / static_cast<float>(n);
                const float u = 1.f - t;
                const float x = u * u * u * pen.x + 3.f * u * u * t * c1.x + 3.f * u * t * t * c2.x + t * t * t * q.x;
                const float y = u * u * u * pen.y + 3.f * u * u * t * c1.y + 3.f * u * t * t * c2.y + t * t * t * q.y;
                cur.push_back(PointF{x, y});
            }
            pen = q;
            break;
        }
        case Cmd::Quad: {
            const PointF c1 = p.pts[i++];
            const PointF q = p.pts[i++];
            if (cur.empty()) cur.push_back(pen);
            const int n = cubicSegments(pen, c1, c1, q);
            for (int s = 1; s <= n; ++s) {
                const float t = static_cast<float>(s) / static_cast<float>(n);
                const float u = 1.f - t;
                const float x = u * u * pen.x + 2.f * u * t * c1.x + t * t * q.x;
                const float y = u * u * pen.y + 2.f * u * t * c1.y + t * t * q.y;
                cur.push_back(PointF{x, y});
            }
            pen = q;
            break;
        }
        case Cmd::Close:
            flush(true);
            pen = start;
            break;
        }
    }
    flush(false);
    return out;
}

void scalePolylines(std::vector<std::vector<PointF>>& polys, float scale) {
    for (auto& poly : polys) {
        for (PointF& p : poly) {
            p.x *= scale;
            p.y *= scale;
        }
    }
}

namespace {

// 统一绕向（正面积）；否则非零环绕下重叠的四边形与圆会互相抵消
void normalizeWinding(std::vector<PointF>& poly) {
    double area = 0.0;
    for (size_t i = 0; i < poly.size(); ++i) {
        const PointF& a = poly[i];
        const PointF& b = poly[(i + 1) % poly.size()];
        area += static_cast<double>(a.x) * b.y - static_cast<double>(b.x) * a.y;
    }
    if (area < 0.0) std::reverse(poly.begin(), poly.end());
}

void addCircle(PathData& out, const PointF& c, float r) {
    if (r <= 0.01f) return;
    int n = 8;
    if (r > 1.5f) n = 12;
    if (r > 3.f) n = 16;
    std::vector<PointF> poly;
    poly.reserve(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        const float t = 6.28318530717958647692f * static_cast<float>(i) / static_cast<float>(n);
        poly.push_back(PointF{c.x + r * std::cos(t), c.y + r * std::sin(t)});
    }
    normalizeWinding(poly);
    out.beginContour();
    for (const PointF& p : poly) out.addPoint(p.x, p.y);
}

} // namespace

void strokeToFill(const std::vector<std::vector<PointF>>& polylines, float widthPx, PathData& out) {
    out.clear();
    const float hw = std::max(widthPx, 0.1f) * 0.5f;

    for (const auto& poly : polylines) {
        if (poly.size() < 2) {
            addCircle(out, poly.empty() ? PointF{0.f, 0.f} : poly.front(), hw);  // 孤立点：画个圆点
            continue;
        }
        for (size_t i = 1; i < poly.size(); ++i) {
            const PointF& a = poly[i - 1];
            const PointF& b = poly[i];
            float dx = b.x - a.x, dy = b.y - a.y;
            const float len = std::hypot(dx, dy);
            if (len < 1e-4f) continue;
            dx /= len;
            dy /= len;
            const float nx = -dy * hw;
            const float ny = dx * hw;
            std::vector<PointF> quad{PointF{a.x + nx, a.y + ny}, PointF{b.x + nx, b.y + ny}, PointF{b.x - nx, b.y - ny},
                                     PointF{a.x - nx, a.y - ny}};
            normalizeWinding(quad);
            out.beginContour();
            for (const PointF& p : quad) out.addPoint(p.x, p.y);
        }
        // 顶点圆：一次解决圆角连接与圆头端点（重叠由非零环绕兜住，不会加深）
        for (const PointF& p : poly) addCircle(out, p, hw);
    }
    out.computeBounds(static_cast<int>(std::ceil(hw)) + 1);
}

} // namespace svg
} // namespace nui
// NakedUI 内核：小字灰度渲染微调实现
#include "text_tuning.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <utility>
#include <vector>

namespace nui {
namespace {

std::array<uint8_t, 256> g_lut = {};
TextTuning g_tuning;
bool g_lutReady = false;

// 覆盖率 -> gamma 校正后的 alpha
uint8_t encodeCoverage(float a, float gamma) {
    if (a <= 0.f) return 0;
    if (a >= 1.f) return 255;
    if (gamma <= 0.f || std::abs(gamma - 1.f) < 1e-3f) {
        return static_cast<uint8_t>(std::lround(a * 255.f));
    }
    return static_cast<uint8_t>(std::lround(std::pow(a, gamma) * 255.f));
}

void rebuildLut() {
    for (int i = 0; i < 256; ++i) {
        g_lut[static_cast<size_t>(i)] = encodeCoverage(static_cast<float>(i) / 255.f, g_tuning.coverageGamma);
    }
    g_lutReady = true;
}

// 一条笔画边：pos 是垂直于走向的坐标（竖边看 x、横边看 y），lo/hi 是沿走向的区间
struct StemEdge {
    size_t contour = 0;
    size_t point = 0;     // 起点下标；终点是 (point+1)%n 或 endPoint
    size_t endPoint = 0;
    float pos = 0.f;
    float lo = 0.f;
    float hi = 0.f;
    int dir = 1;          // 沿走向增加 / 减少
    bool used = false;
};

inline float crossOf(const PointF& p, bool vertical) { return vertical ? p.x : p.y; }
inline float alongOf(const PointF& p, bool vertical) { return vertical ? p.y : p.x; }

// 竖笔对齐与横笔对齐共用一套逻辑，只换"哪个轴是垂直走向"
void alignStems(Contours& contours, float pixelSize, bool vertical) {
    const TextTuning& t = g_tuning;
    if (vertical ? !t.stemAlign : !t.hStemAlign) return;
    if (contours.empty()) return;
    const float ps = pixelSize > 0.f ? pixelSize : 1.f;
    const float epsCross = std::max(0.02f * ps, 0.01f);

    // 1) 收集边
    std::vector<StemEdge> edges;
    for (size_t ci = 0; ci < contours.size(); ++ci) {
        const std::vector<PointF>& pts = contours[ci];
        const size_t n = pts.size();
        if (n < 3) continue;
        for (size_t j = 0; j < n; ++j) {
            const PointF& a = pts[j];
            const PointF& b = pts[(j + 1) % n];
            if (std::abs(crossOf(b, vertical) - crossOf(a, vertical)) > epsCross) continue;
            const float alongA = alongOf(a, vertical);
            const float alongB = alongOf(b, vertical);
            if (std::abs(alongB - alongA) <= 0.25f) continue;
            StemEdge e;
            e.contour = ci;
            e.point = j;
            e.endPoint = (j + 1) % n;
            e.pos = (crossOf(a, vertical) + crossOf(b, vertical)) * 0.5f;
            e.lo = std::min(alongA, alongB);
            e.hi = std::max(alongA, alongB);
            e.dir = (alongB > alongA) ? 1 : -1;
            edges.push_back(e);
        }
    }
    if (edges.size() < 2) return;

    // 2) 组笔画：方向相反、沿走向重叠、间距像一根细笔画
    const float minWidth = 0.12f * ps;
    const float maxWidth = 2.4f * ps;
    std::vector<std::pair<size_t, size_t>> pairs;
    for (size_t i = 0; i < edges.size(); ++i) {
        if (edges[i].used) continue;
        size_t best = edges.size();
        float bestOverlap = 0.f;
        for (size_t k = 0; k < edges.size(); ++k) {
            if (k == i || edges[k].used) continue;
            const StemEdge& a = edges[i];
            const StemEdge& b = edges[k];
            if (a.contour != b.contour) continue;      // 同一轮廓内配对，跨轮廓（内孔）留给下一步
            if (a.dir == b.dir) continue;
            const float w = std::abs(a.pos - b.pos);
            if (w < minWidth || w > maxWidth) continue;
            const float lenA = a.hi - a.lo;
            const float lenB = b.hi - b.lo;
            const float ov = std::min(a.hi, b.hi) - std::max(a.lo, b.lo);
            if (ov < 0.5f * std::min(lenA, lenB)) continue;
            if (ov > bestOverlap) {
                bestOverlap = ov;
                best = k;
            }
        }
        if (best != edges.size()) {
            edges[i].used = true;
            edges[best].used = true;
            pairs.emplace_back(i, best);
        }
    }
    if (pairs.empty()) return;

    // 3) 每条笔画算出位移：默认两条边同位移（宽度精确不变）；
    //    开量化时宽度取整，两条边各自贴到整数网格。
    struct Move {
        size_t contour;
        size_t point;
        float d;
    };
    std::vector<Move> moves;
    const float limit = t.stemSnapLimit * ps;
    for (const auto& pr : pairs) {
        const StemEdge& a = edges[pr.first];
        const StemEdge& b = edges[pr.second];
        const float left = std::min(a.pos, b.pos);
        const float right = std::max(a.pos, b.pos);
        const float dLeft = std::round(left) - left;
        const float dRight = std::round(right) - right;

        if (t.stemWidthQuantize) {
            const float w = right - left;
            const float wq = std::min(std::max(std::round(w), 1.f), 3.f);
            const float dL = dLeft;
            const float dR = (std::round(left) + wq) - right;
            if (std::abs(dL) > limit || std::abs(dR) > limit) continue;
            if (std::abs(dL) < 1e-4f && std::abs(dR) < 1e-4f) continue;
            const StemEdge& lo = (a.pos <= b.pos) ? a : b;
            const StemEdge& hi = (a.pos <= b.pos) ? b : a;
            moves.push_back({lo.contour, lo.point, dL});
            moves.push_back({lo.contour, lo.endPoint, dL});
            moves.push_back({hi.contour, hi.point, dR});
            moves.push_back({hi.contour, hi.endPoint, dR});
            continue;
        }

        const float d = (std::abs(dLeft) <= std::abs(dRight)) ? dLeft : dRight;
        if (std::abs(d) > limit || std::abs(d) < 1e-4f) continue;   // 已在网格或偏太远
        moves.push_back({a.contour, a.point, d});
        moves.push_back({a.contour, a.endPoint, d});
        moves.push_back({b.contour, b.point, d});
        moves.push_back({b.contour, b.endPoint, d});
    }
    if (moves.empty()) return;

    // 4) 应用：同一顶点只认第一票（重复移动会把笔画宽度改掉）
    std::set<std::pair<size_t, size_t>> seen;
    for (const Move& m : moves) {
        if (m.contour >= contours.size()) continue;
        std::vector<PointF>& pts = contours[m.contour];
        if (m.point >= pts.size()) continue;
        if (!seen.emplace(m.contour, m.point).second) continue;
        if (vertical) {
            pts[m.point].x += m.d;
        } else {
            pts[m.point].y += m.d;
        }
    }
}

} // namespace

const TextTuning& textTuning() {
    if (!g_lutReady) rebuildLut();
    return g_tuning;
}

void setTextTuning(const TextTuning& t) {
    g_tuning = t;
    if (g_tuning.coverageGamma <= 0.f) g_tuning.coverageGamma = 1.f;
    rebuildLut();
}

const uint8_t* coverageLut() {
    if (!g_lutReady) rebuildLut();
    return g_lut.data();
}

void alignVerticalStems(Contours& contours, float pixelSize) {
    alignStems(contours, pixelSize, true);
}

void alignHorizontalStems(Contours& contours, float pixelSize) {
    alignStems(contours, pixelSize, false);
}

} // namespace nui
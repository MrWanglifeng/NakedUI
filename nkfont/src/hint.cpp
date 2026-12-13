// NakedFont - 轻量 hinting 实现（不做字节码解释器）
//
// 思路：把每个轴上「连续两个 on-curve 顶点构成的直线边」按位置聚成侧线，
// 从低到高单调地整像素归整，并保证相邻侧线至少留 1px，
// 于是 0.6px 的笔画会变成 1px 实笔，相邻笔画也不会糊成一坨。
// 曲线段一个顶点都不碰；位移夹在 ±0.5px（稠密汉字横排在 ±0.75px 内）。
#include "nfont/hint.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace nfont {
namespace {

constexpr float kGroupTol = 0.15f; // 认为落在同一条侧线上的容差（px）
constexpr float kStemMax = 1.90f;  // 间距超过这个值就不算一根笔画
constexpr float kMinGap = 1.00f;   // 归整后相邻侧线的最小间距（笔画至少 1px）
constexpr float kRelaxGap = 0.80f; // 实在推不动时退让到的间距
constexpr float kBlueTol = 0.45f;  // 吸附到 blue zone 的容差

struct Edge {
    int ci = 0;  // 轮廓下标
    int v0 = 0;  // 起点顶点下标
    int v1 = 0;  // 终点顶点下标
    bool vertical = false;
    bool horizontal = false;
    float pos = 0.f; // 垂直边取 x，水平边取 y（设备像素）
    float lo = 0.f;
    float hi = 0.f;

    float length() const { return hi - lo; }
};

// 只认相邻两个 on-curve 顶点组成的直线段，曲线段整段跳过。
void collectEdges(const GlyphOutline& o, float s, std::vector<Edge>& out) {
    for (std::size_t ci = 0; ci < o.contours.size(); ++ci) {
        const Contour& c = o.contours[ci];
        const std::size_t n = c.vertices.size();
        for (std::size_t i = 0; i < n; ++i) {
            const Vertex& a = c.vertices[i];
            const Vertex& b = c.vertices[(i + 1) % n];
            if (!a.onCurve || !b.onCurve) continue;
            const float x0 = a.x * s, y0 = a.y * s;
            const float x1 = b.x * s, y1 = b.y * s;
            Edge e;
            e.ci = static_cast<int>(ci);
            e.v0 = static_cast<int>(i);
            e.v1 = static_cast<int>((i + 1) % n);
            if (std::fabs(x1 - x0) <= 0.10f && std::fabs(y1 - y0) >= 0.20f) {
                e.vertical = true;
                e.pos = 0.5f * (x0 + x1);
                e.lo = std::min(y0, y1);
                e.hi = std::max(y0, y1);
                out.push_back(e);
            } else if (std::fabs(y1 - y0) <= 0.10f && std::fabs(x1 - x0) >= 0.20f) {
                e.horizontal = true;
                e.pos = 0.5f * (y0 + y1);
                e.lo = std::min(x0, x1);
                e.hi = std::max(x0, x1);
                out.push_back(e);
            }
        }
    }
}

// 一条侧线：同位置的边可能被横梁/竖梁切成好几段，必须一起动。
struct Cluster {
    float pos = 0.f;
    float lo = 0.f; // 侧线覆盖到的另一端范围（判断是不是同一根笔用不到，留作诊断）
    float hi = 0.f;
    std::vector<int> edges;
};

void buildClusters(const std::vector<Edge>& edges, const std::vector<int>& idx,
                   std::vector<Cluster>& out) {
    std::vector<int> sorted = idx;
    std::sort(sorted.begin(), sorted.end(),
              [&](int a, int b) { return edges[static_cast<std::size_t>(a)].pos <
                                         edges[static_cast<std::size_t>(b)].pos; });
    for (int k : sorted) {
        const Edge& e = edges[static_cast<std::size_t>(k)];
        if (!out.empty() && std::fabs(e.pos - out.back().pos) <= kGroupTol) {
            Cluster& c = out.back();
            const float n = static_cast<float>(c.edges.size());
            c.pos = (c.pos * n + e.pos) / (n + 1.f);
            c.lo = std::min(c.lo, e.lo);
            c.hi = std::max(c.hi, e.hi);
            c.edges.push_back(k);
            continue;
        }
        Cluster c;
        c.pos = e.pos;
        c.lo = e.lo;
        c.hi = e.hi;
        c.edges.push_back(k);
        out.push_back(c);
    }
}

struct AxisStats {
    int stems = 0;      // 认出来的笔画（相邻侧线间距 < kStemMax 的配对数）
    int compressed = 0; // 原本会粘连、被推开到 >= 0.8px 的笔画对数
    int blueEdges = 0;  // 落在 blue zone 附近的侧线数
    double widthBefore = 0.0;
    double widthAfter = 0.0;
    int widthCount = 0;
    float maxShift = 0.f;
};

// 单调整像素归整：从低到高，每条侧线取最近整数，且和上一条至少差 kMinGap。
// 推不动（位移超过 maxShift）就退到 kRelaxGap，再不行就原地不动。
// weightComp > 0 时对被撑粗的细笔做字重还原（见后面的补偿段）。
void roundAxis(std::vector<Cluster>& clusters, float maxShift, float weightComp,
               const std::vector<float>& blues, AxisStats& st, std::vector<float>& shiftOut) {
    shiftOut.assign(clusters.size(), 0.f);
    std::vector<float> target(clusters.size(), 0.f);
    bool hasPrev = false;
    float prevTarget = 0.f;
    float prevMean = 0.f;

    for (std::size_t i = 0; i < clusters.size(); ++i) {
        const float mean = clusters[i].pos;
        float t = std::round(mean);
        if (hasPrev && t < prevTarget + kMinGap) {
            t = prevTarget + kMinGap;
            if (t - mean > maxShift) t = prevTarget + kRelaxGap; // 不硬推
        }
        if (std::fabs(t - mean) > maxShift) t = mean; // 还超范围：这条放弃
        target[i] = t;

        if (hasPrev) {
            const float before = mean - prevMean;
            const float after = t - prevTarget;
            if (before > 0.f && before < kStemMax) {
                ++st.stems;
                if (before < kRelaxGap && after >= kRelaxGap) ++st.compressed;
            }
        }

        for (float z : blues) {
            if (std::fabs(mean - z) <= kBlueTol) {
                ++st.blueEdges;
                break;
            }
        }

        hasPrev = true;
        prevTarget = t;
        prevMean = mean;
    }

    // ---- 字重补偿 ----
    // 原来 0.7px 的笔被撑成满 1px，覆盖率的差就是"多出来的黑"。这里把超出的部分按比例退回：
    // 只移动笔画的上（右）侧线，外侧线仍落在整像素上，所以退回来的是「一列像素的深浅」，
    // 不会出现第二列灰边——观感是变淡，不是变虚。
    if (weightComp > 0.f) {
        for (std::size_t i = 1; i < clusters.size(); ++i) {
            const float before = clusters[i].pos - clusters[i - 1].pos;
            if (before <= 0.f || before >= kMinGap) continue;
            const float after = target[i] - target[i - 1];
            if (after <= before + 0.02f) continue; // 本来就没被撑粗
            float g = kMinGap - weightComp * (kMinGap - before);
            if (g < kRelaxGap) g = kRelaxGap;
            if (g < before) g = before;
            if (g >= after) continue;
            const float nt = target[i - 1] + g;
            if (std::fabs(nt - clusters[i].pos) > maxShift) continue; // 退回代价太大，保持原样
            target[i] = nt;
        }
    }

    for (std::size_t i = 1; i < clusters.size(); ++i) {
        const float before = clusters[i].pos - clusters[i - 1].pos;
        if (before > 0.f && before < kStemMax) {
            st.widthBefore += before;
            st.widthAfter += target[i] - target[i - 1];
            ++st.widthCount;
        }
    }

    for (std::size_t i = 0; i < clusters.size(); ++i) {
        const float d = target[i] - clusters[i].pos;
        shiftOut[i] = d;
        const float ad = std::fabs(d);
        if (ad > st.maxShift) st.maxShift = ad;
    }
}

// 字重补偿按字号渐进：小字优先保墨（笔画要够黑才看得清），大字才需要收字重。
// 9px 及以下只还 15% 的强度，12px 及以上还满，中间线性过渡。
float rampForPpem(float ppem) {
    constexpr float kFrom = 9.f;
    constexpr float kTo = 12.f;
    constexpr float kFloor = 0.15f;
    if (!(ppem > kFrom)) return kFloor;
    if (ppem >= kTo) return 1.f;
    return kFloor + (1.f - kFloor) * ((ppem - kFrom) / (kTo - kFrom));
}

void applyShift(const std::vector<Edge>& edges, const std::vector<Cluster>& clusters,
                const std::vector<float>& shift, bool vertical, std::vector<std::vector<float>>& dx,
                std::vector<std::vector<float>>& dy) {
    for (std::size_t i = 0; i < clusters.size(); ++i) {
        const float d = shift[i];
        if (d == 0.f) continue;
        for (int k : clusters[i].edges) {
            const Edge& e = edges[static_cast<std::size_t>(k)];
            auto& store = vertical ? dx : dy;
            store[static_cast<std::size_t>(e.ci)][static_cast<std::size_t>(e.v0)] += d;
            store[static_cast<std::size_t>(e.ci)][static_cast<std::size_t>(e.v1)] += d;
        }
    }
}

} // namespace

namespace {

// 轴对齐的归整主体（原实现）。调用方负责把轮廓先摆到"像素网格坐标系"里。
bool hintOutlineAxis(const Metrics& metrics, GlyphOutline& outline, const HintOptions& opt,
                     HintStats* stats) {
    if (stats) *stats = HintStats{};
    if (!opt.enabled || opt.ppem <= 0.f) return false;
    if (opt.ppem < opt.minPpem || opt.ppem > opt.maxPpem) return false;
    if (outline.contours.empty()) return false;             // 没有 TrueType 轮廓（CFF 走 segments）
    if (!outline.segments.empty()) return false;            // 三次曲线路径不碰
    if (outline.pointCount() == 0) return false;

    const int upem = metrics.unitsPerEm > 0 ? metrics.unitsPerEm : 1000;
    const float s = opt.ppem / static_cast<float>(upem); // 字体单位 → px
    const float invS = 1.f / s;                          // px → 字体单位

    std::vector<Edge> edges;
    collectEdges(outline, s, edges);
    if (edges.empty()) return false;
    if (edges.size() > 600) return false; // 边数异常多：结构太复杂，宁可不 hint

    std::vector<int> vIdx, hIdx;
    for (std::size_t i = 0; i < edges.size(); ++i) {
        if (edges[i].vertical) vIdx.push_back(static_cast<int>(i));
        else if (edges[i].horizontal) hIdx.push_back(static_cast<int>(i));
    }

    const std::size_t nc = outline.contours.size();
    std::vector<std::vector<float>> dx(nc), dy(nc);
    for (std::size_t i = 0; i < nc; ++i) {
        dx[i].assign(outline.contours[i].vertices.size(), 0.f);
        dy[i].assign(outline.contours[i].vertices.size(), 0.f);
    }

    HintStats local;
    int widthCount = 0; // 参与统计的笔画数（HintStats 里不暴露）
    // 稠密字形（汉字）笔画多，横排需要多给一点余量才能把笔画拆开
    const bool dense = outline.contours.size() >= 3 || outline.pointCount() >= 40;
    const float hShiftMax = dense ? 0.80f : 0.50f;
    const float vShiftMax = 0.50f;
    // 补偿强度随字号渐进（见 rampForPpem）：小字保住墨量，11px 以上才收字重
    const float weightComp =
        opt.weightCompensation > 0.f ? opt.weightCompensation * rampForPpem(opt.ppem) : 0.f;

    std::vector<float> blues;
    if (opt.blueZones) {
        blues.push_back(0.f);
        if (metrics.xHeight > 0) blues.push_back(static_cast<float>(metrics.xHeight) * s);
        if (metrics.capHeight > 0) blues.push_back(static_cast<float>(metrics.capHeight) * s);
        if (metrics.winAscent > 0) blues.push_back(static_cast<float>(metrics.winAscent) * s);
        if (metrics.winDescent > 0) blues.push_back(-static_cast<float>(metrics.winDescent) * s);
    }

    if (opt.verticalStems && vIdx.size() >= 2) {
        std::vector<Cluster> cs;
        buildClusters(edges, vIdx, cs);
        std::vector<float> shift;
        AxisStats st;
        roundAxis(cs, vShiftMax, weightComp, blues, st, shift);
        applyShift(edges, cs, shift, true, dx, dy);
        local.stems += st.stems;
        local.stemClusters += static_cast<int>(cs.size());
        local.compressed += st.compressed;
        local.blueEdges += st.blueEdges;
        local.stemWidthBefore += static_cast<float>(st.widthBefore);
        local.stemWidthAfter += static_cast<float>(st.widthAfter);
        widthCount += st.widthCount;
    }

    if (opt.horizontalStems && hIdx.size() >= 2) {
        std::vector<Cluster> cs;
        buildClusters(edges, hIdx, cs);
        std::vector<float> shift;
        AxisStats st;
        roundAxis(cs, opt.cjkCompression && dense ? hShiftMax : 0.50f, weightComp, blues, st, shift);
        applyShift(edges, cs, shift, false, dx, dy);
        local.stems += st.stems;
        local.stemClusters += static_cast<int>(cs.size());
        local.compressed += st.compressed;
        local.blueEdges += st.blueEdges;
        local.stemWidthBefore += static_cast<float>(st.widthBefore);
        local.stemWidthAfter += static_cast<float>(st.widthAfter);
        widthCount += st.widthCount;
    }

    // ---- 回写坐标 ----
    int moved = 0;
    float maxShift = 0.f;
    int16_t xMin = 32767, yMin = 32767, xMax = -32768, yMax = -32768;
    for (std::size_t ci = 0; ci < nc; ++ci) {
        Contour& c = outline.contours[ci];
        for (std::size_t vi = 0; vi < c.vertices.size(); ++vi) {
            Vertex& v = c.vertices[vi];
            const float ddx = dx[ci][vi];
            const float ddy = dy[ci][vi];
            if (ddx != 0.f || ddy != 0.f) {
                v.x = std::round(v.x + ddx * invS);
                v.y = std::round(v.y + ddy * invS);
                ++moved;
                maxShift = std::max(maxShift, std::max(std::fabs(ddx), std::fabs(ddy)));
            }
            const int xi = static_cast<int>(std::lround(v.x));
            const int yi = static_cast<int>(std::lround(v.y));
            xMin = std::min<int16_t>(xMin, static_cast<int16_t>(xi));
            xMax = std::max<int16_t>(xMax, static_cast<int16_t>(xi));
            yMin = std::min<int16_t>(yMin, static_cast<int16_t>(yi));
            yMax = std::max<int16_t>(yMax, static_cast<int16_t>(yi));
        }
    }

    if (moved > 0) {
        outline.xMin = xMin;
        outline.yMin = yMin;
        outline.xMax = xMax;
        outline.yMax = yMax;
    }

    local.movedPoints = moved;
    local.maxShiftPx = maxShift;
    local.weightComp = weightComp;
    if (widthCount > 0) {
        local.stemWidthBefore /= static_cast<float>(widthCount);
        local.stemWidthAfter /= static_cast<float>(widthCount);
    }
    if (stats) *stats = local;
    return moved > 0;
}

} // namespace

bool hintOutline(const Metrics& metrics, GlyphOutline& outline, const HintOptions& opt,
                 HintStats* stats) {
    return hintOutlineAxis(metrics, outline, opt, stats);
}

} // namespace nfont

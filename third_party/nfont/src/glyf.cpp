#include "face_data.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace nfont {
namespace detail {

namespace {

constexpr int kMaxCompositeDepth = 8;   // 复合字形递归上限（防自引用）
constexpr uint32_t kMaxPoints = 200000; // 单字形点数上限（防内存炸）
constexpr int kMaxComponents = 128;     // 单字形复合部件上限

enum class SpanResult { Ok, Empty, Bad };

SpanResult glyphSpan(const FaceData& f, uint16_t gid, size_t& start, size_t& end) {
    if (gid >= f.numGlyphs) return SpanResult::Bad;
    if (f.loca.size() < static_cast<size_t>(f.numGlyphs) + 1) return SpanResult::Bad;
    const TableEntry* g = f.table(TAG_glyf);
    if (!g) return SpanResult::Bad;  // CFF 字体没有 glyf

    const uint32_t a = f.loca[gid];
    const uint32_t b = f.loca[gid + 1];
    if (b < a) return SpanResult::Bad;          // loca 不单调：数据损坏
    if (b == a) return SpanResult::Empty;       // 空字形（空格、零宽字符）
    if (a > g->length || b > g->length) return SpanResult::Bad;

    start = g->offset + a;
    end = g->offset + b;
    if (end > f.data.size()) return SpanResult::Bad;
    return SpanResult::Ok;
}

void pointsToContours(const std::vector<int32_t>& xs, const std::vector<int32_t>& ys,
                      const std::vector<uint8_t>& flags, const std::vector<uint16_t>& endPts,
                      GlyphOutline& out) {
    size_t start = 0;
    for (std::size_t ci = 0; ci < endPts.size(); ++ci) {
        const std::size_t end = endPts[ci];
        if (end < start || end >= xs.size()) break;
        Contour c;
        c.vertices.reserve(end - start + 1);
        for (std::size_t i = start; i <= end; ++i) {
            Vertex v;
            v.x = static_cast<float>(xs[i]);
            v.y = static_cast<float>(ys[i]);
            v.onCurve = (flags[i] & 0x01) != 0;
            c.vertices.push_back(v);
        }
        if (!c.vertices.empty()) out.contours.push_back(std::move(c));
        start = end + 1;
    }
}

// 可变字体下 glyf 头的 bbox 是静态的，必须按实际点重算
void recomputeBounds(GlyphOutline& out) {
    if (out.contours.empty()) return;
    float ax = 1e9f, ay = 1e9f, bx = -1e9f, by = -1e9f;
    for (const Contour& c : out.contours) {
        for (const Vertex& v : c.vertices) {
            ax = std::min(ax, v.x);
            ay = std::min(ay, v.y);
            bx = std::max(bx, v.x);
            by = std::max(by, v.y);
        }
    }
    if (ax <= bx) {
        out.xMin = static_cast<int16_t>(ax);
        out.yMin = static_cast<int16_t>(ay);
        out.xMax = static_cast<int16_t>(bx);
        out.yMax = static_cast<int16_t>(by);
    }
}

} // namespace

bool buildOutline(const FaceData& f, uint16_t gid, GlyphOutline& out, int depth) {
    out.clear();
    if (gid >= f.numGlyphs) return false;
    if (depth > kMaxCompositeDepth) return false;

    out.advanceWidth = gid < f.advance.size() ? f.advance[gid] : 0;
    out.leftSideBearing = gid < f.lsb.size() ? f.lsb[gid] : 0;
    if (f.var.active() && f.var.hasHvar) {
        const float d = hvarAdvanceDelta(f.var, gid);
        if (d != 0.f) {
            const int a = int(out.advanceWidth) + int(std::lround(d));
            out.advanceWidth = static_cast<uint16_t>(a > 0 ? a : 0);
        }
    }

    size_t start = 0;
    size_t end = 0;
    const SpanResult sp = glyphSpan(f, gid, start, end);
    if (sp == SpanResult::Empty) return true;   // 合法空字形
    if (sp == SpanResult::Bad) return false;

    Reader r(f.data.data(), f.data.size());
    if (!r.range(start, 10)) return false;

    const int16_t nContours = r.i16(start);
    out.xMin = r.i16(start + 2);
    out.yMin = r.i16(start + 4);
    out.xMax = r.i16(start + 6);
    out.yMax = r.i16(start + 8);

    if (nContours >= 0) {
        // ---------------- 简单字形 ----------------
        const std::size_t n = static_cast<std::size_t>(nContours);
        std::size_t p = start + 10;
        if (!r.range(p, n * 2)) return false;

        std::vector<uint16_t> endPts(n);
        for (std::size_t i = 0; i < n; ++i) endPts[i] = r.u16(p + i * 2);
        p += n * 2;

        const uint16_t instrLen = r.u16(p);
        p += 2;
        if (!r.range(p, instrLen)) return false;
        p += instrLen;

        const uint32_t numPoints = n ? static_cast<uint32_t>(endPts[n - 1]) + 1u : 0u;
        if (numPoints > kMaxPoints) return false;

        std::vector<uint8_t> flags;
        flags.reserve(numPoints);
        while (flags.size() < numPoints) {
            const uint8_t fl = r.u8(p++);
            if (!r.ok()) return false;
            flags.push_back(fl);
            if (fl & 0x08) {  // REPEAT
                uint8_t repeat = r.u8(p++);
                if (!r.ok()) return false;
                while (repeat-- > 0 && flags.size() < numPoints) flags.push_back(fl);
            }
        }

        std::vector<int32_t> xs(numPoints, 0);
        std::vector<int32_t> ys(numPoints, 0);

        int32_t v = 0;
        for (uint32_t i = 0; i < numPoints; ++i) {
            const uint8_t fl = flags[i];
            if (fl & 0x02) {  // X_SHORT_VECTOR
                const uint8_t d = r.u8(p++);
                v += (fl & 0x10) ? static_cast<int32_t>(d) : -static_cast<int32_t>(d);
            } else if (!(fl & 0x10)) {  // 不是 SAME_X，读 16 位增量
                v += r.i16(p);
                p += 2;
            }
            xs[i] = v;
        }
        if (!r.ok()) return false;

        v = 0;
        for (uint32_t i = 0; i < numPoints; ++i) {
            const uint8_t fl = flags[i];
            if (fl & 0x04) {  // Y_SHORT_VECTOR
                const uint8_t d = r.u8(p++);
                v += (fl & 0x20) ? static_cast<int32_t>(d) : -static_cast<int32_t>(d);
            } else if (!(fl & 0x20)) {  // 不是 SAME_Y
                v += r.i16(p);
                p += 2;
            }
            ys[i] = v;
        }
        if (!r.ok()) return false;

        // 可变字体：gvar 增量直接作用在点上（含 4 个 phantom 点的 advance/lsb 影响）
        if (f.var.active()) {
            float advDelta = 0.f;
            float lsbDelta = 0.f;
            if (gvarApplySimple(f.data, f.var, gid, endPts, xs, ys, advDelta, lsbDelta)) {
                if (!f.var.hasHvar) {
                    const int a = int(out.advanceWidth) + int(std::lround(advDelta));
                    out.advanceWidth = static_cast<uint16_t>(a > 0 ? a : 0);
                }
            }
        }
        pointsToContours(xs, ys, flags, endPts, out);
        if (f.var.active()) recomputeBounds(out);
        return true;
    }

    // ---------------- 复合字形 ----------------
    std::size_t p = start + 10;
    std::vector<Vertex> parentPts;  // 供点对齐（args 为点号时）使用
    uint32_t totalPoints = 0;

    // 先收集全部部件，才能一次性取到 gvar 对"部件偏移点"的增量
    struct Comp {
        uint16_t flags = 0;
        uint16_t gid = 0;
        int32_t arg1 = 0;
        int32_t arg2 = 0;
        float a = 1.f, b = 0.f, c = 0.f, d = 1.f;
    };
    std::vector<Comp> comps;
    for (int guard = 0;; ++guard) {
        if (guard >= kMaxComponents) return false;
        if (!r.range(p, 4)) return false;
        Comp cp;
        cp.flags = r.u16(p);
        cp.gid = r.u16(p + 2);
        p += 4;
        if (cp.flags & 0x0001) {
            cp.arg1 = r.i16(p);
            cp.arg2 = r.i16(p + 2);
            p += 4;
        } else {
            cp.arg1 = r.i8(p);
            cp.arg2 = r.i8(p + 1);
            p += 2;
        }
        if (cp.flags & 0x0008) {
            cp.a = cp.d = r.f2dot14(p);
            p += 2;
        } else if (cp.flags & 0x0040) {
            cp.a = r.f2dot14(p);
            cp.d = r.f2dot14(p + 2);
            p += 4;
        } else if (cp.flags & 0x0080) {
            cp.a = r.f2dot14(p);
            cp.b = r.f2dot14(p + 2);
            cp.c = r.f2dot14(p + 4);
            cp.d = r.f2dot14(p + 6);
            p += 8;
        }
        if (!r.ok()) return false;
        comps.push_back(cp);
        if (!(cp.flags & 0x0020)) break;
    }

    std::vector<std::pair<float, float>> compDelta(comps.size(), {0.f, 0.f});
    if (f.var.active() && !comps.empty()) {
        gvarApplyComposite(f.data, f.var, gid, static_cast<uint16_t>(comps.size()), compDelta);
    }

    for (size_t ci = 0; ci < comps.size(); ++ci) {
        const Comp& cp = comps[ci];
        const uint16_t flags = cp.flags;
        const uint16_t childGid = cp.gid;
        const int32_t arg1 = cp.arg1;
        const int32_t arg2 = cp.arg2;
        const float a = cp.a, b = cp.b, c = cp.c, d = cp.d;

        // 子字形解析失败不整体失败：当作空部件，保证父字形仍可用
        GlyphOutline child;
        buildOutline(f, childGid, child, depth + 1);

        float dx = 0.f;
        float dy = 0.f;
        if (flags & 0x0002) {  // ARGS_ARE_XY_VALUES
            dx = static_cast<float>(arg1);
            dy = static_cast<float>(arg2);
            if (flags & 0x0800) {  // SCALED_COMPONENT_OFFSET
                const float sx = dx * a + dy * c;
                const float sy = dx * b + dy * d;
                dx = sx;
                dy = sy;
            }
            dx += compDelta[ci].first;
            dy += compDelta[ci].second;
        } else {
            // 点对齐：父轮廓第 arg1 点与子轮廓第 arg2 点重合
            std::vector<Vertex> childPts;
            for (const Contour& ct : child.contours) {
                for (const Vertex& vt : ct.vertices) childPts.push_back(vt);
            }
            if (arg1 >= 0 && static_cast<size_t>(arg1) < parentPts.size() && arg2 >= 0 &&
                static_cast<size_t>(arg2) < childPts.size()) {
                const Vertex& pp = parentPts[static_cast<size_t>(arg1)];
                const Vertex& cp = childPts[static_cast<size_t>(arg2)];
                const float tx = cp.x * a + cp.y * c;
                const float ty = cp.x * b + cp.y * d;
                dx = pp.x - tx;
                dy = pp.y - ty;
            }
        }

        for (Contour& ct : child.contours) {
            for (Vertex& vt : ct.vertices) {
                const float x = vt.x;
                const float y = vt.y;
                vt.x = x * a + y * c + dx;
                vt.y = x * b + y * d + dy;
            }
            totalPoints += static_cast<uint32_t>(ct.vertices.size());
            if (totalPoints > kMaxPoints) return false;
            // 点对齐要用"已经放好的点"，顺序必须与轮廓拼装顺序一致
            for (const Vertex& vt : ct.vertices) parentPts.push_back(vt);
            out.contours.push_back(std::move(ct));
        }
    }
    if (f.var.active()) recomputeBounds(out);
    return true;
}

bool readGlyphBounds(const FaceData& f, uint16_t gid, int16_t& xMin, int16_t& yMin, int16_t& xMax, int16_t& yMax) {
    size_t start = 0;
    size_t end = 0;
    if (glyphSpan(f, gid, start, end) != SpanResult::Ok) return false;
    Reader r(f.data.data(), f.data.size());
    if (!r.range(start, 10)) return false;
    xMin = r.i16(start + 2);
    yMin = r.i16(start + 4);
    xMax = r.i16(start + 6);
    yMax = r.i16(start + 8);
    return r.ok();
}

} // namespace detail
} // namespace nfont
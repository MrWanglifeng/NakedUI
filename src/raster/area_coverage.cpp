// Anti-Grain Geometry - Version 2.3
// Copyright (C) 2002-2005 Maxim Shemanarev (McSeem)
// Permission to copy, use, modify, sell and distribute this software
// is granted provided this copyright notice appears in all copies.
// This software is provided "as is" without express or implied
// warranty, and with no claim as to its suitability for any purpose.
//
// Based on AGG outline_aa::render_line/render_hline and sweep_scanline
// as maintained in PDFium 38ad6c9096d7. See third_party/agg23/NOTICE.md.
// Use bounded local cells and world-space rational intersections so a
// horizontal band or a tile computes exactly the same cut as a full frame.
#include "rasterizer.h"
#include "coverage_profile.h"
#include "nakedui/core/engine.h"
#include "render_control.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace nui {
namespace {
using Wide = int64_t;
constexpr int sub = 256;
struct Cell { Wide cover, area; };

Wide fixed(float x) {
    if (!std::isfinite(x)) throw std::invalid_argument("non-finite path point");
    // Keep enough range for the largest supported document at 32x zoom.
    constexpr double limit = 1LL << 42;
    return static_cast<Wide>(std::clamp(double(x) * sub, -limit, limit));
}

// All intersections use the original edge, including for a clipped start.
// Floor division agrees with AGG's negative-remainder correction.
inline Wide delta(Wide n, Wide dx, Wide d) {
    if (!n) return 0;
    if (n == d) return dx;
    if (n > INT32_MAX || dx > INT32_MAX || dx < INT32_MIN)
        return static_cast<Wide>(std::floor(double(n) * double(dx) / double(d)));
    const Wide p = n * dx;
    return p / d - (p % d < 0);
}

// Split a directed portion of one scanline into individual pixel cells.
// Edges to the left still contribute to the winding number at the clip.
inline void horizontal(Cell* row, int width, Wide x0, Wide y0, Wide x1, Wide y1) {
    // Traversal in increasing X must preserve the original winding.
    const Wide sign = x0 > x1 ? -1 : 1;
    if (x0 > x1) { std::swap(x0, x1); std::swap(y0, y1); }
    if (x1 < 0) { row[0].cover += sign*(y1 - y0); return; }
    const Wide stop = Wide(width) * sub;
    if (x0 >= stop) return;
    const Wide dx = x1 - x0;
    const Wide dy = y1 - y0;
    Wide x = x0, y = y0;
    if (x < 0) {
        y += delta(-x, dy, dx);
        row[0].cover += sign*(y - y0);
        x = 0;
    }
    const Wide end = std::min(x1, stop);
    int col = static_cast<int>(x >> 8);
    for (;;) {
        const Wide origin = Wide(col) * sub;
        const Wide right = std::min(end, origin + sub);
        const Wide next = right == x1 ? y1 : y0 + delta(right - x0, dy, dx);
        const Wide h = sign*(next - y);
        row[col].cover += h;
        row[col].area += (x + right - 2 * origin) * h;
        if (right == end) return;
        ++col;
        x = right;
        y = next;
    }
}

void edge(Cell* cells, int w, int h, Wide x0, Wide y0, Wide x1, Wide y1) {
    if (y0 == y1) return;
    const bool down = y0 < y1;
    if (!down) { std::swap(y0, y1); std::swap(x0, x1); }
    Wide y = std::max<Wide>(0, y0);
    const Wide stop = std::min<Wide>(Wide(h) * sub, y1);
    if (y >= stop || std::min(x0, x1) >= Wide(w)*sub) return;
    const Wide dy = y1-y0, dx = x1-x0;
    Wide x = x0 + delta(y-y0, dx, dy);
    int line = static_cast<int>(y >> 8);
    while (y < stop) {
        const Wide bottom = std::min(stop, Wide(line+1) * sub);
        const Wide next = x0 + delta(bottom-y0, dx, dy);
        Cell* row = cells + size_t(line)*w;
        if (down) horizontal(row, w, x, y, next, bottom);
        else horizontal(row, w, next, bottom, x, y);
        y = bottom;
        x = next;
        ++line;
    }
}

inline uint8_t alpha(Wide area, FillRule rule) {
    Wide coverage = std::abs(area >> 9);
    if (rule == FillRule::EvenOdd) {
        coverage &= 511;
        if (coverage > 256) coverage = 512 - coverage;
    }
    return static_cast<uint8_t>(std::min<Wide>(coverage, 255));
}
} // namespace

void areaCoverage(std::span<const std::vector<PointF>> contours, const Rect& area,
                  std::vector<uint8_t>& out, FillRule rule) {
    if (area.isEmpty()) { out.clear(); return; }
    const size_t pixels = size_t(area.w)*area.h;
    if (pixels > 64u * 1024 * 1024) throw std::length_error("coverage budget");
    out.resize(pixels);
    // Bound per-thread working storage for full-sheet masks.
    static thread_local std::vector<Cell> cells;
    const int block = std::max(1, 262144 / area.w);
    const Wide ox = Wide(area.x)*sub;
    for (int start = 0; start < area.h; start += block) {
        if (renderStopRequested()) return;
        const Wide oy = (Wide(area.y)+start)*sub;
        const int rows = std::min(block, area.h-start);
        NUI_PROFILE_SCOPE(cellTime, edges);
        cells.assign(size_t(area.w)*rows, Cell{});
        NUI_PROFILE_ADD(cells, cells.size());
#ifdef NUI_RASTER_PROFILE
        if (profile::enabled) profile::stats.scratchBytes = std::max<uint64_t>(
            profile::stats.scratchBytes,cells.capacity()*sizeof(Cell)+out.capacity());
#endif
        size_t visited = 0;
        for (const auto& path : contours) {
            if (path.size() < 3) continue;
            Wide x = fixed(path.back().x)-ox, y = fixed(path.back().y)-oy;
            for (const PointF point : path) {
                if ((visited++ & 255u) == 0 && renderStopRequested()) return;
                const Wide u = fixed(point.x)-ox, v = fixed(point.y)-oy;
                edge(cells.data(), area.w, rows, x, y, u, v);
                x = u;
                y = v;
            }
        }
        NUI_PROFILE_NEXT(cellTime, sweep);
        for (int y = 0; y < rows; ++y) {
            if (renderStopRequested()) return;
            const auto* row = cells.data()+size_t(y)*area.w;
            auto* dst = out.data()+size_t(start+y)*area.w;
            Wide cover = 0;
            for (int x = 0; x < area.w; ++x) {
                cover += row[x].cover;
                dst[x] = alpha(cover * (2*sub) - row[x].area, rule);
            }
        }
    }
}

void Rasterizer::fillBatch(Surface& s, const Contours& cs, const RasterBrush& brush,
                           const ClipMask* cm) const {
    const auto clip = s.safeClip();
    const bool analytic = engineConfig().rasterAlgorithm == RasterAlgorithm::AreaCoverage;
    static thread_local std::vector<uint8_t> coverage;
    for (size_t first=0, end=0; first<cs.size(); first=end+1) {
        if (renderStopRequested()) return;
        end=first;
        float l=1.e9f, t=l, r=-l, b=-t;
        while (end<cs.size() && !cs[end].empty()) {
            for (const auto& p:cs[end]) {
                l=std::min(l,p.x); t=std::min(t,p.y);
                r=std::max(r,p.x); b=std::max(b,p.y);
            }
            ++end;
        }
        if (end==first || r<=clip.x || b<=clip.y || l>=clip.right() || t>=clip.bottom()) continue;
        const int x=std::max(clip.x,int(std::floor(l))), y=std::max(clip.y,int(std::floor(t)));
        Rect a(x,y,std::min(clip.right(),int(std::ceil(r)))-x,
                  std::min(clip.bottom(),int(std::ceil(b)))-y);
        if (a.isEmpty()) continue;
        // Tiny strokes dominate CAD drawings at fit-to-page zoom. Keep the
        // same signed cell integration, avoiding a TLS resize and SIMD setup
        // for rows only one to four pixels wide.
        if (analytic && !cm && !brush.gamma && a.w<=4 && a.h<=4 && end==first+1 && NUI_PROFILE_TINY) {
            const auto& path=cs[first];
            if (path.size()<3) continue;
            NUI_PROFILE_SCOPE(tinyTime, edges);
            NUI_PROFILE_ADD(tinyPaths, 1);
            NUI_PROFILE_ADD(cells, a.w*a.h);
            Cell cells[16]{};
            const Wide ox=Wide(x)*sub, oy=Wide(y)*sub;
            Wide u=fixed(path.back().x)-ox, v=fixed(path.back().y)-oy;
            for (auto p:path) {
                const Wide nx=fixed(p.x)-ox, ny=fixed(p.y)-oy;
                edge(cells,a.w,a.h,u,v,nx,ny);
                u=nx;
                v=ny;
            }
            NUI_PROFILE_NEXT(tinyTime, tinyBlend);
            for (int j=0;j<a.h;++j) {
                if (renderStopRequested()) return;
                auto* dst=s.row(y+j)+x;
                Wide cover=0;
                for (int i=0;i<a.w;++i) {
                    const auto cell=cells[j*a.w+i];
                    cover+=cell.cover;
                    const auto value=alpha(cover*(2*sub)-cell.area,FillRule::NonZero);
                    if (value) dst[i]=blendPremultiplied(dst[i],brush.srgb,value);
                }
            }
        } else if (analytic) {
            areaCoverage(std::span(cs).subspan(first,end-first),a,coverage,FillRule::NonZero);
            blitCoverage(s,x,y,coverage.data(),a.w,a.h,a.w,brush,cm);
        } else {
            fill(s,Contours(cs.begin()+first,cs.begin()+end),a,brush,cm);
        }
    }
}
} // namespace nui

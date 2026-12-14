#include "nakedui/graphics/path.h"

#include <algorithm>
#include <cmath>

namespace nui {

void PathData::computeBounds(int pad) {
    if (pts.empty()) {
        bounds = Rect();
        return;
    }
    float minX = pts[0].x, maxX = pts[0].x, minY = pts[0].y, maxY = pts[0].y;
    for (const PointF& p : pts) {
        minX = std::min(minX, p.x);
        maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y);
        maxY = std::max(maxY, p.y);
    }
    const int l = static_cast<int>(std::floor(minX)) - pad;
    const int t = static_cast<int>(std::floor(minY)) - pad;
    const int r = static_cast<int>(std::ceil(maxX)) + pad;
    const int b = static_cast<int>(std::ceil(maxY)) + pad;
    bounds = Rect::fromLTRB(l, t, r, b);
}

void PathData::translate(float dx, float dy) {
    for (PointF& p : pts) {
        p.x += dx;
        p.y += dy;
    }
    bounds = bounds.translated(static_cast<int>(std::lround(dx)), static_cast<int>(std::lround(dy)));
}

} // namespace nui
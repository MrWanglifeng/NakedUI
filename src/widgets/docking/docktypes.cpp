#include "nakedui/widgets/docktypes.h"

#include "dockpaint.h"
#include "nakedui/widgets/dockarea.h"
#include "nakedui/widgets/dockmanager.h"

#include <algorithm>

namespace nui {

const DockStyle& detail::dockStyleOf(const Widget& w) {
    // 往上找 DockManager 或 DockArea：停靠体系里所有部件的祖先链上一定有一个。
    // 浮窗里的面板祖先链上不会经过 DockManager（那是独立的顶层窗口），
    // 但一定经过那块浮出的 DockArea —— 它自己记着 manager，照样取到同一份 Style。
    for (const Widget* p = &w; p; p = p->parent()) {
        if (const auto* m = dynamic_cast<const DockManager*>(p)) return m->dockStyle();
        if (const auto* a = dynamic_cast<const DockArea*>(p)) {
            if (DockManager* am = a->manager()) return am->dockStyle();
        }
    }
    // 独立使用的 DockArea / 自助拼的容器：按主题现算，缓存到一个 thread_local 里保证引用有效
    static thread_local DockStyle cached;
    cached = resolveDock(w.theme());
    return cached;
}

Rect DockCells::forSide(DockSide s) const {
    switch (s) {
    case DockSide::Left:
        return left;
    case DockSide::Right:
        return right;
    case DockSide::Top:
        return top;
    case DockSide::Bottom:
        return bottom;
    case DockSide::Center:
        return center;
    case DockSide::None:
        break;
    }
    return Rect();
}

int dockDropMetric(int fontHeightPx, const Rect& host) {
    int metric = std::max(40, fontHeightPx * 3);
    const int limit = std::min(host.w, host.h) / 3;
    if (limit > 0) metric = std::min(metric, limit);
    return std::max(20, metric);
}

DockCells dockAreaCrossCells(const Rect& host, int metric) {
    DockCells out;
    const Point c(host.x + host.w / 2, host.y + host.h / 2);
    const int m = std::max(1, metric);
    out.center = Rect(c.x - m / 2, c.y - m / 2, m, m);
    out.left = Rect(out.center.x - m, out.center.y, m, m);
    out.right = Rect(out.center.x + m, out.center.y, m, m);
    out.top = Rect(out.center.x, out.center.y - m, m, m);
    out.bottom = Rect(out.center.x, out.center.y + m, m, m);
    return out;
}

DockCells dockContainerCrossCells(const Rect& host, int metric) {
    DockCells out;
    const int w = host.w;
    const int h = host.h;
    const int m = std::max(1, std::min(metric, std::min(w, h)));
    out.left = Rect(host.x, host.y, m, h);
    out.right = Rect(host.x + w - m, host.y, m, h);
    out.top = Rect(host.x, host.y, w, m);
    out.bottom = Rect(host.x, host.y + h - m, w, m);
    out.center = Rect(host.x + w / 2 - m / 2, host.y + h / 2 - m / 2, m, m);
    return out;
}

DockSide dockCellHit(const DockCells& cells, const Point& pos, DockSides allowed) {
    struct Entry {
        const Rect* r;
        DockSide side;
    };
    // 顺序与 PipeUI 一致：左右上下，中央最后（四角重叠时先按顺序吃到）
    const Entry order[5] = {
        {&cells.left, DockSide::Left},
        {&cells.right, DockSide::Right},
        {&cells.top, DockSide::Top},
        {&cells.bottom, DockSide::Bottom},
        {&cells.center, DockSide::Center},
    };
    for (const Entry& e : order) {
        if (!dockSideAllowed(e.side, allowed)) continue;
        if (e.r->isEmpty()) continue;
        if (e.r->contains(pos)) return e.side;
    }
    return DockSide::None;
}

Rect dockOccupancyRect(const Rect& host, DockSide side, bool containerLevel) {
    if (host.isEmpty()) return Rect();
    const int factor = containerLevel ? 3 : 2;
    const int partW = std::max(1, host.w / factor);
    const int partH = std::max(1, host.h / factor);
    Rect r = host;
    switch (side) {
    case DockSide::Left:
        r.w = partW;
        break;
    case DockSide::Right:
        r.x = host.x + host.w - partW;
        r.w = partW;
        break;
    case DockSide::Top:
        r.h = partH;
        break;
    case DockSide::Bottom:
        r.y = host.y + host.h - partH;
        r.h = partH;
        break;
    case DockSide::Center:
        break;
    case DockSide::None:
        return Rect();
    }
    return r;
}

}  // namespace nui
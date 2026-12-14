// NakedUI - 浮层定位
#include "nakedui/core/placement.h"

namespace nui {

namespace {

int clampInt(int v, int lo, int hi) {
    if (hi < lo) return lo;  // 浮层比可用空间还大：贴住起始边，至少左边/上边可见
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

} // namespace

PlacementResult placeOverlay(const Rect& anchor, const Size& size, const Size& client, Placement pref, int gap,
                             int margin) {
    PlacementResult r;
    if (size.isEmpty()) return r;

    const bool alongX = (pref == Placement::Left || pref == Placement::Right);

    if (!alongX) {
        // ---- 垂直方向：默认放锚点下方，空间不足翻到上方 ----
        bool below = true;
        if (pref == Placement::Above) {
            below = false;
        } else if (pref == Placement::Auto) {
            const int spaceBelow = client.h - anchor.bottom() - gap - margin;
            const int spaceAbove = anchor.y - gap - margin;
            below = (spaceBelow >= size.h) || (spaceBelow >= spaceAbove);
        }

        int y = below ? anchor.bottom() + gap : anchor.y - gap - size.h;
        if (below && y + size.h > client.h - margin) {
            const int up = anchor.y - gap - size.h;
            if (up >= margin) {
                y = up;
                below = false;
                r.flipped = true;
            }
        } else if (!below && y < margin) {
            const int down = anchor.bottom() + gap;
            if (down + size.h <= client.h - margin) {
                y = down;
                below = true;
                r.flipped = true;
            }
        }
        const int cy = clampInt(y, margin, client.h - size.h - margin);
        if (cy != y) r.clamped = true;

        // ---- 次轴：先对齐锚点左边，右边放不下就右对齐，再夹紧 ----
        int x = anchor.x;
        if (x + size.w > client.w - margin) x = anchor.right() - size.w;
        const int cx = clampInt(x, margin, client.w - size.w - margin);
        if (cx != x) r.clamped = true;

        r.pos = Point(cx, cy);
        return r;
    }

    // ---- 水平方向：子菜单用法，默认放锚点右侧，空间不足翻到左侧 ----
    bool right = (pref == Placement::Right);
    int x = right ? anchor.right() + gap : anchor.x - gap - size.w;
    if (right && x + size.w > client.w - margin) {
        const int left = anchor.x - gap - size.w;
        if (left >= margin) {
            x = left;
            r.flipped = true;
        }
    } else if (!right && x < margin) {
        const int rx = anchor.right() + gap;
        if (rx + size.w <= client.w - margin) {
            x = rx;
            r.flipped = true;
        }
    }
    const int cx = clampInt(x, margin, client.w - size.w - margin);
    if (cx != x) r.clamped = true;

    // 次轴顶对齐锚点，放不下就贴底
    int y = anchor.y;
    if (y + size.h > client.h - margin) y = anchor.bottom() - size.h;
    const int cy = clampInt(y, margin, client.h - size.h - margin);
    if (cy != y) r.clamped = true;

    r.pos = Point(cx, cy);
    return r;
}

} // namespace nui
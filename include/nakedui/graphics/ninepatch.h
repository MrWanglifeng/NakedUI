// NakedUI - 九宫格（nine-patch）切片
//
// 只有一个职责：把"源图矩形 + 四边固定宽度 + 目标矩形"算成 3×3 的九块边界。
// Canvas 默认实现、渲染端、以及测试都从这里取几何，避免三处各写一遍取整规则
// 然后画出三条不一样的接缝。
#pragma once

#include "nakedui/graphics/geometry.h"

#include <algorithm>

namespace nui {

// srcX/dstX/sy 各 4 个边界 → 相邻两个下标就是一块，天然 3×3。
struct NinePatchSlices {
    int sx[4] = {0, 0, 0, 0};
    int sy[4] = {0, 0, 0, 0};
    int dx[4] = {0, 0, 0, 0};
    int dy[4] = {0, 0, 0, 0};

    // 九块里只要有一块是非空的就算有效
    bool any() const {
        for (int i = 0; i < 3; ++i) {
            if (dx[i + 1] <= dx[i]) continue;
            for (int j = 0; j < 3; ++j) {
                if (dy[j + 1] > dy[j] && sx[i + 1] > sx[i] && sy[j + 1] > sy[j]) return true;
            }
        }
        return false;
    }
};

// insets 是**目标侧设备像素**的固定边宽：角块按原尺寸画、边块单轴拉伸、中心双轴拉伸。
// 这是九宫格的语义 —— 边框粗细不随控件尺寸变化。
//
// 两条钳制必须有：
//   * 源侧边宽不能超过源图（否则源矩形反了）；
//   * 目标侧边宽不能超过目标一半（否则中间那块宽度为负，会画出反向拉伸的脏边）。
inline NinePatchSlices splitNinePatch(const Rect& src, const Margins& insets, const Rect& dst) {
    NinePatchSlices r;
    const int l = std::min(std::max(insets.left, 0), src.w);
    const int t = std::min(std::max(insets.top, 0), src.h);
    const int rr = std::min(std::max(insets.right, 0), src.w - l);
    const int bb = std::min(std::max(insets.bottom, 0), src.h - t);

    const int dl = std::min(l, std::max(dst.w, 0) / 2);
    const int dr = std::min(rr, std::max(dst.w, 0) - dl);
    const int dt = std::min(t, std::max(dst.h, 0) / 2);
    const int db = std::min(bb, std::max(dst.h, 0) - dt);

    r.sx[0] = src.x;
    r.sx[1] = src.x + l;
    r.sx[2] = src.right() - rr;
    r.sx[3] = src.right();

    r.sy[0] = src.y;
    r.sy[1] = src.y + t;
    r.sy[2] = src.bottom() - bb;
    r.sy[3] = src.bottom();

    r.dx[0] = dst.x;
    r.dx[1] = dst.x + dl;
    r.dx[2] = dst.right() - dr;
    r.dx[3] = dst.right();

    r.dy[0] = dst.y;
    r.dy[1] = dst.y + dt;
    r.dy[2] = dst.bottom() - db;
    r.dy[3] = dst.bottom();
    return r;
}

} // namespace nui

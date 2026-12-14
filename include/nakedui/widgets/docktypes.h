// NakedUI - 停靠区公共类型（Dock 模块第一部分）
//
// 语义照 PipeUI 的 dock 模块，去掉 Qt 依赖后落在 NakedUI 的坐标系上：
//   - 方位是四边 + 中央五档，落点判定用同一套"十字五格"（ADS 的做法）。
//   - 每个 DockWidget 可以带一组能力位（可关/可移/可浮/可自动隐藏）和一组
//     允许停靠的方位，两者都是位掩码，含义与 PipeUI 的 DockWidgetFeature /
//     DockWidgetAreas 一一对应。
//   - 布局持久化不引 JSON：用等价的定长前缀序列（保存的顺序就是树的先序），
//     字段语义与 PipeUI 的 saveLayout/restoreLayout 完全一致。
#pragma once

#include "nakedui/graphics/geometry.h"

#include <string>
#include <vector>

namespace nui {

class DockArea;
class DockContainer;
class DockManager;
class DockWidget;
class Splitter;

// 停靠方位。Center 不切新区域，而是并成同一组页签。
enum class DockSide {
    None,
    Left,
    Right,
    Top,
    Bottom,
    Center,
};

// 允许停靠的方位集合（位掩码，对应 DockWidgetAreas）
using DockSides = unsigned;
constexpr DockSides DockSidesNone = 0u;
constexpr DockSides DockSidesLeft = 1u << 0;
constexpr DockSides DockSidesRight = 1u << 1;
constexpr DockSides DockSidesTop = 1u << 2;
constexpr DockSides DockSidesBottom = 1u << 3;
constexpr DockSides DockSidesCenter = 1u << 4;
constexpr DockSides DockSidesAll =
    DockSidesLeft | DockSidesRight | DockSidesTop | DockSidesBottom | DockSidesCenter;
// 四边（不含"并页签"）
constexpr DockSides DockSidesEdges = DockSidesLeft | DockSidesRight | DockSidesTop | DockSidesBottom;

inline DockSides dockSideMask(DockSide s) {
    switch (s) {
    case DockSide::Left:
        return DockSidesLeft;
    case DockSide::Right:
        return DockSidesRight;
    case DockSide::Top:
        return DockSidesTop;
    case DockSide::Bottom:
        return DockSidesBottom;
    case DockSide::Center:
        return DockSidesCenter;
    case DockSide::None:
        break;
    }
    return DockSidesNone;
}

inline bool dockSideAllowed(DockSide s, DockSides allowed) {
    if (s == DockSide::None) return false;
    return (allowed & dockSideMask(s)) != 0;
}

inline bool isHorizontalSide(DockSide s) { return s == DockSide::Left || s == DockSide::Right; }
inline bool isLeadingSide(DockSide s) { return s == DockSide::Left || s == DockSide::Top; }

// 面板能力位（对应 DockWidgetFeature）
enum class DockFeature {
    None = 0,
    Closable = 1 << 0,     // 标题带上有"关闭"键
    Movable = 1 << 1,      // 可以拖走换位置
    Floatable = 1 << 2,    // 可以拖成独立窗口 / 双击标题带浮出
    AutoHideable = 1 << 3, // 可以收进侧边条（自动隐藏）
};
using DockFeatures = unsigned;

inline DockFeatures operator|(DockFeature a, DockFeature b) {
    return static_cast<DockFeatures>(a) | static_cast<DockFeatures>(b);
}
inline DockFeatures operator|(DockFeatures a, DockFeature b) { return a | static_cast<DockFeatures>(b); }
inline DockFeatures operator&(DockFeatures a, DockFeature b) { return a & static_cast<DockFeatures>(b); }
inline DockFeatures operator~(DockFeature f) { return ~static_cast<DockFeatures>(f); }
inline bool hasDockFeature(DockFeatures set, DockFeature f) {
    return (set & static_cast<DockFeatures>(f)) != 0;
}

// 一次拖放算出来的落点。
struct DockDropTarget {
    DockArea* area = nullptr;   // 落点所在区域；容器级落点（贴容器边新建）为 nullptr
    DockSide side = DockSide::None;
    Rect cell;                  // 高亮的格子（容器/区域坐标，本模块内统一用容器坐标）
    int tabIndex = -1;          // >=0：插到该页签之前（只对 side==Center 且压在页签上有效）
    bool valid() const { return side != DockSide::None; }
};

// 区域被摘下时的原位，用于浮窗停回、自动隐藏收回。
struct DockAreaPlacement {
    Splitter* splitter = nullptr;
    int index = -1;
    std::vector<int> sizes;
    bool valid() const { return splitter != nullptr; }
};

// ---------------------------------------------------------------- 十字五格
// 与 PipeUI 的 DropIndicator 同一套几何：
//   区域级：以区域中心为心，边长 metric 的方阵 + 上下左右各推一格（共 5 格）；
//   容器级：四条边各一条 metric 厚的带（互相在角上重叠），加中心一枚方阵。
struct DockCells {
    Rect left;
    Rect right;
    Rect top;
    Rect bottom;
    Rect center;
    Rect forSide(DockSide s) const;
};

// 落点格子的边长：字高 x3，40 起，且不超过宿主短边的 1/3（最小 20）
int dockDropMetric(int fontHeightPx, const Rect& host);
DockCells dockAreaCrossCells(const Rect& host, int metric);
DockCells dockContainerCrossCells(const Rect& host, int metric);
// 按掩码命中（不放行的格子等于不存在，指针会顺势落到相邻格）
DockSide dockCellHit(const DockCells& cells, const Point& pos, DockSides allowed);
// 落下去以后新区域占的那块矩形（画预览用；容器级取 1/3，区域级取 1/2）
Rect dockOccupancyRect(const Rect& host, DockSide side, bool containerLevel);

// 树节点类型（持久化用）
enum class DockAutoHideLabelMode { IconAndText, TextOnly, IconOnly };
enum class DockAutoHideTabOrientation { FollowSide, Horizontal, Vertical };
enum class DockAutoHideTabMode { AreaTabs, DockTabs };

enum class DockNodeType { None, Area, Split };

}  // namespace nui
// NakedUI - 浮层定位（翻转 + 夹紧）
#pragma once

#include "nakedui/graphics/geometry.h"

namespace nui {

// 首选方向。Auto 表示垂直方向（菜单主用），根据上下可用空间自动决定。
enum class Placement {
    Below,
    Above,
    Right,
    Left,
    Auto,
};

struct PlacementResult {
    Point pos;              // 浮层左上角（客户区坐标）
    bool flipped = false;   // 与首选方向相反（翻到了另一边）
    bool clamped = false;   // 翻转仍放不下，被夹进客户区
};

// anchor: 锚点矩形（客户区坐标）；size: 浮层尺寸；client: 客户区尺寸。
// gap: 浮层与锚点的间距；margin: 与客户区边缘保留的最小距离。
// 规则：首选方向放不下就翻到反方向；反方向也放不下就夹紧（此时会盖住锚点，
// 这是"窗口太小"时唯一能保证整块可见的做法）；次轴优先对齐锚点左/上边，
// 越界则贴另一边。
PlacementResult placeOverlay(const Rect& anchor, const Size& size, const Size& client,
                             Placement pref = Placement::Auto, int gap = 4, int margin = 8);

} // namespace nui
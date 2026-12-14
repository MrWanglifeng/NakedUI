// 取色系内部共用的小视觉（不进公共头：只有 colorpicker_*.cpp 用）
#pragma once

#include "nakedui/graphics/canvas.h"
#include "nakedui/core/color.h"

namespace nui {
namespace detail {

// 棋盘格：表示"这里是透明的"。两个灰是固定的 —— 跟随主题会让浅色主题的格子几乎看不出差别，
// 而棋盘格的语义是"透明"，不是"背景色"，用中性灰两张最稳。
inline Color checkerA() { return Color::fromHex(0x8E949C); }
inline Color checkerB() { return Color::fromHex(0xB9BEC6); }

inline void paintChecker(Canvas& c, const Rect& r, int cellPx) {
    if (r.w <= 0 || r.h <= 0) return;
    const int cell = cellPx <= 0 ? 4 : cellPx;
    // 只铺满矩形，最后一块按剩余宽度裁（避免画到外面去）
    for (int y = r.y, row = 0; y < r.bottom(); y += cell, ++row) {
        const int h = (y + cell > r.bottom()) ? r.bottom() - y : cell;
        for (int x = r.x, col = 0; x < r.right(); x += cell, ++col) {
            const int w = (x + cell > r.right()) ? r.right() - x : cell;
            c.fillRect(Rect(x, y, w, h), ((row + col) & 1) ? checkerB() : checkerA());
        }
    }
}

// 取色器的圆形/条形指示器：白圈 + 深色描边，压在任意底的色板上都看得见
inline void paintRingMarker(Canvas& c, const Point& center, int radius, const Color& ring, const Color& outline) {
    const Rect box(center.x - radius, center.y - radius, radius * 2, radius * 2);
    c.strokeEllipse(box, outline, 1);
    c.strokeEllipse(Rect(box.x + 1, box.y + 1, box.w - 2, box.h - 2), ring, 1);
}

inline void paintBarMarker(Canvas& c, const Rect& bar, int x, const Color& ring, const Color& outline) {
    const int w = 6;
    const Rect r(x - w / 2, bar.y - 2, w, bar.h + 4);
    c.fillRoundRect(Rect(r.x + 1, r.y + 1, r.w - 2, r.h - 2), 2, ring);
    c.strokeRoundRect(r, 3, outline, 1);
}

} // namespace detail
} // namespace nui

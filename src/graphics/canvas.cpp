#include "nakedui/graphics/canvas.h"

#include "nakedui/graphics/ninepatch.h"

#include <cmath>

namespace nui {

// 默认实现：老老实实画 9 张。子类（DisplayListCanvas）会重写成单条指令，
// 这里是"任何 Canvas 实现都不会缺能力"的兜底，也是九宫格几何的参照实现。
void Canvas::drawNinePatch(const ImageRef& img, const Rect& src, const Margins& insets, const Rect& dst,
                           float alpha, ImageQuality quality) {
    if (!img || img->empty() || dst.isEmpty()) return;
    const Rect s = src.isEmpty() ? Rect(0, 0, img->width, img->height) : src;
    const NinePatchSlices p = splitNinePatch(s, insets, dst);
    for (int i = 0; i < 3; ++i) {
        const int sw = p.sx[i + 1] - p.sx[i];
        const int dw = p.dx[i + 1] - p.dx[i];
        if (sw <= 0 || dw <= 0) continue;
        for (int j = 0; j < 3; ++j) {
            const int sh = p.sy[j + 1] - p.sy[j];
            const int dh = p.dy[j + 1] - p.dy[j];
            if (sh <= 0 || dh <= 0) continue;
            drawImage(img, Rect(p.sx[i], p.sy[j], sw, sh), Rect(p.dx[i], p.dy[j], dw, dh), alpha, quality);
        }
    }
}

} // namespace nui

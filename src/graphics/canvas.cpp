#include "nakedui/graphics/canvas.h"

#include "nakedui/graphics/ninepatch.h"

#include <algorithm>
#include <cmath>

namespace nui {

FontSpec resolveTextSpanFont(const FontSpec& spanFont, const FontSpec& baseFont) {
    // "全默认"= 调用方只关心颜色：整份继承画布字体（含 bold/italic/axes，一个字都不丢）
    const bool blank = spanFont.family.empty() && spanFont.pointSize <= 0 && !spanFont.bold &&
                       !spanFont.italic && spanFont.axes.empty() && spanFont.features.empty() &&
                       spanFont.disabledFeatures.empty() && spanFont.script.empty() &&
                       spanFont.language.empty();
    if (blank) return baseFont;
    FontSpec f = spanFont;
    if (f.family.empty()) f.family = baseFont.family;
    if (f.pointSize <= 0) f.pointSize = baseFont.pointSize;
    return f;
}

// 富文本默认实现：退化成"逐片段 drawText + 手工推进 x"。
// 单行、片段同字号的场景下这就是正确结果；一旦要跨片段换行或混字号基线对齐，
// 必须由后端覆盖（DisplayListCanvas 走真排版）。
void Canvas::drawRichText(const Rect& r, const std::vector<TextSpan>& spans, int flags) {
    const FontSpec base = font();
    int x = r.x;
    for (const TextSpan& s : spans) {
        if (s.text.empty()) continue;
        setFont(resolveTextSpanFont(s.font, base));
        const Size m = measureText(s.text, -1, 0);
        const int w = r.right() - x;
        if (w > 0) {
            // 换行标志在这里没有意义（默认实现不会重排），去掉它免得把字挤成竖条
            drawText(Rect(x, r.y, w, r.h), s.text, s.color, flags & ~TextWordWrap);
        }
        x += m.w;
    }
    setFont(base);
}

// 默认实现：宽取和、高取最大（单行口径，与上面的默认 drawRichText 一致）。
Size Canvas::measureRichText(const std::vector<TextSpan>& spans, int maxWidth, int flags) {
    (void)maxWidth;
    (void)flags;
    const FontSpec base = font();
    Size out(0, 0);
    for (const TextSpan& s : spans) {
        if (s.text.empty()) continue;
        setFont(resolveTextSpanFont(s.font, base));
        const Size m = measureText(s.text, -1, 0);
        out.w += m.w;
        out.h = std::max(out.h, m.h);
    }
    setFont(base);
    return out;
}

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

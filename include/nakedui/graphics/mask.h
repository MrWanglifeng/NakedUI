// NakedUI - 软遮罩规格（S5）：一层 8 位覆盖率，由渐变或图像的 alpha 生成。
//
// 为什么单独一个头：`Canvas` 要在公开 API 里用它，`DisplayList` 要在指令里存它，
// 而这两个头互相不认识对方。放这里两边都能引入，不用把 canvas.h 拽进指令层。
#pragma once

#include "brush.h"
#include "geometry.h"
#include "image.h"
#include <memory>

namespace nui {

// 遮罩语义（与 CSS mask / SVG mask 的 alpha 语义一致）：
//   覆盖率 = 该点遮罩的 alpha；渐变取 stop 颜色的 alpha（0 全透、255 全留）；
//   图像取其预乘 BGRA 的 alpha 通道（按 src→rect 双线性缩放）。
// 与裁剪（clipRoundRect / clipPath）的区别：裁剪是硬边界、只乘 0 或 255，
// 遮罩是软边界、逐像素可以任意值 —— 所以它不能进"只按几何缓存"的键里。
struct MaskSpec {
    Rect rect;               // 设备像素：遮罩覆盖的矩形（也是遮罩位图的范围）
    Brush brush;             // 渐变遮罩（kind != Solid）
    ImageRef image;          // 图像遮罩
    Rect src;                // 图像遮罩的源矩形（图片像素坐标）
    bool isImage = false;
    // Immutable ancestor chain.  A nested mask captures the previous state;
    // commands can therefore retain the complete mask intersection safely.
    std::shared_ptr<const MaskSpec> parent;

    // ImageRef 就是 shared_ptr<const ImageData>，判空和取数据都直接走指针
    bool valid() const { return !rect.isEmpty() && (isImage ? static_cast<bool>(image) : brush.isGradient()); }
    bool sameAs(const MaskSpec& o) const {
        if (isImage != o.isImage || !(rect == o.rect)) return false;
        if (isImage) {
            if (image.get() != o.image.get() || !(src == o.src)) return false;
            if (!image) return true;
            if (image->width != o.image->width || image->height != o.image->height) return false;
        } else if (!(brush == o.brush)) {
            return false;
        }
        if (parent.get() == o.parent.get()) return true;
        if (!parent || !o.parent) return false;
        return parent->sameAs(*o.parent);
    }
};

} // namespace nui

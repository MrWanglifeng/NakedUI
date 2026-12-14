// NakedUI - 图片控件（含九宫格）
//
// 默认口径：位图不参与 DPI 缩放，1 图片像素 = 1 设备像素。这是刻意的——页面位图、
// 截图这类"一个像素就是一个像素"的图，放大必然变糊，想要清晰的 4K 素材就得提供 4K 图。
// 需要跟 DPI 走的 UI 资产（九宫格皮肤、装饰图、2x 图标底图）显式设 setPixelRatio(密度)，
// 那时绘制尺寸 = 图像尺寸 × scaleFactor / 密度，并按目标大小自动选 Box/CatmullRom 采样。
#pragma once

#include "nakedui/graphics/image.h"
#include "nakedui/core/widget.h"

namespace nui {

enum class ImageFit {
    Original,   // 原像素尺寸居中（超出控件就裁剪）
    Stretch,    // 双向拉伸到整个控件（不保比例，会变形）
    Contain,    // 保比例装进控件（留空）
    Cover,      // 保比例铺满控件（超出部分裁剪）
    NinePatch,  // 九宫格：四个角保持原尺寸，四边单向拉伸，中心双向拉伸
};

class Image : public Widget {
public:
    explicit Image(ImageRef img = nullptr, Widget* parent = nullptr);

    void setImage(ImageRef img);
    const ImageRef& image() const { return img_; }

    void setFit(ImageFit fit);
    ImageFit fit() const { return fit_; }

    // 九宫格边宽（源图像素）。设了才会在 NinePatch 下生效；四边可不等宽。
    void setNinePatch(int left, int top, int right, int bottom);
    void ninePatch(int& left, int& top, int& right, int& bottom) const {
        left = patch_[0];
        top = patch_[1];
        right = patch_[2];
        bottom = patch_[3];
    }

    // 双线性（true，默认）/ 最近邻（false，像素画、放大看细节）
    void setSmooth(bool on);

    // 采样档位。默认是"自动"：缩小用 Box（面积平均，不出摩尔纹），
    // 放大用 CatmullRom（比双线性锐、振铃受控），同尺寸走精确路径。
    // 显式设了就按设的来（像素画要 Nearest 时用它，比 setSmooth(false) 更明确）。
    void setQuality(ImageQuality q);
    ImageQuality quality() const { return quality_; }
    bool isQualityAuto() const { return autoQuality_; }

    // 像素比（资源密度）：0 = 物理像素 1:1（默认，页面位图/截图这类"一个像素就是一个像素"的图）；
    // >0 = 这张图是几倍图（2x 资产写 2），绘制尺寸随 DPI 走：设备尺寸 = 图像尺寸 × scaleFactor / 密度。
    // 九宫格的四边宽也跟着按这个比例折算成设备像素，否则高 DPI 下边框会被画细。
    void setPixelRatio(float ratio);
    float pixelRatio() const { return pixelRatio_; }

    // 没有图片时画什么：底色 + 边框，避免空控件看起来像布局 bug
    void setPlaceholder(const Color& bg, const Color& border);

    Size sizeHint() const override;
    Size minimumSizeHint() const override { return Size(0, 0); }
    void paint(Canvas& c) override;

private:
    void paintNinePatch(Canvas& c, const Rect& r);
    // 图像在设备上的固有尺寸（受 pixelRatio 与控件缩放影响）
    Size intrinsicSize() const;
    ImageQuality effectiveQuality(int sw, int sh, int dw, int dh) const;

    ImageRef img_;
    ImageFit fit_ = ImageFit::Contain;
    int patch_[4] = {0, 0, 0, 0};
    ImageQuality quality_ = ImageQuality::Bilinear;
    bool autoQuality_ = true;
    float pixelRatio_ = 0.f;
    Color placeholderBg_ = Color(0, 0, 0, 0);
    Color placeholderBorder_ = Color(0, 0, 0, 0);
};

} // namespace nui
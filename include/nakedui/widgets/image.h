// NakedUI - 图片控件（含九宫格）
//
// 位图不参与 DPI 缩放：1 图片像素 = 1 设备像素。这是刻意的——位图放大必然变糊，
// 想要清晰的 4K 素材就得提供 4K 图；九宫格则让"按钮皮肤/气泡框"这类图既不糊也不失真。
#pragma once

#include "nakedui/image.h"
#include "nakedui/widget.h"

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

    // 没有图片时画什么：底色 + 边框，避免空控件看起来像布局 bug
    void setPlaceholder(const Color& bg, const Color& border);

    Size sizeHint() const override;
    Size minimumSizeHint() const override { return Size(0, 0); }
    void paint(Canvas& c) override;

private:
    void paintNinePatch(Canvas& c, const Rect& r);

    ImageRef img_;
    ImageFit fit_ = ImageFit::Contain;
    int patch_[4] = {0, 0, 0, 0};
    bool smooth_ = true;
    Color placeholderBg_ = Color(0, 0, 0, 0);
    Color placeholderBorder_ = Color(0, 0, 0, 0);
};

} // namespace nui
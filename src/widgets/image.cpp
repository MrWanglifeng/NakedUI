#include "nakedui/widgets/image.h"
#include "nakedui/visual.h"

#include <algorithm>

namespace nui {

Image::Image(ImageRef img, Widget* parent) : Widget(parent), img_(std::move(img)) {
    setCursor(CursorShape::Arrow);
}

void Image::setImage(ImageRef img) {
    img_ = std::move(img);
    updateGeometry();
    update();
}

void Image::setFit(ImageFit fit) {
    if (fit_ == fit) return;
    fit_ = fit;
    update();
}

void Image::setNinePatch(int left, int top, int right, int bottom) {
    patch_[0] = std::max(0, left);
    patch_[1] = std::max(0, top);
    patch_[2] = std::max(0, right);
    patch_[3] = std::max(0, bottom);
    if (fit_ != ImageFit::NinePatch) fit_ = ImageFit::NinePatch;
    update();
}

void Image::setSmooth(bool on) {
    if (smooth_ == on) return;
    smooth_ = on;
    update();
}

void Image::setPlaceholder(const Color& bg, const Color& border) {
    placeholderBg_ = bg;
    placeholderBorder_ = border;
    update();
}

Size Image::sizeHint() const {
    // 用户给了尺寸就按用户的（见 Widget::hasExplicitSize 的注释）
    if (hasExplicitSize()) return explicitSize();
    if (img_ && !img_->empty()) return Size(img_->width, img_->height);
    return Size(dp(64), dp(64));
}

void Image::paintNinePatch(Canvas& c, const Rect& r) {
    const int iw = img_->width;
    const int ih = img_->height;

    int l = std::min(patch_[0], iw);
    int t = std::min(patch_[1], ih);
    int rr = std::min(patch_[2], iw - l);
    int bb = std::min(patch_[3], ih - t);

    // 目标侧的边宽不能超过目标尺寸的一半，否则中间那块会变成负数
    const int dl = std::min(l, r.w / 2);
    const int dr = std::min(rr, r.w - dl);
    const int dt = std::min(t, r.h / 2);
    const int db = std::min(bb, r.h - dt);

    const int srcX[4] = {0, l, iw - rr, iw};
    const int dstX[4] = {r.x, r.x + dl, r.right() - dr, r.right()};
    const int srcY[4] = {0, t, ih - bb, ih};
    const int dstY[4] = {r.y, r.y + dt, r.bottom() - db, r.bottom()};

    for (int i = 0; i < 3; ++i) {
        const int sw = srcX[i + 1] - srcX[i];
        const int dw = dstX[i + 1] - dstX[i];
        if (sw <= 0 || dw <= 0) continue;
        for (int j = 0; j < 3; ++j) {
            const int sh = srcY[j + 1] - srcY[j];
            const int dh = dstY[j + 1] - dstY[j];
            if (sh <= 0 || dh <= 0) continue;
            c.drawImage(img_, Rect(srcX[i], srcY[j], sw, sh), Rect(dstX[i], dstY[j], dw, dh), 1.f, smooth_);
        }
    }
}

void Image::paint(Canvas& c) {
    const Rect r = rect();
    if (r.isEmpty()) return;

    if (!img_ || img_->empty()) {
        if (placeholderBg_.a > 0) c.fillRect(r, placeholderBg_);
        if (placeholderBorder_.a > 0) c.strokeRect(r, placeholderBorder_, visualStroke(c, 1));
        return;
    }

    if (fit_ == ImageFit::NinePatch) {
        paintNinePatch(c, r);
        return;
    }

    const int iw = img_->width;
    const int ih = img_->height;
    const Rect full(0, 0, iw, ih);

    Rect dst;
    Rect src = full;
    switch (fit_) {
    case ImageFit::Original:
        dst = Rect(r.x + (r.w - iw) / 2, r.y + (r.h - ih) / 2, iw, ih);
        c.save();
        c.clipRect(r);  // 原尺寸超出控件时裁剪，不许画到邻居身上
        c.drawImage(img_, src, dst, 1.f, smooth_);
        c.restore();
        return;

    case ImageFit::Stretch:
        dst = r;
        break;

    case ImageFit::Contain: {
        const float s = std::min(static_cast<float>(r.w) / static_cast<float>(iw),
                                 static_cast<float>(r.h) / static_cast<float>(ih));
        const int w = std::max(1, static_cast<int>(iw * s + 0.5f));
        const int h = std::max(1, static_cast<int>(ih * s + 0.5f));
        dst = Rect(r.x + (r.w - w) / 2, r.y + (r.h - h) / 2, w, h);
        break;
    }

    case ImageFit::Cover: {
        // 铺满：先按较大的比例放大，再让源矩形"反向裁剪"以保持居中
        const float s = std::max(static_cast<float>(r.w) / static_cast<float>(iw),
                                 static_cast<float>(r.h) / static_cast<float>(ih));
        const int w = std::max(1, static_cast<int>(iw * s + 0.5f));
        const int h = std::max(1, static_cast<int>(ih * s + 0.5f));
        dst = Rect(r.x + (r.w - w) / 2, r.y + (r.h - h) / 2, w, h);
        c.save();
        c.clipRect(r);
        c.drawImage(img_, src, dst, 1.f, smooth_);
        c.restore();
        return;
    }

    case ImageFit::NinePatch:
        return;
    }

    c.drawImage(img_, src, dst, 1.f, smooth_);
}

} // namespace nui
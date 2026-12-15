#include "nakedui/graphics/mask8.h"
#include "nakedui/graphics/canvas.h"

#include <algorithm>
#include <stdexcept>

namespace nui {

namespace {
uint32_t scaled(uint32_t p, unsigned a) {
    const auto channel=[=](int shift) { return ((((p>>shift)&255u)*a+127u)/255u)<<shift; };
    return channel(0)|channel(8)|channel(16)|channel(24);
}
}

void Canvas::beginMask(const Mask8& alpha, const Rect& src, const Rect& dst) {
    if (!alpha.valid()) throw std::invalid_argument("invalid alpha mask");
    auto image=std::make_shared<ImageData>();
    image->width=alpha.width;
    image->height=alpha.height;
    image->pixels.resize(alpha.pixels.size());
    std::transform(alpha.pixels.begin(),alpha.pixels.end(),image->pixels.begin(),
                   [](uint8_t a){return uint32_t(a)<<24;});
    beginMask(image,src,dst);
}

void multiplyAlpha(Surface& dst, Rect area, uint8_t opacity) {
    if (dst.isEmpty() || opacity==255) return;
    area=area.intersected(dst.safeClip());
    for (int y=area.y;y<area.bottom();++y) {
        auto* row=dst.row(y);
        for (int x=area.x;x<area.right();++x) row[x]=scaled(row[x],opacity);
    }
}

void Mask8::apply(uint32_t* bgra, int stridePixels) const noexcept {
    if (!bgra || !valid()) return;
    if (!stridePixels) stridePixels=width;
    if (stridePixels<width) return;
    for (int y=0;y<height;++y) {
        auto* dst=bgra+size_t(y)*stridePixels;
        const auto* src=pixels.data()+size_t(y)*width;
        for (int x=0;x<width;++x) dst[x]=scaled(dst[x],src[x]);
    }
}

void Mask8::apply(Surface& dst, Point origin, Rect area) const {
    if (!valid()) throw std::invalid_argument("invalid alpha mask");
    area=area.intersected(dst.safeClip()).intersected(Rect(origin.x,origin.y,width,height));
    for (int y=area.y;y<area.bottom();++y) {
        auto* row=dst.row(y);
        const auto* mask=pixels.data()+size_t(y-origin.y)*width;
        for (int x=area.x;x<area.right();++x) row[x]=scaled(row[x],mask[x-origin.x]);
    }
}

void Mask8::tint(Surface& dst, Point origin, Rect area, Color color) const {
    if (!valid()) throw std::invalid_argument("invalid stencil mask");
    area=area.intersected(dst.safeClip()).intersected(Rect(origin.x,origin.y,width,height));
    const auto p=packPremultiplied(color,dst.format);
    for (int y=area.y;y<area.bottom();++y) {
        auto* row=dst.row(y);
        const auto* mask=pixels.data()+size_t(y-origin.y)*width;
        for (int x=area.x;x<area.right();++x)
            row[x]=blendPremultiplied(row[x],p,mask[x-origin.x]);
    }
}

void Mask8::multiply(const Mask8& other) {
    if (!valid() || !other.valid() || width!=other.width || height!=other.height)
        throw std::invalid_argument("incompatible mask dimensions");
    for (size_t i = 0; i < pixels.size(); ++i)
        pixels[i] = static_cast<uint8_t>((pixels[i] * other.pixels[i] + 127u) / 255u);
}

} // namespace nui

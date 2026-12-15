#pragma once

// The multiplication convention follows PDFium's AGG bitmap compositor:
// premultiplied channels are multiplied by an 8-bit coverage value with
// round-to-nearest integer arithmetic. This file contains an independent
// implementation and does not include PDFium or AGG headers.

#include "surface.h"
#include <cstdint>
#include <cstddef>
#include <vector>

namespace nui {

// A compact grayscale alpha mask. Pixels are coverage values in [0,255].
// It is intentionally independent from ImageData so PDF ImageMask resources
// can be cached and multiplied into premultiplied BGRA without a conversion.
struct Mask8 {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels;

    bool valid() const {
        return width > 0 && height > 0 && pixels.size() ==
            static_cast<size_t>(width) * static_cast<size_t>(height);
    }
    void apply(uint32_t* bgra, int stridePixels = 0) const noexcept;
    void multiply(const Mask8& other);
    // Device-space mask origin. Only pixels in area and the source mask are touched.
    void apply(Surface& dst, Point origin, Rect area) const;
    void tint(Surface& dst, Point origin, Rect area, Color color) const;
};

// Multiply all premultiplied channels, including alpha. Respects the surface clip.
void multiplyAlpha(Surface& dst, Rect area, uint8_t opacity);
} // namespace nui

#include "raster/knockout.h"

#include "nakedui/graphics/surface.h"

namespace nui {
namespace {
uint32_t scalePremul(uint32_t p, uint32_t a) {
    const uint32_t r = ((p >> 16) & 255u) * a / 255u;
    const uint32_t g = ((p >> 8) & 255u) * a / 255u;
    const uint32_t b = (p & 255u) * a / 255u;
    const uint32_t alpha = (p >> 24) * a / 255u;
    return (alpha << 24) | (r << 16) | (g << 8) | b;
}
uint32_t applyMask(uint32_t p, uint32_t m) { return scalePremul(p, m); }
uint32_t lerpPixel(uint32_t a, uint32_t b, uint32_t t) {
    const uint32_t inv = 255u - t;
    const auto mix = [=](unsigned shift) {
        return (((a >> shift) & 255u) * inv + ((b >> shift) & 255u) * t) / 255u;
    };
    return (mix(24) << 24) | (mix(16) << 16) | (mix(8) << 8) | mix(0);
}
}

void compositeMaskedRow(uint32_t* dst, const uint32_t* src, const uint8_t* mask,
                        int count, BlendMode mode) {
    if (!dst || !src || count <= 0) return;
    for (int i = 0; i < count; ++i) {
        const uint32_t coverage = mask ? mask[i] : 255u;
        if (!coverage) continue;
        const uint32_t source = coverage == 255u ? src[i] : applyMask(src[i], coverage);
        dst[i] = blendPremulMode(mode, dst[i], source);
    }
}

void compositeKnockoutRow(uint32_t* dst, const uint32_t* backdrop,
                          const uint32_t* src, const uint8_t* mask,
                          int count, BlendMode mode) {
    if (!dst || !backdrop || !src || count <= 0) return;
    for (int i = 0; i < count; ++i) {
        const uint32_t coverage = mask ? mask[i] : 255u;
        // The shape mask controls how much of the already-composited group
        // replaces the caller's destination. It must not clear the backdrop
        // before blending, since that changes PDF knockout alpha semantics.
        const uint32_t mixed = blendPremulMode(mode, backdrop[i], src[i]);
        dst[i] = coverage == 255u ? mixed : lerpPixel(dst[i], mixed, coverage);
    }
}
}

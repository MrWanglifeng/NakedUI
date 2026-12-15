#include "shadow.h"

#include "blur.h"
#include "rasterizer.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace nui {

namespace {

// 把形状覆盖率放到画布 (ox,oy) 处
void placeShape(std::vector<uint8_t>& canvas, int cw, int ox, int oy, const std::vector<uint8_t>& shape, int sw, int sh) {
    for (int y = 0; y < sh; ++y) {
        std::memcpy(canvas.data() + static_cast<size_t>(y + oy) * static_cast<size_t>(cw) + ox,
                    shape.data() + static_cast<size_t>(y) * static_cast<size_t>(sw), static_cast<size_t>(sw));
    }
}

} // namespace

int shadowPadFor(float blur) {
    const int r = blurRadiusFor(blur);
    return r > 0 ? 3 * r + 1 : 0;
}

ShadowMask makeOuterShadowMask(int shapeW, int shapeH, float radius, float blur) {
    ShadowMask m;
    if (shapeW <= 0 || shapeH <= 0) return m;
    const int r = blurRadiusFor(blur);
    m.pad = shadowPadFor(blur);
    m.w = shapeW + 2 * m.pad;
    m.h = shapeH + 2 * m.pad;
    m.alpha.assign(static_cast<size_t>(m.w) * static_cast<size_t>(m.h), 0);

    std::vector<uint8_t> shape;
    makeRoundRectMask(shapeW, shapeH, radius, shape);
    placeShape(m.alpha, m.w, m.pad, m.pad, shape, shapeW, shapeH);
    blurAlpha3(m.alpha.data(), m.w, m.h, r);
    return m;
}

ShadowMask makeInnerShadowMask(int shapeW, int shapeH, float radius, float blur, int dx, int dy) {
    ShadowMask m;
    if (shapeW <= 0 || shapeH <= 0) return m;
    const int r = blurRadiusFor(blur);
    const int pad = r > 0 ? 3 * r + 1 : 0;

    std::vector<uint8_t> shape;
    makeRoundRectMask(shapeW, shapeH, radius, shape);

    std::vector<uint8_t> blurred(static_cast<size_t>(shapeW + 2 * pad) * static_cast<size_t>(shapeH + 2 * pad), 0);
    const int bw = shapeW + 2 * pad;
    const int bh = shapeH + 2 * pad;
    placeShape(blurred, bw, pad, pad, shape, shapeW, shapeH);
    blurAlpha3(blurred.data(), bw, bh, r);

    m.w = shapeW;
    m.h = shapeH;
    m.pad = 0;
    m.alpha.assign(static_cast<size_t>(shapeW) * static_cast<size_t>(shapeH), 0);
    for (int y = 0; y < shapeH; ++y) {
        for (int x = 0; x < shapeW; ++x) {
            const int bx = x + pad - dx;
            const int by = y + pad - dy;
            const uint32_t b = (bx >= 0 && bx < bw && by >= 0 && by < bh)
                                   ? blurred[static_cast<size_t>(by) * static_cast<size_t>(bw) + bx]
                                   : 0u;
            const uint32_t cov = shape[static_cast<size_t>(y) * static_cast<size_t>(shapeW) + x];
            if (cov == 0) continue;
            // 形状内壁：模糊覆盖越"满"越不该有阴影，所以取反再乘形状覆盖率
            m.alpha[static_cast<size_t>(y) * static_cast<size_t>(shapeW) + x] =
                static_cast<uint8_t>(ClipMask::mulCoverage(cov, 255u - b));
        }
    }
    return m;
}

} // namespace nui

#include "nakedui/core/engine.h"
#include "nakedui/graphics/surface.h"
#include "raster/rasterizer.h"

#include <algorithm>
#include <cstdio>
#include <vector>

using namespace nui;

namespace {
int failures = 0;
void check(bool ok, const char* name) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) ++failures;
}
Contours rectangle(float l, float t, float r, float b) {
    return {{{l,t},{r,t},{r,b},{l,b}}};
}
}

int main() {
    const EngineConfig saved = engineConfig();
    const Rect area(0, 0, 32, 32);
    std::vector<uint8_t> cov;
    areaCoverage(rectangle(4, 5, 20, 21), area, cov, FillRule::NonZero);
    check(cov.size() == 32u * 32u, "area size");
    check(cov[10 * 32 + 10] == 255, "area interior");
    check(cov[2 * 32 + 2] == 0, "area exterior");

    areaCoverage(rectangle(0, 0, 8, 8), area, cov, FillRule::EvenOdd);
    const auto first = cov;
    areaCoverage(rectangle(0, 0, 8, 8), Rect(4, 4, 8, 8), cov, FillRule::EvenOdd);
    bool same = true;
    for (int y = 4; y < 12; ++y)
        for (int x = 4; x < 12; ++x)
            if (first[static_cast<size_t>(y) * 32 + x] != cov[static_cast<size_t>(y - 4) * 8 + x - 4])
                same = false;
    check(same, "tile invariant");

    Contours triangles{{{-16.5f, 4.25f},{14.5f, 24.5f},{25.25f, 4.25f}}};
    areaCoverage(triangles, area, cov, FillRule::NonZero);
    check(cov[10*32+10]==255 && cov[10*32+30]==0, "diagonal winding closes");
    auto diag = cov;
    areaCoverage(triangles, Rect(8,8,16,16), cov, FillRule::NonZero);
    for (int y=0; y<16; ++y)
        if (!std::equal(cov.begin()+y*16,cov.begin()+(y+1)*16,diag.begin()+(y+8)*32+8)) ++failures;
    areaCoverage(rectangle(.5f,0,5,4),area,cov,FillRule::NonZero);
    check(cov[0]==128,"half pixel");
    auto donut = rectangle(0,0,30,30);
    donut.push_back(rectangle(5,5,20,20).front());
    areaCoverage(donut,area,cov,FillRule::EvenOdd);
    check(cov[10*32+10]==0,"parity hole");
    areaCoverage(donut,area,cov,FillRule::NonZero);
    check(cov[10*32+10]==255,"nonzero overlap");
    EngineConfig cfg = saved;
    cfg.rasterAlgorithm = RasterAlgorithm::NativeScanline;
    setEngineConfig(cfg);
    std::vector<uint32_t> native(32 * 32, 0xff000000u);
    Surface s0 = Surface::fromBuffer(native.data(), 32, 32, 32, PixelFormat::BGRA8);
    Rasterizer raster;
    raster.fill(s0, rectangle(3.25f, 4.5f, 18.75f, 20.5f), makeBrush(Color::fromHex(0xffffffffu), PixelFormat::BGRA8, false));
    cfg.rasterAlgorithm = RasterAlgorithm::AreaCoverage;
    setEngineConfig(cfg);
    std::vector<uint32_t> fixed(native.size(), 0xff000000u);
    Surface s1 = Surface::fromBuffer(fixed.data(), 32, 32, 32, PixelFormat::BGRA8);
    raster.fill(s1, rectangle(3.25f, 4.5f, 18.75f, 20.5f), makeBrush(Color::fromHex(0xffffffffu), PixelFormat::BGRA8, false));
    check(std::any_of(fixed.begin(), fixed.end(), [](uint32_t p) { return p != 0xff000000u; }), "area renders");
    check(native != fixed, "area algorithm is independently selectable");
    setEngineConfig(saved);
    return failures ? 1 : 0;
}

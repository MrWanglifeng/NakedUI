#include "nakedui/graphics/surface.h"
#include "raster/blend_mode.h"
#include "raster/blend_mode_simd.h"
#include "raster/knockout.h"

#include <cstdio>
#include <vector>

using namespace nui;
namespace {
int fails = 0;
void check(bool ok, const char* name) { std::printf("%s %s\n", ok ? "PASS" : "FAIL", name); if (!ok) ++fails; }
const BlendMode kModes[] = {BlendMode::ColorDodge,BlendMode::ColorBurn,BlendMode::SoftLight,
                            BlendMode::Exclusion,BlendMode::Hue,BlendMode::Saturation,
                            BlendMode::Color,BlendMode::Luminosity};

void testModes() {
    for (BlendMode m : kModes) {
        check(blendPremulMode(m,0u,0x80604020)==0x80604020u,
              blendModeName(m));
        check(blendPremulMode(m,0x80402010u,0)==0x80402010u,"transparent source");
    }
    check(blendPremulMode(BlendMode::ColorDodge,0xff404040,0xff808080)==0xff818181,"dodge");
    check(blendPremulMode(BlendMode::ColorBurn,0xffc0c0c0,0xff808080)==0xff818181,"burn");
    check(blendPremulMode(BlendMode::SoftLight,0xff808080,0xff000000)==0xff404040,"soft light");
    check(blendPremulMode(BlendMode::Exclusion,0xff4080c0,0xffffffff)==0xffbf7f3f,"exclusion");
    check(blendPremulMode(BlendMode::Hue,0xffff0000,0xff0000ff)==0xff3636ff,"hue");
    check(blendPremulMode(BlendMode::Saturation,0xff808080,0xffff0000)==0xff808080,"gray saturation");
    check(blendPremulMode(BlendMode::Color,0xffff0000,0xff0000ff)==0xff3636ff,"color");
    check(blendPremulMode(BlendMode::Luminosity,0xffff0000,0xff0000ff)==0xff5e0000,"luminosity");

}

void testRowsAndFallback() {
    constexpr int n = 32;
    std::vector<uint32_t> d(n, 0xff406080u), s(n, 0x80604020u), ref;
    for (BlendMode m : kModes) {
        ref = d;
        for (int i=0;i<n;++i) ref[i] = blendPremulMode(m, ref[i], s[i]);
        auto got = d;
        blendRowMode(m, got.data(), s.data(), n);
        check(got == ref, "row scalar fallback");
        for (simd::Level level : {simd::Level::Sse2,simd::Level::Avx2,simd::Level::Avx512}) {
            simd::setLevelOverride(level);
            got = d; blendRowMode(m, got.data(), s.data(), n);
            check(got == ref, "row SIMD fallback");
        }
    }
    simd::setLevelOverride(simd::Level::Scalar);
}

void testMaskAndKnockout() {
    uint32_t d[2] = {0xff204060u, 0xff204060u};
    const uint32_t s[2] = {0xffff0000u, 0xffff0000u};
    const uint8_t mask[2] = {0, 255};
    compositeMaskedRow(d, s, mask, 2, BlendMode::ColorDodge);
    check(d[0] == 0xff204060u && d[1] != d[0], "masked source coverage");
    const uint32_t bg[2] = {0xff204060u, 0xff204060u};
    uint32_t out[2] = {0xff101010u, 0xff101010u};
    compositeKnockoutRow(out, bg, s, mask, 2, BlendMode::SourceOver);
    check(out[0] == 0xff101010u && out[1] == s[1], "knockout coverage");
}

uint32_t expectedMasked(uint32_t oldDst, uint32_t backdrop, uint32_t source,
                        uint8_t coverage, BlendMode mode) {
    const uint32_t mixed = blendPremulMode(mode, backdrop, source);
    const uint32_t inv = 255u - coverage;
    auto mix = [=](unsigned shift) {
        return (((mixed >> shift) & 255u) * coverage + ((oldDst >> shift) & 255u) * inv) / 255u;
    };
    return (mix(24) << 24) | (mix(16) << 16) | (mix(8) << 8) | mix(0);
}

void testKnockoutExpectedValues() {
    const uint32_t oldDst = 0xff203040u;
    const uint32_t backdrop = 0xff806020u;
    const uint32_t source = 0x80c08040u;
    for (BlendMode mode : kModes) {
        for (uint8_t coverage : {uint8_t(0), uint8_t(128), uint8_t(255)}) {
            uint32_t got = oldDst;
            compositeKnockoutRow(&got, &backdrop, &source, &coverage, 1, mode);
            const uint32_t want = expectedMasked(oldDst, backdrop, source, coverage, mode);
            check(got == want, "knockout independent expected");
        }
    }
}
}
int main() {
    testModes(); testRowsAndFallback(); testMaskAndKnockout(); testKnockoutExpectedValues();
    std::printf("%s (%d failures)\n", fails ? "FAILURES" : "ALL PASS", fails);
    return fails ? 1 : 0;
}

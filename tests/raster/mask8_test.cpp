#include "nakedui/graphics/mask8.h"

#include <cstdio>
#include <stdexcept>

int main() {
    nui::Mask8 m;
    m.width = 2; m.height = 1; m.pixels = {0, 128};
    uint32_t px[] = {0xffffffffu, 0x80ffffffu};
    m.apply(px);
    if (px[0] != 0 || px[1] != 0x40808080u) return 1;
    nui::Mask8 n = m;
    n.multiply(m);
    if (n.pixels.size() != 2 || n.pixels[0] != 0 || n.pixels[1] != 64) return 2;
    uint32_t rgb[]={0xffffffff,0xffffffff,0xffffffff,0};
    auto dst=nui::Surface::fromBuffer(rgb,4,1,4,nui::PixelFormat::BGRA8);
    dst.clip=nui::Rect(1,0,3,1);
    nui::multiplyAlpha(dst,nui::Rect(0,0,2,1),128);
    if (rgb[0]!=0xffffffff || rgb[1]!=0x80808080 || rgb[2]!=0xffffffff) return 3;
    m.apply(dst,{1,0},{0,0,4,1});
    if (rgb[1] || rgb[2]!=0x80808080) return 4;
    m.tint(dst,{2,0},{2,0,2,1},nui::Color::fromHex(0xff0000));
    if (rgb[3]!=0x80800000) return 5;
    try { m.multiply({}); return 6; } catch (const std::invalid_argument&) {}
    if (!m.valid()) return 7;
    std::puts("PASS: Mask8 alpha multiplication");
    return 0;
}

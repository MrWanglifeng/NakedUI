// nfont_varcheck —— 可变字体逐实例度量/轮廓对照工具
// 用法: nfont_varcheck <font.ttf> "wght=700,wdth=75" ["wght=300"] ...
// 输出: 每个实例下 ASCII 可打印区每个字符的 advance 与 bbox（带轮廓点坐标的总体 bbox）
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "nfont/face.h"
#include "nfont/outline.h"
#include "nfont/variation.h"

namespace {

std::vector<nfont::AxisValue> parseLocation(const std::string& s) {
    std::vector<nfont::AxisValue> out;
    size_t i = 0;
    while (i < s.size()) {
        size_t j = s.find(',', i);
        if (j == std::string::npos) j = s.size();
        const std::string item = s.substr(i, j - i);
        const size_t eq = item.find('=');
        if (eq != std::string::npos) {
            nfont::AxisValue av;
            av.tag = item.substr(0, eq);
            av.value = std::strtof(item.c_str() + eq + 1, nullptr);
            out.push_back(av);
        }
        i = j + 1;
    }
    return out;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: nfont_varcheck <font> [loc]...\n");
        return 2;
    }
    auto faceOpt = nfont::Face::loadFile(argv[1]);
    if (!faceOpt) {
        std::fprintf(stderr, "load failed\n");
        return 1;
    }
    nfont::Face& face = *faceOpt;

    std::vector<std::string> locs;
    for (int i = 2; i < argc; ++i) locs.push_back(argv[i]);
    if (locs.empty()) locs.push_back("");

    for (const std::string& loc : locs) {
        std::string detail;
        const std::vector<nfont::AxisValue> av = parseLocation(loc);
        if (!face.setVariations(av, &detail)) {
            std::fprintf(stderr, "setVariations failed: %s\n", detail.c_str());
            return 1;
        }
        std::printf("loc %s\n", loc.empty() ? "(default)" : loc.c_str());
        for (uint32_t cp = 0x20; cp <= 0x7E; ++cp) {
            const uint16_t gid = face.glyphIndex(cp);
            if (gid == 0) continue;
            nfont::GlyphOutline outline;
            if (!face.outline(gid, outline)) continue;
            int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;
            auto take = [&](float fx, float fy) {
                const int x = int(fx + (fx < 0 ? -0.5f : 0.5f));
                const int y = int(fy + (fy < 0 ? -0.5f : 0.5f));
                if (x < x0) x0 = x;
                if (y < y0) y0 = y;
                if (x > x1) x1 = x;
                if (y > y1) y1 = y;
            };
            for (const auto& c : outline.contours) {
                for (const auto& v : c.vertices) take(v.x, v.y);
            }
            for (const auto& s : outline.segments) {
                take(s.p0.x, s.p0.y);
                take(s.p3.x, s.p3.y);
            }
            if (x1 < x0) { x0 = y0 = x1 = y1 = 0; }
            std::printf("%u adv=%d bbox=%d,%d,%d,%d\n", cp, int(outline.advanceWidth), x0, y0, x1, y1);
        }
    }
    return 0;
}

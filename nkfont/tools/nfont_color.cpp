// nfont_color：打印彩色字形能力与 COLR v1 Paint 树（调试/比对用）
//
// 用法：
//   nfont_color <字体>            # 打印能力摘要
//   nfont_color <字体> 1F600 1F44D # 打印指定码位的 Paint 树

#include "nfont/face.h"

#include "win_args.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

const char* kindName(nfont::PaintKind k) {
    switch (k) {
        case nfont::PaintKind::Layers: return "ColrLayers";
        case nfont::PaintKind::Solid: return "Solid";
        case nfont::PaintKind::LinearGradient: return "LinearGradient";
        case nfont::PaintKind::RadialGradient: return "RadialGradient";
        case nfont::PaintKind::SweepGradient: return "SweepGradient";
        case nfont::PaintKind::Glyph: return "Glyph";
        case nfont::PaintKind::ColrGlyph: return "ColrGlyph";
        case nfont::PaintKind::Transform: return "Transform";
        case nfont::PaintKind::Translate: return "Translate";
        case nfont::PaintKind::Scale: return "Scale";
        case nfont::PaintKind::ScaleAroundCenter: return "ScaleAroundCenter";
        case nfont::PaintKind::ScaleUniform: return "ScaleUniform";
        case nfont::PaintKind::ScaleUniformAroundCenter: return "ScaleUniformAroundCenter";
        case nfont::PaintKind::Rotate: return "Rotate";
        case nfont::PaintKind::RotateAroundCenter: return "RotateAroundCenter";
        case nfont::PaintKind::Skew: return "Skew";
        case nfont::PaintKind::SkewAroundCenter: return "SkewAroundCenter";
        case nfont::PaintKind::Composite: return "Composite";
        default: return "None";
    }
}

void dump(const nfont::PaintNode& n, int indent) {
    std::string pad(size_t(indent) * 2, ' ');
    std::printf("%s%s (format %u)%s", pad.c_str(), kindName(n.kind), unsigned(n.format), n.variable ? "  [var]" : "");
    if (n.kind == nfont::PaintKind::Solid) {
        std::printf("  palette=%u alpha=%.3f", unsigned(n.paletteIndex), double(n.alpha));
    } else if (n.kind == nfont::PaintKind::Glyph || n.kind == nfont::PaintKind::ColrGlyph) {
        std::printf("  glyph=%u", unsigned(n.glyph));
    } else if (n.kind == nfont::PaintKind::LinearGradient) {
        std::printf("  %.0f,%.0f -> %.0f,%.0f (rot %.0f,%.0f) stops=%zu", double(n.p0x), double(n.p0y),
                    double(n.p1x), double(n.p1y), double(n.p2x), double(n.p2y), n.stops.size());
    } else if (n.kind == nfont::PaintKind::RadialGradient) {
        std::printf("  c1=%.0f,%.0f r=%.0f  c2=%.0f,%.0f r=%.0f stops=%zu", double(n.p0x), double(n.p0y),
                    double(n.r0), double(n.p1x), double(n.p1y), double(n.r1), n.stops.size());
    } else if (n.kind == nfont::PaintKind::SweepGradient) {
        std::printf("  center=%.0f,%.0f angle=%.1f..%.1f stops=%zu", double(n.p0x), double(n.p0y),
                    double(n.startAngle), double(n.endAngle), n.stops.size());
    } else if (n.kind == nfont::PaintKind::Composite) {
        std::printf("  mode=%u", unsigned(n.compositeMode));
    } else if (n.kind == nfont::PaintKind::Transform) {
        std::printf("  [%.3f %.3f %.3f %.3f %.2f %.2f]", double(n.a), double(n.b), double(n.c), double(n.d),
                    double(n.e), double(n.f));
    }
    std::printf("\n");
    for (const nfont::GradientStop& s : n.stops) {
        std::printf("%s  stop %.3f palette=%u alpha=%.3f\n", pad.c_str(), double(s.offset), unsigned(s.paletteIndex),
                    double(s.alpha));
    }
    for (const nfont::PaintNode& c : n.children) dump(c, indent + 1);
}

} // namespace

int main(int argc, char** argv) {
    const std::vector<std::string> args = cli::utf8Args(argc, argv);
    if (args.size() < 2) {
        std::printf("用法: nfont_color <字体> [码位(十六进制) ...]\n");
        return 2;
    }
    nfont::Error err = nfont::Error::Ok;
    std::string detail;
    auto face = nfont::Face::loadFile(args[1], 0, &err, &detail);
    if (!face || !face->valid()) {
        std::printf("加载失败: %s\n", detail.c_str());
        return 1;
    }
    const nfont::ColorInfo ci = face->colorInfo();
    std::printf("字体: %s\n", face->fullName().c_str());
    std::printf("能力: COLRv0=%d COLRv1=%d CPAL=%d CBDT=%d sbix=%d 调色板 %u 项 × %u 套\n", ci.hasColrV0 ? 1 : 0,
                ci.hasColrV1 ? 1 : 0, ci.hasCpal ? 1 : 0, ci.hasCbdt ? 1 : 0, ci.hasSbix ? 1 : 0,
                unsigned(ci.numPaletteEntries), unsigned(ci.numPalettes));

    if (args.size() == 2) {
        // 扫一遍，找出有 Paint 记录的字形
        int found = 0;
        for (uint16_t gid = 0; gid < face->glyphCount() && found < 8; ++gid) {
            nfont::PaintNode node;
            std::string why;
            if (!face->colorPaint(gid, node, &why)) continue;
            std::printf("\n-- gid %u --\n", unsigned(gid));
            dump(node, 1);
            ++found;
        }
        if (found == 0) std::printf("没有找到 v1 Paint 记录\n");
        return 0;
    }

    for (size_t i = 2; i < args.size(); ++i) {
        const uint32_t cp = uint32_t(std::strtoul(args[i].c_str(), nullptr, 16));
        const uint16_t gid = face->glyphIndex(cp);
        std::printf("\n-- U+%04X gid %u --\n", unsigned(cp), unsigned(gid));
        nfont::PaintNode node;
        std::string why;
        if (!face->colorPaint(gid, node, &why)) {
            std::printf("无 Paint：%s\n", why.c_str());
            continue;
        }
        dump(node, 1);
    }
    return 0;
}
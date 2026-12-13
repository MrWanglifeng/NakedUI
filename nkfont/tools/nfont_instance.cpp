// nfont_instance：把一个可变字体在指定轴坐标下固化成静态 TTF
//
// 用法：
//   nfont_instance <字体> <输出.ttf> [tag=value ...]
// 例：
//   nfont_instance bahnschrift.ttf out.ttf wght=700
//   nfont_instance bahnschrift.ttf out.ttf            # 默认坐标

#include "nfont/face.h"
#include "nfont/instance.h"

#include "win_args.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    const std::vector<std::string> args = cli::utf8Args(argc, argv);
    if (args.size() < 3) {
        std::printf("用法: nfont_instance <字体> <输出.ttf> [tag=value ...]\n");
        return 2;
    }
    nfont::Error err = nfont::Error::Ok;
    std::string detail;
    auto face = nfont::Face::loadFile(args[1], 0, &err, &detail);
    if (!face || !face->valid()) {
        std::printf("加载失败: %s\n", detail.c_str());
        return 1;
    }
    std::printf("字体: %s  glyphs=%u  可变=%d\n", face->fullName().c_str(), unsigned(face->glyphCount()),
                face->isVariable() ? 1 : 0);

    const size_t instCount = face->variationInstanceCount();
    std::printf("命名实例: %zu\n", instCount);
    for (size_t i = 0; i < instCount; ++i) {
        const nfont::VariationInstance vi = face->variationInstance(i);
        std::printf("  [%zu] %s", i, vi.name.empty() ? "(无名)" : vi.name.c_str());
        for (const auto& v : vi.values) std::printf("  %s=%.2f", v.tag.c_str(), v.value);
        std::printf("%s\n", (vi.flags & 1) ? "  (hidden)" : "");
    }

    std::vector<nfont::AxisValue> axes;
    for (size_t i = 3; i < args.size(); ++i) {
        const std::string& a = args[i];
        const size_t eq = a.find('=');
        if (eq == std::string::npos) continue;
        nfont::AxisValue av;
        av.tag = a.substr(0, eq);
        av.value = std::strtof(a.c_str() + eq + 1, nullptr);
        axes.push_back(av);
    }
    if (!axes.empty() && !face->setVariations(axes, &detail)) {
        std::printf("设置轴失败: %s\n", detail.c_str());
        return 1;
    }
    // 先取一次默认轮廓，模拟"渲染过默认实例再切轴"的真实调用顺序
    {
        nfont::GlyphOutline o;
        const uint16_t g = face->glyphIndex('A');
        if (face->outline(g, o)) {
            std::printf("切换前 A bbox=%d,%d,%d,%d adv=%u\n", o.xMin, o.yMin, o.xMax, o.yMax, o.advanceWidth);
        }
    }
    if (!axes.empty()) face->setVariations(axes, nullptr);
    {
        nfont::GlyphOutline o;
        const uint16_t g = face->glyphIndex('A');
        if (face->outline(g, o)) {
            std::printf("切换后 A bbox=%d,%d,%d,%d adv=%u\n", o.xMin, o.yMin, o.xMax, o.yMax, o.advanceWidth);
        }
    }
    std::printf("MVAR=%d cvar=%d\n", face->hasMvar() ? 1 : 0, face->hasCvar() ? 1 : 0);
    if (face->hasMvar()) {
        std::printf("  hasc delta=%.2f  hdsc delta=%.2f\n", double(face->metricDelta("hasc")),
                    double(face->metricDelta("hdsc")));
    }

    std::vector<uint8_t> out;
    if (!nfont::exportStaticInstance(*face, out, &detail)) {
        std::printf("导出失败: %s\n", detail.c_str());
        return 1;
    }
    FILE* f = std::fopen(args[2].c_str(), "wb");
    if (f == nullptr) {
        std::printf("写文件失败\n");
        return 1;
    }
    std::fwrite(out.data(), 1, out.size(), f);
    std::fclose(f);
    std::printf("已导出 %s  %zu 字节\n", args[2].c_str(), out.size());
    return 0;
}
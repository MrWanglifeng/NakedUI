// nfont_probe：打印字体面信息、指定字符的字形数据，可导出 SVG 供肉眼核对。
//
// 用法：
//   nfont_probe <字体文件> [--face N] [--chars "ABC中文"] [--svg out.svg] [--glyphs HEX,...]
#include "nfont/face.h"
#include "nfont/outline.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

void setupConsole() {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
}

std::vector<uint32_t> decodeUtf8(const std::string& s) {
    std::vector<uint32_t> out;
    for (std::size_t i = 0; i < s.size();) {
        const unsigned char b = static_cast<unsigned char>(s[i]);
        uint32_t cp = 0;
        int extra = 0;
        if (b < 0x80) {
            cp = b;
        } else if ((b & 0xE0) == 0xC0) {
            cp = b & 0x1F;
            extra = 1;
        } else if ((b & 0xF0) == 0xE0) {
            cp = b & 0x0F;
            extra = 2;
        } else if ((b & 0xF8) == 0xF0) {
            cp = b & 0x07;
            extra = 3;
        } else {
            ++i;
            continue;
        }
        if (i + static_cast<std::size_t>(extra) >= s.size()) break;
        bool ok = true;
        for (int k = 1; k <= extra; ++k) {
            const unsigned char c = static_cast<unsigned char>(s[i + static_cast<std::size_t>(k)]);
            if ((c & 0xC0) != 0x80) {
                ok = false;
                break;
            }
            cp = (cp << 6) | (c & 0x3F);
        }
        if (!ok) {
            ++i;
            continue;
        }
        i += static_cast<std::size_t>(extra) + 1;
        out.push_back(cp);
    }
    return out;
}

void printUsage() {
    std::printf("用法: nfont_probe <字体文件> [--face N] [--chars \"ABC中文\"] [--svg out.svg] [--glyphs 36,4E2D]\n");
}

} // namespace

int main(int argc, char** argv) {
    setupConsole();
    if (argc < 2) {
        printUsage();
        return 1;
    }

    std::string path;
    std::string chars = "Aag0中¥@";
    std::string svgOut;
    int faceIndex = 0;

    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--face" && i + 1 < argc) {
            faceIndex = std::atoi(argv[++i]);
        } else if (a == "--chars" && i + 1 < argc) {
            chars = argv[++i];
        } else if (a == "--svg" && i + 1 < argc) {
            svgOut = argv[++i];
        } else if (a == "--glyphs" && i + 1 < argc) {
            chars.clear();
            std::string list = argv[++i];
            std::size_t pos = 0;
            while (pos < list.size()) {
                const std::size_t comma = list.find(',', pos);
                const std::string hex = list.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
                if (!hex.empty()) {
                    const uint32_t cp = static_cast<uint32_t>(std::strtoul(hex.c_str(), nullptr, 16));
                    std::string tmp;
                    if (cp < 0x80) {
                        tmp.push_back(static_cast<char>(cp));
                    } else if (cp < 0x800) {
                        tmp.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                        tmp.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    } else if (cp < 0x10000) {
                        tmp.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                        tmp.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                        tmp.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    } else {
                        tmp.push_back(static_cast<char>(0xF0 | (cp >> 18)));
                        tmp.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
                        tmp.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                        tmp.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    }
                    chars += tmp;
                }
                if (comma == std::string::npos) break;
                pos = comma + 1;
            }
        } else if (path.empty()) {
            path = a;
        }
    }

    if (path.empty()) {
        printUsage();
        return 1;
    }

    const int faces = nfont::Face::countFaces(path);
    std::printf("文件      : %s\n", path.c_str());
    std::printf("face 数量 : %d\n", faces);

    nfont::Error err = nfont::Error::Ok;
    std::string detail;
    std::unique_ptr<nfont::Face> face = nfont::Face::loadFile(path, faceIndex, &err, &detail);
    if (!face) {
        std::printf("加载失败  : %s (%s)\n", nfont::errorName(err), detail.c_str());
        return 2;
    }

    const nfont::Metrics& m = face->metrics();
    const char* fmtName = face->format() == nfont::Format::TrueType ? "TrueType/glyf"
                          : face->format() == nfont::Format::CFF    ? "OTF/CFF"
                                                                    : "Unknown";

    std::printf("格式      : %s\n", fmtName);
    std::printf("face      : %d / %d%s\n", face->faceIndex(), face->faceCount(),
                face->isCollection() ? " (TTC)" : "");
    std::printf("family    : %s\n", face->family().c_str());
    std::printf("subfamily : %s\n", face->subfamily().c_str());
    std::printf("fullName  : %s\n", face->fullName().c_str());
    std::printf("PS name   : %s\n", face->postScriptName().c_str());
    std::printf("字形数    : %u\n", face->glyphCount());
    std::printf("cmap      : format %u\n", face->cmapFormat());
    std::printf("变量/彩色 : %s / %s\n", face->isVariable() ? "是" : "否", face->hasColor() ? "是" : "否");
    if (face->variationAxisCount() > 0) {
        std::printf("可变轴    : %zu 条\n", face->variationAxisCount());
        for (size_t i = 0; i < face->variationAxisCount(); ++i) {
            const nfont::VariationAxis ax = face->variationAxis(i);
            std::printf("            %s  %.1f .. %.1f (默认 %.1f)\n", ax.tag.c_str(), ax.minValue, ax.maxValue,
                        ax.defaultValue);
        }
        // 轴两端各取一次 'A'，bbox 必须变化，否则说明 gvar 没生效
        nfont::GlyphOutline lo, hi;
        const uint16_t gA = face->glyphIndex('A');
        for (size_t i = 0; i < face->variationAxisCount(); ++i) {
            const nfont::VariationAxis ax = face->variationAxis(i);
            std::vector<nfont::AxisValue> v(1);
            v[0].tag = ax.tag;
            v[0].value = ax.minValue;
            face->setVariations(v);
            face->outline(gA, lo);
            v[0].value = ax.maxValue;
            face->setVariations(v);
            face->outline(gA, hi);
            std::printf("            %s 端点: A bbox=(%d,%d,%d,%d) vs (%d,%d,%d,%d) adv %u/%u\n", ax.tag.c_str(),
                        lo.xMin, lo.yMin, lo.xMax, lo.yMax, hi.xMin, hi.yMin, hi.xMax, hi.yMax, lo.advanceWidth,
                        hi.advanceWidth);
        }
        face->clearVariations();
    }
    std::printf("kern      : %s\n", face->hasKerning() ? "有" : "无");
    std::printf("unitsPerEm: %u\n", m.unitsPerEm);
    std::printf("hhea      : asc %d desc %d gap %d\n", m.ascender, m.descender, m.lineGap);
    std::printf("OS/2 typo : asc %d desc %d gap %d\n", m.typoAscender, m.typoDescender, m.typoLineGap);
    std::printf("OS/2 win  : asc %u desc %u\n", m.winAscent, m.winDescent);
    std::printf("x/cap 高  : %d / %d\n", m.xHeight, m.capHeight);
    std::printf("下划线    : pos %d thick %d\n", m.underlinePosition, m.underlineThickness);
    std::printf("weight/wd : %u / %u\n", m.weightClass, m.widthClass);
    std::printf("fsType    : 0x%04X%s%s\n", m.fsType, m.installableEmbedding() ? " (Installable)" : "",
                m.restrictedEmbedding() ? " (Restricted)" : "");

    const std::vector<uint32_t> cps = decodeUtf8(chars);
    // 字距抽样：GPOS 有值就说明配对表命中了
    {
        struct P { uint32_t a, b; const char* n; };
        const P pairs[] = {{'A', 'V', "AV"}, {'T', 'o', "To"}, {'V', 'A', "VA"}, {'Y', 'o', "Yo"}, {'A', 'T', "AT"}};
        std::printf("字距抽样  :");
        for (const P& p : pairs) {
            std::printf(" %s=%d", p.n, int(face->kerning(face->glyphIndex(p.a), face->glyphIndex(p.b))));
        }
        std::printf("\n");
    }
    std::printf("\n码位  字形   advance  lsb   bbox(xMin,yMin,xMax,yMax)  点数 轮廓数\n");
    for (uint32_t cp : cps) {
        const uint16_t gid = face->glyphIndex(cp);
        nfont::GlyphOutline o;
        const bool ok = face->outline(gid, o);
        std::printf("U+%04X %5u  %7u %5d  (%5d,%5d,%5d,%5d)  %5zu %5zu%s\n", cp, gid,
                    face->advanceWidth(gid), face->leftSideBearing(gid), o.xMin, o.yMin, o.xMax, o.yMax,
                    o.pointCount(), o.contours.size() + (o.segments.empty() ? 0 : 1), ok ? "" : "  [无轮廓]");
    }

    if (!svgOut.empty()) {
        // 一行排开，方便直接看形状对不对
        const float scale = 100.f / static_cast<float>(m.unitsPerEm);
        float x = 0.f;
        std::string body;
        float totalW = 0.f;
        for (uint32_t cp : cps) {
            const uint16_t gid = face->glyphIndex(cp);
            nfont::GlyphOutline o;
            if (!face->outline(gid, o)) continue;
            const std::string d = nfont::svgPath(o, scale, true);
            char buf[128];
            std::snprintf(buf, sizeof(buf), "<path transform=\"translate(%.2f,120)\" d=\"%s\" fill=\"#111\"/>\n",
                          x, d.c_str());
            body += buf;
            x += face->advanceWidth(gid) * scale;
            totalW = x;
        }
        FILE* f = std::fopen(svgOut.c_str(), "wb");
        if (f) {
            std::fprintf(f,
                         "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%.0f\" height=\"170\" "
                         "viewBox=\"0 0 %.0f 170\"><rect width=\"100%%\" height=\"100%%\" fill=\"#fff\"/>"
                         "<line x1=\"0\" y1=\"120\" x2=\"%.0f\" y2=\"120\" stroke=\"#ddd\"/>\n",
                         totalW + 20.f, totalW + 20.f, totalW + 20.f);
            std::fputs(body.c_str(), f);
            std::fputs("</svg>\n", f);
            std::fclose(f);
            std::printf("\nSVG 已写出: %s\n", svgOut.c_str());
        } else {
            std::printf("\nSVG 写入失败: %s\n", svgOut.c_str());
        }
    }

    return 0;
}

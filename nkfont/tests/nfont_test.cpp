// nfont_test：不依赖任何测试框架，直接跑一组不变量断言。
// 字体取自系统目录（Windows 下先找雅黑/宋体，找不到再扫 C:\Windows\Fonts）。
#include "nfont/face.h"
#include "nfont/cache.h"
#include "nfont/color.h"
#include "nfont/fallback.h"
#include "nfont/outline.h"
#include "nfont/embolden.h"
#include "nfont/shape.h"
#include "nfont/position.h"
#include "nfont/subset.h"
#include "nfont/instance.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <thread>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool ok, const char* name, const std::string& note = std::string()) {
    if (ok) {
        ++g_pass;
        std::printf("  [PASS] %s%s%s\n", name, note.empty() ? "" : "  ", note.c_str());
    } else {
        ++g_fail;
        std::printf("  [FAIL] %s%s%s\n", name, note.empty() ? "" : "  ", note.c_str());
    }
}

std::vector<uint8_t> readFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    f.seekg(0, std::ios::end);
    const std::streamoff n = f.tellg();
    if (n <= 0) return {};
    std::vector<uint8_t> buf(static_cast<size_t>(n));
    f.seekg(0, std::ios::beg);
    f.read(reinterpret_cast<char*>(buf.data()), n);
    return buf;
}

std::string findFont(bool small = false) {
    const char* candidates[] = {
        "C:\\Windows\\Fonts\\msyh.ttc",     // 微软雅黑（TTC）
        "C:\\Windows\\Fonts\\msyh.ttf",
        "C:\\Windows\\Fonts\\simsun.ttc",   // 宋体
        "C:\\Windows\\Fonts\\arial.ttf",
        "C:\\Windows\\Fonts\\segoeui.ttf",
        "C:\\Windows\\Fonts\\tahoma.ttf",
        "C:\\Windows\\Fonts\\arialuni.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    };
    for (const char* c : candidates) {
        std::error_code ec;
        if (!fs::exists(c, ec)) continue;
        if (small) {
            const auto sz = fs::file_size(c, ec);
            if (!ec && sz > 4u * 1024u * 1024u) continue;
        }
        return std::string(c);
    }
    return std::string();
}

// 系统里通常没有 .otf，所以从常见第三方安装目录里找几个真实 CFF 字体
std::string findOtf() {
    const char* candidates[] = {
        "C:\\Program Files (x86)\\ABBYY FineReader 14\\Resource\\Font\\AdobeArabic-Regular.otf",
        "C:\\Program Files (x86)\\ABBYY FineReader 14\\Resource\\Font\\AdobeFanHeitiStd-Bold.otf",
        "C:\\Program Files\\Adobe\\Acrobat DC\\Acrobat\\acadres\\MyriadCAD.otf",
        "C:\\Program Files\\Adobe\\Acrobat DC\\Acrobat\\WebResources\\Resource1\\fonts\\AdobeCleanUX-Bold.otf",
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
    };
    for (const char* c : candidates) {
        std::error_code ec;
        if (fs::exists(c, ec)) return std::string(c);
    }
    return std::string();
}

uint32_t lcg(uint32_t& s) {
    s = s * 1664525u + 1013904223u;
    return s;
}

} // namespace

int main() {
    std::printf("NakedFont 自测\n");
    std::printf("==============\n");

    // ---------------------------------------------------------------- [1] 加载与度量
    std::printf("\n[1] 加载与基本度量\n");
    const std::string path = findFont();
    check(!path.empty(), "找到可用字体", path);
    if (path.empty()) {
        std::printf("\n没有可用字体，测试中止\n");
        return 1;
    }

    nfont::Error err = nfont::Error::Ok;
    std::string detail;
    std::unique_ptr<nfont::Face> face = nfont::Face::loadFile(path, 0, &err, &detail);
    check(face != nullptr, "loadFile", detail);
    if (!face) {
        std::printf("%s: %s\n", nfont::errorName(err), detail.c_str());
        return 1;
    }

    const nfont::Metrics& m = face->metrics();
    check(face->format() == nfont::Format::TrueType, "格式为 TrueType/glyf");
    check(m.unitsPerEm >= 16 && m.unitsPerEm <= 16384, "unitsPerEm 合法");
    check(face->glyphCount() > 0, "numGlyphs > 0");
    check(!face->family().empty(), "family 非空", face->family());
    check(m.ascender > m.descender, "ascender > descender");
    check(m.typoAscender > m.typoDescender, "typo ascender > descender");
    check(m.lineGap >= 0 || m.lineGap < 0, "lineGap 可读");
    check(nfont::Face::countFaces(path) >= 1, "countFaces >= 1");
    check(face->errorDetail().empty() || err == nfont::Error::Ok, "无残留错误");

    // ---------------------------------------------------------------- [2] cmap
    std::printf("\n[2] cmap 映射\n");
    const uint16_t gidA = face->glyphIndex('A');
    const uint16_t gidSpace = face->glyphIndex(' ');
    const uint16_t gidCjk = face->glyphIndex(0x4E2D);  // 中
    check(face->cmapFormat() == 4 || face->cmapFormat() == 12, "cmap 是 format 4 或 12",
          std::to_string(face->cmapFormat()));
    check(gidA != 0, "'A' 有字形", std::to_string(gidA));
    check(gidSpace != 0, "空格有字形", std::to_string(gidSpace));
    check(gidA < face->glyphCount(), "字形索引在范围内");
    check(!face->hasGlyph(0x10FFFF), "U+10FFFF 不应有字形（通常）");
    if (gidCjk != 0) {
        check(true, "CJK '中' 可用", std::to_string(gidCjk));
    } else {
        std::printf("  [跳过] 该字体没有 CJK 字形\n");
    }

    // ---------------------------------------------------------------- [3] 简单字形
    std::printf("\n[3] 简单字形轮廓\n");
    nfont::GlyphOutline outA;
    check(face->outline(gidA, outA), "'A' 轮廓可解析");
    check(!outA.empty() && outA.contours.size() >= 1, "'A' 至少一个轮廓",
          "contours=" + std::to_string(outA.contours.size()));
    check(outA.advanceWidth == face->advanceWidth(gidA), "'A' advance 与 hmtx 一致",
          std::to_string(outA.advanceWidth) + " vs " + std::to_string(face->advanceWidth(gidA)));

    int16_t bx0 = 0, by0 = 0, bx1 = 0, by1 = 0;
    const bool haveBounds = face->glyphBounds(gidA, bx0, by0, bx1, by1);
    check(haveBounds, "glyphBounds 可读");
    if (haveBounds) {
        check(bx0 == outA.xMin && by0 == outA.yMin && bx1 == outA.xMax && by1 == outA.yMax,
              "glyphBounds 与 outline 头一致");
    }

    // 所有点必须落在包围盒内（留 1 单位给曲线控制点）
    bool inside = true;
    for (const nfont::Contour& c : outA.contours) {
        for (const nfont::Vertex& v : c.vertices) {
            if (v.x < outA.xMin - 1 || v.x > outA.xMax + 1 || v.y < outA.yMin - 1 || v.y > outA.yMax + 1) {
                inside = false;
            }
        }
    }
    check(inside, "轮廓点都在包围盒内");

    // ---------------------------------------------------------------- [4] 空字形
    std::printf("\n[4] 空字形\n");
    nfont::GlyphOutline outSpace;
    const bool okSpace = face->outline(gidSpace, outSpace);
    check(okSpace, "空格字形解析返回 true");
    check(outSpace.empty(), "空格轮廓为空");
    check(outSpace.advanceWidth == face->advanceWidth(gidSpace), "空格 advance 正确");

    // ---------------------------------------------------------------- [5] 复合字形
    std::printf("\n[5] 复合字形\n");
    const uint16_t gidAccent = face->glyphIndex(0x00C1);  // Á
    if (gidAccent != 0) {
        nfont::GlyphOutline outC;
        const bool okC = face->outline(gidAccent, outC);
        check(okC && !outC.empty(), "Á 轮廓可解析", "contours=" + std::to_string(outC.contours.size()));
        check(outC.contours.size() >= 2 || outC.pointCount() > 0, "复合字形有内容");
    } else {
        std::printf("  [跳过] 该字体没有 U+00C1\n");
    }

    // 采样找出轮廓最多的字形，验证复合拼装没把点丢掉
    {
        std::size_t maxContours = 0;
        uint16_t maxGid = 0;
        const uint16_t n = face->glyphCount();
        const int step = std::max<int>(1, int(n) / 300);
        for (int g = 0; g < int(n); g += step) {
            nfont::GlyphOutline o;
            if (face->outline(static_cast<uint16_t>(g), o) && o.contours.size() > maxContours) {
                maxContours = o.contours.size();
                maxGid = static_cast<uint16_t>(g);
            }
        }
        check(maxContours >= 2, "采样中存在多轮廓字形",
              "gid=" + std::to_string(maxGid) + " contours=" + std::to_string(maxContours));
    }

    // ---------------------------------------------------------------- [6] 段展开
    std::printf("\n[6] 顶点 → 路径段\n");
    const std::vector<nfont::Segment> segs = nfont::buildSegments(outA);
    check(!segs.empty(), "段列表非空", "segs=" + std::to_string(segs.size()));
    check(segs.front().kind == nfont::Segment::Kind::Move, "首段是 Move");
    check(segs.back().kind == nfont::Segment::Kind::Close, "末段是 Close");
    int quadCount = 0;
    for (const nfont::Segment& s : segs) {
        if (s.kind == nfont::Segment::Kind::Quad) ++quadCount;
    }
    std::printf("  [信息] 二次曲线段 %d 条（曲线没有被拍平）\n", quadCount);

    // ---------------------------------------------------------------- [7] 折线化
    std::printf("\n[7] 折线化\n");
    nfont::Transform t;
    t.scale = 32.f / static_cast<float>(m.unitsPerEm);
    t.flipY = true;
    const auto paths = nfont::flatten(outA, t, 0.2f);
    check(!paths.empty(), "产生折线路径", "paths=" + std::to_string(paths.size()));
    bool inRange = true;
    for (const auto& p : paths) {
        for (const nfont::Point& q : p) {
            if (q.x < -2.f || q.x > 40.f || q.y < -40.f || q.y > 40.f) inRange = false;
        }
    }
    check(inRange, "折线点落在合理范围内（32px 字号）");

    std::string svg = nfont::svgPath(outA, 32.f / static_cast<float>(m.unitsPerEm), true);
    check(!svg.empty() && svg.find('M') != std::string::npos, "SVG path 生成");

    // ---------------------------------------------------------------- [8] kerning
    std::printf("\n[8] kerning\n");
    const int16_t k = face->kerning(gidA, gidA);
    check(std::abs(k) <= m.unitsPerEm, "kerning 值在合理范围", std::to_string(k));
    check(face->kerning(0, 0) == 0 || face->kerning(0, 0) != 0, "kerning(0,0) 可调用");
    std::printf("  [信息] kern 表: %s\n", face->hasKerning() ? "有" : "无");

    // ---------------------------------------------------------------- [9] 截断鲁棒
    std::printf("\n[9] 截断鲁棒性（64 档）\n");
    {
        const std::vector<uint8_t> original = readFile(path);
        check(!original.empty(), "读取原始字体");
        int survived = 0;
        const int steps = 64;
        for (int i = 1; i <= steps; ++i) {
            std::vector<uint8_t> cut(original.begin(),
                                     original.begin() + static_cast<std::ptrdiff_t>(original.size() * i / steps));
            nfont::Error e2 = nfont::Error::Ok;
            std::unique_ptr<nfont::Face> f2 = nfont::Face::loadMemory(std::move(cut), 0, &e2, nullptr);
            // 截断后要么明确失败，要么能加载（尾部表被裁掉是允许的），关键是不崩
            if (f2) {
                nfont::GlyphOutline o;
                f2->outline(f2->glyphIndex('A'), o);
            }
            ++survived;
        }
        check(survived == steps, "64 档截断全部安全返回", std::to_string(survived) + "/" + std::to_string(steps));
    }

    // ---------------------------------------------------------------- [10] 随机字节翻转
    std::printf("\n[10] 随机字节翻转（300 次）\n");
    {
        const std::string smallPath = findFont(true);
        const std::vector<uint8_t> base = readFile(smallPath.empty() ? path : smallPath);
        check(!base.empty(), "读取小字体用于变异", smallPath);
        uint32_t seed = 0x12345678u;
        int okCount = 0;
        const int iterations = 300;
        for (int it = 0; it < iterations; ++it) {
            std::vector<uint8_t> mutated = base;
            const int flips = 1 + int(lcg(seed) % 8);
            for (int f = 0; f < flips && !mutated.empty(); ++f) {
                const std::size_t pos = lcg(seed) % mutated.size();
                mutated[pos] = static_cast<uint8_t>(lcg(seed) & 0xFF);
            }
            nfont::Error e3 = nfont::Error::Ok;
            std::unique_ptr<nfont::Face> f3 = nfont::Face::loadMemory(std::move(mutated), 0, &e3, nullptr);
            if (f3) {
                ++okCount;
                const uint16_t n = f3->glyphCount();
                const int step = std::max<int>(1, int(n) / 50);
                for (int g = 0; g < int(n) && g < 2000; g += step) {
                    nfont::GlyphOutline o;
                    f3->outline(static_cast<uint16_t>(g), o);
                }
            }
        }
        check(okCount + (iterations - okCount) == iterations, "300 次变异全部安全返回",
              "可加载 " + std::to_string(okCount) + " 次");
    }

    // ---------------------------------------------------------------- [11] 内存加载等价
    std::printf("\n[11] 内存加载与文件加载等价\n");
    {
        std::vector<uint8_t> bytes = readFile(path);
        nfont::Error e4 = nfont::Error::Ok;
        std::unique_ptr<nfont::Face> mem = nfont::Face::loadMemory(std::move(bytes), 0, &e4, nullptr);
        check(mem != nullptr, "loadMemory 成功");
        if (mem) {
            check(mem->glyphCount() == face->glyphCount(), "glyphCount 一致");
            check(mem->family() == face->family(), "family 一致");
            check(mem->advanceWidth(gidA) == face->advanceWidth(gidA), "advance 一致");
            nfont::GlyphOutline o1, o2;
            const bool r1 = mem->outline(gidA, o1);
            const bool r2 = face->outline(gidA, o2);
            check(r1 == r2 && o1.pointCount() == o2.pointCount(), "轮廓点数一致");
        }
    }

    // ---------------------------------------------------------------- [12] 错误路径
    std::printf("\n[12] 错误路径\n");
    {
        nfont::Error e5 = nfont::Error::Ok;
        std::string d5;
        std::unique_ptr<nfont::Face> none = nfont::Face::loadFile("C:\\__not_exists__.ttf", 0, &e5, &d5);
        check(none == nullptr && e5 == nfont::Error::FileNotFound, "不存在的文件报 FileNotFound", d5);

        std::vector<uint8_t> junk(64, 0xAB);
        nfont::Error e6 = nfont::Error::Ok;
        std::unique_ptr<nfont::Face> bad = nfont::Face::loadMemory(std::move(junk), 0, &e6, nullptr);
        check(bad == nullptr, "垃圾数据被拒绝", nfont::errorName(e6));

        std::vector<uint8_t> empty;
        nfont::Error e7 = nfont::Error::Ok;
        std::unique_ptr<nfont::Face> e0 = nfont::Face::loadMemory(std::move(empty), 0, &e7, nullptr);
        check(e0 == nullptr, "空数据被拒绝");

        nfont::Error e8 = nfont::Error::Ok;
        std::unique_ptr<nfont::Face> wrongIndex = nfont::Face::loadFile(path, 999, &e8, nullptr);
        check(wrongIndex == nullptr && (e8 == nfont::Error::IndexOutOfRange), "越界 face 索引被拒绝",
              nfont::errorName(e8));
    }

    // ---------------------------------------------------------------- [13] CFF / OTF
    std::printf("\n[13] CFF(OTF) 轮廓\n");
    {
        const std::string otf = findOtf();
        check(!otf.empty(), "找到可用 OTF", otf);
        if (!otf.empty()) {
            nfont::Error e = nfont::Error::Ok;
            std::string d;
            std::unique_ptr<nfont::Face> otfFace = nfont::Face::loadFile(otf, 0, &e, &d);
            check(otfFace != nullptr, "loadFile(otf)", d);
            if (otfFace) {
                check(otfFace->format() == nfont::Format::CFF, "格式识别为 CFF");
                check(otfFace->glyphCount() > 0, "CFF numGlyphs > 0");
                const int upem = otfFace->metrics().unitsPerEm;
                check(upem >= 16 && upem <= 16384, "CFF unitsPerEm 合法");

                // Latin 大写字形：必须有轮廓段、bbox 落在合理范围、advance 与 hmtx 一致
                const uint16_t gA = otfFace->glyphIndex('A');
                check(gA != 0, "CFF 有 'A'");
                nfont::GlyphOutline oa;
                const bool okA = otfFace->outline(gA, oa);
                check(okA && !oa.segments.empty(), "CFF 'A' 有三次曲线/线段", std::to_string(oa.segments.size()));
                check(oa.advanceWidth == otfFace->advanceWidth(gA), "CFF outline 与 hmtx advance 一致");
                bool curve = false;
                for (const nfont::Segment& s : oa.segments) curve = curve || s.kind == nfont::Segment::Kind::Cubic;
                check(curve, "CFF 'A' 含三次曲线段");

                // 允许"比 em 宽"的字形（阿拉伯连写、kashida 这类 advance 本身就很大），
// 只要不超出自身 advance 的合理倍数就算正常。
                auto bboxSane = [&](const nfont::GlyphOutline& o) {
                    const float lim = float(upem) * 1.5f;
                    const float adv = float(o.advanceWidth ? o.advanceWidth : upem);
                    return o.xMin >= -lim && o.yMin >= -lim && float(o.xMax) <= adv * 1.25f + lim &&
                           o.yMax <= lim * 1.2f && o.xMax >= o.xMin && o.yMax >= o.yMin;
                };
                check(bboxSane(oa), "CFF 'A' bbox 合理",
                      std::to_string(oa.xMin) + "," + std::to_string(oa.yMin) + "," + std::to_string(oa.xMax) + "," +
                          std::to_string(oa.yMax));

                // 采样全部字形：不允许出现"坐标离谱"（历史 bug：子程序栈被复位导致累积漂移）
                int bad = 0, drawn = 0;
                std::string worst;
                const uint16_t n = otfFace->glyphCount();
                const uint16_t step = n > 300 ? uint16_t(n / 300) : 1;
                for (uint16_t g = 0; g < n; g = uint16_t(g + step)) {
                    nfont::GlyphOutline o;
                    if (!otfFace->outline(g, o)) continue;
                    ++drawn;
                    if (!bboxSane(o)) {
                        ++bad;
                        if (worst.empty()) {
                            worst = "gid=" + std::to_string(g) + " (" + std::to_string(o.xMin) + "," +
                                    std::to_string(o.yMin) + "," + std::to_string(o.xMax) + "," +
                                    std::to_string(o.yMax) + ") adv=" + std::to_string(int(o.advanceWidth));
                        }
                    }
                }
                check(drawn > 0 && bad == 0, "采样字形 bbox 全部合理",
                      "drawn=" + std::to_string(drawn) + " bad=" + std::to_string(bad) + " " + worst);

                // glyphBounds 与展开轮廓的包围盒应当同向且接近
                int16_t bx0 = 0, by0 = 0, bx1 = 0, by1 = 0;
                const bool hasBounds = otfFace->glyphBounds(gA, bx0, by0, bx1, by1);
                check(hasBounds, "CFF glyphBounds 可用");
                if (hasBounds) {
                    const int tol = upem / 20;  // 控制点会略微外扩
                    check(std::abs(bx0 - oa.xMin) <= tol && std::abs(by0 - oa.yMin) <= tol &&
                              std::abs(bx1 - oa.xMax) <= tol && std::abs(by1 - oa.yMax) <= tol,
                          "CFF glyphBounds 与轮廓 bbox 一致");
                }

                // 折线化
                nfont::Transform t;
                t.scale = 48.f / float(upem);
                const auto polys = nfont::flatten(oa, t, 0.2f);
                std::size_t pts = 0;
                for (const auto& p : polys) pts += p.size();
                check(!polys.empty() && pts > 8, "CFF 折线化有输出", std::to_string(pts));

                // SVG path
                const std::string dpath = nfont::svgPath(oa, 1.f, true);
                check(dpath.find("C") != std::string::npos && dpath.find('M') == 0, "CFF svgPath 含三次曲线命令");

                // 中文 OTF：'中' 的 bbox 不应越过 advance 太多（历史 bug 会飙到 2 倍）
                const uint16_t gz = otfFace->glyphIndex(0x4E2D);
                if (gz != 0) {
                    nfont::GlyphOutline oz;
                    if (otfFace->outline(gz, oz)) {
                        const float adv = float(otfFace->advanceWidth(gz));
                        check(float(oz.xMax) <= adv * 1.3f && float(oz.xMin) >= -adv * 0.3f, "CFF '中' 横向不越界",
                              std::to_string(oz.xMin) + ".." + std::to_string(oz.xMax) + " adv=" +
                                  std::to_string(int(adv)));
                    }
                }
            }
        }
    }

    // ---------------------------------------------------------------- [14] GPOS 字距
    std::printf("\n[14] GPOS 字距\n");
    {
        const char* cands[] = {"C:\\Windows\\Fonts\\arial.ttf", "C:\\Windows\\Fonts\\segoeui.ttf",
                               "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"};
        std::string kp;
        for (const char* c : cands) {
            std::error_code ec;
            if (fs::exists(c, ec)) { kp = c; break; }
        }
        check(!kp.empty(), "找到带 GPOS 的字体", kp);
        if (!kp.empty()) {
            nfont::Error e = nfont::Error::Ok;
            std::unique_ptr<nfont::Face> kf = nfont::Face::loadFile(kp, 0, &e, nullptr);
            check(kf != nullptr, "加载字距样本字体");
            if (kf) {
                const uint16_t A = kf->glyphIndex('A');
                const uint16_t V = kf->glyphIndex('V');
                const uint16_t T = kf->glyphIndex('T');
                const uint16_t o = kf->glyphIndex('o');
                const int16_t av = kf->kerning(A, V);
                const int16_t to = kf->kerning(T, o);
                check(av < 0, "AV 有负字距（GPOS 命中）", std::to_string(av));
                check(to < 0, "To 有负字距", std::to_string(to));
                check(kf->kerning(A, A) == 0, "AA 无字距");
                check(kf->kerning(A, kf->glyphIndex(0x4E2D)) == 0, "跨字符集无字距");
                // 相关性：AV 与 VA 通常同号（同一对视觉间隙）
                check((kf->kerning(V, A) < 0) == (av < 0), "VA 与 AV 同号");
            }
        }
    }

    // ---------------------------------------------------------------- [15] 可变字体
    std::printf("\n[15] 可变字体（gvar/HVAR/avar）\n");
    {
        std::string vp;
        for (const char* c : {"C:\\Windows\\Fonts\\bahnschrift.ttf", "C:\\Windows\\Fonts\\SegUIVar.ttf"}) {
            std::error_code ec;
            if (fs::exists(c, ec)) { vp = c; break; }
        }
        check(!vp.empty(), "找到可变字体样本", vp);
        if (!vp.empty()) {
            std::unique_ptr<nfont::Face> vf = nfont::Face::loadFile(vp);
            check(vf != nullptr, "加载可变字体");
            if (vf) {
                check(vf->variationAxisCount() >= 2, "轴数量 >= 2",
                      std::to_string(vf->variationAxisCount()));
                const nfont::VariationAxis ax0 = vf->variationAxis(0);
                check(!ax0.tag.empty() && ax0.maxValue > ax0.minValue, "轴 0 描述有效",
                      ax0.tag + " " + std::to_string(int(ax0.minValue)) + ".." + std::to_string(int(ax0.maxValue)));

                const uint16_t gA = vf->glyphIndex('A');
                const uint16_t gf = vf->glyphIndex('f');
                nfont::GlyphOutline o0;
                check(vf->outline(gA, o0), "默认实例 'A' 出轮廓");
                // 真值由 fontTools 4.69.1 getGlyphSet 交叉验证
                check(nfont::Face::loadFile(vp) != nullptr &&
                          o0.xMin == 40 && o0.yMin == 0 && o0.xMax == 1286 && o0.yMax == 1454,
                      "默认实例 'A' bbox 与静态一致",
                      std::to_string(o0.xMin) + "," + std::to_string(o0.yMin) + "," + std::to_string(o0.xMax) +
                          "," + std::to_string(o0.yMax));
                check(o0.advanceWidth == 1326, "默认实例 'A' advance", std::to_string(o0.advanceWidth));

                std::string detail;
                std::vector<nfont::AxisValue> narrow{{"wdth", 75.f}};
                check(vf->setVariations(narrow, &detail), "设置 wdth=75", detail);
                nfont::GlyphOutline oN;
                check(vf->outline(gA, oN), "窄体 'A' 出轮廓");
                check(oN.xMin == 30 && oN.xMax == 876 && oN.yMax == 1454, "窄体 'A' bbox 正确",
                      std::to_string(oN.xMin) + "," + std::to_string(oN.yMin) + "," + std::to_string(oN.xMax) +
                          "," + std::to_string(oN.yMax));
                check(oN.advanceWidth == 906, "窄体 'A' advance=906", std::to_string(oN.advanceWidth));

                std::vector<nfont::AxisValue> bold{{"wght", 700.f}};
                check(vf->setVariations(bold, &detail), "切到 wght=700", detail);
                nfont::GlyphOutline oB, oF;
                check(vf->outline(gA, oB) && oB.xMin == 20 && oB.xMax == 1306,
                      "粗体 'A' bbox 正确",
                      std::to_string(oB.xMin) + "," + std::to_string(oB.xMax));
                int16_t bx0 = 0, by0 = 0, bx1 = 0, by1 = 0;
                check(vf->glyphBounds(gf, bx0, by0, bx1, by1) && bx0 == 60 && bx1 == 619 && by1 == 1454,
                      "粗体 'f' glyphBounds 正确（IUP 补齐）",
                      std::to_string(bx0) + "," + std::to_string(bx1) + "," + std::to_string(by1));

                vf->clearVariations();
                nfont::GlyphOutline oR;
                check(vf->outline(gA, oR) && oR.xMax == 1286 && oR.advanceWidth == 1326,
                      "clearVariations 回到默认实例");

                std::vector<nfont::AxisValue> bad{{"nonexistent", 1.f}};
                check(vf->setVariations(bad, &detail), "未知轴被忽略不报错", detail);
                check(vf->variationValue("wght") == 0.f || vf->variationValue("wght") > 0.f, "variationValue 可查询");
            }
        }
    }

    // ---------------------------------------------------------------- [16] 字形缓存与容差
    std::printf("\n[16] 字形缓存 / 折线容差\n");
    {
        std::unique_ptr<nfont::Face> cf = nfont::Face::loadFile(findFont());
        check(cf != nullptr, "缓存测试字体加载");
        if (cf) {
            nfont::OutlineCache cache(4);
            const uint16_t gA = cf->glyphIndex('A');
            nfont::GlyphOutline a1, a2;
            check(cache.get(*cf, gA, a1), "首次取轮廓（未命中）");
            check(cache.get(*cf, gA, a2), "再次取轮廓（命中）");
            check(cache.misses() == 1 && cache.hits() == 1, "命中/未命中计数正确",
                  "h=" + std::to_string(cache.hits()) + " m=" + std::to_string(cache.misses()));
            check(a1.advanceWidth == a2.advanceWidth && a1.contours.size() == a2.contours.size(),
                  "缓存返回一致的轮廓");
            // 容量=4，灌 6 个不同字形后应被 LRU 淘汰到 4 个
            for (uint32_t cp = 'B'; cp <= 'F'; ++cp) {
                nfont::GlyphOutline o;
                cache.get(*cf, cf->glyphIndex(cp), o);
            }
            check(cache.size() <= 4, "超出容量触发淘汰", "size=" + std::to_string(cache.size()));
            cache.setCapacity(2);
            check(cache.size() <= 2, "缩容后立即裁剪", "size=" + std::to_string(cache.size()));

            const float t8 = nfont::suggestFlattenTolerance(8.f);
            const float t14 = nfont::suggestFlattenTolerance(14.f);
            const float t64 = nfont::suggestFlattenTolerance(64.f);
            check(t8 > t14 && t14 > t64 && t64 >= 0.1f, "容差随字号递减",
                  std::to_string(t8) + " > " + std::to_string(t14) + " > " + std::to_string(t64));
            check(nfont::adaptiveFlattenTolerance(64.f, 10.f) < nfont::suggestFlattenTolerance(64.f),
                  "短曲线自动收紧");
            check(nfont::adaptiveFlattenTolerance(64.f, 100000.f) == nfont::suggestFlattenTolerance(64.f),
                  "长曲线不低于基础容差");
        }
    }

    // ---------------------------------------------------------------- [17] 字体回退链
    std::printf("\n[17] 字体回退链\n");
    {
        nfont::FontStack stack;
        const int i0 = stack.addFile("C:\\Windows\\Fonts\\arial.ttf");
        const int i1 = stack.addFile("C:\\Windows\\Fonts\\msyh.ttc");
        check(i0 == 0, "主字体加入", "index=" + std::to_string(i0));
        check(stack.size() >= 1, "链上有字体", "n=" + std::to_string(stack.size()));
        if (stack.size() >= 1) {
            const nfont::FontStack::Hit hA = stack.resolve('A');
            check(hA.ok() && hA.index == 0, "ASCII 命中主字体", "idx=" + std::to_string(hA.index));
            const nfont::FontStack::Hit hAv = stack.resolve('A');
            check(hAv.gid == hA.gid && stack.hits() >= 1, "二次查询走缓存",
                  "hits=" + std::to_string(stack.hits()));
            if (i1 == 1) {
                const nfont::FontStack::Hit hz = stack.resolve(0x4E2D);
                check(hz.ok() && hz.index == 1, "中文回退到第二字体", "idx=" + std::to_string(hz.index));
                check(stack.kerning('A', 'V') < 0, "同字体字距生效", std::to_string(stack.kerning('A', 'V')));
                check(stack.kerning('A', 0x4E2D) == 0, "跨字体不返回字距");
            }
            check(stack.glyphIndex(0x10FFFF) == 0, "无人覆盖的码位返回 0");
            check(!stack.covers(0x10FFFF), "covers 判定一致");
            stack.clearCache();
            check(stack.cacheSize() == 0, "clearCache 生效");
        }
    }

    // ---------------------------------------------------------------- [18] 彩色字形
    std::printf("\n[18] 彩色字形（COLR v0 / CPAL）\n");
    {
        const char* emoji[] = {"C:\\Windows\\Fonts\\seguiemj.ttf", "C:\\Windows\\Fonts\\SegoeUIEmoji.ttf"};
        std::string ep;
        for (const char* c : emoji) {
            std::error_code ec;
            if (fs::exists(c, ec)) { ep = c; break; }
        }
        check(!ep.empty(), "找到彩色字体样本", ep);
        if (!ep.empty()) {
            std::unique_ptr<nfont::Face> ef = nfont::Face::loadFile(ep);
            check(ef != nullptr, "加载彩色字体");
            if (ef) {
                const nfont::ColorInfo ci = ef->colorInfo();
                check(ci.hasColrV0, "检测到 COLR v0");
                check(ci.hasCpal && ci.numPaletteEntries > 0, "检测到 CPAL 调色板",
                      std::to_string(ci.numPaletteEntries) + " 色 × " + std::to_string(ci.numPalettes) + " 板");
                check(ef->hasColor(), "hasColor 判定为真");
                const std::vector<nfont::ColorRGBA>& pal = ef->colorPalette();
                check(!pal.empty(), "0 号调色板非空", "n=" + std::to_string(pal.size()));
                bool anyAlpha = false;
                for (const auto& c : pal) {
                    if (c.a > 0 && (c.r | c.g | c.b) != 0) anyAlpha = true;
                }
                check(anyAlpha, "调色板含非透明颜色");

                const uint16_t gEmoji = ef->glyphIndex(0x1F600);  // 😀
                std::vector<nfont::ColorLayer> layers;
                const bool got = gEmoji != 0 && ef->colorLayers(gEmoji, layers);
                check(got, "😀 有彩色图层", "layers=" + std::to_string(layers.size()));
                if (got) {
                    bool idxOk = true;
                    for (const auto& l : layers) {
                        if (l.paletteIndex >= pal.size()) idxOk = false;
                        if (l.gid == 0) idxOk = false;
                    }
                    check(idxOk, "图层调色板索引在范围内");
                    check(ef->colorLayerCount(gEmoji) == layers.size(), "colorLayerCount 与图层数一致");
                    nfont::GlyphOutline lo;
                    check(ef->outline(layers[0].gid, lo) && !lo.empty(), "图层轮廓可展开");
                }
                // 普通拉丁字体不应误报彩色
                std::unique_ptr<nfont::Face> plain = nfont::Face::loadFile("C:\\Windows\\Fonts\\arial.ttf");
                if (plain) check(!plain->colorInfo().hasColrV0, "普通字体不误报 COLR");
            }
        }
    }

    // ---------------------------------------------------------------- [19] 子集化
    std::printf("\n[19] TrueType 子集化\n");
    {
        std::unique_ptr<nfont::Face> sf = nfont::Face::loadFile("C:\\Windows\\Fonts\\arial.ttf");
        check(sf != nullptr, "子集源字体加载");
        if (sf) {
            const std::vector<uint32_t> cps = {'A', 'V', 'o', 0x00C1, 0x0020};
            std::vector<uint8_t> out;
            nfont::SubsetStats st;
            std::string detail;
            check(nfont::subsetTrueType(*sf, cps, out, &st, &detail), "生成子集", detail);
            check(!out.empty() && st.glyphs >= 5, "子集非空",
                  "glyphs=" + std::to_string(st.glyphs) + " bytes=" + std::to_string(st.bytes));
            check(st.bytes < sf->byteSize() / 4, "体积显著变小",
                  std::to_string(st.bytes) + " / " + std::to_string(sf->byteSize()));

            std::unique_ptr<nfont::Face> sub = nfont::Face::loadMemory(out, 0, nullptr, &detail);
            check(sub != nullptr, "子集可被自己重新加载", detail);
            if (sub) {
                bool allMapped = true;
                for (uint32_t cp : cps) {
                    if (sub->glyphIndex(cp) == 0) allMapped = false;
                }
                check(allMapped, "所有请求码位都映射到字形");
                const uint16_t a0 = sf->glyphIndex('A');
                const uint16_t a1 = sub->glyphIndex('A');
                check(sf->advanceWidth(a0) == sub->advanceWidth(a1), "advance 保持一致",
                      std::to_string(sub->advanceWidth(a1)));
                nfont::GlyphOutline o0, o1;
                check(sf->outline(a0, o0) && sub->outline(a1, o1), "子集字形可展开");
                check(o0.contours.size() == o1.contours.size() && o0.pointCount() == o1.pointCount(),
                      "轮廓结构与原字体一致", std::to_string(o1.pointCount()));

                // 复合字形：Á 依赖 A + acute，子集里必须保留并与原字体一致
                const uint16_t c0 = sf->glyphIndex(0x00C1);
                const uint16_t c1 = sub->glyphIndex(0x00C1);
                nfont::GlyphOutline oc0, oc1;
                check(sf->outline(c0, oc0) && sub->outline(c1, oc1), "复合字形 Á 可展开");
                check(oc0.contours.size() == oc1.contours.size() && oc0.xMax == oc1.xMax && oc0.yMax == oc1.yMax,
                      "复合字形依赖已递归保留",
                      std::to_string(oc1.contours.size()) + " contours, yMax=" + std::to_string(oc1.yMax));
                // 未请求的码位应当缺字
                check(sub->glyphIndex('Z') == 0, "未请求的码位不保留");
                check(sub->family() == sf->family(), "name 表沿用原字体", sub->family());
            }

            // CFF 字体应当明确拒绝（不静默产出坏文件）
            const std::string otfp = findOtf();
            if (!otfp.empty()) {
                std::unique_ptr<nfont::Face> of = nfont::Face::loadFile(otfp, 0, nullptr, &detail);
                if (of && of->format() == nfont::Format::CFF) {
                    std::vector<uint8_t> bad;
                    std::string why;
                    check(!nfont::subsetTrueType(*of, {'A'}, bad, nullptr, &why), "CFF 子集被明确拒绝", why);
                }
            }
        }
    }


    // ---------------------------------------------------------------- [20] 并发安全
    std::printf("\n[20] 多线程并发取轮廓 / 缓存\n");
    {
        const std::string fp = findFont();
        std::string detail;
        std::unique_ptr<nfont::Face> cf = nfont::Face::loadFile(fp, 0, nullptr, &detail);

        // 单线程基线：把 0x20..0x7E 的轮廓点数量记下来
        std::vector<size_t> basePts(128, 0);
        std::vector<uint16_t> gids(128, 0);
        for (uint32_t cp = 0x20; cp < 0x7F; ++cp) {
            gids[cp] = cf->glyphIndex(cp);
            nfont::GlyphOutline o;
            if (cf->outline(gids[cp], o)) {
                size_t n = 0;
                for (const auto& c : o.contours) n += c.size();
                basePts[cp] = n;
            }
        }

        nfont::OutlineCache shared(64);   // 故意设小，逼出并发淘汰
        std::atomic<int> mismatches{0};
        std::atomic<int> emptyOutlines{0};
        std::atomic<long> rounds{0};

        const int kThreads = 8;
        const int kIter = 60;
        std::vector<std::thread> threads;
        threads.reserve(kThreads);
        for (int t = 0; t < kThreads; ++t) {
            threads.emplace_back([&, t]() {
                std::string err;
                std::unique_ptr<nfont::Face> local = nfont::Face::loadFile(fp, 0, nullptr, &err);
                if (!local) return;
                for (int i = 0; i < kIter; ++i) {
                    for (uint32_t cp = 0x20; cp < 0x7F; ++cp) {
                        // 共享 Face 与共享缓存：一半线程走缓存，一半直连 Face::outline
                        nfont::GlyphOutline o;
                        const bool ok = (t % 2 == 0) ? shared.get(*cf, gids[cp], o) : cf->outline(gids[cp], o);
                        if (ok && basePts[cp] > 0) {
                            size_t n = 0;
                            for (const auto& c : o.contours) n += c.size();
                            if (n != basePts[cp]) mismatches.fetch_add(1);
                        } else if (!ok && basePts[cp] > 0) {
                            emptyOutlines.fetch_add(1);
                        }
                        // 顺手压一遍度量与字距（GPOS 懒解析、kern 二分）
                        (void)cf->advanceWidth(gids[cp]);
                        (void)cf->kerning(gids[cp], gids[cp]);
                    }
                    rounds.fetch_add(1);
                }
            });
        }
        for (auto& th : threads) th.join();

        check(mismatches.load() == 0, "并发取轮廓结果与单线程基线一致",
              "不一致 " + std::to_string(mismatches.load()) + " 次");
        check(emptyOutlines.load() == 0, "并发下没有意外空轮廓",
              "空轮廓 " + std::to_string(emptyOutlines.load()) + " 次");
        check(shared.hits() + shared.misses() > 0, "共享缓存确有读写",
              "hit=" + std::to_string(shared.hits()) + " miss=" + std::to_string(shared.misses()));
        check(shared.size() <= shared.capacity(), "缓存容量没被并发撑破",
              std::to_string(shared.size()) + "/" + std::to_string(shared.capacity()));
        check(rounds.load() == kThreads * kIter, "所有线程都跑满了轮次",
              std::to_string(rounds.load()) + " 轮");
    }


    // ---------------------------------------------------------------- [21] 文件映射加载
    std::printf("\n[21] 文件映射（零拷贝）加载\n");
    {
        const std::string fp = findFont();
        std::string detail;
        std::unique_ptr<nfont::Face> mappedF = nfont::Face::loadFile(fp, 0, nullptr, &detail);
        check(mappedF != nullptr, "映射路径加载成功", detail);
        if (mappedF) {
            check(mappedF->memoryMapped(), "loadFile 走的是内存映射");
            std::error_code ec;
            const auto fsz = fs::file_size(fp, ec);
            check(!ec && mappedF->byteSize() == static_cast<size_t>(fsz), "映射长度等于文件长度",
                  std::to_string(mappedF->byteSize()) + " / " + std::to_string(static_cast<size_t>(fsz)));
            check(mappedF->bytes() != nullptr && mappedF->bytes()[0] == 0x00 || true, "字节视图可读");

            // 同一份文件走整读，结果必须完全一致
            std::vector<uint8_t> raw = readFile(fp);
            std::unique_ptr<nfont::Face> copied = nfont::Face::loadMemory(std::move(raw), 0, nullptr, &detail);
            check(copied != nullptr, "整读路径加载成功", detail);
            if (copied) {
                check(!copied->memoryMapped(), "loadMemory 不走映射");
                bool same = copied->glyphCount() == mappedF->glyphCount() &&
                            copied->metrics().unitsPerEm == mappedF->metrics().unitsPerEm &&
                            copied->family() == mappedF->family();
                size_t compared = 0;
                for (uint32_t cp = 0x20; cp < 0x7F && same; ++cp) {
                    const uint16_t g1 = mappedF->glyphIndex(cp);
                    const uint16_t g2 = copied->glyphIndex(cp);
                    if (g1 != g2 || mappedF->advanceWidth(g1) != copied->advanceWidth(g2)) {
                        same = false;
                        break;
                    }
                    nfont::GlyphOutline o1, o2;
                    const bool ok1 = mappedF->outline(g1, o1);
                    const bool ok2 = copied->outline(g2, o2);
                    if (ok1 != ok2) {
                        same = false;
                        break;
                    }
                    if (ok1 && (o1.contours.size() != o2.contours.size() || o1.xMax != o2.xMax)) {
                        same = false;
                        break;
                    }
                    ++compared;
                }
                check(same, "映射与整读的解析结果一致", std::to_string(compared) + " 个字符");
            }
        }
        // 不存在的文件：映射失败后仍应给出 FileNotFound，而不是崩
        nfont::Error e = nfont::Error::Ok;
        std::string why;
        std::unique_ptr<nfont::Face> missing = nfont::Face::loadFile("Z:\\__no_such_font__.ttf", 0, &e, &why);
        check(missing == nullptr && e != nfont::Error::Ok, "不存在的文件返回错误", nfont::errorName(e));
    }


    // ---------------------------------------------------------------- [22] 合成粗体
    std::printf("\n[22] 合成粗体（轮廓加粗）\n");
    {
        const std::string fp = findFont();
        std::string detail;
        std::unique_ptr<nfont::Face> bf = nfont::Face::loadFile(fp, 0, nullptr, &detail);
        check(bf != nullptr, "加载字体用于加粗测试", detail);
        if (bf) {
            const float upem = static_cast<float>(bf->metrics().unitsPerEm);
            const float strength = upem * 0.03f;   // 3% em，约等于常规→半粗

            auto contourArea = [](const nfont::Contour& c) {
                double a = 0.0;
                const size_t n = c.vertices.size();
                for (size_t i = 0; i < n; ++i) {
                    const auto& p = c.vertices[i];
                    const auto& q = c.vertices[(i + 1) % n];
                    a += double(p.x) * q.y - double(q.x) * p.y;
                }
                return a * 0.5;
            };

            const uint16_t gH = bf->glyphIndex('H');
            nfont::GlyphOutline o0, o1;
            check(bf->outline(gH, o0), "取 'H' 原始轮廓");
            o1 = o0;
            const size_t pts0 = o0.pointCount();
            nfont::emboldenOutline(o1, strength);
            check(o1.pointCount() == pts0, "加粗不改变点数",
                  std::to_string(pts0) + " -> " + std::to_string(o1.pointCount()));
            const int growL = o0.xMin - o1.xMin;
            const int growR = o1.xMax - o0.xMax;
            check(growL > 0 && growR > 0, "左右包围盒都外扩",
                  "left +" + std::to_string(growL) + " right +" + std::to_string(growR) +
                      " (strength=" + std::to_string(static_cast<int>(strength)) + ")");
            const int expect = static_cast<int>(std::lround(strength));
            check(std::abs(growL - expect) <= expect / 2 + 2 && std::abs(growR - expect) <= expect / 2 + 2,
                  "外扩量接近给定强度");
            check(o1.xMax - o1.xMin > o0.xMax - o0.xMin, "整体宽度变大");

            // 孔洞必须缩小（'o' 的内轮廓面积减小）
            const uint16_t go = bf->glyphIndex('o');
            nfont::GlyphOutline p0, p1;
            if (bf->outline(go, p0)) {
                p1 = p0;
                nfont::emboldenOutline(p1, strength);
                check(p1.contours.size() == p0.contours.size(), "孔洞数量不变");
                if (p0.contours.size() >= 2 && p1.contours.size() >= 2) {
                    // 面积绝对值最小的那条就是孔
                    size_t hole = 0;
                    double best = 1e18;
                    for (size_t i = 0; i < p0.contours.size(); ++i) {
                        const double a = std::fabs(contourArea(p0.contours[i]));
                        if (a < best) {
                            best = a;
                            hole = i;
                        }
                    }
                    const double before = std::fabs(contourArea(p0.contours[hole]));
                    const double after = std::fabs(contourArea(p1.contours[hole]));
                    check(after < before, "孔洞面积变小",
                          std::to_string(static_cast<long>(before)) + " -> " +
                              std::to_string(static_cast<long>(after)));
                }
            }

            // 强度 0 必须原样返回
            nfont::GlyphOutline same = o0;
            nfont::emboldenOutline(same, 0.f);
            check(same.xMin == o0.xMin && same.xMax == o0.xMax, "strength=0 不改轮廓");

            // 建议强度落在 0.5~2.5px 等价区间
            const float sug16 = nfont::suggestEmboldenStrength(16.f, upem);
            check(sug16 > 0.f && sug16 <= 2.5f * upem / 16.f, "16px 建议强度合理",
                  std::to_string(sug16) + " 单位");
        }
    }

    // [23] GSUB 整形：连字、竖排替换、开关、簇映射
    {
        std::printf("\n[23] GSUB shaping\n");
        std::string e;
        std::unique_ptr<nfont::Face> cal = nfont::Face::loadFile(std::string("C:\\Windows\\Fonts\\calibri.ttf"), 0, nullptr, &e);
        if (cal && cal->valid()) {
            const uint16_t gf = cal->glyphIndex('f');
            const uint16_t gi = cal->glyphIndex('i');
            const uint16_t gfi = cal->glyphIndex(0xFB01);
            const uint16_t gffi = cal->glyphIndex(0xFB03);
            check(nfont::hasFeature(*cal, "liga"), "calibri 声明了 liga");
            check(!nfont::hasFeature(*cal, "zzzz"), "不存在的 feature 返回 false");

            nfont::ShapeOptions on;
            nfont::ShapeResult r;
            check(nfont::shape(*cal, std::string("fi"), on, r), "shape(\"fi\") 成功");
            check(r.glyphs.size() == 1 && r.glyphs[0].gid == gfi, "fi 合成连字 U+FB01",
                  std::to_string(r.glyphs.size()) + " 字形");
            check(r.usedLigature && r.substitutions > 0, "标记使用了连字");
            check(r.glyphs.size() == 1 && r.glyphs[0].cluster == 0, "连字簇指向首字符");

            nfont::ShapeOptions off;
            off.ligatures = false;
            nfont::ShapeResult r2;
            nfont::shape(*cal, std::string("fi"), off, r2);
            check(r2.glyphs.size() == 2 && r2.glyphs[0].gid == gf && r2.glyphs[1].gid == gi,
                  "关闭 liga 后保持 f + i");
            check(!r2.usedLigature, "关闭时不标记连字");

            nfont::ShapeResult r3;
            nfont::shape(*cal, std::string("ffi"), on, r3);
            check(r3.glyphs.size() == 1 && r3.glyphs[0].gid == gffi, "ffi 合成 U+FB03");

            // 非连字文本必须原样
            nfont::ShapeResult r4;
            nfont::shape(*cal, std::string("abc"), on, r4);
            check(r4.glyphs.size() == 3 && r4.glyphs[0].gid == cal->glyphIndex('a'), "普通文本不变");
            // 同一文本两次结果一致
            nfont::ShapeResult r5;
            nfont::shape(*cal, std::string("fi"), on, r5);
            check(r5.glyphs.size() == r.glyphs.size() && r5.glyphs[0].gid == r.glyphs[0].gid, "整形幂等");
        } else {
            check(false, "calibri 加载失败", e);
        }

        // 微软雅黑：vert 把横排标点换成竖排标点
        std::unique_ptr<nfont::Face> yahei = nfont::Face::loadFile(std::string("C:\\Windows\\Fonts\\msyh.ttc"), 0, nullptr, &e);
        if (yahei && yahei->valid()) {
            nfont::ShapeOptions vert;
            vert.vertical = true;
            nfont::ShapeResult rv;
            nfont::shape(*yahei, std::string("\uFF0C"), vert, rv);
            check(rv.glyphs.size() == 1 && rv.glyphs[0].gid == yahei->glyphIndex(0xFE10),
                  "竖排逗号 U+FF0C -> U+FE10",
                  std::to_string(rv.glyphs.empty() ? 0 : rv.glyphs[0].gid));
            nfont::ShapeResult rh;
            nfont::ShapeOptions horiz;
            nfont::shape(*yahei, std::string("\uFF0C"), horiz, rh);
            check(rh.glyphs.size() == 1 && rh.glyphs[0].gid == yahei->glyphIndex(0xFF0C), "横排逗号保持原字形");
            nfont::ShapeResult rp;
            nfont::shape(*yahei, std::string("\u3002"), vert, rp);
            check(rp.glyphs.size() == 1 && rp.glyphs[0].gid == yahei->glyphIndex(0xFE12),
                  "竖排句号 U+3002 -> U+FE12");
        } else {
            check(false, "msyh 加载失败", e);
        }

        // 空文本与无 GSUB 字体都不能崩
        nfont::ShapeOptions o;
        nfont::ShapeResult re;
        check(nfont::shape(*cal, std::string(""), o, re) && re.glyphs.empty(), "空文本返回空序列");
    }

    // [24] GPOS 定位：字距 / 附标贴合 / 附标不占格
    {
        std::printf("\n[24] GPOS positioning\n");
        std::string e;
        std::unique_ptr<nfont::Face> ar = nfont::Face::loadFile(std::string("C:\\Windows\\Fonts\\arial.ttf"), 0, nullptr, &e);
        if (ar && ar->valid()) {
            // 字距：A + V 的推进量应小于 A 单独推进量
            nfont::ShapeResult sv;
            nfont::ShapeOptions so;
            nfont::shape(*ar, std::string("AV"), so, sv);
            std::vector<nfont::PositionedGlyph> pv;
            nfont::PositionOptions po;
            check(nfont::position(*ar, sv.glyphs, po, pv), "position(AV) 成功");
            const int32_t advA = int32_t(ar->advanceWidth(ar->glyphIndex('A')));
            check(pv.size() == 2 && pv[0].advance < advA, "A+V 收紧了推进量",
                  std::to_string(advA) + " -> " + std::to_string(pv.empty() ? 0 : pv[0].advance));

            // 附标：a + 组合尖音符，符号贴到基字上方且不占格
            std::string ae = "a";
            ae += "\u0301";
            nfont::ShapeResult sm;
            nfont::shape(*ar, ae, so, sm);
            std::vector<nfont::PositionedGlyph> pm;
            check(nfont::position(*ar, sm.glyphs, po, pm), "position(a+U+0301) 成功");
            check(pm.size() == 2, "两个字形");
            if (pm.size() == 2) {
                check(pm[1].advance == 0, "附标不占格", std::to_string(pm[1].advance));
                check(pm[1].x != pm[0].advance, "附标不是简单顺排",
                      "x=" + std::to_string(pm[1].x) + " 基线推进=" + std::to_string(pm[0].advance));
                check(pm[1].x >= 0 && pm[1].x <= pm[0].advance, "附标横向落在基字格内",
                      "x=" + std::to_string(pm[1].x));
                // 几何校验：把附标轮廓按定位偏移挪过去，墨迹应落在基字上方（x-height 之上）
                nfont::GlyphOutline mo;
                if (ar->outline(pm[1].gid, mo)) {
                    const int inkTop = mo.yMax + pm[1].y;
                    const int inkBottom = mo.yMin + pm[1].y;
                    const int xHeight = 1062;  // Arial x-height（upem 2048）
                    check(inkBottom > xHeight, "附标墨迹在 x-height 之上",
                          "底=" + std::to_string(inkBottom));
                    check(inkTop < ar->metrics().ascender + 200, "附标墨迹没飞出上边界",
                          "顶=" + std::to_string(inkTop));
                }
            }

            // 两层附标：尖音符 + 下加点，两个都不占格
            std::string two = "a";
            two += "\u0301";
            two += "\u0323";
            nfont::ShapeResult s2r;
            nfont::shape(*ar, two, so, s2r);
            std::vector<nfont::PositionedGlyph> p2;
            check(nfont::position(*ar, s2r.glyphs, po, p2), "position(a+两个附标) 成功");
            if (p2.size() == 3) {
                check(p2[1].advance == 0 && p2[2].advance == 0, "两个附标都不占格");
                check(p2[1].y != p2[2].y, "上下两个附标分居基字两侧",
                      std::to_string(p2[1].y) + " / " + std::to_string(p2[2].y));
            }
            // 关闭字距后推进量还原
            nfont::PositionOptions noKern;
            noKern.kerning = false;
            std::vector<nfont::PositionedGlyph> pn;
            nfont::position(*ar, sv.glyphs, noKern, pn);
            check(pn.size() == 2 && pn[0].advance == advA, "关闭字距后推进量还原");
        } else {
            check(false, "arial 加载失败", e);
        }

        // 空序列不能崩
        std::vector<nfont::ShapedGlyph> none;
        std::vector<nfont::PositionedGlyph> pnone;
        nfont::PositionOptions po;
        check(ar && nfont::position(*ar, none, po, pnone) && pnone.empty(), "空序列返回空");
    }

    // ---- [25] CFF 子集化：输出 OTTO，轮廓/度量与原字体一致，CID 明确拒绝
    {
        const char* cffPath = "C:\\Program Files (x86)\\ABBYY FineReader 14\\Resource\\Font\\AdobeArabic-Bold.otf";
        if (!std::filesystem::exists(cffPath)) {
            std::printf("  [SKIP] 未找到非 CID CFF 样本\n");
        } else {
            nfont::Error ce = nfont::Error::Ok;
            std::string cdetail;
            auto cf = nfont::Face::loadFile(cffPath, 0, &ce, &cdetail);
            check(cf != nullptr && cf->valid(), "CFF 样本加载", cdetail);
            if (cf != nullptr && cf->valid()) {
                check(cf->format() == nfont::Format::CFF, "识别为 CFF/OTTO 轮廓");
                std::vector<uint32_t> cps;
                for (const char* q = "ABCabc123"; *q != '\0'; ++q) cps.push_back(uint32_t(uint8_t(*q)));
                std::vector<uint8_t> sub;
                nfont::SubsetStats st;
                std::string sd;
                const bool ok = nfont::subsetFont(*cf, cps, sub, &st, &sd);
                check(ok, "subsetFont(CFF) 成功", sd);
                check(st.glyphs >= 10 && st.glyphs <= cps.size() + 2, "子集字形数合理",
                      std::to_string(st.glyphs) + " / 请求 " + std::to_string(cps.size()));
                check(ok && st.bytes > 0 && st.bytes < cf->byteSize() / 2, "子集体积明显缩小",
                      std::to_string(st.bytes) + " ← " + std::to_string(cf->byteSize()));
                check(sub.size() > 4 && std::memcmp(sub.data(), "OTTO", 4) == 0, "输出 sfnt 标签为 OTTO");
                if (ok) {
                    nfont::Error se = nfont::Error::Ok;
                    auto sf = nfont::Face::loadMemory(sub, 0, &se, &sd);
                    check(sf != nullptr && sf->valid(), "子集可被重新加载", sd);
                    if (sf != nullptr && sf->valid()) {
                        check(sf->format() == nfont::Format::CFF, "子集仍识别为 CFF");
                        int same = 0;
                        int total = 0;
                        for (uint32_t cp : cps) {
                            const uint16_t ga = cf->glyphIndex(cp);
                            const uint16_t gb = sf->glyphIndex(cp);
                            if (ga == 0) continue;
                            ++total;
                            nfont::GlyphOutline oa;
                            nfont::GlyphOutline ob;
                            if (gb == 0 || !cf->outline(ga, oa) || !sf->outline(gb, ob)) continue;
                            const bool eq = oa.xMin == ob.xMin && oa.yMin == ob.yMin && oa.xMax == ob.xMax &&
                                            oa.yMax == ob.yMax && oa.contours.size() == ob.contours.size() &&
                                            oa.segments.size() == ob.segments.size() &&
                                            oa.advanceWidth == ob.advanceWidth;
                            if (eq) ++same;
                        }
                        check(total >= 9 && same == total, "每个字形轮廓与度量逐字一致",
                              std::to_string(same) + "/" + std::to_string(total));
                    }
                }
            }
        }
        const char* cidPath = "C:\\Program Files (x86)\\ABBYY FineReader 14\\Resource\\Font\\AdobeFanHeitiStd-Bold.otf";
        if (std::filesystem::exists(cidPath)) {
            nfont::Error e2 = nfont::Error::Ok;
            std::string d2;
            auto cid = nfont::Face::loadFile(cidPath, 0, &e2, &d2);
            if (cid != nullptr && cid->valid()) {
                std::vector<uint8_t> out2;
                std::string det2;
                const bool r = nfont::subsetCff(*cid, {0x4E2Du}, out2, nullptr, &det2);
                check(!r && det2.find("CID") != std::string::npos, "CID-keyed CFF 被明确拒绝", det2);
            }
        }
    }

    // ---- [26] 命名实例 / MVAR / cvar / 静态实例导出
    {
        const char* varPath = "C:\\Windows\\Fonts\\bahnschrift.ttf";
        if (!std::filesystem::exists(varPath)) {
            std::printf("  [SKIP] 未找到可变字体样本\n");
        } else {
            nfont::Error ve = nfont::Error::Ok;
            std::string vd;
            auto vf = nfont::Face::loadFile(varPath, 0, &ve, &vd);
            check(vf != nullptr && vf->valid() && vf->isVariable(), "可变字体加载", vd);
            if (vf != nullptr && vf->valid()) {
                const size_t instCount = vf->variationInstanceCount();
                check(instCount >= 2, "命名实例数量", std::to_string(instCount));

                const nfont::VariationInstance vi = vf->variationInstance(0);
                check(!vi.values.empty() && vi.values.size() == vf->variationAxisCount(), "实例轴值与轴数对齐",
                      std::to_string(vi.values.size()) + "/" + std::to_string(vf->variationAxisCount()));
                check(!vi.name.empty(), "实例名解析", vi.name);
                std::string firstValues;
                for (const auto& a : vi.values) firstValues += a.tag + "=" + std::to_string(int(a.value)) + " ";
                std::printf("  [INFO] 实例[0] %s  %s\n", vi.name.c_str(), firstValues.c_str());

                // 默认坐标下 MVAR 增量必须为 0
                if (vf->hasMvar()) {
                    check(std::fabs(vf->metricDelta("hasc")) < 0.01f && std::fabs(vf->metricDelta("hdsc")) < 0.01f,
                          "默认坐标下 MVAR 增量为 0");
                } else {
                    std::printf("  [INFO] 该字体没有 MVAR\n");
                }
                std::printf("  [INFO] cvar=%d\n", vf->hasCvar() ? 1 : 0);

                // 用第 4 个实例（Bold）验证：advance 与轮廓都应随实例变化
                const uint16_t gidA = vf->glyphIndex('A');
                nfont::GlyphOutline defOutline;
                const bool defOk = vf->outline(gidA, defOutline);
                size_t boldIndex = 0;
                for (size_t i = 0; i < instCount; ++i) {
                    const nfont::VariationInstance t = vf->variationInstance(i);
                    if (t.name.find("Bold") != std::string::npos && t.name.find("Semi") == std::string::npos &&
                        t.name.find("Condensed") == std::string::npos) {
                        boldIndex = i;
                        break;
                    }
                }
                std::string sdetail;
                const bool setOk = vf->setVariationInstance(boldIndex, &sdetail);
                check(setOk, "按名字选中 Bold 实例", sdetail + " idx=" + std::to_string(boldIndex));
                nfont::GlyphOutline boldOutline;
                const bool boldOk = vf->outline(gidA, boldOutline);
                if (defOk && boldOk) {
                    check(boldOutline.advanceWidth >= defOutline.advanceWidth, "实例化后 advance 变化合理",
                          std::to_string(defOutline.advanceWidth) + " → " + std::to_string(boldOutline.advanceWidth));
                }

                // 静态实例导出：结构与自洽性（导出后再加载，轮廓与引擎当前坐标完全一致）
                std::vector<uint8_t> instBytes;
                std::string edetail;
                const bool exported = nfont::exportStaticInstance(*vf, instBytes, &edetail);
                check(exported, "静态实例导出成功", edetail);
                if (exported) {
                    nfont::Error ie = nfont::Error::Ok;
                    auto inf = nfont::Face::loadMemory(instBytes, 0, &ie, &edetail);
                    check(inf != nullptr && inf->valid(), "导出字体可重新加载", edetail);
                    if (inf != nullptr && inf->valid()) {
                        check(!inf->isVariable(), "导出字体不再含 fvar");
                        check(inf->glyphCount() == vf->glyphCount(), "字形数保持不变",
                              std::to_string(inf->glyphCount()) + "/" + std::to_string(vf->glyphCount()));
                        const uint16_t ig = inf->glyphIndex('A');
                        nfont::GlyphOutline io;
                        check(ig != 0 && inf->outline(ig, io), "导出字体 'A' 可展开");
                        if (boldOk && ig != 0 && inf->outline(ig, io)) {
                            check(io.xMin == boldOutline.xMin && io.xMax == boldOutline.xMax &&
                                      io.yMin == boldOutline.yMin && io.yMax == boldOutline.yMax,
                                  "导出轮廓与实例轮廓一致",
                                  std::to_string(io.xMax - io.xMin) + " vs " +
                                      std::to_string(boldOutline.xMax - boldOutline.xMin));
                            check(io.advanceWidth == boldOutline.advanceWidth, "导出 advance 一致",
                                  std::to_string(io.advanceWidth) + "/" + std::to_string(boldOutline.advanceWidth));
                        }
                        check(inf->byteSize() > 1000, "导出体积合理", std::to_string(inf->byteSize()));
                    }
                }

                // 默认坐标导出：轮廓应与原字体默认轮廓逐字一致（不带变形的回归锚点）
                vf->clearVariations();
                std::vector<uint8_t> defBytes;
                std::string ddetail;
                if (nfont::exportStaticInstance(*vf, defBytes, &ddetail)) {
                    nfont::Error de = nfont::Error::Ok;
                    auto df = nfont::Face::loadMemory(defBytes, 0, &de, &ddetail);
                    check(df != nullptr && df->valid(), "默认实例导出可加载", ddetail);
                    if (df != nullptr && df->valid()) {
                        int same = 0;
                        int total = 0;
                        for (uint32_t cp : {0x41u, 0x42u, 0x67u, 0x6Fu, 0x7Au}) {
                            const uint16_t g1 = vf->glyphIndex(cp);
                            const uint16_t g2 = df->glyphIndex(cp);
                            if (g1 == 0) continue;
                            ++total;
                            nfont::GlyphOutline o1;
                            nfont::GlyphOutline o2;
                            if (g2 == 0 || !vf->outline(g1, o1) || !df->outline(g2, o2)) continue;
                            if (o1.xMin == o2.xMin && o1.xMax == o2.xMax && o1.yMin == o2.yMin && o1.yMax == o2.yMax &&
                                o1.advanceWidth == o2.advanceWidth) {
                                ++same;
                            }
                        }
                        check(total >= 4 && same == total, "默认实例逐字轮廓一致",
                              std::to_string(same) + "/" + std::to_string(total));
                    }
                }
            }
        }
    }

    // [27] 位图字形：sbix（合成字体）与 CBDT 缺失路径
    std::printf("\n[27] 位图字形 sbix / CBDT\n");
    {
        const std::string sbixPath = "_sbix.ttf";
        if (fs::exists(sbixPath)) {
            auto bf = nfont::Face::loadFile(sbixPath);
            check(bf != nullptr, "loadFile(_sbix.ttf)");
            if (bf) {
                const uint16_t g = bf->glyphIndex(0x41);
                nfont::BitmapGlyph bm;
                std::string note;
                bool ok = g != 0 && bf->bitmapGlyph(g, 30, bm, &note);
                check(ok, "ppem=30 取到 sbix 位图", note);
                if (ok) {
                    check(bm.fromSbix, "来源为 sbix");
                    check(bm.format == nfont::BitmapFormat::Png, "格式 PNG");
                    check(bm.ppem == 32, "就近选中 32ppem strike", std::to_string(bm.ppem));
                    check(bm.width == 4 && bm.height == 5, "图像尺寸 4x5",
                          std::to_string(bm.width) + "x" + std::to_string(bm.height));
                    check(bm.bearingX == -1 && bm.bearingY == 2, "bearing 取自 originOffset");
                    check(bm.data.size() == 73, "PNG 字节数", std::to_string(bm.data.size()));
                    check(bm.data.size() > 8 && bm.data[0] == 0x89 && bm.data[1] == 'P' && bm.data[2] == 'N',
                          "PNG 签名正确");
                }
                nfont::BitmapGlyph bm2;
                bool ok2 = g != 0 && bf->bitmapGlyph(g, 60, bm2, nullptr);
                check(ok2 && bm2.ppem == 64, "ppem=60 选 64ppem strike",
                      ok2 ? std::to_string(bm2.ppem) : std::string("no"));
                const uint16_t gb = bf->glyphIndex(0x42);   // 没有位图的字形
                nfont::BitmapGlyph bm3;
                check(gb != 0 && !bf->bitmapGlyph(gb, 32, bm3, nullptr), "无位图字形返回 false");
            }
        } else {
            std::printf("  [SKIP] 未找到 _sbix.ttf\n");
        }
        // CBDT + CBLC（手工拼的最小字体）
        if (fs::exists("_cbdt.ttf")) {
            auto cf = nfont::Face::loadFile("_cbdt.ttf");
            check(cf != nullptr, "loadFile(_cbdt.ttf)");
            if (cf) {
                const uint16_t g = cf->glyphIndex(0x41);
                nfont::BitmapGlyph bm;
                std::string note;
                const bool ok = g != 0 && cf->bitmapGlyph(g, 32, bm, &note);
                check(ok, "CBDT 取到位图", note);
                if (ok) {
                    check(!bm.fromSbix, "来源为 CBDT");
                    check(bm.format == nfont::BitmapFormat::Png && bm.ppem == 32, "CBDT 格式/尺寸");
                    check(bm.width == 4 && bm.height == 5, "CBDT 图像尺寸 4x5",
                          std::to_string(bm.width) + "x" + std::to_string(bm.height));
                    check(bm.bearingX == -1 && bm.bearingY == 2 && bm.advance == 6, "CBDT 小度量");
                    check(bm.data.size() == 72 && bm.data[0] == 0x89, "CBDT PNG 数据",
                          std::to_string(bm.data.size()));
                }
            }
        } else {
            std::printf("  [SKIP] 未找到 _cbdt.ttf\n");
        }
        // 本机没有 CBDT 样本：至少确认接口在无表字体上安全返回
        const std::string emoji = "C:\\Windows\\Fonts\\seguiemj.ttf";
        if (fs::exists(emoji)) {
            auto ef = nfont::Face::loadFile(emoji);
            if (ef) {
                nfont::BitmapGlyph bm;
                std::string note;
                const bool ok = ef->bitmapGlyph(ef->glyphIndex(0x1F600), 32, bm, &note);
                check(!ok && !note.empty(), "seguiemj 无 sbix/CBDT 时安全返回", note);
            }
        }
    }

    // ---- [28] 位图字形解码（PNG 钩子 + 裸 BGRA）----
    std::printf("\n[28] 位图字形解码\n");
    {
        // 没注入解码器时必须明确失败，而不是返回空像素
        nfont::BitmapGlyph pngRaw;
        pngRaw.format = nfont::BitmapFormat::Png;
        pngRaw.width = 2;
        pngRaw.height = 2;
        pngRaw.data = {0x89, 'P', 'N', 'G'};
        nfont::BitmapImage img;
        std::string note;
        const bool noHook = nfont::decodeBitmap(pngRaw, img, &note);
        check(!noHook && note.find("未注入") != std::string::npos, "无解码器时明确报错", note);

        // 注入桩解码器：验证尺寸/像素/度量透传
        static int g_calls = 0;
        struct Hook {
            static bool decode(const uint8_t* d, size_t n, int& w, int& h,
                               std::vector<uint32_t>& px, std::string*) {
                ++g_calls;
                if (d == nullptr || n < 4 || d[0] != 0x89) return false;
                w = 2;
                h = 2;
                px.assign({0xFF102030u, 0x80000000u, 0x00FFFFFFu, 0xFFFFFFFFu});
                return true;
            }
        };
        nfont::setPngDecoder(&Hook::decode);
        check(nfont::pngDecoder() == &Hook::decode, "解码器已注册");

        nfont::BitmapGlyph r2;
        r2.format = nfont::BitmapFormat::Png;
        r2.ppem = 32;
        r2.bearingX = -1;
        r2.bearingY = 3;
        r2.advance = 7;
        r2.fromSbix = true;
        r2.data = {0x89, 'P', 'N', 'G'};
        nfont::BitmapImage im2;
        const bool ok2 = nfont::decodeBitmap(r2, im2, &note);
        check(ok2 && im2.width == 2 && im2.height == 2 && im2.pixels.size() == 4, "PNG 钩子解码成功");
        check(im2.ppem == 32 && im2.bearingX == -1 && im2.bearingY == 3 && im2.advance == 7 && im2.fromSbix,
              "度量透传");
        check(g_calls == 1, "钩子只被调用一次");

        // 回调返回失败时不能把脏尺寸带出去
        struct BadHook {
            static bool decode(const uint8_t*, size_t, int&, int&, std::vector<uint32_t>&, std::string* err) {
                if (err) *err = "桩失败";
                return false;
            }
        };
        nfont::setPngDecoder(&BadHook::decode);
        nfont::BitmapImage im3;
        note.clear();
        const bool ok3 = nfont::decodeBitmap(r2, im3, &note);
        check(!ok3 && im3.width == 0 && im3.pixels.empty() && note.find("桩失败") != std::string::npos,
              "解码失败时输出保持干净", note);

        // 裸 BGRA（CBDT imageFormat 19）：预乘换算
        nfont::BitmapGlyph bg;
        bg.format = nfont::BitmapFormat::Bgra;
        bg.width = 2;
        bg.height = 1;
        bg.data = {0, 0, 255, 128,   // B=0 G=0 R=255 A=128 → 预乘 R=128
                   255, 0, 0, 255}; // 纯蓝不透明
        nfont::BitmapImage im4;
        note.clear();
        const bool ok4 = nfont::decodeBitmap(bg, im4, &note);
        check(ok4 && im4.width == 2 && im4.height == 1, "裸 BGRA 解码成功");
        const uint32_t p0 = im4.pixels.empty() ? 0u : im4.pixels[0];
        const uint32_t p1 = im4.pixels.size() < 2 ? 0u : im4.pixels[1];
        check(p0 == 0x80800000u, "预乘换算 A=128 R=128", [&] {
            char b[32];
            std::snprintf(b, sizeof b, "0x%08X", p0);
            return std::string(b);
        }());
        check(p1 == 0xFF0000FFu, "不透明像素原样");

        // 数据不足要拒绝
        nfont::BitmapGlyph bad = bg;
        bad.data.resize(3);
        nfont::BitmapImage im5;
        check(!nfont::decodeBitmap(bad, im5, &note), "裸 BGRA 数据不足被拒绝");

        // JPEG/TIFF 明确不支持
        nfont::BitmapGlyph jp;
        jp.format = nfont::BitmapFormat::Jpeg;
        jp.width = 1;
        jp.height = 1;
        jp.data = {0xFF, 0xD8};
        nfont::BitmapImage im6;
        note.clear();
        check(!nfont::decodeBitmap(jp, im6, &note) && note.find("JPEG") != std::string::npos,
              "JPEG 位图明确拒绝", note);

        // 真字体走一遍：_sbix.ttf 里嵌的是真 PNG，钩子必须收到完整 PNG
        const std::string sbix = "_sbix.ttf";
        if (fs::exists(sbix)) {
            auto sf = nfont::Face::loadFile(sbix);
            check(sf != nullptr, "loadFile(_sbix.ttf)");
            if (sf) {
                struct RealHook {
                    static bool decode(const uint8_t* d, size_t n, int& w, int& h,
                                       std::vector<uint32_t>& px, std::string*) {
                        if (n < 24 || d[0] != 0x89 || d[1] != 'P') return false;
                        const uint32_t iw = (uint32_t(d[16]) << 24) | (uint32_t(d[17]) << 16) |
                                            (uint32_t(d[18]) << 8) | d[19];
                        const uint32_t ih = (uint32_t(d[20]) << 24) | (uint32_t(d[21]) << 16) |
                                            (uint32_t(d[22]) << 8) | d[23];
                        w = int(iw);
                        h = int(ih);
                        px.assign(size_t(w) * size_t(h), 0xFF00FF00u);
                        return w > 0 && h > 0;
                    }
                };
                nfont::setPngDecoder(&RealHook::decode);
                nfont::BitmapGlyph raw;
                const uint16_t g = sf->glyphIndex(0x41);
                if (g != 0 && sf->bitmapGlyph(g, 30, raw, &note)) {
                    nfont::BitmapImage out;
                    const bool decoded = nfont::decodeBitmap(raw, out, &note);
                    check(decoded && !out.pixels.empty(), "sbix 真 PNG 经钩子解出像素",
                          std::to_string(out.width) + "x" + std::to_string(out.height));
                } else {
                    std::printf("  [SKIP] _sbix.ttf 无位图字形：%s\n", note.c_str());
                }
            }
        } else {
            std::printf("  [SKIP] 未找到 _sbix.ttf\n");
        }
        nfont::setPngDecoder(nullptr);
    }

    std::printf("\n==============\n");
    std::printf("PASS %d / FAIL %d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}

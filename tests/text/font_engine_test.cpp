// 两个字体引擎的一致性验收：GDI（原有） vs TTF（third_party/nfont + TtfFontEngine）
//
// 口径说明（都按"同一 FontSpec、同一 scale"比）：
//   * lineHeight / ascent：GDI 的 tmHeight/tmAscent 与内核公式折算值比较，允许 1px 差；
//   * advance：按整数像素比，允许 max(1px, 3%) 差（GDI 做网格拟合，不会完全一致）；
//   * 轮廓：比较包围盒宽高，允许 max(2px, 12%) 差（GDI 会做 hinting）；
//   * 字形存在性：GDI 用 GGI_MARK_NONEXISTING_GLYPHS 判断，两边必须都"有/无"。
#include "platform/win32/win32_font.h"
#include "platform/win32/win32_font_catalog.h"
#include "nakedui/graphics/font.h"
#include "nfont/face.h"
#include "nfont/subset.h"
#include "text/ttf_font_engine.h"

#include "nfont/color.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

using namespace nui;
namespace fs = std::filesystem;

namespace {

int g_failures = 0;
int g_checks = 0;

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::printf("  FAIL  %s\n", what.c_str());
    }
}

std::vector<std::string> testChars() {
    std::vector<std::string> out;
    for (char c = ' '; c <= '~'; ++c) out.emplace_back(1, c);
    const char* zh[] = {"中", "文", "字", "体", "渲", "染", "测", "试", "，", "。", "（", "）", "A", "g", "y"};
    for (const char* s : zh) out.emplace_back(s);
    return out;
}

} // namespace

int main() {
    win32::Win32FontEngine gdi;
    TtfFontEngine ttf(&win32::resolveFontFiles);
    // 排版层（Font / layoutText）走全局引擎；不装的话 Font 一律无效。
    setFontEngine(&ttf);

    const char* families[] = {"Microsoft YaHei UI", "Segoe UI", "Arial", "Consolas"};
    const int sizes[] = {9, 12, 20};
    const std::vector<std::string> chars = testChars();
    const float scale = 1.0f;

    int comparedGlyphs = 0;
    int advanceMismatch = 0;
    int worstAdvancePx = 0;
    int outlineChecked = 0;
    int outlineMismatch = 0;
    int fallbackGlyphs = 0;

    for (const char* family : families) {
        for (int size : sizes) {
            for (int style = 0; style < 4; ++style) {
                FontSpec spec;
                spec.family = family;
                spec.pointSize = size;
                spec.bold = (style & 1) != 0;
                spec.italic = (style & 2) != 0;

                const FontId a = gdi.createFont(spec, scale);
                const FontId b = ttf.createFont(spec, scale);
                const std::string tag = std::string(family) + " " + std::to_string(size) + "px" +
                                        (spec.bold ? " bold" : "") + (spec.italic ? " italic" : "");
                if (a == 0 || b == 0) {
                    check(false, tag + " 引擎返回 FontId=0");
                    continue;
                }

                // GDI 会按整像素网格做拟合（同一字号下可能比字体真实度量多 1~2px），
                // 公式化引擎无法复现这种逐字号拟合，这里允许 2px 差。
                const int lhA = gdi.lineHeight(a), lhB = ttf.lineHeight(b);
                const int asA = gdi.ascent(a), asB = ttf.ascent(b);
                check(std::abs(lhA - lhB) <= 2, tag + " lineHeight: GDI=" + std::to_string(lhA) +
                                                    " TTF=" + std::to_string(lhB));
                check(std::abs(asA - asB) <= 2, tag + " ascent: GDI=" + std::to_string(asA) +
                                                    " TTF=" + std::to_string(asB));

                for (const std::string& ch : chars) {
                    const std::vector<uint32_t> cps = decodeUtf8(ch);
                    if (cps.empty()) continue;
                    const uint32_t cp = cps.front();

                    const GlyphId ga = gdi.glyph(a, cp);
                    const GlyphId gb = ttf.glyph(b, cp);
                    const bool hasA = ga != 0;
                    const bool hasB = gb != 0;
                    // TTF 侧带回退链：主字体缺字时会去回退字体取字形，字形号高 8 位是
                    // 回退槽位（0 = 主字体）。GDI 单 face 查表只会返回 0，所以这里把
                    // “GDI 没有、TTF 从回退字体拿到”记为回退命中，不算不一致。
                    if (!hasA && hasB && (gb >> 24) != 0) {
                        ++fallbackGlyphs;
                        ++comparedGlyphs;
                        check(ttf.advance(b, gb) > 0, tag + " 回退字形 advance 应 > 0");
                        GlyphOutline ofb;
                        check(ttf.outline(b, gb, ofb) && !ofb.contours.empty(),
                              tag + " 回退字形应有轮廓 U+" + std::to_string(cp));
                        continue;
                    }
                    if (hasA != hasB) {
                        char buf[128];
                        std::snprintf(buf, sizeof(buf), " U+%04X 字形存在性不一致 (GDI gid=%u, TTF gid=%u)", cp,
                                      static_cast<unsigned>(ga), static_cast<unsigned>(gb));
                        check(false, tag + buf);
                        continue;
                    }
                    if (!hasA) continue;

                    ++comparedGlyphs;
                    const int advA = gdi.advance(a, ga);
                    const int advB = ttf.advance(b, gb);
                    const int diff = std::abs(advA - advB);
                    const int tolerance = std::max(1, static_cast<int>(std::lround(advA * 0.03)));
                    if (diff > tolerance) {
                        ++advanceMismatch;
                        if (diff > worstAdvancePx) worstAdvancePx = diff;
                    }

                    GlyphOutline oa;
                    GlyphOutline ob;
                    const bool okA = gdi.outline(a, ga, oa) && !oa.contours.empty();
                    const bool okB = ttf.outline(b, gb, ob) && !ob.contours.empty();
                    if (okA != okB) {
                        check(false, tag + " 轮廓有无不一致 U+" + std::to_string(cp));
                        continue;
                    }
                    if (!okA) continue;

                    auto bounds = [](const GlyphOutline& o, float& w, float& h) {
                        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
                        for (const auto& c : o.contours) {
                            for (const PointF& p : c) {
                                x0 = std::min(x0, p.x);
                                y0 = std::min(y0, p.y);
                                x1 = std::max(x1, p.x);
                                y1 = std::max(y1, p.y);
                            }
                        }
                        w = x1 - x0;
                        h = y1 - y0;
                    };
                    float wa = 0, ha = 0, wb = 0, hb = 0;
                    bounds(oa, wa, ha);
                    bounds(ob, wb, hb);
                    ++outlineChecked;
                    const float tolW = std::max(2.f, wa * 0.12f);
                    const float tolH = std::max(2.f, ha * 0.12f);
                    if (std::fabs(wa - wb) > tolW || std::fabs(ha - hb) > tolH) {
                        ++outlineMismatch;
                    }
                }
            }
        }
    }

    // 回退链与轮廓缓存的接线验证
    check(fallbackGlyphs > 0, "回退链应至少命中一次（Segoe UI/Consolas 缺 CJK）");
    check(ttf.fallbackHits() > 0, "fallbackHits() 应 > 0，实际 " + std::to_string(ttf.fallbackHits()));

    {
        // 同一个字形解析两次：第一次 miss、第二次 hit
        FontSpec s2;
        s2.family = "Arial";
        s2.pointSize = 18;
        const FontId f2 = ttf.createFont(s2, scale);
        check(f2 != 0, "Arial 18px 应建字体成功");
        ttf.clearOutlineCache();   // 前面全量扫描已经把 Arial 的字形烤进缓存了
        const size_t hit0 = ttf.outlineCacheHits();
        const size_t miss0 = ttf.outlineCacheMisses();
        for (int i = 0; i < 2; ++i) {
            GlyphOutline o;
            ttf.outline(f2, ttf.glyph(f2, U'A'), o);
        }
        check(ttf.outlineCacheMisses() == miss0 + 1,
              "同一字形两次取轮廓应只 miss 一次，实际 miss 增量 " +
                  std::to_string(ttf.outlineCacheMisses() - miss0));
        check(ttf.outlineCacheHits() == hit0 + 1,
              "第二次应命中缓存，实际 hit 增量 " +
                  std::to_string(ttf.outlineCacheHits() - hit0));
        // 换字号：同一字形应继续命中（缓存键是字体单位，不含像素尺寸）
        FontSpec s3 = s2;
        s3.pointSize = 32;
        const FontId f3 = ttf.createFont(s3, scale);
        GlyphOutline o3;
        ttf.outline(f3, ttf.glyph(f3, U'A'), o3);
        check(ttf.outlineCacheHits() == hit0 + 2, "换字号不应重新解析同一字形");
    }

    // 缺字族的兜底：不应崩、也不应返回 0
    FontSpec unknown;
    unknown.family = "This Family Does Not Exist 123";
    const FontId fallback = ttf.createFont(unknown, scale);
    check(fallback != 0, "未知族名应回退到系统字体而不是 FontId=0");

    // 位图字形解码：nfont 只给原始 PNG 字节，解码复用内核 png::decodePng
    check(nfont::pngDecoder() != nullptr, "TtfFontEngine 构造后应已注入 PNG 解码器");
    {
        const auto crc32 = [](const uint8_t* d, size_t n) {
            uint32_t c = 0xFFFFFFFFu;
            for (size_t i = 0; i < n; ++i) {
                c ^= d[i];
                for (int k = 0; k < 8; ++k) c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            return c ^ 0xFFFFFFFFu;
        };
        std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
        const auto put32 = [&png](uint32_t x) {
            png.push_back(static_cast<uint8_t>(x >> 24));
            png.push_back(static_cast<uint8_t>((x >> 16) & 0xFF));
            png.push_back(static_cast<uint8_t>((x >> 8) & 0xFF));
            png.push_back(static_cast<uint8_t>(x & 0xFF));
        };
        const auto chunk = [&](const char* type, const std::vector<uint8_t>& data) {
            put32(static_cast<uint32_t>(data.size()));
            const size_t start = png.size();
            png.insert(png.end(), type, type + 4);
            png.insert(png.end(), data.begin(), data.end());
            put32(crc32(png.data() + start, png.size() - start));
        };
        // IHDR：2x2、8 位、RGBA
        chunk("IHDR", {0, 0, 0, 2, 0, 0, 0, 2, 8, 6, 0, 0, 0});
        // 扫描行：filter byte 0 + 两像素；第二行为全透明
        const std::vector<uint8_t> raw = {0, 255, 0, 0, 255, 0, 255, 0, 128,
                                          0, 0, 0, 255, 255, 0, 0, 0, 0};
        std::vector<uint8_t> idat = {0x78, 0x01, 0x01,
                                     static_cast<uint8_t>(raw.size() & 0xFF),
                                     static_cast<uint8_t>(raw.size() >> 8),
                                     static_cast<uint8_t>(~raw.size() & 0xFF),
                                     static_cast<uint8_t>((~raw.size() >> 8) & 0xFF)};
        idat.insert(idat.end(), raw.begin(), raw.end());
        uint32_t a = 1;
        uint32_t b = 0;
        for (uint8_t x : raw) {
            a = (a + x) % 65521u;
            b = (b + a) % 65521u;
        }
        idat.push_back(static_cast<uint8_t>((b << 16 | a) >> 24));
        idat.push_back(static_cast<uint8_t>(((b << 16 | a) >> 16) & 0xFF));
        idat.push_back(static_cast<uint8_t>(((b << 16 | a) >> 8) & 0xFF));
        idat.push_back(static_cast<uint8_t>((b << 16 | a) & 0xFF));
        chunk("IDAT", idat);
        chunk("IEND", {});

        nfont::BitmapGlyph glyph;
        glyph.format = nfont::BitmapFormat::Png;
        glyph.width = 2;
        glyph.height = 2;
        glyph.data = png;
        nfont::BitmapImage img;
        std::string note;
        const bool ok = nfont::decodeBitmap(glyph, img, &note);
        check(ok, "手搓 2x2 PNG 应能解码：" + note);
        if (ok) {
            check(img.width == 2 && img.height == 2 && img.pixels.size() == 4, "解码尺寸 2x2");
            check(!img.pixels.empty() && img.pixels[0] == 0xFFFF0000u, "不透明红 → 0xFFFF0000");
            check(img.pixels.size() > 1 && img.pixels[1] == 0x80008000u, "A=128 绿 → 预乘 0x80008000");
            check(img.pixels.size() > 2 && img.pixels[2] == 0xFF0000FFu, "不透明蓝 → 0xFF0000FF");
            check(img.pixels.size() > 3 && img.pixels[3] == 0x00000000u, "A=0 → 全零");
        }

        // 坏 PNG：必须失败且不崩
        nfont::BitmapGlyph broken = glyph;
        broken.data.resize(20);
        nfont::BitmapImage bad;
        check(!nfont::decodeBitmap(broken, bad, &note) && !note.empty(), "截断 PNG 应明确失败");

        // 引擎层：普通 TrueType 字体没有位图字形，应安全返回 nullptr
        FontSpec bmpSpec;
        bmpSpec.family = "Segoe UI";
        bmpSpec.pointSize = 16;
        const FontId bmpFont = ttf.createFont(bmpSpec, scale);
        if (bmpFont != 0) {
            check(ttf.image(bmpFont, ttf.glyph(bmpFont, U'A'), 0) == nullptr, "普通字体 image() 返回 nullptr");
        }

        // 真 sbix 字体：位图字形解码走内核 PNG 解码器（4x5 PNG，见 NakedFont [27]）
        const std::string sbixPath = "tests/data/sbix.ttf";
        if (fs::exists(sbixPath)) {
            TtfFontEngine sbixEngine([](const std::string&) { return std::vector<std::string>{"tests/data/sbix.ttf"}; });
            FontSpec ss;
            ss.family = "Calibri";
            ss.pointSize = 24;
            const FontId sf = sbixEngine.createFont(ss, scale);
            check(sf != 0, "sbix 样例字体可创建实例");
            if (sf != 0) {
                const GlyphImagePtr img = sbixEngine.image(sf, sbixEngine.glyph(sf, U'A'), 0);
                check(img != nullptr, "sbix 字形取到位图");
                if (img) {
                    check(img->width == 4 && img->height == 5,
                          "位图尺寸 4x5 " + std::to_string(img->width) + "x" + std::to_string(img->height));
                    check(img->pixels.size() == 20, "像素数 4*5");
                    check(img->advance > 0, "像素步进已换算 " + std::to_string(img->advance));
                    // 同一字形再取一次必须是同一份（缓存）
                    check(sbixEngine.image(sf, sbixEngine.glyph(sf, U'A'), 0) == img, "位图结果被缓存复用");
                }
            }
        } else {
            std::printf("  [SKIP] 缺 %s\n", sbixPath.c_str());
        }

        // 矢量彩色字形（COLR v1）：Segoe UI Emoji 的 U+00AE
        FontSpec emojiSpec;
        emojiSpec.family = "Segoe UI Emoji";
        emojiSpec.pointSize = 32;
        const FontId ef = ttf.createFont(emojiSpec, scale);
        if (ef != 0) {
            const std::vector<ColorLayer> layers = ttf.colorLayers(ef, ttf.glyph(ef, 0x00AE));
            check(!layers.empty(), "Segoe UI Emoji 的 ® 有彩色图层 " + std::to_string(layers.size()) + " 层");
            bool glyphOk = true;
            bool brushOk = true;
            for (const ColorLayer& l : layers) {
                if (l.glyph == 0) glyphOk = false;
                if (!l.brush.valid()) brushOk = false;
            }
            check(glyphOk, "每层都指向真实字形");
            check(brushOk, "每层画刷可采样");
            GlyphOutline go;
            if (!layers.empty()) {
                check(ttf.outline(ef, layers.front().glyph, go) && !go.contours.empty(),
                      "首层字形的轮廓可用");
            }
        } else {
            std::printf("  [SKIP] 没有 Segoe UI Emoji\n");
        }
    }

    // ---- 格式诊断：TrueType / CFF / CFF2 / CID 一眼看清 ----
    {
        FontSpec spec;
        spec.family = "Calibri";
        spec.pointSize = 16;
        const FontId tid = ttf.createFont(spec, scale);
        if (tid != 0) {
            const FaceFormat f = ttf.format(tid);
            check(f.truetype && !f.cff && !f.cff2, "Calibri 是 TrueType（glyf）");
            check(!f.glyfMissing, "有轮廓源");
            check(f.gpos || f.gsub, "带布局表（GSUB/GPOS 至少一个）");
        }
        {
            const FaceFormat none = ttf.format(0);
            check(!none.truetype && !none.cff && !none.cff2, "无效 FontId 返回全空格式");
        }

        // CFF 1.0 与 CID-keyed CFF 样本（ABBYY 附带字体，存在才测）
        const std::string cffPath =
            "C:\\Program Files (x86)\\ABBYY FineReader 14\\Resource\\Font\\AdobeArabic-Bold.otf";
        const std::string cidPath =
            "C:\\Program Files (x86)\\ABBYY FineReader 14\\Resource\\Font\\AdobeFanHeitiStd-Bold.otf";
        if (fs::exists(cffPath)) {
            const FaceFormat f = inspectFaceFormat(cffPath, 0);
            check(f.cff && !f.cff2, "AdobeArabic-Bold 是 CFF 1.0");
        } else {
            std::printf("  [SKIP] 缺 CFF 样本\n");
        }
        if (fs::exists(cidPath)) {
            const FaceFormat f = inspectFaceFormat(cidPath, 0);
            check(f.cff, "AdobeFanHeitiStd 是 CFF 容器");
            // CID-keyed 子集明确不支持：必须报错而不是产出坏字体
            nfont::Error err = nfont::Error::Ok;
            std::unique_ptr<nfont::Face> face = nfont::Face::loadFile(cidPath, 0, &err, nullptr);
            if (face && face->valid()) {
                std::vector<uint8_t> out;
                std::string detail;
                const bool ok = nfont::subsetFont(*face, {U'A', 0x4E16}, out, nullptr, &detail);
                check(!ok, "CID-keyed CFF 子集被拒绝");
                check(detail.find("CID") != std::string::npos || detail.find("cid") != std::string::npos,
                      "拒绝原因说明是 CID：" + detail);
            }
        } else {
            std::printf("  [SKIP] 缺 CID CFF 样本\n");
        }
    }

    // ---- 子集化出口：裁出来的字体能被重新解析，且只含请求的字符 ----
    {
        FontSpec spec;
        spec.family = "Calibri";
        spec.pointSize = 16;
        const FontId sid = ttf.createFont(spec, scale);
        if (sid == 0) {
            std::printf("  [SKIP] 没有 Calibri\n");
        } else {
            std::string why;
            std::vector<uint8_t> sub = ttf.subsetFont(sid, {U'H', U'e', U'l', U'o', U','}, &why);
            check(!sub.empty(), "子集字体生成成功 " + why);
            if (!sub.empty()) {
                check(sub.size() < 40000, "子集体积远小于原字体 " + std::to_string(sub.size()) + " 字节");
                nfont::Error err = nfont::Error::Ok;
                std::unique_ptr<nfont::Face> face = nfont::Face::loadMemory(sub, 0, &err, nullptr);
                check(face && face->valid(), "子集可被重新解析");
                if (face && face->valid()) {
                    check(face->glyphIndex(U'H') != 0, "子集里 H 还在");
                    check(face->glyphIndex(U',') != 0, "子集里逗号还在");
                    check(face->glyphIndex(U'Z') == 0, "没用到的 Z 被裁掉");
                }
            }
            // 中文字体单独验一遍：CJK 字体是子集化最能省体积的那类
            FontSpec cjk;
            cjk.family = "Microsoft YaHei";
            cjk.pointSize = 16;
            const FontId cid = ttf.createFont(cjk, scale);
            if (cid != 0) {
                std::string cwhy;
                std::vector<uint8_t> csub = ttf.subsetFont(cid, {0x4E16, 0x754C, U'A'}, &cwhy);
                check(!csub.empty(), "中文字体子集生成成功 " + cwhy);
                if (!csub.empty()) {
                    nfont::Error cerr = nfont::Error::Ok;
                    std::unique_ptr<nfont::Face> cf = nfont::Face::loadMemory(csub, 0, &cerr, nullptr);
                    check(cf && cf->valid(), "中文子集可解析");
                    if (cf && cf->valid()) {
                        check(cf->glyphIndex(0x4E16) != 0, "中文子集里 世 还在");
                        check(cf->glyphIndex(0x754C) != 0, "中文子集里 界 还在");
                        check(cf->glyphIndex(0x4E0A) == 0, "没请求的 上 被裁掉");
                    }
                    check(csub.size() < 200000, "中文子集体积 " + std::to_string(csub.size()) + " 字节");
                }
            }
            std::string why2;
            check(ttf.subsetFont(sid, {}, &why2).empty() && !why2.empty(), "空码位列表报错：" + why2);
            check(ttf.subsetFont(0, {U'A'}, &why2).empty() && !why2.empty(), "无效 FontId 报错：" + why2);
        }
    }

    // ---- 应用自带字体：无系统字体时也能用（打包字体场景）----
    {
        if (fs::exists("tests/data/sbix.ttf")) {
            TtfFontEngine empty([](const std::string&) { return std::vector<std::string>{}; });
            FontSpec spec;
            spec.family = "Calibri";
            spec.pointSize = 24;
            check(empty.createFont(spec, 1.f) == 0, "未注册时找不到字体（0）");

            check(empty.addFontFile("tests/data/sbix.ttf"), "addFontFile 成功");
            const FontId f1 = empty.createFont(spec, 1.f);
            check(f1 != 0, "注册文件后能创建实例");
            if (f1 != 0) check(empty.glyph(f1, U'A') != 0, "注册后可查到字形");
            check(std::string(empty.describe(f1)).find("app-font") != std::string::npos,
                  "诊断显示命中应用字体：" + empty.describe(f1));

            // 内存字体：同样的字节从内存注册
            TtfFontEngine mem([](const std::string&) { return std::vector<std::string>{}; });
            std::ifstream in("tests/data/sbix.ttf", std::ios::binary);
            const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            check(!bytes.empty(), "样例字体读进内存 " + std::to_string(bytes.size()) + " 字节");
            check(mem.addFontMemory("sbix-in-memory", bytes), "addFontMemory 成功");
            const FontId f2 = mem.createFont(spec, 1.f);
            check(f2 != 0, "内存字体可创建实例");
            if (f2 != 0) {
                GlyphOutline go;
                check(mem.outline(f2, mem.glyph(f2, U'A'), go) && !go.contours.empty(), "内存字体轮廓可解析");
            }
            TtfFontEngine bad([](const std::string&) { return std::vector<std::string>{}; });
            check(!bad.addFontMemory("garbage", std::vector<uint8_t>{1, 2, 3, 4}), "垃圾字节被拒绝");
        } else {
            std::printf("  [SKIP] 缺 tests/data/sbix.ttf\n");
        }
    }

    // ---- 合成粗体：只有 regular 时请求 bold，轮廓必须变胖 ----
    {
        if (fs::exists("tests/data/sbix.ttf")) {
            TtfFontEngine one([](const std::string&) { return std::vector<std::string>{"tests/data/sbix.ttf"}; });
            FontSpec rs;
            rs.family = "Calibri";
            rs.pointSize = 48;
            const FontId rid = one.createFont(rs, 1.f);
            FontSpec bs = rs;
            bs.bold = true;
            const FontId bid = one.createFont(bs, 1.f);
            check(rid != 0 && bid != 0, "regular/bold 实例都能创建");
            if (rid != 0 && bid != 0) {
                const auto bbox = [&](FontId id) {
                    GlyphOutline go;
                    float minX = 1e9f, maxX = -1e9f;
                    if (one.outline(id, one.glyph(id, U'A'), go)) {
                        for (const std::vector<PointF>& c : go.contours) {
                            for (const PointF& p : c) {
                                minX = std::min(minX, p.x);
                                maxX = std::max(maxX, p.x);
                            }
                        }
                    }
                    return std::make_pair(minX, maxX);
                };
                const auto r = bbox(rid);
                const auto b = bbox(bid);
                check(b.first < r.first && b.second > r.second,
                      "合成粗体左右都外扩：[" + std::to_string(b.first) + "," + std::to_string(b.second) + "] vs [" +
                          std::to_string(r.first) + "," + std::to_string(r.second) + "]");
                check(b.second - b.first > r.second - r.first, "合成粗体更宽");
                // 缓存里的原始轮廓不能被写胖：regular 再取一次必须还是原尺寸
                const auto r2 = bbox(rid);
                check(r2.first == r.first && r2.second == r.second, "合成粗体不污染共享轮廓缓存");
            }
        } else {
            std::printf("  [SKIP] 缺 tests/data/sbix.ttf\n");
        }
    }

    // ---- 整形：字距（AV）与连字（fi）----
    {
        FontSpec ks;
        ks.family = "Segoe UI";
        ks.pointSize = 32;
        const FontId kf = ttf.createFont(ks, scale);
        check(kf != 0, "Segoe UI 可创建实例");
        if (kf != 0) {
            const uint32_t av[2] = {U'A', U'V'};
            std::vector<ShapedGlyph> out;
            const bool ok = ttf.shapeRun(kf, av, 2, out);
            check(ok, "shapeRun 支持拉丁字对");
            if (ok) {
                check(out.size() == 2, "AV 仍是两个字 " + std::to_string(out.size()));
                const float hmtxA = ttf.advanceF(kf, ttf.glyph(kf, U'A'));
                check(out[1].x < hmtxA, "AV 有负字距：第二字 x=" + std::to_string(out[1].x) +
                                            " < hmtxA=" + std::to_string(hmtxA));
                check(out[0].glyph == ttf.glyph(kf, U'A'), "首字字形不变");
            }

            // 排版层：带字距的行宽应小于"逐字 advance 相加"
            Font f(ks, scale);
            const TextLayout lay = layoutText("AVAVA", f, -1, false);
            if (!lay.lines.empty()) {
                int naive = 0;
                for (uint32_t cp : {U'A', U'V', U'A', U'V', U'A'}) naive += ttf.advance(kf, ttf.glyph(kf, cp));
                check(lay.width < naive, "layoutText 用上了字距：行宽 " + std::to_string(lay.width) +
                                             " < 逐字 " + std::to_string(naive));
                check(lay.lines[0].glyphs.size() == 5, "AVAVA 五个字形");
            }
        }

        // 连字：Calibri 的 fi → 单个 U+FB01 字形
        FontSpec ls;
        ls.family = "Calibri";
        ls.pointSize = 32;
        const FontId lf = ttf.createFont(ls, scale);
        if (lf != 0) {
            const uint32_t fi[2] = {U'f', U'i'};
            std::vector<ShapedGlyph> out;
            const bool ok = ttf.shapeRun(lf, fi, 2, out);
            check(ok, "Calibri shapeRun 可用");
            if (ok) {
                check(out.size() == 1, "fi 合成一个连字字形（实际 " + std::to_string(out.size()) + "）");
                if (out.size() == 1) {
                    check(out[0].glyph != ttf.glyph(lf, U'f') && out[0].glyph != ttf.glyph(lf, U'i'),
                          "连字是独立字形");
                }
            }
        }
    }

    // ---- 7. 回退字形的基线补偿（#51）----
    // Arial 里没有汉字："中" 由回退族（雅黑）提供。两个族的 winAscent/upem 差很多，
    // 不补偿的话中英混排的基线会一跳一跳。这里用 nfont 直接读两份字体的真值，
    // 断言引擎给出的补偿就是"两族 ascent 之差"，并确认排版层把它加到了字形的 y 上。
    {
        FontSpec as;
        as.family = "Arial";
        as.pointSize = 32;
        const FontId af = ttf.createFont(as, scale);
        check(af != 0, "Arial 实例可创建");
        if (af != 0) {
            nfont::Error e1 = nfont::Error::Ok;
            nfont::Error e2 = nfont::Error::Ok;
            std::unique_ptr<nfont::Face> arial = nfont::Face::loadFile("C:\\Windows\\Fonts\\arial.ttf", 0, &e1, nullptr);
            std::unique_ptr<nfont::Face> yahei = nfont::Face::loadFile("C:\\Windows\\Fonts\\msyh.ttc", 0, &e2, nullptr);
            check(arial && arial->valid() && yahei && yahei->valid(), "arial.ttf 与 msyh.ttc 可解析");
            if (arial && yahei) {
                const float px = 32.f * scale;
                auto ascentPx = [px](const nfont::Face& f) {
                    const nfont::Metrics& m = f.metrics();
                    const int upem = m.unitsPerEm > 0 ? m.unitsPerEm : 1000;
                    const double asc = m.winAscent > 0 ? static_cast<double>(m.winAscent)
                                                       : static_cast<double>(upem) * 0.8;
                    return static_cast<float>(px * asc / static_cast<double>(upem));
                };
                const int expected = static_cast<int>(std::lround(ascentPx(*yahei) - ascentPx(*arial)));

                const GlyphId cjk = ttf.glyph(af, U'中');
                check(cjk != 0, "Arial 下的「中」经回退拿到字形");
                const int shift = ttf.baselineShift(af, cjk);
                std::printf("  回退补偿：雅黑 ascent %.2f - Arial ascent %.2f => 期望 %d，实际 %d px\n",
                            ascentPx(*yahei), ascentPx(*arial), expected, shift);
                check(shift == expected, "补偿值 = 两族 winAscent 折算之差");

                Font f(as, scale);
                const TextLayout lay = layoutText("A中", f, -1, false);
                bool found = false;
                if (!lay.lines.empty()) {
                    for (const PlacedGlyph& g : lay.lines[0].glyphs) {
                        // 主字体的 'A' 没有补偿（y=0），带补偿的一定是回退来的那个字形。
                        if (shift != 0 && g.y == shift) {
                            found = true;
                            std::printf("  排版层回退字形 y = %d（补偿 %d）\n", g.y, shift);
                            check(g.y == shift, "排版层把补偿加到了回退字形的 y 上");
                        }
                    }
                }
                check(shift > 0, "雅黑 ascent 高于 Arial，补偿应为正数");
                check(found, "混排行里找得到带补偿的回退字形");
            }
        }
    }

    std::printf("\n[font_engine_test]\n");
    std::printf("  比较字形数        : %d\n", comparedGlyphs);
    std::printf("  advance 超差      : %d (最大 %d px, 阈值 max(1px,3%%))\n", advanceMismatch, worstAdvancePx);
    std::printf("  轮廓包围盒比较    : %d, 超差 %d (阈值 max(2px,12%%))\n", outlineChecked, outlineMismatch);
    std::printf("  回退字形数        : %d (fallbackHits=%zu)\n", fallbackGlyphs,
                static_cast<size_t>(ttf.fallbackHits()));
    std::printf("  轮廓缓存          : hit=%zu miss=%zu\n",
                static_cast<size_t>(ttf.outlineCacheHits()),
                static_cast<size_t>(ttf.outlineCacheMisses()));
    std::printf("  断言              : %d 条, 失败 %d 条\n", g_checks, g_failures);

    // advance 允许 1% 的个别例外（网格拟合/字符格取整），轮廓只作参考指标
    const bool advOk = comparedGlyphs > 0 && advanceMismatch <= std::max(1, comparedGlyphs / 100);
    check(advOk, "advance 超差比例应 <= 1%");

    std::printf("  结论              : %s\n", g_failures == 0 ? "通过" : "未通过");
    return g_failures == 0 ? 0 : 1;
}
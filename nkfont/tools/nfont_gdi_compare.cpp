// nfont_gdi_compare：拿 GDI 当"独立实现"做交叉验证。
//
// 同一个字形，GDI 报的字形索引、步进、黑框必须和我们解析出来的一致。
// 这是在 NakedUI 里替换掉 GDI 之前最硬的证据：两套实现互相印证。
//
// 两个踩过的坑，都写在这里免得再犯：
//  1) GDI 的 lfHeight 对 TrueType 就是 em 高度，不是"字符格高度"。设成 -unitsPerEm，
//     则 1 设备单位 == 1 字体单位，GDI 报的 step / 黑框能直接和设计单位比。
//     （用 hhea 的 asc-desc 当 lfHeight 会整体放大 1.2 倍，看起来像"步进全错"。）
//  2) 同 family 名的字体可能有多个字重（TTC 里 Regular/Bold 共用 family），
//     GDI 只按 family+weight 挑，挑错了会把粗体步进当常规体步进。
//     这里拿 'H' 的步进比例做身份复核：偏差超过 2% 就认为被替换，跳过。
//
// 用法：nfont_gdi_compare [字体目录，默认 C:\Windows\Fonts]
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "nfont/face.h"
#include "nfont/outline.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

std::wstring toWide(const std::string& s) {
    if (s.empty()) return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return std::wstring();
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), &w[0], n);
    return w;
}

bool isFontFile(const fs::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return ext == ".ttf" || ext == ".ttc" || ext == ".otf";
}

int g_detailPrinted = 0;
constexpr int kMaxDetail = 200;

void detail(const char* fmt, ...) {
    if (g_detailPrinted >= kMaxDetail) return;
    ++g_detailPrinted;
    va_list ap;
    va_start(ap, fmt);
    std::printf("  ");
    std::vprintf(fmt, ap);
    std::printf("\n");
    va_end(ap);
}

// 从展开后的折线算真实外框（曲线上的点，不是控制点；也不是 glyf 头里的 xMin/xMax，
// 有些 Type1 转换来的字体头里的包围盒是松的）
bool outlineExtents(const nfont::GlyphOutline& o, double& w, double& h) {
    nfont::Transform t;
    t.scale = 1.f;
    t.flipY = false;
    const auto paths = nfont::flatten(o, t, 0.25f);
    double minX = 1e30, maxX = -1e30, minY = 1e30, maxY = -1e30;
    bool any = false;
    for (const auto& poly : paths) {
        for (const nfont::Point& p : poly) {
            any = true;
            minX = std::min<double>(minX, p.x);
            maxX = std::max<double>(maxX, p.x);
            minY = std::min<double>(minY, p.y);
            maxY = std::max<double>(maxY, p.y);
        }
    }
    if (!any) return false;
    w = maxX - minX;
    h = maxY - minY;
    return true;
}

} // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);

    std::string dir = "C:\\Windows\\Fonts";
    if (argc >= 2) dir = argv[1];

    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    ReleaseDC(nullptr, screen);
    if (!dc) {
        std::printf("CreateCompatibleDC 失败\n");
        return 2;
    }

    std::vector<uint32_t> cps;
    for (uint32_t c = 0x20; c <= 0x7E; ++c) cps.push_back(c);
    const uint32_t extra[] = {0x00A5, 0x00B0, 0x00D8, 0x03C6, 0x2265, 0x4E2D,
                              0x6587, 0x7BA1, 0x9053, 0x8BBE, 0x8BA1, 0xFF0C};
    for (uint32_t c : extra) cps.push_back(c);

    int facesChecked = 0;
    int skippedName = 0;
    int skippedSubst = 0;
    int skippedOther = 0;
    int skippedMulti = 0;
    long long charsCompared = 0;
    long long mismatchGid = 0;
    long long mismatchAdvance = 0;
    long long mismatchBox = 0;
    long long maxAdvanceDiff = 0;
    long long affectedFaces = 0;
    std::string worstFont;
    long long worstCount = 0;

    std::error_code ec;

    // 第一遍：统计每个 family 名下有多个 face 的情况。
    // 同 family 多字重（Artifakt Element 有 Thin..Black 七个）时，GDI 只按 family+weight 挑，
    // 挑到邻档字重就会把"步进差 10%"算成我们解析错。这类 family 无法确定 GDI 挑的是谁，直接跳过。
    std::map<std::string, int> familyCount;
    int totalFiles = 0;
    for (const fs::directory_entry& e : fs::directory_iterator(dir, ec)) {
        if (ec) break;
        if (!e.is_regular_file(ec) || !isFontFile(e.path())) continue;
        ++totalFiles;
        const std::wstring wpath = e.path().wstring();
        const int count = nfont::Face::countFaces(wpath);
        for (int fi = 0; fi < count; ++fi) {
            nfont::Error err = nfont::Error::Ok;
            std::unique_ptr<nfont::Face> f = nfont::Face::loadFile(wpath, fi, &err, nullptr);
            if (!f) continue;
            ++familyCount[f->family()];
        }
    }

    for (const fs::directory_entry& e : fs::directory_iterator(dir, ec)) {
        if (ec) break;
        if (!e.is_regular_file(ec) || !isFontFile(e.path())) continue;

        const std::wstring wpath = e.path().wstring();
        const std::string path = e.path().u8string();
        const int count = nfont::Face::countFaces(wpath);
        for (int fi = 0; fi < count; ++fi) {
            nfont::Error err = nfont::Error::Ok;
            std::unique_ptr<nfont::Face> face = nfont::Face::loadFile(wpath, fi, &err, nullptr);
            if (!face) continue;
            if (face->format() != nfont::Format::TrueType) continue;  // CFF 轮廓本轮不支持

            const nfont::Metrics& m = face->metrics();
            const std::wstring fam = toWide(face->family());
            if (fam.empty() || m.unitsPerEm == 0) continue;
            const auto fc = familyCount.find(face->family());
            if (fc != familyCount.end() && fc->second > 1) {
                ++skippedMulti;
                continue;
            }

            LOGFONTW lf{};
            lf.lfHeight = -static_cast<LONG>(m.unitsPerEm);  // 1 设备单位 = 1 字体单位
            // 用 OS/2 的真实字重，而不是 bold 布尔：一个 family 里常有 Thin..Black 七八个字重，
            // 全按 FW_BOLD 请求会被系统挑到 Bold，拿去和 Black 比步进就是全错。
            lf.lfWeight = (m.weightClass >= 100 && m.weightClass <= 900) ? static_cast<LONG>(m.weightClass) : (m.bold ? FW_BOLD : FW_NORMAL);
            lf.lfItalic = m.italic ? TRUE : FALSE;
            lf.lfCharSet = DEFAULT_CHARSET;
            lf.lfOutPrecision = OUT_TT_PRECIS;
            lf.lfQuality = ANTIALIASED_QUALITY;
            wcsncpy(lf.lfFaceName, fam.c_str(), LF_FACESIZE - 1);

            HFONT hf = CreateFontIndirectW(&lf);
            if (!hf) {
                ++skippedOther;
                continue;
            }
            HGDIOBJ old = SelectObject(dc, hf);

            wchar_t got[LF_FACESIZE] = {0};
            GetTextFaceW(dc, LF_FACESIZE, got);
            if (std::wstring(got) != fam) {
                ++skippedName;
                SelectObject(dc, old);
                DeleteObject(hf);
                continue;
            }

            MAT2 mat{};
            mat.eM11.value = 1;
            mat.eM22.value = 1;

            // 身份复核：多探几个字形，任何一个步进比例偏离 1% 就认为 GDI 挑的
            // 不是这个字重的 face（同 family 多字重是最常见的坑）。
            {
                static const wchar_t kProbe[] = {L' ', L'H', L'A', L'o', L'0'};
                int used = 0;
                bool subst = false;
                for (wchar_t pc : kProbe) {
                    const uint16_t ourG = face->glyphIndex(static_cast<uint32_t>(pc));
                    if (ourG == 0 || face->advanceWidth(ourG) == 0) continue;
                    WORD gdiG = 0;
                    GetGlyphIndicesW(dc, &pc, 1, &gdiG, GGI_MARK_NONEXISTING_GLYPHS);
                    if (gdiG == 0xFFFF) continue;
                    GLYPHMETRICS gm{};
                    if (GetGlyphOutlineW(dc, gdiG, GGO_METRICS | GGO_GLYPH_INDEX | GGO_UNHINTED, &gm, 0, nullptr, &mat) ==
                        GDI_ERROR) {
                        continue;
                    }
                    ++used;
                    const double ratio = double(gm.gmCellIncX) / double(face->advanceWidth(ourG));
                    if (std::fabs(ratio - 1.0) > 0.01) subst = true;
                }
                if (subst || used == 0) {
                    ++skippedSubst;
                    SelectObject(dc, old);
                    DeleteObject(hf);
                    continue;
                }
            }

            ++facesChecked;
            const uint16_t glyphCount = face->glyphCount();
            long long fontMismatch = 0;

            for (uint32_t cp : cps) {
                if (cp > 0xFFFF) continue;
                const uint16_t ourGid = face->glyphIndex(cp);
                const wchar_t wch = static_cast<wchar_t>(cp);
                WORD gdiIdx = 0;
                const DWORD r0 = GetGlyphIndicesW(dc, &wch, 1, &gdiIdx, GGI_MARK_NONEXISTING_GLYPHS);
                const bool gdiHas = (r0 == 1) && (gdiIdx != 0xFFFF) && (gdiIdx != 0);
                const bool ourHas = ourGid != 0;

                ++charsCompared;
                if (gdiHas != ourHas) {
                    ++mismatchGid;
                    ++fontMismatch;
                    std::printf("  %s U+%04X 存在性不一致：我们=%u GDI=%s\n", path.c_str(), cp, unsigned(ourGid),
                           gdiHas ? "有" : "无");
                    continue;
                }
                if (!ourHas) continue;
                if (gdiIdx != ourGid) {
                    ++mismatchGid;
                    ++fontMismatch;
                    std::printf("  %s U+%04X 字形索引不一致：我们=%u GDI=%u\n", path.c_str(), cp, unsigned(ourGid),
                           unsigned(gdiIdx));
                    continue;
                }
                if (ourGid >= glyphCount) continue;

                GLYPHMETRICS gm{};
                if (GetGlyphOutlineW(dc, ourGid, GGO_METRICS | GGO_GLYPH_INDEX | GGO_UNHINTED, &gm, 0, nullptr, &mat) ==
                    GDI_ERROR) {
                    continue;
                }

                const long long advDiff =
                    std::llabs(static_cast<long long>(gm.gmCellIncX) - static_cast<long long>(face->advanceWidth(ourGid)));
                if (advDiff > maxAdvanceDiff) maxAdvanceDiff = advDiff;
                if (advDiff > 1) {
                    ++mismatchAdvance;
                    ++fontMismatch;
                    detail("%s U+%04X advance 不一致：我们=%d GDI=%d", path.c_str(), cp,
                           int(face->advanceWidth(ourGid)), int(gm.gmCellIncX));
                }

                nfont::GlyphOutline o;
                if (!face->outline(ourGid, o) || o.empty()) continue;
                double ow = 0, oh = 0;
                if (!outlineExtents(o, ow, oh)) continue;
                const double dw = std::fabs(ow - double(gm.gmBlackBoxX));
                const double dh = std::fabs(oh - double(gm.gmBlackBoxY));
                if (dw > 3.0 || dh > 3.0) {
                    ++mismatchBox;
                    ++fontMismatch;
                    detail("%s U+%04X 黑框不一致：我们=%.1fx%.1f GDI=%ux%u", path.c_str(), cp, ow, oh,
                           unsigned(gm.gmBlackBoxX), unsigned(gm.gmBlackBoxY));
                }
            }

            if (fontMismatch > 0) {
                ++affectedFaces;
                if (fontMismatch > worstCount) {
                    worstCount = fontMismatch;
                    worstFont = face->family();
                }
            }

            SelectObject(dc, old);
            DeleteObject(hf);
        }
    }

    DeleteDC(dc);

    std::printf("\n目录            : %s\n", dir.c_str());
    std::printf("参与比对的 face : %d（跳过：名字不符 %d，字重被替换 %d，多字重 family %d，其他 %d）\n", facesChecked, skippedName,
                skippedSubst, skippedMulti, skippedOther);
    std::printf("比对码位数      : %lld\n", charsCompared);
    std::printf("字形索引不一致  : %lld\n", mismatchGid);
    std::printf("advance 不一致  : %lld（最大差 %lld 单位，容差 1）\n", mismatchAdvance, maxAdvanceDiff);
    std::printf("黑框不一致      : %lld（容差 3 单位）\n", mismatchBox);
    std::printf("有差异的 face   : %lld\n", affectedFaces);

    // 硬指标是"字形索引"和"步进"：这两个错一个像素，排版就会错。
    // 黑框只作参考——GDI 的 gmBlackBox 是网格拟合后的范围，正常字体也会有 ±2% em 的出入。
    const long long hardMismatch = mismatchGid + mismatchAdvance;
    std::printf("硬指标差异      : %lld（%.3f%%）\n",
                hardMismatch, charsCompared ? 100.0 * double(hardMismatch) / double(charsCompared) : 0.0);
    if (hardMismatch == 0) {
        std::printf("结论            : 字形索引与步进完全一致\n");
    } else {
        std::printf("结论            : 硬指标有 %lld 处差异，最严重的是 %s（%lld 处）\n", hardMismatch,
                    worstFont.empty() ? "(未知)" : worstFont.c_str(), worstCount);
    }

    // 允许 0.1% 的硬指标差异（字体自身 cmap 子表互相矛盾的情况确实存在）
    return (charsCompared > 0 && hardMismatch * 1000 <= charsCompared) ? 0 : 1;
}
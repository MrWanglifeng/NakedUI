// nfont_gsub2：GSUB Context/ChainContext 的 format 1/2 解析与 GDEF mark 过滤回归测试。
//
// 用的都是系统里真实存在的字体（缺字体就跳过，不算失败）：
//   SitkaVF.ttf    希腊文 calt 是 ChainContextFormat2（类匹配）
//   monbaiti.ttf   蒙古文 rclt：ContextFormat2 + ChainContextFormat1/2 + MarkGlyphSets
//   LeelawUI.ttf   泰文 ccmp：ContextFormat1 + UseMarkFilteringSet / IgnoreMarks
// 解析层面查"到底认出来了多少规则"，行为层面查"整形结果有没有真的变"。
#include "nfont/face.h"
#include "nfont/shape.h"

#include "face_data.h"
#include "gdef_data.h"
#include "gsub_data.h"

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace {

int g_pass = 0;
int g_fail = 0;
int g_skip = 0;

void check(bool ok, const char* name, const std::string& note = std::string()) {
    if (ok) {
        ++g_pass;
        std::printf("  [PASS] %s %s\n", name, note.c_str());
    } else {
        ++g_fail;
        std::printf("  [FAIL] %s %s\n", name, note.c_str());
    }
}

void skip(const char* name) {
    ++g_skip;
    std::printf("  [SKIP] %s（字体不存在）\n", name);
}

std::string fontPath(const wchar_t* file) {
    namespace fs = std::filesystem;
    std::vector<fs::path> roots = {L"C:\\Windows\\Fonts"};
    const wchar_t* windir = _wgetenv(L"WINDIR");
    if (windir != nullptr) roots.push_back(fs::path(windir) / L"Fonts");
    for (const auto& r : roots) {
        const fs::path p = r / file;
        std::error_code ec;
        if (fs::exists(p, ec)) return p.string();
    }
    return std::string();
}

std::unique_ptr<nfont::Face> openFace(const std::string& path) {
    if (path.empty()) return nullptr;
    std::string err;
    auto face = nfont::Face::loadFile(path, 0, nullptr, &err);
    if (!face || !face->valid()) return nullptr;
    return face;
}

// 统计 Context/ChainContext 的 format 1/2 规则数量
struct ContextStats {
    int fmt1Lookups = 0;
    int fmt2Lookups = 0;
    int fmt3Lookups = 0;
    size_t rules = 0;
    size_t ruleSets = 0;
    int markFilteredLookups = 0;
    int markSetLookups = 0;
};

ContextStats statsOf(const nfont::Face& face) {
    ContextStats s;
    const nfont::detail::FaceData* dp = nfont::detail::faceDataOf(face);
    if (dp == nullptr) return s;
    if (!const_cast<nfont::detail::FaceData*>(dp)->parseGsub()) return s;
    const auto& gsub = dp->gsub;
    for (const auto& lk : gsub.lookups) {
        // 标志位统计不分 lookup 类型：GPOS 之外的 mark 过滤也挂在 type 1/4 上
        if ((lk.flag & 0x000E) != 0) ++s.markFilteredLookups;
        if ((lk.flag & 0x0010) != 0) ++s.markSetLookups;
        if (lk.type != 5 && lk.type != 6) continue;
        if (!lk.ruleSets.empty()) {
            if (lk.classBased) {
                ++s.fmt2Lookups;
            } else {
                ++s.fmt1Lookups;
            }
            s.ruleSets += lk.ruleSets.size();
            s.rules += lk.rules.size();
        } else if (!lk.rules.empty()) {
            ++s.fmt3Lookups;
            s.rules += lk.rules.size();
        }
    }
    return s;
}

// GDEF 分类统计
struct GdefStats {
    bool loaded = false;
    int base = 0, ligature = 0, mark = 0, component = 0;
    int markAttachClasses = 0;
    size_t markSets = 0;
};

GdefStats gdefOf(const nfont::Face& face) {
    GdefStats g;
    const nfont::detail::FaceData* dp = nfont::detail::faceDataOf(face);
    if (dp == nullptr) return g;
    nfont::detail::FaceData* m = const_cast<nfont::detail::FaceData*>(dp);
    m->parseGdef();
    const auto& d = dp->gdef;
    g.loaded = d.loaded;
    g.markSets = d.markGlyphSets.size();
    for (uint16_t gid = 0; gid < face.glyphCount() && gid < 4000; ++gid) {
        switch (d.classOf(gid)) {
            case 1: ++g.base; break;
            case 2: ++g.ligature; break;
            case 3: ++g.mark; break;
            case 4: ++g.component; break;
            default: break;
        }
    }
    (void)g.markAttachClasses;
    return g;
}

bool sameGlyphs(const std::vector<nfont::ShapedGlyph>& a, const std::vector<nfont::ShapedGlyph>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i].gid != b[i].gid) return false;
    }
    return true;
}

std::string glyphsToString(const std::vector<nfont::ShapedGlyph>& gs) {
    std::string s;
    for (const auto& g : gs) {
        s += std::to_string(g.gid);
        s += ' ';
    }
    return s;
}

void testSitka() {
    const std::string path = fontPath(L"SitkaVF.ttf");
    if (path.empty()) return skip("SitkaVF：ChainContextFormat2 解析");
    auto face = openFace(path);
    if (!face) return skip("SitkaVF：ChainContextFormat2 解析");

    const ContextStats s = statsOf(*face);
    check(s.fmt2Lookups > 0, "Sitka 认出 ChainContextFormat2（按类）", "lookups=" + std::to_string(s.fmt2Lookups));
    check(s.rules > 0, "Sitka 类规则展开出 rule", "rules=" + std::to_string(s.rules));
    const GdefStats g = gdefOf(*face);
    check(g.loaded, "Sitka 有 GDEF 分类", "base=" + std::to_string(g.base) + " mark=" + std::to_string(g.mark));

    // 希腊文 calt：带 tonos 的元音 + Iota → Iota.small（ypogegrammeni）
    nfont::ShapeOptions on;
    on.script = "grek";
    nfont::ShapeOptions off;
    off.contextual = false;
    off.script = "grek";
    nfont::ShapeResult rOn;
    nfont::ShapeResult rOff;
    const std::string text = "\xCE\x86\xCE\x99";  // U+0386 U+0399 "ΆΙ"
    nfont::shape(*face, text, on, rOn);
    nfont::shape(*face, text, off, rOff);
    check(rOn.substitutions > 0, "希腊文 ΆΙ 触发了类上下文替换", "subs=" + std::to_string(rOn.substitutions));
    check(!sameGlyphs(rOn.glyphs, rOff.glyphs), "关掉 calt 后字形不同（确实来自上下文规则）",
          "on=[" + glyphsToString(rOn.glyphs) + "] off=[" + glyphsToString(rOff.glyphs) + "]");
}

void testMongolian() {
    const std::string path = fontPath(L"monbaiti.ttf");
    if (path.empty()) return skip("monbaiti：fmt1 + MarkGlyphSets");
    auto face = openFace(path);
    if (!face) return skip("monbaiti：fmt1 + MarkGlyphSets");

    const ContextStats s = statsOf(*face);
    check(s.fmt1Lookups > 0, "monbaiti 认出 ChainContextFormat1（逐字形）", "lookups=" + std::to_string(s.fmt1Lookups));
    check(s.fmt2Lookups > 0, "monbaiti 认出 ContextFormat2（按类）", "lookups=" + std::to_string(s.fmt2Lookups));
    check(s.markSetLookups > 0, "monbaiti 的 lookup 用了 UseMarkFilteringSet",
          "lookups=" + std::to_string(s.markSetLookups));
    const GdefStats g = gdefOf(*face);
    check(g.loaded && g.markSets > 0, "monbaiti GDEF 带 MarkGlyphSets", "sets=" + std::to_string(g.markSets));
    check(g.mark > 0, "monbaiti GDEF 分出了 mark",
          "mark=" + std::to_string(g.mark));
}

void testThai() {
    const std::string path = fontPath(L"LeelawUI.ttf");
    if (path.empty()) return skip("LeelawUI：ContextFormat1 + mark 过滤");
    auto face = openFace(path);
    if (!face) return skip("LeelawUI：ContextFormat1 + mark 过滤");

    const ContextStats s = statsOf(*face);
    check(s.fmt1Lookups > 0, "LeelawUI 认出 ContextFormat1（逐字形）", "lookups=" + std::to_string(s.fmt1Lookups));
    check(s.markFilteredLookups > 0, "LeelawUI 有带 IgnoreMarks / mark 集标志的 lookup",
          "lookups=" + std::to_string(s.markFilteredLookups));

    // 泰文：ก + ำ（SARA AM）。ccmp 会把 SARA AM 分解成 nikhahit + sara aa，
// 这是泰文整形的必经一步，也是 fmt1 规则真正被执行的用例。
    nfont::ShapeOptions opt;
    nfont::ShapeResult r;
    const std::string text = "\xE0\xB8\x81\xE0\xB8\xB3";  // ก ำ
    check(nfont::shape(*face, text, opt, r) && r.ok, "泰文整形不报错");
    check(r.substitutions > 0, "泰文 กำ 经过 ccmp 上下文替换", "subs=" + std::to_string(r.substitutions));
    check(r.glyphs.size() == 3, "SARA AM 被拆成两个字形（2 码位 → 3 字形）",
          "glyphs=" + std::to_string(r.glyphs.size()));
    check(r.usedMarkFilter, "整形过程中确实跳过了 mark（lookupFlag 生效）");
}

} // namespace

int main() {
    std::printf("== GSUB format 1/2 + GDEF mark 过滤 ==\n");
    testSitka();
    testMongolian();
    testThai();
    std::printf("\n==============\nPASS %d / FAIL %d / SKIP %d\n", g_pass, g_fail, g_skip);
    return g_fail == 0 ? 0 : 1;
}
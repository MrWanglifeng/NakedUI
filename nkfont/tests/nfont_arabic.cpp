// nfont_arabic：#45 阿拉伯文连接形式（isol/init/medi/fina）回归测试。
//
// 判据用"呈现形式码位"做真值：字体里 U+FE90（final be）、U+FE91（initial be）、
// U+FE92（medial be）各自有独立字形，cmap 一查就能拿到 gid。
// 于是整形 "بب" 必须恰好得到 [cmap(FE91), cmap(FE90)]，与具体字体无关。
//
// 注意 Arial 是个特例：它的 U+0628 基础字形本身就画成"词尾形"，
// fina 映射是恒等、medi 也回落到 FE91，无法用来验证。所以优先选 Tahoma/Times。
#include "nfont/face.h"
#include "nfont/shape.h"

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
    std::printf("  [SKIP] %s（字体不存在或缺少阿拉伯文 GSUB）\n", name);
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

// 依次尝试几个系统字体，挑一个"四形式齐全且互不相同"的（Arial 不合格，见文件头）
std::unique_ptr<nfont::Face> openArabicFace() {
    const wchar_t* candidates[] = {L"tahoma.ttf", L"times.ttf", L"segoeui.ttf", L"arial.ttf"};
    for (const wchar_t* f : candidates) {
        auto face = openFace(fontPath(f));
        if (!face) continue;
        if (!nfont::hasFeature(*face, "init") || !nfont::hasFeature(*face, "fina")) continue;
        const uint16_t base = face->glyphIndex(0x0628);
        const uint16_t fin = face->glyphIndex(0xFE90);
        const uint16_t ini = face->glyphIndex(0xFE91);
        const uint16_t med = face->glyphIndex(0xFE92);
        if (base == 0 || fin == 0 || ini == 0 || med == 0) continue;
        if (base == fin || fin == ini || ini == med) continue;  // 区分度不够，换下一个
        return face;
    }
    return nullptr;
}

std::vector<uint16_t> shapeGids(const nfont::Face& face, const std::vector<uint32_t>& cps, bool* usedJoining,
                                std::size_t* subs) {
    nfont::ShapeOptions opt;
    nfont::ShapeResult r;
    std::vector<uint16_t> out;
    if (!nfont::shape(face, cps, opt, r)) return out;
    for (const auto& g : r.glyphs) out.push_back(g.gid);
    if (usedJoining != nullptr) *usedJoining = r.usedJoining;
    if (subs != nullptr) *subs = r.substitutions;
    return out;
}

std::vector<uint32_t> u32(std::initializer_list<uint32_t> l) { return std::vector<uint32_t>(l); }

std::string g(uint16_t a, uint16_t b) { return std::to_string(a) + "," + std::to_string(b); }

} // namespace

int main() {
    std::printf("nfont_arabic\n");

    auto face = openArabicFace();
    if (!face) {
        skip("阿拉伯连写全部用例");
        std::printf("PASS %d / FAIL %d / SKIP %d\n", g_pass, g_fail, g_skip);
        return g_fail == 0 ? 0 : 1;
    }
    std::printf("  字体：%s\n", face->postScriptName().c_str());

    const uint32_t BEH = 0x0628;   // ب
    const uint32_t ALEF = 0x0627;  // ا
    const uint16_t gBase = face->glyphIndex(BEH);
    const uint16_t gFina = face->glyphIndex(0xFE90);
    const uint16_t gInit = face->glyphIndex(0xFE91);
    const uint16_t gMedi = face->glyphIndex(0xFE92);
    std::printf("  真值：base=%u fina=%u init=%u medi=%u\n", unsigned(gBase), unsigned(gFina), unsigned(gInit),
                unsigned(gMedi));

    // 1) 单词 = 首字 init + 末字 fina
    bool j2 = false;
    std::size_t s2 = 0;
    const std::vector<uint16_t> pair = shapeGids(*face, u32({BEH, BEH}), &j2, &s2);
    check(pair.size() == 2, "بب 输出 2 个字形", std::to_string(pair.size()));
    check(j2, "阿拉伯文本触发连接流程（usedJoining）");
    check(s2 == 2, "两个字母各发生一次替换（init+fina）", "subs=" + std::to_string(s2));
    if (pair.size() == 2) {
        check(pair[0] == gInit, "首字母 → initial（U+FE91 字形）", g(pair[0], gInit));
        check(pair[1] == gFina, "末字母 → final（U+FE90 字形）", g(pair[1], gFina));
    }

    // 2) 三字母：init / medi / fina
    std::size_t s3 = 0;
    const std::vector<uint16_t> trio = shapeGids(*face, u32({BEH, BEH, BEH}), nullptr, &s3);
    check(trio.size() == 3, "ببب 输出 3 个字形", std::to_string(trio.size()));
    check(s3 == 3, "三字母共 3 次替换", "subs=" + std::to_string(s3));
    if (trio.size() == 3) {
        check(trio[0] == gInit, "首字 → initial", g(trio[0], gInit));
        check(trio[1] == gMedi, "中间字 → medial（U+FE92 字形）", g(trio[1], gMedi));
        check(trio[2] == gFina, "末字 → final", g(trio[2], gFina));
    }

    // 3) 孤立：没有邻居时用 isol（多数系统字体 isol 为空，基础字形即孤立形）
    std::size_t s1 = 0;
    const std::vector<uint16_t> isol = shapeGids(*face, u32({BEH}), nullptr, &s1);
    check(isol.size() == 1 && isol[0] != 0, "孤立 ب 有字形");
    if (isol.size() == 1) {
        check(isol[0] == gBase || isol[0] == face->glyphIndex(0xFE8F), "孤立 ب = 基础字形或 U+FE8F",
              std::to_string(isol[0]));
    }

    // 4) ZWNJ 切断：两侧都拿孤立形式
    const std::vector<uint16_t> cut = shapeGids(*face, u32({BEH, 0x200C, BEH}), nullptr, nullptr);
    check(cut.size() == 3, "ب<ZWNJ>ب 保留 3 个字形", std::to_string(cut.size()));
    if (cut.size() == 3) {
        check(cut[0] != gInit, "ZWNJ 前字母不取 initial", std::to_string(cut[0]));
        check(cut[2] != gFina, "ZWNJ 后字母不取 final", std::to_string(cut[2]));
    }

    // 5) 右连型（ا 只连前一个）：后面跟 ب 时它不是 init，ب 也不是 fina
    const uint16_t gAlef = face->glyphIndex(ALEF);
    const std::vector<uint16_t> alefPair = shapeGids(*face, u32({ALEF, BEH}), nullptr, nullptr);
    check(alefPair.size() == 2, "اب 输出 2 个字形");
    if (alefPair.size() == 2) {
        check(alefPair[0] == gAlef || alefPair[0] != gInit, "ا 不取 initial 形（R 型不连后面）",
              std::to_string(alefPair[0]));
    }

    // 6) 附标（harakat）透明：بَ + ب 仍然 init + fina
    const std::vector<uint16_t> withMark = shapeGids(*face, u32({BEH, 0x064E, BEH}), nullptr, nullptr);
    check(withMark.size() == 3, "带 harakat 输出 3 个字形（附标不吞字）", std::to_string(withMark.size()));
    if (withMark.size() == 3) {
        check(withMark[0] == gInit, "附标不打断左连接（首字仍 initial）", g(withMark[0], gInit));
        check(withMark[2] == gFina, "附标之后仍是 final", g(withMark[2], gFina));
    }

    // 7) 拉丁文本不跑连接
    bool jLatin = true;
    shapeGids(*face, u32({'a', 'b', 'c'}), &jLatin, nullptr);
    check(!jLatin, "拉丁文本不跑连接（usedJoining=false）");

    // 8) 呈现形式区（FE91）不再重选：单字就是它自己
    bool jPres = true;
    const std::vector<uint16_t> pres = shapeGids(*face, u32({0xFE91}), &jPres, nullptr);
    check(pres.size() == 1 && pres[0] == gInit, "U+FE91 原样保留（不重复成形）",
          pres.empty() ? std::string("空") : std::to_string(pres[0]));

    std::printf("PASS %d / FAIL %d / SKIP %d\n", g_pass, g_fail, g_skip);
    return g_fail == 0 ? 0 : 1;
}
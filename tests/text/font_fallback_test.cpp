// 缺字回退链验收（TtfFontEngine 侧）。
//
// 验的不是"某个字能不能画"，而是"由哪个字体画"：
//   * 按书写系统分流：谚文 → 韩文字体、泰文 → Leelawadee、天城文 → Nirmala、
//     藏文 → Himalaya、假名 → Yu Gothic、数学符号 → Cambria Math、emoji → Segoe UI Emoji；
//   * 回退表是引擎级共享的：实例 A 建好之后，别的实例触发新语种加载，A 也要能用上
//     （老实现把表在每个实例里拷一份快照，A 只能一直方框）；
//   * 回退跟着实例的粗体走，不再是"永远常规字重"；
//   * 同一码位重复查询只回退一次（实例字形缓存有效）。
#include "nakedui/graphics/font.h"
#include "platform/win32/win32_font_catalog.h"
#include "text/ttf_font_engine.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_checks = 0;
int g_failures = 0;

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::printf("  [FAIL] %s\n", what.c_str());
    }
}

FontId makeFont(TtfFontEngine& engine, const char* family, bool bold = false, const char* language = nullptr,
                float pointSize = 14.f) {
    FontSpec spec;
    spec.family = family;
    spec.pointSize = pointSize;
    spec.bold = bold;
    if (language != nullptr) spec.language = language;
    return engine.createFont(spec, 1.0f);
}

// "Segoe UI" 之类的基础族绝不包含下列文字的字形，所以这些码位一定要靠回退链
struct Case {
    uint32_t cp;
    const char* utf8;        // 仅用于打印
    const char* const* allow; // 允许命中的族名片段（任一命中即通过）
    bool allowPrimary;       // 允许主字体自己画（符号类本来就该主字体优先，比如 Segoe UI 有 ∑）
};

const char* const kHangul[] = {"Malgun Gothic", "Gulim", "Dotum", "Batang", nullptr};
const char* const kThai[] = {"Leelawadee UI", "Leelawadee", "Tahoma", nullptr};
const char* const kDevanagari[] = {"Nirmala UI", "Mangal", "Arial Unicode MS", nullptr};
const char* const kTibetan[] = {"Microsoft Himalaya", nullptr};
const char* const kKana[] = {"Yu Gothic", "Meiryo", "MS Gothic", "MS UI Gothic", nullptr};
const char* const kEmoji[] = {"Segoe UI Emoji", "Segoe UI Symbol", nullptr};
const char* const kMath[] = {"Cambria Math", "Segoe UI Symbol", "Cambria", nullptr};
const char* const kHebrew[] = {"Gisha", "Tahoma", "Arial", "David", "Segoe UI", nullptr};

bool allowed(const std::string& source, const char* const* allow) {
    for (const char* const* p = allow; *p != nullptr; ++p) {
        if (source.find(*p) != std::string::npos) return true;
    }
    return false;
}

// 族名里的字重：glyphSource 返回 "Family/700"
int weightOf(const std::string& source) {
    const size_t slash = source.rfind('/');
    if (slash == std::string::npos) return 0;
    return std::atoi(source.c_str() + slash + 1);
}

} // namespace

int main() {
    TtfFontEngine engine(&win32::resolveFontFiles);

    // 主字体故意选覆盖面最窄的 Segoe UI：只要链是对的，下面这些码位都必须由"对的族"画出来
    const FontId ui = makeFont(engine, "Segoe UI");
    check(ui != 0, "Segoe UI 实例建立");

    // ---- 1. 按书写系统分流 ----
    const Case cases[] = {
        {0xD55C, "한", kHangul, false},       {0xAE00, "글", kHangul, false},
        {0x0E01, "ก", kThai, false},          {0x0E2B, "ห", kThai, false},
        {0x0905, "अ", kDevanagari, false},    {0x0915, "क", kDevanagari, false},
        {0x0F40, "ཀ", kTibetan, false},
        {0x30A2, "ア", kKana, false},         {0x3042, "あ", kKana, false},
        {0x1F600, "😀", kEmoji, false},       {0x1F680, "🚀", kEmoji, false},
        // ∑ 这类常见运算符 Segoe UI 自己就有：主字体命中才是正确行为，不该硬退到 Cambria Math
        {0x2200, "∀", kMath, true},           {0x2211, "∑", kMath, true},
        {0x05D0, "א", kHebrew, true},
    };
    for (const Case& c : cases) {
        const GlyphId g = engine.glyph(ui, c.cp);
        const std::string src = engine.glyphSource(ui, g);
        check(g != 0, std::string("字形存在 U+") + std::to_string(c.cp) + " " + c.utf8);
        check(allowed(src, c.allow) || (c.allowPrimary && src.find("Segoe UI/") != std::string::npos),
              std::string("由对的族画 U+") + std::to_string(c.cp) + " " + c.utf8 + " → " + src);
        std::printf("  U+%04X %-4s → %s\n", c.cp, c.utf8, src.c_str());
    }

    // ---- 2. 回退表是引擎级共享的（老实现的快照 bug 回归）----
    // A 先建并触发汉字链加载；B 再触发谚文链（表被追加）；回到 A 问谚文必须能画。
    // 两个实例字号故意不同：同 spec 会被 createFont 去重成同一个 FontId，那就测不到"两个实例"了。
    {
        const FontId a = makeFont(engine, "Segoe UI", false, nullptr, 15.f);
        const GlyphId han = engine.glyph(a, 0x4E2D);   // 中：加载 Han 链
        check(han != 0, "实例 A：汉字可画");

        const FontId b = makeFont(engine, "Segoe UI", false, nullptr, 16.f);
        check(b != a, "A 与 B 是两个不同实例");
        const GlyphId hangulB = engine.glyph(b, 0xD55C);  // 한：加载 Hangul 链并追加进共享表
        check(hangulB != 0, "实例 B：谚文可画");

        const GlyphId hangulA = engine.glyph(a, 0xD55C);
        check(hangulA != 0, "实例 A 也能画谚文（共享表，不是各自快照）");
        check(allowed(engine.glyphSource(a, hangulA), kHangul), "实例 A 的谚文落到韩文字体");
        // 同一个字形号必须一致：共享表意味着两个实例编出来的槽位是同一个
        check(hangulA == hangulB, "两个实例对同一码位编出相同 GlyphId");
    }

    // ---- 3. 回退跟实例的粗体走 ----
    {
        const FontId boldUi = makeFont(engine, "Segoe UI", true);
        const GlyphId g = engine.glyph(boldUi, 0xD55C);
        const std::string src = engine.glyphSource(boldUi, g);
        check(g != 0, "粗体实例：谚文可画");
        check(allowed(src, kHangul), "粗体实例：谚文落到韩文字体 → " + src);
        // 本机有 malgunbd.ttf（700）；只有 Regular 时字重是 400，这条断言只守"没有退回常规"
        check(weightOf(src) >= 600, "粗体实例：拿的是粗体字面，不是常规 → " + src);

        const FontId regularUi = makeFont(engine, "Segoe UI");
        const std::string srcRegular = engine.glyphSource(regularUi, engine.glyph(regularUi, 0xD55C));
        check(weightOf(srcRegular) < 600, "常规实例：拿到常规字面 → " + srcRegular);
        check(src != srcRegular, "粗体与常规落在不同字面");
    }

    // ---- 4. 同码位只回退一次 ----
    {
        // 字号避开上面用过的：同 spec 会复用实例，那测的就是别的实例的缓存了
        const FontId f = makeFont(engine, "Segoe UI", false, nullptr, 17.f);
        const std::size_t before = engine.fallbackHits();
        const GlyphId g1 = engine.glyph(f, 0x0E01);
        const std::size_t afterFirst = engine.fallbackHits();
        const GlyphId g2 = engine.glyph(f, 0x0E01);
        const std::size_t afterSecond = engine.fallbackHits();
        check(g1 == g2, "同码位两次查询字形一致");
        check(afterFirst == before + 1, "第一次查询回退命中 +1");
        check(afterSecond == afterFirst, "第二次查询走实例缓存，不再 +1");
    }

    // ---- 5. 繁体语境优先繁体字体 ----
    // 简体 YaHei 里也有"灣"，所以这条不能被主字体或简体链抢先
    {
        const FontId trad = makeFont(engine, "Segoe UI", false, "zh-Hant");
        const GlyphId g = engine.glyph(trad, 0x7063);   // 灣
        const std::string src = engine.glyphSource(trad, g);
        check(g != 0, "繁体语境：汉字可画");
        check(src.find("JhengHei") != std::string::npos || src.find("MingLiU") != std::string::npos ||
                  src.find("PMingLiU") != std::string::npos,
              "繁体语境：落到 JhengHei/MingLiU → " + src);

        const FontId simplified = makeFont(engine, "Segoe UI");
        const std::string srcS = engine.glyphSource(simplified, engine.glyph(simplified, 0x7063));
        check(srcS.find("YaHei") != std::string::npos || srcS.find("SimSun") != std::string::npos,
              "简体语境：落到 YaHei/SimSun → " + srcS);
    }

    // ---- 6. 冷僻平面不崩（字有没有取决于系统装没装扩展字体）----
    {
        const GlyphId g = engine.glyph(ui, 0x20000);   // 𠀀，扩展 B
        std::printf("  U+20000 → %s（%s）\n", g != 0 ? "有字形" : "无字形（系统未装扩展字体）",
                    engine.glyphSource(ui, g).c_str());
        check(true, "扩展 B 查询不崩");
    }

    std::printf("\n[font_fallback_test] 断言 %d 条, 失败 %d 条\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}

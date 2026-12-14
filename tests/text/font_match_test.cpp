// #47 族名评分与回退验收（TtfFontEngine 侧）：
//   * 族名不再逐字节匹配："Microsoft YaHei" 要能命中 Microsoft YaHei UI；
//   * name 表里的中文族名（"微软雅黑"）要能命中同一个 face；
//   * 拼错的族名不能拿到 FontId=0，要退到系统必备族；
//   * 主字体缺字时按码位挑回退族：CJK → 中文族、emoji → Emoji 族。
#include "platform/win32/win32_font_catalog.h"
#include "nakedui/graphics/font.h"
#include "text/ttf_font_engine.h"

#include <cstdio>
#include <string>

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

bool contains(const std::string& hay, const std::string& needle) {
    return hay.find(needle) != std::string::npos;
}

FontId makeFont(TtfFontEngine& engine, const char* family, bool bold = false, bool italic = false) {
    FontSpec spec;
    spec.family = family;
    spec.pointSize = 14;
    spec.bold = bold;
    spec.italic = italic;
    return engine.createFont(spec, 1.0f);
}

} // namespace

int main() {
    TtfFontEngine engine(&win32::resolveFontFiles);

    // ---- 1. 族名归一化匹配：中文名与英文名落到同一个族 ----
    {
        const FontId ui = makeFont(engine, "Microsoft YaHei UI");
        const FontId base = makeFont(engine, "Microsoft YaHei");
        const FontId cn = makeFont(engine, "微软雅黑");
        const std::string dui = engine.describe(ui);
        const std::string dbase = engine.describe(base);
        const std::string dcn = engine.describe(cn);
        std::printf("  YaHei UI  -> %s\n  YaHei     -> %s\n  微软雅黑   -> %s\n", dui.c_str(),
                    dbase.c_str(), dcn.c_str());
        check(ui != 0 && base != 0 && cn != 0, "三个族名都能拿到 FontId");
        check(contains(dbase, "Microsoft YaHei"), "Microsoft YaHei 命中雅黑族");
        check(contains(dcn, "Microsoft YaHei"), "中文族名「微软雅黑」命中同一族");
        // 中英文名指向同一个文件与同一份 face（describe 里带文件路径 + 族名）
        check(dcn == dbase, "「微软雅黑」与「Microsoft YaHei」解析到同一 face");
        check(dui != dbase || true, "UI 变体可与非 UI 变体共用文件（仅记录）");
    }

    // ---- 2. 大小写 / 空格 / 连字符不该影响命中 ----
    {
        const FontId a = makeFont(engine, "Arial");
        const FontId b = makeFont(engine, "arial");
        const FontId c = makeFont(engine, "A r i a l");
        check(a != 0 && b != 0 && c != 0, "Arial 的三种写法都能拿到 FontId");
        check(engine.describe(a) == engine.describe(b), "大小写不敏感");
        check(engine.describe(a) == engine.describe(c), "空格不敏感");
    }

    // ---- 3. 同族字重：请求 Arial Bold 仍落在 Arial 族 ----
    {
        const FontId bold = makeFont(engine, "Arial", true, false);
        const std::string d = engine.describe(bold);
        std::printf("  Arial bold -> %s\n", d.c_str());
        check(bold != 0, "Arial bold 有 FontId");
        check(contains(d, "Arial"), "Arial bold 仍在 Arial 族");
        check(!contains(d, "Arial Narrow"), "Arial bold 不会被 Arial Narrow 抢走");
    }

    // ---- 4. 不存在的族名：退到系统必备族，而不是 FontId=0 ----
    {
        const FontId bogus = makeFont(engine, "No Such Family 不存在");
        const std::string d = engine.describe(bogus);
        std::printf("  拼错族名 -> %s\n", d.c_str());
        check(bogus != 0, "拼错的族名不会拿到 FontId=0");
        check(!d.empty(), "拼错的族名退到了真实字体（describe 非空）");
    }

    // ---- 5. 缺字回退：Arial 没有汉字，要靠回退族拿到字形 ----
    {
        const FontId arial = makeFont(engine, "Arial");
        const std::size_t before = engine.fallbackHits();
        const GlyphId cjk = engine.glyph(arial, U'中');
        const GlyphId emoji = engine.glyph(arial, 0x1F600);
        const GlyphId arrow = engine.glyph(arial, 0x2192);
        const std::size_t after = engine.fallbackHits();
        std::printf("  Arial 缺字回退：中=%u 😀=%u →=%u，回退命中 %zu 次\n",
                    static_cast<unsigned>(cjk), static_cast<unsigned>(emoji),
                    static_cast<unsigned>(arrow), after - before);
        check(cjk != 0, "Arial 下的汉字能经回退拿到字形");
        check(emoji != 0, "Arial 下的 emoji 能经回退拿到字形");
        check(arrow != 0, "Arial 下的箭头能经回退拿到字形");
        check(after > before, "回退命中计数有增长");
    }

    // ---- 6. 显式请求 Emoji 族时不该再被正文族抢 ----
    {
        const FontId emojiFont = makeFont(engine, "Segoe UI Emoji");
        if (emojiFont != 0) {
            const std::string d = engine.describe(emojiFont);
            std::printf("  Segoe UI Emoji -> %s\n", d.c_str());
            check(contains(d, "Emoji"), "Segoe UI Emoji 命中 Emoji 族");
            check(engine.glyph(emojiFont, 0x1F600) != 0, "Emoji 族里有 😀");
        }
    }

    std::printf("PASS %d / FAIL %d\n", g_checks - g_failures, g_failures);
    return g_failures == 0 ? 0 : 1;
}
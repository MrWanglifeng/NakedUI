// #52 script / language / features 上抛验收：
//   * FontSpec 的 language 透到 GSUB 的 langsys：Arial + TRK 走 locl，"i" 变无点形；
//   * FontSpec 的 features 能点开字体里默认不跑的 feature：Calibri + smcp 出小型大写；
//   * disabledFeatures 能关掉默认链里的 liga：Calibri 的 "fi" 从连字退回两个字；
//   * 这些字段进实例去重键：只有 features/language 不同的两个 FontSpec 不共用 FontId；
//   * 排版层吃得到：同一个族、同一个字号，开了 smcp 之后行宽会变。
#include "platform/win32/win32_font_catalog.h"
#include "nakedui/graphics/font.h"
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

FontSpec specOf(const char* family, int px = 16) {
    FontSpec s;
    s.family = family;
    s.pointSize = px;
    return s;
}

float advanceSum(const std::vector<ShapedGlyph>& g) {
    float w = 0.f;
    for (const ShapedGlyph& x : g) w += x.advance;
    return w;
}

std::string dump(const std::vector<ShapedGlyph>& g) {
    std::string s;
    for (const ShapedGlyph& x : g) s += std::to_string(static_cast<unsigned>(x.glyph)) + " ";
    return s;
}

} // namespace

int main() {
    TtfFontEngine engine(&win32::resolveFontFiles);
    // 排版层（Font / layoutText）走的是全局引擎，测试里要显式装上
    setFontEngine(&engine);

    // ---- 1. language 透到 langsys：locl（Arial 的 TRK：i → 无点 i）----
    {
        FontSpec plain = specOf("Arial");
        FontSpec turkish = specOf("Arial");
        turkish.language = "TRK";
        turkish.script = "latn";
        const FontId f0 = engine.createFont(plain, 1.0f);
        const FontId f1 = engine.createFont(turkish, 1.0f);
        check(f0 != 0 && f1 != 0, "两种 language 都拿到 FontId");
        check(f0 != f1, "只有 language 不同也是不同实例（不共用 FontId）");

        std::vector<ShapedGlyph> def;
        const uint32_t ci[1] = {U'i'};
        const bool shaped0 = engine.shapeRun(f0, ci, 1, def);
        std::vector<ShapedGlyph> trk;
        const bool shaped1 = engine.shapeRun(f1, ci, 1, trk);
        std::printf("  Arial 'i'：默认 %s(shapeRun=%d) / TRK %s(shapeRun=%d)\n",
                    shaped0 ? dump(def).c_str() : "(逐字路径)", shaped0 ? 1 : 0,
                    shaped1 ? dump(trk).c_str() : "(逐字路径)", shaped1 ? 1 : 0);
        check(!shaped0, "没有整形上下文时单字走逐字路径（不进 GSUB）");
        check(shaped1 && trk.size() == 1, "TRK 下单字也过 GSUB（locl 是 1:1 替换）");
        if (shaped1 && trk.size() == 1) {
            const GlyphId base = engine.glyph(f0, U'i');
            check(trk[0].glyph != base, "TRK 下 locl 换掉了 'i' 的字形");
        }
    }

    // ---- 2. features 点开默认不跑的 feature：smcp（小型大写）----
    {
        FontSpec plain = specOf("Calibri");
        FontSpec small = specOf("Calibri");
        small.features.push_back("smcp");
        const FontId f0 = engine.createFont(plain, 1.0f);
        const FontId f1 = engine.createFont(small, 1.0f);
        check(f0 != 0 && f1 != 0, "Calibri 普通/小型大写都拿到 FontId");
        check(f0 != f1, "只有 features 不同也是不同实例");

        const std::vector<uint32_t> cps = decodeUtf8("hello");
        std::vector<ShapedGlyph> def, smcp;
        const bool ok0 = engine.shapeRun(f0, cps.data(), cps.size(), def);
        const bool ok1 = engine.shapeRun(f1, cps.data(), cps.size(), smcp);
        std::printf("  Calibri hello：默认 %s / smcp %s\n",
                    ok0 ? dump(def).c_str() : "(逐字)", ok1 ? dump(smcp).c_str() : "(逐字)");
        check(ok0 && ok1, "两种配置都能整形");
        check(ok1 && smcp.size() == cps.size(), "smcp 是一对一替换，字形数不变");
        if (ok0 && ok1) {
            bool changed = false;
            for (std::size_t i = 0; i < smcp.size() && i < def.size(); ++i) {
                if (smcp[i].glyph != def[i].glyph) changed = true;
            }
            check(changed, "smcp 真的换掉了字形");
            const float w0 = advanceSum(def);
            const float w1 = advanceSum(smcp);
            std::printf("  行宽 %.2f → %.2f\n", w0, w1);
            // 小型大写的字面比小写宽（小写 x-height 以内的形状被放大成大写骨架），
            // 所以这里只断言"宽度确实变了"，方向不作要求。
            check(w1 != w0, "小型大写的步进与常规小写不同");
        }
    }

    // ---- 3. disabledFeatures 关掉默认链：liga（Calibri 的 fi 连字）----
    {
        FontSpec plain = specOf("Calibri");
        FontSpec noliga = specOf("Calibri");
        noliga.disabledFeatures.push_back("liga");
        const FontId f0 = engine.createFont(plain, 1.0f);
        const FontId f1 = engine.createFont(noliga, 1.0f);
        check(f0 != f1, "只有 disabledFeatures 不同也是不同实例");

        const std::vector<uint32_t> cps = decodeUtf8("fi");
        std::vector<ShapedGlyph> def, nol;
        const bool ok0 = engine.shapeRun(f0, cps.data(), cps.size(), def);
        const bool ok1 = engine.shapeRun(f1, cps.data(), cps.size(), nol);
        std::printf("  Calibri fi：默认 %zu 个字形 / 关 liga %zu 个字形\n", def.size(), nol.size());
        check(ok0 && def.size() == 1, "默认把 fi 连成一个字形");
        check(ok1 && nol.size() == 2, "关掉 liga 后退回 f + i 两个字形");
        if (ok0 && ok1) {
            const float w0 = advanceSum(def);
            const float w1 = advanceSum(nol);
            std::printf("  行宽 %.2f → %.2f\n", w0, w1);
            check(w1 > w0, "连字比两字分开窄");
        }
    }

    // ---- 4. 同配置可复用：同一份 FontSpec 两次拿到的 FontId 必须一样 ----
    {
        FontSpec a = specOf("Calibri");
        a.features.push_back("smcp");
        FontSpec b = specOf("Calibri");
        b.features.push_back("smcp");
        check(engine.createFont(a, 1.0f) == engine.createFont(b, 1.0f), "配置相同复用同一个 FontId");
        check(a == b, "FontSpec::operator== 认 features");
        b.features.push_back("tnum");
        check(!(a == b), "features 多一项就不相等");
    }

    // ---- 5. 排版层：开了 smcp 的行宽真的变了 ----
    {
        Font plain(specOf("Calibri", 32), 1.0f);
        FontSpec smallSpec = specOf("Calibri", 32);
        smallSpec.features.push_back("smcp");
        Font small(smallSpec, 1.0f);
        check(plain.valid() && small.valid(), "两个 Font 都有效");

        const TextLayout l0 = layoutText("hello world", plain, 2000, false);
        const TextLayout l1 = layoutText("hello world", small, 2000, false);
        std::printf("  layoutText 行宽：默认 %d / smcp %d\n", l0.width, l1.width);
        check(l0.width > 0 && l1.width > 0, "两种配置都排出宽度");
        check(l1.width != l0.width, "smcp 改变了整行宽度（features 进了排版）");

        // 缓存不能串：同一个字符串在两份 Font 下交替排版，宽度各自稳定
        const TextLayout again0 = layoutText("hello world", plain, 2000, false);
        const TextLayout again1 = layoutText("hello world", small, 2000, false);
        check(again0.width == l0.width, "普通字重再排一次宽度不变（没有取到 smcp 的缓存）");
        check(again1.width == l1.width, "smcp 再排一次宽度不变");
    }

    std::printf("PASS %d / FAIL %d\n", g_checks - g_failures, g_failures);
    return g_failures == 0 ? 0 : 1;
}
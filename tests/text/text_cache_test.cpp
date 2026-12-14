// 排版缓存 + 整形缓存验收（#35）
//
// 口径：
//   * 布局缓存键 = 引擎代号 + 字体 + 宽度 + 换行/竖排 + 亚像素开关 + 文字；
//   * 命中返回的是副本，布局内容（含插入点表）必须与现算结果完全一致；
//   * 整形缓存只记成功结果（缺字要走回退链），横排/竖排分开；
//   * capacity=0 时缓存关闭，统计不增长。
#include "platform/win32/win32_font_catalog.h"
#include "nakedui/graphics/font.h"
#include "raster/text_tuning.h"
#include "text/ttf_font_engine.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool ok, const std::string& name) {
    if (ok) {
        ++g_pass;
        std::printf("  [PASS] %s\n", name.c_str());
    } else {
        ++g_fail;
        std::printf("  [FAIL] %s\n", name.c_str());
    }
}

bool sameLayout(const TextLayout& a, const TextLayout& b) {
    if (a.width != b.width || a.height != b.height || a.lineHeight != b.lineHeight) return false;
    if (a.rtl != b.rtl || a.vertical != b.vertical) return false;
    if (a.lines.size() != b.lines.size()) return false;
    for (std::size_t i = 0; i < a.lines.size(); ++i) {
        const TextLine& x = a.lines[i];
        const TextLine& y = b.lines[i];
        if (x.width != y.width || x.start != y.start) return false;
        if (x.glyphs.size() != y.glyphs.size() || x.carets.size() != y.carets.size()) return false;
        for (std::size_t k = 0; k < x.glyphs.size(); ++k) {
            if (x.glyphs[k].glyph != y.glyphs[k].glyph || x.glyphs[k].x != y.glyphs[k].x ||
                x.glyphs[k].sp != y.glyphs[k].sp || x.glyphs[k].y != y.glyphs[k].y) {
                return false;
            }
        }
        for (std::size_t k = 0; k < x.carets.size(); ++k) {
            if (std::fabs(x.carets[k].x - y.carets[k].x) > 0.01f || x.carets[k].index != y.carets[k].index) {
                return false;
            }
        }
    }
    return true;
}

} // namespace

int main() {
    TtfFontEngine engine(&win32::resolveFontFiles);
    setFontEngine(&engine);

    FontSpec spec;
    spec.family = "Microsoft YaHei UI";
    spec.pointSize = 16;
    const Font font(spec, 1.f);
    if (!font.valid()) {
        std::printf("SKIP：找不到 Microsoft YaHei UI\n");
        return 0;
    }
    const std::string text = "管道设计手册 PipeDraw 2026";

    // ---------- 1) 布局缓存：关掉缓存现算一份，作为对照
    setLayoutCacheCapacity(0);
    const TextLayout ref = layoutText(text, font, 320, true);
    const TextLayout refV = layoutTextVertical(text, font, 200, true);
    check(layoutCacheSize() == 0, "关闭时缓存为空");

    // ---------- 2) 打开缓存：第一次 miss，第二次 hit，内容一致
    setLayoutCacheCapacity(64);
    clearLayoutCache();
    const std::size_t hit0 = layoutCacheHits();
    const std::size_t miss0 = layoutCacheMisses();
    const TextLayout first = layoutText(text, font, 320, true);
    const TextLayout second = layoutText(text, font, 320, true);
    check(layoutCacheMisses() == miss0 + 1, "第一次是 miss");
    check(layoutCacheHits() == hit0 + 1, "第二次是 hit");
    check(layoutCacheSize() == 1, "只占一条");
    check(sameLayout(first, ref), "缓存结果 = 现算结果");
    check(sameLayout(second, ref), "命中结果 = 现算结果（含插入点表）");
    check(caretX(second, 3) == caretX(ref, 3), "命中后 caretX 一致");

    // ---------- 3) 键的区分度：宽度 / wrap / 竖排 / 文字 各算一条
    const std::size_t sizeBefore = layoutCacheSize();
    layoutText(text, font, 321, true);
    check(layoutCacheSize() == sizeBefore + 1, "宽度不同 → 新条目");
    layoutText(text, font, 320, false);
    check(layoutCacheSize() == sizeBefore + 2, "wrap 不同 → 新条目");
    const TextLayout v = layoutTextVertical(text, font, 200, true);
    check(sameLayout(v, refV), "竖排缓存结果 = 现算");
    check(layoutCacheSize() == sizeBefore + 3, "竖排单独一条");
    layoutText(text + "。", font, 320, true);
    check(layoutCacheSize() == sizeBefore + 4, "文字不同 → 新条目");

    // 命中竖排：再排一次不该新增
    layoutTextVertical(text, font, 200, true);
    check(layoutCacheSize() == sizeBefore + 4, "竖排第二次命中");

    // ---------- 4) 亚像素开关进键：改了 tuning 必须重新排（落笔位置会变）
    {
        const TextTuning old = textTuning();
        TextTuning flipped = old;
        flipped.subpixel = !old.subpixel;
        const std::size_t before = layoutCacheSize();
        setTextTuning(flipped);
        layoutText(text, font, 320, true);
        check(layoutCacheSize() == before + 1, "亚像素开关不同 → 新条目");
        setTextTuning(old);
        layoutText(text, font, 320, true);
        check(layoutCacheSize() == before + 1, "改回原值 → 命中旧条目");
    }

    // ---------- 5) LRU 淘汰：容量 2 只留最近两条
    setLayoutCacheCapacity(2);
    clearLayoutCache();
    layoutText("a", font, -1, false);
    layoutText("b", font, -1, false);
    layoutText("c", font, -1, false);
    check(layoutCacheSize() == 2, "容量 2 只留两条：n=" + std::to_string(layoutCacheSize()));
    const std::size_t h1 = layoutCacheHits();
    layoutText("c", font, -1, false);
    check(layoutCacheHits() == h1 + 1, "最近用过的还在");
    const std::size_t h2 = layoutCacheHits();
    layoutText("a", font, -1, false);
    check(layoutCacheHits() == h2, "被淘汰的重新 miss");

    // ---------- 6) 关闭缓存：统计不再增长
    setLayoutCacheCapacity(0);
    const std::size_t h3 = layoutCacheHits();
    const std::size_t m3 = layoutCacheMisses();
    layoutText("zzz", font, -1, false);
    check(layoutCacheHits() == h3 && layoutCacheMisses() == m3, "关闭后不计命中/未命中");
    check(layoutCacheSize() == 0, "关闭后条目清空");
    setLayoutCacheCapacity(64);

    // ---------- 7) 整形缓存：同一段文字第二次命中，字形完全一致
    engine.clearShapeCache();
    const FontId fid = font.id();
    const std::vector<uint32_t> cps = {'A', 'V', 'f', 'i'};
    std::vector<ShapedGlyph> s1;
    std::vector<ShapedGlyph> s2;
    const bool ok1 = engine.shapeRun(fid, cps.data(), cps.size(), s1);
    const std::size_t sh0 = engine.shapeCacheMisses();
    const bool ok2 = engine.shapeRun(fid, cps.data(), cps.size(), s2);
    check(ok1 && ok2, "两次整形都成功");
    check(engine.shapeCacheMisses() == sh0, "第二次不增加 miss");
    check(engine.shapeCacheHits() >= 1, "第二次计入 hit");
    check(s1.size() == s2.size(), "字形数一致");
    bool same = s1.size() == s2.size();
    for (std::size_t i = 0; same && i < s1.size(); ++i) {
        same = s1[i].glyph == s2[i].glyph && std::fabs(s1[i].x - s2[i].x) < 0.001f &&
               std::fabs(s1[i].advance - s2[i].advance) < 0.001f;
    }
    check(same, "命中结果与首次完全一致");

    // 竖排是另一条键
    std::vector<ShapedGlyph> sv;
    const bool okv = engine.shapeRunVertical(fid, cps.data(), cps.size(), sv);
    check(okv, "竖排整形成功");
    const std::size_t missV = engine.shapeCacheMisses();
    engine.shapeRunVertical(fid, cps.data(), cps.size(), sv);
    check(engine.shapeCacheMisses() == missV, "竖排第二次命中");
    engine.shapeRun(fid, cps.data(), cps.size(), s2);
    check(engine.shapeCacheMisses() == missV, "横排条目未被竖排挤掉");

    // 单码位走逐字路径，不进缓存
    const std::size_t miss1 = engine.shapeCacheMisses();
    std::vector<ShapedGlyph> one;
    check(!engine.shapeRun(fid, cps.data(), 1, one), "单码位不走整形");
    check(engine.shapeCacheMisses() == miss1, "单码位不计 miss");

    // 容量 0 关闭
    engine.setShapeCacheCapacity(0);
    const std::size_t hitsOff = engine.shapeCacheHits();
    engine.shapeRun(fid, cps.data(), cps.size(), s2);
    check(engine.shapeCacheHits() == hitsOff, "容量 0 时不再命中");
    engine.setShapeCacheCapacity(512);

    // ---------- 8) 长文本键（#48）：键是 128 位哈希，整串文字不进缓存
    {
        std::string longText;
        for (int i = 0; i < 200; ++i) longText += "管道设计手册 PipeDraw 2026 DN100 壁厚 6.02mm。";
        check(longText.size() > 3000, "样本是长文本（" + std::to_string(longText.size()) + " 字节）");
        setLayoutCacheCapacity(64);
        clearLayoutCache();
        const TextLayout a = layoutText(longText, font, 600, true);
        const std::size_t h = layoutCacheHits();
        const TextLayout b = layoutText(longText, font, 600, true);
        check(layoutCacheHits() == h + 1, "长文本第二次命中");
        check(sameLayout(a, b), "长文本命中结果一致");

        std::string tweaked = longText;
        tweaked.back() = '!';
        const std::size_t m = layoutCacheMisses();
        layoutText(tweaked, font, 600, true);
        check(layoutCacheMisses() == m + 1, "末尾改一个字符 → 新键");
        check(layoutCacheSize() == 2, "长文本只占两条（键体积与文本长度无关）");
    }

    // ---------- 9) 量一下收益（不断言，只打印）：同一段中英混排反复排 3000 次
    {
        const std::string bench = "管道设计手册 PipeDraw 2026：DN100，壁厚 6.02mm。";
        auto micros = [](auto&& fn) {
            const auto t0 = std::chrono::steady_clock::now();
            fn();
            const auto t1 = std::chrono::steady_clock::now();
            return static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()) / 1000.0;
        };
        constexpr int kIters = 3000;
        setLayoutCacheCapacity(0);
        const double cold = micros([&] {
            for (int i = 0; i < kIters; ++i) layoutText(bench, font, 280, true);
        });
        setLayoutCacheCapacity(512);
        clearLayoutCache();
        layoutText(bench, font, 280, true);  // 预热
        const double warm = micros([&] {
            for (int i = 0; i < kIters; ++i) layoutText(bench, font, 280, true);
        });
        std::printf("\n  排版 %d 次：无缓存 %.0f µs（%.2f µs/次），命中缓存 %.0f µs（%.2f µs/次），加速 %.1fx\n",
                    kIters, cold, cold / kIters, warm, warm / kIters, warm > 0.0 ? cold / warm : 0.0);
    }

    std::printf("\ntext_cache_test: PASS %d / FAIL %d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
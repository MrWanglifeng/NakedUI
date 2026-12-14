// 亚像素定位单测：排版相位拆分 + 图集按相位缓存
#include "../src/text/glyph_atlas.h"
#include "../src/raster/rasterizer.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool ok, const char* name, const std::string& note = std::string()) {
    if (ok) {
        ++g_pass;
        std::printf("  [PASS] %s %s\n", name, note.c_str());
    } else {
        ++g_fail;
        std::printf("  [FAIL] %s %s\n", name, note.c_str());
    }
}

// 步进 6.25px 的假引擎：0, 6.25, 12.5, 18.75 → 相位 0,1,2,3
struct StubEngine : nui::FontEngine {
    nui::FontId createFont(const nui::FontSpec&, float) override { return 1; }
    int lineHeight(nui::FontId) override { return 12; }
    int ascent(nui::FontId) override { return 9; }
    nui::GlyphId glyph(nui::FontId, uint32_t cp) override { return cp; }
    int advance(nui::FontId, nui::GlyphId) override { return 6; }
    float advanceF(nui::FontId, nui::GlyphId) override { return 6.25f; }
    bool outline(nui::FontId, nui::GlyphId, nui::GlyphOutline& out) override {
        out.contours = {std::vector<nui::PointF>{{0.f, 0.f}, {4.f, 0.f}, {4.f, 8.f}, {0.f, 8.f}}};
        out.advance = 6;
        return true;
    }
};

} // namespace

int main() {
    StubEngine stub;
    nui::setFontEngine(&stub);

    nui::FontSpec spec;
    const nui::Font font(spec, 1.f);
    check(font.valid(), "stub 字体可用");

    // ---- 排版相位 ----
    const nui::TextLayout layout = nui::layoutText("abcd", font, -1, false);
    check(layout.lines.size() == 1 && layout.lines[0].glyphs.size() == 4, "四个字形排成一行");
    if (layout.lines.size() == 1 && layout.lines[0].glyphs.size() == 4) {
        const auto& g = layout.lines[0].glyphs;
        check(g[0].x == 0 && g[0].sp == 0, "第 1 字落在整数位", std::to_string(g[0].x) + "." + std::to_string(g[0].sp));
        check(g[1].x == 6 && g[1].sp == 1, "第 2 字 6.25 → 6 + 1/4", std::to_string(g[1].x) + "." + std::to_string(g[1].sp));
        check(g[2].x == 12 && g[2].sp == 2, "第 3 字 12.5 → 12 + 2/4", std::to_string(g[2].x) + "." + std::to_string(g[2].sp));
        check(g[3].x == 18 && g[3].sp == 3, "第 4 字 18.75 → 18 + 3/4", std::to_string(g[3].x) + "." + std::to_string(g[3].sp));
        check(layout.lines[0].width == 25, "行宽四舍五入到 25", std::to_string(layout.lines[0].width));
    }

    // 行内不跳格：相邻字形的实际位置差恒为 6.25
    bool even = true;
    for (size_t i = 1; i < layout.lines[0].glyphs.size(); ++i) {
        const auto& a = layout.lines[0].glyphs[i - 1];
        const auto& b = layout.lines[0].glyphs[i];
        const float posA = float(a.x) + float(a.sp) * 0.25f;
        const float posB = float(b.x) + float(b.sp) * 0.25f;
        if (std::abs((posB - posA) - 6.25f) > 1e-3f) even = false;
    }
    check(even, "字距恒为 6.25px，不因取整抖动");

    // ---- 图集按相位缓存 ----
    nui::GlyphAtlas atlas;
    const nui::GlyphAtlas::Entry* e0 = atlas.get(1, 'a', 0);
    const nui::GlyphAtlas::Entry* e2 = atlas.get(1, 'a', 2);
    check(e0 != nullptr && e2 != nullptr, "两种相位都能取到字形");
    if (e0 && e2) {
        check(e0->w > 0 && e2->w >= e0->w, "半像素相位掩码更宽",
              std::to_string(e0->w) + " / " + std::to_string(e2->w));
        check(e0->offsetX == e2->offsetX, "offsetX 一致（落笔仍用整数位置）");
        check(!(e0->x == e2->x && e0->y == e2->y), "两种相位占不同图集槽位");
    }
    check(atlas.glyphCount() == 2, "同一字形缓存两份相位", std::to_string(atlas.glyphCount()));
    check(atlas.get(1, 'a', 2) == e2, "相同相位命中缓存");

    // 相位 0 与 1 的像素一定不同（否则等于没做亚像素）
    const nui::GlyphAtlas::Entry* e1 = atlas.get(1, 'a', 1);
    bool differs = false;
    if (e0 && e1 && e0->w == e1->w && e0->h == e1->h) {
        const std::vector<uint8_t>& px = atlas.pixels();
        for (int y = 0; y < e0->h && !differs; ++y) {
            for (int x = 0; x < e0->w && !differs; ++x) {
                const uint8_t a = px[size_t(e0->y + y) * atlas.width() + e0->x + x];
                const uint8_t b = px[size_t(e1->y + y) * atlas.width() + e1->x + x];
                if (a != b) differs = true;
            }
        }
    } else {
        differs = e0 && e1 && e0->w != e1->w;
    }
    check(differs, "相位 1 的覆盖率位图与相位 0 不同");

    nui::setFontEngine(nullptr);

    std::printf("\n==============\nPASS %d / FAIL %d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
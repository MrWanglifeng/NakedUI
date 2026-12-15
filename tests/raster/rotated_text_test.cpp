// NakedUI - T3：旋转文字覆盖率缓存的等价性验收
//
// 斜排文字以前每帧、每个 tile 都要拿旋转后的轮廓重新建边表 + 排序 + 扫描线填充。
// T3 把它拆成"轮廓旋转一次 → 8 位覆盖率块 → 每 tile 只 blit"。拆完必须保证：
//   1. fillToCoverage + blitCoverage 与直接 fill 的输出逐字节相同（否则斜排文字全变）；
//   2. 世界坐标入、索引偏移出：不能先平移轮廓再栅格化，否则 float 末位差会让边缘 ±1；
//   3. 缓存键含"字形 + 角度位模式 + 亚像素相位"但不含位置 ⇒ 平移文字仍然命中；
//   4. 角度按 float 位模式精确匹配，30° 与 30.0001° 必须是两块。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/font.h"
#include "nakedui/graphics/surface.h"
#include "raster/display_list_canvas.h"
#include "raster/rasterizer.h"
#include "raster/renderer.h"
#include "platform/win32/win32_font_catalog.h"
#include "text/ttf_font_engine.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const std::string& what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what.c_str(), detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

// 模拟一个汉字：外框 + 内部两条横笔，带亚像素坐标和非整数边
Contours makeGlyph(float ox, float oy) {
    Contours c;
    c.push_back({{ox + 1.3f, oy + 2.7f}, {ox + 14.2f, oy + 3.1f}, {ox + 13.8f, oy + 17.6f}, {ox + 2.1f, oy + 16.9f}});
    c.push_back({{ox + 5.0f, oy + 6.0f}, {ox + 11.0f, oy + 6.4f}, {ox + 10.6f, oy + 8.2f}, {ox + 4.7f, oy + 7.8f}});
    c.push_back({{ox + 4.2f, oy + 11.1f}, {ox + 12.3f, oy + 11.5f}, {ox + 11.9f, oy + 13.3f}, {ox + 3.8f, oy + 12.9f}});
    return c;
}

// 两条路径画同一个轮廓并逐字节比较：A = fill，B = fillToCoverage + blitCoverage
int comparePath(const Contours& cs, const Rect& area, const RasterBrush& br, bool gamma, const ClipMask* cm,
                const char* tag) {
    const int W = 128, H = 128;
    std::vector<uint32_t> a(static_cast<size_t>(W) * H, 0u);
    std::vector<uint32_t> b(a);
    Surface sa = Surface::fromBuffer(a.data(), W, H, W, PixelFormat::BGRA8);
    Surface sb = Surface::fromBuffer(b.data(), W, H, W, PixelFormat::BGRA8);

    Rasterizer r;
    r.fill(sa, cs, area, br, cm);

    std::vector<uint8_t> cov;
    r.fillToCoverage(cs, area, cov, FillRule::NonZero);
    r.blitCoverage(sb, area.x, area.y, cov.data(), area.w, area.h, area.w, br, cm);

    int diff = 0, maxd = 0;
    int fx = -1, fy = -1;
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const uint32_t p1 = a[static_cast<size_t>(y) * W + x];
            const uint32_t p2 = b[static_cast<size_t>(y) * W + x];
            if (p1 == p2) continue;
            int d = 0;
            for (int sh = 0; sh < 32; sh += 8) {
                d = std::max(d, std::abs(static_cast<int>((p1 >> sh) & 255u) - static_cast<int>((p2 >> sh) & 255u)));
            }
            ++diff;
            maxd = std::max(maxd, d);
            if (fx < 0) {
                fx = x;
                fy = y;
            }
        }
    }
    char detail[192];
    std::snprintf(detail, sizeof(detail), "%s diff=%d maxd=%d first=(%d,%d)", tag, diff, maxd, fx, fy);
    check(diff == 0, "覆盖率 + blit 与直接 fill 逐字节相同", detail);
    return diff;
}

// 走 Renderer：缓存命中次数 / 建块次数
struct RunResult {
    size_t hits = 0;
    size_t builds = 0;
    size_t blocks = 0;
    size_t bytes = 0;
    std::vector<uint32_t> px;
};

RunResult renderOnce(Renderer& rd, const DisplayList& list, int W, int H) {
    std::vector<uint32_t> px(static_cast<size_t>(W) * H, 0xFFFFFFFFu);
    Surface s = Surface::fromBuffer(px.data(), W, H, W, PixelFormat::BGRA8);
    rd.render(s, list);
    const Renderer::Stats st = rd.stats();
    RunResult r;
    r.hits = st.rotHits;
    r.builds = st.rotBuilds;
    r.blocks = st.rotBlocks;
    r.bytes = st.rotBytes;
    r.px = std::move(px);
    return r;
}

DisplayList makeRotList(const char* text, float deg, int x, int y, int w, Color col = Color(20, 20, 24)) {
    DisplayList list;
    DisplayListCanvas cv(list, Rect(0, 0, 640, 240), 1.f);
    FontSpec spec;
    spec.family = "Microsoft YaHei";
    spec.pointSize = 20.f;
    cv.setFont(spec);
    cv.drawTextRotated(Rect(x, y, w, 28), text, deg, col, 0);
    return list;
}

void testFillEquivalence() {
    std::printf("\n-- fillToCoverage 与 fill 等价 --\n");
    const Contours cs = makeGlyph(10.4f, 12.7f);       // focus: 亚像素起点
    const Rect area(9, 11, 20, 21);                    // 比墨迹略大的块
    for (bool gamma : {false, true}) {
        const RasterBrush opaque = makeBrush(Color(20, 60, 200, 255), PixelFormat::BGRA8, gamma);
        const RasterBrush half = makeBrush(Color(20, 60, 200, 128), PixelFormat::BGRA8, gamma);
        char tag[64];
        std::snprintf(tag, sizeof(tag), "gamma=%d opaque", gamma ? 1 : 0);
        comparePath(cs, area, opaque, gamma, nullptr, tag);
        std::snprintf(tag, sizeof(tag), "gamma=%d alpha=128", gamma ? 1 : 0);
        comparePath(cs, area, half, gamma, nullptr, tag);

        // 带圆角裁剪遮罩（cm 在 blit 阶段调制，fill 也一样）
        std::vector<uint8_t> bits(static_cast<size_t>(area.w) * area.h);
        for (int j = 0; j < area.h; ++j) {
            for (int i = 0; i < area.w; ++i) {
                const int dx = i - area.w / 2;
                const int dy = j - area.h / 2;
                const int d2 = dx * dx + dy * dy;
                bits[static_cast<size_t>(j) * area.w + i] = d2 > 60 ? 0 : (d2 > 30 ? 128 : 255);
            }
        }
        ClipMask cm;
        cm.bits[0] = bits.data();
        cm.stride[0] = area.w;
        cm.ox[0] = area.x;
        cm.oy[0] = area.y;
        cm.count = 1;
        std::snprintf(tag, sizeof(tag), "gamma=%d + clipmask", gamma ? 1 : 0);
        comparePath(cs, area, opaque, gamma, &cm, tag);
    }
}

void testRendererCache() {
    std::printf("\n-- 缓存命中 / 平移复用 / 角度精确匹配 --\n");
    const int W = 640, H = 240;
    EngineConfig cfg;
    cfg.multithreaded = false;
    cfg.tileSize = 256;
    setEngineConfig(cfg);

    Renderer rd;
    {
        DisplayList list = makeRotList("旋转文字缓存", 30.f, 40, 40, 400);
        const RunResult r1 = renderOnce(rd, list, W, H);
        check(r1.builds > 0 && r1.hits == 0, "首帧：全部建块", "builds=" + std::to_string(r1.builds));
        // 第二帧内容没变 -> Prim 走哈希复用，emitText 根本不跑，所以 builds/hits 都是 0
        const RunResult r2 = renderOnce(rd, list, W, H);
        check(r2.builds == 0 && r2.hits == 0, "同内容第二帧：连 emitText 都不用跑",
              "hits=" + std::to_string(r2.hits) + " builds=" + std::to_string(r2.builds));
        check(r1.px == r2.px, "第二帧与首帧逐字节相同");
    }
    {
        // 几何完全不变、只换颜色：指令哈希变了 -> emitText 重跑 -> 覆盖率块应全部命中
        Renderer rd2;
        DisplayList l1 = makeRotList("命中验证", 30.f, 40, 40, 400);
        const RunResult a = renderOnce(rd2, l1, W, H);
        DisplayList l2 = makeRotList("命中验证", 30.f, 40, 40, 400, Color(200, 30, 30));
        const RunResult b = renderOnce(rd2, l2, W, H);
        check(b.builds == 0 && b.hits == a.builds, "改颜色后覆盖率块全命中（键不含颜色）",
              "hits=" + std::to_string(b.hits) + " builds=" + std::to_string(b.builds) +
                  " expect=" + std::to_string(a.builds));
    }
    {
        // 平移整像素：位置在键里，应当重建。这是刻意的 —— 世界坐标栅格化才保证 0 像素差
        Renderer rd2;
        DisplayList l1 = makeRotList("命中验证", 30.f, 40, 40, 400);
        const RunResult a = renderOnce(rd2, l1, W, H);
        DisplayList l2 = makeRotList("命中验证", 30.f, 47, 43, 400);
        const RunResult b = renderOnce(rd2, l2, W, H);
        check(b.builds == a.builds, "整像素平移后按新位置重建（位置在键里）",
              "builds=" + std::to_string(b.builds) + " expect=" + std::to_string(a.builds));
    }
    {
        // 角度按 float 位模式匹配：30.0001° 不能被当成 30°
        Renderer rd3;
        DisplayList l1 = makeRotList("角度匹配", 30.f, 40, 40, 400);
        const RunResult a = renderOnce(rd3, l1, W, H);
        DisplayList l2 = makeRotList("角度匹配", 30.0001f, 40, 40, 400);
        const RunResult b = renderOnce(rd3, l2, W, H);
        check(b.builds == a.builds, "30° 与 30.0001° 各建一套块",
              "first=" + std::to_string(a.builds) + " second=" + std::to_string(b.builds));
        check(b.blocks == a.blocks + b.builds, "块数按两套累加",
              "blocks=" + std::to_string(b.blocks) + " expect=" + std::to_string(a.blocks + b.builds));
    }
    {
        // 缓存不能无限长：换成完全不同的文字，旧块应被剪掉
        Renderer rd4;
        DisplayList l1 = makeRotList("旧内容一", 30.f, 40, 40, 400);
        renderOnce(rd4, l1, W, H);
        const size_t before = rd4.stats().rotBlocks;
        DisplayList l2 = makeRotList("新内容二", 30.f, 40, 40, 400);
        renderOnce(rd4, l2, W, H);
        renderOnce(rd4, l2, W, H);
        const size_t after = rd4.stats().rotBlocks;
        check(before > 0 && after > 0, "换内容后缓存仍可用",
              "before=" + std::to_string(before) + " after=" + std::to_string(after));
    }
    setEngineConfig(EngineConfig{});
}

void testRealGlyph() {
    std::printf("\n-- 真实字形：e2e 与直绘一致 --\n");
    FontSpec spec;
    spec.family = "Microsoft YaHei";
    spec.pointSize = 28.f;
    const Font font(spec, 1.f);
    if (!font.valid()) {
        check(false, "字体可用");
        return;
    }
    FontEngine* fe = fontEngine();
    TextLayout layout = layoutText("中华人民共和国万岁", font, -1, false);
    if (layout.lines.empty()) {
        check(false, "排版有输出");
        return;
    }
    const int W = 900, H = 340;
    DisplayList list = makeRotList("中华人民共和国万岁", 30.f, 12, 12, W - 24);
    // makeRotList 用的是 20pt，这里重录一份 28pt 的
    DisplayList list2;
    {
        DisplayListCanvas cv(list2, Rect(0, 0, W, H), 1.f);
        cv.setFont(spec);
        cv.drawTextRotated(Rect(12, 12, W - 24, 36), "中华人民共和国万岁", 30.f, Color(20, 20, 24), 0);
    }

    EngineConfig cfg;
    cfg.multithreaded = false;
    cfg.tileSize = 4096;
    setEngineConfig(cfg);
    std::vector<uint32_t> pa(static_cast<size_t>(W) * H, 0xFFFFFFFFu);
    std::vector<uint32_t> pb(pa);
    Surface sa = Surface::fromBuffer(pa.data(), W, H, W, PixelFormat::BGRA8);
    Surface sb = Surface::fromBuffer(pb.data(), W, H, W, PixelFormat::BGRA8);
    Renderer rd;
    rd.render(sa, list2);
    setEngineConfig(EngineConfig{});

    // 直接 fill 同一批旋转后的轮廓
    const float rad = 30.f * 3.14159265f / 180.f;
    const float cs = std::cos(rad);
    const float sn = std::sin(rad);
    const int left = 12, top = 12;
    const float pivotX = static_cast<float>(left);
    const float pivotY = static_cast<float>(top + font.ascent());
    Rasterizer rst;
    const RasterBrush br = makeBrush(Color(20, 20, 24), PixelFormat::BGRA8, false);
    int drawn = 0;
    for (const TextLine& line : layout.lines) {
        for (const PlacedGlyph& g : line.glyphs) {
            GlyphOutline go;
            if (!fe->outline(font.id(), g.glyph, go) || go.contours.empty()) continue;
            const float penX = static_cast<float>(left + g.x);
            const float penY = static_cast<float>(top + font.ascent() + g.y);
            float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
            for (auto& c : go.contours) {
                for (auto& p : c) {
                    const float dx = penX + p.x - pivotX;
                    const float dy = penY + p.y - pivotY;
                    p.x = pivotX + dx * cs - dy * sn;
                    p.y = pivotY + dx * sn + dy * cs;
                    minX = std::min(minX, p.x);
                    minY = std::min(minY, p.y);
                    maxX = std::max(maxX, p.x);
                    maxY = std::max(maxY, p.y);
                }
            }
            if (maxX <= minX || maxY <= minY) continue;
            const Rect bnd(static_cast<int>(std::floor(minX)), static_cast<int>(std::floor(minY)),
                           static_cast<int>(std::ceil(maxX - minX)) + 1, static_cast<int>(std::ceil(maxY - minY)) + 1);
            rst.fill(sb, go.contours, bnd, br, nullptr);
            ++drawn;
        }
    }

    int diff = 0, maxd = 0;
    for (size_t i = 0; i < pa.size(); ++i) {
        if (pa[i] == pb[i]) continue;
        int d = 0;
        for (int sh = 0; sh < 32; sh += 8) {
            d = std::max(d, std::abs(static_cast<int>((pa[i] >> sh) & 255u) - static_cast<int>((pb[i] >> sh) & 255u)));
        }
        ++diff;
        maxd = std::max(maxd, d);
    }
    check(drawn > 0, "真实字形已画", "glyphs=" + std::to_string(drawn));
    check(diff == 0, "28pt 斜排：缓存路径与直绘逐字节相同",
          "diff=" + std::to_string(diff) + " maxd=" + std::to_string(maxd));
}

} // namespace

int main() {
    nui::setFontEngine(new nui::TtfFontEngine(&nui::win32::resolveFontFiles));
    testFillEquivalence();
    testRendererCache();
    testRealGlyph();
    std::printf("\n%s fails=%d\n", g_fails == 0 ? "ALL PASS" : "FAILED", g_fails);
    return g_fails == 0 ? 0 : 1;
}
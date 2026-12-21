// NakedUI - 图集坐标代际：GraphicsView 缩放花屏的回归 + 压力测试
//
// 现象（用户报）：GraphicsView 里连续缩放，整窗的文字（标题栏、Ribbon、菜单）碎成条纹，
// 只有个别大字号还正常，像花屏。
//
// 根因：Renderer 的跨帧 Prim 复用只比对"指令内容哈希"，而 Prim 里烘的是字形在图集里的
// **绝对源矩形**（GlyphPlacement.sx/sy）。缩放时大批新字号/新相位字形入库，图集一旦
// 重打包（rebuild 把所有存活字形重新紧凑排布）或淘汰后重排，存活字形的坐标就变了；
// 旧 Prim 的源矩形继续指向老位置，那里已经被别的字形覆盖 —— 画出来就是把邻字的覆盖率
// 当本字贴上去，整屏小字号文字同时错位，就是满窗"花屏"。
//
// 修复：GlyphAtlas 增加 generation()（clear / rebuild / evictOne 时自增），Renderer 在
// prepare 时比对代际，一变就把全部 Prim 标成未就绪重建。
//
// 这个测试锁四件事：
//   1. 代际在 clear() / 淘汰之后必须前进；
//   2. 稳态确实走 Prim 复用（否则测的是空跑）；
//   3. 40 轮连续缩放：缓存渲染与"全新 Renderer"渲染逐字节相同；
//   4. **把图集灌满、逼出真重打包之后，那份没改过的画面仍然逐字节不变** ——
//      这一条就是"花屏"的可判定形式：关掉代际检查它必然失败。

#include "nakedui/core/engine.h"
#include "nakedui/graphics/canvas.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/font.h"
#include "nakedui/graphics/surface.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"
#include "text/glyph_atlas.h"

#if defined(_WIN32)
#include <windows.h>

#include "platform/win32/win32_font_catalog.h"
#include "text/ttf_font_engine.h"
#endif

#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const std::string& what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what.c_str(), detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

constexpr int kBufW = 960;
constexpr int kBufH = 320;
constexpr uint32_t kBg = 0xFFF5F6F8u;

std::unique_ptr<FontEngine>& fontHolder() {
    static std::unique_ptr<FontEngine> holder;
    return holder;
}

void ensureFontEngine() {
    if (fontEngine()) return;
#if defined(_WIN32)
    fontHolder() = std::make_unique<TtfFontEngine>(&win32::resolveFontFiles);
    setFontEngine(fontHolder().get());
#endif
}

// 一段"窗口 chrome"：小字号为主，混排中文/拉丁/数字，字形数量足够触发预热。
void drawChrome(Canvas& c, const char* tag) {
    FontSpec title;
    title.family = "Microsoft YaHei UI";
    title.pointSize = 14;
    title.bold = true;
    c.setFont(title);
    c.drawText(Rect(16, 10, 560, 26), "E-1 预热 / GraphicsView 缩放花屏回归", Color::fromHex(0xFF1B2430),
               AlignLeft | AlignVCenter);

    FontSpec body;
    body.family = "Microsoft YaHei UI";
    body.pointSize = 12;
    c.setFont(body);
    const Color ink = Color::fromHex(0xFF2A3440);
    c.drawText(Rect(16, 44, 900, 22),
               "文件 编辑 视图 帮助 | Ribbon 命令组 GraphicsView 缩放 165Hz 149FPS 汉字测试 AGFjqy0123",
               ink, AlignLeft | AlignVCenter);
    c.drawText(Rect(16, 70, 900, 22),
               "多行文本 掩码输入 日期面板 时分秒滚动 立体图表 单元格内嵌编辑器 直角的边框 对齐",
               ink, AlignLeft | AlignVCenter);
    c.drawText(Rect(16, 96, 900, 22),
               "iiii WWWW .....,,,, ---- 1px 2px The quick brown fox jumps over the lazy dog",
               ink, AlignLeft | AlignVCenter);

    FontSpec small;
    small.family = "Microsoft YaHei UI";
    small.pointSize = 10;
    c.setFont(small);
    c.drawText(Rect(16, 126, 900, 20), "状态栏：就绪 | 缩放 100% | 图元 1832 | 采集 3.1 ms", ink,
               AlignLeft | AlignVCenter);
    // tag 让每一轮的指令内容不同（模拟不同缩放级别下重新录制的画面）
    c.drawText(Rect(620, 10, 320, 26), tag, Color::fromHex(0xFF3D6FD6), AlignRight | AlignVCenter);
}

std::vector<uint32_t> renderList(Renderer& r, const DisplayList& list) {
    std::vector<uint32_t> px(static_cast<size_t>(kBufW) * static_cast<size_t>(kBufH), kBg);
    Surface s = Surface::fromBuffer(px.data(), kBufW, kBufH, kBufW, PixelFormat::BGRA8);
    r.render(s, list);
    return px;
}

std::string compare(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
    long n = 0;
    int firstX = -1, firstY = -1;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i] == b[i]) continue;
        ++n;
        if (firstX < 0) {
            firstX = static_cast<int>(i % static_cast<size_t>(kBufW));
            firstY = static_cast<int>(i / static_cast<size_t>(kBufW));
        }
    }
    if (n == 0) return "0 px differ";
    char buf[128];
    std::snprintf(buf, sizeof buf, "%ld px differ, first at (%d,%d)", n, firstX, firstY);
    return buf;
}

// 把图集灌满，逼出真正的重打包（rebuild 会把所有存活字形搬到新坐标）。
// 只灌到第一次重打包就停，避免把反复打包的 O(全表) 成本堆成几十秒。
std::size_t floodAtlasUntilRepack(Renderer& r, std::uint32_t& cursor) {
    GlyphAtlas& atlas = r.atlas();
    const std::size_t before = atlas.repacks();
    FontEngine* fe = fontEngine();
    for (int size = 14; size <= 20 && atlas.repacks() == before; ++size) {
        FontSpec spec;
        spec.family = "Microsoft YaHei UI";
        spec.pointSize = size;
        const Font font(spec, 1.f);
        if (!font.valid()) continue;
        for (int n = 0; n < 4000 && atlas.repacks() == before; ++n, ++cursor) {
            const GlyphId gid = fe->glyph(font.id(), cursor);
            if (gid == 0) continue;
            atlas.get(font.id(), gid, n & 3);
        }
    }
    return atlas.repacks() - before;
}

} // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    ensureFontEngine();
    if (!fontEngine()) {
        std::printf("FAIL 字体引擎不可用（无 Windows 字体后端）\n");
        return 1;
    }

    EngineConfig cfg = engineConfig();
    cfg.multithreaded = true;
    cfg.tileSize = 256;
    setEngineConfig(cfg);

    // ---- 1. 代际计数器本身 ----
    {
        GlyphAtlas atlas(1024);
        const std::uint64_t g0 = atlas.generation();

        FontSpec spec;
        spec.family = "Microsoft YaHei UI";
        spec.pointSize = 13;
        const Font font(spec, 1.f);
        const FontId fid = font.id();
        atlas.get(fid, fontEngine()->glyph(fid, 0x7684 /* 的 */), 0);
        check(atlas.generation() == g0, "纯取用不推进代际",
              std::to_string(g0) + " -> " + std::to_string(atlas.generation()));

        atlas.clear();
        const std::uint64_t gClear = atlas.generation();
        check(gClear > g0, "clear() 必须推进代际", std::to_string(g0) + " -> " + std::to_string(gClear));

        atlas.setMaxGlyphs(4);
        const char* cps = "的一国永AGg@XYZmn";
        for (const char* p = cps; *p != '\0'; ++p) {
            const std::uint32_t cp = static_cast<unsigned char>(*p) < 0x80 ? static_cast<std::uint32_t>(*p)
                                                                          : 0x7684u;
            atlas.get(fid, fontEngine()->glyph(fid, cp), 0);
        }
        check(atlas.evictions() > 0, "构造出淘汰", std::to_string(atlas.evictions()) + " 次");
        check(atlas.generation() > gClear, "evictOne 必须推进代际",
              std::to_string(gClear) + " -> " + std::to_string(atlas.generation()));
    }

    // ---- 2. 稳态复用确实生效（否则后面测的是空跑）----
    DisplayList baseList;
    {
        DisplayListCanvas cv(baseList, Rect(0, 0, kBufW, kBufH), 1.f);
        drawChrome(cv, "zoom 1.00x");
    }
    Renderer shared;
    const std::vector<uint32_t> baseOracle = renderList(shared, baseList);  // 冷渲染
    const std::vector<uint32_t> baseWarm = renderList(shared, baseList);
    check(compare(baseOracle, baseWarm) == "0 px differ", "同一画面二次渲染逐字节相同",
          compare(baseOracle, baseWarm));
    check(shared.lastReusedPrimitives() > 0, "稳态确实走了 Prim 复用",
          "reused=" + std::to_string(shared.lastReusedPrimitives()));

    // ---- 3. 压力：连续缩放，逐轮与"全新 Renderer"比对 ----
    const int kRounds = 40;
    long badRounds = 0;
    std::string firstBad;
    for (int round = 0; round < kRounds; ++round) {
        const float t = static_cast<float>(round % 20) / 19.f;  // 0..1
        const float zoom = 0.70f + (t < 0.5f ? t * 2.f : (1.f - t) * 2.f) * 0.90f;
        char tag[64];
        std::snprintf(tag, sizeof tag, "zoom %.2fx", static_cast<double>(zoom));

        DisplayList roundList;
        {
            DisplayListCanvas cv(roundList, Rect(0, 0, kBufW, kBufH), 1.f);
            cv.scale(zoom, zoom);
            drawChrome(cv, tag);
        }
        const std::vector<uint32_t> pxShared = renderList(shared, roundList);
        Renderer fresh;
        const std::vector<uint32_t> pxFresh = renderList(fresh, roundList);
        const std::string d = compare(pxShared, pxFresh);
        if (d != "0 px differ") {
            if (badRounds == 0) firstBad = "round " + std::to_string(round) + " (" + tag + "): " + d;
            ++badRounds;
        }
        // 每隔几轮清一次图集，模拟换字体 / 换 DPI
        if (round % 11 == 3) shared.atlas().clear();
    }
    check(badRounds == 0, "40 轮缩放：缓存渲染 == 全新渲染",
          badRounds ? std::to_string(badRounds) + " 轮不一致，首个 " + firstBad
                    : std::to_string(kRounds) + " 轮全部逐字节相同");

    // ---- 4. 关键回归：真重打包之后，没改过的画面必须还是原样 ----
    {
        const std::size_t genBefore = shared.atlas().generation();
        std::size_t repacks = 0;
        long bad = 0;
        std::string firstBadBase;
        std::uint32_t cursor = 0x4E00;  // 从"一"开始按码位依次灌
        for (int wave = 0; wave < 3; ++wave) {
            repacks += floodAtlasUntilRepack(shared, cursor);
            const std::vector<uint32_t> pxBase = renderList(shared, baseList);
            const std::string d = compare(pxBase, baseOracle);
            if (d != "0 px differ") {
                if (bad == 0) firstBadBase = "wave " + std::to_string(wave) + ": " + d;
                ++bad;
            }
        }
        check(repacks > 0, "确实触发了图集重打包", std::to_string(repacks) + " 次");
        check(shared.atlas().generation() > genBefore, "重打包推进了代际",
              std::to_string(genBefore) + " -> " + std::to_string(shared.atlas().generation()));
        check(bad == 0, "重打包后旧画面逐字节不变（不花屏）",
              bad ? std::to_string(bad) + " 次花屏，首个 " + firstBadBase : "3 轮全部逐字节相同");
    }

    std::printf("\n%s  (%d 项失败)\n", g_fails == 0 ? "全部通过" : "有失败", g_fails);
    return g_fails == 0 ? 0 : 1;
}

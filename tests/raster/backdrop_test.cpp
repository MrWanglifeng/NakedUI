// NakedUI - drawBackdropBlur（S7 磨砂玻璃）验收
//
// 这条指令是"屏障型"的：它读的是**已经落盘的内容**，所以验收必须能看出
//   1. 抓到的确实是"它前面的内容"，而不是空白/后面的内容；
//   2. 模糊是三次盒式（与 blur.h 的纯函数逐位一致），不是随便糊一下；
//   3. 圆角覆盖率生效（角外一个像素都不许被改）；
//   4. 不透明度、alpha 通道行为正确；
//   5. 单线程 / 多线程 / 不同 tile 尺寸结果逐位相同（分段渲染不能受 tile 划分影响）。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/surface.h"
#include "raster/blur.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const std::string& what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what.c_str(), detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

constexpr int kW = 320;
constexpr int kH = 240;

// 左半白、右半黑：模糊后分界线两侧必须出现"中间灰"，而远离边界的区域保持纯色。
void paintSplit(Canvas& cv) {
    cv.fillRect(Rect(0, 0, kW / 2, kH), Color(255, 255, 255, 255));
    cv.fillRect(Rect(kW / 2, 0, kW - kW / 2, kH), Color(0, 0, 0, 255));
}

std::vector<uint32_t> renderFrame(bool mt, int tile, bool withBlur, float blur) {
    EngineConfig cfg;
    cfg.multithreaded = mt;
    cfg.tileSize = tile;
    setEngineConfig(cfg);

    std::vector<uint32_t> px(static_cast<size_t>(kW) * kH, 0xFF000000u);
    Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, PixelFormat::BGRA8);

    DisplayList list;
    DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
    paintSplit(cv);
    if (withBlur) cv.drawBackdropBlur(Rect(0, 0, kW, kH), blur, 0.f, 1.f);

    Renderer renderer;
    renderer.render(s, list);
    setEngineConfig(EngineConfig{});
    return px;
}

int channel(uint32_t v, int shift) { return static_cast<int>((v >> shift) & 0xFFu); }

// 一行里"灰阶跨度"：模糊后从白到黑之间必须存在中间值
struct RowProfile {
    int minL = 255;
    int maxL = -1;
    int grays = 0;  // 既不是纯白也不是纯黑的像素个数
};

RowProfile profileRow(const std::vector<uint32_t>& px, int y, int x0, int x1) {
    RowProfile p;
    for (int x = x0; x < x1; ++x) {
        const int l = channel(px[static_cast<size_t>(y) * kW + x], 16);
        p.minL = std::min(p.minL, l);
        p.maxL = std::max(p.maxL, l);
        if (l > 8 && l < 247) ++p.grays;
    }
    return p;
}

} // namespace

int main() {
    // ---- 1. 不模糊 vs 模糊：分界线应当是硬边 vs 渐变 ----
    {
        const std::vector<uint32_t> plain = renderFrame(true, 256, false, 0.f);
        const RowProfile rp = profileRow(plain, kH / 2, 0, kW);
        check(rp.grays == 0, "没有背景模糊时分界线是硬边", "grays=" + std::to_string(rp.grays));

        const std::vector<uint32_t> blurred = renderFrame(true, 256, true, 12.f);
        const RowProfile rb = profileRow(blurred, kH / 2, 0, kW);
        // 半径 12 的三次盒式：分界线两侧各摊开约 r~3r
        check(rb.grays >= 8, "模糊后分界线两侧出现中间灰", "grays=" + std::to_string(rb.grays));
        check(rb.minL < 40 && rb.maxL > 215, "模糊后仍保留两端的白与黑",
              "min=" + std::to_string(rb.minL) + " max=" + std::to_string(rb.maxL));
    }

    // ---- 2. 与 blurPremul3 纯函数逐位一致（说明抓的是"前面的内容"且用同一套盒式）----
    {
        std::vector<uint32_t> ref(static_cast<size_t>(kW) * kH, 0xFF000000u);
        for (int y = 0; y < kH; ++y) {
            for (int x = 0; x < kW; ++x) {
                const uint32_t c = x < kW / 2 ? 0xFFFFFFFFu : 0xFF000000u;
                ref[static_cast<size_t>(y) * kW + x] = c;
            }
        }
        std::vector<uint32_t> tmp(ref.size(), 0);
        blurPremul3(ref.data(), kW, kH, 12, tmp.data());

        const std::vector<uint32_t> got = renderFrame(true, 256, true, 12.f);
        long diffs = 0;
        int maxDelta = 0;
        for (size_t i = 0; i < ref.size(); ++i) {
            if (ref[i] == got[i]) continue;
            ++diffs;
            for (int sh = 0; sh < 32; sh += 8) maxDelta = std::max(maxDelta, std::abs(channel(ref[i], sh) - channel(got[i], sh)));
        }
        check(diffs == 0, "矩形全屏背景模糊 == blurPremul3（逐位）",
              "diffs=" + std::to_string(diffs) + " maxDelta=" + std::to_string(maxDelta));
    }

    // ---- 3. 圆角：角外一个像素都不许被改 ----
    {
        EngineConfig cfg;
        cfg.multithreaded = true;
        setEngineConfig(cfg);
        std::vector<uint32_t> px(static_cast<size_t>(kW) * kH, 0xFF000000u);
        Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, PixelFormat::BGRA8);
        DisplayList list;
        DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
        paintSplit(cv);
        const Rect card(40, 30, 200, 150);
        cv.drawBackdropBlur(card, 8.f, 24.f, 1.f);
        Renderer renderer;
        renderer.render(s, list);
        setEngineConfig(EngineConfig{});

        // 角点 (40,30) 在圆角外：必须还是原来的黑色（未被模糊覆盖）
        // 该点在圆角外侧：必须保持"模糊前"的像素（左侧是白底）
        const uint32_t corner = px[static_cast<size_t>(30) * kW + 40];
        check(corner == 0xFFFFFFFFu, "圆角外的角点未被写", "corner=" + std::to_string(corner));
        // 圆角内、卡片中心附近：分界线处的灰阶应出现（说明确实糊了）
        const RowProfile rp = profileRow(px, card.y + card.h / 2, card.x, card.x + card.w);
        check(rp.grays >= 4, "圆角卡片内部确实被模糊", "grays=" + std::to_string(rp.grays));
        // 卡片外（右侧 20px 之外）未受影响
        const uint32_t outside = px[static_cast<size_t>(100) * kW + 300];
        check(outside == 0xFF000000u, "卡片外未被写", "outside=" + std::to_string(outside));
    }

    // ---- 4. 不透明度：alpha=0.5 时结果应落在"原图"与"全模糊"之间 ----
    {
        EngineConfig cfg;
        cfg.multithreaded = false;
        setEngineConfig(cfg);
        auto renderAlpha = [](float alpha) {
            std::vector<uint32_t> px(static_cast<size_t>(kW) * kH, 0xFF000000u);
            Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, PixelFormat::BGRA8);
            DisplayList list;
            DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
            paintSplit(cv);
            cv.drawBackdropBlur(Rect(0, 0, kW, kH), 12.f, 0.f, alpha);
            Renderer renderer;
            renderer.render(s, list);
            return px;
        };
        const std::vector<uint32_t> half = renderAlpha(0.5f);
        const std::vector<uint32_t> full = renderAlpha(1.f);
        const int x = kW / 2 - 2;
        const int y = kH / 2;
        const int h0 = channel(half[static_cast<size_t>(y) * kW + x], 16);
        const int f0 = channel(full[static_cast<size_t>(y) * kW + x], 16);
        // 该点原始是白色（255），全模糊后是灰 f0，半透明应更亮（更接近白）
        check(h0 > f0 && h0 < 255, "alpha=0.5 落在原图与全模糊之间",
              "half=" + std::to_string(h0) + " full=" + std::to_string(f0));
    }

    // ---- 5. 多线程 / tile 尺寸 / 脏区：结果逐位相同 ----
    {
        const std::vector<uint32_t> base = renderFrame(true, 256, true, 9.f);
        const std::vector<uint32_t> single = renderFrame(false, 256, true, 9.f);
        const std::vector<uint32_t> t64 = renderFrame(true, 64, true, 9.f);
        const std::vector<uint32_t> t1024 = renderFrame(true, 1024, true, 9.f);
        check(base == single, "单线程 == 多线程（逐位）");
        check(base == t64, "tile=64 == tile=256（逐位）");
        check(base == t1024, "tile=1024 == tile=256（逐位）");
    }

    // ---- 6. 语义：模糊只影响它后面的内容，不影响它前面的 ----
    {
        EngineConfig cfg;
        cfg.multithreaded = true;
        setEngineConfig(cfg);
        std::vector<uint32_t> px(static_cast<size_t>(kW) * kH, 0xFF000000u);
        Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, PixelFormat::BGRA8);
        DisplayList list;
        DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
        cv.fillRect(Rect(0, 0, kW / 2, kH), Color(255, 255, 255, 255));
        cv.drawBackdropBlur(Rect(0, 0, kW / 2, kH), 6.f, 0.f, 1.f);
        cv.fillRect(Rect(0, 0, 32, 32), Color(255, 0, 0, 255));  // 模糊之后再画的红块
        Renderer renderer;
        renderer.render(s, list);
        setEngineConfig(EngineConfig{});
        const uint32_t red = px[8 * kW + 8];
        check(red == 0xFFFF0000u, "模糊之后画的内容不被模糊", "px=" + std::to_string(red));
    }

    // ---- 7. Dashboard：alpha 通道不被糊成透明 ----
    {
        const std::vector<uint32_t> got = renderFrame(true, 256, true, 12.f);
        int bad = 0;
        for (uint32_t v : got)
            if (channel(v, 24) != 255) ++bad;
        check(bad == 0, "不透明底上的模糊结果仍然全不透明", "bad=" + std::to_string(bad));
    }

    std::printf(g_fails ? "\nFAILURES (%d failures)\n" : "\nALL PASS (0 failures)\n", g_fails);
    return g_fails ? 1 : 0;
}

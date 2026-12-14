// NakedUI - 组透明"按 tile 跳过整组"的逐位验收
//
// 为了不让"每个 tile 都把每一个组派发一遍"，prepare 阶段给每个 PushOpacity 算出了
// "整组内容包围盒"，drawTile 里只要这个盒子跟 tile 不相交就直接跳过去。
// 这条快路最大的风险是**盒子算小了**：一旦漏算某个图元，那部分像素就会永久消失，
// 而且是"只在分块光栅时消失"——单 tile 渲染完全看不出来。
//
// 所以验收方式是**自证**：同一张 DisplayList 渲染两遍，
//   A. tileSize = 256（真分块，跳过逻辑全面生效）
//   B. tileSize = 4096（整屏一个 tile，组一定被完整绘制，等同于"没有跳过"）
// 两边必须逐字节相同。另外再和"完全不开组透明"的等价语义对一遍（组 alpha=1 时）。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/surface.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"

#include <cstdio>
#include <random>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;
long g_px = 0;

void check(bool ok, const char* what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what, detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

struct Scene {
    std::vector<uint32_t> pixels;
    Surface surface;
    DisplayList list;
    int w = 0;
    int h = 0;

    Scene(int width, int height, uint32_t fill) : w(width), h(height) {
        pixels.assign(static_cast<size_t>(w) * static_cast<size_t>(h), fill);
        surface = Surface::fromBuffer(pixels.data(), w, h, w, PixelFormat::BGRA8);
        surface.clip = Rect(0, 0, w, h);
    }

    void render(int tileSize, bool mt) {
        EngineConfig c = engineConfig();
        c.tileSize = tileSize;
        c.multithreaded = mt;
        setEngineConfig(c);
        Renderer r;
        r.render(surface, list);
        EngineConfig back = engineConfig();
        back.tileSize = 256;
        back.multithreaded = false;
        setEngineConfig(back);
    }

    size_t firstDiff(const std::vector<uint32_t>& want, std::string& where) const {
        size_t n = 0;
        int x0 = w, y0 = h, x1 = -1, y1 = -1;
        for (size_t i = 0; i < pixels.size(); ++i) {
            if (pixels[i] == want[i]) continue;
            ++n;
            const int x = static_cast<int>(i % static_cast<size_t>(w));
            const int y = static_cast<int>(i / static_cast<size_t>(w));
            if (x < x0) x0 = x;
            if (y < y0) y0 = y;
            if (x > x1) x1 = x;
            if (y > y1) y1 = y;
            if (n == 1) {
                char b[160];
                std::snprintf(b, sizeof b, "idx=%zu (%d,%d) got=%08X want=%08X", i, x, y, pixels[i], want[i]);
                where = b;
            }
        }
        if (n && where.size() < 150) {
            char b[96];
            std::snprintf(b, sizeof b, " bbox=(%d,%d)-(%d,%d)", x0, y0, x1, y1);
            where += b;
        }
        return n;
    }
};

// 建一版"几百个小组 + 若干大组"的场景：故意让很多组压在 256 的 tile 边界上，
// 也放几个完全在裁剪区外、以及被裁剪成空盒子里的组。
void buildScene(DisplayList& out, int w, int h, std::mt19937& rng) {
    std::uniform_int_distribution<int> dx(0, w - 1);
    std::uniform_int_distribution<int> dy(0, h - 1);
    std::uniform_int_distribution<int> ds(1, 24);
    std::uniform_int_distribution<uint32_t> dcolor(0, 0xFFFFFFu);

    DisplayListCanvas cv(out, Rect(0, 0, w, h), 1.f);
    cv.fillRect(Rect(0, 0, w, h), Color::fromHex(0x101820));

    for (int i = 0; i < 120; ++i) {
        // 一半刻意对齐 tile 边界，一半随机
        Rect r;
        if (i % 4 == 0) {
            r = Rect((i / 4 % 8) * 256 - 6 + i % 5, 240 + (i / 32) * 256, 12 + i % 7, 18);
        } else if (i % 4 == 1) {
            r = Rect(250 + (i % 3), (i / 4) * 24 - 8, 20, 12 + i % 9);
        } else {
            r = Rect(dx(rng), dy(rng), ds(rng), ds(rng));
        }
        const Color col = Color::fromHex(dcolor(rng));
        const float a = 0.2f + 0.06f * static_cast<float>(i % 12);
        cv.beginOpacity(a);
        cv.fillRect(r, col);
        cv.fillRect(Rect(r.x + 2, r.y + 3, r.w, r.h), col);  // 双图元 → 走离屏
        cv.endOpacity();
    }

    // 跨多个 tile 的大组（含一个压在 tile 交叉点上）
    cv.beginOpacity(0.4f);
    cv.fillRect(Rect(-20, 250, 600, 300), Color::fromHex(0x224466));
    cv.fillRect(Rect(500, 500, 200, 200), Color::fromHex(0x664422));
    cv.endOpacity();

    // 完全在画面外的组：包围盒与任何 tile 都不相交，必须一个字节都不画
    cv.beginOpacity(0.5f);
    cv.fillRect(Rect(-5000, -5000, 100, 100), Color::fromHex(0xFFFFFF));
    cv.fillRect(Rect(w + 3000, h + 3000, 80, 80), Color::fromHex(0xFFFFFF));
    cv.endOpacity();

    // 一个组里既有画面内的图元、也有画面外的图元：盒子必须取并集后再裁
    cv.beginOpacity(0.6f);
    cv.fillRect(Rect(w - 30, h - 30, 40, 40), Color::fromHex(0x88AA44));
    cv.fillRect(Rect(w + 400, h - 30, 40, 40), Color::fromHex(0x88AA44));
    cv.endOpacity();

    // 嵌套组：外层盒子必须是"子组盒子"的并集
    cv.beginOpacity(0.7f);
    cv.fillRect(Rect(300, 60, 40, 40), Color::fromHex(0xCC3366));
    cv.beginOpacity(0.5f);
    cv.fillRect(Rect(360, 60, 40, 40), Color::fromHex(0x3366CC));
    cv.fillRect(Rect(420, 120, 40, 40), Color::fromHex(0x33CC66));
    cv.endOpacity();
    cv.endOpacity();
}

// 只调 tileSize 对比，像素必须逐位相同
void testTileSkipVsSingleTile(const char* name, int w, int h, uint32_t seed) {
    std::mt19937 rng(seed);
    DisplayList list;
    buildScene(list, w, h, rng);

    Scene a(w, h, 0xFF000000u);
    a.list = list;
    a.render(4096, false);  // 整屏一个 tile：不存在跳过
    const std::vector<uint32_t> want = a.pixels;

    Scene b(w, h, 0xFF000000u);
    b.list = list;
    b.render(256, false);

    std::string where;
    const size_t bad = b.firstDiff(want, where);
    g_px += static_cast<long>(want.size());
    check(bad == 0, name, bad ? where + " n=" + std::to_string(bad) : "");

    // 多线程也走一遍：跳过逻辑与 tile 顺序无关
    Scene c(w, h, 0xFF000000u);
    c.list = list;
    c.render(256, true);
    where.clear();
    const size_t bad2 = c.firstDiff(want, where);
    g_px += static_cast<long>(want.size());
    check(bad2 == 0, std::string(name).append(" (多线程)").c_str(),
          bad2 ? where + " n=" + std::to_string(bad2) : "");
}

// 组 alpha=1 走的是"不开离屏"的路径（alpha >= 0.999 直接画子图元），
// 这里验它跟"根本没有组指令"完全一样 —— 顺带证明 Push/Pop 自身不落像素。
void testAlphaOneEqualsNoGroup(int w, int h) {
    std::mt19937 rng(7);
    DisplayList grouped;
    buildScene(grouped, w, h, rng);
    for (auto& c : grouped.cmds) {
        if (c.type == CmdType::PushOpacity) c.opacity = 1.f;
    }
    // 同一场景，但把所有 Push/Pop 指令抠掉
    DisplayList plain = grouped;
    plain.cmds.clear();
    for (const DrawCmd& c : grouped.cmds) {
        if (c.type == CmdType::PushOpacity || c.type == CmdType::PopOpacity) continue;
        plain.cmds.push_back(c);
    }

    Scene a(w, h, 0xFF000000u);
    a.list = grouped;
    a.render(256, false);
    Scene b(w, h, 0xFF000000u);
    b.list = plain;
    b.render(256, false);

    std::string where;
    const size_t bad = a.firstDiff(b.pixels, where);
    g_px += static_cast<long>(b.pixels.size());
    check(bad == 0, "alpha=1 的组 == 没有组指令", bad ? where : "");
}

// 空盒子：整组都在裁剪区外时，目标一个字节都不能动
void testOutsideGroup(int w, int h) {
    Scene a(w, h, 0x11223344u);
    {
        DisplayListCanvas cv(a.list, Rect(0, 0, w, h), 1.f);
        cv.beginOpacity(0.5f);
        cv.fillRect(Rect(-200, -200, 100, 100), Color::fromHex(0xFFFFFF));
        cv.endOpacity();
        cv.beginOpacity(0.5f);
        cv.fillRect(Rect(w + 50, 0, 100, 100), Color::fromHex(0xFFFFFF));
        cv.endOpacity();
    }
    const std::vector<uint32_t> init = a.pixels;
    a.render(256, false);

    std::string where;
    const size_t bad = a.firstDiff(init, where);
    g_px += static_cast<long>(init.size());
    check(bad == 0, "画面外的组不落像素", bad ? where : "");
}

} // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::printf("[1] 分块跳过 vs 单 tile（必须逐位相同）\n");
    testTileSkipVsSingleTile("1024x768 大量小组+大组+嵌套", 1024, 768, 20261214);
    testTileSkipVsSingleTile("1920x1080 同上", 1920, 1080, 998244353u);
    testTileSkipVsSingleTile("300x220 小画布（不足一屏 tile）", 300, 220, 12345u);

    std::printf("\n[2] 组 alpha=1 与不套组的等价性\n");
    testAlphaOneEqualsNoGroup(640, 480);

    std::printf("\n[3] 画面外的组\n");
    testOutsideGroup(300, 200);

    std::printf("\n比较像素数: %ld\n%s (%d 项失败)\n", g_px, g_fails == 0 ? "ALL PASS" : "FAILED", g_fails);
    return g_fails == 0 ? 0 : 1;
}

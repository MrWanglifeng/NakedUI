// NakedUI - "tile 尺寸不影响输出"在文本路径上的验收（含倍率 != 1）
//
// 由来：`nakedui_golden --dpi 2` 抓到 2 倍下同一个场景换 tileSize 就变像素，
// 差异集中在文本行（docs/CANVAS-GAP.md §10.20）。这条前提被整个验收体系依赖
// （--verify、tile 位图缓存、PDF 路线的 L1 缓存），所以必须修，也必须锁住。
//
// 这个测试只干一件事：同一份绘制内容，用 64/128/256 三种 tile 渲染，
// 三张图必须逐字节相同。先在 1 倍下成立（历史行为），再在 2/3 倍下成立（新要求）。
//
// 用例覆盖文本的三条不同代码路径：
//   A 位图字形（atlas 覆盖位图）
//   B 位图字形 + 下划线/删除线（装饰线是另一段几何）
//   C 任意角旋转（走"取轮廓→旋转→填充"，根本不进 atlas）
//   D 自动换行多行（行距、行起点由排版算）

// 诊断开关（平时不用）：
//   NUI_DUMP=1         不一致时打印前 8 个差异像素的坐标与两侧像素值
//   NUI_DUMP_DIR=<dir> 把每张渲染结果按 c<用例>_dpi<倍率>_t<tile>.bin 落盘（BGRA8 原始）

#include "nakedui/core/engine.h"
#include "nakedui/graphics/canvas.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/surface.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"

#if defined(_WIN32)
#include <windows.h>

#include "platform/win32/win32_font.h"
#include "platform/win32/win32_font_catalog.h"
#include "text/ttf_font_engine.h"
#endif

#include <cstdio>
#include <cstdlib>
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

constexpr int kW = 900;
constexpr int kH = 300;
constexpr uint32_t kBg = 0xFFF5F6F8u;

std::unique_ptr<FontEngine>& fontHolder() {
    static std::unique_ptr<FontEngine> holder;
    return holder;
}

void ensureFontEngine() {
    if (fontEngine()) return;
#if defined(_WIN32)
    char buf[32] = {0};
    const DWORD n = GetEnvironmentVariableA("NAKEDUI_FONT_ENGINE", buf, static_cast<DWORD>(sizeof buf));
    const std::string v(buf, n < sizeof buf ? n : 0);
    if (v == "gdi" || v == "win32" || v == "gdi32") {
        fontHolder() = std::make_unique<win32::Win32FontEngine>();
    } else {
        fontHolder() = std::make_unique<TtfFontEngine>(&win32::resolveFontFiles);
    }
    setFontEngine(fontHolder().get());
#endif
}

// 一个用例 = 往画布上画点东西
enum class Case { BitmapGlyphs, Decoration, Rotated, Wrapped, Mixed };

void drawCase(Canvas& c, Case k) {
    FontSpec f;
    f.family = "Microsoft YaHei UI";
    f.pointSize = 15;
    c.setFont(f);
    const Color ink = Color::fromHex(0xFF202832);
    switch (k) {
    case Case::BitmapGlyphs:
        c.drawText(Rect(20, 20, 860, 40), "NakedUI 0123456789 AGFjqy agfjqy WAVE 汉字测试",
                   ink, AlignLeft | AlignVCenter);
        c.drawText(Rect(20, 70, 860, 40), "iiii WWWW .....,,,, ---- 1px 2px",
                   ink, AlignLeft | AlignVCenter);
        break;
    case Case::Decoration:
        c.drawText(Rect(20, 20, 860, 44), "Underline 下划线 strikeout 删除线",
                   ink, AlignLeft | AlignVCenter | TextUnderline | TextStrikeOut);
        break;
    case Case::Rotated:
        c.drawTextRotated(Rect(40, 30, 400, 44), "Rotated 17 deg 汉字", 17.f, ink, AlignLeft | AlignVCenter);
        c.drawTextRotated(Rect(40, 130, 400, 44), "Rotated -33 deg", -33.f, ink, AlignLeft | AlignVCenter);
        break;
    case Case::Wrapped:
        c.drawText(Rect(20, 20, 300, 240),
                   "The quick brown fox jumps over the lazy dog while 中文自动换行把这一行也撑开",
                   ink, AlignLeft | AlignTop | TextWordWrap);
        break;
    case Case::Mixed:
        c.fillRoundRect(Rect(10, 10, 880, 280), 12, Color::fromHex(0xFFE8ECF2));
        c.drawText(Rect(20, 20, 860, 40), "Mixed: 背景圆角 + 文本 AGFjqy 0123",
                   ink, AlignLeft | AlignVCenter);
        c.drawTextRotated(Rect(560, 60, 300, 40), "rot 8°", 8.f, Color::fromHex(0xFF2E4E6B),
                          AlignLeft | AlignVCenter);
        c.fillRect(Rect(20, 220, 200, 40), Color::fromHex(0xFFC0392B));
        c.drawText(Rect(20, 220, 200, 40), "白字", Color::fromHex(0xFFFFFFFF), AlignHCenter | AlignVCenter);
        break;
    }
}

std::vector<uint32_t> renderCase(Case k, int dpi, int tileSize) {
    std::vector<uint32_t> px(static_cast<size_t>(kW * dpi) * (kH * dpi), kBg);
    Surface s = Surface::fromBuffer(px.data(), kW * dpi, kH * dpi, kW * dpi, PixelFormat::BGRA8);
    DisplayList list;
    DisplayListCanvas cv(list, Rect(0, 0, kW * dpi, kH * dpi), static_cast<float>(dpi));
    cv.scale(static_cast<float>(dpi), static_cast<float>(dpi));
    drawCase(cv, k);

    EngineConfig cfg = engineConfig();
    cfg.multithreaded = true;
    cfg.tileSize = tileSize;
    setEngineConfig(cfg);

    Renderer r;
    r.render(s, list);
    if (const char* dir = std::getenv("NUI_DUMP_DIR")) {
        char name[256];
        std::snprintf(name, sizeof name, "%s/c%d_dpi%d_t%d.bin", dir, static_cast<int>(k), dpi, tileSize);
        if (FILE* fp = std::fopen(name, "wb")) {
            std::fwrite(px.data(), 4, px.size(), fp);
            std::fclose(fp);
        }
    }
    return px;
}

std::string compare(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b, int width) {
    long n = 0;
    int maxD = 0;
    int fx = -1, fy = -1;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i] == b[i]) continue;
        ++n;
        if (fx < 0) {
            fx = static_cast<int>(i % (kW));
            fy = static_cast<int>(i / (kW));
        }
        for (int sh = 0; sh < 32; sh += 8) {
            const int d = std::abs(static_cast<int>((a[i] >> sh) & 0xFFu) - static_cast<int>((b[i] >> sh) & 0xFFu));
            if (d > maxD) maxD = d;
        }
    }
    if (n == 0) return "0 px differ";
    if (std::getenv("NUI_DUMP") != nullptr) {
        int shown = 0;
        for (size_t i = 0; i < a.size() && shown < 8; ++i) {
            if (a[i] == b[i]) continue;
            const int x = static_cast<int>(i % static_cast<size_t>(width)), y = static_cast<int>(i / static_cast<size_t>(width));
            int ca = 0, cb = 0;
            for (int sh = 0; sh < 32; sh += 8) {
                ca += std::abs(static_cast<int>((a[i] >> sh) & 0xFFu) - static_cast<int>((kBg >> sh) & 0xFFu));
                cb += std::abs(static_cast<int>((b[i] >> sh) & 0xFFu) - static_cast<int>((kBg >> sh) & 0xFFu));
            }
            std::printf("      (%4d,%4d) A=%08X ink=%d  B=%08X ink=%d\n", x, y, a[i], ca, b[i], cb);
            ++shown;
        }
    }
    char buf[160];
    std::snprintf(buf, sizeof buf, "%ld px differ, max delta %d, first at (%d,%d)", n, maxD, fx, fy);
    return buf;
}

const char* caseName(Case k) {
    switch (k) {
    case Case::BitmapGlyphs: return "A 位图字形";
    case Case::Decoration: return "B 下划线/删除线";
    case Case::Rotated: return "C 任意角旋转";
    case Case::Wrapped: return "D 自动换行";
    case Case::Mixed: return "E 混合(圆角底+文本)";
    }
    return "?";
}

} // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    ensureFontEngine();

    const Case cases[] = {Case::BitmapGlyphs, Case::Decoration, Case::Rotated, Case::Wrapped, Case::Mixed};
    for (int dpi : {1, 2, 3}) {
        for (Case k : cases) {
            const std::vector<uint32_t> base = renderCase(k, dpi, 256);
            const std::vector<uint32_t> t128 = renderCase(k, dpi, 128);
            const std::vector<uint32_t> t64 = renderCase(k, dpi, 64);
            const std::vector<uint32_t> t512 = renderCase(k, dpi, 512);
            const std::string d128 = compare(base, t128, kW * dpi);
            const std::string d64 = compare(base, t64, kW * dpi);
            const std::string d512 = compare(base, t512, kW * dpi);
            const bool ok = d128 == "0 px differ" && d64 == "0 px differ" && d512 == "0 px differ";
            char title[128];
            std::snprintf(title, sizeof title, "%dx %s", dpi, caseName(k));
            std::string detail;
            if (!ok) {
                detail = "256vs128: " + d128 + " | 256vs64: " + d64 + " | 256vs512: " + d512;
            }
            check(ok, title, detail);
        }
    }

    std::printf("\n%s  (%d 项失败)\n", g_fails == 0 ? "全部通过" : "有失败", g_fails);
    return g_fails == 0 ? 0 : 1;
}

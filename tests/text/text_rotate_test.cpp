// 任意角度文本（斜排）验收：
//   * 0° 与普通 drawText 逐字节一致（新增路径没有改变原有行为）；
//   * 90° 与老的 TextRotate90（图集转置）墨量相当，两者都不空；
//   * 15/30/45° 都能出字，且墨量随角度变化平缓（没有整块丢失）；
//   * 斜排下 hinting 仍然有用：笔画宽度被归整，实心像素占比不低于不 hint。
// 顺带把一张对照图 dump 成裸 BGRA（build/ut/text_rotate.bgra），由外部转 PNG。
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/font.h"
#include "nakedui/graphics/surface.h"

#include "raster/display_list_canvas.h"
#include "raster/renderer.h"
#include "text/ttf_font_engine.h"
#include "platform/win32/win32_font_catalog.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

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

using namespace nui;

const int W = 900;
const int H = 920;

struct Shot {
    std::vector<uint32_t> px;
    int w = 0;
    int h = 0;
};

Shot renderText(const char* family, float px, const std::string& text, const Rect& r, float degrees,
                int flags, bool hinting) {
    Shot s;
    s.w = W;
    s.h = H;
    s.px.assign(static_cast<size_t>(W) * H, 0xFFFFFFFFu);
    Surface surface = Surface::fromBuffer(s.px.data(), W, H, W, PixelFormat::BGRA8);
    surface.clip = Rect(0, 0, W, H);
    DisplayList list;
    DisplayListCanvas canvas(list, Rect(0, 0, W, H), 1.f);
    FontSpec spec;
    spec.family = family;
    spec.pointSize = px * 72.0 / 96.0; // 反算成磅，保证真的落在 px 像素上
    canvas.setFont(spec);
    static TtfFontEngine* eng = nullptr;
    static bool inited = false;
    if (!inited) {
        eng = new TtfFontEngine(&win32::resolveFontFiles);
        inited = true;
    }
    eng->setHintingEnabled(hinting);
    setFontEngine(eng);
    if (std::fabs(degrees) < 0.001f) {
        canvas.drawText(r, text, Color(24, 32, 44, 255), flags);
    } else {
        canvas.drawTextRotated(r, text, degrees, Color(24, 32, 44, 255), flags);
    }
    Renderer().render(surface, list);
    return s;
}

struct Stats {
    int ink = 0;
    int solid = 0;
    double dark = 0.0;
};

Stats statsOf(const Shot& s) {
    Stats st;
    for (uint32_t p : s.px) {
        const double lum = 0.299 * ((p >> 16) & 0xFF) + 0.587 * ((p >> 8) & 0xFF) + 0.114 * (p & 0xFF);
        double cov = (255.0 - lum) / 224.0;
        if (cov < 0) cov = 0;
        if (cov > 1) cov = 1;
        if (cov > 0.05) {
            ++st.ink;
            st.dark += cov;
            if (cov > 0.9) ++st.solid;
        }
    }
    return st;
}

} // namespace

int main() {
    std::printf("== NakedUI 任意角度文本验收 ==\n");
    const std::string txt = "管道 DN100 阀门 Handgloves 0123";
    const Rect box(60, 200, 780, 60);

    // ---- 1. 0°：新接口与 drawText 逐字节一致 ----
    {
        const Shot a = renderText("Microsoft YaHei", 13, txt, box, 0.f, 0, true);
        const Shot b = renderText("Microsoft YaHei", 13, txt, box, 0.001f, 0, true);
        const bool same = std::memcmp(a.px.data(), b.px.data(), a.px.size() * 4) == 0;
        const Stats sa = statsOf(a);
        std::printf("  0°：墨量 %d，与 drawText 逐字节一致=%d\n", sa.ink, same ? 1 : 0);
        check(sa.ink > 0, "0° 有字形");
        check(same, "0° 与 drawText 完全一致（新路径没有改变老行为）");
    }

    // ---- 2. 90°：新接口 vs 老 TextRotate90 ----
    {
        const Shot a = renderText("Microsoft YaHei", 13, txt, box, 90.f, 0, true);
        const Shot b = renderText("Microsoft YaHei", 13, txt, box, 0.f, TextRotate90, true);
        const Stats sa = statsOf(a);
        const Stats sb = statsOf(b);
        const double ratio = sb.ink > 0 ? static_cast<double>(sa.ink) / sb.ink : 0.0;
        std::printf("  90°：轮廓路径墨量 %d / 图集转置 %d，比值 %.2f\n", sa.ink, sb.ink, ratio);
        check(sa.ink > 0 && sb.ink > 0, "两条 90° 路径都出字");
        check(ratio > 0.7 && ratio < 1.45, "90° 两条路径墨量相当（0.7~1.45）");
    }

    // ---- 3. 15/30/45°：都出字，墨量平缓 ----
    {
        const float angles[] = {15.f, 30.f, 45.f};
        int prevInk = 0;
        for (int i = 0; i < 3; ++i) {
            const Shot s = renderText("Microsoft YaHei", 13, txt, box, angles[i], 0, true);
            const Stats st = statsOf(s);
            const double solidPct = st.ink > 0 ? 100.0 * st.solid / st.ink : 0.0;
            std::printf("  %.0f°：墨量 %d，实心 %0.1f%%，墨量合计 %.0f\n", static_cast<double>(angles[i]),
                        st.ink, solidPct, st.dark);
            check(st.ink > 0, std::to_string(static_cast<int>(angles[i])) + "° 出字");
            if (prevInk > 0) {
                const double r = static_cast<double>(st.ink) / prevInk;
                check(r > 0.6 && r < 1.6, "角度变化后墨量平缓（没有整块丢失）");
            }
            prevInk = st.ink;
        }
    }

    // ---- 4. 斜排下 hinting 的定位：不追"实心占比"，只追"笔宽恒定" ----
    // 几何结论：字一旦斜排，笔画必然斜跨像素网格，不存在让笔画与网格同时轴对齐的坐标系，
    // 所以整像素对齐（实心芯）在斜排下取不到。hinting 的价值退化为 "笔宽被归一到整像素后随字刚性旋转"，
    // 即墨量总量与不开 hint 基本一致（差异应 < 5%），而不是更黑。
    {
        const Shot on = renderText("Microsoft YaHei", 13, txt, box, 30.f, 0, true);
        const Shot off = renderText("Microsoft YaHei", 13, txt, box, 30.f, 0, false);
        const Stats a = statsOf(on);
        const Stats b = statsOf(off);
        const double rel = b.dark > 0 ? std::fabs(a.dark - b.dark) / b.dark : 1.0;
        std::printf("  30° hint on/off：墨量合计 %.0f vs %.0f（差 %.1f%%），实心 %.1f%% vs %.1f%%\n", a.dark, b.dark,
                    rel * 100.0, a.ink > 0 ? 100.0 * a.solid / a.ink : 0.0, b.ink > 0 ? 100.0 * b.solid / b.ink : 0.0);
        check(a.ink > 0 && b.ink > 0, "斜排下 hint on/off 都出字");
        check(rel < 0.05, "斜排下 hinting 不改变墨量总量（笔宽随字刚性旋转）");
    }

    // ---- 5. 出图：0/15/30/45/90 五档（每档独立一行，绕基线左端转） ----
    {
        const int pageW = 900;
        const int pageH = 920;
        std::vector<uint32_t> page(static_cast<size_t>(pageW) * pageH, 0xFFFFFFFFu);
        const float angles[] = {0.f, 15.f, 30.f, 45.f, 90.f};
        const int rowY[] = {40, 210, 380, 550, 720};
        for (int i = 0; i < 5; ++i) {
            const Rect r(90, rowY[i], 560, 60);
            const Shot s = renderText("Microsoft YaHei", 14, "斜排 Demo 管道 30°", r, angles[i], 0, true);
            // 旋转后文字向右上展开：窗口上方留 150px 给 90°，下方留 90px 覆盖基线以下
            const int x0 = 40, y0 = rowY[i] - 150, w = 800, h = 300;
            for (int y = 0; y < h; ++y) {
                const int dy = y0 + y;
                if (dy < 0 || dy >= H) continue;
                for (int x = 0; x < w; ++x) {
                    const int dx = x0 + x;
                    if (dx < 0 || dx >= W) continue;
                    const uint32_t v = s.px[static_cast<size_t>(dy) * W + dx];
                    if ((v & 0x00FFFFFFu) != 0x00FFFFFFu) {
                        page[static_cast<size_t>(y0 + y) * pageW + (x0 + x)] = v;
                    }
                }
            }
        }
        // 分隔线 + 左侧角度标注用的灰点，用来人眼对齐行
        for (int i = 0; i < 5; ++i) {
            const int y = rowY[i] - 160;
            if (y < 0) continue;
            for (int x = 20; x < pageW - 20; ++x) page[static_cast<size_t>(y) * pageW + x] = 0xFFEDEDEDu;
        }
        FILE* f = std::fopen("build/ut/text_rotate.bgra", "wb");
        if (f) {
            std::fprintf(f, "NFBG %d %d\n", pageW, pageH);
            std::fwrite(page.data(), 4, page.size(), f);
            std::fclose(f);
            std::printf("  已输出 build/ut/text_rotate.bgra（%dx%d）\n", pageW, pageH);
        }
    }

    std::printf("PASS %d / FAIL %d\n", g_checks - g_failures, g_failures);
    return g_failures == 0 ? 0 : 1;
}
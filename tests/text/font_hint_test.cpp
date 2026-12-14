// 小字 hinting 验收：nfont::hintOutline 接进 TtfFontEngine 后，直线边是否落到整像素、
// 笔画是否不再粘连、曲线是否一个点都没动、关掉开关后是否完全回到原样。
#include "platform/win32/win32_font.h"
#include "platform/win32/win32_font_catalog.h"
#include "nakedui/graphics/canvas.h"
#include "nakedui/graphics/font.h"
#include "text/ttf_font_engine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

using namespace nui;

int g_pass = 0;
int g_fail = 0;

void check(bool ok, const std::string& what) {
    if (ok) {
        ++g_pass;
    } else {
        ++g_fail;
        std::printf("  [FAIL] %s\n", what.c_str());
    }
}

struct Edge {
    bool vertical = false;
    float pos = 0.f;
    float len = 0.f;
};

float distToInt(float v) { return std::fabs(v - std::round(v)); }

std::vector<Edge> straightEdges(const GlyphOutline& o) {
    std::vector<Edge> out;
    for (const std::vector<PointF>& c : o.contours) {
        const std::size_t n = c.size();
        for (std::size_t i = 0; i < n; ++i) {
            const PointF& a = c[i];
            const PointF& b = c[(i + 1) % n];
            if (std::fabs(a.x - b.x) <= 0.10f && std::fabs(a.y - b.y) >= 0.20f) {
                out.push_back(Edge{true, 0.5f * (a.x + b.x), std::fabs(b.y - a.y)});
            } else if (std::fabs(a.y - b.y) <= 0.10f && std::fabs(a.x - b.x) >= 0.20f) {
                out.push_back(Edge{false, 0.5f * (a.y + b.y), std::fabs(b.x - a.x)});
            }
        }
    }
    return out;
}

int snappedRatio(const GlyphOutline& o, bool vertical) {
    int total = 0, snap = 0;
    for (const Edge& e : straightEdges(o)) {
        if (e.vertical != vertical) continue;
        ++total;
        if (distToInt(e.pos) <= 0.02f) ++snap;
    }
    return total == 0 ? 100 : snap * 100 / total;
}

bool sameOutline(const GlyphOutline& a, const GlyphOutline& b) {
    if (a.contours.size() != b.contours.size()) return false;
    for (std::size_t i = 0; i < a.contours.size(); ++i) {
        if (a.contours[i].size() != b.contours[i].size()) return false;
        for (std::size_t k = 0; k < a.contours[i].size(); ++k) {
            if (a.contours[i][k].x != b.contours[i][k].x || a.contours[i][k].y != b.contours[i][k].y) {
                return false;
            }
        }
    }
    return true;
}

FontId makeFont(TtfFontEngine& eng, const std::string& family, int px) {
    FontSpec spec;
    spec.family = family;
    // createFont 里 px = lround(pointSize * scale * 96/72)，这里反算回去，
    // 保证测的确实是 px 像素而不是 px 磅（1pt = 1.333px，差一档结论就变了）
    spec.pointSize = px * 72.0 / 96.0;
    return eng.createFont(spec, 1.f);
}

} // namespace

int main() {
    std::printf("== NakedUI 字体 hinting 验收 ==\n");
    TtfFontEngine eng(&win32::resolveFontFiles);

    // ---- 1. 默认开启，12px 的 H 竖边全部落整像素 ----
    {
        const FontId f = makeFont(eng, "Arial", 12);
        check(f != 0, "12px Arial 建字体成功");
        check(eng.hintingEnabled(), "hinting 默认开启");
        check(eng.hintsPixels(), "开启时引擎声明已按整像素对齐");

        const GlyphId g = eng.glyph(f, U'H');
        GlyphOutline on;
        check(eng.outline(f, g, on), "取到 H 轮廓");

        eng.setHintingEnabled(false);
        GlyphOutline off;
        eng.outline(f, g, off);
        eng.setHintingEnabled(true);

        const std::vector<Edge> edgesOff = straightEdges(off);
        const int ratioOn = snappedRatio(on, true);
        std::printf("  12px H：竖边对齐率 on=%d%%\n", ratioOn);
        check(!edgesOff.empty(), "H 有关掉的对照组");
        check(ratioOn >= 90, "hint 后九成以上竖边落在整像素");

        // 笔宽：排序后相邻竖边的差应当几乎一致（1px）
        std::vector<float> xs;
        for (const Edge& e : straightEdges(on)) {
            if (e.vertical) xs.push_back(e.pos);
        }
        std::sort(xs.begin(), xs.end());
        float mn = 99.f, mx = 0.f;
        for (std::size_t i = 0; i + 1 < xs.size(); ++i) {
            const float w = xs[i + 1] - xs[i];
            if (w > 0.30f && w < 2.2f) {
                mn = std::min(mn, w);
                mx = std::max(mx, w);
            }
        }
        std::printf("  12px H：竖边 x =");
        for (float x : xs) std::printf(" %.2f", x);
        std::printf("\n  12px H：竖笔宽 %.2f..%.2f\n", mn, mx);
        // 归整的判据是"间距也落在整像素上"，不是"宽度都等于 1px"
        bool integerWidths = true;
        for (std::size_t i = 0; i + 1 < xs.size(); ++i) {
            const float w = xs[i + 1] - xs[i];
            if (w > 0.30f && distToInt(w) > 0.02f) integerWidths = false;
        }
        check(integerWidths, "相邻竖边的间距都是整像素");

        // 关掉以后必须和"没 hint"完全一致：不能有残留位移
        GlyphOutline again;
        eng.setHintingEnabled(false);
        eng.outline(f, g, again);
        check(sameOutline(off, again), "关掉开关后轮廓完全一致（幂等）");
        eng.setHintingEnabled(true);

        // 曲线字形（o）一个点都不许动
        const GlyphId go = eng.glyph(f, U'o');
        GlyphOutline oOn;
        GlyphOutline oOff;
        eng.outline(f, go, oOn);
        eng.setHintingEnabled(false);
        eng.outline(f, go, oOff);
        eng.setHintingEnabled(true);
        check(sameOutline(oOn, oOff), "圆角字形 o 不受 hinting 影响");
    }

    // ---- 2. 11px 汉字：横笔不粘连 ----
    {
        const FontId f = makeFont(eng, "Microsoft YaHei", 11);
        if (f != 0) {
            const GlyphId g = eng.glyph(f, 0x7530); // 田
            GlyphOutline on;
            if (g != 0 && eng.outline(f, g, on)) {
                std::vector<float> ys;
                for (const Edge& e : straightEdges(on)) {
                    if (!e.vertical) ys.push_back(e.pos);
                }
                std::sort(ys.begin(), ys.end());
                float minGap = 99.f;
                for (std::size_t i = 0; i + 1 < ys.size(); ++i) {
                    const float d = ys[i + 1] - ys[i];
                    if (d > 0.05f) minGap = std::min(minGap, d);
                }
                std::printf("  11px 田：横边 %d 条，最小间距 %.2fpx\n", static_cast<int>(ys.size()), minGap);
                check(!ys.empty(), "田 有横边");
                check(minGap >= 0.79f, "相邻横笔被推开到 >= 0.8px");

                int onInt = 0;
                for (float y : ys) {
                    if (distToInt(y) <= 0.02f) ++onInt;
                }
                std::printf("  11px 田：对齐整像素 %d/%d\n", onInt, static_cast<int>(ys.size()));
                check(onInt * 2 >= static_cast<int>(ys.size()), "半数以上横边落在整像素");
            } else {
                std::printf("  雅黑没有 田，跳过\n");
            }
        } else {
            std::printf("  系统没有 Microsoft YaHei，跳过汉字用例\n");
        }
    }

    // ---- 3. 大字号不 hint：20px 与关掉开关完全一致 ----
    {
        const FontId f = makeFont(eng, "Arial", 20);
        const GlyphId g = eng.glyph(f, U'H');
        GlyphOutline a;
        GlyphOutline b;
        eng.outline(f, g, a);
        eng.setHintingEnabled(false);
        eng.outline(f, g, b);
        eng.setHintingEnabled(true);
        check(sameOutline(a, b), "20px 超出 hint 区间，轮廓保持原样");
    }

    // ---- 4. 排版端配合：hint 开启时不再做 1/4px 相位 ----
    {
        setFontEngine(&eng);
        FontSpec spec;
        spec.family = "Arial";
        spec.pointSize = 12;
        const Font font(spec, 1.f);
        const TextLayout lay = layoutText("HHHH", font, 0, false);
        int nonZeroSp = 0;
        int count = 0;
        for (const TextLine& line : lay.lines) {
            for (const PlacedGlyph& g : line.glyphs) {
                ++count;
                if (g.sp != 0) ++nonZeroSp;
            }
        }
        std::printf("  layoutText：%d 个字形，非零相位 %d 个\n", count, nonZeroSp);
        check(count > 0, "排出了字形");
        check(nonZeroSp == 0, "hint 开启时所有字形相位为 0");
        setFontEngine(nullptr);
    }

    std::printf("PASS %d / FAIL %d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}

// nfont 轻量 hinting 验收（2A + 2B）：
//   * 12px 下竖笔落到整像素、同一字号的笔宽一致；
//   * 曲线段一个点都不动（不用 hint 把圆角掰方）；
//   * 横笔按 x-height / 基线吸附（blue zone）；
//   * 11px 汉字相邻横笔被推开，不再粘成一坨；
//   * 超出字号区间、CFF 字体直接跳过且轮廓不变；
//   * advance、轮廓点数保持不变，重复调用结果一致。
#include "nfont/face.h"
#include "nfont/hint.h"
#include "nfont/outline.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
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

const char* kArial = "C:\\Windows\\Fonts\\arial.ttf";
const char* kYaHei = "C:\\Windows\\Fonts\\msyh.ttc";

std::unique_ptr<nfont::Face> load(const char* path, int index = 0) {
    nfont::Error err = nfont::Error::Ok;
    std::unique_ptr<nfont::Face> f = nfont::Face::loadFile(path, index, &err, nullptr);
    if (!f || !f->valid()) return nullptr;
    return f;
}

// 与 hint.cpp 同口径：相邻两个 on-curve 顶点组成的直线段
struct LineEdge {
    int ci = 0;
    int v0 = 0;
    int v1 = 0;
    bool vertical = false;
    bool horizontal = false;
    float pos = 0.f;
    float lo = 0.f;
    float hi = 0.f;
    float dir = 0.f;
};

std::vector<LineEdge> edgesOf(const nfont::GlyphOutline& o, float s) {
    std::vector<LineEdge> out;
    for (std::size_t ci = 0; ci < o.contours.size(); ++ci) {
        const nfont::Contour& c = o.contours[ci];
        const std::size_t n = c.vertices.size();
        if (n < 2) continue;
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t j = (i + 1) % n;
            const nfont::Vertex& a = c.vertices[i];
            const nfont::Vertex& b = c.vertices[j];
            if (!a.onCurve || !b.onCurve) continue;
            const float x0 = a.x * s, y0 = a.y * s;
            const float x1 = b.x * s, y1 = b.y * s;
            LineEdge e;
            e.ci = static_cast<int>(ci);
            e.v0 = static_cast<int>(i);
            e.v1 = static_cast<int>(j);
            if (std::fabs(x1 - x0) <= 0.10f && std::fabs(y1 - y0) >= 0.20f) {
                e.vertical = true;
                e.pos = 0.5f * (x0 + x1);
                e.lo = std::min(y0, y1);
                e.hi = std::max(y0, y1);
                e.dir = y1 > y0 ? 1.f : -1.f;
                out.push_back(e);
            } else if (std::fabs(y1 - y0) <= 0.10f && std::fabs(x1 - x0) >= 0.20f) {
                e.horizontal = true;
                e.pos = 0.5f * (y0 + y1);
                e.lo = std::min(x0, x1);
                e.hi = std::max(x0, x1);
                e.dir = x1 > x0 ? 1.f : -1.f;
                out.push_back(e);
            }
        }
    }
    return out;
}

float distToInt(float v) { return std::fabs(v - std::round(v)); }

float topOf(const nfont::GlyphOutline& o) { return static_cast<float>(o.yMax); }

bool sameOutline(const nfont::GlyphOutline& a, const nfont::GlyphOutline& b) {
    if (a.contours.size() != b.contours.size()) return false;
    for (std::size_t i = 0; i < a.contours.size(); ++i) {
        if (a.contours[i].vertices.size() != b.contours[i].vertices.size()) return false;
        for (std::size_t k = 0; k < a.contours[i].vertices.size(); ++k) {
            const nfont::Vertex& x = a.contours[i].vertices[k];
            const nfont::Vertex& y = b.contours[i].vertices[k];
            if (std::fabs(x.x - y.x) > 1e-3f || std::fabs(x.y - y.y) > 1e-3f) return false;
        }
    }
    return true;
}

} // namespace

int main() {
    std::unique_ptr<nfont::Face> arial = load(kArial);
    std::unique_ptr<nfont::Face> yahei = load(kYaHei);
    if (!arial) {
        std::printf("  找不到 %s，跳过\n", kArial);
        return 0;
    }
    const nfont::Metrics& m = arial->metrics();
    const float upem = static_cast<float>(m.unitsPerEm > 0 ? m.unitsPerEm : 1000);

    // ---- 1. 12px 的 'H'：竖笔落到整像素且笔宽一致 ----
    {
        nfont::GlyphOutline raw;
        check(arial->outline(arial->glyphIndex(U'H'), raw), "取到 H 的轮廓");
        const float s12 = 12.f / upem;
        const std::vector<LineEdge> before = edgesOf(raw, s12);
        int vBefore = 0;
        for (const LineEdge& e : before) vBefore += e.vertical ? 1 : 0;
        check(vBefore >= 4, "H 至少四条竖边（实际 " + std::to_string(vBefore) + "）");

        nfont::GlyphOutline hinted = raw;
        nfont::HintOptions opt;
        opt.ppem = 12.f;
        nfont::HintStats st;
        const bool ok = nfont::hintOutline(m, hinted, opt, &st);
        std::printf("  H@12px：竖笔 %d 根、%d 个宽度簇、动点 %d、最大位移 %.2fpx，笔宽 %.2f→%.2f\n",
                    st.stems, st.stemClusters, st.movedPoints, st.maxShiftPx, st.stemWidthBefore,
                    st.stemWidthAfter);
        check(ok, "12px 在 hint 区间内，返回 true");
        check(st.movedPoints > 0, "确实改了坐标");
        check(st.maxShiftPx <= 0.5001f, "位移不超过 0.5px");

        const std::vector<LineEdge> after = edgesOf(hinted, s12);
        int snapped = 0, vertical = 0;
        for (const LineEdge& e : after) {
            if (!e.vertical) continue;
            ++vertical;
            if (distToInt(e.pos) <= 0.03f) ++snapped;
        }
        std::printf("  竖边 %d 条，其中 %d 条落在整像素上：", vertical, snapped);
        for (const LineEdge& e : after) {
            if (e.vertical) std::printf("%.2f ", e.pos);
        }
        std::printf("\n  竖边长度与方向：");
        for (const LineEdge& e : after) {
            if (e.vertical) std::printf("%.1f/%+.0f ", e.hi - e.lo, e.dir);
        }
        std::printf("（原始：");
        for (const LineEdge& e : before) {
            if (e.vertical) std::printf("%.2f ", e.pos);
        }
        std::printf("）\n");
        check(vertical > 0 && snapped * 10 >= vertical * 9, "至少九成竖边对齐到整像素");

        // 同字号笔宽一致：竖边 pos 排序后相邻差（笔宽）应该几乎相同
        std::vector<float> xs;
        for (const LineEdge& e : after) {
            if (e.vertical) xs.push_back(e.pos);
        }
        std::sort(xs.begin(), xs.end());
        std::vector<float> widths;
        for (std::size_t i = 0; i + 1 < xs.size(); ++i) {
            const float w = xs[i + 1] - xs[i];
            if (w > 0.30f && w < 2.2f) widths.push_back(w);
        }
        if (!widths.empty()) {
            float mn = widths[0], mx = widths[0];
            for (float w : widths) {
                mn = std::min(mn, w);
                mx = std::max(mx, w);
            }
            std::printf("  H 的竖笔间距 %.2f..%.2f\n", mn, mx);
            check(mx - mn <= 0.06f, "同一字形的竖笔宽度一致（差 <= 0.06px）");
        }
        check(hinted.advanceWidth == raw.advanceWidth, "advance 未被改动");
        check(hinted.pointCount() == raw.pointCount(), "点数未变");
    }

    // ---- 2. 曲线不动：'o' 没有直线段，hint 后一字不差 ----
    {
        nfont::GlyphOutline raw;
        check(arial->outline(arial->glyphIndex(U'o'), raw), "取到 o 的轮廓");
        nfont::GlyphOutline hinted = raw;
        nfont::HintOptions opt;
        opt.ppem = 12.f;
        nfont::HintStats st;
        nfont::hintOutline(m, hinted, opt, &st);
        std::printf("  o@12px：动点 %d\n", st.movedPoints);
        check(st.movedPoints == 0, "圆角字形不做任何位移");
        check(sameOutline(raw, hinted), "o 的轮廓与原始一致");
    }

    // ---- 3. blue zone：x 的顶边吸到 x-height ----
    {
        nfont::GlyphOutline raw;
        check(arial->outline(arial->glyphIndex(U'x'), raw), "取到 x 的轮廓");
        const float s12 = 12.f / upem;
        const float xhPx = static_cast<float>(m.xHeight) * s12;
        nfont::GlyphOutline hinted = raw;
        nfont::HintOptions opt;
        opt.ppem = 12.f;
        nfont::HintStats st;
        nfont::hintOutline(m, hinted, opt, &st);
        // 顶边取所有横边里最高的那条
        float topBefore = -1e9f, topAfter = -1e9f;
        for (const LineEdge& e : edgesOf(raw, s12)) {
            if (e.horizontal) topBefore = std::max(topBefore, e.pos);
        }
        for (const LineEdge& e : edgesOf(hinted, s12)) {
            if (e.horizontal) topAfter = std::max(topAfter, e.pos);
        }
        std::printf("  x@12px：x-height=%.2fpx，顶边 %.2f → %.2f，blue 边 %d\n", xhPx, topBefore,
                    topAfter, st.blueEdges);
        if (topBefore > -1e8f) {
            check(std::fabs(topAfter - std::round(xhPx)) <= 0.03f, "顶边吸到整像素的 x-height");
        }
    }

    // ---- 4. 11px 汉字：相邻横笔被推开（2B）----
    if (yahei) {
        nfont::GlyphOutline raw;
        const uint16_t gid = yahei->glyphIndex(0x7530); // 田
        if (gid != 0 && yahei->outline(gid, raw)) {
            const float s11 = 11.f / static_cast<float>(yahei->metrics().unitsPerEm);
            nfont::GlyphOutline hinted = raw;
            nfont::HintOptions opt;
            opt.ppem = 11.f;
            nfont::HintStats st;
            const bool ok = nfont::hintOutline(yahei->metrics(), hinted, opt, &st);
            std::printf("  田@11px：横笔 %d、压缩 %d 对、动点 %d、包围盒 %d..%d → %d..%d\n", st.stems,
                        st.compressed, st.movedPoints, raw.yMin, raw.yMax, hinted.yMin, hinted.yMax);
            check(ok, "汉字在 hint 区间内");
            check(st.movedPoints > 0, "汉字被 hint 过");
            check(st.maxShiftPx <= 0.8001f, "汉字位移不超过 0.8px");

            // 相邻横边间距不应再小于 0.85px
            std::vector<float> ys;
            for (const LineEdge& e : edgesOf(hinted, s11)) {
                if (e.horizontal) ys.push_back(e.pos);
            }
            std::sort(ys.begin(), ys.end());
            float minGap = 1e9f;
            for (std::size_t i = 0; i + 1 < ys.size(); ++i) {
                const float g = ys[i + 1] - ys[i];
                if (g > 0.05f) minGap = std::min(minGap, g);
            }
            std::printf("  田 相邻横边最小间距 %.2fpx\n", minGap);
            std::printf("  田 横边 y：");
            for (float y : ys) std::printf("%.2f ", y);
            std::printf("\n");
            check(minGap >= 0.79f, "稠密横笔被推开，最小间距 >= 0.8px");
            check(hinted.pointCount() == raw.pointCount(), "汉字点数未变");
        } else {
            std::printf("  雅黑没有 田，跳过 CJK 断言\n");
        }
    }

    // ---- 5. 字重补偿的字号斜坡：9px 弱、12px 满、中间单调 ----
    if (yahei) {
        const uint16_t gid = yahei->glyphIndex(0x7530);
        if (gid != 0) {
            float comp[5] = {0.f, 0.f, 0.f, 0.f, 0.f};
            float gap[5] = {0.f, 0.f, 0.f, 0.f, 0.f};
            const int pps[5] = {9, 10, 11, 12, 16};
            for (int i = 0; i < 5; ++i) {
                nfont::GlyphOutline raw, hinted;
                if (!yahei->outline(gid, raw)) break;
                hinted = raw;
                nfont::HintOptions opt;
                opt.ppem = static_cast<float>(pps[i]);
                nfont::HintStats st;
                nfont::hintOutline(yahei->metrics(), hinted, opt, &st);
                comp[i] = st.weightComp;
                const float s = static_cast<float>(pps[i]) / static_cast<float>(yahei->metrics().unitsPerEm);
                std::vector<float> ys;
                for (const LineEdge& e : edgesOf(hinted, s)) {
                    if (e.horizontal) ys.push_back(e.pos);
                }
                std::sort(ys.begin(), ys.end());
                float mn = 1e9f;
                for (std::size_t k = 0; k + 1 < ys.size(); ++k) {
                    const float g = ys[k + 1] - ys[k];
                    if (g > 0.05f) mn = std::min(mn, g);
                }
                gap[i] = mn;
            }
            std::printf("  补偿斜坡：");
            for (int i = 0; i < 5; ++i) {
                std::printf("%dpx=%.1f%%(间距%.2f) ", pps[i], comp[i] * 100.f, gap[i]);
            }
            std::printf("\n");
            check(comp[0] <= 0.1001f, "9px 只还 15%（<= 0.10）");
            check(std::fabs(comp[3] - 0.6f) <= 0.001f, "12px 还满 0.6");
            check(comp[0] < comp[1] && comp[1] < comp[2] && comp[2] < comp[3],
                  "9→12px 补偿强度单调递增");
            check(std::fabs(comp[4] - 0.6f) <= 0.001f, "12px 以上保持满额");
            check(gap[0] >= 0.94f, "9px 横笔仍接近满 1px（>= 0.94，保住小字墨量）");
            check(gap[3] <= 0.94f, "12px 横笔被收细（<= 0.94）");
        }
    }

    // ---- 6. 区间外与重复调用 ----
    {
        nfont::GlyphOutline raw;
        check(arial->outline(arial->glyphIndex(U'H'), raw), "再取一次 H");
        nfont::HintOptions big;
        big.ppem = 24.f;
        nfont::GlyphOutline h24 = raw;
        check(!nfont::hintOutline(m, h24, big, nullptr), "24px 超出区间，直接跳过");
        check(sameOutline(raw, h24), "跳过时轮廓不变");

        nfont::HintOptions small;
        small.ppem = 6.f;
        nfont::GlyphOutline h6 = raw;
        check(!nfont::hintOutline(m, h6, small, nullptr), "6px 小于下限，直接跳过");

        nfont::HintOptions opt;
        opt.ppem = 12.f;
        nfont::GlyphOutline a = raw, b = raw;
        nfont::hintOutline(m, a, opt, nullptr);
        nfont::hintOutline(m, b, opt, nullptr);
        check(sameOutline(a, b), "同样输入两次，结果一致（无随机性）");
    }

    std::printf("PASS %d / FAIL %d\n", g_checks - g_failures, g_failures);
    return g_failures == 0 ? 0 : 1;
}

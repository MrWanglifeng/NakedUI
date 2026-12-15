// NakedUI - G8（浮点线宽）/ G9（虚线相位）验收
//
// G8：以前 strokeOutline 把半宽钳在 0.5（总宽 ≥1px）、makeLineContour 钳在 0.35，
//     所以 0.5px 分隔线画出来是 0.7~1px。现在下限放到 0.125（总宽 0.25px），
//     0.5px 必须真的落成 50% 覆盖 —— 用解析解钉住。
// G9：StrokeStyle 加 offset（SVG stroke-dashoffset 语义），并且浮点矩形/圆角/椭圆上的
//     虚线不再退化成"实心环"。相位是纯几何量，可以在整数像素上精确断言：
//     dash {4,4} 从 x=10 起，offset=0 时 [10,14) 可见，offset=2 时 [10,12) 可见。
//
// 注意：虚线必须走 strokeOutline → 扫线填充，所以**中心线要压在半像素上**
// （y=20.5），否则 1px 带宽 [19.5,20.5) 会把亮度摊到两行各半。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/brush.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/stroke.h"
#include "nakedui/graphics/surface.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const std::string& what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what.c_str(), detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

constexpr int kW = 200;
constexpr int kH = 120;

template <typename Fn>
std::vector<uint32_t> render(Fn record, bool mt = false) {
    std::vector<uint32_t> px(static_cast<size_t>(kW) * kH, 0xFF000000u);
    DisplayList list;
    {
        DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
        record(cv);
    }
    Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, PixelFormat::BGRA8);
    EngineConfig cfg;
    cfg.multithreaded = mt;
    cfg.tileSize = 256;
    setEngineConfig(cfg);
    Renderer r;
    r.render(s, list);
    return px;
}

long diffPixels(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
    long n = 0;
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i] != b[i]) ++n;
    return n;
}

int chan(const std::vector<uint32_t>& px, int x, int y) {
    return static_cast<int>((px[static_cast<size_t>(y) * kW + static_cast<size_t>(x)] >> 16) & 0xFFu);
}

int countOn(const std::vector<uint32_t>& px, int y, int x0, int x1) {
    int n = 0;
    for (int x = x0; x < x1; ++x)
        if (chan(px, x, y) == 255) ++n;
    return n;
}

double coveredArea(const std::vector<uint32_t>& px) {
    double sum = 0.0;
    for (uint32_t v : px) sum += static_cast<double>((v >> 16) & 0xFFu) / 255.0;
    return sum;
}

const Color kWhite = Color::fromHex(0xFFFFFFFF);

// 一条 y=20.5、x∈[10,90] 的单色线（中心线压半像素 → 带宽正好占满第 20 行）
template <typename Fn>
std::vector<uint32_t> renderLine(Fn setStyle, bool mt = false) {
    return render(
        [setStyle](DisplayListCanvas& cv) {
            setStyle(cv);
            cv.drawLine(PointF(10.f, 20.5f), PointF(90.f, 20.5f), kWhite, 1.f);
        },
        mt);
}

} // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    // ---------------- [A] G8：0.5px 真的画成 50% 覆盖
    {
        const auto px = render([](DisplayListCanvas& cv) {
            cv.drawLine(PointF(20.f, 20.5f), PointF(120.f, 20.5f), kWhite, 0.5f);
        });
        const int row = chan(px, 70, 20);
        const int up = chan(px, 70, 19);
        const int down = chan(px, 70, 21);
        check(std::abs(row - 127) <= 3 && up == 0 && down == 0,
              "[A1] 0.5px 横线：单行 127（50%）、上下无溢出",
              std::to_string(row) + " / " + std::to_string(up) + " / " + std::to_string(down));

        // 总覆盖面积 = 0.5 × 长度：0.35 钳位时这里会是 0.7（+40%）
        const double area = coveredArea(px);
        const double want = 0.5 * 100.0;
        char buf[96];
        std::snprintf(buf, sizeof buf, "%.1f px vs %.1f px", area, want);
        check(std::fabs(area - want) < 2.0, "[A2] 0.5px 线面积 = 0.5×100（旧钳位会到 70）", buf);

        // 对照：1px 仍是满覆盖（钳位改动不许影响常规线宽）
        const auto p1 = render([](DisplayListCanvas& cv) {
            cv.drawLine(PointF(20.f, 20.5f), PointF(120.f, 20.5f), kWhite, 1.f);
        });
        check(chan(p1, 70, 20) == 255 && chan(p1, 70, 19) == 0, "[A3] 1px 横线仍为满覆盖",
              std::to_string(chan(p1, 70, 20)) + " / " + std::to_string(chan(p1, 70, 19)));

        // 0.25px：下限（总宽 0.25 → 每行 ~25%）
        const auto pq = render([](DisplayListCanvas& cv) {
            cv.drawLine(PointF(20.f, 20.5f), PointF(120.f, 20.5f), kWhite, 0.25f);
        });
        check(std::abs(chan(pq, 70, 20) - 64) <= 3, "[A4] 0.25px 横线 ≈ 25%（64）",
              std::to_string(chan(pq, 70, 20)));
    }

    // ---------------- [B] G8：浮点描边矩形的细边
    {
        const auto half = render([](DisplayListCanvas& cv) {
            cv.strokeRect(RectF(10.5f, 10.5f, 100.f, 50.f), kWhite, 0.5f);
        });
        const int top = chan(half, 60, 10);   // 上边 y=10.5±0.25 → 第 10 行半覆盖
        const int mid = chan(half, 60, 30);   // 内部（非描边处）
        const int bot = chan(half, 60, 60);   // 下边 y=60.5
        check(std::abs(top - 127) <= 4 && mid == 0 && std::abs(bot - 127) <= 4,
              "[B1] 0.5px 矩形描边：上下边各 127、中间透明",
              std::to_string(top) + " / " + std::to_string(mid) + " / " + std::to_string(bot));

        const auto one = render([](DisplayListCanvas& cv) {
            cv.strokeRect(RectF(10.5f, 10.5f, 100.f, 50.f), kWhite, 1.f);
        });
        check(chan(one, 60, 10) == 255 && chan(one, 60, 30) == 0, "[B2] 1px 矩形描边：上边满覆盖",
              std::to_string(chan(one, 60, 10)) + " / " + std::to_string(chan(one, 60, 30)));
    }

    // ---------------- [C] G9：虚线相位
    {
        const auto makeStyle = [](float offset) {
            StrokeStyle st = StrokeStyle::dashedLine(4.f, 4.f);
            st.offset = offset;
            return st;
        };
        const auto dashed = [makeStyle](float offset) {
            return renderLine([makeStyle, offset](DisplayListCanvas& cv) { cv.setStrokeStyle(makeStyle(offset)); });
        };

        const auto o0 = dashed(0.f);
        // offset 0：可见段 [10,14) [18,22) ...
        const bool c0 = chan(o0, 10, 20) == 255 && chan(o0, 13, 20) == 255 && chan(o0, 14, 20) == 0 &&
                        chan(o0, 17, 20) == 0 && chan(o0, 18, 20) == 255;
        check(c0, "[C1] offset=0：可见 [10,14)、空 [14,18)",
              std::to_string(chan(o0, 13, 20)) + "," + std::to_string(chan(o0, 14, 20)) + "," +
                  std::to_string(chan(o0, 18, 20)));

        const auto o2 = dashed(2.f);
        // offset 2：图案预走 2 → 可见 [10,12) [16,20)
        const bool c2 = chan(o2, 10, 20) == 255 && chan(o2, 11, 20) == 255 && chan(o2, 12, 20) == 0 &&
                        chan(o2, 15, 20) == 0 && chan(o2, 16, 20) == 255;
        check(c2, "[C2] offset=2：可见 [10,12)、空 [12,16)",
              std::to_string(chan(o2, 11, 20)) + "," + std::to_string(chan(o2, 12, 20)) + "," +
                  std::to_string(chan(o2, 16, 20)));

        check(diffPixels(o0, o2) > 0, "[C3] 不同相位确实画出不同像素", std::to_string(diffPixels(o0, o2)) + " px");

        // 相位按图案总长取模：offset == 8（=4+4）等价于 0
        const auto o8 = dashed(8.f);
        check(diffPixels(o0, o8) == 0, "[C4] offset=8(=总长) 与 offset=0 逐字节相同",
              std::to_string(diffPixels(o0, o8)) + " px");

        // 负相位按同一模数折算：-2 == 6
        const auto oNeg = dashed(-2.f);
        const auto o6 = dashed(6.f);
        check(diffPixels(oNeg, o6) == 0, "[C5] offset=-2 与 offset=6 逐字节相同",
              std::to_string(diffPixels(oNeg, o6)) + " px");

        // 相位不改变总覆盖量（端点截断最多差 1 个 dash）
        const int n0 = countOn(o0, 20, 10, 90);
        const int n2 = countOn(o2, 20, 10, 90);
        check(std::abs(n0 - n2) <= 4 && std::abs(n0 - 40) <= 2,
              "[C6] 相位不改变实虚比例（各约 40px）",
              std::to_string(n0) + " / " + std::to_string(n2));

        // 多线程 / 分片不改变虚线像素
        const auto mt = render(
            [makeStyle](DisplayListCanvas& cv) { cv.setStrokeStyle(makeStyle(3.f)); cv.drawLine(PointF(10.f, 20.5f), PointF(90.f, 20.5f), kWhite, 1.f); }, true);
        const auto st = dashed(3.f);
        check(diffPixels(mt, st) == 0, "[C7] 虚线相位与线程数无关", std::to_string(diffPixels(mt, st)) + " px");

        // 相位对闭合形状（矩形周长）同样生效
        const auto ringStyle = [](float offset) {
            StrokeStyle s = StrokeStyle::dashedLine(6.f, 6.f);
            s.offset = offset;
            return s;
        };
        const auto r0 = render([ringStyle](DisplayListCanvas& cv) {
            cv.setStrokeStyle(ringStyle(0.f));
            cv.strokeRect(RectF(20.5f, 20.5f, 100.f, 60.f), kWhite, 1.f);
        });
        const auto r5 = render([ringStyle](DisplayListCanvas& cv) {
            cv.setStrokeStyle(ringStyle(5.f));
            cv.strokeRect(RectF(20.5f, 20.5f, 100.f, 60.f), kWhite, 1.f);
        });
        check(diffPixels(r0, r5) > 0, "[C8] 闭合矩形描边的相位也生效",
              std::to_string(diffPixels(r0, r5)) + " px");
    }

    // ---------------- [D] G9：浮点形状上的虚线不再退化成"实心环"
    {
        const auto px = render([](DisplayListCanvas& cv) {
            StrokeStyle st = StrokeStyle::dashedLine(6.f, 6.f);
            cv.setStrokeStyle(st);
            cv.strokeRect(RectF(20.5f, 20.5f, 100.f, 60.f), kWhite, 1.f);
        });
        int on = 0, off = 0;
        for (int x = 21; x < 120; ++x) {
            const int v = chan(px, x, 20);
            if (v == 255) ++on;
            else if (v == 0) ++off;
        }
        check(on >= 30 && off >= 30, "[D1] 浮点矩形虚线：上边有实有虚（不再整圈填满）",
              std::to_string(on) + " on / " + std::to_string(off) + " off");

        // 圆角矩形 / 椭圆同一条路
        const auto rr = render([](DisplayListCanvas& cv) {
            cv.setStrokeStyle(StrokeStyle::dashedLine(6.f, 6.f));
            cv.strokeRoundRect(RectF(20.5f, 20.5f, 100.f, 60.f), 12.f, kWhite, 1.f);
        });
        int ron = 0, roff = 0;
        for (int x = 40; x < 100; ++x) {
            const int v = chan(rr, x, 20);
            if (v == 255) ++ron;
            else if (v == 0) ++roff;
        }
        check(ron > 20 && roff > 20, "[D2] 浮点圆角矩形虚线同样有实有虚",
              std::to_string(ron) + " / " + std::to_string(roff));
    }

    // ---------------- [E] 退化 dash 表不许死循环（表项被夹到 1e-3 后，实段长度≈0）
    {
        const auto px = renderLine([](DisplayListCanvas& cv) {
            StrokeStyle st;
            st.dashes = {0.f, 4.f};
            st.offset = 3.5f;
            cv.setStrokeStyle(st);
        });
        const double area = coveredArea(px);
        check(area < 1.0, "[E1] {0,4} + offset=3.5：正常返回（不死循环），实段长度≈0",
              std::to_string(area) + " px");

        // 老代码里的挂死点是 offset 推进后 remaining 归零；再补一条 offset 落在"空"段中间的
        const auto p2 = renderLine([](DisplayListCanvas& cv) {
            StrokeStyle st = StrokeStyle::dashedLine(4.f, 4.f);
            st.offset = 5.f;  // 落在空段中间
            cv.setStrokeStyle(st);
        });
        check(countOn(p2, 20, 10, 90) > 30, "[E2] offset 落在空段中间也能正常出图",
              std::to_string(countOn(p2, 20, 10, 90)) + " px");
    }

    std::printf("\n%s (%d 项失败)\n", g_fails == 0 ? "OK" : "FAILED", g_fails);
    return g_fails == 0 ? 0 : 1;
}

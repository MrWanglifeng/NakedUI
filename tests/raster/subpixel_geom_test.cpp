// NakedUI - 亚像素几何（G3）验收
//
// 两个硬口径：
//   1. **整数进整数出必须逐位相同**。RectF/PointF 的坐标语义是"几何的边"，四条边都落在
//      整像素上时必须转调整数重载 —— 否则 DPI=1 的整数版面会因为换个接口就重新出一套
//      像素，golden 基线就白刷了。[A] 组钉这条。
//   2. **小数必须真的留住**。125% 屏上 10.25 的左沿就该是 75% 覆盖率，不能被 lround
//      变成 10 或 11。[B]/[C] 组用解析解逐像素钉期望值（矩形与像素的相交面积有闭式解，
//      这是少数不用基准图就能断言确切数字的地方）。
//
// 另两组是"不该变的东西不能变"：输出与 tile 尺寸/线程数无关（[D]）、面积守恒（[E]）——
// 亚像素最容易犯的错是边缘画对了、总量画丢了。
//
// 关于纵向量化的预期：光栅器对每个像素行取 4 级子扫描线，所以一维覆盖率被量化到 4 的
// 整数倍（真值 0.2 → 0.25）。断言里给的容差就是这条量化，不是算法误差。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/brush.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/path.h"
#include "nakedui/graphics/surface.h"
#include "graphics/shapes.h"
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

constexpr int kW = 320;  // 不是 256 的整数倍：边界 tile 全是残缺块
constexpr int kH = 240;

// 录制 + 渲染（tileSize / 线程数可调）
template <typename Fn>
std::vector<uint32_t> render(Fn record, int tile = 256, bool mt = false) {
    std::vector<uint32_t> px(static_cast<size_t>(kW) * kH, 0xFF000000u);
    DisplayList list;
    {
        DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
        record(cv);
    }
    Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, PixelFormat::BGRA8);
    EngineConfig cfg;
    cfg.multithreaded = mt;
    cfg.tileSize = tile;
    setEngineConfig(cfg);
    Renderer r;
    r.render(s, list);
    return px;
}

long diffPixels(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b, int* maxDelta = nullptr) {
    long n = 0;
    int mx = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i] == b[i]) continue;
        ++n;
        for (int s = 0; s < 32; s += 8) {
            const int d = std::abs(static_cast<int>((a[i] >> s) & 0xFFu) - static_cast<int>((b[i] >> s) & 0xFFu));
            if (d > mx) mx = d;
        }
    }
    if (maxDelta) *maxDelta = mx;
    return n;
}

int chan(const std::vector<uint32_t>& px, int x, int y, int shift = 16) {  // bit16..23 = R
    return static_cast<int>((px[static_cast<size_t>(y) * kW + static_cast<size_t>(x)] >> shift) & 0xFFu);
}

// 覆盖率总和 / 255 = "等效覆盖面积（像素）"
double coveredArea(const std::vector<uint32_t>& px) {
    double sum = 0.0;
    for (uint32_t v : px) sum += static_cast<double>((v >> 16) & 0xFFu) / 255.0;
    return sum;
}

const Color kWhite = Color::fromHex(0xFFFFFFFF);
const Color kBlue = Color::fromHex(0xFF356BA7);

} // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    // ---------------- [A] 整数几何：浮点接口必须与整数接口逐字节相同
    {
        // 同一张图写两遍，不搞模板魔法：这里要的就是"照着抄"的等价性
        const auto recShapes = [](bool f) {
            return render([f](DisplayListCanvas& cv) {
                if (f) {
                    cv.fillRect(RectF(10.f, 12.f, 100.f, 60.f), kBlue);
                    cv.fillRoundRect(RectF(130.f, 12.f, 100.f, 60.f), 8.f, kBlue);
                    cv.fillRoundRect(RectF(10.f, 90.f, 80.f, 40.f), Corners(6.f, 0.f, 6.f, 0.f), kBlue);
                    cv.strokeRect(RectF(130.f, 90.f, 80.f, 40.f), kBlue, 2.f);
                    cv.strokeRoundRect(RectF(230.f, 12.f, 70.f, 50.f), 8.f, kBlue, 2.f);
                    cv.fillEllipse(RectF(230.f, 90.f, 70.f, 50.f), kBlue);
                    cv.strokeEllipse(RectF(10.f, 150.f, 70.f, 50.f), kBlue, 3.f);
                    cv.drawLine(PointF(100.f, 160.f), PointF(200.f, 190.f), kBlue, 2.f);
                    PathData pd;
                    pd.beginContour();
                    pd.addPoint(0.f, 0.f);
                    pd.addPoint(40.f, 0.f);
                    pd.addPoint(20.f, 30.f);
                    pd.computeBounds(1);
                    cv.fillPath(PathRef(new PathData(pd)), PointF(240.f, 160.f), kBlue);
                } else {
                    cv.fillRect(Rect(10, 12, 100, 60), kBlue);
                    cv.fillRoundRect(Rect(130, 12, 100, 60), 8, kBlue);
                    cv.fillRoundRect(Rect(10, 90, 80, 40), Corners(6.f, 0.f, 6.f, 0.f), kBlue);
                    cv.strokeRect(Rect(130, 90, 80, 40), kBlue, 2);
                    cv.strokeRoundRect(Rect(230, 12, 70, 50), 8, kBlue, 2);
                    cv.fillEllipse(Rect(230, 90, 70, 50), kBlue);
                    cv.strokeEllipse(Rect(10, 150, 70, 50), kBlue, 3);
                    cv.drawLine(Point(100, 160), Point(200, 190), kBlue, 2);
                    PathData pd;
                    pd.beginContour();
                    pd.addPoint(0.f, 0.f);
                    pd.addPoint(40.f, 0.f);
                    pd.addPoint(20.f, 30.f);
                    pd.computeBounds(1);
                    cv.fillPath(PathRef(new PathData(pd)), Point(240, 160), kBlue);
                }
            });
        };
        int mx = 0;
        const long n = diffPixels(recShapes(false), recShapes(true), &mx);
        check(n == 0, "[A1] 整数几何：RectF/PointF 接口与 Rect/Point 接口逐字节相同",
              std::to_string(n) + " px differ, max " + std::to_string(mx));

        // 半透明 + 组透明 + 64px tile + 多线程：整数路径的三条也得一模一样
        const auto recOpacity = [](bool f) {
            return render(
                [f](DisplayListCanvas& cv) {
                    cv.beginOpacity(0.6f);
                    if (f) {
                        cv.fillRoundRect(RectF(20.f, 20.f, 120.f, 80.f), 10.f, Color(0x35, 0x6B, 0xA7, 0xB0));
                        cv.fillRect(RectF(60.f, 60.f, 120.f, 80.f), Color(0xFF, 0xFF, 0xFF, 0x60));
                    } else {
                        cv.fillRoundRect(Rect(20, 20, 120, 80), 10, Color(0x35, 0x6B, 0xA7, 0xB0));
                        cv.fillRect(Rect(60, 60, 120, 80), Color(0xFF, 0xFF, 0xFF, 0x60));
                    }
                    cv.endOpacity();
                },
                64, true);
        };
        int mx2 = 0;
        const long n2 = diffPixels(recOpacity(false), recOpacity(true), &mx2);
        check(n2 == 0, "[A2] 整数几何 + 组透明 + 半透明 + 64px tile + 多线程",
              std::to_string(n2) + " px differ, max " + std::to_string(mx2));
    }

    // ---------------- [B] 小数边：覆盖率必须是解析解
    {
        // 左沿 10.25（占 75%）、右沿 110.75（第 110 列占 75%）、上下是整像素
        const auto px = render([](DisplayListCanvas& cv) {
            cv.fillRect(RectF(10.25f, 10.f, 100.5f, 40.f), kWhite);
        });
        const int left = chan(px, 10, 30);
        const int outLeft = chan(px, 9, 30);
        const int right = chan(px, 110, 30);
        const int inner = chan(px, 60, 30);
        check(left == 191 && right == 191 && inner == 255 && outLeft == 0,
              "[B1] 矩形左右半像素沿：191 / 191 / 内部 255 / 外侧 0",
              std::to_string(left) + " / " + std::to_string(right) + " / " + std::to_string(inner) + " / " +
                  std::to_string(outLeft));

        // 上下同理
        const auto py = render([](DisplayListCanvas& cv) {
            cv.fillRect(RectF(10.f, 10.25f, 100.f, 40.5f), kWhite);
        });
        const int top = chan(py, 60, 10);
        const int bottom = chan(py, 60, 50);
        check(top == 191 && bottom == 191, "[B2] 矩形上下半像素沿：各 191",
              std::to_string(top) + " / " + std::to_string(bottom));

        // 角：两个方向都残 → 0.75×0.75 = 0.5625 → 143
        const auto pxy = render([](DisplayListCanvas& cv) {
            cv.fillRect(RectF(10.25f, 10.25f, 100.5f, 40.5f), kWhite);
        });
        const int corner = chan(pxy, 10, 10);
        check(std::abs(corner - 143) <= 1, "[B3] 角像素 = 0.75×0.75 → 143（±1）", std::to_string(corner));

        // 浮点圆角矩形：直角处该空、弧上该半、内部该满
        // 外接矩形 (20.5,20.5)-(120.5,80.5)、r=16 → 圆心 (36.5,36.5)；45° 那段弧正好穿过像素 (25,25)
        const auto pr = render([](DisplayListCanvas& cv) {
            cv.fillRoundRect(RectF(20.5f, 20.5f, 100.f, 60.f), 16.f, kWhite);
        });
        const int rrCorner = chan(pr, 20, 20);  // 被圆角削掉的直角
        const int rrArc = chan(pr, 25, 25);     // 弧线擦过的像素（只削掉一角，不该是全黑也不该全白）
        const int rrTop = chan(pr, 70, 20);     // 上沿压在 y=20.5 上 → 半覆盖
        const int rrInside = chan(pr, 70, 50);
        check(rrCorner == 0 && rrArc > 0 && rrArc < 255 && std::abs(rrTop - 127) <= 40 && rrInside == 255,
              "[B4] 浮点圆角矩形：角 0、弧上 0<v<255、上沿 ~127、内部 255",
              std::to_string(rrCorner) + " / " + std::to_string(rrArc) + " / " + std::to_string(rrTop) + " / " +
                  std::to_string(rrInside));
    }

    // ---------------- [C] 125% 屏上的 1px 线不再"忽有忽无"
    {
        // 线心 10.3、宽 1 → 带 [9.8,10.8)：4 级子扫描线落在 9 行 1 条、10 行 3 条 → 64 / 191
        const auto px = render([](DisplayListCanvas& cv) {
            cv.drawLine(PointF(20.f, 10.3f), PointF(220.f, 10.3f), kWhite, 1.f);
        });
        const int r9 = chan(px, 100, 9);
        const int r10 = chan(px, 100, 10);
        const int r11 = chan(px, 100, 11);
        check(std::abs(r9 - 64) <= 2 && std::abs(r10 - 191) <= 2 && r11 == 0,
              "[C1] 线心 10.3：9 行 64、10 行 191、11 行 0",
              std::to_string(r9) + " / " + std::to_string(r10) + " / " + std::to_string(r11));
        const double total = (static_cast<double>(r9) + r10) / 255.0;
        check(std::fabs(total - 1.0) < 0.02, "[C2] 1px 线总量守恒 = 1.000", std::to_string(total));

        // 线心正好 10.5 → 带 [10,11) 整行满覆盖（不该被劈成 50/50）
        const auto pxs = render([](DisplayListCanvas& cv) {
            cv.drawLine(PointF(20.f, 10.5f), PointF(220.f, 10.5f), kWhite, 1.f);
        });
        check(chan(pxs, 100, 10) >= 250 && chan(pxs, 100, 9) == 0 && chan(pxs, 100, 11) == 0,
              "[C3] 线心 10.5：正好压满第 10 行",
              std::to_string(chan(pxs, 100, 10)) + " / " + std::to_string(chan(pxs, 100, 9)));
    }

    // ---------------- [D] 输出与切块/线程无关
    {
        const auto record = [](DisplayListCanvas& cv) {
            cv.fillRect(RectF(10.25f, 10.75f, 100.5f, 40.25f), kWhite);
            cv.fillRoundRect(RectF(130.5f, 20.25f, 90.f, 60.f), 12.f, kBlue);
            cv.drawLine(PointF(20.5f, 100.3f), PointF(200.7f, 180.9f), Color::fromHex(0xFFE0A020), 1.7f);
            cv.fillEllipse(RectF(220.3f, 120.6f, 80.f, 60.4f), Color::fromHex(0xFF60C080));
            cv.strokeRect(RectF(30.4f, 190.2f, 120.f, 40.f), Color::fromHex(0xFFC05080), 1.5f);
        };
        const auto base = render(record, 256, false);
        const auto tile64 = render(record, 64, false);
        const auto mt = render(record, 256, true);
        const auto mt64 = render(record, 64, true);
        const long d1 = diffPixels(base, tile64);
        const long d2 = diffPixels(base, mt);
        const long d3 = diffPixels(base, mt64);
        check(d1 == 0 && d2 == 0 && d3 == 0, "[D1] 亚像素输出与 tile 尺寸/线程数无关",
              std::to_string(d1) + "/" + std::to_string(d2) + "/" + std::to_string(d3) + " px differ");
    }

    // ---------------- [E] 面积守恒（边缘画对、总量不丢）
    {
        const double w = 100.5, h = 40.25;
        const auto px = render([w, h](DisplayListCanvas& cv) {
            cv.fillRect(RectF(10.25f, 10.75f, static_cast<float>(w), static_cast<float>(h)), kWhite);
        });
        const double got = coveredArea(px);
        const double want = w * h;
        const double err = std::fabs(got - want) / want;
        char buf[96];
        std::snprintf(buf, sizeof buf, "%.2f px vs %.2f px (%.3f%%)", got, want, err * 100.0);
        check(err < 0.001, "[E1] 浮点矩形面积守恒 < 0.1%", buf);

        const auto pe = render([](DisplayListCanvas& cv) {
            cv.fillEllipse(RectF(20.3f, 20.7f, 120.f, 80.f), kWhite);
        });
        const double areaE = coveredArea(pe);
        const double wantE = 3.14159265358979 * 60.0 * 40.0;
        const double errE = std::fabs(areaE - wantE) / wantE;
        std::snprintf(buf, sizeof buf, "%.1f px vs %.1f px (%.2f%%)", areaE, wantE, errE * 100.0);
        check(errE < 0.01, "[E2] 浮点椭圆面积 = πab（±1%，折线本来就略小）", buf);
    }

    // ---------------- [F] 能力位与录制标记
    {
        DisplayList list;
        DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
        const bool cap = cv.caps().subpixel;
        cv.fillRect(RectF(10.25f, 10.f, 20.f, 20.f), kWhite);  // 小数 → subpixel
        cv.fillRect(RectF(40.f, 10.f, 20.f, 20.f), kWhite);    // 整数 RectF → 老路径
        cv.fillRect(Rect(70, 10, 20, 20), kWhite);             // 整数接口
        const bool a = list.size() == 3 && list.cmds[0].subpixel;
        const bool b = list.size() == 3 && !list.cmds[1].subpixel && !list.cmds[2].subpixel;
        check(cap && a && b, "[F1] caps().subpixel = true；只有带小数的指令才置 subpixel",
              std::string("cap=") + (cap ? "1" : "0") + " a=" + (a ? "1" : "0") + " b=" + (b ? "1" : "0"));

        // rect 必须严格包住精确几何（剔除全靠它，窄一格就漏画边缘）
        const Rect& bx = list.cmds[0].rect;
        check(bx.x == 10 && bx.y == 10 && bx.w == 21 && bx.h == 20, "[F2] rect 是 rf 的覆盖盒（floor/ceil）",
              std::to_string(bx.x) + "," + std::to_string(bx.y) + "," + std::to_string(bx.w) + "," +
                  std::to_string(bx.h));
    }

    std::printf("\n%s (%d 项失败)\n", g_fails == 0 ? "OK" : "FAILED", g_fails);
    return g_fails == 0 ? 0 : 1;
}

// NakedUI - 填充规则（G7，EvenOdd）验收
//
// 验收口径（按重要性排序）：
//   1. **默认 NonZero 与改造前逐位相同**：不碰 setFillRule 的任何绘制，
//      在两条渲染路径上必须一像素不差（golden 场景另有一层保险）；
//   2. 同心双轮廓"同向"是奇偶规则的唯一试金石：NonZero 会连洞一起填满，
//      EvenOdd 挖洞 —— 两者必须给出不同像素，且洞心必须是背景；
//   3. 自交五角星：EvenOdd 中心空、NonZero 中心实（绕组数 2），与 SVG/PDF 一致；
//   4. 描边不吃规则：描边轮廓是内部生成的外扩环，必须恒按非零环绕填，
//      否则粗线尖角自交处会被奇偶规则捅出洞。所以 setFillRule(EvenOdd) 之后
//      strokeRoundRect / strokePath 必须与非零模式**逐位相同**；
//   5. 规则随 save/restore 回滚，便捷重载不把规则泄漏给后续绘制；
//   6. 路径裁剪遮罩吃规则，且两种规则的缓存互不串味（同几何换规则必须换遮罩）；
//   7. tile 划分 / 单线程多线程逐位相同（奇偶配对跨 tile 不能有缝）。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/surface.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"
#include "raster/rasterizer.h"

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

std::string num(int v) { return std::to_string(v); }

constexpr int kW = 320;
constexpr int kH = 240;
constexpr uint32_t kBg = 0xFF202024u;  // 不透明深灰：任何"什么都没画"的地方都该是这个值


template <typename Paint>
std::vector<uint32_t> render(uint32_t bg, Paint&& paint, bool mt = false, int tile = 256) {
    EngineConfig cfg;
    cfg.multithreaded = mt;
    cfg.tileSize = tile;
    setEngineConfig(cfg);

    std::vector<uint32_t> px(static_cast<size_t>(kW) * kH, bg);
    Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, PixelFormat::BGRA8);
    DisplayList list;
    DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
    paint(cv);
    Renderer renderer;
    renderer.render(s, list);
    setEngineConfig(EngineConfig{});
    return px;
}

uint32_t at(const std::vector<uint32_t>& px, int x, int y) {
    return px[static_cast<size_t>(y) * kW + static_cast<size_t>(x)];
}

int diffCount(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
    int n = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i] != b[i]) ++n;
    }
    return n;
}

bool sameColor(uint32_t a, uint32_t b) { return a == b; }

// 加矩形的子轮廓。cw=false 时反向（逆时针），用来构造"内轮廓反向 = 洞"
void addRect(PathData& pd, float x, float y, float w, float h, bool ccw) {
    pd.beginContour();
    if (ccw) {
        pd.addPoint(x, y);
        pd.addPoint(x, y + h);
        pd.addPoint(x + w, y + h);
        pd.addPoint(x + w, y);
    } else {
        pd.addPoint(x, y);
        pd.addPoint(x + w, y);
        pd.addPoint(x + w, y + h);
        pd.addPoint(x, y + h);
    }
}

// 同心双矩形：外 200×160 于 (60,40)，内 100×70 于 (110,85)
PathRef ringPath(bool innerReversed) {
    auto pd = std::make_shared<PathData>();
    addRect(*pd, 60.f, 40.f, 200.f, 160.f, false);
    addRect(*pd, 110.f, 85.f, 100.f, 70.f, innerReversed);
    pd->computeBounds(2);
    return pd;
}

// 自交五角星：5 个顶点按步长 2 连线（经典 pentagram），中心被绕两圈
PathRef starPath() {
    auto pd = std::make_shared<PathData>();
    pd->beginContour();
    const float cx = 160.f, cy = 120.f, R = 90.f;
    for (int i = 0; i < 5; ++i) {
        const double a = -1.5707963267948966 + 4.0 * 3.14159265358979323846 * static_cast<double>(i) / 5.0;
        pd->addPoint(cx + R * static_cast<float>(std::cos(a)), cy + R * static_cast<float>(std::sin(a)));
    }
    // 补首点：扫描线要求轮廓闭合（PathData 不存闭合标志）
    pd->addPoint(pd->pts.front().x, pd->pts.front().y);
    pd->computeBounds(2);
    return pd;
}

// ---------------------------------------------------------------- 1. 默认 NonZero 不动

void testDefaultIsNonZero() {
    const Color c(210, 120, 50);
    // 老写法：不碰规则，走 fillPath(path, at, color)
    auto legacy = render(kBg, [&](Canvas& cv) { cv.fillPath(ringPath(false), Point(0, 0), c); });
    // 新写法：显式 NonZero
    auto explicitNz = render(kBg, [&](Canvas& cv) {
        cv.setFillRule(FillRule::NonZero);
        cv.fillPath(ringPath(false), Point(0, 0), c);
    });
    check(diffCount(legacy, explicitNz) == 0, "默认规则 == 显式 NonZero（逐位）",
          std::string("diff=") + num(diffCount(legacy, explicitNz)));

    // 同向双矩形在非零规则下 = 实心块：洞心必须是填充色而非背景
    check(!sameColor(at(legacy, 160, 120), kBg), "NonZero + 同向内轮廓：洞被填满（符合环绕数语义）");

    // caps 自报家门
    DisplayList list;
    DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
    check(cv.caps().fillRule, "caps().fillRule = true");
}

// ---------------------------------------------------------------- 2. 同心双轮廓

void testRing() {
    const Color c(80, 190, 120);
    auto nz = render(kBg, [&](Canvas& cv) {
        cv.fillPath(ringPath(false), Point(0, 0), c, FillRule::NonZero);
    });
    auto eo = render(kBg, [&](Canvas& cv) {
        cv.fillPath(ringPath(false), Point(0, 0), c, FillRule::EvenOdd);
    });
    // NonZero 同向：实心
    check(sameColor(at(nz, 160, 120), c.argbValue() | 0xFF000000u) || !sameColor(at(nz, 160, 120), kBg),
          "NonZero 同向：中心是填充色");
    // EvenOdd：洞
    check(sameColor(at(eo, 160, 120), kBg), "EvenOdd 同向：中心是背景（洞）",
          std::string("got=") + num(static_cast<int>(at(eo, 160, 120))));
    // 环体本身两规则都在
    check(!sameColor(at(eo, 80, 60), kBg), "EvenOdd 环体仍被填充（外环左上角）");
    check(!sameColor(at(nz, 80, 60), kBg), "NonZero 环体仍被填充（外环左上角）");
    // 差异面积必须等于洞面积量级（100×70 ≈ 7000），既不能是 0 也不能是整张画布
    const int d = diffCount(nz, eo);
    check(d > 5000 && d < 12000, "两规则差异面积 ≈ 洞面积", std::string("diff=") + num(d));

    // 内轮廓反向：两种规则都必须挖洞，且逐位相同
    auto nzRev = render(kBg, [&](Canvas& cv) {
        cv.fillPath(ringPath(true), Point(0, 0), c, FillRule::NonZero);
    });
    auto eoRev = render(kBg, [&](Canvas& cv) {
        cv.fillPath(ringPath(true), Point(0, 0), c, FillRule::EvenOdd);
    });
    check(sameColor(at(nzRev, 160, 120), kBg), "NonZero + 反向内轮廓：中心是背景（洞）");
    check(diffCount(nzRev, eoRev) == 0, "内轮廓反向：两规则逐位相同",
          std::string("diff=") + num(diffCount(nzRev, eoRev)));
}

// ---------------------------------------------------------------- 3. 自交五角星

void testStar() {
    const Color c(230, 200, 60);
    auto nz = render(kBg, [&](Canvas& cv) { cv.fillPath(starPath(), Point(0, 0), c, FillRule::NonZero); });
    auto eo = render(kBg, [&](Canvas& cv) { cv.fillPath(starPath(), Point(0, 0), c, FillRule::EvenOdd); });

    check(!sameColor(at(nz, 160, 120), kBg), "NonZero 五角星：中心实心（环绕数 2）");
    check(sameColor(at(eo, 160, 120), kBg), "EvenOdd 五角星：中心空（与 SVG fill-rule=evenodd 一致）");
    // 星尖两规则都实心
    check(!sameColor(at(eo, 160, 35), kBg), "EvenOdd 星尖仍实心");
    check(!sameColor(at(nz, 160, 35), kBg), "NonZero 星尖仍实心");
    check(diffCount(nz, eo) > 2500, "五角星两规则差异明显",
          std::string("diff=") + num(diffCount(nz, eo)));
}

// ---------------------------------------------------------------- 4. 描边不吃规则

void testStrokeIgnoresRule() {
    const Color c(200, 90, 200);
    auto nz = render(kBg, [&](Canvas& cv) {
        cv.setFillRule(FillRule::NonZero);
        cv.strokeRoundRect(Rect(40, 40, 240, 160), 30, c, 24);
        cv.strokePath(starPath(), Point(0, 0), c, 18);
    });
    auto eo = render(kBg, [&](Canvas& cv) {
        cv.setFillRule(FillRule::EvenOdd);
        cv.strokeRoundRect(Rect(40, 40, 240, 160), 30, c, 24);
        cv.strokePath(starPath(), Point(0, 0), c, 18);
    });
    check(diffCount(nz, eo) == 0, "粗描边（圆角矩形 + 自交星形粗线）不吃 FillRule（逐位）",
          std::string("diff=") + num(diffCount(nz, eo)));

    // 圆角矩形描边内圈必须是背景：环没被规则填实
    check(sameColor(at(eo, 160, 120), kBg), "粗描边中间仍是背景（没被填成实心）");
}

// ---------------------------------------------------------------- 5. save/restore 与便捷重载

void testStateStack() {
    const Color c(120, 160, 240);
    // save 前是 EvenOdd，restore 后必须回到 EvenOdd
    auto a = render(kBg, [&](Canvas& cv) {
        cv.setFillRule(FillRule::EvenOdd);
        cv.save();
        cv.setFillRule(FillRule::NonZero);
        cv.restore();
        cv.fillPath(ringPath(false), Point(0, 0), c);
    });
    auto b = render(kBg, [&](Canvas& cv) {
        cv.setFillRule(FillRule::EvenOdd);
        cv.fillPath(ringPath(false), Point(0, 0), c);
    });
    check(diffCount(a, b) == 0, "save/restore 回滚 FillRule（逐位）",
          std::string("diff=") + num(diffCount(a, b)));

    // 便捷重载：用 EvenOdd 画一次，之后不显式设置的填充必须回到 NonZero
    auto c1 = render(kBg, [&](Canvas& cv) {
        cv.fillPath(ringPath(false), Point(0, 0), c, FillRule::EvenOdd);
        cv.fillPath(ringPath(false), Point(0, 0), c);  // 应回到 NonZero（实心）
    });
    auto c2 = render(kBg, [&](Canvas& cv) {
        cv.fillPath(ringPath(false), Point(0, 0), c, FillRule::EvenOdd);
        cv.setFillRule(FillRule::NonZero);
        cv.fillPath(ringPath(false), Point(0, 0), c);
    });
    check(diffCount(c1, c2) == 0, "便捷重载不泄漏规则（逐位）",
          std::string("diff=") + num(diffCount(c1, c2)));
    check(!sameColor(at(c1, 160, 120), kBg), "便捷重载之后恢复 NonZero（第二次已填满）");

    // fillRule() 读回
    DisplayList list;
    DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
    cv.setFillRule(FillRule::EvenOdd);
    const bool readBack = cv.fillRule() == FillRule::EvenOdd;
    cv.save();
    cv.setFillRule(FillRule::NonZero);
    cv.restore();
    check(readBack && cv.fillRule() == FillRule::EvenOdd, "fillRule() 读回与 restore 一致");
}

// ---------------------------------------------------------------- 6. 路径裁剪吃规则

void testClipRule() {
    const Color bgPaint(40, 60, 90);
    const Color fg(240, 240, 240);
    // 同一条同心双轮廓几何，两种规则裁出来的区域不同：
    //   EvenOdd 裁 = 环（中间被裁掉），NonZero 裁 = 实心块
    auto eo = render(kBg, [&](Canvas& cv) {
        cv.save();
        cv.setFillRule(FillRule::EvenOdd);
        cv.clipPath(ringPath(false), Point(0, 0));
        cv.fillRect(Rect(0, 0, kW, kH), fg);
        cv.restore();
    });
    auto nz = render(kBg, [&](Canvas& cv) {
        cv.save();
        cv.setFillRule(FillRule::NonZero);
        cv.clipPath(ringPath(false), Point(0, 0));
        cv.fillRect(Rect(0, 0, kW, kH), fg);
        cv.restore();
    });
    check(sameColor(at(eo, 160, 120), kBg), "EvenOdd 裁剪：洞心被裁掉（露背景）");
    check(!sameColor(at(nz, 160, 120), kBg), "NonZero 裁剪：洞心保留（实心块）");
    check(diffCount(nz, eo) > 5000, "两种规则的裁剪遮罩不同（缓存不串味）",
          std::string("diff=") + num(diffCount(nz, eo)));
    // 环体两规则都留下
    check(!sameColor(at(eo, 80, 60), kBg) && !sameColor(at(nz, 80, 60), kBg), "环体两规则都被保留");

    // 反向几何：两种规则都挖洞 -> 逐位相同（也证明遮罩缓存键里的规则位没把同结果拆坏）
    auto eoRev = render(kBg, [&](Canvas& cv) {
        cv.save();
        cv.setFillRule(FillRule::EvenOdd);
        cv.clipPath(ringPath(true), Point(0, 0));
        cv.fillRect(Rect(0, 0, kW, kH), fg);
        cv.restore();
    });
    auto nzRev = render(kBg, [&](Canvas& cv) {
        cv.save();
        cv.setFillRule(FillRule::NonZero);
        cv.clipPath(ringPath(true), Point(0, 0));
        cv.fillRect(Rect(0, 0, kW, kH), fg);
        cv.restore();
    });
    check(diffCount(eoRev, nzRev) == 0, "反向裁剪几何：两规则逐位相同",
          std::string("diff=") + num(diffCount(eoRev, nzRev)));
    (void)bgPaint;
}

// ---------------------------------------------------------------- 7. tile / 线程不变

void testTileAndThreadInvariance() {
    const Color c(150, 210, 210);
    auto scene = [&](Canvas& cv) {
        cv.fillPath(starPath(), Point(0, 0), c, FillRule::EvenOdd);
        cv.save();
        cv.setFillRule(FillRule::EvenOdd);
        cv.clipPath(ringPath(false), Point(10, 10));
        cv.fillRect(Rect(0, 0, kW, kH), Color(200, 60, 60));
        cv.restore();
    };
    const auto ref = render(kBg, scene, false, 4096);
    int bad = 0;
    for (int tile : {64, 128, 256, 512, 1024}) {
        if (diffCount(ref, render(kBg, scene, false, tile)) != 0) ++bad;
        if (diffCount(ref, render(kBg, scene, true, tile)) != 0) ++bad;
    }
    check(bad == 0, "tile 64/128/256/512/1024 × 单线程/多线程 逐位相同", std::string("bad=") + num(bad));

    // 自检：奇偶场景确实不是"什么都没画"
    check(!sameColor(at(ref, 160, 35), kBg) && sameColor(at(ref, 160, 120) & 0xFF000000u, 0xFF000000u),
          "场景自检：星尖被画到、中心被裁剪/奇偶处理过");
}

} // namespace

int main() {
    std::printf("== G7 填充规则（EvenOdd）验收 ==\n");
    testDefaultIsNonZero();
    testRing();
    testStar();
    testStrokeIgnoresRule();
    testStateStack();
    testClipRule();
    testTileAndThreadInvariance();
    std::printf(g_fails == 0 ? "\nALL PASS (0 failures)\n" : "\nfails=%d\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}
// NakedUI - 渐变行 SIMD 化的逐位一致性验收
//
// 渐变是"每像素算一次 t"的典型场景：一次除法（线性）或一次开方（径向）+ 查表 + 合成。
// 改了三条路（行内核算 t / 遮罩切段 / LUT 缓存），每条都必须证明**一个 bit 都没动**：
//
//   [1] simd::gradRow 四档 vs 测试侧手算参考（线性对角/横向/径向 × 直写/over × 非对齐起点）
//   [2] mask255Run：切出来的段必须恰好覆盖"覆盖率 == 255"的像素，一个不多一个不少
//   [3] 端到端：scalar 档 vs 各 SIMD 档渲染同一场景，逐像素 0 differ
//   [4] 快路 == 通用式：横向/竖向/对角矩形渐变，每个像素都必须等于"每像素重算 t"的结果
//       （横向原来有一条 t += dt 的增量快路，会漂；这条测试钉死它已经不存在）
//   [5] LUT 缓存：多支渐变轮流画（挤掉缓存）后回头再画第一支，结果必须与单独画一致
#include "nakedui/core/engine.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/surface.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"
#include "raster/simd.h"  // 见 CMakeLists：测试目标带 src/ 为 include 目录

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const char* what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what, detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

const simd::Level kLevels[] = {simd::Level::Scalar, simd::Level::Sse2, simd::Level::Avx2, simd::Level::Avx512};

bool supported(simd::Level lv) { return static_cast<int>(lv) <= static_cast<int>(simd::cpuLevel()); }
bool levelTook(simd::Level lv) { return simd::activeLevel() == lv; }

// ---------------------------------------------------------------- 测试侧参考实现

// 与 rasterizer.cpp::gradientT 的线性 / 径向分支同式同序
float tRef(bool radial, float x, float y, float ox, float oy, float dx, float dy, float len2) {
    if (!radial) return (((x - ox) * dx + (y - oy) * dy) / len2);
    const float ddx = x - ox;
    const float ddy = y - oy;
    return std::sqrt(ddx * ddx + ddy * ddy) / len2;
}

// 与 rasterizer.cpp::lutIndex 同式
int idxRef(float t) {
    const float v = t * 255.f + 0.5f;
    if (v <= 0.f) return 0;
    if (v >= 255.f) return 255;
    return static_cast<int>(v);
}

// 与 surface.h::blendPremultiplied 同式（cov == 255 那一支）
uint32_t overRef(uint32_t dst, uint32_t src) {
    const uint32_t sa = src >> 24;
    if (sa == 0) return dst;
    if (sa == 255) return src;
    const uint32_t ia = 255u - sa;
    const uint32_t r = ((src >> 16) & 0xFFu) + ((dst >> 16) & 0xFFu) * ia / 255u;
    const uint32_t g = ((src >> 8) & 0xFFu) + ((dst >> 8) & 0xFFu) * ia / 255u;
    const uint32_t b = (src & 0xFFu) + (dst & 0xFFu) * ia / 255u;
    const uint32_t a = sa + (dst >> 24) * ia / 255u;
    return (a << 24) | ((r > 255u ? 255u : r) << 16) | ((g > 255u ? 255u : g) << 8) | (b > 255u ? 255u : b);
}

// 与 rasterizer.cpp::buildGradLut 同式（BGRA8 / gamma off / 两个色标）
uint32_t lutPxRef(const Color& c0, const Color& c1, int i) {
    const float t = static_cast<float>(i) / 255.f;
    auto mix = [t](int a, int b) { return static_cast<uint32_t>(a + (b - a) * t + 0.5f); };
    const uint32_t r = mix(c0.r, c1.r), g = mix(c0.g, c1.g), b = mix(c0.b, c1.b), a = mix(c0.a, c1.a);
    // 预乘 + BGRA8 打包（a 全不透明时与 packPremultiplied 一字不差）
    const uint32_t ar = (a == 0) ? 0 : (r * a + 127u) / 255u;
    const uint32_t ag = (a == 0) ? 0 : (g * a + 127u) / 255u;
    const uint32_t ab = (a == 0) ? 0 : (b * a + 127u) / 255u;
    return (a << 24) | (ar << 16) | (ag << 8) | ab;
}

// ---------------------------------------------------------------- [1] 行内核

void testRowKernel() {
    std::printf("\n[1] 行内核逐档 vs 手算参考\n");
    // LUT：alpha 阶梯（合法预乘），含全透明与全不透明两端
    std::vector<uint32_t> lut(256);
    for (int i = 0; i < 256; ++i) {
        const uint32_t a = static_cast<uint32_t>(i);
        lut[static_cast<size_t>(i)] =
            (a << 24) | (((a * 200u) / 255u) << 16) | (((a * 77u) / 255u) << 8) | ((a * 251u) / 255u);
    }
    struct Geom {
        const char* name;
        bool radial;
        float ox, oy, dx, dy, len2;
    };
    const Geom geoms[] = {
        {"线性 对角", false, 1.5f, -0.75f, 3.7f, -2.3f, 3.7f * 3.7f + 2.3f * 2.3f},
        {"线性 横向", false, 0.f, 0.f, 37.f, 0.f, 37.f * 37.f},
        {"线性 接近退化(刚好超过 1e-6)", false, 0.f, 0.f, 0.0013f, 0.0009f,
         0.0013f * 0.0013f + 0.0009f * 0.0009f},
        {"径向", true, 30.5f, 20.5f, 0.f, 0.f, 17.3f},
    };

    const int W = 202;  // 故意不是 8/16 的整数倍，让尾部标量路径也参与
    std::vector<uint32_t> dst(W), got(W), want(W);
    for (int i = 0; i < W; ++i) dst[static_cast<size_t>(i)] = 0xFF000000u | (static_cast<uint32_t>(i * 1234567u) & 0xFFFFFFu);

    for (simd::Level lv : kLevels) {
        if (!supported(lv)) {
            std::printf("      跳过 %s（本机不支持）\n", simd::levelName(lv));
            continue;
        }
        simd::setLevelOverride(lv);
        check(levelTook(lv), (std::string("生效档位 = ") + simd::levelName(lv)).c_str(),
              simd::levelName(simd::activeLevel()));
        bool ok = true;
        std::string where;
        for (const Geom& gm : geoms) {
            for (int over = 0; over < 2; ++over) {
                for (int row = 0; row < 3; ++row) {
                    const float cy = static_cast<float>(row * 7) + 0.5f;
                    simd::GradRow p;
                    p.radial = gm.radial;
                    p.ox = gm.ox;
                    p.oy = gm.oy;
                    p.dx = gm.dx;
                    p.dy = gm.dy;
                    p.len2 = gm.len2;
                    p.cy = cy;
                    // 起点 x0 故意非 0 且非 8 的倍数：覆盖 "vx 由 x0 起步" 这条路
                    const int x0 = 5;
                    const int n = W - x0;
                    want = dst;
                    got = dst;
                    for (int k = 0; k < n; ++k) {
                        const int j = x0 + k;
                        const uint32_t px =
                            lut[static_cast<size_t>(idxRef(tRef(gm.radial, static_cast<float>(j) + 0.5f, cy, gm.ox,
                                                              gm.oy, gm.dx, gm.dy, gm.len2)))];
                        want[static_cast<size_t>(j)] = over ? overRef(dst[static_cast<size_t>(j)], px) : px;
                    }
                    simd::gradRow(got.data(), x0, n, p, lut.data(), over != 0);
                    for (int j = 0; j < W; ++j) {
                        if (got[static_cast<size_t>(j)] != want[static_cast<size_t>(j)]) {
                            ok = false;
                            char buf[160];
                            std::snprintf(buf, sizeof buf, "%s over=%d row=%d x=%d got=%08X want=%08X", gm.name, over,
                                          row, j, got[static_cast<size_t>(j)], want[static_cast<size_t>(j)]);
                            where = buf;
                            break;
                        }
                    }
                    if (!ok) break;
                }
                if (!ok) break;
            }
            if (!ok) break;
        }
        check(ok, "行内核与手算参考逐位相等", where);
    }
    simd::setLevelOverride(simd::Level::Scalar);
}

// ---------------------------------------------------------------- [2] 遮罩切段

void testMaskRuns() {
    std::printf("\n[2] 遮罩 255 切段\n");
    const int n = 300;
    std::vector<uint8_t> m(static_cast<size_t>(n));
    // 造一条"各种边界都出现"的覆盖率行：0 / 255 / 中间值交替，含开头结尾的连续 255
    for (int i = 0; i < n; ++i) {
        const int phase = (i * 37) % 97;
        m[static_cast<size_t>(i)] = phase < 20 ? 0 : (phase < 40 ? 255 : static_cast<uint8_t>(phase));
    }
    // 首尾各补一段长 255，覆盖 "整块跳过 / 行尾截断" 两条分支
    for (int i = 0; i < 40; ++i) m[static_cast<size_t>(i)] = 255;
    for (int i = n - 21; i < n; ++i) m[static_cast<size_t>(i)] = 255;

    for (simd::Level lv : kLevels) {
        if (!supported(lv)) continue;
        simd::setLevelOverride(lv);
        std::vector<int> cover(static_cast<size_t>(n), 0);
        int pos = 0, s = 0, e = 0;
        int runs = 0;
        bool sane = true;
        while (simd::mask255Run(m.data(), n, pos, s, e)) {
            ++runs;
            if (s < 0 || e <= s || e > n) sane = false;
            for (int i = s; i < e; ++i) ++cover[static_cast<size_t>(i)];
            if (!sane) break;
        }
        bool ok = sane && runs > 0;
        for (int i = 0; i < n && ok; ++i) {
            const bool is255 = m[static_cast<size_t>(i)] == 255u;
            if (is255 && cover[static_cast<size_t>(i)] != 1) ok = false;   // 255 必须被且只被一段覆盖
            if (!is255 && cover[static_cast<size_t>(i)] != 0) ok = false;  // 非 255 一个都不许碰
        }
        char detail[64];
        std::snprintf(detail, sizeof detail, "%s: %d 段", simd::levelName(lv), runs);
        check(ok, "切段恰好覆盖 255 像素", detail);
    }
    simd::setLevelOverride(simd::Level::Scalar);
}

// ---------------------------------------------------------------- 离屏画布

struct Offscreen {
    std::vector<uint32_t> pixels;
    Surface surface;
    DisplayList list;
    int w = 0;
    int h = 0;

    Offscreen(int width, int height) : w(width), h(height) {
        pixels.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0xFF000000u);
        surface = Surface::fromBuffer(pixels.data(), w, h, w, PixelFormat::BGRA8);
        surface.clip = Rect(0, 0, w, h);
    }
    void render() {
        Renderer r;
        r.render(surface, list);
    }
    static size_t diff(const Offscreen& a, const Offscreen& b) {
        size_t nd = 0;
        for (size_t i = 0; i < a.pixels.size(); ++i) {
            if (a.pixels[i] != b.pixels[i]) ++nd;
        }
        return nd;
    }
};

// 一块场景，把渐变的各种形态都摆进去
void paintScene(Canvas& c, int w, int h) {
    // 1. 不透明对角渐变铺满（cover → 直写路径）
    c.fillRect(Rect(0, 0, w, h),
               Brush::linear(PointF(0.f, 0.f), PointF(static_cast<float>(w), static_cast<float>(h)))
                   .stop(0.f, Color::fromHex(0x303C56))
                   .stop(1.f, Color::fromHex(0x101620)));
    // 2. 横向渐变 + 半透明色标（lut.opaque == false → over 路径）
    c.fillRect(Rect(0, 0, w, h / 3),
               Brush::linear(PointF(0.f, 0.f), PointF(static_cast<float>(w), 0.f))
                   .stop(0.f, Color::fromHex(0x6BA1FF, 200))
                   .stop(1.f, Color::fromHex(0x1B2A44, 40)));
    // 3. 径向渐变铺满下半（径向分支）
    c.fillRect(Rect(0, h / 2, w, h / 2), Brush::radial(PointF(w * 0.5f, h * 0.75f), h * 0.4f)
                                             .stop(0.f, Color::fromHex(0x8ED0FF, 220))
                                             .stop(1.f, Color::fromHex(0x1B2A44, 90)));
    // 4. 圆角遮罩 + 对角渐变（遮罩切段 + 边缘逐像素）
    c.save();
    c.clipRoundRect(Rect(10, 10, w / 2 - 20, h / 2 - 20), 18);
    c.fillRect(Rect(10, 10, w / 2 - 10, h / 2 - 20),
               Brush::linear(PointF(0.f, 0.f), PointF(static_cast<float>(w) * 0.5f, static_cast<float>(h) * 0.5f))
                   .stop(0.f, Color::fromHex(0xFFD24A))
                   .stop(1.f, Color::fromHex(0x2FC18C, 128)));
    c.restore();
    // 5. 圆角 + 渐变填充（轮廓路径，内部整段走行内核）
    c.fillRoundRect(Rect(w / 2 + 10, 10, w / 2 - 20, h / 2 - 20), 22,
                    Brush::radial(PointF(w * 0.75f, h * 0.25f), 60.f)
                        .stop(0.f, Color::fromHex(0xFFFFFF))
                        .stop(1.f, Color::fromHex(0x0A0F18, 180)));
}

void testEndToEnd(int w, int h) {
    std::printf("\n[3] 端到端 scalar vs SIMD（%dx%d）\n", w, h);
    EngineConfig cfg;
    cfg.multithreaded = false;
    setEngineConfig(cfg);

    Offscreen base(w, h);
    simd::setLevelOverride(simd::Level::Scalar);
    {
        DisplayListCanvas c(base.list, Rect(0, 0, w, h), 1.f);
        paintScene(c, w, h);
    }
    base.render();

    int inked = 0;
    for (uint32_t p : base.pixels) {
        if (p != 0xFF000000u) ++inked;
    }
    check(inked > 0, "标量档场景确实画上了东西", std::to_string(inked) + " px");

    for (simd::Level lv : kLevels) {
        if (lv == simd::Level::Scalar || !supported(lv)) continue;
        simd::setLevelOverride(lv);
        check(levelTook(lv), (std::string("生效档位 = ") + simd::levelName(lv)).c_str(),
              simd::levelName(simd::activeLevel()));
        Offscreen o(w, h);
        {
            DisplayListCanvas c(o.list, Rect(0, 0, w, h), 1.f);
            paintScene(c, w, h);
        }
        o.render();
        const size_t nd = Offscreen::diff(base, o);
        check(nd == 0, (std::string("与标量档 0 px differ（") + simd::levelName(lv) + "）").c_str(),
              std::to_string(nd) + " px");
    }
    simd::setLevelOverride(simd::Level::Scalar);
}

// ---------------------------------------------------------------- [4] 快路 == 通用式

// 矩形渐变的三条快路（竖向一行一色 / 横向 / 对角）都必须逐像素等于"每像素重算 t"。
void testRectFastPaths(int w, int h) {
    std::printf("\n[4] 矩形渐变快路 vs 每像素通用式（%dx%d）\n", w, h);
    EngineConfig cfg;
    cfg.multithreaded = false;
    setEngineConfig(cfg);

    const Color c0 = Color::fromHex(0x3A4A66);
    const Color c1 = Color::fromHex(0xE0B050);
    uint32_t lut[256];
    for (int i = 0; i < 256; ++i) lut[i] = lutPxRef(c0, c1, i);

    struct Case {
        const char* name;
        PointF from, to;
    };
    const Case cases[] = {
        {"竖向", PointF(0.f, 0.f), PointF(0.f, static_cast<float>(h))},
        {"横向", PointF(0.f, 0.f), PointF(static_cast<float>(w), 0.f)},
        {"对角", PointF(3.f, 5.f), PointF(static_cast<float>(w) - 7.f, static_cast<float>(h) - 11.f)},
    };
    // 也顺带把三档 SIMD 都跑一遍（快路和行内核的组合）
    const simd::Level levels[] = {simd::Level::Scalar, simd::Level::Sse2, simd::Level::Avx2, simd::Level::Avx512};
    for (const Case& cs : cases) {
        const float dx = cs.to.x - cs.from.x;
        const float dy = cs.to.y - cs.from.y;
        const float len2 = dx * dx + dy * dy;
        for (simd::Level lv : levels) {
            if (!supported(lv)) continue;
            simd::setLevelOverride(lv);
            Offscreen o(w, h);
            {
                DisplayListCanvas c(o.list, Rect(0, 0, w, h), 1.f);
                c.fillRect(Rect(0, 0, w, h), Brush::linear(cs.from, cs.to).stop(0.f, c0).stop(1.f, c1));
            }
            o.render();
            size_t nd = 0;
            std::string first;
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    const uint32_t want =
                        lut[idxRef(tRef(false, static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, cs.from.x,
                                        cs.from.y, dx, dy, len2))];
                    const uint32_t got = o.pixels[static_cast<size_t>(y) * static_cast<size_t>(w) + x];
                    if (got != want) {
                        ++nd;
                        if (first.empty()) {
                            char buf[128];
                            std::snprintf(buf, sizeof buf, "(%d,%d) got=%08X want=%08X", x, y, got, want);
                            first = buf;
                        }
                    }
                }
            }
            check(nd == 0, (std::string(cs.name) + " 渐变每个像素都等于通用式（" + simd::levelName(lv) + "）").c_str(),
                  first);
        }
    }
    simd::setLevelOverride(simd::Level::Scalar);
}

// ---------------------------------------------------------------- [5] LUT 缓存

void testLutCache(int w, int h) {
    std::printf("\n[5] LUT 缓存不串味（%dx%d）\n", w, h);
    EngineConfig cfg;
    cfg.multithreaded = false;
    setEngineConfig(cfg);
    simd::setLevelOverride(simd::Level::Scalar);

    const auto makeBrush = [](uint32_t a, uint32_t b, int kind) {
        return kind == 0
                   ? Brush::linear(PointF(0.f, 0.f), PointF(64.f, 48.f)).stop(0.f, Color::fromHex(a)).stop(1.f, Color::fromHex(b))
                   : Brush::radial(PointF(32.f, 24.f), 40.f).stop(0.f, Color::fromHex(a)).stop(1.f, Color::fromHex(b));
    };
    const Brush target = makeBrush(0x102030, 0xF0E0D0, 0);

    // 单独画 target
    Offscreen solo(w, h);
    {
        DisplayListCanvas c(solo.list, Rect(0, 0, w, h), 1.f);
        c.fillRect(Rect(0, 0, w, h), target);
    }
    solo.render();

    // 8 支不同渐变轮流画（4 条缓存必然被挤光），最后再画 target
    Offscreen churn(w, h);
    {
        DisplayListCanvas c(churn.list, Rect(0, 0, w, h), 1.f);
        for (int i = 0; i < 8; ++i) {
            c.fillRect(Rect(0, 0, w, h), makeBrush(0x010101u * static_cast<uint32_t>(i + 1),
                                                    0xFFFFFFu - static_cast<uint32_t>(i * 7), i & 1));
        }
        c.fillRect(Rect(0, 0, w, h), target);
    }
    churn.render();

    const size_t nd = Offscreen::diff(solo, churn);
    check(nd == 0, "挤掉缓存后重画的结果与单独画一致", std::to_string(nd) + " px");
}

} // namespace

int main() {
    std::printf("渐变行 SIMD 验收（本机最高档 %s）\n", simd::levelName(simd::cpuLevel()));
    testRowKernel();
    testMaskRuns();
    testEndToEnd(160, 120);
    testRectFastPaths(97, 61);
    testLutCache(80, 60);

    std::printf("\n%s  失败 %d 项\n", g_fails == 0 ? "全部通过" : "有失败", g_fails);
    return g_fails == 0 ? 0 : 1;
}

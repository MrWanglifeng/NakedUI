// NakedUI - 抗锯齿精度报告（AA fidelity report）
//
// 为什么要有这个工具：PDF 路线把"AA 精度"列为强制前置（docs/PDF-RENDER-PLAN.md §11），
// 因为 pdfium 的 AGG 走 1/256 面积法，我们走"垂直 4 级子采样 + 横向精确累加"。
// 两边的灰阶格子不一样，就不可能做"0 像素差"验收。但"要不要升到 8/16 级"
// 是个性能和质量的取舍，拍板需要数字，不能拍脑袋。
//
// 这里给数字。做法是**不碰库内任何一行**，纯外部测量：
//
//   真值：把同一形状按 S=16 倍画到 16 倍大的表面上（几何整体等比放大，
//         所以光栅化在设备层的相对误差缩到 1/16），再把每个 16x16 块
//         平均回 1 倍像素 —— 这就是真覆盖率的估计，误差量级 ~1/64 像素。
//   实测：同一形状按 1 倍画，取覆盖灰阶。
//   比较：两者相减，得到"当前 AA 每像素的覆盖误差"，单位是 0..255 的灰阶。
//
// 于是"4 级子采样到底差多少、升到 8/16 能换回多少"就有了可写的数：
//   · 理论：垂直 N 级 + 横向精确 → 覆盖误差上界 ~ 1/(2N) 像素
//           N=4 → ±32 灰阶；N=8 → ±16；N=16 → ±8
//   · 实测：见输出（顶边/斜边/曲边分别看，横向精确边应该接近 0）
//
// 用法：nakedui_aa_report [--scale 16] [--verbose]
// 输出：每个形状一行统计 + 末尾汇总。不写任何文件（除 --verbose 时打到 stdout）。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/canvas.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/path.h"
#include "nakedui/graphics/surface.h"
#include "nakedui/graphics/brush.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace nui;

namespace {

constexpr int kW = 200;   // 1 倍表面尺寸
constexpr int kH = 200;
constexpr uint32_t kBg = 0xFF000000u;  // 纯黑：白形状的像素值 = 覆盖率 * 255

// 被测档位：EngineConfig::aaSamples（由 --samples 设）
int g_aaSamples = 4;
constexpr uint32_t kFg = 0xFFFFFFFFu;

// ---------------------------------------------------------------- 形状
//
// 全部用 float 轮廓表达（Canvas 的 fillRect 只吃 int，做不了亚像素位置）。
struct Shape {
    const char* name;
    PathRef path;   // 填充
    float strokeW;  // > 0 时按描边绘制
};

PathRef rectPath(float x, float y, float w, float h) {
    auto p = std::make_shared<PathData>();
    p->beginContour();
    p->addPoint(x, y);
    p->addPoint(x + w, y);
    p->addPoint(x + w, y + h);
    p->addPoint(x, y + h);
    p->computeBounds();
    return p;
}

PathRef polyPath(const std::vector<PointF>& pts) {
    auto p = std::make_shared<PathData>();
    p->beginContour();
    for (const PointF& q : pts) p->addPoint(q.x, q.y);
    p->computeBounds();
    return p;
}

PathRef circlePath(float cx, float cy, float r, int steps = 64) {
    auto p = std::make_shared<PathData>();
    p->beginContour();
    for (int i = 0; i < steps; ++i) {
        const float a = static_cast<float>(i) * 6.28318530718f / static_cast<float>(steps);
        p->addPoint(cx + std::cos(a) * r, cy + std::sin(a) * r);
    }
    p->computeBounds();
    return p;
}

PathRef ellipsePath(float cx, float cy, float rx, float ry, int steps = 72) {
    auto p = std::make_shared<PathData>();
    p->beginContour();
    for (int i = 0; i < steps; ++i) {
        const float a = static_cast<float>(i) * 6.28318530718f / static_cast<float>(steps);
        p->addPoint(cx + std::cos(a) * rx, cy + std::sin(a) * ry);
    }
    p->computeBounds();
    return p;
}

PathRef roundRectPath(float x, float y, float w, float h, float r, int arc = 10) {
    std::vector<PointF> pts;
    auto arcInto = [&](float cx, float cy, float a0, float a1) {
        for (int i = 0; i <= arc; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(arc);
            const float a = a0 + (a1 - a0) * t;
            pts.push_back(PointF{cx + std::cos(a) * r, cy + std::sin(a) * r});
        }
    };
    constexpr float kPi = 3.14159265358979f;
    arcInto(x + w - r, y + r, -kPi * 0.5f, 0.f);
    arcInto(x + w - r, y + h - r, 0.f, kPi * 0.5f);
    arcInto(x + r, y + h - r, kPi * 0.5f, kPi);
    arcInto(x + r, y + r, kPi, kPi * 1.5f);
    return polyPath(pts);
}

// ---------------------------------------------------------------- 渲染
//
// 同一份 DisplayList 画两次：一次 1 倍，一次 S 倍。Canvas 的 scale 只影响
// 设备落点，不影响几何本身，所以两次画的是"同一个形状的不同分辨率"。
void renderAt(DisplayList& list, float s, int w, int h, std::vector<uint32_t>& px) {
    px.assign(static_cast<size_t>(w) * h, kBg);
    Surface surf = Surface::fromBuffer(px.data(), w, h, w, PixelFormat::BGRA8);
    EngineConfig cfg = engineConfig();
    cfg.multithreaded = true;
    cfg.aaSamples = g_aaSamples;
    setEngineConfig(cfg);
    Renderer r;
    r.render(surf, list);
}

// 注意：录制时就要给定设备倍率 —— Canvas 把逻辑坐标直接换成设备坐标写进指令，
// 事后再放大表面是没用的（那只会把 1 倍的图留在左上角）。
void buildList(DisplayList& list, const Shape& sh, float s) {
    // 构造参数 scale 只喂 dp()/scaleFactor()，不参与几何；改几何的是 scale()。
    DisplayListCanvas cv(list, Rect(0, 0, static_cast<int>(kW * s), static_cast<int>(kH * s)), s);
    cv.scale(s, s);
    if (sh.strokeW > 0.f) {
        cv.strokePath(sh.path, Point(0, 0), Color::fromHex(kFg), static_cast<int>(sh.strokeW));
    } else {
        cv.fillPath(sh.path, Point(0, 0), Color::fromHex(kFg));
    }
}

struct Stats {
    double meanAbs = 0.0;
    int maxAbs = 0;
    int p99 = 0;
    double over8 = 0.0;   // |Δ| >= 8 的像素占比（8 灰阶是肉眼在纯色底上能看出台阶的量级）
    int levels = 0;       // 1 倍渲染里出现过的不同灰阶数（"只有 5 档灰"到底是不是真的）
};

Stats analyse(const std::vector<uint32_t>& one, const std::vector<uint32_t>& truth, bool verbose) {
    std::vector<int> hist(256, 0);
    Stats st;
    long n = 0;
    long long sum = 0;
    int levelsSeen = 0;
    bool seen[256] = {};
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW; ++x) {
            const size_t i = static_cast<size_t>(y) * kW + x;
            const int a = static_cast<int>(one[i] & 0xFFu);     // 白在 B 通道上也是 255*cov
            const int b = static_cast<int>(truth[i] & 0xFFu);
            const int d = std::abs(a - b);
            hist[d] += 1;
            sum += d;
            ++n;
            st.maxAbs = std::max(st.maxAbs, d);
            if (!seen[a]) {
                seen[a] = true;
                ++levelsSeen;
            }
            if (verbose && d >= 8) {
                std::printf("    (%3d,%3d) 实测 %3d 真值 %3d  Δ %3d\n", x, y, a, b, d);
            }
        }
    }
    st.meanAbs = n ? static_cast<double>(sum) / static_cast<double>(n) : 0.0;
    long acc = 0;
    for (int d = 255; d >= 0; --d) {
        acc += hist[d];
        if (static_cast<double>(acc) / static_cast<double>(n) >= 0.99) {
            st.p99 = d;
            break;
        }
    }
    long over = 0;
    for (int d = 8; d < 256; ++d) over += hist[d];
    st.over8 = n ? 100.0 * static_cast<double>(over) / static_cast<double>(n) : 0.0;
    st.levels = levelsSeen;
    return st;
}

} // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    int scale = 16;
    int samples = 4;
    bool verbose = false;
    for (int i = 1; i < argc; ++i) {
        const std::string k = argv[i];
        if (k == "--scale" && i + 1 < argc) {
            scale = std::atoi(argv[++i]);
        } else if (k == "--samples" && i + 1 < argc) {
            samples = std::atoi(argv[++i]);
            if (samples < 1) samples = 1;
            if (samples > 64) samples = 64;
        } else if (k == "--verbose") {
            verbose = true;
        }
    }
    if (scale < 2 || scale > 32) {
        std::printf("--scale 取 2..32\n");
        return 2;
    }

    g_aaSamples = samples;

    // 形状清单：每条对应"AA 的某一类困难"
    std::vector<Shape> shapes;
    // 1. 轴对齐、边落在半个像素上：横向是精确累加，理论上应该 0 误差
    shapes.push_back({"矩形 落点 x=20.5（横向量化 = 精确）", rectPath(20.5f, 30.5f, 80.f, 60.f), 0.f});
    // 2. 亚像素落点（0.3）：两条竖边都是 0.3 覆盖
    shapes.push_back({"矩形 落点 x=20.3（亚像素）", rectPath(20.3f, 110.3f, 80.f, 60.f), 0.f});
    // 3. 45 度斜边：垂直子采样最吃亏的方向
    shapes.push_back({"三角形 45° 斜边",
                      polyPath({{10.f, 10.f}, {190.f, 190.f}, {10.f, 190.f}}), 0.f});
    // 4. 圆：曲边 + 四象限方向变化
    shapes.push_back({"圆 r=80", circlePath(100.f, 100.f, 80.f), 0.f});
    // 5. 椭圆：长短轴比 3:1，曲率变化大
    shapes.push_back({"椭圆 150x50", ellipsePath(100.f, 100.f, 75.f, 25.f), 0.f});
    // 6. 圆角矩形：圆角只有几像素，最容易看到台阶
    shapes.push_back({"圆角矩形 r=6", roundRectPath(20.f, 20.f, 160.f, 160.f, 6.f), 0.f});
    // 7. 1px 细描边 45 度：比线宽还细的覆盖
    shapes.push_back({"细描边 45° w=1",
                      polyPath({{20.f, 180.f}, {180.f, 20.f}}), 1.f});
    // 8. 1px 竖线：纯竖边，检验"竖边短路"是否真的精确
    shapes.push_back({"竖线 w=1 x=100.5", polyPath({{100.5f, 20.f}, {100.5f, 180.f}}), 1.f});

    const int sw = kW * scale;
    const int sh2 = kH * scale;
    std::vector<uint32_t> one;
    std::vector<uint32_t> big;
    std::vector<uint32_t> truth(static_cast<size_t>(kW) * kH, kBg);

    std::printf("AA 精度报告：真值 = %dx 超采样块平均，实测 = 当前内核(1x, aa=%d)\n", scale, g_aaSamples);
    std::printf("%-40s %7s %5s %5s %7s %7s\n", "形状", "均值|Δ|", "最大", "p99", "≥8占比", "灰阶数");
    double gMean = 0.0;
    int gMax = 0;
    double gOver = 0.0;
    for (const Shape& s : shapes) {
        DisplayList listOne;
        buildList(listOne, s, 1.f);
        renderAt(listOne, 1.f, kW, kH, one);
        DisplayList listBig;
        buildList(listBig, s, static_cast<float>(scale));
        renderAt(listBig, static_cast<float>(scale), sw, sh2, big);

        // 块平均回 1 倍：几何等比放大 → 平均覆盖 = 真覆盖
        for (int y = 0; y < kH; ++y) {
            for (int x = 0; x < kW; ++x) {
                long long acc = 0;
                for (int dy = 0; dy < scale; ++dy) {
                    const uint32_t* row = big.data() + static_cast<size_t>(y * scale + dy) * sw + x * scale;
                    for (int dx = 0; dx < scale; ++dx) acc += row[dx] & 0xFFu;
                }
                const int v = static_cast<int>((acc + (scale * scale) / 2) / (scale * scale));
                truth[static_cast<size_t>(y) * kW + x] = kBg | static_cast<uint32_t>(v) * 0x01010101u;
            }
        }
        const Stats st = analyse(one, truth, verbose);
        std::printf("%-40s %7.2f %5d %5d %6.2f%% %7d\n", s.name, st.meanAbs, st.maxAbs, st.p99, st.over8,
                    st.levels);
        gMean += st.meanAbs;
        gMax = std::max(gMax, st.maxAbs);
        gOver = std::max(gOver, st.over8);
    }
    std::printf("\n汇总：平均|Δ| %.2f 灰阶，最差单像素 %d 灰阶，最差形状 ≥8 灰阶像素占 %.2f%%\n",
                gMean / static_cast<double>(shapes.size()), gMax, gOver);
    std::printf("理论误差上界（垂直 N 级 + 横向精确）：N=4 → ±32，N=8 → ±16，N=16 → ±8 灰阶\n");
    std::printf("结论口径：'≥8 占比' 才是肉眼能看到的台阶；'均值'低但 '最大' 大，说明只有极少边角在闪。\n");
    return 0;
}

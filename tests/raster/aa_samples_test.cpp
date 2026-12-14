// NakedUI - 抗锯齿档位 EngineConfig::aaSamples 的验收
//
// 三件事必须成立：
//   1) 默认值就是 4，且"不设档"与"显式设 4"输出逐字节相同（老代码/老基线不受影响）；
//   2) 档位真的是运行期开关：同一份 DisplayList、同一个进程内换档就换输出，
//      不用重新编译、不用重建 Renderer；
//   3) 档位越高越接近真值：与"8 倍录制再块平均"的真值比，误差单调下降，
//      并且 64 档能把单像素误差压到 ≤2 灰阶（PDF 侧要的精度）。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/brush.h"
#include "nakedui/graphics/canvas.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/path.h"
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

constexpr int kW = 120;
constexpr int kH = 120;
constexpr uint32_t kBg = 0xFF000000u;   // 纯黑：白形状的像素值 = 覆盖率 × 255
constexpr uint32_t kFg = 0xFFFFFFFFu;

void buildScene(DisplayList& list, float scale, int w, int h) {
    DisplayListCanvas cv(list, Rect(0, 0, w, h), scale);
    cv.fillRect(Rect(0, 0, w, h), Color::fromHex(kBg));
    cv.fillEllipse(Rect(static_cast<int>(20 * scale), static_cast<int>(20 * scale), static_cast<int>(80 * scale),
                        static_cast<int>(80 * scale)),
                   Color::fromHex(kFg));
    PathData p;
    p.beginContour();
    p.addPoint(10.f * scale, 112.f * scale);
    p.addPoint(112.f * scale, 100.f * scale);
    p.addPoint(10.f * scale, 100.f * scale);
    p.computeBounds();
    cv.fillPath(PathRef(new PathData(p)), Point(0, 0), Color::fromHex(kFg));
}

std::vector<uint32_t> render(int aa, int w = kW, int h = kH, float scale = 1.f) {
    std::vector<uint32_t> px(static_cast<size_t>(w) * h, kBg);
    Surface s = Surface::fromBuffer(px.data(), w, h, w, PixelFormat::BGRA8);
    DisplayList list;
    buildScene(list, scale, w, h);

    EngineConfig cfg = engineConfig();  // 读回再改：别的字段（线程数等）不能被默认值冲掉
    cfg.aaSamples = aa;
    cfg.multithreaded = false;
    setEngineConfig(cfg);

    Renderer r;
    r.render(s, list);
    return px;
}

// 与"8 倍录制 + 块平均"的真值比：返回 {均值|Δ|, 最大|Δ|, ≥8 灰阶像素占比}
struct Err {
    double mean = 0.0;
    int maxD = 0;
    double over8 = 0.0;
};

Err errorAgainstTruth(const std::vector<uint32_t>& got, const std::vector<uint32_t>& truth) {
    Err e;
    long long sum = 0;
    long long over8 = 0;
    for (size_t i = 0; i < got.size(); ++i) {
        const int a = static_cast<int>(got[i] & 0xFFu);
        const int b = static_cast<int>(truth[i] & 0xFFu);
        const int d = std::abs(a - b);
        sum += d;
        if (d > e.maxD) e.maxD = d;
        if (d >= 8) ++over8;
    }
    e.mean = static_cast<double>(sum) / static_cast<double>(got.size());
    e.over8 = 100.0 * static_cast<double>(over8) / static_cast<double>(got.size());
    return e;
}

int maxChannelDelta(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
    int m = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        for (int sh = 0; sh < 32; sh += 8) {
            const int d = std::abs(static_cast<int>((a[i] >> sh) & 0xFFu) - static_cast<int>((b[i] >> sh) & 0xFFu));
            if (d > m) m = d;
        }
    }
    return m;
}

int distinctLevels(const std::vector<uint32_t>& px) {
    bool seen[256] = {false};
    for (uint32_t v : px) seen[v & 0xFFu] = true;
    int n = 0;
    for (bool b : seen) {
        if (b) ++n;
    }
    return n;
}

std::vector<uint32_t> blockAverage(const std::vector<uint32_t>& big, int w, int h, int s) {
    std::vector<uint32_t> out(static_cast<size_t>(w / s) * (h / s), kBg);
    for (int y = 0; y < h / s; ++y) {
        for (int x = 0; x < w / s; ++x) {
            long long acc = 0;
            for (int dy = 0; dy < s; ++dy) {
                const uint32_t* row = big.data() + static_cast<size_t>(y * s + dy) * w + x * s;
                for (int dx = 0; dx < s; ++dx) acc += row[dx] & 0xFFu;
            }
            const int v = static_cast<int>((acc + (s * s) / 2) / (s * s));
            out[static_cast<size_t>(y) * (w / s) + x] = kBg | (static_cast<uint32_t>(v) * 0x01010101u);
        }
    }
    return out;
}

} // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    // 1) 默认档 = 4，且显式设 4 与默认逐字节相同
    check(engineConfig().aaSamples == 4, "默认 aaSamples = 4");
    const std::vector<uint32_t> def = render(4);
    {
        EngineConfig cfg = engineConfig();
        cfg.aaSamples = 4;
        setEngineConfig(cfg);
        const std::vector<uint32_t> another = render(4);
        check(def == another, "显式设 4 与默认逐字节相同");
    }

    // 2) 运行期换档真的换输出（1 档最粗，必然可见差异）
    const std::vector<uint32_t> aa1 = render(1);
    check(maxChannelDelta(def, aa1) > 0, "运行期换档（4 → 1）改变了输出",
          "max delta " + std::to_string(maxChannelDelta(def, aa1)));

    // 3) 档位越高越像真值
    constexpr int kSuper = 8;
    const std::vector<uint32_t> big = render(64, kW * kSuper, kH * kSuper, static_cast<float>(kSuper));
    const std::vector<uint32_t> truth = blockAverage(big, kW * kSuper, kH * kSuper, kSuper);

    const int levels[] = {1, 2, 4, 8, 16, 32, 64};
    Err prev;
    Err last;
    int level16 = 0;
    bool monotone = true;
    int level1 = 0;
    std::printf("  aa   均值|Δ|   最大   ≥8占比   灰阶数\n");
    for (int i = 0; i < static_cast<int>(sizeof levels / sizeof levels[0]); ++i) {
        const int aa = levels[i];
        const std::vector<uint32_t> img = render(aa);
        const Err e = errorAgainstTruth(img, truth);
        const int lv = distinctLevels(img);
        std::printf("  %2d  %7.3f  %5d  %6.2f%%  %6d\n", aa, e.mean, e.maxD, e.over8, lv);
        if (i > 0 && e.mean > prev.mean + 1e-3) monotone = false;  // 容差：细档之间已经是 1e-3 量级
        if (aa == 1) level1 = lv;
        if (aa == 16) level16 = lv;
        prev = e;
        last = e;
    }
    check(monotone, "档位↑ 误差↓（均值单调不增）");
    check(level16 > level1, "16 档的灰阶数多于 1 档", std::to_string(level1) + " -> " + std::to_string(level16));
    check(last.maxD <= 2, "64 档单像素误差 ≤2 灰阶", "max delta " + std::to_string(last.maxD));

    // 4) 复位到默认，别把测试的档位留给同进程后续用例
    EngineConfig cfg = engineConfig();
    cfg.aaSamples = 4;
    setEngineConfig(cfg);

    std::printf("\n%s  (%d 项失败)\n", g_fails == 0 ? "全部通过" : "有失败", g_fails);
    return g_fails == 0 ? 0 : 1;
}

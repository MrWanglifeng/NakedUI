// NakedUI - I3 重采样分带并行验收
//
// 分带并行的唯一正确性要求：**结果必须与单线程逐位相同**。
// resample 是"每个目标像素独立算、只写自己的目标行"，所以按行分带天然可并行；
// 但真出过事的地方都在边界：band 首尾行、被裁剪的目标矩形（area.top() != dstIn.y）、
// 抽头越界 clamp 落到邻居 band 的源行上。这里把这些都钉住。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/image.h"
#include "raster/resample.h"

#include <chrono>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const char* what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what, detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

ImageRef makeNoise(int w, int h, uint32_t seed) {
    auto img = std::make_shared<ImageData>();
    img->width = w;
    img->height = h;
    img->pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
    uint32_t s = seed;
    for (auto& p : img->pixels) {
        s = s * 1664525u + 1013904223u;
        const uint32_t r = (s >> 24) & 0xFFu;
        const uint32_t g = (s >> 16) & 0xFFu;
        const uint32_t b = (s >> 8) & 0xFFu;
        const uint32_t a = 200u + ((s >> 3) & 0x37u);  // 也带半透明，覆盖 a8/cov 分支
        p = (a << 24) | ((r * a / 255u) << 16) | ((g * a / 255u) << 8) | (b * a / 255u);
    }
    return img;
}

// dstIn 可以越界（负偏移 / 超出画布），用来覆盖"area != dstIn"的裁剪分支
std::vector<uint32_t> run(const ImageRef& img, int sw, int sh, const Rect& dstIn, ImageQuality q, bool par,
                          double* ms = nullptr) {
    std::vector<uint32_t> buf(static_cast<size_t>(sw) * static_cast<size_t>(sh), 0x11223344u);
    Surface dst = Surface::fromBuffer(buf.data(), sw, sh, sw, PixelFormat::BGRA8);
    dst.clip = Rect(0, 0, sw, sh);
    const auto t0 = std::chrono::steady_clock::now();
    resampleImage(dst, *img, Rect(0, 0, img->width, img->height), dstIn, 0.75f, nullptr, q, false, true, par);
    const auto t1 = std::chrono::steady_clock::now();
    if (ms) *ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    return buf;
}

size_t countDiff(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
    size_t n = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i] != b[i]) ++n;
    }
    return n;
}

void testParallelEqualsSerial() {
    std::printf("\n[1] 分带并行与单线程逐位相同\n");
    const ImageRef img = makeNoise(512, 512, 5);
    struct Case {
        const char* name;
        Rect dstIn;
        ImageQuality q;
    };
    const Case cases[] = {
        {"512→128 Lanczos3 全图", Rect(0, 0, 128, 128), ImageQuality::Lanczos3},
        {"512→128 CatmullRom", Rect(0, 0, 128, 128), ImageQuality::CatmullRom},
        {"512→300 Box 非整数比", Rect(0, 0, 300, 300), ImageQuality::Box},
        {"512→160 左上越界(-40,-40)", Rect(-40, -40, 160, 160), ImageQuality::Lanczos3},
        {"512→160 右下越界", Rect(400, 400, 160, 160), ImageQuality::Lanczos3},
    };
    for (const Case& c : cases) {
        const auto a = run(img, 200, 200, c.dstIn, c.q, false);
        const auto b = run(img, 200, 200, c.dstIn, c.q, true);
        const size_t d = countDiff(a, b);
        check(d == 0, c.name, std::to_string(d) + " px differ");
    }
}

void testStableAcrossRuns() {
    std::printf("\n[2] 多次并行结果稳定（无数据竞争残留）\n");
    const ImageRef img = makeNoise(400, 400, 9);
    const auto base = run(img, 100, 100, Rect(0, 0, 100, 100), ImageQuality::Lanczos3, false);
    bool same = true;
    for (int i = 0; i < 6; ++i) {
        const auto again = run(img, 100, 100, Rect(0, 0, 100, 100), ImageQuality::Lanczos3, true);
        if (countDiff(base, again) != 0) same = false;
    }
    check(same, "6 次并行结果与串行基线一致");
}

void testSmallTargetsStaySerial() {
    std::printf("\n[3] 目标行数太少时退回单线程（调度开销不值得）\n");
    const ImageRef img = makeNoise(128, 128, 13);
    // 20 行 < 32 行阈值 → 走单线程，结果仍必须与基线一致
    const auto a = run(img, 60, 60, Rect(0, 0, 16, 20), ImageQuality::Lanczos3, false);
    const auto b = run(img, 60, 60, Rect(0, 0, 16, 20), ImageQuality::Lanczos3, true);
    check(countDiff(a, b) == 0, "16×20 目标并行/串行一致");
}

void testSpeedup() {
    std::printf("\n[4] 大图缩小耗时（仅打印，不作门槛 —— 机器差异太大）\n");
    const ImageRef img = makeNoise(2048, 2048, 17);
    double msSerial = 0, msPar = 0;
    // 各自跑两次取第二次，避开首次建 mip 的一次性开销
    run(img, 256, 256, Rect(0, 0, 256, 256), ImageQuality::Lanczos3, false, &msSerial);
    run(img, 256, 256, Rect(0, 0, 256, 256), ImageQuality::Lanczos3, false, &msSerial);
    run(img, 256, 256, Rect(0, 0, 256, 256), ImageQuality::Lanczos3, true, &msPar);
    run(img, 256, 256, Rect(0, 0, 256, 256), ImageQuality::Lanczos3, true, &msPar);
    char tmp[128];
    std::snprintf(tmp, sizeof(tmp), "serial %.2f ms / parallel %.2f ms (%.1fx)", msSerial, msPar,
                  msPar > 0 ? msSerial / msPar : 0.0);
    std::printf("INFO 2048×2048 → 256×256 Lanczos3: %s\n", tmp);
    check(msPar > 0, "并行路径有产出");
}

} // namespace

int main() {
    EngineConfig cfg = engineConfig();
    cfg.gammaCorrectBlend = false;
    cfg.multithreaded = true;
    cfg.threadCount = 0;
    cfg.mipmapDownscale = true;
    setEngineConfig(cfg);

    testParallelEqualsSerial();
    testStableAcrossRuns();
    testSmallTargetsStaySerial();
    testSpeedup();

    std::printf("\n%s (%d 项失败)\n", g_fails == 0 ? "ALL PASS" : "FAILED", g_fails);
    return g_fails == 0 ? 0 : 1;
}

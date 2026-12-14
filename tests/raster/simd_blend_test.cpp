// NakedUI - SIMD 合成内核的逐位一致性验收
//
// 验收口径（docs/CANVAS-GAP.md §10 总纲③）：任何 SIMD 档位都必须与标量参考**逐位相等**，
// 不是"肉眼不可见"，是 max channel delta == 0。
//
// 三件事：
//   1. 穷举 (通道值 × 组 alpha)：每个通道值 0..255、alpha 0..255、源 alpha 四档，
//      覆盖 (x * 0x8081) >> 23 这个近似式的整个取值域；
//   2. 随机行：随机 src/dst，长度含非 8/16 整数倍的尾巴，验尾部标量路径；
//   3. 跨档位横比：scalar / sse2 / avx2 / avx512 四档结果两两相同（本机不支持的档位跳过）。
#include "raster/simd.h"

#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

using namespace nui;
using nui::simd::Level;

namespace {

int g_fails = 0;
int g_checked = 0;

void check(bool ok, const char* what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what, detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

// 与 renderer.cpp 里 scalePremul + overPremultiplied 完全相同的标量参考
inline uint32_t scalePremulRef(uint32_t px, uint32_t a) {
    const uint32_t al = ((px >> 24) & 0xFFu) * a / 255u;
    const uint32_t r = ((px >> 16) & 0xFFu) * a / 255u;
    const uint32_t g = ((px >> 8) & 0xFFu) * a / 255u;
    const uint32_t b = (px & 0xFFu) * a / 255u;
    return (al << 24) | (r << 16) | (g << 8) | b;
}

inline uint32_t overRef(uint32_t dst, uint32_t src) {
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

uint32_t refComposite(uint32_t dst, uint32_t src, uint32_t a) {
    const uint32_t sp = scalePremulRef(src, a);
    if ((sp >> 24) == 0) return dst;
    return overRef(dst, sp);
}

const Level kLevels[] = {Level::Scalar, Level::Sse2, Level::Avx2, Level::Avx512};

bool supported(Level lv) { return static_cast<int>(lv) <= static_cast<int>(simd::cpuLevel()); }

// 请求的档位必须真的生效：自检失败会悄悄退回标量，那样"逐位一致"其实比的是标量对标量，
// 一行 SIMD 都没跑到（SSE2 内核写错过一次，就是靠这条才发现的）。
bool levelTook(Level lv) { return simd::activeLevel() == lv; }

void testExhaustive() {
    std::printf("\n[1] 穷举 通道值 x 组 alpha x 源 alpha 档位\n");
    std::vector<uint32_t> dst(256), src(256);
    const uint32_t kSrcAlpha[] = {0u, 1u, 3u, 127u, 128u, 254u, 255u};
    int cmp = 0;
    for (Level lv : kLevels) {
        if (!supported(lv)) {
            std::printf("      跳过 %s（本机不支持）\n", simd::levelName(lv));
            continue;
        }
        simd::setLevelOverride(lv);
        check(levelTook(lv), (std::string("生效档位 = ") + simd::levelName(lv)).c_str(),
              simd::levelName(simd::activeLevel()));
        bool ok = true;
        std::string where;
        for (uint32_t a = 1; a <= 255 && ok; ++a) {
            for (int c = 0; c < 256 && ok; ++c) {
                for (uint32_t sa : kSrcAlpha) {
                    for (int i = 0; i < 256; ++i) {
                        // dst 也走遍所有通道值（用 i 的位模式反着填，保证 r/g/b/a 都被覆盖）
                        dst[static_cast<size_t>(i)] = (static_cast<uint32_t>(255 - i) << 24) |
                                                      (static_cast<uint32_t>(i) << 16) |
                                                      (static_cast<uint32_t>((i * 7) & 0xFF) << 8) |
                                                      static_cast<uint32_t>((i * 13) & 0xFF);
                        src[static_cast<size_t>(i)] = (sa << 24) | (static_cast<uint32_t>(c) << 16) |
                                                      (static_cast<uint32_t>(c) << 8) | static_cast<uint32_t>(c);
                    }
                    std::vector<uint32_t> got = dst;
                    simd::compositePremulRow(got.data(), src.data(), 256, a);
                    for (int i = 0; i < 256; ++i) {
                        const uint32_t want = refComposite(dst[static_cast<size_t>(i)], src[static_cast<size_t>(i)], a);
                        ++cmp;
                        if (got[static_cast<size_t>(i)] != want) {
                            ok = false;
                            char b[160];
                            std::snprintf(b, sizeof b, "a=%u c=%d sa=%u i=%d got=%08X want=%08X", a, c, sa, i,
                                          got[static_cast<size_t>(i)], want);
                            where = b;
                            break;
                        }
                    }
                    if (!ok) break;
                }
            }
        }
        check(ok, "穷举逐位一致", std::string(simd::levelName(lv)) + (ok ? "" : ("  " + where)));
        g_checked += cmp;
        cmp = 0;
    }
}

void testRandomRows() {
    std::printf("\n[2] 随机行 + 非整倍数尾巴\n");
    std::mt19937 rng(20261214);
    std::uniform_int_distribution<uint32_t> dv(0, 0xFFFFFFFFu);
    const int lens[] = {1, 3, 7, 8, 9, 15, 16, 17, 33, 255, 256, 1023};
    for (Level lv : kLevels) {
        if (!supported(lv)) continue;
        simd::setLevelOverride(lv);
        bool ok = true;
        for (int len : lens) {
            for (int rep = 0; rep < 40 && ok; ++rep) {
                std::vector<uint32_t> base(static_cast<size_t>(len));
                std::vector<uint32_t> src(static_cast<size_t>(len));
                for (int i = 0; i < len; ++i) {
                    base[static_cast<size_t>(i)] = dv(rng);
                    src[static_cast<size_t>(i)] = dv(rng);
                }
                const uint32_t a = 1 + dv(rng) % 255u;
                std::vector<uint32_t> got = base;
                simd::compositePremulRow(got.data(), src.data(), len, a);
                for (int i = 0; i < len; ++i) {
                    const uint32_t want = refComposite(base[static_cast<size_t>(i)], src[static_cast<size_t>(i)], a);
                    if (got[static_cast<size_t>(i)] != want) {
                        ok = false;
                        char b[160];
                        std::snprintf(b, sizeof b, "len=%d a=%u i=%d got=%08X want=%08X", len, a, i,
                                      got[static_cast<size_t>(i)], want);
                        check(false, "随机行逐位一致", std::string(simd::levelName(lv)) + "  " + b);
                        break;
                    }
                    ++g_checked;
                }
            }
        }
        if (ok) check(true, "随机行逐位一致", simd::levelName(lv));
    }
}

void testFullyTransparentSrc() {
    std::printf("\n[3] 全透明源不碰目标（含 SIMD 的整块跳过分支）\n");
    for (Level lv : kLevels) {
        if (!supported(lv)) continue;
        simd::setLevelOverride(lv);
        std::vector<uint32_t> dst(64), got(64), src(64, 0u);
        for (int i = 0; i < 64; ++i) dst[static_cast<size_t>(i)] = 0xFF000000u | static_cast<uint32_t>(i * 4);
        got = dst;
        simd::compositePremulRow(got.data(), src.data(), 64, 128);
        check(std::memcmp(got.data(), dst.data(), 64 * sizeof(uint32_t)) == 0, "目标未被改写",
              simd::levelName(lv));
    }
}

void testOpaqueSrcShortcut() {
    std::printf("\n[4] 不透明源 = 直接覆盖（over 的 sa==255 快分支）\n");
    for (Level lv : kLevels) {
        if (!supported(lv)) continue;
        simd::setLevelOverride(lv);
        std::vector<uint32_t> dst(32, 0xFF00FF00u), src(32), got;
        for (int i = 0; i < 32; ++i) src[static_cast<size_t>(i)] = 0xFF000000u | static_cast<uint32_t>(i);
        got = dst;
        simd::compositePremulRow(got.data(), src.data(), 32, 255);
        bool ok = true;
        for (int i = 0; i < 32; ++i) ok = ok && got[static_cast<size_t>(i)] == src[static_cast<size_t>(i)];
        check(ok, "alpha=255 时目标等于源", simd::levelName(lv));
    }
}

// [5] 常量预乘色覆盖一行：dst = overPremultiplied(dst, srgb)
//     半透明填充（高亮底/蒙层/禁用态/组透明折叠）全走这里，必须与 surface.h 逐位一致。
void testFillRow() {
    std::printf("\n[5] 常量预乘色覆盖行 == overPremultiplied 参考\n");
    std::mt19937 rng(20261215);
    std::uniform_int_distribution<uint32_t> dv(0, 0xFFFFFFFFu);
    const int lens[] = {1, 3, 7, 8, 9, 15, 16, 17, 31, 32, 33, 255, 1023};

    struct Src { uint32_t srgb; const char* name; };
    const Src probes[] = {
        {0x80FF7F3Fu, "sa=128"}, {0x01FFFFFFu, "sa=1"}, {0xFE123456u, "sa=254"},
        {0xFFFFFFFFu, "sa=255 全不透明"}, {0x00000000u, "sa=0 全透明"},
        {0x00FFFFFFu, "sa=0 但通道非 0（非法预乘）"},
    };

    for (Level lv : kLevels) {
        if (!supported(lv)) continue;
        simd::setLevelOverride(lv);
        for (const Src& s : probes) {
            bool ok = true;
            std::string detail;
            for (int n : lens) {
                std::vector<uint32_t> init(static_cast<size_t>(n));
                for (auto& p : init) p = dv(rng);
                std::vector<uint32_t> got = init;
                simd::fillRowPremul(got.data(), n, s.srgb);
                for (int i = 0; i < n; ++i) {
                    const uint32_t want = overRef(init[static_cast<size_t>(i)], s.srgb);
                    ++g_checked;
                    if (got[static_cast<size_t>(i)] != want && ok) {
                        ok = false;
                        char b[128];
                        std::snprintf(b, sizeof b, "%s n=%d idx=%d got=%08X want=%08X", s.name, n, i,
                                      got[static_cast<size_t>(i)], want);
                        detail = b;
                    }
                }
            }
            check(ok, s.name, detail + (detail.empty() ? "" : "  ") + simd::levelName(lv));
        }
    }
}

void testLevelLadder() {
    std::printf("\n[6] 档位阶梯（请求的档必须真的生效）\n");
    for (Level lv : kLevels) {
        if (!supported(lv)) {
            std::printf("      跳过 %s（本机不支持）\n", simd::levelName(lv));
            continue;
        }
        simd::setLevelOverride(lv);
        check(simd::activeLevel() == lv, (std::string("active = ") + simd::levelName(lv)).c_str(),
              simd::levelName(simd::activeLevel()));
    }
    // 往高请求只能被硬件能力钳住，不能越过 cpuLevel()
    simd::setLevelOverride(Level::Avx512);
    check(static_cast<int>(simd::activeLevel()) <= static_cast<int>(simd::cpuLevel()),
          "请求超过硬件上限时不动声色地钳住", simd::levelName(simd::activeLevel()));
}

} // namespace

int main() {
    std::printf("CPU 最高档: %s\n", simd::levelName(simd::cpuLevel()));
    testExhaustive();
    testRandomRows();
    testFullyTransparentSrc();
    testOpaqueSrcShortcut();
    testFillRow();
    testLevelLadder();
    simd::setLevelOverride(Level::Avx512);
    std::printf("\n比较像素数: %d\n%s (%d 项失败)\n", g_checked, g_fails == 0 ? "ALL PASS" : "FAILED", g_fails);
    return g_fails == 0 ? 0 : 1;
}

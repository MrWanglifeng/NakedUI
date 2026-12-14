// NakedUI - simd::blendMaskRow 逐位验收
//
// 这条内核是所有"覆盖率 × 常量色"的公共底座（阴影软边、字形贴图、圆角遮罩填充），
// 一旦差 1 就是全屏差异，所以比对的密度要压实：
//   * 两个分支都要跑到（sa==255 的"先加后除" / sa<255 的"先除后加"）；
//   * 覆盖率 0/1/254/255 与 dst 四通道的极值交错出现；
//   * 行尾（n 不是 8/16 的整数倍）单独压 —— SIMD 剩下的尾巴必须逐像素标量补齐。
// 档位用 setLevelOverride 逐档跑，并用 activeLevel() 断言"真的在那一档"，
// 否则逐位全过也可能一行 SIMD 都没执行（踩过一次）。
#include "nakedui/graphics/surface.h"
#include "raster/simd.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const std::string& what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what.c_str(), detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

// 标量参考：直接就是 surface.h 里那个函数，内核的定义就是"和它一模一样"
void refRow(uint32_t* dst, const uint8_t* cov, int n, uint32_t srgb) {
    for (int i = 0; i < n; ++i) dst[i] = blendPremultiplied(dst[i], srgb, cov[i]);
}

uint32_t g_rng = 0x12345u;
uint32_t rnd() {
    g_rng = g_rng * 1664525u + 1013904223u;
    return g_rng >> 8;
}

// 一组"难看的"底色：极值、灰度、各种 alpha、非法预乘（通道 > alpha）
const uint32_t kDstSeed[24] = {
    0xFF000000u, 0xFFFFFFFFu, 0x00000000u, 0x01000000u, 0xFF010101u, 0x7F7F7F7Fu, 0x80FF0000u, 0x00FFFFFFu,
    0xFF00FF00u, 0x0000FF00u, 0x4000FF00u, 0xFE808080u, 0xFF123456u, 0x80FEDCBAu, 0xCC336699u, 0x010000FFu,
    0xF0F0F0F0u, 0x0F0F0F0Fu, 0x7FFFFFFFu, 0x80808080u, 0xFF7F7F7Fu, 0xFFFFFFFFu, 0x00AABBCCu, 0x55FFFFFFu,
};

void fillDst(uint32_t* dst, int n, uint32_t salt) {
    for (int i = 0; i < n; ++i) {
        if (i < 24) {
            dst[i] = kDstSeed[(i + static_cast<int>(salt)) % 24];
        } else {
            dst[i] = rnd() ^ (salt * 2654435769u);
        }
    }
}

void fillCov(uint8_t* cov, int n, uint32_t salt) {
    for (int i = 0; i < n; ++i) {
        const int k = static_cast<int>((i + salt) % 10);
        cov[i] = static_cast<uint8_t>(k == 0 ? 0 : k == 1 ? 1 : k == 2 ? 254 : k == 3 ? 255 : (rnd() & 0xFF));
    }
}

// 长度不取整：8 / 16 的尾巴都要压到
const int kLens[7] = {1, 3, 7, 8, 9, 16, 37};

void runLevel(simd::Level lv, const char* tag) {
    simd::setLevelOverride(lv);
    const simd::Level active = simd::activeLevel();
    check(active == lv, std::string(tag) + " 实际在跑该档位", simd::levelName(active));

    // 颜色：sa==255 / sa<255 / sa==0 / 各通道极值 / 非法预乘（通道 > alpha）
    const uint32_t colors[14] = {0xFF000000u, 0x5A000000u, 0x5A0000FFu, 0x5AFF0000u, 0x5A00FF00u, 0xFFFF0000u,
                                 0xFF00FF00u, 0xFF0000FFu, 0x00000000u, 0x00FFFFFFu, 0x01FFFFFFu, 0xFE7F3F1Fu,
                                 0x80FFFFFFu, 0xFF7F7F7Fu};

    for (uint32_t col : colors) {
        bool allOk = true;
        std::string where;
        for (int li = 0; li < 7 && allOk; ++li) {
            const int n = kLens[li];
            for (uint32_t salt = 0; salt < 6 && allOk; ++salt) {
                std::vector<uint32_t> got(static_cast<size_t>(n));
                std::vector<uint32_t> want(static_cast<size_t>(n));
                std::vector<uint8_t> cov(static_cast<size_t>(n));
                fillDst(got.data(), n, salt);
                fillCov(cov.data(), n, salt);
                std::memcpy(want.data(), got.data(), static_cast<size_t>(n) * 4);
                refRow(want.data(), cov.data(), n, col);
                simd::blendMaskRow(got.data(), cov.data(), n, col);
                for (int i = 0; i < n; ++i) {
                    if (got[i] == want[i]) continue;
                    allOk = false;
                    char buf[160];
                    std::snprintf(buf, sizeof buf, "n=%d salt=%u 第 %d 项 cov=%d got=%08X want=%08X", n, salt, i,
                                  static_cast<int>(cov[static_cast<size_t>(i)]), got[static_cast<size_t>(i)],
                                  want[static_cast<size_t>(i)]);
                    where = buf;
                    break;
                }
            }
        }
        char name[80];
        std::snprintf(name, sizeof name, "%s 颜色 %08X", tag, col);
        check(allOk, name, where);
    }
}

} // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    // 全部 256 个覆盖率 × 全部 256 个 dst 灰度 / 各通道 —— 一个 (cov,dst) 组合都不跳
    {
        std::vector<uint8_t> cov(256);
        for (int i = 0; i < 256; ++i) cov[static_cast<size_t>(i)] = static_cast<uint8_t>(i);
        struct Case {
            uint32_t col;
            uint32_t base;
        };
        const Case cases[8] = {{0xFF000000u, 0xFF000000u}, {0x5A101010u, 0xFFFFFFFFu}, {0x5A000000u, 0xFFFFFFFFu},
                               {0xFFFFFFFFu, 0x00123456u}, {0x00000000u, 0xFFFFFFFFu}, {0xFE7F3F1Fu, 0xFF204060u},
                               {0x80FF0000u, 0x8000FF00u}, {0x01FFFFFFu, 0x00FFFFFFu}};
        for (const Case& c : cases) {
            bool ok = true;
            for (int ch = 0; ch < 4 && ok; ++ch) {
                std::vector<uint32_t> got(256);
                std::vector<uint32_t> want(256);
                for (int v = 0; v < 256; ++v) {
                    const uint32_t px = (c.base & ~(0xFFu << (ch * 8))) | (static_cast<uint32_t>(v) << (ch * 8));
                    got[static_cast<size_t>(v)] = px;
                    want[static_cast<size_t>(v)] = px;
                }
                refRow(want.data(), cov.data(), 256, c.col);
                simd::blendMaskRow(got.data(), cov.data(), 256, c.col);
                for (int v = 0; v < 256; ++v) {
                    if (got[static_cast<size_t>(v)] != want[static_cast<size_t>(v)]) {
                        ok = false;
                        char buf[160];
                        std::snprintf(buf, sizeof buf, "通道 %d 值 %d got=%08X want=%08X", ch, v,
                                      got[static_cast<size_t>(v)], want[static_cast<size_t>(v)]);
                        check(false, "全 256 覆盖率 x 256 通道值", buf);
                        break;
                    }
                }
            }
            if (ok) {
                char name[80];
                std::snprintf(name, sizeof name, "全 256 覆盖率 x 256 通道值  色 %08X", c.col);
                check(true, name, "0 differ");
            }
        }
    }

    // 逐档：标量是定义，其余每档都要与它逐位一致
    runLevel(simd::Level::Scalar, "scalar");
    if (simd::cpuLevel() >= simd::Level::Avx2) runLevel(simd::Level::Avx2, "avx2");
    if (simd::cpuLevel() >= simd::Level::Avx512) runLevel(simd::Level::Avx512, "avx512");

    simd::setLevelOverride(simd::Level::Scalar);
    std::printf("\n本机最高档位: %s\n", simd::levelName(simd::cpuLevel()));
    std::printf("%s (%d failures)\n", g_fails ? "FAILED" : "ALL PASS", g_fails);
    return g_fails ? 1 : 0;
}

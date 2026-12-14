// NakedUI - 运行期 SIMD 档位探测
#include "simd.h"

#include <cstdlib>
#include <cstring>

#if defined(__x86_64__) || defined(__i386__) || defined(_M_X64) || defined(_M_IX86)
#define NUI_X86 1
#endif

#ifdef NUI_X86
#include <cpuid.h>
#endif

namespace nui {
namespace simd {

namespace {

Level g_override = Level::Scalar;
bool g_hasOverride = false;

#ifdef NUI_X86

inline uint64_t xgetbv0() {
    uint32_t eax = 0, edx = 0;
    __asm__ __volatile__(".byte 0x0f, 0x01, 0xd0" : "=a"(eax), "=d"(edx) : "c"(0));
    return (static_cast<uint64_t>(edx) << 32) | eax;
}

Level detect() {
    unsigned a = 0, b = 0, c = 0, d = 0;
    if (!__get_cpuid(1, &a, &b, &c, &d)) return Level::Scalar;
    const bool osxsave = (c & (1u << 27)) != 0;
    const bool avx = (c & (1u << 28)) != 0;
    if (!osxsave || !avx) return Level::Scalar;

    // XCR0：bit1 = SSE, bit2 = YMM；没有这两位就不许碰任何 256 位指令
    const uint64_t xcr0 = xgetbv0();
    if ((xcr0 & 0x6u) != 0x6u) return Level::Scalar;
    Level lv = Level::Sse2;

    unsigned a7 = 0, b7 = 0, c7 = 0, d7 = 0;
    if (__get_cpuid_count(7, 0, &a7, &b7, &c7, &d7)) {
        if ((b7 & (1u << 5)) != 0) lv = Level::Avx2;  // AVX2
        // AVX-512F(16) + BW(30)，且 XCR0 的 bit5/6/7（opmask / zmm_hi256 / hi16_zmm）都在
        const bool avx512 = (b7 & (1u << 16)) != 0 && (b7 & (1u << 30)) != 0;
        if (avx512 && (xcr0 & 0xE0u) == 0xE0u) lv = Level::Avx512;
    }
    return lv;
}

#else

Level detect() { return Level::Scalar; }

#endif

Level g_cpu = Level::Scalar;
bool g_cpuInit = false;

Level parseEnv(const char* v) {
    if (!v) return Level::Scalar;
    while (*v == ' ' || *v == '\t') ++v;
    if (!std::strncmp(v, "avx512", 6) || !std::strncmp(v, "AVX512", 6)) return Level::Avx512;
    if (!std::strncmp(v, "avx2", 4) || !std::strncmp(v, "AVX2", 4)) return Level::Avx2;
    if (!std::strncmp(v, "sse2", 4) || !std::strncmp(v, "SSE2", 4)) return Level::Sse2;
    return Level::Scalar;
}

void initOnce() {
    if (g_cpuInit) return;
    g_cpuInit = true;
    g_cpu = detect();
#ifndef NAKEDUI_NO_ENV_SIMD
    if (const char* e = std::getenv("NAKEDUI_SIMD")) {
        // 只能往下压，不能超过硬件能力
        const Level want = parseEnv(e);
        g_override = want < g_cpu ? want : g_cpu;
        g_hasOverride = true;
    }
#endif
}

} // namespace

Level cpuLevel() {
    initOnce();
    return g_cpu;
}

Level level() {
    initOnce();
    return g_hasOverride ? g_override : g_cpu;
}

void setLevelOverride(Level lv) {
    initOnce();
    g_override = lv < g_cpu ? lv : g_cpu;
    g_hasOverride = true;
}

const char* levelName(Level lv) {
    switch (lv) {
    case Level::Sse2: return "sse2";
    case Level::Avx2: return "avx2";
    case Level::Avx512: return "avx512bw";
    default: return "scalar";
    }
}

} // namespace simd
} // namespace nui

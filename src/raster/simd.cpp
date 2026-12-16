// NakedUI - 运行期 SIMD 档位探测
#include "simd.h"

#include <cstdlib>
#include <cstring>

#include "isa_caps.h"

#if defined(NUI_ARCH_X86)
#  if defined(NUI_HAS_CPUID_H)
#    include <cpuid.h>
#  elif defined(NUI_COMPILER_MSVC)
#    include <intrin.h>
#  endif
#endif

namespace nui {
namespace simd {

namespace {

Level g_override = Level::Scalar;
bool g_hasOverride = false;

#if defined(NUI_ARCH_X86)

// 一条 0F 01 D0。Clang/GCC 走内联汇编；MSVC 原生编译器在 x64 上根本不支持 __asm__，
// 走 intrin.h 的 _xgetbv —— 两者读的是同一个 XCR0。
inline uint64_t xgetbv0() {
#if defined(NUI_COMPILER_MSVC)
    return static_cast<uint64_t>(_xgetbv(0));
#else
    uint32_t eax = 0, edx = 0;
    __asm__ __volatile__(".byte 0x0f, 0x01, 0xd0" : "=a"(eax), "=d"(edx) : "c"(0));
    return (static_cast<uint64_t>(edx) << 32) | eax;
#endif
}

// 统一成"填 4 个寄存器"的形态，让下面的 bit 判定只写一份。
// 返回 false = 该 leaf 不存在。纯 MSVC 没有这个返回码，但 __cpuidex 对不存在的 leaf
// 返回全 0，所有 bit 判定自然落到 Scalar，与 GCC 的 __get_cpuid 返回 0 等价。
inline bool cpuidLeaf(unsigned leaf, unsigned sub, unsigned out[4]) {
#if defined(NUI_COMPILER_MSVC)
    int r[4] = {0, 0, 0, 0};
    __cpuidex(r, static_cast<int>(leaf), static_cast<int>(sub));
    for (int i = 0; i < 4; ++i) out[i] = static_cast<unsigned>(r[i]);
    return true;
#else
    if (sub == 0) return __get_cpuid(leaf, &out[0], &out[1], &out[2], &out[3]) != 0;
    return __get_cpuid_count(leaf, sub, &out[0], &out[1], &out[2], &out[3]) != 0;
#endif
}

Level detect() {
    unsigned r1[4] = {0, 0, 0, 0};
    if (!cpuidLeaf(1, 0, r1)) return Level::Scalar;
    const unsigned c = r1[2];
    const bool osxsave = (c & (1u << 27)) != 0;
    const bool avx = (c & (1u << 28)) != 0;
    if (!osxsave || !avx) return Level::Scalar;

    // XCR0：bit1 = SSE, bit2 = YMM；没有这两位就不许碰任何 256 位指令
    const uint64_t xcr0 = xgetbv0();
    if ((xcr0 & 0x6u) != 0x6u) return Level::Scalar;
    Level lv = Level::Sse2;

    unsigned r7[4] = {0, 0, 0, 0};
    if (cpuidLeaf(7, 0, r7)) {
        const unsigned b7 = r7[1];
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

// NakedUI - 架构 / 编译器能力探测（内核内部头，不进公共 include）
//
// 为什么要有这张表：宽指令内核同时受两个维度约束，缺一个就编不过或跑不对 ——
//   1. 目标架构是不是 x86：ARM 上没有 immintrin.h，也没有 AVX 寄存器；
//   2. 编译器能不能给**单个函数**打 target 属性：GCC/Clang 可以，MSVC 原生编译器不行
//      （它只有整 TU 的 /arch:，没有"基线代码与宽指令混编"的等价手段）。
// 以前只判断了第 1 条，于是 MSVC 一编 blend_simd.cpp 就卡在 __attribute__((target)) 上。
// 现在两个条件在 NUI_HAS_X86_SIMD 里合流：各 SIMD TU 只看这一个宏，
// 别再在文件里各写一份架构判断 —— 那样迟早漂。
#pragma once

// ---------------------------------------------------------------- 架构
#if defined(__x86_64__) || defined(__i386__) || defined(_M_X64) || defined(_M_IX86)
#  define NUI_ARCH_X86 1
#endif
#if defined(__aarch64__) || defined(__arm64__) || defined(_M_ARM64)
#  define NUI_ARCH_ARM64 1
#endif

// ---------------------------------------------------------------- 编译器
// clang-cl 同时定义 _MSC_VER 与 __clang__：先认 __clang__，按 Clang 处理
// （target 属性和 <cpuid.h> 它都有）。
#if defined(__clang__)
#  define NUI_COMPILER_CLANG 1
#elif defined(_MSC_VER)
#  define NUI_COMPILER_MSVC 1
#elif defined(__GNUC__)
#  define NUI_COMPILER_GCC 1
#endif

#if defined(NUI_COMPILER_CLANG) || defined(NUI_COMPILER_GCC)
#  define NUI_HAS_TARGET_ATTR 1    // __attribute__((target("avx2")))
#  define NUI_HAS_PRAGMA_TARGET 1  // #pragma GCC target(...) 分段编译
#  define NUI_HAS_CPUID_H 1        // <cpuid.h> 的 __get_cpuid / __get_cpuid_count
#endif

// ---------------------------------------------------------------- 融合结果
// 唯一的宽指令开关：x86 架构 + 编译器支持按函数打 target。
// 不成立时各 SIMD TU 整段不编，dispatch 自动落标量参考 —— 结果仍然逐位正确。
#if defined(NUI_ARCH_X86) && defined(NUI_HAS_TARGET_ATTR)
#  define NUI_HAS_X86_SIMD 1
#endif

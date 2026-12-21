#pragma once
#include "raster/simd.h"

namespace nui::test {

// 仅在 CPU 支持请求档位的用例中调用。同时核对请求和实际分发，
// 有向量内核时不得悄悄降档，纯标量构建也要逐档验证回退及像素。
inline bool dispatchMatches(simd::Level requested) {
#ifdef NUI_HAS_X86_SIMD
    const auto expected = requested;
#else
    const auto expected = simd::Level::Scalar;
#endif
    return simd::level() == requested && simd::activeLevel() == expected;
}

} // namespace nui::test

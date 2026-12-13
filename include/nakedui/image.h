// NakedUI - 位图（内核自有，零第三方）
//
// 存储格式与 Surface 一致：预乘 BGRA（0xAARRGGBB），行紧凑无 padding。
// 选预乘不是随手决定的：纹理采样要在"预乘空间"插值才正确（否则透明像素的
// 颜色会渗进边缘），而混合公式本来就用预乘，解码时一次乘法换掉每帧的换算。
//
// 对外 API（pixelColor）给出的是直通 RGBA —— 与"内部预乘、对外直通"的全局约定一致。
#pragma once

#include "color.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace nui {

struct ImageData {
    int width = 0;
    int height = 0;
    std::vector<uint32_t> pixels;  // 预乘 BGRA

    bool empty() const { return width <= 0 || height <= 0 || pixels.empty(); }
    size_t bytes() const { return pixels.size() * sizeof(uint32_t); }
    // 预乘值（内部用）
    uint32_t at(int x, int y) const { return pixels[static_cast<size_t>(y) * width + x]; }
};

using ImageRef = std::shared_ptr<const ImageData>;

// 直通 RGBA（解预乘），用于取色、灰化、调试
Color pixelColor(const ImageData& img, int x, int y);
// 生成一张纯色图（占位符 / 单测素材）
ImageRef makeSolidImage(int w, int h, const Color& c);

// ---------------------------------------------------------------- 解码
namespace png {

// 解 PNG（8/16 位；灰度 / RGB / 调色板 / 带 alpha 五种颜色类型；非隔行）。
// 失败返回 nullptr —— 解码器不抛异常，也不打印：坏图应该让界面退化，而不是崩。
ImageRef decodePng(const uint8_t* data, size_t size);
// 最近一次失败原因（调试 / 界面提示用，静态字符串）
const char* lastError();

} // namespace png

} // namespace nui
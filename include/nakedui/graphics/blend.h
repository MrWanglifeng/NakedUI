// NakedUI - 混合模式（C2）
//
// 语义：**图层隔离**。设置了混合模式的指令先在一张透明缓冲里按要求画完
// （该指令自己的抗锯齿、渐变、字形全部照常走 SourceOver），画完之后整张缓冲
// 再按 B(Cb, Cs) 合成到背景上。
//
// 为什么必须隔离、不能逐像素混：逐像素混的话，一条圆角矩形在抗锯齿边缘的
// 半覆盖像素会和背景做两次混合（覆盖度一次、模式一次），边缘会出现一圈
// 深一档的描边；而且重叠两笔的接缝会互相污染。隔离后边缘只有一个"alpha = 覆盖率"
// 的整片合成，这才是 Photoshop / PDF / CSS 的语义。
//
// 代价：每条带混合模式的指令多一次 tile 级离屏 + 一次合成。默认路径
// （SourceOver）**一字节代码都不多走**：渲染端只在记录到 blend != SourceOver
// 时才切到隔离分支。
#pragma once

#include <cstdint>

namespace nui {

enum class BlendMode : uint8_t {
    SourceOver = 0,  // 常规覆盖（默认；与旧行为逐位相同）
    Multiply,        // 正片叠底：荧光笔、投影、压暗
    Screen,          // 滤色：提亮、光晕
    Overlay,         // 叠加：按背景明暗决定叠底/滤色
    HardLight,       // 强光：Overlay 的源/底对调
    Darken,          // 变暗：取每通道较小值
    Lighten,         // 变亮：取每通道较大值
    Add,             // 相加（线性减淡）：发光、高亮
    Difference,      // 差值：反色高亮、选中对比
    ColorDodge,
    ColorBurn,
    SoftLight,
    Exclusion,
    Hue,
    Saturation,
    Color,
    Luminosity,
};

// 名称（日志/调试用；未知值返回 "?"）
inline const char* blendModeName(BlendMode m) {
    switch (m) {
        case BlendMode::SourceOver: return "SourceOver";
        case BlendMode::Multiply: return "Multiply";
        case BlendMode::Screen: return "Screen";
        case BlendMode::Overlay: return "Overlay";
        case BlendMode::HardLight: return "HardLight";
        case BlendMode::Darken: return "Darken";
        case BlendMode::Lighten: return "Lighten";
        case BlendMode::Add: return "Add";
        case BlendMode::Difference: return "Difference";
        case BlendMode::ColorDodge: return "ColorDodge";
        case BlendMode::ColorBurn: return "ColorBurn";
        case BlendMode::SoftLight: return "SoftLight";
        case BlendMode::Exclusion: return "Exclusion";
        case BlendMode::Hue: return "Hue";
        case BlendMode::Saturation: return "Saturation";
        case BlendMode::Color: return "Color";
        case BlendMode::Luminosity: return "Luminosity";
    }
    return "?";
}

} // namespace nui

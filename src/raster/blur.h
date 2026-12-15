// NakedUI 内核：三次盒式模糊（≈高斯）—— 遮罩用的单通道版 + 背景用的预乘 BGRA 版
//
// 为什么统一到这里：S1 的阴影先写了一份 8 位 alpha 的盒式模糊，S7 的 backdrop 模糊
// 又需要 8 位预乘 BGRA。两者是同一个卷积核、同一套"魔数乘替掉整数除法"的取整口径，
// 分成两份实现迟早会漂。所以核只有这一份，差异只有两点（都写在各自函数的注释里）：
//   * 边缘语义：遮罩越界按 0（遮罩外没有形状），背景越界按钳边（边缘像素延拓）；
//   * 通道数：1 或 4。
//
// 为什么是三次盒式：一次盒式 = 矩形窗，三次卷积后二阶矩与真高斯相同，视觉上已分辨不出；
// 而且是整数滑动和，逐位确定、不查表、不浮点，多线程天然安全（每个方向只读自己那行/列）。
#pragma once

#include <cstdint>
#include <vector>

namespace nui {

// 模糊量 -> 盒半径：round(blur)，至少 1（blur<=0 时给 0，表示"不模糊"）
int blurRadiusFor(float blur);
// 模糊要向外扩多少像素：支撑半径 = 3r+1（三次盒式，每次扩 r）
int blurPadFor(float blur);

// 单通道 8 位，就地模糊。越界按 0。
// w/h <= 0 或 r <= 0 时什么都不做。语义与 S1 阴影完全一致（逐位相同）。
void blurAlpha3(uint8_t* a, int w, int h, int r);
// 同上，但使用调用方提供的临时缓冲（避免热路径反复分配）。tmp 至少 w*h 字节。
void blurAlpha3(uint8_t* a, int w, int h, int r, uint8_t* tmp);

// 预乘 BGRA 8 位，就地模糊。越界按**钳边**（边缘像素延拓）——背景图不能用 0 填充，
// 否则模糊后边缘会暗一圈。tmp 至少 w*h 个像素。
// 预乘空间的平均 == 直通 alpha 的平均再预乘，所以不会出现"半透明边发黑"。
void blurPremul3(uint32_t* px, int w, int h, int r, uint32_t* tmp);

} // namespace nui

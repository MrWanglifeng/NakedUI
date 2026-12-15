// 模糊内核的 u16 平面快路（内部头，不对外）
//
// 只做"一个通道平面的一遍盒式"：横向一行、纵向一列。半径上限 64（见 .cpp 顶部推理），
// 超出时由 blur.cpp 走 32 位标量滑窗。三条 SIMD 档与这里声明的标量参考逐位相同。
#pragma once

#include <cstdint>

namespace nui {
namespace simd {

// 快路是否支持这个半径（n 与魔数都得塞进 u16）
bool blurFastSupported(int r);

// 一行横向盒式（钳边）。dst 与 src 可同一行。scratch 至少 2*(w+2r)+128 个 u16 的可用空间
// （内部：pad 居中放 w+2r+64 个，随后是 w+2r+1 个前缀和）。
void blurRowU16(uint16_t* dst, const uint16_t* src, int w, int r, uint16_t* scratch);

// 一整幅纵向盒式，src/dst 必须不同缓冲，sums 至少 w 个 u16。
// imgLo/imgHi 是"图像真正存在的行"在本缓冲里的闭区间下标（分带时带了两侧光晕，
// 只有图像边界才该钳边，带内的光晕行是真实数据）。越出 [imgLo,imgHi] 的行按钳边取值：
// 这是三次盒式逐位一致的关键 —— 钳边必须作用在**每一遍**的真实图像边界上，
// 而不是先把源行复制到光晕区（那样第二遍拿到的就不是钳边值了）。
void blurColU16(uint16_t* dst, const uint16_t* src, int w, int h, int r, uint16_t* sums, int imgLo, int imgHi);

} // namespace simd
} // namespace nui

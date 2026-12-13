// NakedFont - 静态实例导出（把可变字体固化成普通字体）
//
// 用途：把当前轴坐标下的可变字体写成一个不再带变化的 TTF，
// 给不支持可变字体的渲染路径、PDF 内嵌、老工具链使用。
//
// 做法：按当前坐标取每个字形的轮廓（gvar + HVAR 已经算进去），
// 重建成简单字形写回 glyf/loca/hmtx/head/maxp/hhea，
// 其余表原样搬运，但丢掉 fvar/avar/gvar/HVAR/MVAR/cvar/STAT/VVAR/DSIG。
//
// 明确限制：
//   * 只支持 glyf 轮廓的单 face sfnt（TTC、CFF、彩色位图字体不支持）；
//   * 字形指令（hinting）不保留——重建的是纯轮廓；
//   * 复合字形会被展开成简单字形，字形号保持不变，所以 GPOS/GSUB/GDEF 仍然有效。
#pragma once

#include "face.h"

#include <cstdint>
#include <string>
#include <vector>

namespace nfont {

// 把 face 当前轴坐标固化成静态 TTF 字节流。失败返回 false，detail 给出原因。
bool exportStaticInstance(const Face& face, std::vector<uint8_t>& out, std::string* detail = nullptr);

} // namespace nfont
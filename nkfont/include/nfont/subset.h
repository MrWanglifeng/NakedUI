// NakedFont - TrueType 子集化
//
// 用途：内嵌字体导出（PDF/文档）、按需下发字体包。
// 只保留给定码位所需的字形（含复合字形的递归依赖），重建
// head/hhea/maxp/hmtx/loca/glyf/cmap/post，其余能安全搬运的表原样保留。
//
// CFF 子集支持非 CID 的 CFF 1.0（OTTO 输出）。
// 明确不支持：CID-keyed CFF、CFF2、彩色位图（CBDT/sbix）、布局表重映射
// （GPOS/GSUB/GDEF 会被丢弃，因为字形号变了，直接保留会指错）。
#pragma once

#include "face.h"

#include <cstdint>
#include <string>
#include <vector>

namespace nfont {

struct SubsetStats {
    std::size_t codepoints = 0;   // 请求的码位数量
    std::size_t glyphs = 0;       // 输出字形数（含 .notdef 与复合依赖）
    std::size_t bytes = 0;        // 输出文件字节数
    std::size_t keptTables = 0;   // 保留的表数量
    std::size_t droppedTables = 0;
};

// 生成子集字体（TrueType → TTF 字节流；CFF → OTF 字节流）。失败返回 false，detail 给出原因。
bool subsetTrueType(const Face& face, const std::vector<uint32_t>& codepoints, std::vector<uint8_t>& out,
                    SubsetStats* stats = nullptr, std::string* detail = nullptr);

// CFF/OTTO 子集：重建 CharStrings INDEX、charset 与 Top DICT，私有 DICT 与局部子程序整块搬运。
// 只支持非 CID 的 CFF 1.0；CID-keyed、CFF2、seac 合成字形会明确报错。
bool subsetCff(const Face& face, const std::vector<uint32_t>& codepoints, std::vector<uint8_t>& out,
               SubsetStats* stats = nullptr, std::string* detail = nullptr);

// 按字体轮廓格式自动分派（推荐入口）
bool subsetFont(const Face& face, const std::vector<uint32_t>& codepoints, std::vector<uint8_t>& out,
                SubsetStats* stats = nullptr, std::string* detail = nullptr);

} // namespace nfont
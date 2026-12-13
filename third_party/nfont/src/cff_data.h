// NakedFont 内部：CFF（PostScript/OTTO）表结构与 Type2 charstring
//
// 只做轮廓，不做 hinting：hintmask 的字节照数跳过，stem 计数是必须的。
// CID-keyed（中文 OTF 基本都是）走 FDArray/FDSelect 取各自的 Private/Subrs。
#pragma once

#include "bytes.h"
#include "nfont/types.h"

#include <cstdint>
#include <vector>

namespace nfont {
namespace detail {

struct CffIndexItem {
    uint32_t off = 0;  // 相对文件数据的绝对偏移
    uint32_t len = 0;
};

struct CffIndex {
    std::vector<CffIndexItem> items;
    bool valid = false;
};

struct CffPrivate {
    double defaultWidthX = 0.0;
    double nominalWidthX = 0.0;
    CffIndex subrs;
};

struct CffFont {
    bool loaded = false;
    bool cid = false;
    CffIndex charStrings;
    CffIndex globalSubrs;
    std::vector<CffPrivate> privates;  // name-keyed 只有 0；CID 每个 FD 一项
    std::vector<uint8_t> fdSelect;     // 每 gid 的 FD 下标（已展开）
};

// cff.cpp
bool cffParse(const ByteBlock& data, uint32_t tableOff, uint32_t tableLen, CffFont& out,
              std::string* detail);
bool cffBuildOutline(const ByteBlock& data, const CffFont& cff, uint16_t gid, GlyphOutline& out);

} // namespace detail
} // namespace nfont
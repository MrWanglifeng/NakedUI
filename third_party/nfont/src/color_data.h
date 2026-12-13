// NakedFont 内部：COLR/CPAL 解析结果
#pragma once

#include "nfont/color.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace nfont {
namespace detail {

struct ColorData {
    ColorInfo info;
    bool tried = false;
    // 基础字形 → 图层区间
    struct BaseRecord {
        uint16_t gid = 0;
        uint16_t firstLayer = 0;
        uint16_t numLayers = 0;
    };
    std::unordered_map<uint16_t, BaseRecord> baseGlyphs;
    std::vector<ColorLayer> layers;
    std::vector<ColorRGBA> palette;  // 第 0 号调色板拍平
    std::vector<uint32_t> paletteStarts;

    // ---- COLR v1
    bool colrV1 = false;
    uint32_t v1LayerList = 0;      // 绝对偏移
    uint32_t v1ClipList = 0;
    uint32_t v1VarStore = 0;
    std::unordered_map<uint16_t, uint32_t> paintIndex;  // gid → Paint 绝对偏移
};

} // namespace detail
} // namespace nfont

namespace nfont {
namespace detail {
struct FaceData;
// color.cpp
bool parseColor(const FaceData& f, ColorData& out);
// colrv1.cpp
bool colrPaintLookup(const FaceData& f, uint16_t gid, PaintNode& out, std::string* detail);

// 位图字形（sbix / CBDT）
bool bitmapGlyphLookup(const FaceData& f, uint16_t gid, uint16_t preferPpem, BitmapGlyph& out,
                       std::string* detail);
} // namespace detail
} // namespace nfont
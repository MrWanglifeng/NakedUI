// NakedFont - 排版定位（GPOS 落地）
//
// 整形（shape.h）给出"哪些字形"，这一步给出"放在哪"：推进量、字距、连笔、附标贴合。
// 单位是字体单位（y 轴向上），由渲染层除以 upem 折算成像素。
//
// 用法：
//     nfont::ShapeResult shaped;
//     nfont::shape(face, "a\u0301", {}, shaped);
//     std::vector<nfont::PositionedGlyph> placed;
//     nfont::position(face, shaped.glyphs, {}, placed);
//     // placed[i].x / .y 是字形原点，.advance 是这一格推进量
#pragma once

#include "face.h"
#include "shape.h"

#include <cstdint>
#include <string>
#include <vector>

namespace nfont {

struct PositionedGlyph {
    uint16_t gid = 0;
    uint32_t cluster = 0;
    int32_t x = 0;        // 字形原点（相对行首基线）
    int32_t y = 0;        // 相对基线，向上为正
    int32_t advance = 0;  // 这一格推进量（已含字距修正）
};

struct PositionOptions {
    bool kerning = true;  // kern 特性的 PairPos
    bool marks = true;    // mark / mkmk 附标贴合
    bool cursive = true;  // curs 连笔
};

// 输入是整形后的字形序列。缺字（gid==0）照样占位，推进量取字体默认值。
bool position(const Face& face, const std::vector<ShapedGlyph>& glyphs, const PositionOptions& opt,
              std::vector<PositionedGlyph>& out, std::string* detail = nullptr);

} // namespace nfont
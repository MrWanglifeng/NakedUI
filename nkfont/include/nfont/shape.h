// NakedFont - 文本整形（GSUB）
//
// 字体库里"码位 → 字形"只是第一步：连字（fi/fl）、竖排标点替换（vert）、
// 上下文替换（calt/clig）都要读 GSUB 才能给出正确的字形序列。
// 本模块把 GSUB 里实用的那部分实现出来，输出"字形 + 簇"序列，交给排版层去定位。
//
// 明确的边界：
//   * 只做 GSUB（替换），不做 GPOS 定位，也不做双向文本、断行；
//   * 上下文替换覆盖 format 1（逐字形）/ format 2（按类）/ format 3（coverage 序列）；
//   * lookupFlag 的 IgnoreBaseGlyphs/IgnoreLigatures/IgnoreMarks/MarkAttachmentType/
//     UseMarkFilteringSet 都按 GDEF 过滤，但只作用于 GSUB；GPOS 侧仍是粗粒度处理；
//   * vert/vrt2 只在 ShapeOptions::vertical 时启用，字形替换本身不做 90° 旋转。
#pragma once

#include "face.h"

#include <cstdint>
#include <string>
#include <vector>

namespace nfont {

struct ShapedGlyph {
    uint16_t gid = 0;
    uint32_t cluster = 0;  // 源文本里的码位下标（连字取首字符下标）
};

struct ShapeOptions {
    bool ligatures = true;    // liga + clig
    bool contextual = true;   // calt
    bool vertical = false;    // vert + vrt2（竖排标点/括号替换）
    std::string script;       // 空 = 自动（先找 latn，再退 DFLT）
    std::string language;     // 空 = 该脚本的默认 langsys；非空时 locl 按 langsys 选字形
    // 额外启用的 feature（"smcp"/"pnum"/"ss01"/"onum"…），按给定顺序追加到默认链之后。
    // 只接受 4 字符 tag，其它忽略。
    std::vector<std::string> extraFeatures;
    // 明确关掉的默认 feature（"liga"/"calt"/"clig"/"rlig"/"vert"…），在应用前从链里剔除。
    // 注意 ccmp 与 locl 不可关：它们是"必须先跑"的整形前置。
    std::vector<std::string> disabledFeatures;
};

struct ShapeResult {
    bool ok = false;
    std::vector<ShapedGlyph> glyphs;
    std::size_t substitutions = 0;  // 实际发生的替换次数（诊断用）
    bool usedLigature = false;
    bool usedContext = false;
    bool usedMarkFilter = false;  // 有字形因 lookupFlag（GDEF 分类 / mark 集）被跳过
    bool usedJoining = false;     // 阿拉伯/叙利亚/它拿文：跑过 isol/init/medi/fina
};

// 码位序列 → 字形序列。缺字（gid==0）保留在原位置，由调用方决定回退。
bool shape(const Face& face, const std::vector<uint32_t>& codepoints, const ShapeOptions& opt, ShapeResult& out,
           std::string* detail = nullptr);

// UTF-8 便捷重载（非法字节按 U+FFFD 处理，簇下标按码位计）
bool shape(const Face& face, const std::string& utf8, const ShapeOptions& opt, ShapeResult& out,
           std::string* detail = nullptr);

// 字体是否带某个 GSUB feature（"liga"/"vert"...），诊断与降级判断用
bool hasFeature(const Face& face, const char* featureTag);

} // namespace nfont
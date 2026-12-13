// NakedFont 内部：GSUB 子集解析结果
//
// 覆盖范围（按实用优先级挑的，不是全量）：
//   * Lookup Type 1（Single）：format 1 的 delta 与 format 2 的替换表；
//   * Lookup Type 2（Multiple）、Type 3（Alternate，取第一条）；
//   * Lookup Type 4（Ligature）：liga / clig 的标准连字；
//   * Lookup Type 5/6（Context / ChainContext）：只做 format 3（coverage 序列），
//     format 1/2（逐字形/按类）留给后续——那类主要在阿拉伯文、印度文里出现；
//   * Lookup Type 7（Extension）→ 递归到真实子表。
// 没做的：Type 8 反链、lookupFlag 的 mark 跳过（需要 GDEF 分类），会在 note 里注明。
#pragma once

#include "bytes.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace nfont {
namespace detail {

// Coverage：format 1（区间）/ format 2（离散列表），返回 coverage 下标
struct CovTable {
    bool ok = false;
    uint16_t format = 0;
    std::vector<uint16_t> rangeStart, rangeEnd, rangeIndex;
    std::vector<uint16_t> glyphs;
    int indexOf(uint16_t gid) const;
};

// ClassDef：format 1（区间）/ format 2（区间），返回类号（0 = 不属于任何类）
struct ClassDef {
    bool ok = false;
    std::vector<uint16_t> start, end;
    std::vector<uint16_t> cls;
    uint16_t classOf(uint16_t gid) const;
};

struct LigatureEntry {
    std::vector<uint16_t> comps;  // 除首字形之外的部件
    uint16_t lig = 0;
};

// 上下文规则：
//   fmt1 用逐字形匹配（back/in/ahead 存 gid）；
//   fmt2 用类匹配（存 class 号，配合 LookupTable 的 inClass/backClass/aheadClass）；
//   fmt3 用 coverage 集合匹配（每层一个集合，已展开成排好序的 gid 列表）。
struct ContextRule {
    std::vector<uint16_t> back, in, ahead;                    // fmt1 / fmt2
    std::vector<std::vector<uint16_t>> backSets, inSets, aheadSets;  // fmt3
    std::vector<std::pair<uint16_t, uint16_t>> recs;          // (seqIndex, lookupIndex)
};

struct LookupTable {
    uint16_t type = 0;
    uint16_t flag = 0;
    uint16_t format = 0;
    // lookupFlag & 0x0010 时，lookup 末尾多一个 u16 指向 MarkGlyphSets 的下标
    uint16_t markFilteringSet = 0;

    CovTable cov;

    // type 1
    bool singleDelta = false;
    int16_t delta = 0;
    std::vector<uint16_t> singleSubst;  // 按 coverage 下标

    // type 2 / 3
    std::vector<std::vector<uint16_t>> multi;  // 按 coverage 下标

    // type 4
    std::vector<std::vector<LigatureEntry>> ligSets;  // 按 coverage 下标

    // type 5 / 6
    bool classBased = false;     // format 2
    bool coverageBased = false;  // format 3
    ClassDef inClass, backClass, aheadClass;
    CovTable inCov, backCov, aheadCov;
    std::vector<ContextRule> rules;
    // format 1/2：coverage 下标（= 首字形/首类在规则集里的位置）-> rules 下标
    std::vector<std::vector<size_t>> ruleSets;
};

struct GsubData {
    bool loaded = false;
    bool tried = false;
    std::string note;

    std::vector<LookupTable> lookups;

    struct Feature {
        uint32_t tag = 0;
        std::vector<uint16_t> lookupIdx;
    };
    std::vector<Feature> features;

    struct LangSys {
        int required = -1;
        std::vector<uint16_t> featureIdx;
    };
    struct Script {
        uint32_t tag = 0;
        bool hasDefault = false;
        LangSys def;
        std::map<uint32_t, LangSys> langs;
    };
    std::vector<Script> scripts;

    const Feature* feature(uint32_t tag) const;
    // 按脚本/语言/feature 列表求出要执行的 lookup 顺序（去重、升序）
    std::vector<uint16_t> lookupOrder(uint32_t scriptTag, uint32_t langTag,
                                      const std::vector<uint32_t>& featureTags) const;
};

bool gsubParse(const ByteBlock& data, uint32_t tableOff, uint32_t tableLen, GsubData& out, std::string* detail);

// GDEF 也要用这两个解析器（Coverage / ClassDef 的字节格式在 GSUB/GDEF/GPOS 里是同一套）
class Reader;
bool parseCoverageAt(const Reader& r, uint32_t off, CovTable& out);
bool parseClassDefAt(const Reader& r, uint32_t off, ClassDef& out);

} // namespace detail
} // namespace nfont
// NakedFont 内部：GPOS 定位（字距 + 附标 + 连笔）
//
// 覆盖范围：
//   * Type 2 PairPos（Format 1 对表 / Format 2 类矩阵）→ 字距 xAdvance；
//   * Type 4 MarkBasePos → 基字上的组合符号（á、ǖ 这类）；
//   * Type 5 MarkLigPos   → 连字上的组合符号（多部件锚点）；
//   * Type 6 MarkMarkPos  → 符号摞符号（第二层附加点）；
//   * Type 3 CursivePos   → 连笔（entry/exit 锚点对齐，阿拉伯文/手写体用）；
//   * Type 9 Extension  → 递归到真实子表。
//
// 明确的边界：
//   * ValueRecord 只看 xAdvance，placement / device / variation 项按位跳过；
//   * 没有 GDEF，"这是不是符号"靠 mark coverage 反查，够用但不等于完整分类；
//   * 不做 lookup 内的上下文回溯（那属于 GSUB 侧）。
#pragma once

#include "bytes.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace nfont {
namespace detail {

struct GposPairSet {
    // 按 secondGlyph 升序排列，查询用二分
    std::vector<std::pair<uint16_t, int16_t>> pairs;
};

struct GposLookup {
    int format = 0;  // 2 表示生效；0 表示这个 lookup 不是 PairPos
    // Format 1：coverage[i] 对应 pairSets[i]
    std::vector<uint32_t> coverage;  // 升序的 gid
    std::vector<GposPairSet> pairSets;
    // Format 2：类矩阵
    std::vector<uint16_t> class1;     // size = numGlyphs
    std::vector<uint16_t> class2;     // size = numGlyphs
    uint16_t class1Count = 0;
    uint16_t class2Count = 0;
    std::vector<int16_t> classMatrix;  // class1Count * class2Count（只存 xAdvance）
};

// 一个锚点：字体单位的相对位置，y 轴向上
struct GposAnchor {
    int16_t x = 0;
    int16_t y = 0;
    bool valid = false;
};

// 附标 / 连笔用的 lookup（type 3/4/5/6 共用一份结构，按 kind 区分）
struct GposMarkLookup {
    int kind = 0;  // 3 = cursive，4 = mark-base，5 = mark-lig，6 = mark-mark

    // 符号侧：markCov[i] 的锚点是 markAnchor[i]，类别是 markClass[i]
    std::vector<uint32_t> markCov;  // 升序
    std::vector<uint16_t> markClass;
    std::vector<GposAnchor> markAnchor;

    // 基字侧：baseCov[j] 的锚点是 baseAnchors[j][class]
    std::vector<uint32_t> baseCov;  // 升序
    std::vector<std::vector<GposAnchor>> baseAnchors;

    // 连字侧：ligAnchors[j][部件][class]
    std::vector<std::vector<std::vector<GposAnchor>>> ligAnchors;

    // 连笔侧：与 baseCov 对齐的 entry / exit 锚点
    std::vector<GposAnchor> entry;
    std::vector<GposAnchor> exitAnchor;

    uint16_t markClassCount = 0;
};

struct GposData {
    bool tried = false;
    bool loaded = false;
    std::vector<GposLookup> lookups;    // PairPos（kern 特性）
    std::vector<GposMarkLookup> marks;  // 附标 / 连笔
    std::string note;                   // 解析失败原因（人读）

    bool empty() const { return lookups.empty() && marks.empty(); }
};

// 解析失败不抛异常，返回 false 并把原因写进 out.note；字体其余部分照常可用。
bool gposParse(const ByteBlock& data, uint32_t tableOff, uint32_t tableLen, uint16_t numGlyphs, GposData& out);

// left → right 的 xAdvance 调整量（字体单位，未缩放）。没有配对返回 0。
int gposKerning(const GposData& gpos, uint16_t left, uint16_t right);

// 附标定位：把 mark 贴到 base 上，输出相对位移（base 原点 → mark 原点，字体单位，y 向上）。
// markToMark = true 时查 type 6（符号摞符号），否则查 type 4/5（基字 / 连字）。
bool gposMarkAttach(const GposData& gpos, uint16_t mark, uint16_t base, bool markToMark, int32_t& dx, int32_t& dy);

// 连笔：first 的 exit 锚点对齐 second 的 entry 锚点，输出 first 的推进量修正。
bool gposCursive(const GposData& gpos, uint16_t first, uint16_t second, int32_t& dx);

// 这个字形是否是某个 lookup 里登记过的符号（没有 GDEF 时用它代替"是 mark"的判断）
bool gposIsMark(const GposData& gpos, uint16_t gid);

} // namespace detail
} // namespace nfont
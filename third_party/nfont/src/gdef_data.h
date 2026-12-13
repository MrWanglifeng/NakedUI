// NakedFont 内部：GDEF 表解析（字形分类 + 附着类 + mark 字形集）
//
// GDEF 不做完整功能（没有 LigCaretList / AttachList / ItemVariationStore），
// 只取两三样对"排得对不对"真正有用的东西：
//   * GlyphClassDef：base / ligature / mark / component —— 决定 lookupFlag 里
//     IgnoreBaseGlyphs / IgnoreLigatures / IgnoreMarks 要跳过谁；
//   * MarkAttachClassDef：阿拉伯文、希伯来文的元音符号靠它区分"这个 mark 属于哪类"，
//     配合 lookupFlag 的 MarkAttachmentType 决定要不要忽略；
//   * MarkGlyphSetsDef：lookupFlag 的 UseMarkFilteringSet 指向的集合。
// 没有 GDEF 时这些判断全部退化为"不忽略任何字形"，行为与旧版一致。
#pragma once

#include "bytes.h"
#include "gsub_data.h"

#include <cstdint>
#include <string>
#include <vector>

namespace nfont {
namespace detail {

struct GdefData {
    bool tried = false;
    bool loaded = false;
    std::string note;

    ClassDef glyphClass;       // 1=base 2=ligature 3=mark 4=component
    ClassDef markAttachClass;
    std::vector<CovTable> markGlyphSets;

    // 0 = 未分类（字体没写 GDEF、或这个字形没归类）
    uint16_t classOf(uint16_t gid) const { return glyphClass.ok ? glyphClass.classOf(gid) : 0; }
    uint16_t markAttachOf(uint16_t gid) const { return markAttachClass.ok ? markAttachClass.classOf(gid) : 0; }
    bool inMarkSet(uint16_t gid, uint16_t setIndex) const {
        if (setIndex >= markGlyphSets.size()) return false;
        return markGlyphSets[setIndex].indexOf(gid) >= 0;
    }
};

bool gdefParse(const ByteBlock& data, uint32_t tableOff, uint32_t tableLen, GdefData& out, std::string* detail);

// 一套 lookupFlag 的"忽略判据"。GSUB 与 GPOS 共用。
struct IgnoreRules {
    const GdefData* gdef = nullptr;
    uint16_t flag = 0;
    uint16_t markSet = 0;   // UseMarkFilteringSet 指向的 MarkGlyphSets 下标

    bool any() const { return gdef != nullptr && gdef->loaded && (flag & 0xFF1E) != 0; }
    bool ignores(uint16_t gid) const;
};

} // namespace detail
} // namespace nfont
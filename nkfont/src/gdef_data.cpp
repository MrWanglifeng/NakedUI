#include "gdef_data.h"

#include "reader.h"

namespace nfont {
namespace detail {

bool IgnoreRules::ignores(uint16_t gid) const {
    if (!any()) return false;
    const uint16_t cls = gdef->classOf(gid);
    // MarkAttachmentType：只保留指定附着类的 mark，其余 mark 跳过
    const uint16_t attachType = static_cast<uint16_t>(flag >> 8);
    if (attachType != 0 && cls == 3 && gdef->markAttachOf(gid) != attachType) return true;
    if ((flag & 0x0002) != 0 && cls == 1) return true;   // IgnoreBaseGlyphs
    if ((flag & 0x0004) != 0 && cls == 2) return true;   // IgnoreLigatures
    if ((flag & 0x0008) != 0 && cls == 3) return true;   // IgnoreMarks
    if ((flag & 0x0010) != 0 && gdef->inMarkSet(gid, markSet)) return true;  // UseMarkFilteringSet
    return false;
}

namespace {

// MarkGlyphSetsTable：format=1, count, coverageOffsets[count] 全是 u32
void parseMarkGlyphSets(const Reader& r, uint32_t off, GdefData& out) {
    const uint16_t format = r.u16(off);
    const uint16_t count = r.u16(off + 2);
    if (!r.ok() || format != 1 || count > 256) return;
    out.markGlyphSets.reserve(count);
    for (uint16_t i = 0; i < count; ++i) {
        const uint32_t cov = off + r.u32(off + 4 + uint32_t(i) * 4);
        if (!r.ok()) return;
        CovTable c;
        if (parseCoverageAt(r, cov, c)) {
            out.markGlyphSets.push_back(std::move(c));
        } else {
            out.markGlyphSets.push_back(CovTable());   // 占位，保持下标对齐
        }
    }
}

} // namespace

bool gdefParse(const ByteBlock& data, uint32_t tableOff, uint32_t tableLen, GdefData& out, std::string* detail) {
    out = GdefData();
    out.tried = true;
    if (tableLen < 12) {
        out.note = "GDEF 表过短";
        if (detail) *detail = out.note;
        return false;
    }
    Reader r(data.data(), data.size());
    const uint16_t major = r.u16(tableOff);
    const uint16_t minor = r.u16(tableOff + 2);
    if (!r.ok() || major != 1) {
        out.note = "GDEF 版本不是 1.x";
        if (detail) *detail = out.note;
        return false;
    }
    const uint16_t glyphClassOff = r.u16(tableOff + 4);
    const uint16_t markAttachOff = r.u16(tableOff + 10);
    uint16_t markSetOff = 0;
    if (minor >= 2 && tableLen >= 14) markSetOff = r.u16(tableOff + 12);
    if (!r.ok()) return false;

    if (glyphClassOff != 0) parseClassDefAt(r, tableOff + glyphClassOff, out.glyphClass);
    if (markAttachOff != 0) parseClassDefAt(r, tableOff + markAttachOff, out.markAttachClass);
    if (markSetOff != 0) parseMarkGlyphSets(r, tableOff + markSetOff, out);

    out.loaded = out.glyphClass.ok || !out.markGlyphSets.empty();
    if (!out.loaded) {
        out.note = "GDEF 里没有字形分类也没有 mark 集合";
        if (detail) *detail = out.note;
        return false;
    }
    return true;
}

} // namespace detail
} // namespace nfont
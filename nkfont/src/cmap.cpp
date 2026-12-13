#include "face_data.h"

#include <algorithm>

namespace nfont {
namespace detail {

namespace {

bool lookupFormat0(const Reader& r, size_t base, uint32_t cp, uint16_t& gid) {
    if (cp > 255) return false;
    if (!r.range(base + 6 + cp, 1)) return false;
    gid = r.u8(base + 6 + cp);
    return gid != 0;
}

bool lookupFormat4(const Reader& r, size_t base, uint32_t cp, uint16_t& gid) {
    if (cp > 0xFFFF) return false;
    const uint16_t segX2 = r.u16(base + 6);
    if (segX2 < 2 || (segX2 & 1)) return false;
    const uint16_t segCount = static_cast<uint16_t>(segX2 / 2);

    const size_t endPos = base + 14;
    const size_t startPos = endPos + segX2 + 2;  // 中间有 reservedPad
    const size_t deltaPos = startPos + segX2;
    const size_t rangePos = deltaPos + segX2;
    if (!r.range(rangePos, segX2)) return false;

    // 段按 endCode 升序，二分找第一个 endCode >= cp 的段
    int lo = 0;
    int hi = static_cast<int>(segCount) - 1;
    int seg = -1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        const uint16_t end = r.u16(endPos + static_cast<size_t>(mid) * 2);
        if (end < cp) {
            lo = mid + 1;
        } else {
            seg = mid;
            hi = mid - 1;
        }
    }
    if (seg < 0) return false;

    const uint16_t start = r.u16(startPos + static_cast<size_t>(seg) * 2);
    if (cp < start) return false;

    const int16_t delta = r.i16(deltaPos + static_cast<size_t>(seg) * 2);
    const uint16_t rangeOffset = r.u16(rangePos + static_cast<size_t>(seg) * 2);

    if (rangeOffset == 0) {
        gid = static_cast<uint16_t>((int32_t(cp) + delta) & 0xFFFF);
        return gid != 0;
    }

    // glyphIdAddress = idRangeOffset[i] + 2*(cp-startCode[i]) + &idRangeOffset[i]
    const size_t addr = rangePos + static_cast<size_t>(seg) * 2 + rangeOffset +
                        static_cast<size_t>(cp - start) * 2;
    if (!r.range(addr, 2)) return false;
    const uint16_t g = r.u16(addr);
    if (g == 0) {
        gid = 0;
        return false;
    }
    gid = static_cast<uint16_t>((int32_t(g) + delta) & 0xFFFF);
    return gid != 0;
}

bool lookupFormat6(const Reader& r, size_t base, uint32_t cp, uint16_t& gid) {
    const uint16_t first = r.u16(base + 6);
    const uint16_t count = r.u16(base + 8);
    if (cp < first || cp >= uint32_t(first) + count) return false;
    const size_t addr = base + 10 + static_cast<size_t>(cp - first) * 2;
    if (!r.range(addr, 2)) return false;
    gid = r.u16(addr);
    return gid != 0;
}

// format 12（分段映射）与 format 13（分段常量映射，用于 last-resort 字体）
bool lookupFormat12_13(const Reader& r, size_t base, uint32_t cp, uint16_t& gid, bool constant) {
    const uint32_t nGroups = r.u32(base + 12);
    if (nGroups == 0 || nGroups > 200000) return false;
    const size_t gpos = base + 16;
    if (!r.range(gpos, static_cast<size_t>(nGroups) * 12)) return false;

    uint32_t lo = 0;
    uint32_t hi = nGroups;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        const size_t p = gpos + static_cast<size_t>(mid) * 12;
        const uint32_t start = r.u32(p);
        const uint32_t end = r.u32(p + 4);
        if (cp < start) {
            hi = mid;
        } else if (cp > end) {
            lo = mid + 1;
        } else {
            const uint32_t startGlyph = r.u32(p + 8);
            const uint32_t g = constant ? startGlyph : startGlyph + (cp - start);
            if (g == 0 || g > 0xFFFF) return false;
            gid = static_cast<uint16_t>(g);
            return true;
        }
    }
    return false;
}

bool lookupAt(const Reader& r, size_t base, uint32_t cp, uint16_t& gid) {
    const uint16_t format = r.u16(base);
    switch (format) {
        case 0: return lookupFormat0(r, base, cp, gid);
        case 4: return lookupFormat4(r, base, cp, gid);
        case 6: return lookupFormat6(r, base, cp, gid);
        case 12: return lookupFormat12_13(r, base, cp, gid, false);
        case 13: return lookupFormat12_13(r, base, cp, gid, true);
        default: return false;
    }
}

} // namespace

bool cmapLookup(const FaceData& f, uint32_t codepoint, uint16_t& gid) {
    gid = 0;
    if (f.data.empty()) return false;
    const Reader r(f.data.data(), f.data.size());

    // 按优先级依次试每个 Unicode 子表：首选表缺这个码位时继续往后找，
    // 单个子表损坏/被截断也不会让整段文字变方框。
    for (uint32_t off : f.cmapCandidates) {
        if (off == 0) continue;
        if (lookupAt(r, off, codepoint, gid)) return true;
    }
    if (f.cmapOffset != 0 && lookupAt(r, f.cmapOffset, codepoint, gid)) return true;

    // 符号字体（3,0）兜底：真实码位常以 0xF000 偏移存储
    if (f.symbolOffset != 0) {
        if (codepoint <= 0xFF && lookupAt(r, f.symbolOffset, codepoint + 0xF000, gid)) return true;
        if (codepoint >= 0xF000 && lookupAt(r, f.symbolOffset, codepoint - 0xF000, gid)) return true;
        if (lookupAt(r, f.symbolOffset, codepoint, gid)) return true;
    }
    gid = 0;
    return false;
}

} // namespace detail
} // namespace nfont
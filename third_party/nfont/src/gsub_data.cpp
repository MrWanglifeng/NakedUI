#include "gsub_data.h"

#include "reader.h"

#include <algorithm>

namespace nfont {
namespace detail {

int CovTable::indexOf(uint16_t gid) const {
    if (!ok) return -1;
    if (format == 2) {  // 区间格式
        size_t lo = 0, hi = rangeStart.size();
        while (lo < hi) {
            const size_t mid = lo + (hi - lo) / 2;
            if (rangeStart[mid] <= gid) {
                lo = mid + 1;
            } else {
                hi = mid;
            }
        }
        if (lo == 0) return -1;
        const size_t i = lo - 1;
        if (gid < rangeStart[i] || gid > rangeEnd[i]) return -1;
        return int(rangeIndex[i]) + (gid - rangeStart[i]);
    }
    const auto it = std::lower_bound(glyphs.begin(), glyphs.end(), gid);
    if (it == glyphs.end() || *it != gid) return -1;
    return int(it - glyphs.begin());
}

uint16_t ClassDef::classOf(uint16_t gid) const {
    if (!ok) return 0;
    size_t lo = 0, hi = start.size();
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        if (start[mid] <= gid) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo == 0) return 0;
    const size_t i = lo - 1;
    if (gid < start[i] || gid > end[i]) return 0;
    return cls[i];
}

namespace {

constexpr size_t kMaxCoverageGids = 8192;

bool parseCoverage(const Reader& r, uint32_t off, CovTable& out) {
    out = CovTable();
    const uint16_t format = r.u16(off);
    if (!r.ok()) return false;
    out.format = format;
    if (format == 1) {
        // 格式 1：升序字形列表，列表下标即 coverage 下标
        const uint16_t count = r.u16(off + 2);
        if (!r.ok() || count > 4096) return false;
        out.glyphs.reserve(count);
        for (uint16_t i = 0; i < count; ++i) {
            out.glyphs.push_back(r.u16(off + 4 + uint32_t(i) * 2));
            if (!r.ok()) return false;
        }
        if (!std::is_sorted(out.glyphs.begin(), out.glyphs.end())) {
            std::sort(out.glyphs.begin(), out.glyphs.end());
        }
    } else if (format == 2) {
        // 格式 2：区间记录（start/end/startCoverageIndex）
        const uint16_t count = r.u16(off + 2);
        if (!r.ok() || count > 4096) return false;
        out.rangeStart.reserve(count);
        out.rangeEnd.reserve(count);
        out.rangeIndex.reserve(count);
        for (uint16_t i = 0; i < count; ++i) {
            const uint32_t base = off + 4 + uint32_t(i) * 6;
            const uint16_t s = r.u16(base);
            const uint16_t e = r.u16(base + 2);
            const uint16_t idx = r.u16(base + 4);
            if (!r.ok() || e < s) return false;
            out.rangeStart.push_back(s);
            out.rangeEnd.push_back(e);
            out.rangeIndex.push_back(idx);
        }
    } else {
        return false;
    }
    out.ok = true;
    return true;
}

// ClassDef：format 1（startGlyph + 连续 class 数组）/ format 2（区间记录）
bool parseClassDef(const Reader& r, uint32_t off, ClassDef& out) {
    out = ClassDef();
    const uint16_t format = r.u16(off);
    if (!r.ok()) return false;
    if (format == 1) {
        const uint16_t startGid = r.u16(off + 2);
        const uint16_t count = r.u16(off + 4);
        if (!r.ok() || count > 8192) return false;
        out.start.reserve(count);
        out.end.reserve(count);
        out.cls.reserve(count);
        for (uint16_t i = 0; i < count; ++i) {
            const uint16_t cls = r.u16(off + 6 + uint32_t(i) * 2);
            if (!r.ok()) return false;
            out.start.push_back(static_cast<uint16_t>(startGid + i));
            out.end.push_back(static_cast<uint16_t>(startGid + i));
            out.cls.push_back(cls);
        }
    } else if (format == 2) {
        const uint16_t count = r.u16(off + 2);
        if (!r.ok() || count > 4096) return false;
        out.start.reserve(count);
        out.end.reserve(count);
        out.cls.reserve(count);
        for (uint16_t i = 0; i < count; ++i) {
            const uint32_t base = off + 4 + uint32_t(i) * 6;
            const uint16_t s = r.u16(base);
            const uint16_t e = r.u16(base + 2);
            const uint16_t cls = r.u16(base + 4);
            if (!r.ok() || e < s) return false;
            out.start.push_back(s);
            out.end.push_back(e);
            out.cls.push_back(cls);
        }
    } else {
        return false;
    }
    out.ok = true;
    return true;
}

// 把 coverage 展开成排好序的 gid 列表（上下文 fmt3 匹配用）
bool coverageGids(const Reader& r, uint32_t off, std::vector<uint16_t>& out) {
    CovTable c;
    if (!parseCoverage(r, off, c)) return false;
    out.clear();
    if (c.format == 1) {
        for (size_t i = 0; i < c.rangeStart.size(); ++i) {
            for (uint32_t g = c.rangeStart[i]; g <= c.rangeEnd[i]; ++g) {
                out.push_back(static_cast<uint16_t>(g));
                if (out.size() > kMaxCoverageGids) return false;
            }
        }
    } else {
        out = c.glyphs;
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return true;
}

bool parseSeqLookups(const Reader& r, uint32_t off, uint16_t count,
                     std::vector<std::pair<uint16_t, uint16_t>>& recs) {
    recs.clear();
    recs.reserve(count);
    for (uint16_t i = 0; i < count; ++i) {
        const uint16_t seq = r.u16(off + uint32_t(i) * 4);
        const uint16_t lk = r.u16(off + uint32_t(i) * 4 + 2);
        if (!r.ok()) return false;
        recs.emplace_back(seq, lk);
    }
    return true;
}

bool parseLookupSubtable(const Reader& r, uint16_t type, uint32_t off, LookupTable& lk, int depth);

bool parseLookup(const Reader& r, uint32_t off, LookupTable& lk, int depth) {
    lk.type = r.u16(off);
    lk.flag = r.u16(off + 2);
    const uint16_t count = r.u16(off + 4);
    if (!r.ok() || count == 0 || count > 4096) return false;
    bool any = false;
    for (uint16_t i = 0; i < count; ++i) {
        const uint32_t sub = off + r.u16(off + 6 + uint32_t(i) * 2);
        if (!r.ok()) return false;
        if (parseLookupSubtable(r, lk.type, sub, lk, depth)) any = true;
    }
    // UseMarkFilteringSet：subtable 偏移数组之后多一个 u16
    if ((lk.flag & 0x0010) != 0) {
        lk.markFilteringSet = r.u16(off + 6 + uint32_t(count) * 2);
        if (!r.ok()) lk.markFilteringSet = 0;
    }
    return any;
}

bool parseLookupSubtable(const Reader& r, uint16_t type, uint32_t off, LookupTable& lk, int depth) {
    if (depth > 4) return false;
    if (type == 7) {  // Extension
        const uint16_t format = r.u16(off);
        const uint16_t extType = r.u16(off + 2);
        const uint32_t extOff = off + r.u32(off + 4);
        if (!r.ok() || format != 1 || extType == 7) return false;
        lk.type = extType;
        return parseLookupSubtable(r, extType, extOff, lk, depth + 1);
    }

    const uint16_t format = r.u16(off);
    if (!r.ok()) return false;
    lk.format = format;

    switch (type) {
        case 1: {  // Single
            if (!parseCoverage(r, off + r.u16(off + 2), lk.cov)) return false;
            if (format == 1) {
                lk.singleDelta = true;
                lk.delta = r.i16(off + 4);
            } else if (format == 2) {
                const uint16_t n = r.u16(off + 4);
                if (!r.ok() || n > 4096) return false;
                lk.singleSubst.resize(n);
                for (uint16_t i = 0; i < n; ++i) lk.singleSubst[i] = r.u16(off + 6 + uint32_t(i) * 2);
            } else {
                return false;
            }
            return r.ok();
        }
        case 2:    // Multiple
        case 3: {  // Alternate
            if (!parseCoverage(r, off + r.u16(off + 2), lk.cov)) return false;
            if (format != 1) return false;
            const uint16_t n = r.u16(off + 4);
            if (!r.ok() || n > 4096) return false;
            lk.multi.resize(n);
            for (uint16_t i = 0; i < n; ++i) {
                const uint32_t seq = off + r.u16(off + 6 + uint32_t(i) * 2);
                if (!r.ok()) return false;
                const uint16_t gc = r.u16(seq);
                if (!r.ok() || gc > 512) return false;
                lk.multi[i].resize(gc);
                for (uint16_t j = 0; j < gc; ++j) lk.multi[i][j] = r.u16(seq + 2 + uint32_t(j) * 2);
                if (!r.ok()) return false;
            }
            return true;
        }
        case 4: {  // Ligature
            if (!parseCoverage(r, off + r.u16(off + 2), lk.cov)) return false;
            if (format != 1) return false;
            const uint16_t n = r.u16(off + 4);
            if (!r.ok() || n > 4096) return false;
            lk.ligSets.resize(n);
            for (uint16_t i = 0; i < n; ++i) {
                const uint32_t set = off + r.u16(off + 6 + uint32_t(i) * 2);
                if (!r.ok()) return false;
                const uint16_t ligCount = r.u16(set);
                if (!r.ok() || ligCount > 1024) return false;
                lk.ligSets[i].reserve(ligCount);
                for (uint16_t j = 0; j < ligCount; ++j) {
                    const uint32_t lg = set + r.u16(set + 2 + uint32_t(j) * 2);
                    if (!r.ok()) return false;
                    LigatureEntry e;
                    e.lig = r.u16(lg);
                    const uint16_t compCount = r.u16(lg + 2);
                    if (!r.ok() || compCount == 0 || compCount > 64) return false;
                    e.comps.resize(compCount - 1);
                    for (uint16_t k = 1; k < compCount; ++k) e.comps[k - 1] = r.u16(lg + 4 + uint32_t(k - 1) * 2);
                    if (!r.ok()) return false;
                    lk.ligSets[i].push_back(std::move(e));
                }
            }
            return true;
        }
        case 5: {  // Context：format 1（逐字形）/ 2（按类）/ 3（coverage 序列）
            if (format == 1) {
                if (!parseCoverageAt(r, off + r.u16(off + 2), lk.cov)) return false;
                const uint16_t setCount = r.u16(off + 4);
                if (!r.ok() || setCount > 4096) return false;
                lk.ruleSets.resize(setCount);
                bool anyRule = false;
                for (uint16_t s = 0; s < setCount; ++s) {
                    const uint16_t rel = r.u16(off + 6 + uint32_t(s) * 2);
                    if (!r.ok()) return false;
                    if (rel == 0) continue;
                    const uint32_t setOff = off + rel;
                    const uint16_t ruleCount = r.u16(setOff);
                    if (!r.ok() || ruleCount > 1024) return false;
                    for (uint16_t k = 0; k < ruleCount; ++k) {
                        const uint32_t ruleOff = setOff + r.u16(setOff + 2 + uint32_t(k) * 2);
                        if (!r.ok()) return false;
                        const uint16_t glyphCount = r.u16(ruleOff);
                        const uint16_t seqCount = r.u16(ruleOff + 2);
                        if (!r.ok() || glyphCount == 0 || glyphCount > 64) return false;
                        ContextRule rule;
                        rule.in.resize(glyphCount - 1);
                        for (uint16_t i = 1; i < glyphCount; ++i) {
                            rule.in[i - 1] = r.u16(ruleOff + 4 + uint32_t(i - 1) * 2);
                        }
                        if (!r.ok()) return false;
                        if (!parseSeqLookups(r, ruleOff + 4 + uint32_t(glyphCount - 1) * 2, seqCount, rule.recs)) {
                            return false;
                        }
                        if (rule.recs.empty()) continue;
                        lk.ruleSets[s].push_back(lk.rules.size());
                        lk.rules.push_back(std::move(rule));
                        anyRule = true;
                    }
                }
                return anyRule;
            }
            if (format == 2) {
                if (!parseCoverageAt(r, off + r.u16(off + 2), lk.cov)) return false;
                if (!parseClassDefAt(r, off + r.u16(off + 4), lk.inClass)) return false;
                const uint16_t setCount = r.u16(off + 6);
                if (!r.ok() || setCount > 4096) return false;
                lk.ruleSets.resize(setCount);
                bool anyRule = false;
                for (uint16_t s = 0; s < setCount; ++s) {
                    const uint16_t rel = r.u16(off + 8 + uint32_t(s) * 2);
                    if (!r.ok()) return false;
                    if (rel == 0) continue;
                    const uint32_t setOff = off + rel;
                    const uint16_t ruleCount = r.u16(setOff);
                    if (!r.ok() || ruleCount > 1024) return false;
                    for (uint16_t k = 0; k < ruleCount; ++k) {
                        const uint32_t ruleOff = setOff + r.u16(setOff + 2 + uint32_t(k) * 2);
                        if (!r.ok()) return false;
                        const uint16_t glyphCount = r.u16(ruleOff);
                        const uint16_t seqCount = r.u16(ruleOff + 2);
                        if (!r.ok() || glyphCount == 0 || glyphCount > 64) return false;
                        ContextRule rule;
                        rule.in.resize(glyphCount - 1);
                        for (uint16_t i = 1; i < glyphCount; ++i) {
                            rule.in[i - 1] = r.u16(ruleOff + 4 + uint32_t(i - 1) * 2);
                        }
                        if (!r.ok()) return false;
                        if (!parseSeqLookups(r, ruleOff + 4 + uint32_t(glyphCount - 1) * 2, seqCount, rule.recs)) {
                            return false;
                        }
                        if (rule.recs.empty()) continue;
                        lk.ruleSets[s].push_back(lk.rules.size());
                        lk.rules.push_back(std::move(rule));
                        anyRule = true;
                    }
                }
                lk.classBased = anyRule;
                return anyRule;
            }
            if (format != 3) return false;
            const uint16_t glyphCount = r.u16(off + 2);
            const uint16_t seqCount = r.u16(off + 4);
            if (!r.ok() || glyphCount == 0 || glyphCount > 64) return false;
            ContextRule rule;
            rule.inSets.resize(glyphCount);
            for (uint16_t i = 0; i < glyphCount; ++i) {
                if (!coverageGids(r, off + r.u16(off + 6 + uint32_t(i) * 2), rule.inSets[i])) return false;
            }
            const uint32_t recOff = off + 6 + uint32_t(glyphCount) * 2;
            if (!parseSeqLookups(r, recOff, seqCount, rule.recs)) return false;
            if (rule.recs.empty()) return false;
            lk.coverageBased = true;
            lk.rules.push_back(std::move(rule));
            return true;
        }
        case 6: {  // ChainContext：format 1（逐字形）/ 2（按类）/ 3（coverage 序列）
            if (format == 1) {
                if (!parseCoverageAt(r, off + r.u16(off + 2), lk.cov)) return false;
                const uint16_t setCount = r.u16(off + 4);
                if (!r.ok() || setCount > 4096) return false;
                lk.ruleSets.resize(setCount);
                bool anyRule = false;
                for (uint16_t s = 0; s < setCount; ++s) {
                    const uint16_t rel = r.u16(off + 6 + uint32_t(s) * 2);
                    if (!r.ok()) return false;
                    if (rel == 0) continue;
                    const uint32_t setOff = off + rel;
                    const uint16_t ruleCount = r.u16(setOff);
                    if (!r.ok() || ruleCount > 1024) return false;
                    for (uint16_t k = 0; k < ruleCount; ++k) {
                        const uint32_t ruleOff = setOff + r.u16(setOff + 2 + uint32_t(k) * 2);
                        if (!r.ok()) return false;
                        uint32_t p = ruleOff;
                        ContextRule rule;
                        const uint16_t backCount = r.u16(p);
                        p += 2;
                        if (!r.ok() || backCount > 64) return false;
                        rule.back.resize(backCount);
                        for (uint16_t i = 0; i < backCount; ++i) rule.back[i] = r.u16(p + uint32_t(i) * 2);
                        p += uint32_t(backCount) * 2;
                        const uint16_t inCount = r.u16(p);
                        p += 2;
                        if (!r.ok() || inCount == 0 || inCount > 64) return false;
                        rule.in.resize(inCount - 1);
                        for (uint16_t i = 1; i < inCount; ++i) rule.in[i - 1] = r.u16(p + uint32_t(i - 1) * 2);
                        p += uint32_t(inCount - 1) * 2;
                        const uint16_t aheadCount = r.u16(p);
                        p += 2;
                        if (!r.ok() || aheadCount > 64) return false;
                        rule.ahead.resize(aheadCount);
                        for (uint16_t i = 0; i < aheadCount; ++i) rule.ahead[i] = r.u16(p + uint32_t(i) * 2);
                        p += uint32_t(aheadCount) * 2;
                        const uint16_t seqCount = r.u16(p);
                        p += 2;
                        if (!r.ok() || !parseSeqLookups(r, p, seqCount, rule.recs)) return false;
                        if (rule.recs.empty()) continue;
                        lk.ruleSets[s].push_back(lk.rules.size());
                        lk.rules.push_back(std::move(rule));
                        anyRule = true;
                    }
                }
                return anyRule;
            }
            if (format == 2) {
                if (!parseCoverageAt(r, off + r.u16(off + 2), lk.cov)) return false;
                if (!parseClassDefAt(r, off + r.u16(off + 4), lk.backClass)) return false;
                if (!parseClassDefAt(r, off + r.u16(off + 6), lk.inClass)) return false;
                if (!parseClassDefAt(r, off + r.u16(off + 8), lk.aheadClass)) return false;
                const uint16_t setCount = r.u16(off + 10);
                if (!r.ok() || setCount > 4096) return false;
                lk.ruleSets.resize(setCount);
                bool anyRule = false;
                for (uint16_t s = 0; s < setCount; ++s) {
                    const uint16_t rel = r.u16(off + 12 + uint32_t(s) * 2);
                    if (!r.ok()) return false;
                    if (rel == 0) continue;
                    const uint32_t setOff = off + rel;
                    const uint16_t ruleCount = r.u16(setOff);
                    if (!r.ok() || ruleCount > 1024) return false;
                    for (uint16_t k = 0; k < ruleCount; ++k) {
                        const uint32_t ruleOff = setOff + r.u16(setOff + 2 + uint32_t(k) * 2);
                        if (!r.ok()) return false;
                        uint32_t p = ruleOff;
                        ContextRule rule;
                        const uint16_t backCount = r.u16(p);
                        p += 2;
                        if (!r.ok() || backCount > 64) return false;
                        rule.back.resize(backCount);
                        for (uint16_t i = 0; i < backCount; ++i) rule.back[i] = r.u16(p + uint32_t(i) * 2);
                        p += uint32_t(backCount) * 2;
                        const uint16_t inCount = r.u16(p);
                        p += 2;
                        if (!r.ok() || inCount == 0 || inCount > 64) return false;
                        rule.in.resize(inCount - 1);
                        for (uint16_t i = 1; i < inCount; ++i) rule.in[i - 1] = r.u16(p + uint32_t(i - 1) * 2);
                        p += uint32_t(inCount - 1) * 2;
                        const uint16_t aheadCount = r.u16(p);
                        p += 2;
                        if (!r.ok() || aheadCount > 64) return false;
                        rule.ahead.resize(aheadCount);
                        for (uint16_t i = 0; i < aheadCount; ++i) rule.ahead[i] = r.u16(p + uint32_t(i) * 2);
                        p += uint32_t(aheadCount) * 2;
                        const uint16_t seqCount = r.u16(p);
                        p += 2;
                        if (!r.ok() || !parseSeqLookups(r, p, seqCount, rule.recs)) return false;
                        if (rule.recs.empty()) continue;
                        lk.ruleSets[s].push_back(lk.rules.size());
                        lk.rules.push_back(std::move(rule));
                        anyRule = true;
                    }
                }
                lk.classBased = anyRule;
                return anyRule;
            }
            if (format != 3) return false;
            uint32_t p = off + 2;
            const uint16_t backCount = r.u16(p);
            p += 2;
            if (!r.ok() || backCount > 64) return false;
            ContextRule rule;
            rule.backSets.resize(backCount);
            for (uint16_t i = 0; i < backCount; ++i) {
                if (!coverageGids(r, off + r.u16(p + uint32_t(i) * 2), rule.backSets[i])) return false;
            }
            p += uint32_t(backCount) * 2;
            const uint16_t inCount = r.u16(p);
            p += 2;
            if (!r.ok() || inCount == 0 || inCount > 64) return false;
            rule.inSets.resize(inCount);
            for (uint16_t i = 0; i < inCount; ++i) {
                if (!coverageGids(r, off + r.u16(p + uint32_t(i) * 2), rule.inSets[i])) return false;
            }
            p += uint32_t(inCount) * 2;
            const uint16_t aheadCount = r.u16(p);
            p += 2;
            if (!r.ok() || aheadCount > 64) return false;
            rule.aheadSets.resize(aheadCount);
            for (uint16_t i = 0; i < aheadCount; ++i) {
                if (!coverageGids(r, off + r.u16(p + uint32_t(i) * 2), rule.aheadSets[i])) return false;
            }
            p += uint32_t(aheadCount) * 2;
            const uint16_t seqCount = r.u16(p);
            p += 2;
            if (!r.ok() || !parseSeqLookups(r, p, seqCount, rule.recs)) return false;
            if (rule.recs.empty()) return false;
            lk.coverageBased = true;
            lk.rules.push_back(std::move(rule));
            return true;
        }
        default:
            return false;
    }
}

} // namespace

// GDEF 复用同一套 Coverage / ClassDef 字节解析
bool parseCoverageAt(const Reader& r, uint32_t off, CovTable& out) { return parseCoverage(r, off, out); }
bool parseClassDefAt(const Reader& r, uint32_t off, ClassDef& out) { return parseClassDef(r, off, out); }

bool gsubParse(const ByteBlock& data, uint32_t tableOff, uint32_t tableLen, GsubData& out, std::string* detail) {
    out = GsubData();
    out.tried = true;
    if (tableLen < 10) {
        out.note = "GSUB 表过短";
        if (detail) *detail = out.note;
        return false;
    }
    Reader r(data.data(), data.size());
    const uint16_t major = r.u16(tableOff);
    const uint16_t minor = r.u16(tableOff + 2);
    if (!r.ok() || major != 1) {
        out.note = "GSUB 版本不是 1.x";
        if (detail) *detail = out.note;
        return false;
    }
    const uint16_t scriptOff = r.u16(tableOff + 4);
    const uint16_t featureOff = r.u16(tableOff + 6);
    const uint16_t lookupOff = r.u16(tableOff + 8);
    if (!r.ok() || scriptOff == 0 || featureOff == 0 || lookupOff == 0) {
        out.note = "GSUB 子表偏移为 0";
        if (detail) *detail = out.note;
        return false;
    }
    (void)minor;

    // ---- FeatureList
    {
        const uint32_t base = tableOff + featureOff;
        const uint16_t count = r.u16(base);
        if (!r.ok() || count > 4096) return false;
        out.features.reserve(count);
        for (uint16_t i = 0; i < count; ++i) {
            const uint32_t rec = base + 2 + uint32_t(i) * 6;
            GsubData::Feature f;
            f.tag = r.u32(rec);
            const uint32_t ft = base + r.u16(rec + 4);
            if (!r.ok()) return false;
            const uint16_t lkCount = r.u16(ft + 2);
            if (!r.ok() || lkCount > 4096) return false;
            f.lookupIdx.resize(lkCount);
            for (uint16_t k = 0; k < lkCount; ++k) {
                f.lookupIdx[k] = r.u16(ft + 4 + uint32_t(k) * 2);
                if (!r.ok()) return false;
            }
            out.features.push_back(std::move(f));
        }
    }

    // ---- ScriptList
    {
        const uint32_t base = tableOff + scriptOff;
        const uint16_t count = r.u16(base);
        if (!r.ok() || count > 1024) return false;
        out.scripts.reserve(count);
        for (uint16_t i = 0; i < count; ++i) {
            const uint32_t rec = base + 2 + uint32_t(i) * 6;
            GsubData::Script sc;
            sc.tag = r.u32(rec);
            const uint32_t st = base + r.u16(rec + 4);
            if (!r.ok()) return false;
            const uint16_t defOff = r.u16(st);
            const uint16_t langCount = r.u16(st + 2);
            if (!r.ok()) return false;
            auto readLangSys = [&](uint32_t off, GsubData::LangSys& ls) {
                const uint16_t required = r.u16(off + 2);
                const uint16_t n = r.u16(off + 4);
                if (!r.ok() || n > 4096) return false;
                ls.required = required == 0xFFFF ? -1 : int(required);
                ls.featureIdx.resize(n);
                for (uint16_t k = 0; k < n; ++k) {
                    ls.featureIdx[k] = r.u16(off + 6 + uint32_t(k) * 2);
                    if (!r.ok()) return false;
                }
                return true;
            };
            if (defOff != 0) {
                if (!readLangSys(st + defOff, sc.def)) return false;
                sc.hasDefault = true;
            }
            for (uint16_t j = 0; j < langCount; ++j) {
                const uint32_t lrec = st + 4 + uint32_t(j) * 6;
                const uint32_t tag = r.u32(lrec);
                const uint32_t ls = st + r.u16(lrec + 4);
                if (!r.ok()) return false;
                GsubData::LangSys tmp;
                if (!readLangSys(ls, tmp)) return false;
                sc.langs[tag] = std::move(tmp);
            }
            out.scripts.push_back(std::move(sc));
        }
    }

    // ---- LookupList
    {
        const uint32_t base = tableOff + lookupOff;
        const uint16_t count = r.u16(base);
        if (!r.ok() || count > 8192) return false;
        out.lookups.resize(count);
        for (uint16_t i = 0; i < count; ++i) {
            const uint32_t lo = base + r.u16(base + 2 + uint32_t(i) * 2);
            if (!r.ok()) return false;
            if (!parseLookup(r, lo, out.lookups[i], 0)) {
                out.lookups[i] = LookupTable();
            }
        }
    }

    size_t usable = 0;
    for (const auto& lk : out.lookups) {
        if (lk.cov.ok || !lk.rules.empty()) ++usable;
    }
    out.loaded = usable > 0;
    if (!out.loaded) {
        out.note = "GSUB 里没有可用的替换 lookup";
        if (detail) *detail = out.note;
    }
    return out.loaded;
}

const GsubData::Feature* GsubData::feature(uint32_t tag) const {
    for (const Feature& f : features) {
        if (f.tag == tag) return &f;
    }
    return nullptr;
}

std::vector<uint16_t> GsubData::lookupOrder(uint32_t scriptTag, uint32_t langTag,
                                            const std::vector<uint32_t>& featureTags) const {
    const Script* sc = nullptr;
    for (const Script& s : scripts) {
        if (s.tag == scriptTag) {
            sc = &s;
            break;
        }
    }
    if (sc == nullptr) {
        for (const Script& s : scripts) {
            if (s.tag == makeTag('D', 'F', 'L', 'T')) {
                sc = &s;
                break;
            }
        }
    }
    if (sc == nullptr && !scripts.empty()) sc = &scripts.front();

    std::vector<uint16_t> enabled;
    if (sc != nullptr) {
        const LangSys* ls = nullptr;
        if (langTag != 0) {
            const auto it = sc->langs.find(langTag);
            if (it != sc->langs.end()) ls = &it->second;
        }
        if (ls == nullptr && sc->hasDefault) ls = &sc->def;
        if (ls == nullptr && !sc->langs.empty()) ls = &sc->langs.begin()->second;
        if (ls != nullptr) {
            if (ls->required >= 0) enabled.push_back(static_cast<uint16_t>(ls->required));
            enabled.insert(enabled.end(), ls->featureIdx.begin(), ls->featureIdx.end());
        }
    }
    if (enabled.empty()) {
        for (uint16_t i = 0; i < features.size(); ++i) enabled.push_back(i);
    }

    std::vector<uint16_t> lk;
    for (uint16_t fi : enabled) {
        if (fi >= features.size()) continue;
        const Feature& f = features[fi];
        if (std::find(featureTags.begin(), featureTags.end(), f.tag) == featureTags.end()) continue;
        lk.insert(lk.end(), f.lookupIdx.begin(), f.lookupIdx.end());
    }
    std::sort(lk.begin(), lk.end());
    lk.erase(std::unique(lk.begin(), lk.end()), lk.end());
    return lk;
}

} // namespace detail
} // namespace nfont
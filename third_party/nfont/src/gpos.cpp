#include "gpos_data.h"

#include "reader.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace nfont {
namespace detail {

namespace {

constexpr uint32_t tagKern = (uint32_t('k') << 24) | (uint32_t('e') << 16) | (uint32_t('r') << 8) | uint32_t('n');
constexpr uint32_t tagMark = (uint32_t('m') << 24) | (uint32_t('a') << 16) | (uint32_t('r') << 8) | uint32_t('k');
constexpr uint32_t tagMkmk = (uint32_t('m') << 24) | (uint32_t('k') << 16) | (uint32_t('m') << 8) | uint32_t('k');
constexpr uint32_t tagCurs = (uint32_t('c') << 24) | (uint32_t('u') << 16) | (uint32_t('r') << 8) | uint32_t('s');
constexpr uint32_t tagAbvm = (uint32_t('a') << 24) | (uint32_t('b') << 16) | (uint32_t('v') << 8) | uint32_t('m');
constexpr uint32_t tagBlwm = (uint32_t('b') << 24) | (uint32_t('l') << 16) | (uint32_t('w') << 8) | uint32_t('m');

bool isWantedFeature(uint32_t tag) {
    return tag == tagKern || tag == tagMark || tag == tagMkmk || tag == tagCurs || tag == tagAbvm || tag == tagBlwm;
}

// Coverage：把 gid 收集成升序数组
bool readCoverage(const Reader& r, uint32_t off, std::vector<uint32_t>& out) {
    out.clear();
    const uint16_t fmt = r.u16(off);
    if (!r.ok()) return false;
    if (fmt == 1) {
        const uint16_t n = r.u16(off + 2);
        out.reserve(n);
        for (uint16_t i = 0; i < n; ++i) out.push_back(r.u16(off + 4 + uint32_t(i) * 2));
    } else if (fmt == 2) {
        const uint16_t n = r.u16(off + 2);
        for (uint16_t i = 0; i < n; ++i) {
            const uint16_t first = r.u16(off + 4 + uint32_t(i) * 6);
            const uint16_t last = r.u16(off + 6 + uint32_t(i) * 6);
            if (last < first) continue;
            for (uint32_t g = first; g <= last && out.size() < 200000; ++g) out.push_back(g);
        }
    } else {
        return false;
    }
    if (!r.ok()) return false;
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return true;
}

// ClassDef：class2[gid] = class
bool readClassDef(const Reader& r, uint32_t off, uint16_t numGlyphs, std::vector<uint16_t>& out) {
    out.assign(numGlyphs, 0);
    const uint16_t fmt = r.u16(off);
    if (!r.ok()) return false;
    if (fmt == 1) {
        const uint16_t start = r.u16(off + 2);
        const uint16_t n = r.u16(off + 4);
        for (uint16_t i = 0; i < n; ++i) {
            const uint32_t g = uint32_t(start) + i;
            if (g >= numGlyphs) break;
            out[g] = r.u16(off + 6 + uint32_t(i) * 2);
        }
    } else if (fmt == 2) {
        const uint16_t n = r.u16(off + 2);
        for (uint16_t i = 0; i < n; ++i) {
            const uint16_t first = r.u16(off + 4 + uint32_t(i) * 6);
            const uint16_t last = r.u16(off + 6 + uint32_t(i) * 6);
            const uint16_t cls = r.u16(off + 8 + uint32_t(i) * 6);
            for (uint32_t g = first; g <= last && g < numGlyphs; ++g) out[g] = cls;
        }
    } else {
        return false;
    }
    return r.ok();
}

// ValueRecord 里各字段占 2 字节，按 valueFormat 逐位累加
struct ValueFormat {
    uint16_t bits = 0;
    int size() const {
        int n = 0;
        for (int b = 0; b < 8; ++b) {
            if (bits & (1u << b)) n += 2;
        }
        return n;
    }
};

// 读出 value 的 xAdvance（bit2）
int16_t readValue(const Reader& r, uint32_t off, const ValueFormat& f, int16_t* xAdvance) {
    int16_t adv = 0;
    int p = 0;
    for (int b = 0; b < 8; ++b) {
        if (!(f.bits & (1u << b))) continue;
        const int16_t v = r.i16(off + uint32_t(p));
        if (b == 2) adv = v;
        p += 2;
    }
    if (xAdvance) *xAdvance = adv;
    return adv;
}

// Anchor 1/2/3 的前 6 字节都是 x/y，后面的轮廓点、device 表这里不用
bool readAnchor(const Reader& r, uint32_t off, GposAnchor& a) {
    a = GposAnchor();
    if (off == 0) return false;
    const uint16_t fmt = r.u16(off);
    if (!r.ok() || fmt < 1 || fmt > 3) return false;
    a.x = r.i16(off + 2);
    a.y = r.i16(off + 4);
    if (!r.ok()) return false;
    a.valid = true;
    return true;
}

bool parsePairPos(const Reader& r, uint32_t sub, uint16_t numGlyphs, GposLookup& lk) {
    const uint16_t fmt = r.u16(sub);
    if (!r.ok()) return false;
    if (fmt == 1) {
        const uint32_t coverageOff = sub + r.u16(sub + 2);
        ValueFormat f1, f2;
        f1.bits = r.u16(sub + 4);
        f2.bits = r.u16(sub + 6);
        const uint16_t pairSetCount = r.u16(sub + 8);
        if (!r.ok()) return false;
        if (!readCoverage(r, coverageOff, lk.coverage)) return false;
        lk.format = 2;
        lk.pairSets.resize(pairSetCount);
        const uint32_t base = sub + 10;
        for (uint16_t i = 0; i < pairSetCount; ++i) {
            const uint32_t ps = sub + r.u16(base + uint32_t(i) * 2);
            const uint16_t n = r.u16(ps);
            if (!r.ok()) return false;
            GposPairSet& set = lk.pairSets[i];
            set.pairs.reserve(n);
            uint32_t p = ps + 2;
            for (uint16_t k = 0; k < n; ++k) {
                const uint16_t second = r.u16(p);
                p += 2;
                int16_t adv = 0;
                readValue(r, p, f1, &adv);
                p += uint32_t(f1.size());
                p += uint32_t(f2.size());  // 跳过 value2（只关心前一个字形的推进）
                if (!r.ok()) return false;
                set.pairs.emplace_back(second, adv);
            }
            std::sort(set.pairs.begin(), set.pairs.end(),
                      [](const auto& a, const auto& b) { return a.first < b.first; });
        }
        return true;
    }
    if (fmt == 2) {
        const uint32_t coverageOff = sub + r.u16(sub + 2);
        ValueFormat f1, f2;
        f1.bits = r.u16(sub + 4);
        f2.bits = r.u16(sub + 6);
        const uint32_t classDef1Off = sub + r.u16(sub + 8);
        const uint32_t classDef2Off = sub + r.u16(sub + 10);
        const uint16_t c1 = r.u16(sub + 12);
        const uint16_t c2 = r.u16(sub + 14);
        if (!r.ok()) return false;
        if (!readCoverage(r, coverageOff, lk.coverage)) return false;
        if (!readClassDef(r, classDef1Off, numGlyphs, lk.class1)) return false;
        if (!readClassDef(r, classDef2Off, numGlyphs, lk.class2)) return false;
        lk.class1Count = c1;
        lk.class2Count = c2;
        lk.classMatrix.assign(size_t(c1) * c2, 0);
        uint32_t p = sub + 16;
        for (uint16_t i = 0; i < c1; ++i) {
            for (uint16_t j = 0; j < c2; ++j) {
                int16_t adv = 0;
                readValue(r, p, f1, &adv);
                lk.classMatrix[size_t(i) * c2 + j] = adv;
                p += uint32_t(f1.size()) + uint32_t(f2.size());
            }
        }
        if (!r.ok()) return false;
        lk.format = 2;
        return true;
    }
    return false;
}

// MarkArray：markCount + MarkRecord{class, anchorOffset}
bool parseMarkArray(const Reader& r, uint32_t off, GposMarkLookup& lk) {
    const uint16_t n = r.u16(off);
    if (!r.ok() || n > 8192) return false;
    lk.markClass.assign(n, 0);
    lk.markAnchor.assign(n, GposAnchor());
    for (uint16_t i = 0; i < n; ++i) {
        const uint32_t rec = off + 2 + uint32_t(i) * 4;
        const uint16_t cls = r.u16(rec);
        const uint32_t aoff = off + r.u16(rec + 2);
        if (!r.ok()) return false;
        lk.markClass[i] = cls;
        readAnchor(r, aoff, lk.markAnchor[i]);
    }
    return r.ok();
}

// BaseArray / Mark2Array：count + 每条记录 classCount 个锚点偏移
bool parseAnchorMatrix(const Reader& r, uint32_t off, uint16_t classCount, std::vector<std::vector<GposAnchor>>& out) {
    const uint16_t n = r.u16(off);
    if (!r.ok() || n > 8192 || classCount > 256) return false;
    out.assign(n, std::vector<GposAnchor>(classCount));
    for (uint16_t i = 0; i < n; ++i) {
        for (uint16_t c = 0; c < classCount; ++c) {
            const uint32_t rec = off + 2 + (uint32_t(i) * classCount + c) * 2;
            const uint32_t aoff = off + r.u16(rec);
            if (!r.ok()) return false;
            readAnchor(r, aoff, out[i][c]);
        }
    }
    return r.ok();
}

// LigatureArray：count + LigatureAttach{componentCount, ComponentRecord[各 classCount 个锚点]}
bool parseLigatureArray(const Reader& r, uint32_t off, uint16_t classCount,
                        std::vector<std::vector<std::vector<GposAnchor>>>& out) {
    const uint16_t n = r.u16(off);
    if (!r.ok() || n > 8192 || classCount > 256) return false;
    out.assign(n, {});
    for (uint16_t i = 0; i < n; ++i) {
        const uint32_t attach = off + r.u16(off + 2 + uint32_t(i) * 2);
        const uint16_t comps = r.u16(attach);
        if (!r.ok() || comps > 256) return false;
        out[i].assign(comps, std::vector<GposAnchor>(classCount));
        for (uint16_t c = 0; c < comps; ++c) {
            for (uint16_t k = 0; k < classCount; ++k) {
                const uint32_t rec = attach + 2 + (uint32_t(c) * classCount + k) * 2;
                const uint32_t aoff = attach + r.u16(rec);
                if (!r.ok()) return false;
                readAnchor(r, aoff, out[i][c][k]);
            }
        }
    }
    return r.ok();
}

bool parseMarkBase(const Reader& r, uint32_t sub, GposMarkLookup& lk) {
    if (r.u16(sub) != 1) return false;
    const uint32_t markCovOff = sub + r.u16(sub + 2);
    const uint32_t baseCovOff = sub + r.u16(sub + 4);
    lk.markClassCount = r.u16(sub + 6);
    const uint32_t markArrayOff = sub + r.u16(sub + 8);
    const uint32_t baseArrayOff = sub + r.u16(sub + 10);
    if (!r.ok() || lk.markClassCount == 0) return false;
    if (!readCoverage(r, markCovOff, lk.markCov)) return false;
    if (!readCoverage(r, baseCovOff, lk.baseCov)) return false;
    if (!parseMarkArray(r, markArrayOff, lk)) return false;
    if (!parseAnchorMatrix(r, baseArrayOff, lk.markClassCount, lk.baseAnchors)) return false;
    lk.kind = 4;
    return lk.markCov.size() == lk.markClass.size() && lk.baseCov.size() == lk.baseAnchors.size();
}

bool parseMarkLig(const Reader& r, uint32_t sub, GposMarkLookup& lk) {
    if (r.u16(sub) != 1) return false;
    const uint32_t markCovOff = sub + r.u16(sub + 2);
    const uint32_t ligCovOff = sub + r.u16(sub + 4);
    lk.markClassCount = r.u16(sub + 6);
    const uint32_t markArrayOff = sub + r.u16(sub + 8);
    const uint32_t ligArrayOff = sub + r.u16(sub + 10);
    if (!r.ok() || lk.markClassCount == 0) return false;
    if (!readCoverage(r, markCovOff, lk.markCov)) return false;
    if (!readCoverage(r, ligCovOff, lk.baseCov)) return false;
    if (!parseMarkArray(r, markArrayOff, lk)) return false;
    if (!parseLigatureArray(r, ligArrayOff, lk.markClassCount, lk.ligAnchors)) return false;
    lk.kind = 5;
    return lk.markCov.size() == lk.markClass.size();
}

bool parseMarkMark(const Reader& r, uint32_t sub, GposMarkLookup& lk) {
    if (r.u16(sub) != 1) return false;
    const uint32_t mark1CovOff = sub + r.u16(sub + 2);
    const uint32_t mark2CovOff = sub + r.u16(sub + 4);
    lk.markClassCount = r.u16(sub + 6);
    const uint32_t mark1ArrayOff = sub + r.u16(sub + 8);
    const uint32_t mark2ArrayOff = sub + r.u16(sub + 10);
    if (!r.ok() || lk.markClassCount == 0) return false;
    if (!readCoverage(r, mark1CovOff, lk.markCov)) return false;
    if (!readCoverage(r, mark2CovOff, lk.baseCov)) return false;
    if (!parseMarkArray(r, mark1ArrayOff, lk)) return false;
    if (!parseAnchorMatrix(r, mark2ArrayOff, lk.markClassCount, lk.baseAnchors)) return false;
    lk.kind = 6;
    return lk.markCov.size() == lk.markClass.size() && lk.baseCov.size() == lk.baseAnchors.size();
}

bool parseCursive(const Reader& r, uint32_t sub, GposMarkLookup& lk) {
    if (r.u16(sub) != 1) return false;
    const uint32_t covOff = sub + r.u16(sub + 2);
    const uint16_t n = r.u16(sub + 4);
    if (!r.ok() || n > 8192) return false;
    if (!readCoverage(r, covOff, lk.baseCov)) return false;
    if (lk.baseCov.size() < n) return false;
    lk.entry.assign(n, GposAnchor());
    lk.exitAnchor.assign(n, GposAnchor());
    for (uint16_t i = 0; i < n; ++i) {
        const uint32_t rec = sub + 6 + uint32_t(i) * 4;
        const uint32_t entryOff = sub + r.u16(rec);
        const uint32_t exitOff = sub + r.u16(rec + 2);
        if (!r.ok()) return false;
        readAnchor(r, entryOff, lk.entry[i]);
        readAnchor(r, exitOff, lk.exitAnchor[i]);
    }
    lk.kind = 3;
    return true;
}

// Lookup 里的子表：Type 9 先解包，再按真实类型分发
bool parseLookup(const Reader& r, uint32_t lookupOff, uint16_t numGlyphs, GposData& out, int depth) {
    if (depth > 3) return false;
    const uint16_t type = r.u16(lookupOff);
    const uint16_t subCount = r.u16(lookupOff + 4);
    if (!r.ok()) return false;
    bool any = false;
    const uint32_t base = lookupOff + 6;
    for (uint16_t i = 0; i < subCount; ++i) {
        uint32_t sub = lookupOff + r.u16(base + uint32_t(i) * 2);
        if (!r.ok()) return false;
        uint16_t realType = type;
        if (type == 9) {
            realType = r.u16(sub + 2);
            sub = sub + r.u32(sub + 4);
            if (!r.ok()) return false;
        }
        switch (realType) {
            case 2: {
                GposLookup lk;
                if (!parsePairPos(r, sub, numGlyphs, lk)) continue;
                if (lk.format == 2 && !lk.coverage.empty()) {
                    out.lookups.push_back(std::move(lk));
                    any = true;
                }
                break;
            }
            case 3:
            case 4:
            case 5:
            case 6: {
                GposMarkLookup lk;
                bool ok = false;
                if (realType == 3) ok = parseCursive(r, sub, lk);
                else if (realType == 4) ok = parseMarkBase(r, sub, lk);
                else if (realType == 5) ok = parseMarkLig(r, sub, lk);
                else ok = parseMarkMark(r, sub, lk);
                if (ok) {
                    out.marks.push_back(std::move(lk));
                    any = true;
                }
                break;
            }
            default:
                break;
        }
    }
    return any;
}

// 遍历所有脚本的所有 langsys，收集 kern / mark / mkmk / curs 特性引用的 lookup
void collectLookups(const Reader& r, uint32_t scriptListOff, uint32_t featureListOff, uint32_t lookupListOff,
                    uint16_t numGlyphs, GposData& out) {
    const uint16_t scriptCount = r.u16(scriptListOff);
    if (!r.ok()) return;
    const uint16_t featureCount = r.u16(featureListOff);
    const uint16_t lookupCount = r.u16(lookupListOff);
    if (!r.ok()) return;

    std::vector<uint16_t> lookupIdx;
    auto addFeature = [&](uint16_t fi) {
        if (fi >= featureCount) return;
        const uint32_t fr = featureListOff + 2 + uint32_t(fi) * 6;
        const uint32_t tag = r.u32(fr);
        if (!r.ok() || !isWantedFeature(tag)) return;
        const uint32_t feat = featureListOff + r.u16(fr + 4);
        const uint16_t n = r.u16(feat + 2);
        for (uint16_t k = 0; k < n; ++k) {
            const uint16_t li = r.u16(feat + 4 + uint32_t(k) * 2);
            if (r.ok() && li < lookupCount) lookupIdx.push_back(li);
        }
    };
    auto addLangSys = [&](uint32_t ls) {
        if (ls == 0) return;
        const uint16_t req = r.u16(ls + 2);
        const uint16_t n = r.u16(ls + 4);
        if (!r.ok()) return;
        if (req != 0xFFFF) addFeature(req);
        for (uint16_t i = 0; i < n; ++i) addFeature(r.u16(ls + 6 + uint32_t(i) * 2));
    };

    for (uint16_t i = 0; i < scriptCount; ++i) {
        const uint32_t rec = scriptListOff + 2 + uint32_t(i) * 6;
        const uint32_t script = scriptListOff + r.u16(rec + 4);
        if (!r.ok()) return;
        const uint16_t defOff = r.u16(script);
        if (defOff != 0) addLangSys(script + defOff);
        const uint16_t langCount = r.u16(script + 2);
        for (uint16_t j = 0; j < langCount; ++j) {
            const uint32_t lrec = script + 4 + uint32_t(j) * 6;
            addLangSys(script + r.u16(lrec + 4));
        }
    }

    std::sort(lookupIdx.begin(), lookupIdx.end());
    lookupIdx.erase(std::unique(lookupIdx.begin(), lookupIdx.end()), lookupIdx.end());
    for (uint16_t li : lookupIdx) {
        parseLookup(r, lookupListOff + r.u16(lookupListOff + 2 + uint32_t(li) * 2), numGlyphs, out, 0);
    }
}

} // namespace

bool gposParse(const ByteBlock& data, uint32_t tableOff, uint32_t tableLen, uint16_t numGlyphs, GposData& out) {
    out.tried = true;
    out.loaded = false;
    out.lookups.clear();
    out.marks.clear();
    out.note.clear();
    if (tableLen < 10) {
        out.note = "GPOS 表过短";
        return false;
    }
    Reader r(data.data(), data.size());
    const uint16_t major = r.u16(tableOff);
    if (!r.ok() || major != 1) {
        out.note = "GPOS 版本不是 1.x";
        return false;
    }
    const uint16_t scriptListOff = r.u16(tableOff + 4);
    const uint16_t featureListOff = r.u16(tableOff + 6);
    const uint16_t lookupListOff = r.u16(tableOff + 8);
    if (!r.ok()) return false;
    if (scriptListOff == 0 || featureListOff == 0 || lookupListOff == 0) {
        out.note = "GPOS 子表偏移为 0";
        return false;
    }
    collectLookups(r, tableOff + scriptListOff, tableOff + featureListOff, tableOff + lookupListOff, numGlyphs, out);
    out.loaded = !out.empty();
    if (!out.loaded) out.note = "GPOS 里没有可用的 kern / mark / cursive";
    return out.loaded;
}

int gposKerning(const GposData& gpos, uint16_t left, uint16_t right) {
    for (const GposLookup& lk : gpos.lookups) {
        if (lk.format != 2) continue;
        if (!std::binary_search(lk.coverage.begin(), lk.coverage.end(), uint32_t(left))) continue;
        if (!lk.pairSets.empty()) {
            const auto idx = size_t(std::lower_bound(lk.coverage.begin(), lk.coverage.end(), uint32_t(left)) -
                                    lk.coverage.begin());
            if (idx >= lk.pairSets.size()) continue;
            const GposPairSet& set = lk.pairSets[idx];
            const auto it = std::lower_bound(set.pairs.begin(), set.pairs.end(), right,
                                             [](const std::pair<uint16_t, int16_t>& a, uint16_t b) {
                                                 return a.first < b;
                                             });
            if (it != set.pairs.end() && it->first == right) return it->second;
        } else if (!lk.classMatrix.empty() && left < lk.class1.size() && right < lk.class2.size()) {
            const uint16_t c1 = lk.class1[left];
            const uint16_t c2 = lk.class2[right];
            if (c1 < lk.class1Count && c2 < lk.class2Count) {
                const int v = lk.classMatrix[size_t(c1) * lk.class2Count + c2];
                if (v != 0) return v;
            }
        }
    }
    return 0;
}

bool gposIsMark(const GposData& gpos, uint16_t gid) {
    for (const GposMarkLookup& lk : gpos.marks) {
        if (lk.kind == 3) continue;
        if (std::binary_search(lk.markCov.begin(), lk.markCov.end(), uint32_t(gid))) return true;
    }
    return false;
}

bool gposMarkAttach(const GposData& gpos, uint16_t mark, uint16_t base, bool markToMark, int32_t& dx, int32_t& dy) {
    for (const GposMarkLookup& lk : gpos.marks) {
        if (markToMark ? lk.kind != 6 : (lk.kind != 4 && lk.kind != 5)) continue;
        const auto mi = std::lower_bound(lk.markCov.begin(), lk.markCov.end(), uint32_t(mark));
        if (mi == lk.markCov.end() || *mi != mark) continue;
        const auto bi = std::lower_bound(lk.baseCov.begin(), lk.baseCov.end(), uint32_t(base));
        if (bi == lk.baseCov.end() || *bi != base) continue;
        const size_t m = size_t(mi - lk.markCov.begin());
        const size_t b = size_t(bi - lk.baseCov.begin());
        if (m >= lk.markAnchor.size() || !lk.markAnchor[m].valid) continue;
        const uint16_t cls = m < lk.markClass.size() ? lk.markClass[m] : 0;
        if (cls >= lk.markClassCount) continue;

        const GposAnchor* baseAnchor = nullptr;
        if (lk.kind == 4 || lk.kind == 6) {
            if (b >= lk.baseAnchors.size() || cls >= lk.baseAnchors[b].size()) continue;
            baseAnchor = &lk.baseAnchors[b][cls];
        } else {  // 连字：先按第一个部件的锚点贴
            if (b >= lk.ligAnchors.size() || lk.ligAnchors[b].empty()) continue;
            const auto& comp = lk.ligAnchors[b][0];
            if (cls >= comp.size()) continue;
            baseAnchor = &comp[cls];
        }
        if (baseAnchor == nullptr || !baseAnchor->valid) continue;
        dx = int32_t(baseAnchor->x) - int32_t(lk.markAnchor[m].x);
        dy = int32_t(baseAnchor->y) - int32_t(lk.markAnchor[m].y);
        return true;
    }
    return false;
}

bool gposCursive(const GposData& gpos, uint16_t first, uint16_t second, int32_t& dx) {
    for (const GposMarkLookup& lk : gpos.marks) {
        if (lk.kind != 3) continue;
        const auto fi = std::lower_bound(lk.baseCov.begin(), lk.baseCov.end(), uint32_t(first));
        if (fi == lk.baseCov.end() || *fi != first) continue;
        const auto si = std::lower_bound(lk.baseCov.begin(), lk.baseCov.end(), uint32_t(second));
        if (si == lk.baseCov.end() || *si != second) continue;
        const size_t a = size_t(fi - lk.baseCov.begin());
        const size_t b = size_t(si - lk.baseCov.begin());
        if (a >= lk.exitAnchor.size() || b >= lk.entry.size()) continue;
        if (!lk.exitAnchor[a].valid || !lk.entry[b].valid) continue;
        dx = int32_t(lk.exitAnchor[a].x) - int32_t(lk.entry[b].x);
        return true;
    }
    return false;
}

} // namespace detail
} // namespace nfont
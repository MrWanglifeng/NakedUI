#include "var_data.h"

#include "reader.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace nfont {
namespace detail {

namespace {

constexpr uint16_t kMaxAxis = 64;
constexpr uint16_t kMaxTupleCount = 4096;

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

std::string tagToString(uint32_t tag) {
    char s[5] = {char(tag >> 24), char(tag >> 16), char(tag >> 8), char(tag), 0};
    for (int i = 0; i < 4; ++i) {
        if (s[i] < 32 || s[i] > 126) s[i] = '?';
    }
    return std::string(s);
}

uint32_t stringToTag(const std::string& s) {
    uint32_t tag = 0;
    for (int i = 0; i < 4; ++i) tag = (tag << 8) | uint32_t(i < int(s.size()) ? uint8_t(s[size_t(i)]) : ' ');
    return tag;
}

// ---------------------------------------------------------------- ItemVariationStore

bool parseIvStore(const Reader& r, uint32_t off, IvStore& out) {
    const uint16_t fmt = r.u16(off);
    if (!r.ok() || fmt != 1) return false;
    const uint32_t regionListOff = off + r.u32(off + 2);
    const uint16_t dataCount = r.u16(off + 6);
    if (!r.ok() || dataCount == 0 || dataCount > 4096) return false;

    // RegionList
    out.axisCount = r.u16(regionListOff);
    const uint16_t regionCount = r.u16(regionListOff + 2);
    if (!r.ok() || out.axisCount == 0 || out.axisCount > kMaxAxis || regionCount > 4096) return false;
    out.regions.resize(regionCount);
    uint32_t p = regionListOff + 4;
    for (uint16_t i = 0; i < regionCount; ++i) {
        out.regions[i].axes.resize(out.axisCount);
        for (uint16_t a = 0; a < out.axisCount; ++a) {
            out.regions[i].axes[a].start = r.f2dot14(p);
            out.regions[i].axes[a].peak = r.f2dot14(p + 2);
            out.regions[i].axes[a].end = r.f2dot14(p + 4);
            p += 6;
        }
    }
    if (!r.ok()) return false;

    out.datas.resize(dataCount);
    for (uint16_t i = 0; i < dataCount; ++i) {
        const uint32_t d = off + r.u32(off + 8 + uint32_t(i) * 4);
        const uint16_t itemCount = r.u16(d);
        const uint16_t wordDeltaCount = r.u16(d + 2);
        const uint16_t regionIndexCount = r.u16(d + 4);
        if (!r.ok() || regionIndexCount > 4096) return false;
        IvStore::Data& dd = out.datas[i];
        dd.longWords = (wordDeltaCount & 0x8000u) != 0;
        dd.wordCount = static_cast<uint16_t>(wordDeltaCount & 0x7FFFu);
        dd.regionIndexes.resize(regionIndexCount);
        uint32_t q = d + 6;
        for (uint16_t k = 0; k < regionIndexCount; ++k) {
            dd.regionIndexes[k] = r.u16(q);
            q += 2;
        }
        const uint16_t wordSize = dd.longWords ? 4 : 2;
        dd.rows.resize(itemCount);
        for (uint16_t row = 0; row < itemCount; ++row) {
            dd.rows[row].resize(regionIndexCount);
            for (uint16_t k = 0; k < regionIndexCount; ++k) {
                if (k < dd.wordCount) {
                    dd.rows[row][k] = dd.longWords ? r.i32(q) : int32_t(r.i16(q));
                    q += wordSize;
                } else {
                    dd.rows[row][k] = int32_t(r.i8(q));
                    q += 1;
                }
            }
        }
        if (!r.ok()) return false;
    }
    return true;
}

// 单个 region 在给定归一化坐标下的标量
float regionScalar(const VarRegion& reg, const std::vector<float>& coords) {
    float s = 1.f;
    for (size_t a = 0; a < reg.axes.size() && a < coords.size(); ++a) {
        const VarRegionAxis& ax = reg.axes[a];
        const float c = coords[a];
        if (ax.peak == 0.f) continue;  // 该轴不参与
        if (c == ax.peak) continue;
        if (c <= ax.start || c >= ax.end) return 0.f;
        if (c < ax.peak) {
            const float den = ax.peak - ax.start;
            s *= den == 0.f ? 0.f : (c - ax.start) / den;
        } else {
            const float den = ax.end - ax.peak;
            s *= den == 0.f ? 0.f : (ax.end - c) / den;
        }
    }
    return s;
}

float ivDelta(const IvStore& store, const std::vector<float>& coords, uint16_t outer, uint16_t inner) {
    if (outer >= store.datas.size()) return 0.f;
    const IvStore::Data& d = store.datas[outer];
    if (inner >= d.rows.size()) return 0.f;
    float sum = 0.f;
    const std::vector<int32_t>& row = d.rows[inner];
    for (size_t k = 0; k < row.size() && k < d.regionIndexes.size(); ++k) {
        const uint16_t ri = d.regionIndexes[k];
        if (ri >= store.regions.size()) continue;
        const float s = regionScalar(store.regions[ri], coords);
        if (s != 0.f) sum += float(row[k]) * s;
    }
    return sum;
}

// DeltaSetIndexMap
void parseDeltaSetIndexMap(const Reader& r, uint32_t off, uint16_t numGlyphs, std::vector<uint32_t>& out) {
    out.clear();
    if (off == 0) return;
    const uint8_t fmt = r.u8(off);
    if (!r.ok()) return;
    const uint8_t entryFormat = r.u8(off + 1);
    uint32_t mapCount = 0;
    uint32_t p = 0;
    if (fmt == 0) {
        mapCount = r.u16(off + 2);
        p = off + 4;
    } else if (fmt == 1) {
        mapCount = r.u32(off + 2);
        p = off + 6;
    } else {
        return;
    }
    if (!r.ok() || mapCount == 0 || mapCount > 200000) return;
    const uint8_t entrySize = uint8_t(((entryFormat >> 4) & 0x3) + 1);
    const int innerBits = (entryFormat & 0x0F) + 1;
    out.reserve(mapCount);
    for (uint32_t i = 0; i < mapCount; ++i) {
        uint32_t v = 0;
        for (uint8_t b = 0; b < entrySize; ++b) v = (v << 8) | r.u8(p + i * entrySize + b);
        const uint32_t inner = v & ((1u << innerBits) - 1u);
        const uint32_t outer = v >> innerBits;
        out.push_back((outer << 16) | inner);
    }
    if (!r.ok()) out.clear();
    (void)numGlyphs;
}

// ---------------------------------------------------------------- gvar 打包增量

// 读取"打包点数"列表；返回 false 表示格式错误
bool readPackedPoints(const Reader& r, uint32_t& p, uint32_t totalPoints, std::vector<uint16_t>& out) {
    out.clear();
    uint8_t b = r.u8(p++);
    if (!r.ok()) return false;
    uint32_t count = b;
    if (b & 0x80) {
        b = r.u8(p++);
        count = ((count & 0x7Fu) << 8) | b;
    }
    if (count == 0) {
        // 计数为 0 表示"所有点"
        out.resize(totalPoints);
        for (uint32_t i = 0; i < totalPoints; ++i) out[i] = static_cast<uint16_t>(i);
        return r.ok();
    }
    if (count > totalPoints) return false;
    out.reserve(count);
    uint32_t last = 0;
    while (out.size() < count) {
        const uint8_t ctrl = r.u8(p++);
        const uint32_t n = (ctrl & 0x7Fu) + 1u;
        const bool words = (ctrl & 0x80u) != 0;
        for (uint32_t i = 0; i < n && out.size() < count; ++i) {
            const uint32_t v = words ? r.u16(p) : r.u8(p);
            p += words ? 2u : 1u;
            last += v;
            if (last >= totalPoints) return false;
            out.push_back(static_cast<uint16_t>(last));
        }
    }
    return r.ok();
}

// 读取"打包增量"：输出 values（长度 = count），支持 ZERO 运行
bool readPackedDeltas(const Reader& r, uint32_t& p, uint32_t count, std::vector<float>& out) {
    out.assign(count, 0.f);
    uint32_t i = 0;
    while (i < count) {
        const uint8_t ctrl = r.u8(p++);
        if (!r.ok()) return false;
        const bool zero = (ctrl & 0x80u) != 0;
        const bool words = (ctrl & 0x40u) != 0;
        const uint32_t n = (ctrl & 0x3Fu) + 1u;
        if (zero) {
            for (uint32_t k = 0; k < n && i < count; ++k, ++i) out[i] = 0.f;
        } else if (words) {
            for (uint32_t k = 0; k < n && i < count; ++k, ++i) {
                out[i] = float(r.i16(p));
                p += 2;
            }
        } else {
            for (uint32_t k = 0; k < n && i < count; ++k, ++i) {
                out[i] = float(r.i8(p));
                p += 1;
            }
        }
    }
    return r.ok();
}

// ---------------------------------------------------------------- IUP

// 对单条轮廓做 IUP：把已给增量的点之间的未给点补齐
void iupContour(const std::vector<uint16_t>& contourPts, std::vector<bool>& touched, std::vector<float>& dx,
                std::vector<float>& dy, const std::vector<float>& origX, const std::vector<float>& origY) {
    if (contourPts.empty()) return;
    const size_t n = contourPts.size();
    size_t firstTouched = n;
    size_t touchedCount = 0;
    for (size_t i = 0; i < n; ++i) {
        if (touched[contourPts[i]]) {
            if (firstTouched == n) firstTouched = i;
            ++touchedCount;
        }
    }
    if (touchedCount == 0) return;  // 全部为 0，本来就对
    if (touchedCount == n) return;

    for (size_t i = 0; i < n; ++i) {
        if (touched[contourPts[i]]) continue;
        // 找前后相邻的已给点
        size_t prevI = i;
        for (size_t k = 1; k <= n; ++k) {
            const size_t j = (i + n - k) % n;
            if (touched[contourPts[j]]) {
                prevI = j;
                break;
            }
        }
        size_t nextI = i;
        for (size_t k = 1; k <= n; ++k) {
            const size_t j = (i + k) % n;
            if (touched[contourPts[j]]) {
                nextI = j;
                break;
            }
        }
        const uint16_t pIdx = contourPts[i];
        const uint16_t pp = contourPts[prevI];
        const uint16_t pn = contourPts[nextI];
        const float v0x = origX[pp], v1x = origX[pIdx], v2x = origX[pn];
        const float v0y = origY[pp], v1y = origY[pIdx], v2y = origY[pn];
        const float d0x = dx[pp], d2x = dx[pn];
        const float d0y = dy[pp], d2y = dy[pn];

        auto interp = [](float a0, float a1, float a2, float d0, float d2) -> float {
            if (a0 == a2) return (d0 + d2) * 0.5f;
            float t = (a1 - a0) / (a2 - a0);
            // 点落在两个已给点的区间外时按就近取值，避免比值爆炸（曲线端点的常见情形）
            if (t < 0.f) t = 0.f;
            if (t > 1.f) t = 1.f;
            return d0 + (d2 - d0) * t;
        };
        // x 方向：只在 x 有区分时插值，否则取两者相同值
        if (d0x == d2x) {
            dx[pIdx] = d0x;
        } else if (v0x == v2x) {
            dx[pIdx] = (d0x + d2x) * 0.5f;
        } else {
            dx[pIdx] = interp(v0x, v1x, v2x, d0x, d2x);
        }
        if (d0y == d2y) {
            dy[pIdx] = d0y;
        } else if (v0y == v2y) {
            dy[pIdx] = (d0y + d2y) * 0.5f;
        } else {
            dy[pIdx] = interp(v0y, v1y, v2y, d0y, d2y);
        }
        touched[pIdx] = true;
    }
}

struct TupleHeader {
    std::vector<float> peak;
    std::vector<float> start;
    std::vector<float> end;
    bool hasIntermediate = false;
    bool embeddedPeak = false;
    bool privatePoints = false;
    uint32_t dataSize = 0;
};

float tupleScalar(const TupleHeader& th, const std::vector<float>& coords) {
    float s = 1.f;
    const size_t axisCount = coords.size();
    for (size_t a = 0; a < axisCount; ++a) {
        const float peak = a < th.peak.size() ? th.peak[a] : 0.f;
        if (peak == 0.f) continue;
        const float c = coords[a];
        if (c == peak) continue;
        const float start = th.hasIntermediate && a < th.start.size() ? th.start[a] : std::min(0.f, peak);
        const float end = th.hasIntermediate && a < th.end.size() ? th.end[a] : std::max(0.f, peak);
        if (c <= start || c >= end) return 0.f;
        if (c < peak) {
            const float den = peak - start;
            s *= den == 0.f ? 0.f : (c - start) / den;
        } else {
            const float den = end - peak;
            s *= den == 0.f ? 0.f : (end - c) / den;
        }
    }
    return s;
}

} // namespace

// ---------------------------------------------------------------- fvar / avar / gvar / HVAR

void varSetCoords(VarData& v, const std::vector<AxisValue>& settings) {
    if (!v.loaded) return;
    const size_t n = v.axes.size();
    v.userValues.assign(n, 0.f);
    v.coords.assign(n, 0.f);
    for (size_t i = 0; i < n; ++i) v.userValues[i] = v.axes[i].defaultValue;
    for (const AxisValue& s : settings) {
        const uint32_t tag = stringToTag(s.tag);
        for (size_t i = 0; i < n; ++i) {
            if (stringToTag(v.axes[i].tag) != tag) continue;
            v.userValues[i] = clampf(s.value, v.axes[i].minValue, v.axes[i].maxValue);
        }
    }
    // 用户值 → 归一化 → avar
    for (size_t i = 0; i < n; ++i) {
        const VariationAxis& ax = v.axes[i];
        const float val = v.userValues[i];
        float norm = 0.f;
        if (val < ax.defaultValue) {
            const float den = ax.defaultValue - ax.minValue;
            norm = den == 0.f ? 0.f : (val - ax.defaultValue) / den;
        } else if (val > ax.defaultValue) {
            const float den = ax.maxValue - ax.defaultValue;
            norm = den == 0.f ? 0.f : (val - ax.defaultValue) / den;
        }
        norm = clampf(norm, -1.f, 1.f);
        if (i < v.avarMaps.size() && !v.avarMaps[i].empty()) {
            const auto& map = v.avarMaps[i];
            float mapped = norm;
            if (norm <= map.front().first) {
                mapped = map.front().second;
            } else if (norm >= map.back().first) {
                mapped = map.back().second;
            } else {
                for (size_t k = 1; k < map.size(); ++k) {
                    if (norm <= map[k].first) {
                        const float x0 = map[k - 1].first, y0 = map[k - 1].second;
                        const float x1 = map[k].first, y1 = map[k].second;
                        mapped = (x1 == x0) ? y1 : y0 + (y1 - y0) * (norm - x0) / (x1 - x0);
                        break;
                    }
                }
            }
            norm = clampf(mapped, -1.f, 1.f);
        }
        v.coords[i] = norm;
    }
}

bool varParse(const ByteBlock& data, const VarTables& t, uint16_t numGlyphs, VarData& out) {
    out.tried = true;
    out.loaded = false;
    if (!t.fvar.present) {
        out.note = "没有 fvar";
        return false;
    }
    Reader r(data.data(), data.size());
    const uint32_t fv = t.fvar.offset;
    const uint16_t major = r.u16(fv);
    if (!r.ok() || major != 1) {
        out.note = "fvar 版本不是 1.x";
        return false;
    }
    const uint16_t axesOffset = r.u16(fv + 4);
    const uint16_t axisCount = r.u16(fv + 8);
    const uint16_t axisSize = r.u16(fv + 10);
    const uint16_t instanceCount = r.u16(fv + 12);
    const uint16_t instanceSize = r.u16(fv + 14);
    if (!r.ok() || axisCount == 0 || axisCount > kMaxAxis || axisSize < 20) {
        out.note = "fvar 轴表异常";
        return false;
    }
    out.axisCount = axisCount;
    out.axes.resize(axisCount);
    for (uint16_t i = 0; i < axisCount; ++i) {
        const uint32_t a = fv + axesOffset + uint32_t(i) * axisSize;
        VariationAxis& ax = out.axes[i];
        ax.tag = tagToString(r.u32(a));
        ax.minValue = r.fixed16_16(a + 4);
        ax.defaultValue = r.fixed16_16(a + 8);
        ax.maxValue = r.fixed16_16(a + 12);
        const uint16_t nameId = r.u16(a + 18);
        (void)nameId;  // 名称由 name 表解析，var 层不重复实现
    }
    if (!r.ok()) {
        out.note = "fvar 轴记录越界";
        return false;
    }
    // 命名实例：subfamilyNameID / flags / 每轴 Fixed 坐标
    if (instanceCount > 0 && instanceSize >= uint16_t(axisCount * 4 + 4)) {
        const uint32_t instBase = fv + axesOffset + uint32_t(axisCount) * axisSize;
        out.namedInstances.reserve(instanceCount);
        for (uint16_t i = 0; i < instanceCount; ++i) {
            const uint32_t p0 = instBase + uint32_t(i) * instanceSize;
            NamedInstance ni;
            ni.subfamilyNameId = r.u16(p0);
            ni.flags = r.u16(p0 + 2);
            ni.values.resize(axisCount);
            for (uint16_t a = 0; a < axisCount; ++a) ni.values[a] = r.fixed16_16(p0 + 4 + uint32_t(a) * 4);
            if (!r.ok()) {
                out.namedInstances.clear();
                break;
            }
            out.namedInstances.push_back(std::move(ni));
        }
    }

    // avar
    if (t.avar.present) {
        const uint32_t av = t.avar.offset;
        const uint16_t avMajor = r.u16(av);
        const uint16_t avAxisCount = r.u16(av + 6);
        if (r.ok() && avMajor == 1 && avAxisCount == axisCount) {
            out.avarMaps.resize(axisCount);
            uint32_t p = av + 8;
            for (uint16_t i = 0; i < axisCount; ++i) {
                const uint16_t n = r.u16(p);
                p += 2;
                if (!r.ok() || n > 4096) break;
                out.avarMaps[i].reserve(n);
                for (uint16_t k = 0; k < n; ++k) {
                    const float from = r.f2dot14(p);
                    const float to = r.f2dot14(p + 2);
                    p += 4;
                    out.avarMaps[i].emplace_back(from, to);
                }
                if (!r.ok()) break;
            }
        }
    }

    // gvar
    if (t.gvar.present) {
        const uint32_t gv = t.gvar.offset;
        const uint16_t gyMajor = r.u16(gv);
        (void)r.u16(gv + 2);  // version minor，无实际用途
        const uint16_t gyAxisCount = r.u16(gv + 4);
        const uint16_t sharedCount = r.u16(gv + 6);
        const uint32_t sharedOff = r.u32(gv + 8);
        if (r.ok() && gyMajor == 1 && gyAxisCount == axisCount) {
            out.haseGvar = true;
            out.gvarOffset = gv;
            out.gvarLength = t.gvar.length;
            out.gvarSharedTupleCount = sharedCount;
            out.gvarSharedTuples = gv + sharedOff;
            out.gvarGlyphOffsets.resize(size_t(numGlyphs) + 1);
            const uint32_t dataArray = gv + r.u32(gv + 16);
            const uint32_t countOff = gv + 20;
            // 偏移宽度由 flags 的 LONG_OFFSETS 位（bit 0）决定，与版本号无关
            const uint16_t gyFlags = r.u16(gv + 14);
            const bool longOffsets = (gyFlags & 0x0001u) != 0;
            for (uint16_t i = 0; i <= numGlyphs; ++i) {
                const uint32_t rel = longOffsets ? r.u32(countOff + uint32_t(i) * 4)
                                                 : uint32_t(r.u16(countOff + uint32_t(i) * 2)) * 2u;
                out.gvarGlyphOffsets[i] = dataArray + rel;
            }
            if (!r.ok()) {
                out.haseGvar = false;
                out.gvarGlyphOffsets.clear();
            }
        }
    }

    // HVAR
    if (t.HVAR.present) {
        const uint32_t hv = t.HVAR.offset;
        const uint16_t hvMajor = r.u16(hv);
        const uint32_t storeOff = r.u32(hv + 4);
        const uint32_t advMapOff = r.u32(hv + 8);
        if (r.ok() && hvMajor == 1 && storeOff != 0) {
            IvStore store;
            if (parseIvStore(r, hv + storeOff, store)) {
                out.hvarStore = std::move(store);
                out.hasHvar = true;
                parseDeltaSetIndexMap(r, advMapOff ? hv + advMapOff : 0, numGlyphs, out.hvarAdvanceMap);
            }
        }
    }

    // MVAR：字体级度量变化，ItemVariationStore 与 HVAR 同构
    if (t.MVAR.present) {
        const uint32_t mv = t.MVAR.offset;
        const uint16_t mvMajor = r.u16(mv);
        const uint16_t recordSize = r.u16(mv + 6);
        const uint16_t recordCount = r.u16(mv + 8);
        const uint16_t storeOff = r.u16(mv + 10);
        if (r.ok() && mvMajor == 1 && recordCount > 0 && recordSize >= 8) {
            IvStore store;
            if (storeOff != 0 && parseIvStore(r, mv + storeOff, store)) {
                std::vector<MvarRecord> recs;
                recs.reserve(recordCount);
                for (uint16_t i = 0; i < recordCount; ++i) {
                    const uint32_t p0 = mv + 12 + uint32_t(i) * recordSize;
                    MvarRecord rec;
                    rec.tag = r.u32(p0);
                    rec.outer = r.u16(p0 + 4);
                    rec.inner = r.u16(p0 + 6);
                    if (!r.ok()) {
                        recs.clear();
                        break;
                    }
                    recs.push_back(rec);
                }
                if (!recs.empty()) {
                    out.mvarStore = std::move(store);
                    out.mvarRecords = std::move(recs);
                    out.hasMvar = true;
                }
            }
        }
    }

    // cvar：只解析表头与 tuple 数，增量按需计算
    if (t.cvar.present) {
        const uint32_t cv = t.cvar.offset;
        const uint16_t cvMajor = r.u16(cv);
        const uint16_t tvCount = r.u16(cv + 4);
        if (r.ok() && cvMajor == 1) {
            out.hasCvar = true;
            out.cvarOffset = cv;
            out.cvarLength = t.cvar.length;
            out.cvarTupleCount = uint16_t(tvCount & 0x0FFFu);
            out.cvarSharedPoints = (tvCount & 0x8000u) != 0;
        }
    }

    varSetCoords(out, {});
    out.loaded = true;
    return true;
}

float hvarAdvanceDelta(const VarData& v, uint16_t gid) {
    if (!v.active() || !v.hasHvar) return 0.f;
    uint16_t outer = 0;
    uint16_t inner = gid;
    if (!v.hvarAdvanceMap.empty()) {
        const uint32_t idx = (gid < v.hvarAdvanceMap.size()) ? v.hvarAdvanceMap[gid]
                                                             : v.hvarAdvanceMap.back();
        outer = uint16_t(idx >> 16);
        inner = uint16_t(idx & 0xFFFF);
    }
    return ivDelta(v.hvarStore, v.coords, outer, inner);
}

// ---------------------------------------------------------------- gvar 应用

namespace {

struct GvarReader {
    const ByteBlock& data;
    const VarData& v;
    Reader r;
    GvarReader(const ByteBlock& d, const VarData& vv) : data(d), v(vv), r(d.data(), d.size()) {}
};

// 读一组 tuple header；返回 tuple 数据区起点
bool readTupleHeaders(GvarReader& g, uint32_t base, uint16_t tupleCount, bool sharedPoints, uint32_t& dataStart,
                      std::vector<TupleHeader>& headers, uint32_t& sharedPointsPos) {
    Reader& r = g.r;
    const uint16_t axisCount = g.v.axisCount;
    uint32_t p = base;
    headers.clear();
    headers.reserve(tupleCount);
    for (uint16_t i = 0; i < tupleCount; ++i) {
        TupleHeader th;
        th.dataSize = r.u16(p);
        const uint16_t idx = r.u16(p + 2);
        p += 4;
        th.embeddedPeak = (idx & 0x8000u) != 0;
        th.hasIntermediate = (idx & 0x4000u) != 0;
        th.privatePoints = (idx & 0x2000u) != 0;
        const uint16_t tupleIndex = idx & 0x0FFFu;
        if (th.embeddedPeak) {
            th.peak.resize(axisCount);
            for (uint16_t a = 0; a < axisCount; ++a) {
                th.peak[a] = r.f2dot14(p);
                p += 2;
            }
        } else {
            const uint32_t sp = g.v.gvarSharedTuples + uint32_t(tupleIndex) * axisCount * 2;
            if (tupleIndex >= g.v.gvarSharedTupleCount) return false;
            th.peak.resize(axisCount);
            for (uint16_t a = 0; a < axisCount; ++a) th.peak[a] = r.f2dot14(sp + a * 2);
        }
        if (th.hasIntermediate) {
            th.start.resize(axisCount);
            th.end.resize(axisCount);
            for (uint16_t a = 0; a < axisCount; ++a) {
                th.start[a] = r.f2dot14(p);
                p += 2;
            }
            for (uint16_t a = 0; a < axisCount; ++a) {
                th.end[a] = r.f2dot14(p);
                p += 2;
            }
        }
        if (!r.ok()) return false;
        headers.push_back(std::move(th));
    }
    dataStart = p;
    sharedPointsPos = sharedPoints ? p : 0;
    return r.ok();
}

} // namespace

float mvarDelta(const VarData& v, uint32_t tag) {
    if (!v.active() || !v.hasMvar) return 0.f;
    for (const MvarRecord& rec : v.mvarRecords) {
        if (rec.tag == tag) return ivDelta(v.mvarStore, v.coords, rec.outer, rec.inner);
    }
    return 0.f;
}

// cvar 的 tuple 头只允许内嵌 peak（不允许共享 tuple），点号必须显式给出
bool cvarDeltas(const ByteBlock& data, const VarData& v, uint16_t cvtCount, std::vector<float>& out) {
    out.assign(cvtCount, 0.f);
    if (!v.active() || !v.hasCvar || v.cvarTupleCount == 0) return false;
    Reader r(data.data(), data.size());
    const uint32_t cv = v.cvarOffset;
    const uint16_t tvCount = r.u16(cv + 4);
    const uint16_t dataOffset = r.u16(cv + 6);
    const uint16_t count = uint16_t(tvCount & 0x0FFFu);
    const bool sharedPoints = (tvCount & 0x8000u) != 0;
    if (!r.ok() || count == 0) return false;

    struct Tu {
        float scalar = 0.f;
        uint32_t dataPos = 0;
        uint32_t dataSize = 0;
        bool privatePoints = false;
    };
    std::vector<Tu> tus;
    tus.reserve(count);
    uint32_t p = cv + 8;
    const uint16_t axisCount = v.axisCount;
    for (uint16_t i = 0; i < count; ++i) {
        Tu t;
        t.dataSize = r.u16(p);
        const uint16_t idx = r.u16(p + 2);
        p += 4;
        if ((idx & 0x8000u) == 0) return false;  // cvar 不允许共享 tuple 索引
        t.privatePoints = (idx & 0x2000u) != 0;
        TupleHeader th;
        th.peak.resize(axisCount);
        for (uint16_t a = 0; a < axisCount; ++a) {
            th.peak[a] = r.f2dot14(p);
            p += 2;
        }
        if ((idx & 0x4000u) != 0) {
            th.hasIntermediate = true;
            th.start.resize(axisCount);
            th.end.resize(axisCount);
            for (uint16_t a = 0; a < axisCount; ++a) {
                th.start[a] = r.f2dot14(p);
                p += 2;
            }
            for (uint16_t a = 0; a < axisCount; ++a) {
                th.end[a] = r.f2dot14(p);
                p += 2;
            }
        }
        if (!r.ok()) return false;
        t.scalar = tupleScalar(th, v.coords);
        tus.push_back(t);
    }

    uint32_t dataPos = cv + dataOffset;
    std::vector<uint16_t> sharedPts;
    if (sharedPoints) {
        uint32_t sp = dataPos;
        if (!readPackedPoints(r, sp, cvtCount, sharedPts)) return false;
        dataPos = sp;
    }
    for (Tu& t : tus) {
        t.dataPos = dataPos;
        dataPos += t.dataSize;
        if (dataPos > data.size()) return false;
    }

    for (const Tu& t : tus) {
        uint32_t q = t.dataPos;
        const uint32_t end = t.dataPos + t.dataSize;
        std::vector<uint16_t> pts;
        if (t.privatePoints) {
            if (!readPackedPoints(r, q, cvtCount, pts)) return false;
        } else if (sharedPoints) {
            pts = sharedPts;
        } else {
            return false;  // 既没私有也没共享点号：所有点，按顺序铺满
        }
        std::vector<float> deltas;
        if (!readPackedDeltas(r, q, uint32_t(pts.size()), deltas)) return false;
        if (t.scalar == 0.f) continue;
        for (size_t k = 0; k < pts.size() && k < deltas.size(); ++k) {
            const uint16_t pi = pts[k];
            if (pi < cvtCount) out[pi] += deltas[k] * t.scalar;
        }
        if (q > end) return false;
    }
    return true;
}

// 核心：把 gvar 的增量算成 per-point (dx,dy)
// totalPoints 是"真实点数 + 4 个 phantom 点"的总数
static bool gvarDeltas(const ByteBlock& data, const VarData& v, uint16_t gid, uint32_t totalPoints,
                       const std::vector<uint16_t>* contourEnds, const std::vector<float>* origX,
                       const std::vector<float>* origY, std::vector<float>& dx, std::vector<float>& dy) {
    dx.assign(totalPoints, 0.f);
    dy.assign(totalPoints, 0.f);
    if (!v.haseGvar || v.gvarGlyphOffsets.size() < size_t(gid) + 2) return false;
    const uint32_t start = v.gvarGlyphOffsets[gid];
    const uint32_t end = v.gvarGlyphOffsets[size_t(gid) + 1];
    if (end <= start) return true;  // 该字形没有变体数据

    GvarReader g(data, v);
    Reader& r = g.r;
    const uint16_t countWord = r.u16(start);
    const uint16_t tupleCountRaw = countWord & 0x0FFFu;
    const bool sharedPoints = (countWord & 0x8000u) != 0;
    const uint32_t dataOff = start + r.u16(start + 2);
    if (!r.ok() || tupleCountRaw > kMaxTupleCount) return false;

    std::vector<TupleHeader> headers;
    uint32_t dataStart = 0;
    uint32_t sharedPointsPos = 0;
    if (!readTupleHeaders(g, start + 4, tupleCountRaw, sharedPoints, dataStart, headers, sharedPointsPos)) return false;

    std::vector<uint16_t> sharedPointList;
    uint32_t tupleDataPos = dataStart;
    if (sharedPoints) {
        uint32_t p = dataStart;
        if (!readPackedPoints(r, p, totalPoints, sharedPointList)) return false;
        tupleDataPos = p;
        (void)dataOff;
    }

    // 该字形的原始坐标（IUP 需要）：调用方给的 contourEnds 决定轮廓划分
    for (uint16_t ti = 0; ti < tupleCountRaw; ++ti) {
        const TupleHeader& th = headers[ti];
        const float scalar = tupleScalar(th, v.coords);
        const uint32_t tupleStart = tupleDataPos;
        tupleDataPos += th.dataSize;
        if (scalar == 0.f) continue;

        Reader tr(data.data(), data.size());
        uint32_t p = tupleStart;
        std::vector<uint16_t> points;
        if (th.privatePoints) {
            if (!readPackedPoints(tr, p, totalPoints, points)) continue;
        } else if (sharedPoints) {
            points = sharedPointList;
        } else {
            // 没给点数：覆盖全部点
            points.resize(totalPoints);
            for (uint32_t i = 0; i < totalPoints; ++i) points[i] = static_cast<uint16_t>(i);
        }
        std::vector<float> xd, yd;
        if (!readPackedDeltas(tr, p, static_cast<uint32_t>(points.size()), xd)) continue;
        if (!readPackedDeltas(tr, p, static_cast<uint32_t>(points.size()), yd)) continue;

        std::vector<bool> touched(totalPoints, false);
        std::vector<float> tdx(totalPoints, 0.f), tdy(totalPoints, 0.f);
        for (size_t k = 0; k < points.size(); ++k) {
            const uint16_t pi = points[k];
            if (pi >= totalPoints) continue;
            tdx[pi] = xd[k];
            tdy[pi] = yd[k];
            touched[pi] = true;
        }

        // IUP：只要给了轮廓信息就补齐未给点
        if (contourEnds && !touched.empty()) {
            size_t s = 0;
            for (uint16_t e : *contourEnds) {
                if (e < s) break;
                std::vector<uint16_t> idx;
                idx.reserve(size_t(e) - s + 1);
                for (size_t i = s; i <= e; ++i) idx.push_back(static_cast<uint16_t>(i));
                if (origX && origY) iupContour(idx, touched, tdx, tdy, *origX, *origY);
                s = size_t(e) + 1;
            }
        }

        for (uint32_t i = 0; i < totalPoints; ++i) {
            dx[i] += tdx[i] * scalar;
            dy[i] += tdy[i] * scalar;
        }
    }
    return true;
}

bool gvarApplySimple(const ByteBlock& data, const VarData& v, uint16_t gid,
                     const std::vector<uint16_t>& endPts, std::vector<int32_t>& xs, std::vector<int32_t>& ys,
                     float& advanceDelta, float& lsbDelta) {
    advanceDelta = 0.f;
    lsbDelta = 0.f;
    if (!v.active() || !v.haseGvar) return false;
    const uint32_t n = static_cast<uint32_t>(xs.size());
    std::vector<float> ox(n, 0.f), oy(n, 0.f);
    for (uint32_t i = 0; i < n; ++i) {
        ox[i] = float(xs[i]);
        oy[i] = float(ys[i]);
    }
    // phantom 点坐标对 IUP 没有意义，补 0 占位（它们不会被 IUP 处理）
    ox.resize(n + 4, 0.f);
    oy.resize(n + 4, 0.f);
    std::vector<float> dx, dy;
    if (!gvarDeltas(data, v, gid, n + 4, &endPts, &ox, &oy, dx, dy)) return false;

    for (uint32_t i = 0; i < n; ++i) {
        xs[i] += static_cast<int32_t>(std::lround(dx[i]));
        ys[i] += static_cast<int32_t>(std::lround(dy[i]));
    }
    // phantom：pp0 = lsb，pp1 = 右边界（advance = pp1 - pp0）
    const float d0 = dx[n];
    const float d1 = dx[n + 1];
    lsbDelta = d0;
    advanceDelta = d1 - d0;
    return true;
}

bool gvarApplyComposite(const ByteBlock& data, const VarData& v, uint16_t gid, uint16_t compCount,
                        std::vector<std::pair<float, float>>& compDelta) {
    compDelta.assign(compCount, {0.f, 0.f});
    if (!v.active() || !v.haseGvar) return false;
    // 复合字形的点编号：每个部件算 1 个点（同时带 x/y 增量），后面跟 4 个 phantom 点
    const uint32_t n = uint32_t(compCount);
    std::vector<float> dx, dy;
    if (!gvarDeltas(data, v, gid, n + 4, nullptr, nullptr, nullptr, dx, dy)) return false;
    for (uint16_t c = 0; c < compCount; ++c) {
        compDelta[c].first = dx[c];
        compDelta[c].second = dy[c];
    }
    return true;
}

} // namespace detail
} // namespace nfont
// NakedFont - 静态实例导出实现
#include "nfont/instance.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>
#include <vector>

namespace nfont {
namespace {

uint16_t rd16(const uint8_t* p) { return uint16_t((uint16_t(p[0]) << 8) | uint16_t(p[1])); }

uint32_t rd32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

uint32_t tagOf(const char* s) {
    return (uint32_t(uint8_t(s[0])) << 24) | (uint32_t(uint8_t(s[1])) << 16) | (uint32_t(uint8_t(s[2])) << 8) |
           uint32_t(uint8_t(s[3]));
}

void wr16(std::vector<uint8_t>& v, int32_t x) {
    v.push_back(uint8_t((x >> 8) & 0xFF));
    v.push_back(uint8_t(x & 0xFF));
}

void wr32(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(uint8_t((x >> 24) & 0xFF));
    v.push_back(uint8_t((x >> 16) & 0xFF));
    v.push_back(uint8_t((x >> 8) & 0xFF));
    v.push_back(uint8_t(x & 0xFF));
}

bool fail(std::string* detail, const char* msg) {
    if (detail) *detail = msg;
    return false;
}

bool dropped(uint32_t tag) {
    return tag == tagOf("fvar") || tag == tagOf("avar") || tag == tagOf("gvar") || tag == tagOf("HVAR") ||
           tag == tagOf("MVAR") || tag == tagOf("cvar") || tag == tagOf("STAT") || tag == tagOf("VVAR") ||
           tag == tagOf("DSIG");
}

struct GlyphMetrics {
    int32_t advance = 0;
    int32_t lsb = 0;
};

// 把一个轮廓（顶点序列，曲线点保留 onCurve 标记）写成 glyf 的简单字形
void appendGlyph(const GlyphOutline& o, std::vector<uint8_t>& glyph, GlyphMetrics& m, int& globalMinX, int& globalMinY,
                 int& globalMaxX, int& globalMaxY, int& maxPoints, int& maxContours) {
    std::vector<const Contour*> cs;
    cs.reserve(o.contours.size());
    int totalPoints = 0;
    for (const Contour& c : o.contours) {
        if (c.vertices.empty()) continue;
        cs.push_back(&c);
        totalPoints += int(c.vertices.size());
    }
    m.advance = o.advanceWidth;
    if (cs.empty() || totalPoints == 0) {
        m.lsb = 0;
        return;
    }

    // 逐点整数量化（轮廓已经是当前实例坐标）
    struct Pt {
        int32_t x = 0;
        int32_t y = 0;
        bool on = false;
    };
    std::vector<Pt> pts;
    pts.reserve(size_t(totalPoints));
    int32_t xMin = INT32_MAX;
    int32_t yMin = INT32_MAX;
    int32_t xMax = INT32_MIN;
    int32_t yMax = INT32_MIN;
    for (const Contour* c : cs) {
        for (const Vertex& v : c->vertices) {
            Pt p;
            p.x = int32_t(std::lround(v.x));
            p.y = int32_t(std::lround(v.y));
            p.on = v.onCurve;
            xMin = std::min(xMin, p.x);
            yMin = std::min(yMin, p.y);
            xMax = std::max(xMax, p.x);
            yMax = std::max(yMax, p.y);
            pts.push_back(p);
        }
    }
    m.lsb = xMin - 0;
    globalMinX = std::min(globalMinX, int(xMin));
    globalMinY = std::min(globalMinY, int(yMin));
    globalMaxX = std::max(globalMaxX, int(xMax));
    globalMaxY = std::max(globalMaxY, int(yMax));
    maxPoints = std::max(maxPoints, totalPoints);
    maxContours = std::max(maxContours, int(cs.size()));

    glyph.clear();
    wr16(glyph, int32_t(cs.size()));
    wr16(glyph, xMin);
    wr16(glyph, yMin);
    wr16(glyph, xMax);
    wr16(glyph, yMax);

    int32_t lastPoint = -1;
    for (const Contour* c : cs) {
        lastPoint += int32_t(c->vertices.size());
        wr16(glyph, lastPoint);
    }
    wr16(glyph, 0);  // instructionLength：不带 hinting

    std::vector<uint8_t> flags;
    std::vector<uint8_t> xs;
    std::vector<uint8_t> ys;
    flags.reserve(pts.size());
    xs.reserve(pts.size());
    ys.reserve(pts.size());

    // 注意：glyf 的坐标增量是"整字形连续差分"，跨轮廓不重置（只有第一个点相对 0,0）
    size_t idx = 0;
    int32_t px = 0;
    int32_t py = 0;
    for (const Contour* c : cs) {
        for (size_t k = 0; k < c->vertices.size(); ++k) {
            const Pt& p = pts[idx++];
            const int32_t dx = p.x - px;
            const int32_t dy = p.y - py;
            px = p.x;
            py = p.y;
            uint8_t f = p.on ? 0x01 : 0x00;
            if (dx == 0) {
                f |= 0x10;  // X_SAME
            } else if (dx >= -255 && dx <= 255) {
                f |= 0x02;  // X_SHORT
                if (dx > 0) f |= 0x10;
                xs.push_back(uint8_t(std::abs(dx)));
            } else {
                xs.push_back(uint8_t((dx >> 8) & 0xFF));
                xs.push_back(uint8_t(dx & 0xFF));
            }
            if (dy == 0) {
                f |= 0x20;  // Y_SAME
            } else if (dy >= -255 && dy <= 255) {
                f |= 0x04;  // Y_SHORT
                if (dy > 0) f |= 0x20;
                ys.push_back(uint8_t(std::abs(dy)));
            } else {
                ys.push_back(uint8_t((dy >> 8) & 0xFF));
                ys.push_back(uint8_t(dy & 0xFF));
            }
            flags.push_back(f);
        }
    }

    // flag 的重复压缩（bit3 + 重复次数）
    for (size_t i = 0; i < flags.size();) {
        const uint8_t f = flags[i];
        size_t run = 1;
        while (i + run < flags.size() && flags[i + run] == f && run < 256) ++run;
        if (run > 1) {
            glyph.push_back(uint8_t(f | 0x08));
            glyph.push_back(uint8_t(run - 1));
        } else {
            glyph.push_back(f);
        }
        i += run;
    }
    glyph.insert(glyph.end(), xs.begin(), xs.end());
    glyph.insert(glyph.end(), ys.begin(), ys.end());
}

uint32_t checksum(const std::vector<uint8_t>& d) {
    uint32_t sum = 0;
    const size_t padded = (d.size() + 3) & ~size_t(3);
    for (size_t i = 0; i < padded; i += 4) {
        uint32_t w = 0;
        for (size_t k = 0; k < 4; ++k) {
            const size_t j = i + k;
            w = (w << 8) | (j < d.size() ? uint32_t(d[j]) : 0u);
        }
        sum += w;
    }
    return sum;
}

} // namespace

bool exportStaticInstance(const Face& face, std::vector<uint8_t>& out, std::string* detail) {
    out.clear();
    if (!face.valid()) return fail(detail, "字体无效");
    if (face.format() != Format::TrueType) return fail(detail, "只有 glyf/TrueType 字体能导出静态实例");
    if (face.isCollection()) return fail(detail, "暂不支持 TTC/字体集合");

    const uint8_t* d = face.bytes();
    const size_t n = face.byteSize();
    if (d == nullptr || n < 12) return fail(detail, "字体数据为空");
    if (rd32(d) == tagOf("ttcf")) return fail(detail, "暂不支持 TTC/字体集合");

    const uint16_t numTables = rd16(d + 4);
    if (numTables == 0 || size_t(12) + size_t(numTables) * 16 > n) return fail(detail, "sfnt 表目录越界");

    struct Entry {
        uint32_t tag = 0;
        uint32_t off = 0;
        uint32_t len = 0;
    };
    std::vector<Entry> entries;
    entries.reserve(numTables);
    for (uint16_t i = 0; i < numTables; ++i) {
        const size_t p = 12 + size_t(i) * 16;
        Entry e;
        e.tag = rd32(d + p);
        e.off = rd32(d + p + 8);
        e.len = rd32(d + p + 12);
        if (size_t(e.off) + size_t(e.len) > n) return fail(detail, "sfnt 表越界");
        entries.push_back(e);
    }
    auto findTag = [&](uint32_t tag) -> const Entry* {
        for (const Entry& e : entries) {
            if (e.tag == tag) return &e;
        }
        return nullptr;
    };
    const Entry* glyf = findTag(tagOf("glyf"));
    const Entry* head = findTag(tagOf("head"));
    const Entry* maxp = findTag(tagOf("maxp"));
    const Entry* hhea = findTag(tagOf("hhea"));
    if (glyf == nullptr) return fail(detail, "没有 glyf 表（CFF 字体不支持静态实例导出）");
    if (head == nullptr || head->len < 54) return fail(detail, "head 表缺失或过短");
    if (maxp == nullptr || maxp->len < 6) return fail(detail, "maxp 表缺失或过短");
    if (hhea == nullptr || hhea->len < 36) return fail(detail, "hhea 表缺失或过短");

    const uint16_t numGlyphs = face.glyphCount();
    if (numGlyphs == 0) return fail(detail, "字形数为 0");

    std::vector<uint8_t> glyfData;
    std::vector<uint32_t> loca(size_t(numGlyphs) + 1, 0);
    std::vector<GlyphMetrics> metrics(static_cast<size_t>(numGlyphs), GlyphMetrics{});
    int gMinX = INT32_MAX;
    int gMinY = INT32_MAX;
    int gMaxX = INT32_MIN;
    int gMaxY = INT32_MIN;
    int maxPoints = 0;
    int maxContours = 0;

    for (uint16_t gid = 0; gid < numGlyphs; ++gid) {
        loca[gid] = uint32_t(glyfData.size());
        GlyphMetrics m;
        GlyphOutline o;
        if (face.outline(gid, o)) {
            std::vector<uint8_t> glyph;
            appendGlyph(o, glyph, m, gMinX, gMinY, gMaxX, gMaxY, maxPoints, maxContours);
            glyfData.insert(glyfData.end(), glyph.begin(), glyph.end());
        } else {
            m.advance = face.advanceWidth(gid);
            m.lsb = face.leftSideBearing(gid);
        }
        if ((glyfData.size() & 3u) != 0) glyfData.resize((glyfData.size() + 3) & ~size_t(3), 0);
        metrics[gid] = m;
    }
    loca[numGlyphs] = uint32_t(glyfData.size());
    if (gMinX == INT32_MAX) {
        gMinX = gMinY = gMaxX = gMaxY = 0;
    }

    std::vector<uint8_t> locaData;
    locaData.reserve(loca.size() * 4);
    for (uint32_t v : loca) wr32(locaData, v);

    std::vector<uint8_t> hmtx;
    hmtx.reserve(size_t(numGlyphs) * 4);
    int32_t advMax = 0;
    int32_t minLsb = INT32_MAX;
    int32_t minRsb = INT32_MAX;
    int32_t xMaxExtent = INT32_MIN;
    for (const GlyphMetrics& m : metrics) {
        wr16(hmtx, m.advance);
        wr16(hmtx, m.lsb);
        advMax = std::max(advMax, m.advance);
        minLsb = std::min(minLsb, m.lsb);
        const int32_t rsb = m.advance - m.lsb - 0;
        (void)rsb;
        xMaxExtent = std::max(xMaxExtent, m.lsb);
    }
    if (minLsb == INT32_MAX) minLsb = 0;
    if (minRsb == INT32_MAX) minRsb = 0;
    if (xMaxExtent == INT32_MIN) xMaxExtent = 0;

    std::vector<uint8_t> headData(d + head->off, d + head->off + head->len);
    headData[8] = headData[9] = headData[10] = headData[11] = 0;  // checkSumAdjustment 稍后统一算
    headData[36] = uint8_t((gMinX >> 8) & 0xFF);
    headData[37] = uint8_t(gMinX & 0xFF);
    headData[38] = uint8_t((gMinY >> 8) & 0xFF);
    headData[39] = uint8_t(gMinY & 0xFF);
    headData[40] = uint8_t((gMaxX >> 8) & 0xFF);
    headData[41] = uint8_t(gMaxX & 0xFF);
    headData[42] = uint8_t((gMaxY >> 8) & 0xFF);
    headData[43] = uint8_t(gMaxY & 0xFF);
    headData[50] = 0;
    headData[51] = 1;  // indexToLocFormat = long

    std::vector<uint8_t> maxpData(d + maxp->off, d + maxp->off + maxp->len);
    maxpData[4] = uint8_t((numGlyphs >> 8) & 0xFF);
    maxpData[5] = uint8_t(numGlyphs & 0xFF);
    if (maxpData.size() >= 14) {
        maxpData[6] = uint8_t((maxPoints >> 8) & 0xFF);
        maxpData[7] = uint8_t(maxPoints & 0xFF);
        maxpData[8] = uint8_t((maxContours >> 8) & 0xFF);
        maxpData[9] = uint8_t(maxContours & 0xFF);
        maxpData[10] = maxpData[11] = maxpData[12] = maxpData[13] = 0;  // 已经没有复合字形
    }

    std::vector<uint8_t> hheaData(d + hhea->off, d + hhea->off + hhea->len);
    hheaData[10] = uint8_t((advMax >> 8) & 0xFF);
    hheaData[11] = uint8_t(advMax & 0xFF);
    hheaData[12] = uint8_t((minLsb >> 8) & 0xFF);
    hheaData[13] = uint8_t(minLsb & 0xFF);
    hheaData[14] = uint8_t((minRsb >> 8) & 0xFF);
    hheaData[15] = uint8_t(minRsb & 0xFF);
    hheaData[16] = uint8_t((xMaxExtent >> 8) & 0xFF);
    hheaData[17] = uint8_t(xMaxExtent & 0xFF);
    hheaData[34] = uint8_t((numGlyphs >> 8) & 0xFF);
    hheaData[35] = uint8_t(numGlyphs & 0xFF);

    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> tables;
    tables.reserve(numTables);
    for (const Entry& e : entries) {
        if (dropped(e.tag)) continue;
        if (e.tag == tagOf("glyf")) {
            tables.emplace_back(e.tag, glyfData);
        } else if (e.tag == tagOf("loca")) {
            tables.emplace_back(e.tag, locaData);
        } else if (e.tag == tagOf("hmtx")) {
            tables.emplace_back(e.tag, hmtx);
        } else if (e.tag == tagOf("head")) {
            tables.emplace_back(e.tag, headData);
        } else if (e.tag == tagOf("maxp")) {
            tables.emplace_back(e.tag, maxpData);
        } else if (e.tag == tagOf("hhea")) {
            tables.emplace_back(e.tag, hheaData);
        } else {
            tables.emplace_back(e.tag, std::vector<uint8_t>(d + e.off, d + e.off + e.len));
        }
    }
    std::sort(tables.begin(), tables.end(),
              [](const std::pair<uint32_t, std::vector<uint8_t>>& a,
                 const std::pair<uint32_t, std::vector<uint8_t>>& b) { return a.first < b.first; });

    const uint16_t tableCount = uint16_t(tables.size());
    uint16_t entrySelector = 0;
    while ((uint32_t(1) << (entrySelector + 1)) <= tableCount) ++entrySelector;
    const uint16_t searchRange = uint16_t((uint32_t(1) << entrySelector) * 16);

    out.reserve(size_t(12) + size_t(tableCount) * 16 + glyfData.size() + 1024);
    wr32(out, rd32(d));  // 保持原 sfnt 版本（0x00010000）
    wr16(out, tableCount);
    wr16(out, searchRange);
    wr16(out, entrySelector);
    wr16(out, uint16_t(tableCount * 16 - searchRange));

    size_t offset = 12 + size_t(tableCount) * 16;
    std::vector<uint32_t> checkSums;
    checkSums.reserve(tables.size());
    for (const auto& t : tables) {
        checkSums.push_back(checksum(t.second));
        wr32(out, t.first);
        wr32(out, checkSums.back());
        wr32(out, uint32_t(offset));
        wr32(out, uint32_t(t.second.size()));
        offset += (t.second.size() + 3) & ~size_t(3);
    }
    for (const auto& t : tables) {
        out.insert(out.end(), t.second.begin(), t.second.end());
        while ((out.size() & 3u) != 0) out.push_back(0);
    }

    // 整体校验和修正：写进 head 的 checkSumAdjustment
    uint32_t total = 0;
    const size_t padded = (out.size() + 3) & ~size_t(3);
    for (size_t i = 0; i < padded; i += 4) {
        uint32_t w = 0;
        for (size_t k = 0; k < 4; ++k) {
            const size_t j = i + k;
            w = (w << 8) | (j < out.size() ? uint32_t(out[j]) : 0u);
        }
        total += w;
    }
    const uint32_t adjustment = 0xB1B0AFBAu - total;
    for (size_t i = 0; i < tables.size(); ++i) {
        if (tables[i].first != tagOf("head")) continue;
        size_t pos = 12 + size_t(tableCount) * 16;
        for (size_t k = 0; k < i; ++k) pos += (tables[k].second.size() + 3) & ~size_t(3);
        out[pos + 8] = uint8_t((adjustment >> 24) & 0xFF);
        out[pos + 9] = uint8_t((adjustment >> 16) & 0xFF);
        out[pos + 10] = uint8_t((adjustment >> 8) & 0xFF);
        out[pos + 11] = uint8_t(adjustment & 0xFF);
        break;
    }
    return true;
}

} // namespace nfont
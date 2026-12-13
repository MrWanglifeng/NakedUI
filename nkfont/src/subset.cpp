#include "nfont/subset.h"

#include "face_data.h"
#include "reader.h"

using namespace nfont::detail;

#include <algorithm>
#include <cstring>

namespace nfont {
namespace {

void putU16(std::vector<uint8_t>& b, std::size_t at, uint16_t v) {
    b[at] = uint8_t(v >> 8);
    b[at + 1] = uint8_t(v & 0xFF);
}
void putU32(std::vector<uint8_t>& b, std::size_t at, uint32_t v) {
    b[at] = uint8_t(v >> 24);
    b[at + 1] = uint8_t((v >> 16) & 0xFF);
    b[at + 2] = uint8_t((v >> 8) & 0xFF);
    b[at + 3] = uint8_t(v & 0xFF);
}
void pushU16(std::vector<uint8_t>& b, uint16_t v) {
    b.push_back(uint8_t(v >> 8));
    b.push_back(uint8_t(v & 0xFF));
}
void pushU32(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back(uint8_t(v >> 24));
    b.push_back(uint8_t((v >> 16) & 0xFF));
    b.push_back(uint8_t((v >> 8) & 0xFF));
    b.push_back(uint8_t(v & 0xFF));
}

uint32_t checksum(const uint8_t* p, std::size_t n) {
    uint32_t sum = 0;
    for (std::size_t i = 0; i < n; i += 4) {
        uint32_t w = 0;
        for (std::size_t k = 0; k < 4; ++k) {
            w <<= 8;
            if (i + k < n) w |= p[i + k];
        }
        sum += w;
    }
    return sum;
}

// 遍历复合字形的部件，回调 (gidFieldOffset, gid)
// 返回 false 表示数据不合法
template <typename F>
bool forEachComponent(const std::vector<uint8_t>& glyph, F&& fn) {
    if (glyph.size() < 12) return false;
    const int16_t numContours = static_cast<int16_t>((uint16_t(glyph[0]) << 8) | glyph[1]);
    if (numContours >= 0) return true;  // 简单字形没有部件
    std::size_t p = 10;
    for (int guard = 0; guard < 4096; ++guard) {
        if (p + 4 > glyph.size()) return false;
        const uint16_t flags = uint16_t((glyph[p] << 8) | glyph[p + 1]);
        const uint16_t gid = uint16_t((glyph[p + 2] << 8) | glyph[p + 3]);
        fn(p + 2, gid);
        p += 4;
        p += (flags & 0x0001) ? 4u : 2u;  // args
        if (flags & 0x0008) {
            p += 2;
        } else if (flags & 0x0040) {
            p += 4;
        } else if (flags & 0x0080) {
            p += 8;
        }
        if (!(flags & 0x0020)) break;  // MORE_COMPONENTS
    }
    return true;
}

struct TableOut {
    uint32_t tag = 0;
    std::vector<uint8_t> bytes;
};

// 只用 format 4（BMP）+ format 12（全平面）
std::vector<uint8_t> buildCmap(const std::vector<std::pair<uint32_t, uint16_t>>& pairs) {
    std::vector<std::pair<uint32_t, uint16_t>> bmp;
    for (const auto& p : pairs) {
        if (p.first <= 0xFFFF && p.second != 0) bmp.push_back(p);
    }
    std::sort(bmp.begin(), bmp.end());

    // ---- format 4：每个字符一段，最后加 0xFFFF 收尾段
    std::vector<uint8_t> f4;
    const uint16_t segCount = uint16_t(bmp.size() + 1);
    const uint32_t segX2 = uint32_t(segCount) * 2;
    uint32_t searchRange = 2;
    uint32_t entrySelector = 0;
    while (searchRange * 2 <= segX2) {
        searchRange *= 2;
        ++entrySelector;
    }
    pushU16(f4, 4);
    pushU16(f4, uint16_t(16 + segX2 * 4));     // length
    pushU16(f4, 0);                            // language
    pushU16(f4, uint16_t(segX2));
    pushU16(f4, uint16_t(searchRange));
    pushU16(f4, uint16_t(entrySelector));
    pushU16(f4, uint16_t(segX2 - searchRange));
    for (const auto& p : bmp) pushU16(f4, uint16_t(p.first));  // endCode[]
    pushU16(f4, 0xFFFF);
    pushU16(f4, 0);                                            // reservedPad
    for (const auto& p : bmp) pushU16(f4, uint16_t(p.first));  // startCode[]
    pushU16(f4, 0xFFFF);
    for (const auto& p : bmp) pushU16(f4, uint16_t(p.second - p.first));  // idDelta
    pushU16(f4, 1);
    for (std::size_t i = 0; i < bmp.size(); ++i) pushU16(f4, 0);  // idRangeOffset
    pushU16(f4, 0);

    // ---- format 12：按连续 run 合并
    std::vector<std::pair<uint32_t, uint16_t>> all;
    for (const auto& p : pairs) {
        if (p.second != 0) all.push_back(p);
    }
    std::sort(all.begin(), all.end());
    std::vector<uint8_t> f12;
    std::vector<std::pair<uint32_t, std::pair<uint32_t, uint32_t>>> groups;  // start, (end, startGid)
    for (const auto& p : all) {
        if (!groups.empty()) {
            auto& g = groups.back();
            const uint32_t expectCp = g.second.first + 1;
            const uint32_t expectGid = g.second.second + (g.second.first - g.first) + 1;
            if (p.first == expectCp && p.second == expectGid) {
                g.second.first = p.first;
                continue;
            }
        }
        groups.push_back({p.first, {p.first, p.second}});
    }
    pushU16(f12, 12);
    pushU16(f12, 0);
    pushU32(f12, uint32_t(16 + groups.size() * 12));
    pushU32(f12, 0);
    pushU32(f12, uint32_t(groups.size()));
    for (const auto& g : groups) {
        pushU32(f12, g.first);
        pushU32(f12, g.second.first);
        pushU32(f12, g.second.second);
    }

    std::vector<uint8_t> cmap;
    pushU16(cmap, 0);
    pushU16(cmap, 2);
    // (3,1) -> format 4
    const uint32_t off4 = uint32_t(4 + 2 * 8);
    const uint32_t off12 = off4 + uint32_t(f4.size());
    pushU16(cmap, 3);
    pushU16(cmap, 1);
    pushU32(cmap, off4);
    pushU16(cmap, 3);
    pushU16(cmap, 10);
    pushU32(cmap, off12);
    cmap.insert(cmap.end(), f4.begin(), f4.end());
    cmap.insert(cmap.end(), f12.begin(), f12.end());
    return cmap;
}

} // namespace

bool subsetTrueType(const Face& face, const std::vector<uint32_t>& codepoints, std::vector<uint8_t>& out,
                    SubsetStats* stats, std::string* detail) {
    out.clear();
    auto fail = [&](const char* msg) {
        if (detail) *detail = msg;
        return false;
    };
    if (!face.valid()) return fail("字体无效");
    if (face.format() != Format::TrueType) return fail("只支持 TrueType/glyf 子集（CFF 需要重建 INDEX）");

    // 这里需要内部数据（loca/glyf 原始字节），通过 detail 层访问
    const detail::FaceData* fd = detail::faceDataOf(face);
    if (!fd) return fail("无法访问内部数据");
    const detail::TableEntry* glyf = fd->table(TAG_glyf);
    const detail::TableEntry* loca = fd->table(TAG_loca);
    if (!glyf || !loca) return fail("缺少 glyf/loca");
    if (fd->loca.size() != std::size_t(fd->numGlyphs) + 1) return fail("loca 长度不符");

    const detail::ByteBlock& file = fd->data;
    if (glyf->offset + glyf->length > file.size()) return fail("glyf 越界");

    auto glyphRange = [&](uint16_t gid, std::size_t& s, std::size_t& e) {
        s = fd->loca[gid];
        e = fd->loca[std::size_t(gid) + 1];
        if (s > e || glyf->offset + e > file.size()) return false;
        return true;
    };

    // ---------------- 收集字形（含复合依赖闭包）
    std::vector<bool> keep(fd->numGlyphs, false);
    keep[0] = true;
    std::vector<std::pair<uint32_t, uint16_t>> cmapPairs;
    for (uint32_t cp : codepoints) {
        const uint16_t gid = face.glyphIndex(cp);
        if (gid == 0 || gid >= fd->numGlyphs) continue;
        keep[gid] = true;
        cmapPairs.emplace_back(cp, gid);
    }
    if (cmapPairs.empty()) return fail("给定码位在该字体里都没有字形");

    for (bool changed = true; changed;) {
        changed = false;
        for (uint16_t g = 0; g < fd->numGlyphs; ++g) {
            if (!keep[g]) continue;
            std::size_t s = 0, e = 0;
            if (!glyphRange(g, s, e)) continue;
            std::vector<uint8_t> glyph(file.begin() + std::ptrdiff_t(glyf->offset + s),
                                       file.begin() + std::ptrdiff_t(glyf->offset + e));
            bool ok = forEachComponent(glyph, [&](std::size_t, uint16_t dep) {
                if (dep < fd->numGlyphs && !keep[dep]) {
                    keep[dep] = true;
                    changed = true;
                }
            });
            (void)ok;
        }
    }

    // ---------------- 新字形顺序（0 号在前，其余按原顺序）
    std::vector<uint16_t> order;
    std::vector<uint16_t> newGid(fd->numGlyphs, 0);
    order.push_back(0);
    newGid[0] = 0;
    for (uint16_t g = 1; g < fd->numGlyphs; ++g) {
        if (keep[g]) {
            newGid[g] = static_cast<uint16_t>(order.size());
            order.push_back(g);
        }
    }
    const uint16_t newCount = static_cast<uint16_t>(order.size());

    // ---------------- glyf / loca / hmtx
    std::vector<uint8_t> newGlyf;
    std::vector<uint32_t> newLoca;
    newLoca.push_back(0);
    std::vector<uint8_t> newHmtx;
    int16_t hx0 = 32767, hy0 = 32767, hx1 = -32768, hy1 = -32768;

    for (uint16_t g : order) {
        std::size_t s = 0, e = 0;
        std::vector<uint8_t> glyph;
        if (glyphRange(g, s, e)) {
            glyph.assign(file.begin() + std::ptrdiff_t(glyf->offset + s),
                         file.begin() + std::ptrdiff_t(glyf->offset + e));
            // 复合字形：重映射部件 gid
            forEachComponent(glyph, [&](std::size_t gidPos, uint16_t dep) {
                const uint16_t mapped = dep < fd->numGlyphs ? newGid[dep] : 0;
                if (gidPos + 1 < glyph.size()) putU16(glyph, gidPos, mapped);
            });
            if (glyph.size() >= 10) {
                const int16_t x0 = static_cast<int16_t>((uint16_t(glyph[2]) << 8) | glyph[3]);
                const int16_t y0 = static_cast<int16_t>((uint16_t(glyph[4]) << 8) | glyph[5]);
                const int16_t x1 = static_cast<int16_t>((uint16_t(glyph[6]) << 8) | glyph[7]);
                const int16_t y1 = static_cast<int16_t>((uint16_t(glyph[8]) << 8) | glyph[9]);
                hx0 = std::min(hx0, x0);
                hy0 = std::min(hy0, y0);
                hx1 = std::max(hx1, x1);
                hy1 = std::max(hy1, y1);
            }
        }
        newGlyf.insert(newGlyf.end(), glyph.begin(), glyph.end());
        // 每个字形按 4 字节对齐，老渲染器也能吃
        while (newGlyf.size() % 4 != 0) newGlyf.push_back(0);
        newLoca.push_back(static_cast<uint32_t>(newGlyf.size()));

        const uint16_t adv = g < fd->advance.size() ? fd->advance[g] : fd->unitsPerEm;
        const int16_t lsb = g < fd->lsb.size() ? fd->lsb[g] : 0;
        pushU16(newHmtx, adv);
        pushU16(newHmtx, static_cast<uint16_t>(lsb));
    }
    if (hx1 < hx0) {
        hx0 = hy0 = hx1 = hy1 = 0;
    }

    // ---------------- head / hhea / maxp / post / name
    std::vector<TableOut> tables;

    auto copyTable = [&](uint32_t tag, uint32_t maxLen) -> std::vector<uint8_t> {
        const detail::TableEntry* t = fd->table(tag);
        std::vector<uint8_t> v;
        if (!t) return v;
        std::size_t len = std::min<std::size_t>(t->length, maxLen ? maxLen : t->length);
        len = std::min<std::size_t>(len, file.size() - std::min<std::size_t>(t->offset, file.size()));
        v.assign(file.begin() + std::ptrdiff_t(t->offset), file.begin() + std::ptrdiff_t(t->offset + len));
        return v;
    };

    std::vector<uint8_t> head = copyTable(TAG_head, 54);
    if (head.size() < 54) return fail("head 表缺失或过短");
    putU32(head, 8, 0);                 // checkSumAdjustment 先清零
    putU16(head, 18, fd->unitsPerEm);
    putU16(head, 36, static_cast<uint16_t>(hx0));
    putU16(head, 38, static_cast<uint16_t>(hy0));
    putU16(head, 40, static_cast<uint16_t>(hx1));
    putU16(head, 42, static_cast<uint16_t>(hy1));
    putU16(head, 50, 1);  // indexToLocFormat = long
    tables.push_back({TAG_head, head});

    std::vector<uint8_t> hhea = copyTable(TAG_hhea, 36);
    if (hhea.size() < 36) return fail("hhea 表缺失或过短");
    putU16(hhea, 34, newCount);  // numberOfHMetrics
    tables.push_back({TAG_hhea, hhea});

    std::vector<uint8_t> maxp = copyTable(TAG_maxp, 32);
    if (maxp.size() < 6) return fail("maxp 表缺失");
    putU16(maxp, 4, newCount);
    tables.push_back({TAG_maxp, maxp});

    tables.push_back({TAG_hmtx, newHmtx});
    tables.push_back({TAG_glyf, newGlyf});
    {
        std::vector<uint8_t> locaOut;
        locaOut.reserve(newLoca.size() * 4);
        for (uint32_t v : newLoca) pushU32(locaOut, v);
        tables.push_back({TAG_loca, locaOut});
    }
    {
        // cmap 必须用"新字形号"，不能沿用原字体号
        std::vector<std::pair<uint32_t, uint16_t>> mapped;
        mapped.reserve(cmapPairs.size());
        for (const auto& p : cmapPairs) {
            const uint16_t ng = p.second < fd->numGlyphs ? newGid[p.second] : 0;
            if (ng != 0) mapped.emplace_back(p.first, ng);
        }
        tables.push_back({TAG_cmap, buildCmap(mapped)});
    }

    // post：统一成 3.0（无字形名），避免带字形名的表指错
    {
        std::vector<uint8_t> post = copyTable(TAG_post, 32);
        if (post.size() >= 4) {
            post.resize(32, 0);
            putU32(post, 0, 0x00030000u);
            tables.push_back({TAG_post, post});
        }
    }
    {
        std::vector<uint8_t> name = copyTable(TAG_name, 0);
        if (!name.empty()) tables.push_back({TAG_name, name});
    }
    {
        std::vector<uint8_t> os2 = copyTable(TAG_OS2, 0);
        if (!os2.empty()) tables.push_back({TAG_OS2, os2});
    }
    // 指令相关表原样搬（与字形号无关）
    for (uint32_t tag : {TAG_cvt, TAG_fpgm, TAG_prep, TAG_gasp}) {
        std::vector<uint8_t> t = copyTable(tag, 0);
        if (!t.empty()) tables.push_back({tag, t});
    }

    if (tables.size() > 64) return fail("表数量异常");

    std::sort(tables.begin(), tables.end(), [](const TableOut& a, const TableOut& b) { return a.tag < b.tag; });

    // ---------------- 组装 sfnt
    const uint16_t numTables = static_cast<uint16_t>(tables.size());
    uint32_t searchRange = 16;
    uint16_t entrySelector = 0;
    while (searchRange * 2 <= uint32_t(numTables) * 16) {
        searchRange *= 2;
        ++entrySelector;
    }
    const uint32_t rangeShift = uint32_t(numTables) * 16 - searchRange;

    out.reserve(1024 + newGlyf.size());
    pushU32(out, 0x00010000u);
    pushU16(out, numTables);
    pushU16(out, uint16_t(searchRange));
    pushU16(out, entrySelector);
    pushU16(out, uint16_t(rangeShift));

    const uint32_t dirSize = 12 + uint32_t(numTables) * 16;
    uint32_t cursor = dirSize;
    std::vector<uint32_t> offsets;
    offsets.reserve(numTables);
    for (const auto& t : tables) {
        offsets.push_back(cursor);
        cursor += static_cast<uint32_t>((t.bytes.size() + 3) & ~std::size_t(3));
    }
    for (std::size_t i = 0; i < tables.size(); ++i) {
        pushU32(out, tables[i].tag);
        pushU32(out, checksum(tables[i].bytes.data(), tables[i].bytes.size()));
        pushU32(out, offsets[i]);
        pushU32(out, static_cast<uint32_t>(tables[i].bytes.size()));
    }
    for (const auto& t : tables) {
        out.insert(out.end(), t.bytes.begin(), t.bytes.end());
        while (out.size() % 4 != 0) out.push_back(0);
    }

    // ---------------- head.checkSumAdjustment
    const uint32_t total = checksum(out.data(), out.size());
    const uint32_t adjust = 0xB1B0AFBAu - total;
    // head 在新文件里的位置
    for (std::size_t i = 0; i < tables.size(); ++i) {
        if (tables[i].tag == TAG_head) {
            putU32(out, offsets[i] + 8, adjust);
            break;
        }
    }

    if (stats) {
        stats->codepoints = codepoints.size();
        stats->glyphs = newCount;
        stats->bytes = out.size();
        stats->keptTables = tables.size();
        stats->droppedTables = fd->tables.size() >= tables.size() ? fd->tables.size() - tables.size() : 0;
    }
    return true;
}

} // namespace nfont
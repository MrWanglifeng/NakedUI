#include "color_data.h"

#include "face_data.h"
#include "reader.h"

namespace nfont {
namespace detail {

// COLR + CPAL 一起解析（图层颜色要用 CPAL 的调色板）
bool parseColor(const FaceData& f, ColorData& out) {
    out = ColorData();
    out.tried = true;

    const TableEntry* colr = f.table(TAG_COLR);
    const TableEntry* cpal = f.table(TAG_CPAL);
    out.info.hasSbix = f.table(TAG_sbix) != nullptr;
    out.info.hasCbdt = f.table(TAG_CBDT) != nullptr;

    // ---------------- CPAL
    if (cpal) {
        const Reader& r = f.r;
        uint32_t p = cpal->offset;
        const uint16_t version = r.u16(p);
        const uint16_t numPaletteEntries = r.u16(p + 2);
        const uint16_t numPalettes = r.u16(p + 4);
        const uint16_t numColorRecords = r.u16(p + 6);
        const uint32_t colorRecordsOffset = r.u32(p + 8);
        (void)version;
        if (r.ok() && numPaletteEntries > 0 && numPalettes > 0 && numPalettes < 4096) {
            out.info.hasCpal = true;
            out.info.numPaletteEntries = numPaletteEntries;
            out.info.numPalettes = numPalettes;
            out.paletteStarts.resize(numPalettes);
            std::vector<ColorRGBA> records;
            records.reserve(numColorRecords);
            for (uint16_t i = 0; i < numColorRecords; ++i) {
                // BGRA 顺序
                const uint32_t q = p + colorRecordsOffset + uint32_t(i) * 4u;
                ColorRGBA c;
                c.b = r.u8(q);
                c.g = r.u8(q + 1);
                c.r = r.u8(q + 2);
                c.a = r.u8(q + 3);
                records.push_back(c);
            }
            if (!r.ok()) {
                out.info.hasCpal = false;
                records.clear();
            }
            // 只把 0 号调色板拍平到 palette，其余记录起始位置留档
            for (uint16_t pi = 0; pi < numPalettes; ++pi) {
                const uint16_t start = r.u16(p + 12 + uint32_t(pi) * 2u);
                out.paletteStarts[pi] = start;
            }
            if (!records.empty()) {
                const uint32_t start = out.paletteStarts.empty() ? 0u : out.paletteStarts[0];
                for (uint16_t i = 0; i < numPaletteEntries; ++i) {
                    const uint32_t idx = start + i;
                    out.palette.push_back(idx < records.size() ? records[idx] : ColorRGBA{});
                }
            }
        }
    }

    // ---------------- COLR
    if (colr) {
        const Reader& r = f.r;
        uint32_t p = colr->offset;
        const uint16_t version = r.u16(p);
        const uint16_t numBase = r.u16(p + 2);
        const uint32_t baseOff = r.u32(p + 4);
        const uint32_t layerOff = r.u32(p + 8);
        const uint16_t numLayers = r.u16(p + 12);
        if (r.ok()) {
            out.info.hasColrV0 = true;
            out.info.hasColrV1 = version >= 1;
            if (numBase < 65535 && numLayers < 65535) {
                out.baseGlyphs.reserve(numBase);
                for (uint16_t i = 0; i < numBase; ++i) {
                    const uint32_t q = p + baseOff + uint32_t(i) * 6u;
                    ColorData::BaseRecord rec;
                    rec.gid = r.u16(q);
                    rec.firstLayer = r.u16(q + 2);
                    rec.numLayers = r.u16(q + 4);
                    if (!r.ok()) break;
                    out.baseGlyphs.emplace(rec.gid, rec);
                }
                out.layers.reserve(numLayers);
                for (uint16_t i = 0; i < numLayers; ++i) {
                    const uint32_t q = p + layerOff + uint32_t(i) * 4u;
                    ColorLayer l;
                    l.gid = r.u16(q);
                    l.paletteIndex = r.u16(q + 2);
                    if (!r.ok()) break;
                    out.layers.push_back(l);
                }
            }
            if (!r.ok()) out.info.hasColrV0 = false;
        }
        // ---- v1：BaseGlyphList / LayerList / 变体存储
        if (version >= 1) {
            const uint32_t baseGlyphList = r.u32(p + 14);
            const uint32_t layerList = r.u32(p + 18);
            const uint32_t clipList = r.u32(p + 22);
            const uint32_t varStore = r.u32(p + 30);
            if (r.ok() && baseGlyphList != 0) {
                const uint32_t bl = p + baseGlyphList;
                const uint32_t count = r.u32(bl);
                if (r.ok() && count < 65535) {
                    out.colrV1 = true;
                    out.v1LayerList = layerList != 0 ? p + layerList : 0;
                    out.v1ClipList = clipList != 0 ? p + clipList : 0;
                    out.v1VarStore = varStore != 0 ? p + varStore : 0;
                    out.paintIndex.reserve(count);
                    for (uint32_t i = 0; i < count; ++i) {
                        const uint32_t q = bl + 4 + i * 6u;
                        const uint16_t gid = r.u16(q);
                        const uint32_t paintOff = r.u32(q + 2);
                        if (!r.ok()) break;
                        out.paintIndex.emplace(gid, bl + paintOff);
                    }
                }
            }
        }
    }
    return out.info.hasColrV0 || out.info.hasCpal;
}

} // namespace detail
} // namespace nfont
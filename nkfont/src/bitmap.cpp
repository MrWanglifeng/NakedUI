// NakedFont - 位图字形解析（sbix / CBDT+CBLC）
//
// 只做"定位并取出原始编码数据"，PNG/JPEG 解码留给渲染端：
// 这样核心库保持零依赖，渲染端可以复用已有的 WIC/stb_image。
#include "face_data.h"
#include "reader.h"

#include <cstdlib>
#include <string>
#include <vector>

namespace nfont {
namespace detail {
namespace {

constexpr uint32_t kMaxBitmapBytes = 8u * 1024u * 1024u;  // 单张 8MB 上限，防异常字体

bool readSbix(const FaceData& f, uint16_t gid, uint16_t preferPpem, BitmapGlyph& out, std::string* detail) {
    const TableEntry* t = f.table(TAG_sbix);
    if (t == nullptr) return false;
    Reader r(f.data.data(), f.data.size());
    const uint32_t base = t->offset;
    const uint32_t numStrikes = r.u32(base + 4);
    if (!r.ok() || numStrikes == 0 || numStrikes > 64) return false;

    // 选 ppem 最接近的 strike
    uint32_t best = 0;
    int bestDiff = 1 << 30;
    for (uint32_t i = 0; i < numStrikes; ++i) {
        const uint32_t so = base + r.u32(base + 8 + i * 4);
        const uint16_t ppem = r.u16(so);
        if (!r.ok()) return false;
        const int diff = std::abs(int(ppem) - int(preferPpem));
        if (diff < bestDiff) {
            bestDiff = diff;
            best = so;
        }
    }
    const uint16_t ppem = r.u16(best);
    if (gid >= f.numGlyphs) return false;
    const uint32_t offStart = best + 4 + uint32_t(gid) * 4u;   // 偏移数组紧跟 ppem/ppi
    const uint32_t g0 = r.u32(offStart);
    const uint32_t g1 = r.u32(offStart + 4);
    if (!r.ok() || g1 <= g0 || g1 - g0 > kMaxBitmapBytes) return false;

    const uint32_t dataOff = best + g0;
    const int16_t originX = r.i16(dataOff);
    const int16_t originY = r.i16(dataOff + 2);
    const uint32_t type = r.u32(dataOff + 4);
    if (!r.ok()) return false;

    BitmapFormat fmt = BitmapFormat::None;
    if (type == 0x706E6720u) fmt = BitmapFormat::Png;        // 'png '
    else if (type == 0x6A706720u) fmt = BitmapFormat::Jpeg;  // 'jpg '
    else if (type == 0x74696666u) fmt = BitmapFormat::Tiff;  // 'tiff'
    else if (type == 0x64757065u) fmt = BitmapFormat::Duplicate;
    if (fmt == BitmapFormat::None) {
        if (detail) *detail = "sbix 图形类型不支持";
        return false;
    }

    out = BitmapGlyph{};
    out.ppem = ppem;
    out.bearingX = originX;
    out.bearingY = originY;
    // sbix 不带像素度量：hmtx 里是设计单位，不能当像素用，这里置 0 表示"调用方按 hmtx 换算"
    out.advance = 0;
    out.format = fmt;
    out.fromSbix = true;
    if (fmt == BitmapFormat::Duplicate) {
        // dup 只是"另一字形同一张图"，直接把那个字形的数据取出来
        const uint16_t target = r.u16(dataOff + 8);
        if (!r.ok() || target == gid) return false;
        BitmapGlyph other;
        if (!readSbix(f, target, ppem, other, nullptr)) return false;
        out.data = std::move(other.data);
        out.width = other.width;
        out.height = other.height;
        return true;
    }
    const uint8_t* png = f.data.data() + dataOff + 8;
    const size_t pngLen = size_t(best + g1) - (dataOff + 8);
    out.data.assign(png, png + pngLen);
    // sbix 的宽高只存在于 PNG/JPEG 头里：PNG 顺手读 IHDR，JPEG 交给渲染端
    if (fmt == BitmapFormat::Png && pngLen > 24 && png[1] == 'P' && png[2] == 'N' && png[3] == 'G') {
        const uint32_t w = (uint32_t(png[16]) << 24) | (uint32_t(png[17]) << 16) | (uint32_t(png[18]) << 8) | png[19];
        const uint32_t h = (uint32_t(png[20]) << 24) | (uint32_t(png[21]) << 16) | (uint32_t(png[22]) << 8) | png[23];
        if (w <= 65535 && h <= 65535) {
            out.width = uint16_t(w);
            out.height = uint16_t(h);
        }
    }
    return true;
}

struct CbdtPick {
    uint32_t imageOff = 0;   // CBDT 内绝对偏移
    uint32_t imageLen = 0;
    uint16_t imageFormat = 0;
    uint16_t ppem = 0;
    bool bigMetrics = false;
    uint8_t metrics[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    int32_t dataPos = 0;     // 图像数据起点（跳过 metrics/长度字段）
};

bool readCbdt(const FaceData& f, uint16_t gid, uint16_t preferPpem, BitmapGlyph& out, std::string* detail) {
    const TableEntry* cblc = f.table(TAG_CBLC);
    const TableEntry* cbdt = f.table(TAG_CBDT);
    if (cblc == nullptr || cbdt == nullptr) return false;
    Reader r(f.data.data(), f.data.size());
    const uint32_t base = cblc->offset;
    const uint32_t numSizes = r.u32(base + 4);
    if (!r.ok() || numSizes == 0 || numSizes > 64) return false;

    // 选 ppem 最接近、且覆盖该 gid 的大小
    int bestDiff = 1 << 30;
    CbdtPick pick;
    bool found = false;
    for (uint32_t i = 0; i < numSizes; ++i) {
        const uint32_t st = base + 8 + i * 48u;
        const uint16_t startGid = r.u16(st + 40);
        const uint16_t endGid = r.u16(st + 42);
        const uint8_t ppemX = r.u8(st + 44);
        if (!r.ok()) return false;
        if (gid < startGid || gid > endGid) continue;
        const int diff = std::abs(int(ppemX) - int(preferPpem));
        if (diff >= bestDiff) continue;

        const uint32_t arrayBase = base + r.u32(st);
        const uint32_t subCount = r.u32(st + 8);
        for (uint32_t k = 0; k < subCount && r.ok(); ++k) {
            const uint32_t e = arrayBase + k * 8u;
            const uint16_t first = r.u16(e);
            const uint16_t last = r.u16(e + 2);
            const uint32_t subOff = arrayBase + r.u32(e + 4);
            if (gid < first || gid > last) continue;
            const uint16_t indexFormat = r.u16(subOff);
            const uint16_t imageFormat = r.u16(subOff + 2);
            const uint32_t imageDataOffset = r.u32(subOff + 4);
            if (!r.ok()) return false;
            if (imageFormat != 17 && imageFormat != 18 && imageFormat != 19) continue;

            uint32_t relStart = 0;
            uint32_t relEnd = 0;
            CbdtPick cand;
            cand.imageFormat = imageFormat;
            cand.ppem = ppemX;
            cand.bigMetrics = (imageFormat == 18);
            if (indexFormat == 1 || indexFormat == 3) {
                const uint32_t step = indexFormat == 1 ? 4u : 2u;
                const uint32_t q = subOff + 8 + uint32_t(gid - first) * step;
                const uint32_t q2 = q + step;
                relStart = indexFormat == 1 ? r.u32(q) : r.u16(q);
                relEnd = indexFormat == 1 ? r.u32(q2) : r.u16(q2);
            } else if (indexFormat == 2) {
                const uint32_t imageSize = r.u32(subOff + 8);
                relStart = uint32_t(gid - first) * imageSize;
                relEnd = relStart + imageSize;
                for (int b = 0; b < 8; ++b) cand.metrics[b] = r.u8(subOff + 12 + b);
            } else if (indexFormat == 4) {
                const uint32_t n = r.u32(subOff + 8);
                for (uint32_t j = 0; j < n && r.ok(); ++j) {
                    const uint32_t q = subOff + 12 + j * 4u;
                    if (r.u16(q) == gid) {
                        relStart = r.u16(q + 2);
                        relEnd = relStart;  // 长度靠下一项推，退化处理
                        const uint32_t qn = q + 4;
                        if (j + 1 < n && r.u16(qn) == gid + 1) relEnd = r.u16(qn + 2);
                        break;
                    }
                }
                if (relEnd <= relStart) continue;
            } else if (indexFormat == 5) {
                const uint32_t imageSize = r.u32(subOff + 8);
                for (int b = 0; b < 8; ++b) cand.metrics[b] = r.u8(subOff + 12 + b);
                const uint32_t n = r.u32(subOff + 20);
                for (uint32_t j = 0; j < n && r.ok(); ++j) {
                    const uint32_t q = subOff + 24 + j * 2u;
                    if (r.u16(q) == gid) {
                        relStart = imageSize * j;
                        relEnd = relStart + imageSize;
                        break;
                    }
                }
            } else {
                continue;
            }
            if (!r.ok() || relEnd <= relStart) continue;
            cand.imageOff = uint32_t(cbdt->offset) + imageDataOffset + relStart;
            cand.imageLen = std::min(relEnd - relStart, kMaxBitmapBytes);
            bestDiff = diff;
            pick = cand;
            found = true;
            break;
        }
    }
    if (!found) {
        if (detail) *detail = "CBDT/CBLC 没有该字形在该尺寸下的位图";
        return false;
    }

    // 解析图像头：17/18 带 metrics，19 依赖子表 metrics
    uint32_t p = pick.imageOff;
    uint32_t dataLen = 0;
    int height = 0;
    int width = 0;
    int bearingX = 0;
    int bearingY = 0;
    int advance = 0;
    if (pick.imageFormat == 17) {
        height = r.u8(p);
        width = r.u8(p + 1);
        bearingX = r.i8(p + 2);
        bearingY = r.i8(p + 3);
        advance = r.u8(p + 4);
        p += 5;
    } else if (pick.imageFormat == 18) {
        height = r.u8(p);
        width = r.u8(p + 1);
        bearingX = r.i8(p + 2);
        bearingY = r.i8(p + 3);
        advance = r.u8(p + 4);
        p += 8;
    } else {  // 19
        height = pick.metrics[0];
        width = pick.metrics[1];
        bearingX = int8_t(pick.metrics[2]);
        bearingY = int8_t(pick.metrics[3]);
        advance = pick.metrics[4];
    }
    dataLen = r.u32(p);
    p += 4;
    if (!r.ok() || dataLen == 0 || dataLen > kMaxBitmapBytes || p + dataLen > f.data.size()) {
        if (detail) *detail = "CBDT 图像数据越界";
        return false;
    }

    out = BitmapGlyph{};
    out.ppem = pick.ppem;
    out.width = uint16_t(width);
    out.height = uint16_t(height);
    out.bearingX = int16_t(bearingX);
    out.bearingY = int16_t(bearingY);
    out.advance = int16_t(advance);
    out.format = (pick.imageFormat == 19) ? BitmapFormat::Bgra : BitmapFormat::Png;
    out.fromSbix = false;
    out.data.assign(f.data.data() + p, f.data.data() + p + dataLen);
    return true;
}

} // namespace

bool bitmapGlyphLookup(const FaceData& f, uint16_t gid, uint16_t preferPpem, BitmapGlyph& out,
                       std::string* detail) {
    if (readSbix(f, gid, preferPpem, out, detail)) return true;
    if (readCbdt(f, gid, preferPpem, out, detail)) return true;
    if (detail && detail->empty()) *detail = "该字体没有 sbix / CBDT 位图";
    return false;
}

} // namespace detail
} // namespace nfont
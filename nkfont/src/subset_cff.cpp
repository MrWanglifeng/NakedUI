#include "face_data.h"
#include "reader.h"
#include "nfont/subset.h"

using namespace nfont::detail;

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace nfont {
namespace {

constexpr uint32_t tagCFF_ = makeTag('C', 'F', 'F', ' ');
constexpr uint32_t tagOTTO = makeTag('O', 'T', 'T', 'O');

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

// CFF INDEX：count + offSize + offsets + data
struct CffIndex {
    bool ok = false;
    std::size_t count = 0;
    std::size_t end = 0;  // INDEX 之后的下一个字节
    std::vector<std::pair<std::size_t, std::size_t>> items;  // (start, len)，绝对偏移
};

CffIndex readIndex(const uint8_t* d, std::size_t n, std::size_t off) {
    CffIndex idx;
    if (off + 2 > n) return idx;
    const std::size_t count = (std::size_t(d[off]) << 8) | d[off + 1];
    if (count == 0) {
        idx.ok = true;
        idx.count = 0;
        idx.end = off + 2;
        return idx;
    }
    if (off + 3 > n) return idx;
    const int offSize = d[off + 2];
    if (offSize < 1 || offSize > 4) return idx;
    const std::size_t arr = off + 3;
    if (arr + (count + 1) * std::size_t(offSize) > n) return idx;
    auto readOff = [&](std::size_t i) -> std::size_t {
        std::size_t v = 0;
        for (int k = 0; k < offSize; ++k) v = (v << 8) | d[arr + i * std::size_t(offSize) + std::size_t(k)];
        return v;
    };
    const std::size_t dataStart = arr + (count + 1) * std::size_t(offSize) - 1;
    idx.items.reserve(count);
    std::size_t prev = readOff(0);
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t next = readOff(i + 1);
        if (next < prev) return idx;
        const std::size_t start = dataStart + prev;
        const std::size_t len = next - prev;
        if (start + len > n) return idx;
        idx.items.emplace_back(start, len);
        prev = next;
    }
    idx.count = count;
    idx.ok = true;
    idx.end = dataStart + prev;
    return idx;
}

// 写 INDEX（count 已知为空时也要写 2 字节 0）
std::vector<uint8_t> writeIndex(const std::vector<std::vector<uint8_t>>& items) {
    std::vector<uint8_t> out;
    if (items.empty()) {
        pushU16(out, 0);
        return out;
    }
    std::size_t total = 1;
    for (const auto& it : items) total += it.size();
    int offSize = 1;
    while (total >= (std::size_t(1) << (8 * offSize)) && offSize < 4) ++offSize;
    pushU16(out, uint16_t(items.size()));
    out.push_back(uint8_t(offSize));
    std::size_t running = 1;
    auto pushOff = [&](std::size_t v) {
        for (int k = offSize - 1; k >= 0; --k) out.push_back(uint8_t((v >> (8 * k)) & 0xFF));
    };
    pushOff(running);
    for (const auto& it : items) {
        running += it.size();
        pushOff(running);
    }
    for (const auto& it : items) out.insert(out.end(), it.begin(), it.end());
    return out;
}

// CFF DICT 的一条：保留原始操作数字节，只重写偏移类操作符
struct DictEntry {
    int op = 0;  // 单字节操作符；12 x 用 1200 + x
    std::string operands;  // 原始操作数字节
    std::vector<int32_t> ints;  // 若全是整数，这里同步存数值
    bool allInts = true;
};

bool parseDict(const uint8_t* d, std::size_t n, std::size_t off, std::size_t len, std::vector<DictEntry>& out) {
    std::size_t i = off;
    const std::size_t end = std::min(n, off + len);
    DictEntry cur;
    while (i < end) {
        const uint8_t b = d[i];
        if (b <= 21) {  // 操作符
            int op = b;
            std::size_t adv = 1;
            if (b == 12) {
                if (i + 1 >= end) return false;
                op = 1200 + d[i + 1];
                adv = 2;
            }
            cur.op = op;
            out.push_back(cur);
            cur = DictEntry();
            i += adv;
            continue;
        }
        int32_t v = 0;
        bool isInt = true;
        std::size_t adv = 1;
        if (b >= 32 && b <= 246) {
            v = int(b) - 139;
        } else if (b >= 247 && b <= 250) {
            if (i + 1 >= end) return false;
            v = (int(b) - 247) * 256 + int(d[i + 1]) + 108;
            adv = 2;
        } else if (b >= 251 && b <= 254) {
            if (i + 1 >= end) return false;
            v = -(int(b) - 251) * 256 - int(d[i + 1]) - 108;
            adv = 2;
        } else if (b == 28) {
            if (i + 2 >= end) return false;
            v = int16_t((uint16_t(d[i + 1]) << 8) | d[i + 2]);
            adv = 3;
        } else if (b == 29) {
            if (i + 4 >= end) return false;
            v = int32_t((uint32_t(d[i + 1]) << 24) | (uint32_t(d[i + 2]) << 16) | (uint32_t(d[i + 3]) << 8) | d[i + 4]);
            adv = 5;
        } else if (b == 30) {  // real
            isInt = false;
            std::size_t k = i + 1;
            bool done = false;
            while (k < end) {
                const uint8_t byte = d[k++];
                if ((byte & 0x0F) == 0x0F || (byte >> 4) == 0x0F) {
                    done = true;
                    break;
                }
            }
            if (!done) return false;
            adv = k - i;
        } else if (b == 255) {  // 16.16 fixed
            if (i + 4 >= end) return false;
            isInt = false;
            adv = 5;
        } else {
            return false;
        }
        cur.operands.append(reinterpret_cast<const char*>(d + i), adv);
        if (isInt) cur.ints.push_back(v);
        else cur.allInts = false;
        i += adv;
    }
    return i == end;
}

void pushDictInt(std::vector<uint8_t>& b, int32_t v) {
    b.push_back(29);
    pushU32(b, uint32_t(v));
}

void pushDictOp(std::vector<uint8_t>& b, int op) {
    if (op >= 1200) {
        b.push_back(12);
        b.push_back(uint8_t(op - 1200));
    } else {
        b.push_back(uint8_t(op));
    }
}

// 字符集：gid → SID
bool readCharset(const uint8_t* d, std::size_t n, std::size_t off, std::size_t numGlyphs,
                 std::vector<uint16_t>& sidOf) {
    sidOf.assign(numGlyphs, 0);
    if (off == 0 || off + 1 > n) return false;  // 0 = ISOAdobe 预定义，这里不支持
    const uint8_t fmt = d[off];
    std::size_t p = off + 1;
    std::size_t gid = 1;
    if (fmt == 0) {
        while (gid < numGlyphs) {
            if (p + 2 > n) return false;
            sidOf[gid++] = uint16_t((d[p] << 8) | d[p + 1]);
            p += 2;
        }
        return true;
    }
    if (fmt == 1 || fmt == 2) {
        while (gid < numGlyphs) {
            if (p + (fmt == 1 ? 3u : 4u) > n) return false;
            const uint16_t first = uint16_t((d[p] << 8) | d[p + 1]);
            p += 2;
            std::size_t left = 0;
            if (fmt == 1) {
                left = d[p++];
            } else {
                left = (std::size_t(d[p]) << 8) | d[p + 1];
                p += 2;
            }
            for (std::size_t k = 0; k <= left && gid < numGlyphs; ++k) sidOf[gid++] = uint16_t(first + k);
        }
        return true;
    }
    return false;
}

// 扫 charstring 里是否有 endchar 带 4 个操作数（seac 合成），子集不支持
bool usesSeac(const uint8_t* d, std::size_t n, std::size_t off, std::size_t len, int& argsAtEndchar) {
    std::size_t i = off;
    const std::size_t end = off + len;
    int args = 0;
    int stems = 0;
    argsAtEndchar = 0;
    while (i < end && i < n) {
        const uint8_t b = d[i];
        if (b >= 32 || b == 28) {  // 操作数
            if (b == 28) i += 3;
            else if (b >= 32 && b <= 246) i += 1;
            else if (b >= 247 && b <= 254) i += 2;
            else i += 5;  // 255
            ++args;
            continue;
        }
        if (b == 12) {
            i += 2;
            args = 0;
            continue;
        }
        if (b == 1 || b == 3 || b == 18 || b == 23) {
            stems += args / 2;
            args = 0;
            ++i;
            continue;
        }
        if (b == 19 || b == 20) {
            stems += args / 2;
            args = 0;
            i += 1 + std::size_t((stems + 7) / 8);
            continue;
        }
        if (b == 14) {  // endchar
            argsAtEndchar = args;
            if (args >= 4) return true;
            args = 0;
            ++i;
            continue;
        }
        args = 0;
        ++i;
    }
    return false;
}

} // namespace

// CFF（非 CID）子集：重建 CharStrings INDEX + charset + Top DICT，其余按块搬运
bool subsetCff(const Face& face, const std::vector<uint32_t>& codepoints, std::vector<uint8_t>& out,
               SubsetStats* stats, std::string* detail) {
    out.clear();
    auto fail = [&](const std::string& msg) {
        if (detail) *detail = msg;
        return false;
    };
    if (!face.valid()) return fail("字体无效");
    const detail::FaceData* fd = detail::faceDataOf(face);
    if (!fd) return fail("无法访问内部数据");
    const detail::TableEntry* cffTable = fd->table(tagCFF_);
    if (!cffTable) return fail("没有 CFF 表");
    const detail::ByteBlock& file = fd->data;
    if (cffTable->offset + cffTable->length > file.size()) return fail("CFF 越界");
    const uint8_t* d = file.data() + cffTable->offset;
    const std::size_t n = cffTable->length;

    if (n < 4) return fail("CFF 过短");
    const uint8_t major = d[0];
    if (major != 1) return fail("只支持 CFF 1.0（CFF2 需要另一套表结构）");
    const std::size_t hdrSize = d[2];
    if (hdrSize < 4 || hdrSize > n) return fail("CFF 头长度异常");

    const CffIndex nameIdx = readIndex(d, n, hdrSize);
    if (!nameIdx.ok || nameIdx.count == 0) return fail("Name INDEX 解析失败");
    const CffIndex topIdx = readIndex(d, n, nameIdx.end);
    if (!topIdx.ok || topIdx.count != 1) return fail("Top DICT INDEX 解析失败（只处理单字体）");
    const CffIndex strIdx = readIndex(d, n, topIdx.end);
    if (!strIdx.ok) return fail("String INDEX 解析失败");
    const CffIndex gsubrIdx = readIndex(d, n, strIdx.end);
    if (!gsubrIdx.ok) return fail("Global Subr INDEX 解析失败");

    std::vector<DictEntry> topDict;
    if (!parseDict(d, n, topIdx.items[0].first, topIdx.items[0].second, topDict)) return fail("Top DICT 解析失败");

    int32_t charStringsOff = -1;
    int32_t charsetOff = -1;
    int32_t encodingOff = -1;
    int32_t privSize = -1;
    int32_t privOff = -1;
    for (const auto& e : topDict) {
        if (e.op == 17 && e.ints.size() == 1) charStringsOff = e.ints[0];
        else if (e.op == 15 && e.ints.size() == 1) charsetOff = e.ints[0];
        else if (e.op == 16 && e.ints.size() == 1) encodingOff = e.ints[0];
        else if (e.op == 18 && e.ints.size() == 2) {
            privSize = e.ints[0];
            privOff = e.ints[1];
        } else if (e.op == 1230 || e.op == 1236 || e.op == 1237) {
            return fail("CID-keyed CFF（带 ROS/FDArray/FDSelect）暂不支持子集");
        }
    }
    if (charStringsOff <= 0) return fail("Top DICT 缺少 CharStrings");
    (void)encodingOff;

    const CffIndex cs = readIndex(d, n, std::size_t(charStringsOff));
    if (!cs.ok || cs.count == 0) return fail("CharStrings INDEX 解析失败");
    const std::size_t numGlyphs = cs.count;
    if (fd->numGlyphs != 0 && fd->numGlyphs != numGlyphs) return fail("maxp 与 CharStrings 字形数不一致");

    std::vector<uint16_t> sidOf;
    if (!readCharset(d, n, std::size_t(charsetOff < 0 ? 0 : charsetOff), numGlyphs, sidOf)) {
        return fail("字符集解析失败（预定义 ISOAdobe 字符集暂不支持）");
    }

    // ---------------- 收集字形
    std::vector<bool> keep(numGlyphs, false);
    keep[0] = true;
    std::vector<std::pair<uint32_t, uint16_t>> cmapPairs;
    for (uint32_t cp : codepoints) {
        const uint16_t gid = face.glyphIndex(cp);
        if (gid == 0 || gid >= numGlyphs) continue;
        if (!keep[gid]) keep[gid] = true;
        cmapPairs.emplace_back(cp, gid);
    }
    if (cmapPairs.empty()) return fail("给定码位在该字体里都没有字形");

    for (uint16_t g = 0; g < numGlyphs; ++g) {
        if (!keep[g]) continue;
        int args = 0;
        if (usesSeac(d, n, cs.items[g].first, cs.items[g].second, args)) {
            return fail("字形 " + std::to_string(g) + " 使用 seac 合成（endchar 带 4 个操作数），子集暂不支持");
        }
    }

    std::vector<uint16_t> order;
    std::vector<uint16_t> newGid(numGlyphs, 0);
    order.push_back(0);
    for (uint16_t g = 1; g < numGlyphs; ++g) {
        if (keep[g]) {
            newGid[g] = uint16_t(order.size());
            order.push_back(g);
        }
    }
    const uint16_t newCount = uint16_t(order.size());

    // ---------------- 私有 DICT（Local Subrs 与 DICT 一起整块搬运，不单独重建）
    std::vector<DictEntry> privDict;
    if (privOff > 0 && privSize >= 0 && std::size_t(privOff + privSize) <= n) {
        parseDict(d, n, std::size_t(privOff), std::size_t(privSize), privDict);
    }

    // ---------------- 新 CharStrings INDEX（原样搬运，子程序表随后整块带上）
    std::vector<std::vector<uint8_t>> newCs;
    newCs.reserve(newCount);
    for (uint16_t g : order) {
        const auto& it = cs.items[g];
        newCs.emplace_back(d + it.first, d + it.first + it.second);
    }
    const std::vector<uint8_t> charStrings = writeIndex(newCs);

    // ---------------- 新 charset（format 0，gid 升序）
    std::vector<uint8_t> charset;
    charset.push_back(0);
    for (uint16_t g = 1; g < newCount; ++g) {
        const uint16_t sid = order[g] < sidOf.size() ? sidOf[order[g]] : 0;
        pushU16(charset, sid);
    }

    // ---------------- Private DICT + Local Subrs 整块搬运（DICT 内的子程序相对偏移因此仍然成立）
    std::vector<uint8_t> privChunk;
    const int32_t newPrivSize = privSize > 0 ? privSize : 0;
    if (privOff > 0 && privSize >= 0 && std::size_t(privOff + privSize) <= n) {
        std::size_t chunkEnd = std::size_t(privOff + privSize);
        for (const auto& e : privDict) {
            if (e.op == 19 && e.ints.size() == 1 && e.ints[0] > 0) {
                const CffIndex subrs = readIndex(d, n, std::size_t(privOff) + std::size_t(e.ints[0]));
                if (subrs.ok) chunkEnd = std::max(chunkEnd, subrs.end);
            }
        }
        if (chunkEnd > n) chunkEnd = n;
        privChunk.assign(d + privOff, d + chunkEnd);
    }

    // ---------------- 组装 CFF
    std::vector<std::vector<uint8_t>> nameItems;
    for (const auto& it : nameIdx.items) nameItems.emplace_back(d + it.first, d + it.first + it.second);

    // 第一遍：占位的 Top DICT，先算长度；偏移值固定 5 字节，长度与数值无关
    auto buildTopDict = [&](int32_t charsetAbs, int32_t csAbs, int32_t privAbs) {
        std::vector<uint8_t> t;
        for (const auto& e : topDict) {
            if (e.op == 15 || e.op == 16 || e.op == 17 || e.op == 18) continue;  // 偏移类，稍后重写
            if (e.op == 1230 || e.op == 1236 || e.op == 1237) continue;
            t.insert(t.end(), e.operands.begin(), e.operands.end());
            pushDictOp(t, e.op);
        }
        if (charsetAbs > 0) {
            pushDictInt(t, charsetAbs);
            pushDictOp(t, 15);
        }
        pushDictInt(t, csAbs);
        pushDictOp(t, 17);
        if (privAbs > 0 && !privChunk.empty()) {
            pushDictInt(t, newPrivSize);  // 只覆盖 DICT 本身，局部子程序在 DICT 之外
            pushDictInt(t, privAbs);
            pushDictOp(t, 18);
        }
        return t;
    };

    // 测量长度时用占位正值，保证与最终布局的键数量一致（偏移量都是 5 字节）
    std::vector<uint8_t> topDictBytes = buildTopDict(1, 1, privChunk.empty() ? 0 : 1);
    const std::vector<uint8_t> topIdxBytes = writeIndex({topDictBytes});

    const std::size_t headerLen = 4;
    const std::vector<uint8_t> nameIdxBytes = writeIndex(nameItems);
    const std::vector<uint8_t> strIdxBytes =
        [&] {
            std::vector<std::vector<uint8_t>> items;
            for (const auto& it : strIdx.items) items.emplace_back(d + it.first, d + it.first + it.second);
            return writeIndex(items);
        }();
    const std::vector<uint8_t> gsubrBytes =
        [&] {
            std::vector<std::vector<uint8_t>> items;
            for (const auto& it : gsubrIdx.items) items.emplace_back(d + it.first, d + it.first + it.second);
            return writeIndex(items);
        }();

    const std::size_t charsetAbs = headerLen + nameIdxBytes.size() + topIdxBytes.size() + strIdxBytes.size() + gsubrBytes.size();
    const std::size_t csAbs = charsetAbs + charset.size();
    const std::size_t privAbs = csAbs + charStrings.size();

    topDictBytes = buildTopDict(int32_t(charsetAbs), int32_t(csAbs), privChunk.empty() ? 0 : int32_t(privAbs));
    const std::vector<uint8_t> topIdxFinal = writeIndex({topDictBytes});
    if (topIdxFinal.size() != topIdxBytes.size()) return fail("Top DICT 重建长度不稳定");

    std::vector<uint8_t> cff;
    cff.reserve(privAbs + privChunk.size());
    cff.push_back(1);            // major
    cff.push_back(0);            // minor
    cff.push_back(4);            // hdrSize
    cff.push_back(d[3]);         // offSize
    cff.insert(cff.end(), nameIdxBytes.begin(), nameIdxBytes.end());
    cff.insert(cff.end(), topIdxFinal.begin(), topIdxFinal.end());
    cff.insert(cff.end(), strIdxBytes.begin(), strIdxBytes.end());
    cff.insert(cff.end(), gsubrBytes.begin(), gsubrBytes.end());
    cff.insert(cff.end(), charset.begin(), charset.end());
    cff.insert(cff.end(), charStrings.begin(), charStrings.end());
    cff.insert(cff.end(), privChunk.begin(), privChunk.end());

    // ---------------- 组装 OTTO sfnt
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> tables;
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
    putU32(head, 8, 0);
    putU16(head, 18, fd->unitsPerEm);
    putU16(head, 36, uint16_t(int16_t(fd->headXMin)));
    putU16(head, 38, uint16_t(int16_t(fd->headYMin)));
    putU16(head, 40, uint16_t(int16_t(fd->headXMax)));
    putU16(head, 42, uint16_t(int16_t(fd->headYMax)));
    putU16(head, 50, 0);  // CFF 不用 loca
    tables.push_back({TAG_head, head});

    std::vector<uint8_t> hhea = copyTable(TAG_hhea, 36);
    if (hhea.size() < 36) return fail("hhea 表缺失或过短");
    putU16(hhea, 34, newCount);
    tables.push_back({TAG_hhea, hhea});

    // maxp 0.5：版本号 + 字形数
    std::vector<uint8_t> maxp;
    pushU32(maxp, 0x00005000u);
    pushU16(maxp, newCount);
    tables.push_back({TAG_maxp, maxp});

    std::vector<uint8_t> hmtx;
    for (uint16_t g : order) {
        const uint16_t adv = g < fd->advance.size() ? fd->advance[g] : fd->unitsPerEm;
        const int16_t lsb = g < fd->lsb.size() ? fd->lsb[g] : 0;
        pushU16(hmtx, adv);
        pushU16(hmtx, uint16_t(lsb));
    }
    tables.push_back({TAG_hmtx, hmtx});

    // cmap：新字形号
    std::vector<std::pair<uint32_t, uint16_t>> mapped;
    for (const auto& p : cmapPairs) {
        const uint16_t ng = p.second < numGlyphs ? newGid[p.second] : 0;
        if (ng != 0) mapped.emplace_back(p.first, ng);
    }
    std::sort(mapped.begin(), mapped.end());
    mapped.erase(std::unique(mapped.begin(), mapped.end(),
                             [](const auto& a, const auto& b) { return a.first == b.first; }),
                 mapped.end());

    std::vector<uint8_t> cmap;
    {
        std::vector<std::pair<uint32_t, uint16_t>> bmp;
        for (const auto& p : mapped) {
            if (p.first <= 0xFFFF) bmp.push_back(p);
        }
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
        pushU16(f4, uint16_t(16 + segX2 * 4));
        pushU16(f4, 0);
        pushU16(f4, uint16_t(segX2));
        pushU16(f4, uint16_t(searchRange));
        pushU16(f4, uint16_t(entrySelector));
        pushU16(f4, uint16_t(segX2 - searchRange));
        for (const auto& p : bmp) pushU16(f4, uint16_t(p.first));
        pushU16(f4, 0xFFFF);
        pushU16(f4, 0);
        for (const auto& p : bmp) pushU16(f4, uint16_t(p.first));
        pushU16(f4, 0xFFFF);
        for (const auto& p : bmp) pushU16(f4, uint16_t(p.second - p.first));
        pushU16(f4, 1);
        for (std::size_t i = 0; i < bmp.size(); ++i) pushU16(f4, 0);
        pushU16(f4, 0);

        std::vector<uint8_t> f12;
        std::vector<std::pair<uint32_t, std::pair<uint32_t, uint32_t>>> groups;
        for (const auto& p : mapped) {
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

        pushU16(cmap, 0);
        pushU16(cmap, 2);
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
    }
    tables.push_back({TAG_cmap, cmap});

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
    tables.push_back({tagCFF_, cff});

    if (tables.size() > 64) return fail("表数量异常");
    std::sort(tables.begin(), tables.end(),
              [](const std::pair<uint32_t, std::vector<uint8_t>>& a,
                 const std::pair<uint32_t, std::vector<uint8_t>>& b) { return a.first < b.first; });

    const uint16_t numTables = uint16_t(tables.size());
    uint32_t searchRange = 16;
    uint16_t sel = 0;
    while (searchRange * 2 <= uint32_t(numTables) * 16) {
        searchRange *= 2;
        ++sel;
    }
    const uint32_t rangeShift = uint32_t(numTables) * 16 - searchRange;

    out.reserve(1024 + cff.size());
    pushU32(out, tagOTTO);
    pushU16(out, numTables);
    pushU16(out, uint16_t(searchRange));
    pushU16(out, sel);
    pushU16(out, uint16_t(rangeShift));

    const uint32_t dirSize = 12 + uint32_t(numTables) * 16;
    uint32_t cursor = dirSize;
    std::vector<uint32_t> offsets;
    for (const auto& t : tables) {
        offsets.push_back(cursor);
        cursor += uint32_t((t.second.size() + 3) & ~std::size_t(3));
    }
    for (std::size_t i = 0; i < tables.size(); ++i) {
        pushU32(out, tables[i].first);
        pushU32(out, checksum(tables[i].second.data(), tables[i].second.size()));
        pushU32(out, offsets[i]);
        pushU32(out, uint32_t(tables[i].second.size()));
    }
    for (const auto& t : tables) {
        out.insert(out.end(), t.second.begin(), t.second.end());
        while (out.size() % 4 != 0) out.push_back(0);
    }

    const uint32_t total = checksum(out.data(), out.size());
    const uint32_t adjust = 0xB1B0AFBAu - total;
    for (std::size_t i = 0; i < tables.size(); ++i) {
        if (tables[i].first == TAG_head) {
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

// 统一入口：按 OutlineFormat 分派到 glyf 或 CFF 路径
bool subsetFont(const Face& face, const std::vector<uint32_t>& codepoints, std::vector<uint8_t>& out,
                SubsetStats* stats, std::string* detail) {
    if (face.format() == Format::CFF) return subsetCff(face, codepoints, out, stats, detail);
    return subsetTrueType(face, codepoints, out, stats, detail);
}

} // namespace nfont
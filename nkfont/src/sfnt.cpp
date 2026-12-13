#include "face_data.h"

#include <algorithm>
#include <cstring>

namespace nfont {
namespace detail {

namespace {

// name 记录的优先级：Windows + 英文 > Windows + 中文 > Unicode > Mac > 其他
int nameScore(uint16_t platform, uint16_t encoding, uint16_t language) {
    if (platform == 3) {
        int s = 100;
        if (encoding == 1 || encoding == 10) s += 5;
        if (language == 0x0409) s += 20;
        else if (language == 0x0804) s += 15;
        else if (language < 0x1000) s += 5;
        return s;
    }
    if (platform == 0) {
        int s = 80;
        if (encoding == 4 || encoding == 6) s += 5;
        return s;
    }
    if (platform == 1) return 40 + (language == 0 ? 10 : 0);
    return 20;
}

std::string decodeName(const Reader& r, size_t off, size_t len, uint16_t platform) {
    if (!r.range(off, len) || len == 0) return std::string();
    const uint8_t* p = r.data() + off;
    if (platform == 0 || platform == 3) return utf16beToUtf8(p, len);
    // Mac Roman / ISO：按 latin-1 近似，中文字体基本不走这条
    std::string s;
    s.reserve(len);
    for (size_t i = 0; i < len; ++i) appendUtf8(s, p[i]);
    return s;
}

} // namespace

bool FaceData::parseSfnt(unsigned index) {
    if (data.size() < 12) {
        error = Error::NotAFont;
        detail = "文件小于 12 字节";
        return false;
    }
    r.reset(data.data(), data.size());

    uint32_t tag = r.u32(0);
    size_t dir = 0;

    if (tag == makeTag('t', 't', 'c', 'f')) {
        collection = true;
        const uint32_t n = r.u32(8);
        if (n == 0 || n > 4096) {
            error = Error::BadTable;
            detail = "TTC 头 numFonts 非法";
            return false;
        }
        faceCount = static_cast<int>(n);
        if (index >= n) {
            error = Error::IndexOutOfRange;
            detail = "TTC face 索引超出范围";
            return false;
        }
        faceIndex = static_cast<int>(index);
        dir = r.u32(12 + static_cast<size_t>(index) * 4);
        if (!r.range(dir, 12)) {
            error = Error::TruncatedTable;
            detail = "TTC 子字体目录偏移越界";
            return false;
        }
        tag = r.u32(dir);
    } else {
        faceCount = 1;
        faceIndex = 0;
        if (index != 0) {
            error = Error::IndexOutOfRange;
            detail = "非集合字体只有 face 0";
            return false;
        }
    }

    if (tag == 0x00010000u || tag == makeTag('t', 'r', 'u', 'e')) {
        format = Format::TrueType;
    } else if (tag == makeTag('O', 'T', 'T', 'O')) {
        format = Format::CFF;
    } else if (tag == makeTag('w', 'O', 'F', 'F') || tag == makeTag('w', 'O', 'F', '2')) {
        error = Error::UnsupportedContainer;
        detail = "WOFF/WOFF2 需要先解包";
        return false;
    } else {
        error = Error::NotAFont;
        detail = "未知 sfnt 版本标记";
        return false;
    }

    const uint16_t numTables = r.u16(dir + 4);
    if (numTables == 0 || numTables > 512) {
        error = Error::BadTable;
        detail = "表数量非法";
        return false;
    }

    const size_t rec = dir + 12;
    for (uint16_t i = 0; i < numTables; ++i) {
        const size_t p = rec + static_cast<size_t>(i) * 16;
        const uint32_t t = r.u32(p);
        const uint32_t off = r.u32(p + 8);
        uint32_t len = r.u32(p + 12);
        if (!r.ok()) {
            error = Error::TruncatedTable;
            detail = "表目录被截断";
            return false;
        }
        if (off >= data.size()) continue;  // 偏移越界：跳过该表，不让整条字体失败
        if (len > data.size() - off) len = static_cast<uint32_t>(data.size() - off);  // 末尾表长度容错
        TableEntry e;
        e.offset = off;
        e.length = len;
        tables.emplace(t, e);
    }
    return true;
}

bool FaceData::parseHead() {
    r.reset(data.data(), data.size());
    const TableEntry* t = table(TAG_head);
    if (!t || t->length < 54) {
        error = Error::BadTable;
        detail = "缺 head 表或被截断";
        return false;
    }
    const size_t b = t->offset;
    const uint32_t magic = r.u32(b + 12);
    if (magic != 0x5F0F3CF5u) {
        error = Error::BadTable;
        detail = "head.magicNumber 不匹配";
        return false;
    }
    unitsPerEm = r.u16(b + 18);
    if (unitsPerEm < 16 || unitsPerEm > 16384) {
        error = Error::BadTable;
        detail = "unitsPerEm 超出 16..16384";
        return false;
    }
    headXMin = r.i16(b + 36);
    headYMin = r.i16(b + 38);
    headXMax = r.i16(b + 40);
    headYMax = r.i16(b + 42);
    macStyle = r.u16(b + 44);
    indexToLocFormat = r.i16(b + 50);
    if (indexToLocFormat != 0 && indexToLocFormat != 1) {
        error = Error::BadTable;
        detail = "indexToLocFormat 必须是 0 或 1";
        return false;
    }
    return r.ok();
}

bool FaceData::parseMaxpHhea() {
    r.reset(data.data(), data.size());
    const TableEntry* m = table(TAG_maxp);
    if (!m || m->length < 6) {
        error = Error::BadTable;
        detail = "缺 maxp 表";
        return false;
    }
    numGlyphs = r.u16(m->offset + 4);
    if (numGlyphs == 0) {
        error = Error::BadTable;
        detail = "maxp.numGlyphs 为 0";
        return false;
    }

    const TableEntry* h = table(TAG_hhea);
    if (!h || h->length < 36) {
        error = Error::BadTable;
        detail = "缺 hhea 表";
        return false;
    }
    ascender = r.i16(h->offset + 4);
    descender = r.i16(h->offset + 6);
    lineGap = r.i16(h->offset + 8);
    numberOfHMetrics = r.u16(h->offset + 34);
    if (numberOfHMetrics == 0 || numberOfHMetrics > numGlyphs) numberOfHMetrics = numGlyphs;
    return r.ok();
}

bool FaceData::parseLoca() {
    r.reset(data.data(), data.size());
    const TableEntry* t = table(TAG_loca);
    if (!t) {
        // CFF 字体没有 loca，这是正常的
        loca.clear();
        return true;
    }
    loca.assign(static_cast<size_t>(numGlyphs) + 1, 0);
    uint32_t last = 0;
    if (indexToLocFormat == 0) {
        const size_t usable = std::min<size_t>(t->length / 2, loca.size());
        for (size_t i = 0; i < usable; ++i) {
            last = static_cast<uint32_t>(r.u16(t->offset + i * 2)) * 2u;
            loca[i] = last;
        }
        for (size_t i = usable; i < loca.size(); ++i) loca[i] = last;  // 表被截断：按最后值补齐
    } else {
        const size_t usable = std::min<size_t>(t->length / 4, loca.size());
        for (size_t i = 0; i < usable; ++i) {
            last = r.u32(t->offset + i * 4);
            loca[i] = last;
        }
        for (size_t i = usable; i < loca.size(); ++i) loca[i] = last;
    }
    return r.ok();
}

bool FaceData::parseHmtx() {
    r.reset(data.data(), data.size());
    advance.assign(numGlyphs, 0);
    lsb.assign(numGlyphs, 0);

    const TableEntry* t = table(TAG_hmtx);
    if (!t) {
        detail = "缺 hmtx 表，字宽按 0 处理";
        return true;
    }

    uint16_t lastAdv = 0;
    for (uint32_t i = 0; i < numGlyphs; ++i) {
        if (i < numberOfHMetrics) {
            const size_t off = t->offset + static_cast<size_t>(i) * 4;
            if (off + 4 <= t->offset + t->length) {
                lastAdv = r.u16(off);
                advance[i] = lastAdv;
                lsb[i] = r.i16(off + 2);
            } else {
                advance[i] = lastAdv;
                lsb[i] = 0;
            }
        } else {
            advance[i] = lastAdv;
            const size_t off = t->offset + static_cast<size_t>(numberOfHMetrics) * 4 +
                               static_cast<size_t>(i - numberOfHMetrics) * 2;
            lsb[i] = (off + 2 <= t->offset + t->length) ? r.i16(off) : 0;
        }
    }
    return r.ok();
}

bool FaceData::parseVmtx() {
    r.reset(data.data(), data.size());
    hasVhea = false;
    vertAscender = vertDescender = vertLineGap = 0;
    numberOfVMetrics = 0;
    advHeight.assign(numGlyphs, 0);
    tsb.assign(numGlyphs, 0);

    // vhea：version(4) vertTypoAscender@4 vertTypoDescender@6 vertTypoLineGap@8
    //       advanceHeightMax@10 ... numOfLongVerMetrics@34
    if (const TableEntry* t = table(TAG_vhea)) {
        if (t->length >= 36 && r.range(t->offset, 36)) {
            hasVhea = true;
            vertAscender = r.i16(t->offset + 4);
            vertDescender = r.i16(t->offset + 6);
            vertLineGap = r.i16(t->offset + 8);
            numberOfVMetrics = r.u16(t->offset + 34);
        } else {
            detail = "vhea 表被截断，竖排度量按兜底处理";
        }
    }

    // vmtx 结构同 hmtx：前 numberOfVMetrics 个 (advanceHeight, topSideBearing)，之后只剩 tsb
    const TableEntry* t = table(TAG_vmtx);
    if (!t) return r.ok();
    if (numberOfVMetrics == 0 || numberOfVMetrics > numGlyphs) numberOfVMetrics = numGlyphs;

    uint16_t lastAdv = 0;
    for (uint32_t i = 0; i < numGlyphs; ++i) {
        if (i < numberOfVMetrics) {
            const size_t off = t->offset + static_cast<size_t>(i) * 4;
            if (off + 4 <= t->offset + t->length) {
                lastAdv = r.u16(off);
                advHeight[i] = lastAdv;
                tsb[i] = r.i16(off + 2);
            } else {
                advHeight[i] = lastAdv;
            }
        } else {
            advHeight[i] = lastAdv;
            const size_t off = t->offset + static_cast<size_t>(numberOfVMetrics) * 4 +
                               static_cast<size_t>(i - numberOfVMetrics) * 2;
            tsb[i] = (off + 2 <= t->offset + t->length) ? r.i16(off) : 0;
        }
    }
    // 有 vmtx 但没 vhea（少数生成器的产物）：仍然按"有竖排表"对待
    if (!hasVhea && numberOfVMetrics > 0) hasVhea = true;
    return r.ok();
}

bool FaceData::parseVorg() {
    r.reset(data.data(), data.size());
    hasVorg = false;
    vorgDefault = 0;
    vorgRecords.clear();

    // VORG：majorVersion(2) minorVersion(2) defaultVertOriginY(2) numVertOriginYMetrics(2)
    //       然后 numVertOriginYMetrics 条 {glyphIndex(2), vertOriginY(2)}，按 gid 升序
    const TableEntry* t = table(TAG_VORG);
    if (!t || t->length < 8 || !r.range(t->offset, 8)) return r.ok();

    const size_t b = t->offset;
    vorgDefault = r.i16(b + 4);
    uint16_t n = r.u16(b + 6);
    if (n > numGlyphs) n = numGlyphs;
    vorgRecords.reserve(n);
    for (uint16_t i = 0; i < n; ++i) {
        const size_t p = b + 8 + static_cast<size_t>(i) * 4;
        if (p + 4 > b + t->length) break;
        vorgRecords.emplace_back(r.u16(p), r.i16(p + 2));
    }
    hasVorg = true;
    return r.ok();
}

bool FaceData::parseCmap() {
    r.reset(data.data(), data.size());
    const TableEntry* t = table(TAG_cmap);
    if (!t || t->length < 4) {
        detail = "缺 cmap 表，所有码位都映射到 .notdef";
        return true;
    }
    const size_t b = t->offset;
    const uint16_t numTables = r.u16(b + 2);
    if (numTables == 0 || numTables > 256) return true;

    int bestScore = -1;
    // 所有 Unicode 子表都留一份，按分数降序：首选表缺某个码位时依次兜底，
    // 能救那些 UCS-4 表被截断、但 BMP 表完整的字体。
    std::vector<std::pair<int, uint32_t>> candidates;
    for (uint16_t i = 0; i < numTables; ++i) {
        const size_t p = b + 4 + static_cast<size_t>(i) * 8;
        const uint16_t platform = r.u16(p);
        const uint16_t encoding = r.u16(p + 2);
        const uint32_t sub = r.u32(p + 4);
        if (!r.range(b + sub, 4)) continue;
        const uint16_t format = r.u16(b + sub);

        if (platform == 3 && encoding == 0) {
            symbolOffset = static_cast<uint32_t>(b + sub);
            continue;
        }

        int score = -1;
        if (platform == 3 && encoding == 10 && format == 12) score = 100;
        else if (platform == 0 && (encoding == 4 || encoding == 6) && format == 12) score = 95;
        else if (platform == 3 && encoding == 1 && format == 4) score = 90;
        else if (platform == 0 && encoding == 3 && format == 4) score = 85;
        else if (platform == 0 && encoding <= 2 && format == 4) score = 80;
        else if (platform == 3 && encoding == 1 && format == 6) score = 70;
        else if (platform == 0 && format == 6) score = 65;
        else if (platform == 0 && format == 0) score = 40;
        else if (platform == 1 && format == 0) score = 30;
        else if (format == 4) score = 20;
        else if (format == 12) score = 20;
        else if (format == 6) score = 10;
        else if (format == 0) score = 10;

        if (score < 0) continue;
        // 只有 Unicode 平台（0）和 Windows（3）的子表进兜底链：
        // Mac Roman（1,0）表的字节语义不是 Unicode，拿它兜底会把 U+00D8 这种码位
        // "救"成另一个字符（HYZYTJ.ttf 就是这样，GDI 也认为该字不存在）。
        if (platform == 0 || platform == 3) candidates.emplace_back(score, static_cast<uint32_t>(b + sub));
        if (score > bestScore) {
            bestScore = score;
            cmapPlatform = platform;
            cmapEncoding = encoding;
            cmapFormat = format;
            cmapOffset = static_cast<uint32_t>(b + sub);
        }
    }

    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const std::pair<int, uint32_t>& a, const std::pair<int, uint32_t>& b2) {
                         return a.first > b2.first;
                     });
    cmapCandidates.clear();
    for (const auto& c : candidates) cmapCandidates.push_back(c.second);
    if (bestScore < 0) detail = "没有可用的 Unicode cmap 子表";
    return true;
}

bool FaceData::parseName() {
    r.reset(data.data(), data.size());
    const TableEntry* t = table(TAG_name);
    if (!t || t->length < 6) return true;
    const size_t b = t->offset;
    const uint16_t count = r.u16(b + 2);
    const uint16_t stringOffset = r.u16(b + 4);
    if (count == 0 || count > 4096) return true;

    struct Best {
        int score = -1;
        std::string value;
    };
    Best ids[18];
    std::vector<std::pair<uint16_t, Best>> extras;
    extras.reserve(16);
    familyAliases.clear();

    for (uint16_t i = 0; i < count; ++i) {
        const size_t p = b + 6 + static_cast<size_t>(i) * 12;
        const uint16_t platform = r.u16(p);
        const uint16_t encoding = r.u16(p + 2);
        const uint16_t language = r.u16(p + 4);
        const uint16_t nameId = r.u16(p + 6);
        const uint16_t len = r.u16(p + 8);
        const uint16_t off = r.u16(p + 10);
        const int score = nameScore(platform, encoding, language);
        // 族名的所有写法都要留一份：同一族在中英文系统里叫 "Microsoft YaHei" / "微软雅黑"，
        // 用户传哪个都得能命中。这里不做"取最高分"的筛选。
        if (nameId == 1 || nameId == 16) {
            std::string alias = decodeName(r, b + stringOffset + off, len, platform);
            if (!alias.empty() &&
                std::find(familyAliases.begin(), familyAliases.end(), alias) == familyAliases.end()) {
                familyAliases.push_back(std::move(alias));
            }
        }
        if (nameId >= 18) {
            Best* slot = nullptr;
            for (auto& e : extras) {
                if (e.first == nameId) {
                    slot = &e.second;
                    break;
                }
            }
            if (slot == nullptr) {
                extras.emplace_back(nameId, Best());
                slot = &extras.back().second;
            }
            if (score > slot->score) {
                std::string sv = decodeName(r, b + stringOffset + off, len, platform);
                if (!sv.empty()) {
                    slot->score = score;
                    slot->value = std::move(sv);
                }
            }
            continue;
        }
        if (score <= ids[nameId].score) continue;
        std::string s = decodeName(r, b + stringOffset + off, len, platform);
        if (s.empty()) continue;
        ids[nameId].score = score;
        ids[nameId].value = std::move(s);
    }

    family = !ids[16].value.empty() ? ids[16].value : ids[1].value;
    subfamily = !ids[17].value.empty() ? ids[17].value : ids[2].value;
    fullName = ids[4].value;
    postScriptName = ids[6].value;
    extraNames.clear();
    extraNames.reserve(extras.size());
    for (auto& e : extras) {
        if (!e.second.value.empty()) extraNames.emplace_back(e.first, std::move(e.second.value));
    }
    if (fullName.empty()) {
        fullName = family;
        if (!subfamily.empty() && subfamily != "Regular") fullName += " " + subfamily;
    }
    return true;
}

void FaceData::parseOS2() {
    r.reset(data.data(), data.size());
    const TableEntry* t = table(TAG_OS2);
    if (!t || t->length < 78) return;  // 老字体可能没有 OS/2，度量从 hhea/head 推
    const size_t b = t->offset;
    const uint16_t version = r.u16(b);

    metrics.weightClass = r.u16(b + 4);
    metrics.widthClass = r.u16(b + 6);
    metrics.fsType = r.u16(b + 8);

    metrics.subscriptXSize = r.i16(b + 10);
    metrics.subscriptYSize = r.i16(b + 12);
    metrics.subscriptXOffset = r.i16(b + 14);
    metrics.subscriptYOffset = r.i16(b + 16);
    metrics.superscriptXSize = r.i16(b + 18);
    metrics.superscriptYSize = r.i16(b + 20);
    metrics.superscriptXOffset = r.i16(b + 22);
    metrics.superscriptYOffset = r.i16(b + 24);
    metrics.strikeoutSize = r.i16(b + 26);
    metrics.strikeoutPosition = r.i16(b + 28);

    for (int i = 0; i < 4; ++i) metrics.unicodeRange[i] = r.u32(b + 42 + static_cast<size_t>(i) * 4);

    const uint16_t fsSelection = r.u16(b + 62);
    metrics.italic = (fsSelection & 0x0001) != 0;
    metrics.bold = (fsSelection & 0x0020) != 0;
    metrics.regular = (fsSelection & 0x0040) != 0;

    metrics.firstCharIndex = r.u16(b + 64);
    metrics.lastCharIndex = r.u16(b + 66);
    metrics.typoAscender = r.i16(b + 68);
    metrics.typoDescender = r.i16(b + 70);
    metrics.typoLineGap = r.i16(b + 72);
    metrics.winAscent = r.u16(b + 74);
    metrics.winDescent = r.u16(b + 76);

    if (version >= 1 && t->length >= 86) {
        metrics.codepageRange[0] = r.u32(b + 78);
        metrics.codepageRange[1] = r.u32(b + 82);
    }
    if (version >= 2 && t->length >= 96) {
        metrics.xHeight = r.i16(b + 86);
        metrics.capHeight = r.i16(b + 88);
    }
}

void FaceData::parsePost() {
    r.reset(data.data(), data.size());
    const TableEntry* t = table(TAG_post);
    if (!t || t->length < 16) return;
    const size_t b = t->offset;
    metrics.italicAngle = r.fixed16_16(b + 4);
    metrics.underlinePosition = r.i16(b + 8);
    metrics.underlineThickness = r.i16(b + 10);
}

void FaceData::parseKern() {
    r.reset(data.data(), data.size());
    const TableEntry* t = table(TAG_kern);
    if (!t || t->length < 4) return;

    const size_t b = t->offset;
    const bool apple = (r.u16(b) == 0 && r.u16(b + 2) == 1);
    uint32_t nTables = 0;
    size_t p = 0;
    const size_t subHeader = apple ? 8 : 6;  // Apple 子表头多 2 字节 tupleIndex

    if (apple) {
        nTables = r.u32(b + 4);
        p = b + 8;
    } else {
        nTables = r.u16(b + 2);
        p = b + 4;
    }
    if (nTables == 0 || nTables > 1024) return;

    for (uint32_t i = 0; i < nTables; ++i) {
        if (!r.range(p, subHeader)) break;
        const uint32_t length = apple ? r.u32(p) : r.u16(p + 2);
        const uint16_t coverage = r.u16(p + (apple ? 4 : 4));
        const uint16_t format = static_cast<uint16_t>(coverage >> 8);
        const bool horizontal = (coverage & 0x0001) != 0;
        const bool crossStream = (coverage & 0x0004) != 0;

        if (format == 0 && horizontal && !crossStream) {
            const size_t nPairsPos = p + subHeader;
            const uint16_t nPairs = r.u16(nPairsPos);
            const size_t pairsPos = nPairsPos + 8;  // nPairs + searchRange + entrySelector + rangeShift
            const size_t limit = std::min<size_t>(p + length, t->offset + t->length);
            for (uint16_t k = 0; k < nPairs; ++k) {
                const size_t q = pairsPos + static_cast<size_t>(k) * 6;
                if (q + 6 > limit) break;
                KernPair kp;
                kp.left = r.u16(q);
                kp.right = r.u16(q + 2);
                kp.value = r.i16(q + 4);
                kernPairs.push_back(kp);
            }
        }
        if (length < subHeader) break;
        p += length;
        if (p >= t->offset + t->length) break;
    }

    std::sort(kernPairs.begin(), kernPairs.end(), [](const KernPair& a, const KernPair& b) {
        const uint32_t ka = (uint32_t(a.left) << 16) | a.right;
        const uint32_t kb = (uint32_t(b.left) << 16) | b.right;
        return ka < kb;
    });
    kernPairs.erase(std::unique(kernPairs.begin(), kernPairs.end(),
                                [](const KernPair& a, const KernPair& b) {
                                    return a.left == b.left && a.right == b.right;
                                }),
                    kernPairs.end());
}

bool FaceData::parseCff() {
    if (cffTried) return cff.loaded;
    cffTried = true;
    if (format != Format::CFF) return false;
    r.reset(data.data(), data.size());
    const TableEntry* t = table(TAG_CFF);
    if (!t) return false;
    std::string why;
    // CFF 解析失败不阻断字体可用（度量照旧），只是 outline() 会返回 false
    return cffParse(data, t->offset, t->length, cff, &why);
}

bool FaceData::parseVar() {
    varTried = true;
    VarTables t;
    auto fill = [&](uint32_t tag, VarTableRef& ref) {
        if (const TableEntry* e = table(tag)) {
            ref.offset = e->offset;
            ref.length = e->length;
            ref.present = true;
        }
    };
    fill(TAG_fvar, t.fvar);
    fill(TAG_avar, t.avar);
    fill(TAG_gvar, t.gvar);
    fill(TAG_HVAR, t.HVAR);
    fill(0x4D564152u, t.MVAR);  // 'MVAR' 字体级度量变化
    fill(0x63766172u, t.cvar);  // 'cvar' CVT 变化
    return varParse(data, t, numGlyphs, var);
}

bool FaceData::parseColorTables() {
    if (colorParsed) return colorData.info.hasColrV0 || colorData.info.hasCpal;
    colorParsed = true;
    detail::parseColor(*this, colorData);
    color = colorData.info.hasColrV0 || colorData.info.hasCpal || colorData.info.hasCbdt ||
            colorData.info.hasSbix;
    return colorData.info.hasColrV0 || colorData.info.hasCpal;
}

bool FaceData::parseGsub() {
    gsubTried = true;
    const TableEntry* gsubTable = table(TAG_GSUB);
    if (gsubTable == nullptr) {
        gsub.note = "没有 GSUB 表";
        return false;
    }
    return gsubParse(data, gsubTable->offset, gsubTable->length, gsub, nullptr);
}

bool FaceData::parseGpos() {
    gposTried = true;
    const TableEntry* e = table(TAG_GPOS);
    if (!e) return false;
    return gposParse(data, e->offset, e->length, numGlyphs, gpos);
}

bool FaceData::parseGdef() {
    gdefTried = true;
    const TableEntry* e = table(TAG_GDEF);
    if (e == nullptr) {
        gdef.note = "没有 GDEF 表";
        return false;
    }
    return gdefParse(data, e->offset, e->length, gdef, nullptr);
}

void FaceData::parseFeatureFlags() {
    r.reset(data.data(), data.size());
    variable = table(TAG_fvar) != nullptr;
    color = table(TAG_COLR) != nullptr || table(TAG_CPAL) != nullptr || table(TAG_CBDT) != nullptr ||
            table(TAG_sbix) != nullptr;
}

void FaceData::deriveMetrics() {
    metrics.unitsPerEm = unitsPerEm;
    metrics.ascender = ascender;
    metrics.descender = descender;
    metrics.lineGap = lineGap;

    if (metrics.typoAscender == 0 && metrics.typoDescender == 0) {
        metrics.typoAscender = ascender;
        metrics.typoDescender = descender;
        metrics.typoLineGap = lineGap;
    }
    if (metrics.winAscent == 0) {
        metrics.winAscent = static_cast<uint16_t>(std::max<int16_t>(0, headYMax));
    }
    if (metrics.winDescent == 0) {
        metrics.winDescent = static_cast<uint16_t>(std::max<int16_t>(0, static_cast<int16_t>(-headYMin)));
    }
    if (!metrics.italic) metrics.italic = (macStyle & 0x0002) != 0;
    if (!metrics.bold) metrics.bold = (macStyle & 0x0001) != 0;

    // 竖排：有 vhea 用字体的，没有就用 hhea 那组兜底（hasVerticalMetrics 保持 false）
    metrics.hasVerticalMetrics = hasVhea;
    metrics.vertAscender = hasVhea ? vertAscender : ascender;
    metrics.vertDescender = hasVhea ? vertDescender : descender;
    metrics.vertLineGap = hasVhea ? vertLineGap : lineGap;

    // 缺 OS/2 时的经验值，只用于文字垂直居中，不参与字宽
    if (metrics.xHeight == 0) metrics.xHeight = static_cast<int16_t>(unitsPerEm / 2);
    if (metrics.capHeight == 0) metrics.capHeight = static_cast<int16_t>(unitsPerEm * 7 / 10);
    if (metrics.underlineThickness == 0) {
        metrics.underlineThickness = static_cast<int16_t>(std::max<int32_t>(1, unitsPerEm / 20));
    }
    if (metrics.underlinePosition == 0) {
        metrics.underlinePosition = static_cast<int16_t>(-unitsPerEm / 10);
    }
}

} // namespace detail
} // namespace nfont
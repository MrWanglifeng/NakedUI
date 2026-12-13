#include "image/inflate.h"

#include <cstring>

namespace nui {
namespace zlib {

namespace {

struct BitReader {
    const uint8_t* p;
    size_t n;      // 字节数
    size_t pos = 0;   // 已消费字节
    uint32_t buf = 0;
    int cnt = 0;      // buf 里还有几位
    bool bad = false;

    BitReader(const uint8_t* d, size_t size) : p(d), n(size) {}

    uint32_t bits(int need) {
        while (cnt < need) {
            if (pos >= n) {
                bad = true;
                return 0;
            }
            buf |= static_cast<uint32_t>(p[pos++]) << cnt;
            cnt += 8;
        }
        const uint32_t v = buf & ((1u << need) - 1u);
        buf >>= need;
        cnt -= need;
        return v;
    }
    void alignByte() {
        const int drop = cnt & 7;
        buf >>= drop;
        cnt -= drop;
    }
};

// canonical Huffman：counts[len] 与按码长排序的 symbols[]
struct Huffman {
    int counts[16] = {};
    int symbols[288] = {};
    int maxLen = 0;

    bool build(const int* lengths, int n) {
        for (int i = 0; i < 16; ++i) counts[i] = 0;
        for (int i = 0; i < n; ++i) {
            if (lengths[i] > 15) return false;
            counts[lengths[i]]++;
        }
        counts[0] = 0;
        int left = 1;
        for (int len = 1; len < 16; ++len) {
            left <<= 1;
            left -= counts[len];
            if (left < 0) return false;  // 过完备
        }
        int offs[16] = {};
        for (int len = 1; len < 15; ++len) offs[len + 1] = offs[len] + counts[len];
        for (int i = 0; i < n; ++i) {
            if (lengths[i]) symbols[offs[lengths[i]]++] = i;
        }
        maxLen = 15;
        return true;
    }

    int decode(BitReader& br) const {
        int code = 0, first = 0, index = 0;
        for (int len = 1; len <= maxLen; ++len) {
            code |= static_cast<int>(br.bits(1));
            if (br.bad) return -1;
            const int count = counts[len];
            if (code - first < count) return symbols[index + (code - first)];
            index += count;
            first = (first + count) << 1;
            code <<= 1;
        }
        return -1;
    }
};

const uint16_t kLenBase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                               31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
const uint8_t kLenExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                               2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
const uint16_t kDistBase[30] = {1,    2,    3,    4,    5,    7,     9,     13,    17,  25,
                                33,   49,   65,   97,   129,  193,   257,   385,   513, 769,
                                1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
const uint8_t kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

bool inflateStream(BitReader& br, std::vector<uint8_t>& out, size_t expect) {
    if (expect) out.reserve(expect);
    int final = 0;
    while (!final) {
        final = static_cast<int>(br.bits(1));
        const int type = static_cast<int>(br.bits(2));
        if (br.bad) return false;

        if (type == 0) {  // 存块
            br.alignByte();
            // 直接从字节流读 LEN / NLEN
            uint32_t len = br.bits(16);
            const uint32_t nlen = br.bits(16);
            if (br.bad || (len ^ 0xFFFFu) != nlen) return false;
            for (uint32_t i = 0; i < len; ++i) {
                const uint32_t b = br.bits(8);
                if (br.bad) return false;
                out.push_back(static_cast<uint8_t>(b));
            }
            continue;
        }
        if (type == 3) return false;

        Huffman lit, dist;
        if (type == 1) {
            int lengths[288];
            for (int i = 0; i < 144; ++i) lengths[i] = 8;
            for (int i = 144; i < 256; ++i) lengths[i] = 9;
            for (int i = 256; i < 280; ++i) lengths[i] = 7;
            for (int i = 280; i < 288; ++i) lengths[i] = 8;
            if (!lit.build(lengths, 288)) return false;
            int dl[30];
            for (int i = 0; i < 30; ++i) dl[i] = 5;
            if (!dist.build(dl, 30)) return false;
        } else {
            const int hlit = static_cast<int>(br.bits(5)) + 257;
            const int hdist = static_cast<int>(br.bits(5)) + 1;
            const int hclen = static_cast<int>(br.bits(4)) + 4;
            if (br.bad || hlit > 286 || hdist > 30) return false;

            static const int order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
            int cl[19] = {};
            for (int i = 0; i < hclen; ++i) cl[order[i]] = static_cast<int>(br.bits(3));
            if (br.bad) return false;
            Huffman clh;
            if (!clh.build(cl, 19)) return false;

            int lengths[320] = {};
            int i = 0;
            while (i < hlit + hdist) {
                const int sym = clh.decode(br);
                if (sym < 0) return false;
                if (sym < 16) {
                    lengths[i++] = sym;
                } else if (sym == 16) {
                    if (i == 0) return false;
                    const int rep = 3 + static_cast<int>(br.bits(2));
                    const int v = lengths[i - 1];
                    for (int k = 0; k < rep && i < hlit + hdist; ++k) lengths[i++] = v;
                } else if (sym == 17) {
                    const int rep = 3 + static_cast<int>(br.bits(3));
                    for (int k = 0; k < rep && i < hlit + hdist; ++k) lengths[i++] = 0;
                } else {
                    const int rep = 11 + static_cast<int>(br.bits(7));
                    for (int k = 0; k < rep && i < hlit + hdist; ++k) lengths[i++] = 0;
                }
                if (br.bad) return false;
            }
            if (!lit.build(lengths, hlit)) return false;
            if (!dist.build(lengths + hlit, hdist)) return false;
        }

        while (true) {
            const int sym = lit.decode(br);
            if (sym < 0) return false;
            if (sym < 256) {
                out.push_back(static_cast<uint8_t>(sym));
                continue;
            }
            if (sym == 256) break;

            const int li = sym - 257;
            if (li >= 29) return false;
            const size_t len = kLenBase[li] + br.bits(kLenExtra[li]);
            const int ds = dist.decode(br);
            if (ds < 0 || ds >= 30) return false;
            const size_t d = kDistBase[ds] + br.bits(kDistExtra[ds]);
            if (br.bad || d == 0 || d > out.size()) return false;
            const size_t start = out.size() - d;
            for (size_t k = 0; k < len; ++k) out.push_back(out[start + k]);  // 允许重叠（RLE 类）
        }
    }
    return !br.bad;
}

} // namespace

bool inflateRaw(const uint8_t* data, size_t size, std::vector<uint8_t>& out, size_t expectSize) {
    if (!data || size == 0) return false;
    out.clear();
    BitReader br(data, size);
    return inflateStream(br, out, expectSize);
}

bool inflate(const uint8_t* data, size_t size, std::vector<uint8_t>& out, size_t expectSize) {
    if (!data || size < 2) return false;
    // zlib 头：CMF 的低 4 位必须是 8（deflate），且 (CMF*256+FLG) % 31 == 0
    const uint32_t cmf = data[0];
    const uint32_t flg = data[1];
    if ((cmf & 0x0F) != 8) return false;
    if (((cmf << 8) | flg) % 31 != 0) return false;
    return inflateRaw(data + 2, size - 2, out, expectSize);
}

} // namespace zlib
} // namespace nui
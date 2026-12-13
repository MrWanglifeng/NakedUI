// NakedFont 内部：边界安全读取器 + 表标签
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace nfont {
namespace detail {

constexpr uint32_t makeTag(char a, char b, char c, char d) {
    return (uint32_t(uint8_t(a)) << 24) | (uint32_t(uint8_t(b)) << 16) | (uint32_t(uint8_t(c)) << 8) |
           uint32_t(uint8_t(d));
}

constexpr uint32_t TAG_head = makeTag('h', 'e', 'a', 'd');
constexpr uint32_t TAG_hhea = makeTag('h', 'h', 'e', 'a');
constexpr uint32_t TAG_maxp = makeTag('m', 'a', 'x', 'p');
constexpr uint32_t TAG_hmtx = makeTag('h', 'm', 't', 'x');
constexpr uint32_t TAG_vhea = makeTag('v', 'h', 'e', 'a');
constexpr uint32_t TAG_vmtx = makeTag('v', 'm', 't', 'x');
constexpr uint32_t TAG_VORG = makeTag('V', 'O', 'R', 'G');
constexpr uint32_t TAG_loca = makeTag('l', 'o', 'c', 'a');
constexpr uint32_t TAG_glyf = makeTag('g', 'l', 'y', 'f');
constexpr uint32_t TAG_cmap = makeTag('c', 'm', 'a', 'p');
constexpr uint32_t TAG_name = makeTag('n', 'a', 'm', 'e');
constexpr uint32_t TAG_OS2 = makeTag('O', 'S', '/', '2');
constexpr uint32_t TAG_post = makeTag('p', 'o', 's', 't');
constexpr uint32_t TAG_kern = makeTag('k', 'e', 'r', 'n');
constexpr uint32_t TAG_GPOS = makeTag('G', 'P', 'O', 'S');
constexpr uint32_t TAG_GSUB = makeTag('G', 'S', 'U', 'B');
constexpr uint32_t TAG_GDEF = makeTag('G', 'D', 'E', 'F');
constexpr uint32_t TAG_gvar = makeTag('g', 'v', 'a', 'r');
constexpr uint32_t TAG_HVAR = makeTag('H', 'V', 'A', 'R');
constexpr uint32_t TAG_MVAR = makeTag('M', 'V', 'A', 'R');
constexpr uint32_t TAG_avar = makeTag('a', 'v', 'a', 'r');
constexpr uint32_t TAG_CFF = makeTag('C', 'F', 'F', ' ');
constexpr uint32_t TAG_fvar = makeTag('f', 'v', 'a', 'r');
constexpr uint32_t TAG_COLR = makeTag('C', 'O', 'L', 'R');
constexpr uint32_t TAG_CPAL = makeTag('C', 'P', 'A', 'L');
constexpr uint32_t TAG_CBDT = makeTag('C', 'B', 'D', 'T');
constexpr uint32_t TAG_CBLC = makeTag('C', 'B', 'L', 'C');
constexpr uint32_t TAG_sbix = makeTag('s', 'b', 'i', 'x');
constexpr uint32_t TAG_cvt = makeTag('c', 'v', 't', ' ');
constexpr uint32_t TAG_fpgm = makeTag('f', 'p', 'g', 'm');
constexpr uint32_t TAG_prep = makeTag('p', 'r', 'e', 'p');
constexpr uint32_t TAG_gasp = makeTag('g', 'a', 's', 'p');
constexpr uint32_t TAG_DSIG = makeTag('D', 'S', 'I', 'G');

// 边界安全读取：越界返回 0 并把 ok_ 置 false，之后所有读取都返回 0。
// 字体文件是不可信输入，所有偏移都必须过这一层。
class Reader {
public:
    Reader() = default;
    Reader(const uint8_t* data, std::size_t size) : d_(data), n_(size) {}

    void reset(const uint8_t* data, std::size_t size) {
        d_ = data;
        n_ = size;
        ok_ = true;
    }

    const uint8_t* data() const { return d_; }
    std::size_t size() const { return n_; }
    bool ok() const { return ok_; }
    void fail() const { ok_ = false; }

    bool range(std::size_t off, std::size_t len) const {
        return ok_ && off <= n_ && len <= n_ - off;
    }

    uint8_t u8(std::size_t off) const {
        if (!range(off, 1)) {
            ok_ = false;
            return 0;
        }
        return d_[off];
    }

    int8_t i8(std::size_t off) const { return static_cast<int8_t>(u8(off)); }

    uint16_t u16(std::size_t off) const {
        if (!range(off, 2)) {
            ok_ = false;
            return 0;
        }
        return static_cast<uint16_t>((uint16_t(d_[off]) << 8) | d_[off + 1]);
    }

    int16_t i16(std::size_t off) const { return static_cast<int16_t>(u16(off)); }

    uint32_t u32(std::size_t off) const {
        if (!range(off, 4)) {
            ok_ = false;
            return 0;
        }
        return (uint32_t(d_[off]) << 24) | (uint32_t(d_[off + 1]) << 16) | (uint32_t(d_[off + 2]) << 8) |
               uint32_t(d_[off + 3]);
    }

    int32_t i32(std::size_t off) const { return static_cast<int32_t>(u32(off)); }

    // 16.16 定点（post.italicAngle）
    float fixed16_16(std::size_t off) const { return static_cast<float>(i32(off)) / 65536.f; }

    // F2Dot14（复合字形变换矩阵）
    float f2dot14(std::size_t off) const { return static_cast<float>(i16(off)) / 16384.f; }

private:
    const uint8_t* d_ = nullptr;
    std::size_t n_ = 0;
    mutable bool ok_ = true;
};

inline void appendUtf8(std::string& out, uint32_t c) {
    if (c < 0x80) {
        out.push_back(static_cast<char>(c));
    } else if (c < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (c >> 6)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    } else if (c < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (c >> 12)));
        out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (c >> 18)));
        out.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    }
}

// name 表里的字符串：Windows/Unicode 平台是 UTF-16BE
inline std::string utf16beToUtf8(const uint8_t* p, std::size_t bytes) {
    std::string out;
    if (!p) return out;
    out.reserve(bytes / 2);
    for (std::size_t i = 0; i + 1 < bytes; i += 2) {
        uint32_t c = (uint32_t(p[i]) << 8) | p[i + 1];
        if (c >= 0xD800 && c <= 0xDBFF && i + 3 < bytes) {
            const uint32_t c2 = (uint32_t(p[i + 2]) << 8) | p[i + 3];
            if (c2 >= 0xDC00 && c2 <= 0xDFFF) {
                c = 0x10000u + ((c - 0xD800u) << 10) + (c2 - 0xDC00u);
                i += 2;
            }
        }
        appendUtf8(out, c);
    }
    return out;
}

} // namespace detail
} // namespace nfont
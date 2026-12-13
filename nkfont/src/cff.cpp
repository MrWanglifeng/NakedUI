#include "cff_data.h"

#include "reader.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace nfont {
namespace detail {

namespace {

// ---------------------------------------------------------------- INDEX / DICT

// INDEX 的每一项是"相对 data 起点"的绝对偏移区间；返回 INDEX 之后的位置（0 表示失败）
uint32_t readIndex(const ByteBlock& data, uint32_t off, CffIndex& out, std::string* detail) {
    out.items.clear();
    out.valid = false;
    Reader r(data.data(), data.size());
    const uint16_t count = r.u16(off);
    if (!r.ok()) return 0;
    if (count == 0) {
        out.valid = true;
        return off + 2;
    }
    const uint8_t offSize = r.u8(off + 2);
    if (offSize < 1 || offSize > 4) {
        if (detail) *detail = "CFF INDEX offSize 非法";
        return 0;
    }
    const uint32_t base = off + 3;
    auto readOffset = [&](uint32_t at) -> uint32_t {
        uint32_t v = 0;
        for (uint8_t i = 0; i < offSize; ++i) v = (v << 8) | r.u8(at + i);
        return v;
    };
    const uint32_t dataStart = base + uint32_t(count + 1) * offSize - 1;  // 偏移是 1-based
    uint32_t prev = readOffset(base);
    out.items.reserve(count);
    for (uint16_t i = 0; i < count; ++i) {
        const uint32_t next = readOffset(base + uint32_t(i + 1) * offSize);
        if (!r.ok() || next < prev) {
            if (detail) *detail = "CFF INDEX 偏移非单调";
            return 0;
        }
        CffIndexItem it;
        it.off = dataStart + prev;
        it.len = next - prev;
        if (it.off > data.size() || it.len > data.size() - it.off) {
            if (detail) *detail = "CFF INDEX 项越界";
            return 0;
        }
        out.items.push_back(it);
        prev = next;
    }
    out.valid = true;
    return dataStart + prev;
}

struct DictEntry {
    int32_t op = 0;  // 单字节算子就是本身，双字节是 1200 + 第二字节
    std::vector<double> args;
};

// DICT 的运算数是变长的；这里只需要取值，不关心顺序
bool parseDict(const uint8_t* p, uint32_t len, std::vector<DictEntry>& out) {
    out.clear();
    std::vector<double> stack;
    uint32_t i = 0;
    while (i < len) {
        const uint8_t b0 = p[i];
        if (b0 <= 21) {
            DictEntry e;
            if (b0 == 12) {
                if (i + 1 >= len) return false;
                e.op = 1200 + p[i + 1];
                i += 2;
            } else {
                e.op = b0;
                i += 1;
            }
            e.args = stack;
            stack.clear();
            out.push_back(std::move(e));
        } else if (b0 == 28) {
            if (i + 2 >= len) return false;
            stack.push_back(static_cast<double>(static_cast<int16_t>((p[i + 1] << 8) | p[i + 2])));
            i += 3;
        } else if (b0 == 29) {
            if (i + 4 >= len) return false;
            const int32_t v = (int32_t(p[i + 1]) << 24) | (int32_t(p[i + 2]) << 16) | (int32_t(p[i + 3]) << 8) |
                              int32_t(p[i + 4]);
            stack.push_back(static_cast<double>(v));
            i += 5;
        } else if (b0 == 30) {  // 实数（BCD），CFF 里少见，按需要解析成数值
            std::string s;
            i += 1;
            bool done = false;
            while (i < len && !done) {
                const uint8_t b = p[i++];
                for (int half = 0; half < 2; ++half) {
                    const uint8_t nib = half == 0 ? (b >> 4) : (b & 0x0F);
                    if (nib <= 9) {
                        s.push_back(static_cast<char>('0' + nib));
                    } else if (nib == 0xa) {
                        s.push_back('.');
                    } else if (nib == 0xb) {
                        s.push_back('E');
                    } else if (nib == 0xc) {
                        s += "E-";
                    } else if (nib == 0xe) {
                        s.push_back('-');
                    } else if (nib == 0xf) {
                        done = true;
                        break;
                    }
                }
            }
            stack.push_back(s.empty() ? 0.0 : std::strtod(s.c_str(), nullptr));
        } else if (b0 >= 32 && b0 <= 246) {
            stack.push_back(static_cast<double>(static_cast<int>(b0) - 139));
            i += 1;
        } else if (b0 >= 247 && b0 <= 250) {
            if (i + 1 >= len) return false;
            stack.push_back(static_cast<double>((int(b0) - 247) * 256 + p[i + 1] + 108));
            i += 2;
        } else if (b0 >= 251 && b0 <= 254) {
            if (i + 1 >= len) return false;
            stack.push_back(static_cast<double>(-(int(b0) - 251) * 256 - p[i + 1] - 108));
            i += 2;
        } else {
            return false;  // 保留值，DICT 里不该出现
        }
    }
    return true;
}

const DictEntry* findOp(const std::vector<DictEntry>& d, int32_t op) {
    for (const DictEntry& e : d) {
        if (e.op == op) return &e;
    }
    return nullptr;
}

bool parsePrivate(const ByteBlock& data, uint32_t tableOff, const std::vector<DictEntry>& top,
                  CffPrivate& out, std::string* detail) {
    const DictEntry* pe = findOp(top, 18);
    if (!pe || pe->args.size() < 2) {
        out.subrs.valid = true;  // 没有 Private：合法（空 subrs）
        return true;
    }
    const uint32_t size = static_cast<uint32_t>(pe->args[0]);
    // DICT 里的偏移都相对 CFF 表起点
    const uint32_t off = tableOff + static_cast<uint32_t>(pe->args[1]);
    if (off > data.size() || size > data.size() - off) {
        if (detail) *detail = "CFF Private DICT 越界";
        return false;
    }
    std::vector<DictEntry> priv;
    if (!parseDict(data.data() + off, size, priv)) {
        if (detail) *detail = "CFF Private DICT 解析失败";
        return false;
    }
    if (const DictEntry* d = findOp(priv, 20); d && !d->args.empty()) out.defaultWidthX = d->args[0];
    if (const DictEntry* n = findOp(priv, 21); n && !n->args.empty()) out.nominalWidthX = n->args[0];
    if (const DictEntry* s = findOp(priv, 19); s && !s->args.empty()) {
        // Subrs 的偏移是相对 Private DICT 起点的
        const uint32_t subOff = off + static_cast<uint32_t>(s->args[0]);
        CffIndex subrs;
        if (!readIndex(data, subOff, subrs, detail)) return false;
        out.subrs = std::move(subrs);
    } else {
        out.subrs.valid = true;
    }
    return true;
}

// ---------------------------------------------------------------- Type2 charstring

constexpr int kMaxStack = 96;
constexpr int kMaxDepth = 10;

struct CsRunner {
    const ByteBlock& data;
    const CffFont& cff;
    const CffPrivate* priv = nullptr;
    GlyphOutline* out = nullptr;
    bool trace = false;  // NFONT_TRACE=<gid> 时逐算子打印，排查 charstring 用

    double stack[kMaxStack];
    int sp = 0;
    double x = 0, y = 0;
    int stems = 0;
    bool widthDone = false;
    bool open = false;
    bool ended = false;

    CsRunner(const ByteBlock& d, const CffFont& c) : data(d), cff(c) {}

    void clearStack() { sp = 0; }
    void push(double v) {
        if (sp < kMaxStack) stack[sp++] = v;
    }

    void moveTo(double nx, double ny) {
        closeContour();
        Segment s;
        s.kind = Segment::Kind::Move;
        s.p0 = Point(static_cast<float>(nx), static_cast<float>(ny));
        out->segments.push_back(s);
        open = true;
        x = nx;
        y = ny;
    }

    void lineTo(double nx, double ny) {
        if (!open) moveTo(x, y);
        Segment s;
        s.kind = Segment::Kind::Line;
        s.p0 = Point(static_cast<float>(x), static_cast<float>(y));
        s.p1 = Point(static_cast<float>(nx), static_cast<float>(ny));
        out->segments.push_back(s);
        x = nx;
        y = ny;
    }

    void curveTo(double c1x, double c1y, double c2x, double c2y, double ex, double ey) {
        if (!open) moveTo(x, y);
        Segment s;
        s.kind = Segment::Kind::Cubic;
        s.p0 = Point(static_cast<float>(x), static_cast<float>(y));
        s.p1 = Point(static_cast<float>(c1x), static_cast<float>(c1y));
        s.p2 = Point(static_cast<float>(c2x), static_cast<float>(c2y));
        s.p3 = Point(static_cast<float>(ex), static_cast<float>(ey));
        out->segments.push_back(s);
        x = ex;
        y = ey;
    }

    void closeContour() {
        if (!open) return;
        Segment s;
        s.kind = Segment::Kind::Close;
        s.p0 = Point(static_cast<float>(x), static_cast<float>(y));
        out->segments.push_back(s);
        open = false;
    }

    // 宽度：每个 charstring 第一个"消耗栈"的算子里，多出来的那个操作数是宽度
    void takeWidth(int expected) {
        if (widthDone) return;
        if (sp > expected) {
            const double w = stack[0];
            for (int i = 1; i < sp; ++i) stack[i - 1] = stack[i];
            --sp;
            (void)w;  // 字宽以 hmtx 为准，这里只要把参数对齐
        }
        widthDone = true;
    }

    // stem / hintmask 这类算子：参数个数为奇数才说明前面多了一个宽度
    void takeWidthOdd() {
        if (widthDone) return;
        if (sp % 2) {
            for (int i = 1; i < sp; ++i) stack[i - 1] = stack[i];
            --sp;
        }
        widthDone = true;
    }

    int bias(int count) {
        if (count < 1240) return 107;
        if (count < 33900) return 1131;
        return 32768;
    }

    int run(const CffIndexItem& item, int depth);
};

int CsRunner::run(const CffIndexItem& item, int depth) {
    if (depth > kMaxDepth) return 0;
    const uint8_t* p = data.data() + item.off;
    const uint32_t len = item.len;
    uint32_t i = 0;
    if (trace) {
        std::fprintf(stderr, "[cs] --- charstring len=%u hex:", len);
        for (uint32_t k = 0; k < len; ++k) std::fprintf(stderr, " %02X", p[k]);
        std::fprintf(stderr, "\n");
    }

    auto arg = [&](int idx) -> double { return (idx < sp) ? stack[idx] : 0.0; };

    while (i < len) {
        const uint8_t b0 = p[i];

        // ---- 数字
        if (b0 == 28) {
            if (i + 2 >= len) return 0;
            push(static_cast<double>(static_cast<int16_t>((p[i + 1] << 8) | p[i + 2])));
            i += 3;
            continue;
        }
        if (b0 == 255) {
            if (i + 4 >= len) return 0;
            const int32_t v = (int32_t(p[i + 1]) << 24) | (int32_t(p[i + 2]) << 16) | (int32_t(p[i + 3]) << 8) |
                              int32_t(p[i + 4]);
            push(static_cast<double>(v) / 65536.0);
            i += 5;
            continue;
        }
        if (b0 >= 32 && b0 <= 246) {
            push(static_cast<double>(static_cast<int>(b0) - 139));
            i += 1;
            continue;
        }
        if (b0 >= 247 && b0 <= 250) {
            if (i + 1 >= len) return 0;
            push(static_cast<double>((int(b0) - 247) * 256 + p[i + 1] + 108));
            i += 2;
            continue;
        }
        if (b0 >= 251 && b0 <= 254) {
            if (i + 1 >= len) return 0;
            push(static_cast<double>(-(int(b0) - 251) * 256 - p[i + 1] - 108));
            i += 2;
            continue;
        }

        // ---- 算子
        ++i;
        if (trace) {
            std::fprintf(stderr, "[cs] op=%u sp=%d xy=(%.1f,%.1f) args:", unsigned(b0), sp, x, y);
            for (int k = 0; k < sp && k < 14; ++k) std::fprintf(stderr, " %.1f", stack[k]);
            std::fprintf(stderr, "\n");
        }
        switch (b0) {
            case 1:    // hstem
            case 3:    // vstem
            case 18:   // hstemhm
            case 23: { // vstemhm
                takeWidthOdd();
                if (sp % 2) {
                    // 奇数个绝不合法，容错：丢掉最后一个
                    --sp;
                }
                stems += sp / 2;
                clearStack();
                break;
            }
            case 19:    // hintmask
            case 20: {  // cntrmask
                takeWidthOdd();
                if (sp > 0) {  // 隐式 vstem
                    if (sp % 2) --sp;
                    stems += sp / 2;
                    clearStack();
                }
                const uint32_t bytes = static_cast<uint32_t>((stems + 7) / 8);
                if (i + bytes > len) return 0;
                i += bytes;
                widthDone = true;
                break;
            }
            case 21: {  // rmoveto
                takeWidth(2);
                if (sp < 2) return 0;
                moveTo(x + arg(0), y + arg(1));
                clearStack();
                break;
            }
            case 22: {  // hmoveto
                takeWidth(1);
                if (sp < 1) return 0;
                moveTo(x + arg(0), y);
                clearStack();
                break;
            }
            case 4: {  // vmoveto
                takeWidth(1);
                if (sp < 1) return 0;
                moveTo(x, y + arg(0));
                clearStack();
                break;
            }
            case 5: {  // rlineto
                if (sp < 2) return 0;
                for (int k = 0; k + 1 < sp; k += 2) lineTo(x + stack[k], y + stack[k + 1]);
                clearStack();
                break;
            }
            case 6:
            case 7: {  // hlineto / vlineto
                bool horizontal = (b0 == 6);
                for (int k = 0; k < sp; ++k) {
                    if (horizontal) {
                        lineTo(x + stack[k], y);
                    } else {
                        lineTo(x, y + stack[k]);
                    }
                    horizontal = !horizontal;
                }
                clearStack();
                break;
            }
            case 8: {  // rrcurveto
                for (int k = 0; k + 5 < sp; k += 6) {
                    const double c1x = x + stack[k], c1y = y + stack[k + 1];
                    const double c2x = c1x + stack[k + 2], c2y = c1y + stack[k + 3];
                    const double ex = c2x + stack[k + 4], ey = c2y + stack[k + 5];
                    curveTo(c1x, c1y, c2x, c2y, ex, ey);
                }
                clearStack();
                break;
            }
            case 24: {  // rcurveline
                int k = 0;
                for (; k + 5 < sp - 2; k += 6) {
                    const double c1x = x + stack[k], c1y = y + stack[k + 1];
                    const double c2x = c1x + stack[k + 2], c2y = c1y + stack[k + 3];
                    const double ex = c2x + stack[k + 4], ey = c2y + stack[k + 5];
                    curveTo(c1x, c1y, c2x, c2y, ex, ey);
                }
                if (k + 1 < sp) lineTo(x + stack[k], y + stack[k + 1]);
                clearStack();
                break;
            }
            case 25: {  // rlinecurve
                int k = 0;
                for (; k + 1 < sp - 6; k += 2) lineTo(x + stack[k], y + stack[k + 1]);
                if (k + 5 < sp) {
                    const double c1x = x + stack[k], c1y = y + stack[k + 1];
                    const double c2x = c1x + stack[k + 2], c2y = c1y + stack[k + 3];
                    const double ex = c2x + stack[k + 4], ey = c2y + stack[k + 5];
                    curveTo(c1x, c1y, c2x, c2y, ex, ey);
                }
                clearStack();
                break;
            }
            case 26: {  // vvcurveto
                int k = 0;
                double dx1 = 0;
                if (sp % 2) {
                    dx1 = stack[0];
                    k = 1;
                }
                for (; k + 3 < sp; k += 4) {
                    const double c1x = x + dx1, c1y = y + stack[k];
                    const double c2x = c1x + stack[k + 1], c2y = c1y + stack[k + 2];
                    const double ex = c2x, ey = c2y + stack[k + 3];
                    curveTo(c1x, c1y, c2x, c2y, ex, ey);
                    dx1 = 0;
                }
                clearStack();
                break;
            }
            case 27: {  // hhcurveto
                int k = 0;
                double dy1 = 0;
                if (sp % 2) {
                    dy1 = stack[0];
                    k = 1;
                }
                for (; k + 3 < sp; k += 4) {
                    const double c1x = x + stack[k], c1y = y + dy1;
                    const double c2x = c1x + stack[k + 1], c2y = c1y + stack[k + 2];
                    const double ex = c2x + stack[k + 3], ey = c2y;
                    curveTo(c1x, c1y, c2x, c2y, ex, ey);
                    dy1 = 0;
                }
                clearStack();
                break;
            }
            case 30:
            case 31: {  // vhcurveto / hvcurveto
                bool horizontal = (b0 == 31);
                int k = 0;
                while (k + 3 < sp) {
                    const bool last = (sp - k == 5);
                    const double extra = last ? stack[k + 4] : 0.0;
                    double c1x, c1y, c2x, c2y, ex, ey;
                    if (horizontal) {
                        c1x = x + stack[k];
                        c1y = y;
                        c2x = c1x + stack[k + 1];
                        c2y = c1y + stack[k + 2];
                        ex = c2x + (last ? extra : 0.0);
                        ey = c2y + stack[k + 3];
                    } else {
                        c1x = x;
                        c1y = y + stack[k];
                        c2x = c1x + stack[k + 1];
                        c2y = c1y + stack[k + 2];
                        ex = c2x + stack[k + 3];
                        ey = c2y + (last ? extra : 0.0);
                    }
                    curveTo(c1x, c1y, c2x, c2y, ex, ey);
                    horizontal = !horizontal;
                    k += 4;
                }
                clearStack();
                break;
            }
            case 10: {  // callsubr
                if (sp < 1) return 0;
                if (!priv) return 0;
                int idx = static_cast<int>(stack[--sp]) + bias(static_cast<int>(priv->subrs.items.size()));
                if (idx < 0 || static_cast<size_t>(idx) >= priv->subrs.items.size()) return 0;
                // 操作数栈是全局共享的：子程序可以只压入数值供调用方使用（Adobe 常见"取值子程序"）
                if (!run(priv->subrs.items[static_cast<size_t>(idx)], depth + 1)) return 0;
                if (ended) return 1;
                break;
            }
            case 29: {  // callgsubr
                if (sp < 1) return 0;
                int idx = static_cast<int>(stack[--sp]) + bias(static_cast<int>(cff.globalSubrs.items.size()));
                if (idx < 0 || static_cast<size_t>(idx) >= cff.globalSubrs.items.size()) return 0;
                if (!run(cff.globalSubrs.items[static_cast<size_t>(idx)], depth + 1)) return 0;
                if (ended) return 1;
                break;
            }
            case 11:  // return
                if (depth == 0) closeContour();  // 主 charstring 里的 return 当作结束；子程序里的 return 不能断开轮廓
                return 1;
            case 14: {  // endchar
                // 宽度只在参数为 1（或 seac 的 5）个时存在
                if (!widthDone && (sp == 1 || sp == 5)) {
                    for (int k = 1; k < sp; ++k) stack[k - 1] = stack[k];
                    --sp;
                }
                widthDone = true;
                // seac（4 个参数）在中文 OTF 里基本不出现，出现也按普通结束处理
                closeContour();
                ended = true;
                return 1;
            }
            case 12: {  // 转义算子
                if (i >= len) return 0;
                const uint8_t b1 = p[i++];
                switch (b1) {
                    case 35: {  // flex
                        if (sp < 13) return 0;
                        curveTo(x + stack[0], y + stack[1], x + stack[0] + stack[2], y + stack[1] + stack[3],
                                x + stack[0] + stack[2] + stack[4], y + stack[1] + stack[3] + stack[5]);
                        {
                            const double bx = x, by = y;
                            curveTo(bx + stack[6], by + stack[7], bx + stack[6] + stack[8], by + stack[7] + stack[9],
                                    bx + stack[6] + stack[8] + stack[10], by + stack[7] + stack[9] + stack[11]);
                        }
                        clearStack();
                        break;
                    }
                    case 34: {  // hflex: dx1 dx2 dy2 dx3 dx4 dx5 dx6
                        if (sp < 7) return 0;
                        const double y0 = y;
                        const double c1x = x + stack[0];
                        const double c2x = c1x + stack[1];
                        const double ex1 = c2x + stack[3];
                        curveTo(c1x, y0, c2x, y0 + stack[2], ex1, y0);
                        const double bx = x;
                        const double d1x = bx + stack[4];
                        const double d2x = d1x + stack[5];
                        const double e2x = d2x + stack[6];
                        curveTo(d1x, y0 - stack[2], d2x, y0, e2x, y0);
                        clearStack();
                        break;
                    }
                    case 36: {  // hflex1
                        if (sp < 9) return 0;
                        const double y0 = y;
                        const double c1x = x + stack[0];
                        const double c1y = y0 + stack[1];
                        const double c2x = c1x + stack[2];
                        const double c2y = c1y + stack[3];
                        const double ex1 = c2x + stack[4];
                        curveTo(c1x, c1y, c2x, c2y, ex1, y0);
                        const double bx = x;
                        const double d1x = bx + stack[5];
                        const double d2x = d1x + stack[6];
                        const double d2y = y0 + stack[7];
                        const double e2x = d2x + stack[8];
                        curveTo(d1x, y0, d2x, d2y, e2x, y0);
                        clearStack();
                        break;
                    }
                    case 37: {  // flex1
                        if (sp < 11) return 0;
                        const double sx = x, sy = y;
                        double dx = 0, dy = 0;
                        for (int k = 0; k < 10; k += 2) {
                            dx += stack[k];
                            dy += stack[k + 1];
                        }
                        const double d6 = stack[10];
                        double ex, ey;
                        if (std::fabs(dx) > std::fabs(dy)) {
                            ex = sx + dx + d6;
                            ey = sy + dy;
                        } else {
                            ex = sx + dx;
                            ey = sy + dy + d6;
                        }
                        const double c1x = sx + stack[0], c1y = sy + stack[1];
                        const double c2x = c1x + stack[2], c2y = c1y + stack[3];
                        const double e1x = c2x + stack[4], e1y = c2y + stack[5];
                        curveTo(c1x, c1y, c2x, c2y, e1x, e1y);
                        const double d1x = e1x + stack[6], d1y = e1y + stack[7];
                        const double d2x = d1x + stack[8], d2y = d1y + stack[9];
                        curveTo(d1x, d1y, d2x, d2y, ex, ey);
                        clearStack();
                        break;
                    }
                    // 算术/逻辑算子：真实字体轮廓里几乎不用，遇到就丢弃栈继续
                    case 3: case 4: case 5: case 9: case 10: case 11: case 12: case 14: case 15:
                    case 18: case 20: case 21: case 22: case 23: case 24: case 26: case 27: case 28:
                    case 29: case 30:
                    default:
                        clearStack();
                        break;
                }
                break;
            }
            default:
                clearStack();
                break;
        }
    }
    closeContour();
    return 1;
}

} // namespace

bool cffParse(const ByteBlock& data, uint32_t tableOff, uint32_t tableLen, CffFont& out,
              std::string* detail) {
    out = CffFont();
    if (tableLen < 4 || tableOff + tableLen > data.size()) {
        if (detail) *detail = "CFF 表长度非法";
        return false;
    }
    Reader r(data.data(), data.size());
    const uint8_t hdrSize = r.u8(tableOff + 2);
    if (!r.ok() || hdrSize < 4) {
        if (detail) *detail = "CFF 头非法";
        return false;
    }

    uint32_t p = tableOff + hdrSize;
    CffIndex names, topDicts, strings;
    if ((p = readIndex(data, p, names, detail)) == 0) return false;
    if ((p = readIndex(data, p, topDicts, detail)) == 0) return false;
    if ((p = readIndex(data, p, strings, detail)) == 0) return false;
    if (!topDicts.valid || topDicts.items.empty()) {
        if (detail) *detail = "CFF Top DICT 为空";
        return false;
    }
    if ((p = readIndex(data, p, out.globalSubrs, detail)) == 0) return false;

    const CffIndexItem& topItem = topDicts.items[0];
    std::vector<DictEntry> top;
    if (!parseDict(data.data() + topItem.off, topItem.len, top)) {
        if (detail) *detail = "CFF Top DICT 解析失败";
        return false;
    }

    const DictEntry* cs = findOp(top, 17);
    if (!cs || cs->args.empty()) {
        if (detail) *detail = "CFF 缺 CharStrings";
        return false;
    }
    if (!readIndex(data, tableOff + static_cast<uint32_t>(cs->args[0]), out.charStrings, detail)) return false;
    if (out.charStrings.items.empty()) {
        if (detail) *detail = "CFF CharStrings 为空";
        return false;
    }

    out.cid = findOp(top, 1230) != nullptr;  // ROS

    if (out.cid) {
        const DictEntry* fda = findOp(top, 1236);
        if (!fda || fda->args.empty()) {
            if (detail) *detail = "CID 字体缺 FDArray";
            return false;
        }
        CffIndex fdArray;
        if (!readIndex(data, tableOff + static_cast<uint32_t>(fda->args[0]), fdArray, detail)) return false;
        out.privates.resize(fdArray.items.size());
        for (size_t i = 0; i < fdArray.items.size(); ++i) {
            std::vector<DictEntry> fd;
            if (!parseDict(data.data() + fdArray.items[i].off, fdArray.items[i].len, fd)) {
                if (detail) *detail = "FDArray DICT 解析失败";
                return false;
            }
            if (!parsePrivate(data, tableOff, fd, out.privates[i], detail)) return false;
        }

        // FDSelect：每个 gid 选哪个 FD
        out.fdSelect.assign(out.charStrings.items.size(), 0);
        const DictEntry* fds = findOp(top, 1237);
        if (fds && !fds->args.empty()) {
            const uint32_t off = tableOff + static_cast<uint32_t>(fds->args[0]);
            const uint8_t fmt = r.u8(off);
            if (fmt == 0) {
                for (size_t i = 0; i < out.fdSelect.size(); ++i) out.fdSelect[i] = r.u8(off + 1 + i);
            } else if (fmt == 3) {
                const uint16_t nRanges = r.u16(off + 1);
                for (uint16_t i = 0; i < nRanges; ++i) {
                    const uint16_t first = r.u16(off + 3 + uint32_t(i) * 3);
                    const uint8_t fd = r.u8(off + 5 + uint32_t(i) * 3);
                    const uint16_t next = r.u16(off + 6 + uint32_t(i) * 3);
                    for (uint32_t g = first; g < next && g < out.fdSelect.size(); ++g) out.fdSelect[g] = fd;
                }
            } else if (fmt == 4) {
                const uint32_t nRanges = r.u32(off + 1);
                for (uint32_t i = 0; i < nRanges; ++i) {
                    const uint32_t first = r.u32(off + 5 + i * 6);
                    const uint16_t fd = r.u16(off + 9 + i * 6);
                    const uint32_t next = r.u32(off + 11 + i * 6);
                    for (uint32_t g = first; g < next && g < out.fdSelect.size(); ++g) out.fdSelect[g] = fd;
                }
            }
            if (!r.ok()) {
                if (detail) *detail = "FDSelect 解析失败";
                return false;
            }
        }
    } else {
        out.privates.resize(1);
        if (!parsePrivate(data, tableOff, top, out.privates[0], detail)) return false;
    }

    out.loaded = true;
    return true;
}

bool cffBuildOutline(const ByteBlock& data, const CffFont& cff, uint16_t gid, GlyphOutline& out) {
    out.clear();
    if (!cff.loaded || gid >= cff.charStrings.items.size()) return false;
    const CffIndexItem& item = cff.charStrings.items[gid];
    if (item.len == 0) return false;  // 空字形（空格）：交给调用方按"有步进、无轮廓"处理

    const CffPrivate* priv = nullptr;
    if (!cff.privates.empty()) {
        size_t fd = 0;
        if (cff.cid && gid < cff.fdSelect.size()) fd = cff.fdSelect[gid];
        if (fd >= cff.privates.size()) fd = 0;
        priv = &cff.privates[fd];
    }

    CsRunner run(data, cff);
    run.priv = priv;
    run.out = &out;
    if (const char* t = std::getenv("NFONT_TRACE")) {
        run.trace = (std::strtol(t, nullptr, 10) == static_cast<long>(gid));
    }
    if (!run.run(item, 0)) {
        out.clear();
        return false;
    }
    if (out.segments.empty()) return false;

    // 包围盒：CFF 没有 glyf 头，按段控制点算（控制点可能略超出真实曲线，作为裁剪上界够用）
    float ax = 1e9f, ay = 1e9f, bx = -1e9f, by = -1e9f;
    for (const Segment& s : out.segments) {
        const Point pts[4] = {s.p0, s.p1, s.p2, s.p3};
        for (const Point& p : pts) {
            ax = std::min(ax, p.x);
            ay = std::min(ay, p.y);
            bx = std::max(bx, p.x);
            by = std::max(by, p.y);
        }
    }
    if (ax <= bx) {
        out.xMin = static_cast<int16_t>(ax);
        out.yMin = static_cast<int16_t>(ay);
        out.xMax = static_cast<int16_t>(bx);
        out.yMax = static_cast<int16_t>(by);
    }
    return true;
}

} // namespace detail
} // namespace nfont




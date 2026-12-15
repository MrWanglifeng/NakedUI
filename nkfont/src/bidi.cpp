#include "nfont/bidi.h"

#include <algorithm>
#include <cstddef>

namespace nfont {
namespace {

bool inRange(uint32_t cp, uint32_t lo, uint32_t hi) { return cp >= lo && cp <= hi; }

// 阿拉伯数字（AN）：阿拉伯-印度数字两段
bool isArabicDigit(uint32_t cp) { return inRange(cp, 0x0660, 0x0669) || inRange(cp, 0x06F0, 0x06F9); }

bool isAsciiDigit(uint32_t cp) { return inRange(cp, 0x30, 0x39); }

// 强右（R）：希伯来 + 少见的右向文字
bool isStrongR(uint32_t cp) {
    return inRange(cp, 0x0590, 0x05FF) || inRange(cp, 0x07C0, 0x085F) || inRange(cp, 0xFB1D, 0xFB4F) ||
           inRange(cp, 0x10800, 0x10CFF) || inRange(cp, 0x10D40, 0x10EBF) || inRange(cp, 0x10F00, 0x10F2F);
}

// 强右阿拉伯（AL）：阿拉伯文、叙利亚文、它拿文、阿拉伯补充、表现形式
bool isStrongAL(uint32_t cp) {
    return inRange(cp, 0x0600, 0x07BF) || inRange(cp, 0x0860, 0x08FF) || inRange(cp, 0xFB50, 0xFDFF) ||
           inRange(cp, 0xFE70, 0xFEFF);
}

bool isCombining(uint32_t cp) {
    return inRange(cp, 0x0300, 0x036F) || inRange(cp, 0x0483, 0x0489) || inRange(cp, 0x0591, 0x05BD) ||
           cp == 0x05BF || inRange(cp, 0x05C1, 0x05C2) || inRange(cp, 0x05C4, 0x05C5) || cp == 0x05C7 ||
           inRange(cp, 0x0610, 0x061A) || inRange(cp, 0x064B, 0x065F) || cp == 0x0670 ||
           inRange(cp, 0x06D6, 0x06DC) || inRange(cp, 0x06DF, 0x06E4) || inRange(cp, 0x06E7, 0x06E8) ||
           inRange(cp, 0x06EA, 0x06ED) || inRange(cp, 0x0711, 0x0711) || inRange(cp, 0x0730, 0x074A) ||
           inRange(cp, 0x0E31, 0x0E31) || inRange(cp, 0x0E34, 0x0E3A) || inRange(cp, 0x0E47, 0x0E4E) ||
           inRange(cp, 0x1AB0, 0x1AFF) || inRange(cp, 0x1DC0, 0x1DFF) || inRange(cp, 0x20D0, 0x20F0) ||
           inRange(cp, 0xFE20, 0xFE2F);
}

// 是否中性（行内标点）：常用 ASCII 与全角标点
bool isNeutralPunct(uint32_t cp) {
    if (inRange(cp, 0x21, 0x2F) || inRange(cp, 0x3A, 0x40) || inRange(cp, 0x5B, 0x60) ||
        inRange(cp, 0x7B, 0x7E)) {
        return true;
    }
    return inRange(cp, 0x2000, 0x206F) || inRange(cp, 0x2190, 0x2BFF) || inRange(cp, 0x3000, 0x303F) ||
           inRange(cp, 0xFE30, 0xFE6F) || inRange(cp, 0xFF00, 0xFF20) || inRange(cp, 0xFF3B, 0xFF40) ||
           inRange(cp, 0xFF5B, 0xFF65) || inRange(cp, 0x1F000, 0x1FAFF);
}

bool isSpaceCp(uint32_t cp) {
    return cp == 0x20 || cp == 0x09 || inRange(cp, 0x2000, 0x200A) || cp == 0x202F || cp == 0x205F ||
           cp == 0x3000 || cp == 0xA0;
}

// ---------------------------------------------------------------- 括号表（BD14/BD15）

// 只收"配对方向明确、UI 里真会碰到"的括号。BidiBrackets.txt 的其余条目
// （29xx 数学符号、2E5x 补充标点）按同一张表加行即可。
struct BracketEntry {
    uint32_t cp;
    uint32_t pair;
    bool open;
};

const BracketEntry kBrackets[] = {
    {0x0028, 0x0029, true},  {0x0029, 0x0028, false}, {0x005B, 0x005D, true},  {0x005D, 0x005B, false},
    {0x007B, 0x007D, true},  {0x007D, 0x007B, false}, {0x0F3A, 0x0F3B, true},  {0x0F3B, 0x0F3A, false},
    {0x0F3C, 0x0F3D, true},  {0x0F3D, 0x0F3C, false}, {0x169B, 0x169C, true},  {0x169C, 0x169B, false},
    {0x2045, 0x2046, true},  {0x2046, 0x2045, false}, {0x207D, 0x207E, true},  {0x207E, 0x207D, false},
    {0x208D, 0x208E, true},  {0x208E, 0x208D, false}, {0x2308, 0x2309, true},  {0x2309, 0x2308, false},
    {0x230A, 0x230B, true},  {0x230B, 0x230A, false}, {0x2329, 0x232A, true},  {0x232A, 0x2329, false},
    {0x2768, 0x2769, true},  {0x2769, 0x2768, false}, {0x276A, 0x276B, true},  {0x276B, 0x276A, false},
    {0x276C, 0x276D, true},  {0x276D, 0x276C, false}, {0x276E, 0x276F, true},  {0x276F, 0x276E, false},
    {0x2770, 0x2771, true},  {0x2771, 0x2770, false}, {0x2772, 0x2773, true},  {0x2773, 0x2772, false},
    {0x2774, 0x2775, true},  {0x2775, 0x2774, false}, {0x27C5, 0x27C6, true},  {0x27C6, 0x27C5, false},
    {0x27E6, 0x27E7, true},  {0x27E7, 0x27E6, false}, {0x27E8, 0x27E9, true},  {0x27E9, 0x27E8, false},
    {0x27EA, 0x27EB, true},  {0x27EB, 0x27EA, false}, {0x27EC, 0x27ED, true},  {0x27ED, 0x27EC, false},
    {0x27EE, 0x27EF, true},  {0x27EF, 0x27EE, false}, {0x2983, 0x2984, true},  {0x2984, 0x2983, false},
    {0x2985, 0x2986, true},  {0x2986, 0x2985, false}, {0x2987, 0x2988, true},  {0x2988, 0x2987, false},
    {0x2989, 0x298A, true},  {0x298A, 0x2989, false}, {0x298B, 0x298C, true},  {0x298C, 0x298B, false},
    {0x298D, 0x2990, true},  {0x2990, 0x298D, false}, {0x298F, 0x298E, true},  {0x298E, 0x298F, false},
    {0x2991, 0x2992, true},  {0x2992, 0x2991, false}, {0x2993, 0x2994, true},  {0x2994, 0x2993, false},
    {0x2995, 0x2996, true},  {0x2996, 0x2995, false}, {0x2997, 0x2998, true},  {0x2998, 0x2997, false},
    {0x29D8, 0x29D9, true},  {0x29D9, 0x29D8, false}, {0x29DA, 0x29DB, true},  {0x29DB, 0x29DA, false},
    {0x29FC, 0x29FD, true},  {0x29FD, 0x29FC, false}, {0x2E22, 0x2E23, true},  {0x2E23, 0x2E22, false},
    {0x2E24, 0x2E25, true},  {0x2E25, 0x2E24, false}, {0x2E26, 0x2E27, true},  {0x2E27, 0x2E26, false},
    {0x2E28, 0x2E29, true},  {0x2E29, 0x2E28, false}, {0x2E55, 0x2E56, true},  {0x2E56, 0x2E55, false},
    {0x2E57, 0x2E58, true},  {0x2E58, 0x2E57, false}, {0x2E59, 0x2E5A, true},  {0x2E5A, 0x2E59, false},
    {0x2E5B, 0x2E5C, true},  {0x2E5C, 0x2E5B, false}, {0x3008, 0x3009, true},  {0x3009, 0x3008, false},
    {0x300A, 0x300B, true},  {0x300B, 0x300A, false}, {0x300C, 0x300D, true},  {0x300D, 0x300C, false},
    {0x300E, 0x300F, true},  {0x300F, 0x300E, false}, {0x3010, 0x3011, true},  {0x3011, 0x3010, false},
    {0x3014, 0x3015, true},  {0x3015, 0x3014, false}, {0x3016, 0x3017, true},  {0x3017, 0x3016, false},
    {0x3018, 0x3019, true},  {0x3019, 0x3018, false}, {0x301A, 0x301B, true},  {0x301B, 0x301A, false},
    {0xFE59, 0xFE5A, true},  {0xFE5A, 0xFE59, false}, {0xFE5B, 0xFE5C, true},  {0xFE5C, 0xFE5B, false},
    {0xFE5D, 0xFE5E, true},  {0xFE5E, 0xFE5D, false}, {0xFF08, 0xFF09, true},  {0xFF09, 0xFF08, false},
    {0xFF3B, 0xFF3D, true},  {0xFF3D, 0xFF3B, false}, {0xFF5B, 0xFF5D, true},  {0xFF5D, 0xFF5B, false},
    {0xFF5F, 0xFF60, true},  {0xFF60, 0xFF5F, false}, {0xFF62, 0xFF63, true},  {0xFF63, 0xFF62, false},
};

const BracketEntry* findBracket(uint32_t cp) {
    for (const BracketEntry& e : kBrackets) {
        if (e.cp == cp) return &e;
    }
    return nullptr;
}

// 非括号的镜像对（Bidi_Mirrored 里 UI 常见的比较符/箭头）
struct MirrorPair {
    uint32_t a;
    uint32_t b;
};

const MirrorPair kMirrorPairs[] = {
    {0x003C, 0x003E},   {0x2264, 0x2265},   {0x2266, 0x2267},   {0x226A, 0x226B},   {0x226E, 0x226F},
    {0x2270, 0x2271},   {0x2272, 0x2273},   {0x2274, 0x2275},   {0x2276, 0x2277},   {0x2278, 0x2279},
    {0x227A, 0x227B},   {0x227C, 0x227D},   {0x227E, 0x227F},   {0x2280, 0x2281},   {0x2282, 0x2283},
    {0x2284, 0x2285},   {0x2286, 0x2287},   {0x2288, 0x2289},   {0x228A, 0x228B},   {0x228F, 0x2290},
    {0x2291, 0x2292},   {0x22A2, 0x22A3},   {0x22B0, 0x22B1},   {0x22B2, 0x22B3},   {0x22B4, 0x22B5},
    {0x22B6, 0x22B7},   {0x22C9, 0x22CA},   {0x22CB, 0x22CC},   {0x22D0, 0x22D1},   {0x22D6, 0x22D7},
    {0x22D8, 0x22D9},   {0x22DA, 0x22DB},   {0x22DC, 0x22DD},   {0x22DE, 0x22DF},   {0x22E0, 0x22E1},
    {0x22E2, 0x22E3},   {0x22E4, 0x22E5},   {0x22E6, 0x22E7},   {0x22E8, 0x22E9},   {0x22EA, 0x22EB},
    {0x22EC, 0x22ED},   {0x2190, 0x2192},   {0x2191, 0x2193},   {0x2194, 0x2194},   {0x2196, 0x2198},
    {0x2197, 0x2199},   {0x21A4, 0x21A6},   {0x21A9, 0x21AA},   {0x21BC, 0x21C0},   {0x21BD, 0x21C1},
    {0x21CB, 0x21CC},   {0x21D0, 0x21D2},   {0x21D4, 0x21D4},   {0x220B, 0x220C},   {0x2208, 0x2209},
    {0x220A, 0x220D},   {0x2215, 0x29F5},   {0x223C, 0x223D},   {0x2243, 0x22CD},   {0x2245, 0x224C},
    {0x224D, 0x2262},   {0x2252, 0x2253},   {0x2254, 0x2255},   {0x2261, 0x2262},   {0x2263, 0x2263},
};

// 显式嵌入/隔离控制符
enum class Ctrl : uint8_t { None, LRE, RLE, LRO, RLO, PDF, LRI, RLI, FSI, PDI };

Ctrl ctrlOf(uint32_t cp) {
    switch (cp) {
    case 0x202A: return Ctrl::LRE;
    case 0x202B: return Ctrl::RLE;
    case 0x202D: return Ctrl::LRO;
    case 0x202E: return Ctrl::RLO;
    case 0x202C: return Ctrl::PDF;
    case 0x2066: return Ctrl::LRI;
    case 0x2067: return Ctrl::RLI;
    case 0x2068: return Ctrl::FSI;
    case 0x2069: return Ctrl::PDI;
    default: return Ctrl::None;
    }
}

constexpr int kMaxDepth = 125;
constexpr int kMaxLevel = 125;

int nextEven(int level) { return (level + 2) & ~1; }
int nextOdd(int level) { return (level + 1) | 1; }

bool isNumber(BidiClass c) { return c == BidiClass::EN || c == BidiClass::AN; }

// 中性方向的"强类型"折算：EN/AN 在 N 规则里按 R 处理
bool isRightish(BidiClass c) { return c == BidiClass::R || c == BidiClass::AL || isNumber(c); }

// 一个码位在解析过程中的全部状态
struct CharState {
    BidiClass orig = BidiClass::L;
    BidiClass type = BidiClass::L;
    uint8_t level = 0;
    bool removed = false;   // BN / 显式嵌入符（X9：规则阶段当作不存在）
    bool isoInit = false;   // 隔离发起者
    bool pdi = false;
    int match = -1;         // 隔离发起者 ↔ PDI 的配对下标
};

struct StackEntry {
    int level;
    int override;   // -1 = 无覆盖，0 = L，1 = R
    bool isolate;
    bool overflow;
};

// N0：括号对配对（BD16 的简化版：只保留"栈里最近的同类开括号"）
struct BracketPair {
    size_t open = 0;
    size_t close = 0;
};

} // namespace

BidiClass bidiClassOf(uint32_t cp) {
    if (cp == 0x0A || cp == 0x0D || cp == 0x1C || cp == 0x1D || cp == 0x1E || cp == 0x85 || cp == 0x2029) {
        return BidiClass::B;
    }
    if (cp == 0x09 || cp == 0x0B) return BidiClass::S;
    if (cp == 0x00AD || inRange(cp, 0x200B, 0x200F) || inRange(cp, 0x202A, 0x202E) ||
        inRange(cp, 0x2060, 0x206F) || cp == 0x061C) {
        return BidiClass::BN;
    }
    if (isSpaceCp(cp)) return BidiClass::WS;
    if (isCombining(cp)) return BidiClass::NSM;
    if (isArabicDigit(cp)) return BidiClass::AN;
    if (isAsciiDigit(cp)) return BidiClass::EN;
    if (inRange(cp, 0xFF10, 0xFF19)) return BidiClass::EN;
    if (cp == 0x2B || cp == 0x2D || cp == 0x2212) return BidiClass::ES;
    if (cp == 0x23 || cp == 0x24 || cp == 0x25 || cp == 0xB0 || cp == 0xB1 || inRange(cp, 0xA2, 0xA5) ||
        cp == 0x2103 || cp == 0x2109) {
        return BidiClass::ET;
    }
    if (cp == 0x2C || cp == 0x2E || cp == 0x3A || cp == 0xA0) return BidiClass::CS;
    if (isStrongR(cp)) return BidiClass::R;
    if (isStrongAL(cp)) return BidiClass::AL;
    if (isNeutralPunct(cp)) return BidiClass::ON;
    return BidiClass::L;
}

BracketType bidiBracketType(uint32_t cp) {
    const BracketEntry* e = findBracket(cp);
    if (!e) return BracketType::None;
    return e->open ? BracketType::Open : BracketType::Close;
}

uint32_t bidiMirror(uint32_t cp) {
    if (const BracketEntry* e = findBracket(cp)) return e->pair;
    for (const MirrorPair& p : kMirrorPairs) {
        if (p.a == cp) return p.b;
        if (p.b == cp) return p.a;
    }
    return cp;
}

namespace {

// W1–W7：作用在"隔离运行序列"上（下标是 seq 里的位置）
void resolveWeak(std::vector<CharState>& st, const std::vector<size_t>& seq, BidiClass sos) {
    const size_t m = seq.size();
    auto ty = [&](size_t k) { return st[seq[k]].type; };
    auto setTy = [&](size_t k, BidiClass c) { st[seq[k]].type = c; };

    // W1：NSM 跟随前一个字符；前一个是隔离符/PDI 或段首时按 ON（X6a + sos）
    for (size_t k = 0; k < m; ++k) {
        if (ty(k) != BidiClass::NSM) continue;
        if (k == 0) {
            setTy(0, sos);
            continue;
        }
        const CharState& prev = st[seq[k - 1]];
        if (prev.isoInit || prev.pdi) setTy(k, BidiClass::ON);
        else setTy(k, prev.type);
    }
    for (size_t k = 0; k < m; ++k) {
        if (ty(k) == BidiClass::NSM) setTy(k, BidiClass::ON);   // 前面还是 NSM（不可能）兜底
    }

    // W2：前面最近的强字符是 AL → EN 变 AN
    for (size_t k = 0; k < m; ++k) {
        if (ty(k) != BidiClass::EN) continue;
        for (size_t j = k; j-- > 0;) {
            const BidiClass c = ty(j);
            if (c == BidiClass::AL) {
                setTy(k, BidiClass::AN);
                break;
            }
            if (c == BidiClass::L || c == BidiClass::R) break;
        }
    }
    // W3：AL → R
    for (size_t k = 0; k < m; ++k) {
        if (ty(k) == BidiClass::AL) setTy(k, BidiClass::R);
    }
    // W4：ES 夹在 EN 之间 / CS 夹在数字之间
    for (size_t k = 1; k + 1 < m; ++k) {
        if (ty(k) == BidiClass::ES && ty(k - 1) == BidiClass::EN && ty(k + 1) == BidiClass::EN) {
            setTy(k, BidiClass::EN);
        } else if (ty(k) == BidiClass::CS) {
            if (ty(k - 1) == BidiClass::EN && ty(k + 1) == BidiClass::EN) setTy(k, BidiClass::EN);
            else if (ty(k - 1) == BidiClass::AN && ty(k + 1) == BidiClass::AN) setTy(k, BidiClass::AN);
        }
    }
    // W5：ET 紧邻 EN → EN（连续 ET 一起看）
    for (size_t k = 0; k < m; ++k) {
        if (ty(k) != BidiClass::ET) continue;
        size_t j = k;
        while (j < m && ty(j) == BidiClass::ET) ++j;
        const bool leftEn = k > 0 && ty(k - 1) == BidiClass::EN;
        const bool rightEn = j < m && ty(j) == BidiClass::EN;
        if (leftEn || rightEn) {
            for (size_t x = k; x < j; ++x) setTy(x, BidiClass::EN);
        }
        k = j - 1;
    }
    // W6：剩下的 ES/ET/CS → ON
    for (size_t k = 0; k < m; ++k) {
        const BidiClass c = ty(k);
        if (c == BidiClass::ES || c == BidiClass::ET || c == BidiClass::CS) setTy(k, BidiClass::ON);
    }
    // W7：前面最近的强字符是 L 的 EN → L。
    // 两头都不能漏：
    //  · 扫到头没找到强字符要用 sos 兜底（UAX#9 W7 的 "or sos"）。漏了它，纯数字串
    //    「1 / 122」里的 1 就还是 EN（级别 2），中间空格 N1 解析成 R（级别 1），
    //    L2 一重排整个串反成「122 / 1」—— 页码、尺寸这类标签全中招。
    //  · 中间的 EN/AN 只是跳过，不是"停止搜索"（原来 break 掉了，串里第二个数字
    //    因此永远扫不到最前面的 L）。
    for (size_t k = 0; k < m; ++k) {
        if (ty(k) != BidiClass::EN) continue;
        BidiClass strong = sos;
        for (size_t j = k; j-- > 0;) {
            const BidiClass c = ty(j);
            if (c == BidiClass::L || c == BidiClass::R) {
                strong = c;
                break;
            }
        }
        if (strong == BidiClass::L) setTy(k, BidiClass::L);
    }
}

// N0：先按 BD16 配对，再按"嵌入方向 + 内部首个强类型"决定括号方向。
// 括号本身不改变 L2 的重排（只影响它自己落在哪一侧），所以只改 type 不改 level。
void resolveBrackets(std::vector<CharState>& st, const std::vector<size_t>& seq,
                     const std::vector<uint32_t>& cps, BidiClass sos) {
    const size_t m = seq.size();
    std::vector<size_t> openStack;
    std::vector<BracketPair> pairs;
    for (size_t k = 0; k < m; ++k) {
        const uint32_t cp = cps[seq[k]];
        const BracketType bt = bidiBracketType(cp);
        if (bt == BracketType::Open) {
            if (openStack.size() < 63) openStack.push_back(k);
        } else if (bt == BracketType::Close) {
            // BD16：往下找"配对的那个开括号"，找到就把栈截到它上面（中间不成对的作废）
            for (size_t s = openStack.size(); s-- > 0;) {
                if (bidiMirror(cps[seq[openStack[s]]]) == cp) {
                    pairs.push_back(BracketPair{openStack[s], k});
                    openStack.resize(s);
                    break;
                }
            }
        }
    }
    if (pairs.empty()) return;
    std::sort(pairs.begin(), pairs.end(),
              [](const BracketPair& a, const BracketPair& b) { return a.open < b.open; });

    for (const BracketPair& p : pairs) {
        const bool embeddingRtl = (st[seq[p.open]].level & 1) != 0;
        const BidiClass e = embeddingRtl ? BidiClass::R : BidiClass::L;

        BidiClass inner = BidiClass::ON;
        for (size_t k = p.open + 1; k < p.close; ++k) {
            const BidiClass c = st[seq[k]].type;
            if (c == BidiClass::L || c == BidiClass::R) {
                inner = c;
                break;
            }
        }
        if (inner == BidiClass::ON) continue;   // 里面没有强类型：留给 N1/N2

        BidiClass resolved = e;
        if (inner != e) {
            // 内部是反方向：只有"前面也是反方向"时才整对取反，否则取嵌入方向
            BidiClass before = sos;
            for (size_t k = p.open; k-- > 0;) {
                const BidiClass c = st[seq[k]].type;
                if (c == BidiClass::L || c == BidiClass::R) {
                    before = c;
                    break;
                }
            }
            resolved = (before == inner) ? inner : e;
        }
        st[seq[p.open]].type = resolved;
        st[seq[p.close]].type = resolved;
    }
}

// N1/N2 + I1/I2：中性定方向、再按序列的嵌入级别算最终级别
void resolveNeutralAndLevels(std::vector<CharState>& st, const std::vector<size_t>& seq, BidiClass sos,
                             BidiClass eos, int seqLevel) {
    const size_t m = seq.size();
    auto ty = [&](size_t k) { return st[seq[k]].type; };
    auto isNeutral = [](BidiClass c) {
        return c == BidiClass::ON || c == BidiClass::WS || c == BidiClass::S || c == BidiClass::B;
    };

    for (size_t k = 0; k < m;) {
        if (!isNeutral(ty(k))) {
            ++k;
            continue;
        }
        size_t j = k;
        while (j < m && isNeutral(ty(j))) ++j;
        const bool leftR = (k == 0) ? isRightish(sos) : isRightish(ty(k - 1));
        const bool rightR = (j == m) ? isRightish(eos) : isRightish(ty(j));
        bool resolvedR;
        if (leftR && rightR) resolvedR = true;
        else if (!leftR && !rightR) resolvedR = false;
        else resolvedR = (seqLevel & 1) != 0;   // N2
        const BidiClass rep = resolvedR ? BidiClass::R : BidiClass::L;
        for (size_t x = k; x < j; ++x) st[seq[x]].type = rep;
        k = j;
    }

    for (size_t k = 0; k < m; ++k) {
        CharState& s = st[seq[k]];
        int lvl = seqLevel;
        if (s.type == BidiClass::R) {
            lvl = (seqLevel & 1) ? seqLevel : seqLevel + 1;
        } else if (s.type == BidiClass::EN || s.type == BidiClass::AN) {
            lvl = (seqLevel & 1) ? seqLevel + 1 : seqLevel + 2;
        } else {
            // L：偶数级不变；奇数级 +1 抬成偶数级。
            // 漏了这一步，RTL 段落里的 "DN100" 会被当成 RTL 单元逐字反序成 "001ND"。
            lvl = (seqLevel & 1) ? seqLevel + 1 : seqLevel;
        }
        s.level = static_cast<uint8_t>(std::min(lvl, kMaxLevel));
    }
}

} // namespace

BidiResult bidiResolve(const std::vector<uint32_t>& cps, int baseLevel) {
    BidiResult out;
    const size_t n = cps.size();
    out.levels.assign(n, 0);
    if (n == 0) return out;

    std::vector<CharState> st(n);
    for (size_t i = 0; i < n; ++i) {
        st[i].orig = bidiClassOf(cps[i]);
        st[i].type = st[i].orig;
    }

    // BD9：先算出隔离发起者与 PDI 的配对（结构配对，与溢出无关）。
    // 必须排在 P2/P3 之前——P2 要跳过隔离内容才能判断段方向。
    {
        std::vector<size_t> open;
        for (size_t i = 0; i < n; ++i) {
            const Ctrl c = ctrlOf(cps[i]);
            if (c == Ctrl::LRI || c == Ctrl::RLI || c == Ctrl::FSI) {
                open.push_back(i);
            } else if (c == Ctrl::PDI) {
                if (!open.empty()) {
                    const size_t m = open.back();
                    open.pop_back();
                    st[m].match = static_cast<int>(i);
                    st[i].match = static_cast<int>(m);
                }
            }
        }
    }

    // P2/P3：第一个强字符决定段方向。按规范要跳过隔离内容——隔离里的方向属于它自己，
    // 不然 "\u2068אב\u2069 x" 会被内容里的希伯来文带成 RTL 段。
    if (baseLevel < 0) {
        baseLevel = 0;
        for (size_t i = 0; i < n; ++i) {
            if (st[i].orig == BidiClass::L) {
                baseLevel = 0;
                break;
            }
            if (st[i].orig == BidiClass::R || st[i].orig == BidiClass::AL) {
                baseLevel = 1;
                break;
            }
            const Ctrl c = ctrlOf(cps[i]);
            if ((c == Ctrl::LRI || c == Ctrl::RLI || c == Ctrl::FSI) && st[i].match >= 0) {
                i = static_cast<size_t>(st[i].match);   // 跳过整段隔离内容
            }
        }
    }
    out.baseLevel = baseLevel;
    out.rtl = (baseLevel & 1) != 0;

    // ---- X1–X8：嵌入级别、覆盖状态
    int curLevel = baseLevel;
    int curOverride = -1;
    std::vector<StackEntry> stack{{baseLevel, -1, false, false}};
    int overflowIsolate = 0;
    int overflowEmbedding = 0;

    for (size_t i = 0; i < n; ++i) {
        CharState& s = st[i];
        const uint32_t cp = cps[i];
        const Ctrl c = ctrlOf(cp);

        switch (c) {
        case Ctrl::LRE:
        case Ctrl::RLE:
        case Ctrl::LRO:
        case Ctrl::RLO: {
            s.removed = true;
            s.level = static_cast<uint8_t>(curLevel);
            const bool rtl = (c == Ctrl::RLE || c == Ctrl::RLO);
            const int newLevel = rtl ? nextOdd(curLevel) : nextEven(curLevel);
            const bool ok = overflowIsolate == 0 && overflowEmbedding == 0 &&
                            static_cast<int>(stack.size()) < kMaxDepth && newLevel <= kMaxLevel;
            if (ok) {
                const int ov = (c == Ctrl::LRO) ? 0 : (c == Ctrl::RLO ? 1 : -1);
                stack.push_back(StackEntry{newLevel, ov, false, false});
                curLevel = newLevel;
                curOverride = ov;
            } else {
                ++overflowEmbedding;
                stack.push_back(StackEntry{curLevel, -1, false, true});
            }
            break;
        }
        case Ctrl::PDF: {
            s.removed = true;
            s.level = static_cast<uint8_t>(curLevel);
            if (overflowIsolate > 0) break;   // 溢出隔离内的 PDF 直接忽略
            if (stack.size() <= 1) break;
            if (stack.back().isolate) break;  // PDF 不关隔离
            if (stack.back().overflow) --overflowEmbedding;
            stack.pop_back();
            curLevel = stack.back().level;
            curOverride = stack.back().override;
            s.level = static_cast<uint8_t>(curLevel);
            break;
        }
        case Ctrl::LRI:
        case Ctrl::RLI:
        case Ctrl::FSI: {
            s.isoInit = true;
            s.type = BidiClass::ON;   // X5a/X5b/X5c：在父序列里就是个中性
            s.level = static_cast<uint8_t>(curLevel);
            int dirLevel;
            if (c == Ctrl::FSI) {
                // FSI：看自己内容里的第一个强字符决定方向（跳过更内层的隔离）
                bool rtl = (baseLevel & 1) != 0;
                const int end = s.match >= 0 ? s.match : static_cast<int>(n);
                for (int k = static_cast<int>(i) + 1; k < end; ++k) {
                    const Ctrl inner = ctrlOf(cps[k]);
                    if (inner == Ctrl::LRI || inner == Ctrl::RLI || inner == Ctrl::FSI) {
                        if (st[k].match >= 0) k = st[k].match;   // 跳过内层隔离内容
                        continue;
                    }
                    const BidiClass t = bidiClassOf(cps[k]);
                    if (t == BidiClass::L) {
                        rtl = false;
                        break;
                    }
                    if (t == BidiClass::R || t == BidiClass::AL) {
                        rtl = true;
                        break;
                    }
                }
                dirLevel = rtl ? nextOdd(curLevel) : nextEven(curLevel);
            } else {
                dirLevel = (c == Ctrl::RLI) ? nextOdd(curLevel) : nextEven(curLevel);
            }
            const bool ok = overflowIsolate == 0 && overflowEmbedding == 0 &&
                            static_cast<int>(stack.size()) < kMaxDepth && dirLevel <= kMaxLevel;
            if (ok) {
                stack.push_back(StackEntry{dirLevel, -1, true, false});
                curLevel = dirLevel;
                curOverride = -1;
            } else {
                ++overflowIsolate;
                stack.push_back(StackEntry{curLevel, -1, true, true});
            }
            break;
        }
        case Ctrl::PDI: {
            s.pdi = true;
            s.type = BidiClass::ON;
            if (overflowIsolate > 0) {
                --overflowIsolate;
            } else {
                // 关掉孤立内部没闭合的嵌入，再弹掉孤立本身
                while (stack.size() > 1 && !stack.back().isolate) {
                    if (stack.back().overflow) --overflowEmbedding;
                    stack.pop_back();
                }
                if (stack.size() > 1) stack.pop_back();
                curLevel = stack.back().level;
                curOverride = stack.back().override;
            }
            s.level = static_cast<uint8_t>(curLevel);   // X6a：与发起者同级别
            break;
        }
        default:
            break;
        }
        if (c != Ctrl::None) continue;

        if (s.orig == BidiClass::B) {
            // X8：段落分隔把嵌入状态复位（我们按"整串一段"处理，级别归段级别即可）
            s.level = static_cast<uint8_t>(baseLevel);
            stack.resize(1);
            stack[0] = StackEntry{baseLevel, -1, false, false};
            curLevel = baseLevel;
            curOverride = -1;
            overflowIsolate = 0;
            overflowEmbedding = 0;
            continue;
        }
        if (s.orig == BidiClass::BN) {
            s.removed = true;
            s.level = static_cast<uint8_t>(curLevel);
            continue;
        }
        s.level = static_cast<uint8_t>(curLevel);
        s.type = (curOverride < 0) ? s.orig : (curOverride == 0 ? BidiClass::L : BidiClass::R);
    }

    // ---- X9/X10：先排掉 BN 与显式嵌入符，再按级别切"级别运行"，按隔离配对连成序列
    std::vector<size_t> active;
    active.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        if (!st[i].removed) active.push_back(i);
    }
    if (active.empty()) {
        for (size_t i = 0; i < n; ++i) out.levels[i] = st[i].level;
        return out;
    }

    struct Run {
        size_t begin;
        size_t end;
    };
    std::vector<Run> runs;
    for (size_t k = 0; k < active.size();) {
        size_t k2 = k + 1;
        while (k2 < active.size() && st[active[k2]].level == st[active[k]].level) ++k2;
        runs.push_back(Run{k, k2});
        k = k2;
    }
    std::vector<int> runOfChar(n, -1);
    for (size_t r = 0; r < runs.size(); ++r) {
        for (size_t k = runs[r].begin; k < runs[r].end; ++k) runOfChar[active[k]] = static_cast<int>(r);
    }
    std::vector<int> nextRun(runs.size(), -1);
    std::vector<bool> hasPrev(runs.size(), false);
    for (size_t r = 0; r < runs.size(); ++r) {
        const size_t last = active[runs[r].end - 1];
        if (!st[last].isoInit || st[last].match < 0) continue;
        const int rr = runOfChar[static_cast<size_t>(st[last].match)];
        if (rr < 0) continue;
        // 只有"配对的 PDI 正好是该运行的首字符"才成立（X10 的连法）
        if (active[runs[static_cast<size_t>(rr)].begin] != static_cast<size_t>(st[last].match)) continue;
        nextRun[r] = rr;
        hasPrev[static_cast<size_t>(rr)] = true;
    }

    std::vector<bool> visited(runs.size(), false);
    for (size_t r0 = 0; r0 < runs.size(); ++r0) {
        if (hasPrev[r0] || visited[r0]) continue;
        std::vector<size_t> seq;
        for (int r = static_cast<int>(r0); r >= 0 && !visited[static_cast<size_t>(r)];
             r = nextRun[static_cast<size_t>(r)]) {
            visited[static_cast<size_t>(r)] = true;
            for (size_t k = runs[static_cast<size_t>(r)].begin; k < runs[static_cast<size_t>(r)].end; ++k) {
                seq.push_back(active[k]);
            }
            if (nextRun[static_cast<size_t>(r)] < 0) break;
        }
        if (seq.empty()) continue;

        const int seqLevel = st[seq.front()].level;
        // sos/eos：取"前/后一个有效字符的级别"与本序列级别里较大的那个的方向
        int prevLevel = baseLevel;
        for (size_t i = seq.front(); i-- > 0;) {
            if (st[i].removed) continue;
            prevLevel = st[i].level;
            break;
        }
        int nextLevel = baseLevel;
        for (size_t i = seq.back() + 1; i < n; ++i) {
            if (st[i].removed) continue;
            nextLevel = st[i].level;
            break;
        }
        const BidiClass sos = (std::max(seqLevel, prevLevel) & 1) ? BidiClass::R : BidiClass::L;
        const BidiClass eos = (std::max(seqLevel, nextLevel) & 1) ? BidiClass::R : BidiClass::L;

        resolveWeak(st, seq, sos);
        resolveBrackets(st, seq, cps, sos);
        resolveNeutralAndLevels(st, seq, sos, eos, seqLevel);
    }

    // ---- L1：段分隔符、段尾空白（含隔离符）归段级别
    for (size_t i = 0; i < n; ++i) {
        if (st[i].orig == BidiClass::B || st[i].orig == BidiClass::S) {
            st[i].level = static_cast<uint8_t>(baseLevel);
        }
    }
    for (size_t i = n; i-- > 0;) {
        const bool whiteish = st[i].orig == BidiClass::WS || st[i].orig == BidiClass::B ||
                              st[i].orig == BidiClass::S || st[i].isoInit || st[i].pdi;
        if (!whiteish) break;
        st[i].level = static_cast<uint8_t>(baseLevel);
    }

    // 被移除的控制符跟着前一个有效字符走（不参与重排，也不占位）
    uint8_t last = static_cast<uint8_t>(baseLevel);
    for (size_t i = 0; i < n; ++i) {
        if (st[i].removed) {
            st[i].level = last;
        } else {
            last = st[i].level;
        }
    }

    for (size_t i = 0; i < n; ++i) out.levels[i] = st[i].level;
    return out;
}

std::vector<size_t> bidiVisualOrder(const std::vector<uint8_t>& levels) {
    std::vector<size_t> order(levels.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    if (levels.empty()) return order;

    uint8_t maxLevel = 0;
    uint8_t minOdd = 255;
    for (uint8_t v : levels) {
        maxLevel = std::max(maxLevel, v);
        if ((v & 1) && v < minOdd) minOdd = v;
    }
    if (minOdd == 255) return order;  // 全 LTR，不用动

    // L2：从最高级往下，把"级别 ≥ 当前级"的连续段反转
    for (int lvl = maxLevel; lvl >= static_cast<int>(minOdd); --lvl) {
        size_t i = 0;
        while (i < order.size()) {
            if (levels[order[i]] < lvl) {
                ++i;
                continue;
            }
            size_t j = i;
            while (j < order.size() && levels[order[j]] >= lvl) ++j;
            std::reverse(order.begin() + static_cast<std::ptrdiff_t>(i),
                         order.begin() + static_cast<std::ptrdiff_t>(j));
            i = j;
        }
    }
    return order;
}

} // namespace nfont
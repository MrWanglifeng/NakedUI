#include "nakedui/graphics/font.h"

#include "nfont/bidi.h"
#include "nfont/linebreak.h"
#include "raster/text_tuning.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <list>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace nui {

// 引擎没实现 decoration() 时的兜底：按 ascent 推一套比例（下划线 -0.12ascent 粗 6%，
// 删除线穿在 -0.32ascent），保证任何后端画出来的下划线都不是贴死的 1px。
TextDecoration FontEngine::decoration(FontId id) {
    TextDecoration d;
    const int asc = ascent(id);
    const float em = asc > 0 ? static_cast<float>(asc) : 12.f;
    d.underlineThickness = std::max(1.f, std::round(em * 0.06f));
    d.underlinePosition = -std::round(em * 0.14f);
    d.strikeoutSize = d.underlineThickness;
    d.strikeoutPosition = -std::round(em * 0.34f);
    return d;
}

namespace {
FontEngine* g_engine = nullptr;
std::atomic<std::uint64_t> g_engineGeneration{0};

// ---- 排版缓存：布局结果（含插入点表）按"引擎代号 + 字体 + 落笔尺寸 + 标志 + 文字"缓存 ----
// 一帧里同一段文字常被排两遍（量尺寸 + 画），整形 + bidi + 断行都不便宜。
//
// 键用 128 位哈希而不是原文字符串：一篇 10KB 的正文如果整串做键，256 条缓存光键就 2.5MB，
// 而且每次查找都要比一遍长串。这里换成两组不同种子的 64 位哈希 + 长度，定长 32 字节，
// 碰撞概率按生日界算在 2^64 条量级上才有意义，实际用量下不可能撞。
struct LayoutKey {
    std::uint64_t hi = 0;
    std::uint64_t lo = 0;
    std::uint64_t gen = 0;     // 引擎代号：换引擎后 FontId 会重编号
    std::uint32_t fontId = 0;
    std::uint32_t textLen = 0;
    std::int32_t measure = 0;  // 横排=最大宽度，竖排=最大高度
    std::uint8_t flags = 0;    // bit0 wrap / bit1 subpixel / bit2 vertical

    bool operator==(const LayoutKey& o) const {
        return hi == o.hi && lo == o.lo && gen == o.gen && fontId == o.fontId && textLen == o.textLen &&
               measure == o.measure && flags == o.flags;
    }
};

struct LayoutKeyHash {
    std::size_t operator()(const LayoutKey& k) const {
        std::uint64_t h = k.lo * 0x9E3779B97F4A7C15ull;
        h ^= k.hi + 0x165667B19E3779F9ull + (h << 6) + (h >> 2);
        h ^= (static_cast<std::uint64_t>(k.measure) << 32) ^ k.fontId ^ (static_cast<std::uint64_t>(k.flags) << 40);
        return static_cast<std::size_t>(h ^ (h >> 29));
    }
};

// FNV-1a 64：够快、无依赖，两遍不同种子就是 128 位
std::uint64_t hashText(const char* p, std::size_t n, std::uint64_t seed) {
    std::uint64_t h = seed;
    for (std::size_t i = 0; i < n; ++i) {
        h ^= static_cast<unsigned char>(p[i]);
        h *= 0x100000001B3ull;
    }
    return h;
}

LayoutKey makeLayoutKey(FontId id, int measure, bool wrap, bool vertical, const std::string& text) {
    LayoutKey k;
    k.gen = g_engineGeneration.load();
    k.fontId = static_cast<std::uint32_t>(id);
    k.textLen = static_cast<std::uint32_t>(text.size());
    k.measure = measure;
    k.flags = static_cast<std::uint8_t>((wrap ? 1u : 0u) | (textTuning().subpixel ? 2u : 0u) | (vertical ? 4u : 0u) |
                                        ((g_engine && g_engine->hintsPixels()) ? 8u : 0u));
    k.hi = hashText(text.data(), text.size(), 0xCBF29CE484222325ull);
    k.lo = hashText(text.data(), text.size(), 0x9E3779B97F4A7C15ull);
    return k;
}

struct LayoutCacheEntry {
    std::shared_ptr<const TextLayout> layout;
    std::list<LayoutKey>::iterator lru;
};

struct LayoutCache {
    std::mutex mu;
    std::size_t capacity = 256;
    std::size_t bytes = 0;
    std::size_t hits = 0;
    std::size_t misses = 0;
    std::list<LayoutKey> order;  // 最近使用在前
    std::unordered_map<LayoutKey, LayoutCacheEntry, LayoutKeyHash> map;
};

LayoutCache& layoutCache() {
    static LayoutCache c;
    return c;
}

std::size_t layoutBytes(const TextLayout& l) {
    std::size_t n = sizeof(TextLayout);
    for (const TextLine& line : l.lines) {
        n += sizeof(TextLine) + line.glyphs.size() * sizeof(PlacedGlyph) + line.carets.size() * sizeof(TextCaret);
    }
    return n;
}
} // namespace

FontEngine* fontEngine() { return g_engine; }
std::uint64_t fontEngineGeneration() { return g_engineGeneration.load(); }
void setFontEngine(FontEngine* engine) {
    if (g_engine == engine) return;
    g_engine = engine;
    // 换引擎后 FontId 会从头编号，旧缓存全部作废
    ++g_engineGeneration;
    clearLayoutCache();
}

Font::Font(const FontSpec& spec, float scale) : scale_(scale), spec_(spec) {
    FontEngine* fe = fontEngine();
    if (!fe) return;
    id_ = fe->createFont(spec, scale);
    if (id_ != 0) {
        lineHeight_ = fe->lineHeight(id_);
        ascent_ = fe->ascent(id_);
    }
}

std::vector<uint32_t> decodeUtf8(const std::string& s) {
    std::vector<uint32_t> out;
    out.reserve(s.size());
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        const unsigned char b = static_cast<unsigned char>(s[i]);
        uint32_t cp = 0;
        int extra = 0;
        if (b < 0x80) {
            cp = b;
        } else if ((b & 0xE0) == 0xC0) {
            cp = b & 0x1F;
            extra = 1;
        } else if ((b & 0xF0) == 0xE0) {
            cp = b & 0x0F;
            extra = 2;
        } else if ((b & 0xF8) == 0xF0) {
            cp = b & 0x07;
            extra = 3;
        } else {
            ++i;
            continue;
        }
        if (i + static_cast<size_t>(extra) >= n) break;
        bool ok = true;
        for (int k = 1; k <= extra; ++k) {
            const unsigned char c = static_cast<unsigned char>(s[i + static_cast<size_t>(k)]);
            if ((c & 0xC0) != 0x80) {
                ok = false;
                break;
            }
            cp = (cp << 6) | (c & 0x3F);
        }
        if (!ok) {
            ++i;
            continue;
        }
        i += static_cast<size_t>(extra) + 1;
        out.push_back(cp);
    }
    return out;
}

// ---- UTF-16 换算（#49）----
// 内核一律用码点/UTF-8 字节做下标，但 Win32 的插入符、IME 组合串、EDIT 控件消息全按
// UTF-16 码元计：一个 emoji 在内核是 1 个码点，到 Win32 就是 2 个。这里做双向换算。
// 约定：越界夹紧到两端；落在代理对中间统一归到该码点起点（和 Win32 光标行为一致）。

namespace {

// 走一遍 UTF-8，返回每个码点的起始字节与 UTF-16 长度
struct Utf8Step {
    size_t byte = 0;
    size_t bytes = 0;
    uint32_t cp = 0;
};

bool nextStep(const std::string& s, size_t& i, Utf8Step& st) {
    const size_t n = s.size();
    if (i >= n) return false;
    const unsigned char b = static_cast<unsigned char>(s[i]);
    int extra = 0;
    uint32_t cp = 0;
    if (b < 0x80) {
        cp = b;
    } else if ((b & 0xE0) == 0xC0) {
        cp = b & 0x1F;
        extra = 1;
    } else if ((b & 0xF0) == 0xE0) {
        cp = b & 0x0F;
        extra = 2;
    } else if ((b & 0xF8) == 0xF0) {
        cp = b & 0x07;
        extra = 3;
    } else {
        st = Utf8Step{i, 1, b};  // 非法起始字节：按 1 字节吞掉，保证不卡死
        ++i;
        return true;
    }
    if (i + static_cast<size_t>(extra) >= n) {
        st = Utf8Step{i, n - i, b};
        i = n;
        return true;
    }
    for (int k = 1; k <= extra; ++k) {
        const unsigned char c = static_cast<unsigned char>(s[i + static_cast<size_t>(k)]);
        if ((c & 0xC0) != 0x80) {
            st = Utf8Step{i, 1, b};
            ++i;
            return true;
        }
        cp = (cp << 6) | (c & 0x3F);
    }
    st.byte = i;
    st.bytes = static_cast<size_t>(extra) + 1;
    st.cp = cp;
    i += st.bytes;
    return true;
}

} // namespace

std::size_t utf16Length(const std::string& utf8) {
    std::size_t units = 0;
    std::size_t i = 0;
    Utf8Step st;
    while (nextStep(utf8, i, st)) units += st.cp > 0xFFFF ? 2 : 1;
    return units;
}

std::size_t utf8ByteToUtf16(const std::string& utf8, std::size_t byteOffset) {
    std::size_t units = 0;
    std::size_t i = 0;
    Utf8Step st;
    while (nextStep(utf8, i, st)) {
        if (st.byte >= byteOffset) break;
        units += st.cp > 0xFFFF ? 2 : 1;
    }
    return units;
}

std::size_t utf16ToUtf8Byte(const std::string& utf8, std::size_t utf16Offset) {
    std::size_t units = 0;
    std::size_t i = 0;
    Utf8Step st;
    while (nextStep(utf8, i, st)) {
        const std::size_t step = st.cp > 0xFFFF ? 2 : 1;
        if (units + step > utf16Offset) return st.byte;  // 落在代理对中间 → 归到码点起点
        units += step;
        if (units == utf16Offset) return st.byte + st.bytes;
    }
    return utf8.size();
}

int utf16ToCodepoint(const std::string& utf8, size_t utf16Offset) {
    const std::size_t byte = utf16ToUtf8Byte(utf8, utf16Offset);
    int count = 0;
    std::size_t i = 0;
    Utf8Step st;
    while (nextStep(utf8, i, st)) {
        if (st.byte >= byte) break;
        ++count;
    }
    return count;
}

std::size_t codepointToUtf16(const std::string& utf8, int codepointIndex) {
    if (codepointIndex <= 0) return 0;
    std::size_t units = 0;
    std::size_t i = 0;
    int index = 0;
    Utf8Step st;
    while (nextStep(utf8, i, st)) {
        if (index >= codepointIndex) break;
        units += st.cp > 0xFFFF ? 2 : 1;
        ++index;
    }
    return units;
}

namespace {

bool isCjk(uint32_t cp) {
    return (cp >= 0x2E80 && cp <= 0x9FFF) || (cp >= 0xAC00 && cp <= 0xD7AF) || (cp >= 0xF900 && cp <= 0xFAFF) ||
           (cp >= 0xFF00 && cp <= 0xFFEF) || (cp >= 0x20000 && cp <= 0x2FA1F);
}

bool isSpaceCp(uint32_t cp) { return cp == ' ' || cp == '\t'; }

// 不可见控制符：双向嵌入/隔离标记、方向符号、软连字符、零宽字符、BOM。
// 它们在字体里没有字形，直接送去取字形只会画成 .notdef 方块，排版时要整段跳过。
bool isInvisibleCp(uint32_t cp) {
    if (cp >= 0x202A && cp <= 0x202E) return true;  // LRE/RLE/PDF/LRO/RLO
    if (cp >= 0x2066 && cp <= 0x2069) return true;  // LRI/RLI/FSI/PDI
    if (cp == 0x200E || cp == 0x200F || cp == 0x061C) return true;  // LRM/RLM/ALM
    if (cp == 0x200B || cp == 0x00AD) return true;   // ZWSP / 软连字符
    if (cp >= 0x2060 && cp <= 0x2064) return true;   // word joiner 等
    if (cp == 0xFEFF) return true;                   // BOM / 零宽不换行空格
    return false;
}

} // namespace

TextLayout layoutText(const std::string& utf8, const Font& font, int maxWidth, bool wrap) {
    TextLayout out;
    FontEngine* fe = fontEngine();
    const int lh = font.lineHeight() > 0 ? font.lineHeight() : 14;
    if (!fe || !font.valid()) {
        out.height = lh;
        return out;
    }
    const FontId id = font.id();

    // 缓存键：引擎代号 + 字体 + 宽度 + 换行/竖排标志 + 影响落笔的 tuning（亚像素），文字走哈希
    const LayoutKey cacheKey = makeLayoutKey(id, maxWidth, wrap, false, utf8);
    {
        LayoutCache& cache = layoutCache();
        std::lock_guard<std::mutex> lock(cache.mu);
        if (cache.capacity > 0) {
            auto it = cache.map.find(cacheKey);
            if (it != cache.map.end()) {
                cache.order.splice(cache.order.begin(), cache.order, it->second.lru);
                ++cache.hits;
                return *it->second.layout;  // 拷贝出去：调用方可以随便改
            }
            ++cache.misses;
        }
    }
    const std::vector<uint32_t> cps = decodeUtf8(utf8);

    // 亚像素：pen 用 float 累加，落笔位置拆成"整数像素 + 1/4 像素相位"。
    // 高端 DPI 缩放（125%/150%）下步进不是整数，取整会让字距在 6/7 px 之间跳。
    // textTuning().subpixel 关掉时退化为整数落笔：边缘最干净，代价是字距轻微抖动。
    const bool subpixel = textTuning().subpixel && !fe->hintsPixels();
    auto placeAt = [subpixel](float pos) {
        PlacedGlyph g;
        if (!subpixel) {
            g.x = static_cast<int>(std::lround(pos));
            g.sp = 0;
            return g;
        }
        int xi = static_cast<int>(std::floor(pos));
        int sp = static_cast<int>(std::lround((pos - static_cast<float>(xi)) * 4.f));
        if (sp >= 4) {
            ++xi;
            sp = 0;
        }
        if (sp < 0) sp = 0;
        g.x = xi;
        g.sp = sp;
        return g;
    };
    auto fracOf = [](const PlacedGlyph& g) { return static_cast<float>(g.x) + static_cast<float>(g.sp) * 0.25f; };

    // 断行机会（UAX#14）与双向级别（UAX#9）：单元 = 两个断点之间的内容。
    // 这样中文的「，。」自然被粘在前一个字上（行首禁则），「（《」粘住后文（行尾禁则），
    // 拉丁单词内部也不会被拆开——都不再靠 isCjk() 猜。
    const std::vector<bool> canBreak = nfont::lineBreakOpportunities(cps);
    const nfont::BidiResult bidi = nfont::bidiResolve(cps);
    out.rtl = bidi.rtl;
    const std::vector<uint8_t> levels = bidi.levels;

    // 一个断行单元内部也可能跨双向级别（"2026 " 数字是 2 级、空格是 1 级），
    // 所以单元里存的是"按级别切好的子段"，L2 重排作用在子段上。
    struct Slot {
        PlacedGlyph g;
        int index = 0;  // 该字形首字符的逻辑码位下标（连字取首字符）
    };
    struct Sub {
        std::vector<Slot> glyphs;  // 局部坐标（本段起点为 0，逻辑顺序）
        float widthF = 0.f;
        uint8_t level = 0;
        bool space = false;  // 纯空格（换行时行尾要丢掉）
    };
    struct Unit {
        std::vector<Sub> subs;
        float widthF = 0.f;
        int width = 0;
        bool hardBreak = false;
        int first = 0;  // 单元首字符的逻辑下标
    };
    std::vector<Unit> units;
    units.reserve(cps.size() + 4);

    size_t i = 0;
    while (i < cps.size()) {
        const uint32_t cp = cps[i];
        if (cp == '\r') {
            ++i;
            continue;
        }
        if (cp == '\n') {
            Unit u;
            u.hardBreak = true;
            u.first = static_cast<int>(i) + 1;
            units.push_back(std::move(u));
            ++i;
            continue;
        }
        // 单元 = [i, j)：j 是下一个断点位置（断点即"可以在它之前断行"）
        size_t j = i + 1;
        while (j < cps.size() && !canBreak[j] && cps[j] != '\n' && cps[j] != '\r') ++j;

        Unit u;
        u.first = static_cast<int>(i);
        size_t a = i;
        while (a < j) {
            const uint8_t lv = levels.empty() ? 0 : levels[a];
            size_t b = a + 1;
            while (b < j && (levels.empty() ? 0 : levels[b]) == lv) ++b;

            Sub sub;
            sub.level = lv;
            sub.space = (b - a == 1) && isSpaceCp(cps[a]);
            // 本段里真正要画的码位：跳过不可见控制符（否则是 .notdef 方块），
            // 并按 L4 把"奇数级别"的括号/箭头换成镜像字符（"(" → ")"）。
            std::vector<size_t> keep;
            keep.reserve(b - a);
            std::vector<uint32_t> run;
            run.reserve(b - a);
            for (size_t k = a; k < b; ++k) {
                if (isInvisibleCp(cps[k])) continue;
                keep.push_back(k);
                run.push_back((lv & 1) != 0 ? nfont::bidiMirror(cps[k]) : cps[k]);
            }
            // 段里没有 CJK 就交给引擎整形（连字/字距/附标）；有 CJK 就逐字排，
            // 混排段（"中文，"）逐字反而更稳，标点自带字宽。
            bool hasCjk = false;
            for (uint32_t c : run) {
                if (isCjk(c)) {
                    hasCjk = true;
                    break;
                }
            }
            std::vector<ShapedGlyph> shaped;
            bool shapedOk = false;
            if (!hasCjk && run.size() > 1 && fe->shapeRun(id, run.data(), run.size(), shaped) && !shaped.empty()) {
                shapedOk = true;
                // 整形后字形数可能与码位数不同（fi→ﬁ 连字、一个字符拆多形）。逻辑下标不能按
                // "第几个字形"直接对，用"逐字符推进的累计位置"反查：字形起点落在哪个字符的
                // 起点区间，就归哪个字符（连字归首字符，零宽附标归基字符）。
                std::vector<float> charX;
                charX.reserve(run.size());
                float acc = 0.f;
                for (uint32_t c : run) {
                    charX.push_back(acc);
                    acc += fe->advanceF(id, fe->glyph(id, c));
                }
                for (const ShapedGlyph& sg : shaped) {
                    Slot slot;
                    slot.g = placeAt(sg.x);
                    slot.g.glyph = sg.glyph;
                    slot.g.y = static_cast<int>(std::lround(sg.y));
                    std::size_t best = 0;
                    float bestD = 1e9f;
                    for (std::size_t k = 0; k < charX.size(); ++k) {
                        const float d = std::fabs(charX[k] - sg.x);
                        if (d < bestD) {
                            bestD = d;
                            best = k;
                        }
                    }
                    slot.index = static_cast<int>(keep[best]);
                    sub.glyphs.push_back(slot);
                }
                // 宽度取"最后一个字形原点 + 它的推进"，附标这类零推进字形不会把行宽算小
                sub.widthF = shaped.back().x + shaped.back().advance;
            }
            if (!shapedOk) {
                float penF = 0.f;
                for (size_t t = 0; t < run.size(); ++t) {
                    const GlyphId g = fe->glyph(id, run[t]);
                    Slot slot;
                    slot.g = placeAt(penF);
                    slot.g.glyph = g;
                    slot.index = static_cast<int>(keep[t]);
                    sub.glyphs.push_back(slot);
                    penF += fe->advanceF(id, g);
                }
                sub.widthF = penF;
            }
            u.widthF += sub.widthF;
            u.subs.push_back(std::move(sub));
            a = b;
        }
        u.width = static_cast<int>(std::lround(u.widthF));
        units.push_back(std::move(u));
        i = j;
    }

    TextLine cur;
    std::vector<Sub> curSubs;
    float curWF = 0.f;
    int curW = 0;
    int curStart = 0;

    // 把当前行的子段按双向级别重排成视觉顺序，然后附到 cur
    auto settle = [&](bool wrapBreak) {
        // 行尾空格（wrap 断行造成）不参与宽度，否则右对齐会凭空多出半格
        if (wrapBreak) {
            while (!curSubs.empty() && curSubs.back().space) {
                curWF -= curSubs.back().widthF;
                curSubs.pop_back();
            }
        }
        std::vector<uint8_t> slevels(curSubs.size());
        for (size_t k = 0; k < curSubs.size(); ++k) slevels[k] = curSubs[k].level;
        const std::vector<size_t> order = nfont::bidiVisualOrder(slevels);

        float penF = 0.f;
        cur.carets.clear();
        cur.start = curStart;
        for (size_t oi : order) {
            const Sub& sub = curSubs[oi];
            const bool rtlRun = (sub.level & 1) != 0;
            if (!rtlRun) {
                for (size_t k = 0; k < sub.glyphs.size(); ++k) {
                    const Slot& s = sub.glyphs[k];
                    const float x0 = penF + fracOf(s.g);
                    PlacedGlyph pg = placeAt(x0);
                    pg.glyph = s.g.glyph;
                    pg.y = s.g.y;
                    cur.glyphs.push_back(pg);
                    // 字形左边界 = 该字符之前，右边界 = 之后
                    cur.carets.push_back({x0, 0.f, s.index});
                    const float x1 = (k + 1 < sub.glyphs.size()) ? penF + fracOf(sub.glyphs[k + 1].g)
                                                                 : penF + sub.widthF;
                    cur.carets.push_back({x1, 0.f, s.index + 1});
                }
            } else {
                // RTL 子段：逻辑顺序反成视觉顺序，x 位置也要按"从右往左"重算
                for (size_t k = sub.glyphs.size(); k-- > 0;) {
                    const Slot& s = sub.glyphs[k];
                    const float x0 = fracOf(s.g);
                    const float w = (k + 1 < sub.glyphs.size()) ? fracOf(sub.glyphs[k + 1].g) - x0 : sub.widthF - x0;
                    const float left = penF + (sub.widthF - x0 - w);
                    PlacedGlyph pg = placeAt(left);
                    pg.glyph = s.g.glyph;
                    pg.y = s.g.y;
                    cur.glyphs.push_back(pg);
                    // RTL 里视觉左边界对应"这个字符之后"，右边界对应"之前"
                    cur.carets.push_back({left, 0.f, s.index + 1});
                    cur.carets.push_back({left + w, 0.f, s.index});
                }
            }
            penF += sub.widthF;
        }
        if (cur.carets.empty()) {
            cur.carets.push_back({0.f, 0.f, curStart});  // 空行/只含换行：给一个插入点
        } else {
            // 按 x 排序，同一位置只留一个（相邻字形的"右边界/左边界"会重合）
            std::stable_sort(cur.carets.begin(), cur.carets.end(),
                             [](const TextCaret& a, const TextCaret& b) { return a.x < b.x; });
            std::vector<TextCaret> merged;
            merged.reserve(cur.carets.size());
            for (const TextCaret& c : cur.carets) {
                if (!merged.empty() && std::fabs(c.x - merged.back().x) < 0.02f) continue;
                merged.push_back(c);
            }
            cur.carets.swap(merged);
        }
        cur.width = static_cast<int>(std::lround(penF));
        out.width = std::max(out.width, cur.width);
        out.lines.push_back(std::move(cur));
        cur = TextLine();
        curSubs.clear();
        curWF = 0.f;
        curW = 0;
    };

    for (const Unit& u : units) {
        if (u.hardBreak) {
            // 换行符本身不属于任何一行：先结算当前行，再把下一行起点推到换行符之后
            settle(false);
            curStart = u.first;
            continue;
        }
        // 一个"词"比整行还宽（DN150×100、长编号、URL）：按词断行永远放不下，
        // 这时退化成逐字断 —— 窄列里也必须能看到后面的字，而不是一整串溢出格子。
        if (wrap && maxWidth > 0 && u.width > maxWidth && u.widthF > 0.f) {
            for (const Sub& sub : u.subs) {
                for (std::size_t gi = 0; gi < sub.glyphs.size(); ++gi) {
                    const Slot& g = sub.glyphs[gi];
                    const float gx = fracOf(g.g);
                    const float adv = (gi + 1 < sub.glyphs.size()) ? fracOf(sub.glyphs[gi + 1].g) - gx
                                                                  : sub.widthF - gx;
                    if (curW > 0 && curWF + adv > static_cast<float>(maxWidth)) settle(true);
                    Sub one;
                    one.level = sub.level;
                    Slot slot;
                    slot.g = placeAt(0.f);
                    slot.g.glyph = g.g.glyph;
                    slot.g.y = g.g.y;
                    slot.index = g.index;
                    one.glyphs.push_back(slot);
                    one.widthF = adv;
                    if (curSubs.empty()) curStart = g.index;
                    curSubs.push_back(std::move(one));
                    curWF += adv;
                    curW = static_cast<int>(std::lround(curWF));
                }
            }
            continue;
        }
        if (wrap && maxWidth > 0 && curW + u.width > maxWidth && !curSubs.empty()) {
            settle(true);
        }
        if (curSubs.empty()) curStart = u.first;
        for (const Sub& sub : u.subs) curSubs.push_back(sub);
        curWF += u.widthF;
        curW = static_cast<int>(std::lround(curWF));
    }
    settle(false);

    // 回退字形基线补偿：字形来自别的族时，按两边 ascent 之差把整格往下/往上挪，
    // 让不同族的字顶对齐（不补的话中英/emoji 混排会看到基线一跳一跳）。
    if (fe != nullptr) {
        for (TextLine& line : out.lines) {
            for (PlacedGlyph& g : line.glyphs) {
                const int shift = fe->baselineShift(id, g.glyph);
                if (shift != 0) g.y += shift;
            }
        }
    }

    out.height = static_cast<int>(out.lines.size()) * lh;
    out.lineHeight = lh;

    if (layoutCache().capacity > 0) {
        LayoutCache& cache = layoutCache();
        std::lock_guard<std::mutex> lock(cache.mu);
        auto inserted = cache.map.find(cacheKey);
        if (inserted == cache.map.end()) {
            auto shared = std::make_shared<const TextLayout>(out);
            cache.order.push_front(cacheKey);
            cache.bytes += layoutBytes(out);
            cache.map.emplace(cacheKey, LayoutCacheEntry{shared, cache.order.begin()});
            // 超容量按"最久未用"淘汰
            while ((cache.order.size() > cache.capacity || cache.bytes > (16u << 20)) && !cache.order.empty()) {
                const LayoutKey victim = cache.order.back();
                auto vit = cache.map.find(victim);
                if (vit != cache.map.end()) {
                    cache.bytes -= layoutBytes(*vit->second.layout);
                    cache.map.erase(vit);
                }
                cache.order.pop_back();
            }
        }
    }
    return out;
}

void setLayoutCacheCapacity(std::size_t entries) {
    LayoutCache& cache = layoutCache();
    std::lock_guard<std::mutex> lock(cache.mu);
    cache.capacity = entries;
    if (entries == 0) {
        cache.map.clear();
        cache.order.clear();
        cache.bytes = 0;
    }
    while (cache.order.size() > cache.capacity && !cache.order.empty()) {
        const LayoutKey victim = cache.order.back();
        auto vit = cache.map.find(victim);
        if (vit != cache.map.end()) {
            cache.bytes -= layoutBytes(*vit->second.layout);
            cache.map.erase(vit);
        }
        cache.order.pop_back();
    }
}

std::size_t layoutCacheSize() {
    LayoutCache& cache = layoutCache();
    std::lock_guard<std::mutex> lock(cache.mu);
    return cache.map.size();
}

std::size_t layoutCacheHits() {
    LayoutCache& cache = layoutCache();
    std::lock_guard<std::mutex> lock(cache.mu);
    return cache.hits;
}

std::size_t layoutCacheMisses() {
    LayoutCache& cache = layoutCache();
    std::lock_guard<std::mutex> lock(cache.mu);
    return cache.misses;
}

void clearLayoutCache() {
    LayoutCache& cache = layoutCache();
    std::lock_guard<std::mutex> lock(cache.mu);
    cache.map.clear();
    cache.order.clear();
    cache.bytes = 0;
}

// ---- 命中测试与光标/选区 ----

namespace {

int lineHeightOf(const TextLayout& layout) {
    if (layout.lineHeight > 0) return layout.lineHeight;
    if (!layout.lines.empty() && layout.height > 0) {
        return layout.height / static_cast<int>(layout.lines.size());
    }
    return 1;
}

// 行内最近插入点：按 |x - caret.x| 取最近的边界。
int indexNearX(const TextLine& line, float x) {
    if (line.carets.empty()) return line.start;
    std::size_t best = 0;
    float bestD = std::fabs(line.carets[0].x - x);
    for (std::size_t k = 1; k < line.carets.size(); ++k) {
        const float d = std::fabs(line.carets[k].x - x);
        if (d < bestD) {
            bestD = d;
            best = k;
        }
    }
    return line.carets[best].index;
}

// 行内某逻辑下标的位置：优先精确命中；没有（比如连字内部）就取下标最近的那个插入点。
float xOfIndex(const TextLine& line, int index) {
    if (line.carets.empty()) return 0.f;
    const TextCaret* best = &line.carets.front();
    int bestD = std::abs(best->index - index);
    for (const TextCaret& c : line.carets) {
        if (c.index == index) return c.x;
        const int d = std::abs(c.index - index);
        if (d < bestD) {
            bestD = d;
            best = &c;
        }
    }
    return best->x;
}

// 竖排：列内最近插入点（按 |y - caret.y|）
int indexNearY(const TextLine& line, float y) {
    if (line.carets.empty()) return line.start;
    std::size_t best = 0;
    float bestD = std::fabs(line.carets[0].y - y);
    for (std::size_t k = 1; k < line.carets.size(); ++k) {
        const float d = std::fabs(line.carets[k].y - y);
        if (d < bestD) {
            bestD = d;
            best = k;
        }
    }
    return line.carets[best].index;
}

// 竖排：某逻辑下标在列内的纵向位置
float yOfIndex(const TextLine& line, int index) {
    if (line.carets.empty()) return 0.f;
    const TextCaret* best = &line.carets.front();
    int bestD = std::abs(best->index - index);
    for (const TextCaret& c : line.carets) {
        if (c.index == index) return c.y;
        const int d = std::abs(c.index - index);
        if (d < bestD) {
            bestD = d;
            best = &c;
        }
    }
    return best->y;
}

// 竖排：x → 列号（一列宽 = lineHeight）
int columnAt(const TextLayout& layout, float x) {
    if (layout.lines.empty()) return -1;
    const float colW = layout.lineHeight > 0 ? static_cast<float>(layout.lineHeight)
                                             : static_cast<float>(layout.lines.front().width);
    if (colW <= 0.f) return 0;
    int idx = static_cast<int>(std::floor(x / colW));
    if (idx < 0) idx = 0;
    if (idx >= static_cast<int>(layout.lines.size())) idx = static_cast<int>(layout.lines.size()) - 1;
    return idx;
}

} // namespace

int textLineAt(const TextLayout& layout, float y) {
    if (layout.lines.empty()) return -1;
    const int lh = lineHeightOf(layout);
    int idx = static_cast<int>(std::floor(y / static_cast<float>(lh)));
    if (idx < 0) idx = 0;
    if (idx >= static_cast<int>(layout.lines.size())) idx = static_cast<int>(layout.lines.size()) - 1;
    return idx;
}

int hitTestText(const TextLayout& layout, float x, float y) {
    if (layout.vertical) {
        const int ci = columnAt(layout, x);
        if (ci < 0) return 0;
        return indexNearY(layout.lines[static_cast<std::size_t>(ci)], y);
    }
    const int li = textLineAt(layout, y);
    if (li < 0) return 0;
    return indexNearX(layout.lines[static_cast<std::size_t>(li)], x);
}

float caretX(const TextLayout& layout, int index) {
    if (layout.lines.empty()) return 0.f;
    // 找"包含这个下标"的行：最后一个 start <= index 的行
    std::size_t li = 0;
    for (std::size_t k = 0; k < layout.lines.size(); ++k) {
        if (layout.lines[k].start <= index) li = k;
    }
    if (layout.vertical) {
        const float colW = layout.lineHeight > 0 ? static_cast<float>(layout.lineHeight)
                                                 : static_cast<float>(layout.lines[li].width);
        return static_cast<float>(li) * colW;  // 竖排光标横坐标 = 列左边
    }
    return xOfIndex(layout.lines[li], index);
}

float caretY(const TextLayout& layout, int index) {
    if (layout.lines.empty()) return 0.f;
    std::size_t li = 0;
    for (std::size_t k = 0; k < layout.lines.size(); ++k) {
        if (layout.lines[k].start <= index) li = k;
    }
    if (!layout.vertical) return static_cast<float>(li) * lineHeightOf(layout);
    return yOfIndex(layout.lines[li], index);
}

Rect caretRect(const TextLayout& layout, int index) {
    const int lh = lineHeightOf(layout);
    if (layout.lines.empty()) return Rect(0, 0, 1, lh);
    std::size_t li = 0;
    for (std::size_t k = 0; k < layout.lines.size(); ++k) {
        if (layout.lines[k].start <= index) li = k;
    }
    if (layout.vertical) {
        // 竖排光标是横杠：宽度 = 列宽（一列就是字身宽），高 = 2px
        const int colW = layout.lines[li].width > 0 ? layout.lines[li].width : lh;
        const int y = static_cast<int>(std::lround(yOfIndex(layout.lines[li], index)));
        return Rect(static_cast<int>(li) * lh, y, colW, 2);
    }
    const float x = xOfIndex(layout.lines[li], index);
    return Rect(static_cast<int>(std::lround(x)), static_cast<int>(li) * lh, 1, lh);
}

std::vector<Rect> selectionRects(const TextLayout& layout, int begin, int end) {
    std::vector<Rect> rects;
    if (layout.lines.empty() || begin == end) return rects;
    if (begin > end) std::swap(begin, end);
    const int lh = lineHeightOf(layout);
    if (layout.vertical) {
        // 竖排：每列一个竖条，列内从起始字符顶到结束字符底（整列选中就给满列高）
        for (std::size_t k = 0; k < layout.lines.size(); ++k) {
            const TextLine& line = layout.lines[k];
            const int lineStart = line.start;
            const int lineEnd = (k + 1 < layout.lines.size())
                                    ? layout.lines[k + 1].start
                                    : std::max(lineStart + static_cast<int>(line.glyphs.size()), end);
            if (end <= lineStart || begin >= lineEnd) continue;
            // 列底：最后一个插入点的 y（列可能比整块矮）
            float colBottom = 0.f;
            for (const TextCaret& c : line.carets) colBottom = std::max(colBottom, c.y);
            const bool wholeColumn = begin <= lineStart && end >= lineEnd;
            float y0;
            float y1;
            if (wholeColumn) {
                y0 = 0.f;
                y1 = colBottom;
            } else {
                y0 = yOfIndex(line, std::max(begin, lineStart));
                y1 = (end >= lineEnd) ? colBottom : yOfIndex(line, end);
            }
            float top = std::min(y0, y1);
            float bottom = std::max(y0, y1);
            if (bottom - top < 0.5f) bottom = top + 0.5f;
            const int colW = line.width > 0 ? line.width : lh;
            rects.push_back(Rect(static_cast<int>(k) * lh, static_cast<int>(std::floor(top)), colW,
                                 static_cast<int>(std::ceil(bottom - top))));
        }
        return rects;
    }
    for (std::size_t k = 0; k < layout.lines.size(); ++k) {
        const TextLine& line = layout.lines[k];
        const int lineStart = line.start;
        const int lineEnd = (k + 1 < layout.lines.size()) ? layout.lines[k + 1].start
                                                          : std::max(lineStart + static_cast<int>(line.glyphs.size()), end);
        if (end <= lineStart || begin >= lineEnd) continue;
        // 整行被选中时直接给满宽，避免行尾空格/字距让高亮缩进去一块
        const bool wholeLine = begin <= lineStart && end >= lineEnd;
        float x0;
        float x1;
        if (wholeLine) {
            x0 = 0.f;
            x1 = static_cast<float>(line.width);
        } else {
            x0 = xOfIndex(line, std::max(begin, lineStart));
            x1 = xOfIndex(line, std::min(end, lineEnd - 1));
            // 终点的插入点在"最后一个被选中字符之后"：用相邻插入点补齐一格
            if (end >= lineEnd) {
                x1 = static_cast<float>(line.width);
            } else {
                float nx = x1;
                bool found = false;
                for (const TextCaret& c : line.carets) {
                    if (c.index == std::min(end, lineEnd - 1) + 1) {
                        nx = c.x;
                        found = true;
                        break;
                    }
                }
                if (found) x1 = nx;
            }
        }
        float left = std::min(x0, x1);
        float right = std::max(x0, x1);
        if (right - left < 0.5f) right = left + 0.5f;
        rects.push_back(Rect(static_cast<int>(std::floor(left)), static_cast<int>(k) * lh,
                             static_cast<int>(std::ceil(right - left)), lh));
    }
    return rects;
}

TextLayout layoutTextVertical(const std::string& utf8, const Font& font, int maxHeight, bool wrap) {
    TextLayout out;
    out.vertical = true;
    FontEngine* fe = fontEngine();
    const int lh = font.lineHeight() > 0 ? font.lineHeight() : 14;
    if (!fe || !font.valid()) {
        out.width = lh;
        out.height = lh;
        return out;
    }
    const FontId id = font.id();

    const LayoutKey cacheKey = makeLayoutKey(id, maxHeight, wrap, true, utf8);
    {
        LayoutCache& cache = layoutCache();
        std::lock_guard<std::mutex> lock(cache.mu);
        if (cache.capacity > 0) {
            auto it = cache.map.find(cacheKey);
            if (it != cache.map.end()) {
                cache.order.splice(cache.order.begin(), cache.order, it->second.lru);
                ++cache.hits;
                return *it->second.layout;
            }
            ++cache.misses;
        }
    }
    const int colW = lh;  // 一列的宽度就是行高，和横排的"行距"同一个口径

    // 竖排整形：标点/括号替换（vert/vrt2）必须整串过一次 GSUB，否则「，」还是横排那个字形。
    // 只在能整形时用整形结果；引擎不支持就逐字回退（CJK 本来就一字一形）。
    std::vector<uint32_t> cps = decodeUtf8(utf8);
    std::vector<GlyphId> gids;
    gids.reserve(cps.size());
    {
        std::vector<ShapedGlyph> shaped;
        if (!cps.empty() && fe->shapeRunVertical(id, cps.data(), cps.size(), shaped) &&
            shaped.size() == cps.size()) {
            // 竖排整形只关心"换成哪个字形"（vert/vrt2），位置由下面按字高算。
            // 字形数和码位数对不上（连字/多次替换）就整体退回逐字映射，宁可少一次替换也不掉字。
            for (const ShapedGlyph& sg : shaped) gids.push_back(sg.glyph);
        } else {
            for (uint32_t cp : cps) gids.push_back(fe->glyph(id, cp));
        }
    }

    TextLine cur;
    int curH = 0;      // 当前列已用高度
    int maxColH = 0;
    int cols = 0;
    size_t colStartIdx = 0;  // 本列第一个字符的码位下标（空列也要有个插入点）
    auto flush = [&]() {
        cur.width = colW;
        if (cur.carets.empty()) {
            // 空列（"a\n\nb" 的中间那列）：给一个列顶插入点，量高交给 lineHeight
            cur.start = static_cast<int>(colStartIdx);
            cur.carets.push_back({0.f, 0.f, static_cast<int>(colStartIdx)});
        }
        out.lines.push_back(std::move(cur));
        cur = TextLine();
        maxColH = std::max(maxColH, curH);
        curH = 0;
        ++cols;
    };
    auto advOf = [&](GlyphId g) {
        const int a = fe->advanceHeight(id, g);
        return a > 0 ? a : lh;
    };
    auto pushGlyph = [&](GlyphId g, size_t idx) {
        int originY = fe->verticalOrigin(id, g);
        if (originY <= 0) originY = font.ascent();
        PlacedGlyph pg;
        pg.glyph = g;
        // 水平居中：字宽比字身窄时（拉丁、半角标点）居中，CJK 方块字自然就是 0
        pg.x = (colW - fe->advance(id, g)) / 2;
        // 垂直原点落到格子顶边 → 基线在顶边下方 originY 处
        pg.y = curH + originY;
        if (cur.glyphs.empty()) cur.start = static_cast<int>(idx);
        cur.glyphs.push_back(pg);
        // 插入点：列顶 + 本格高（光标是横杠，x 恒为 0 居中不参与命中）
        cur.carets.push_back({0.f, static_cast<float>(curH), static_cast<int>(idx)});
        curH += advOf(g);
        cur.carets.push_back({0.f, static_cast<float>(curH), static_cast<int>(idx) + 1});
    };

    for (size_t i = 0; i < cps.size(); ++i) {
        const uint32_t cp = cps[i];
        if (cp == '\r') continue;
        if (cur.glyphs.empty()) colStartIdx = i;  // 新列从这里开始
        if (cp == '\n') {
            flush();
            continue;
        }
        // 拉丁/数字/半角标点连成一串当"不可拆单元"：竖排里 "DN100"、"6.02" 断在中间
        // 比横排更难看（一列只有几个字宽），先量出整串字高再决定要不要换列。
        size_t runEnd = i + 1;
        if (!isCjk(cp) && !isSpaceCp(cp)) {
            while (runEnd < cps.size() && !isCjk(cps[runEnd]) && !isSpaceCp(cps[runEnd]) &&
                   cps[runEnd] != '\n' && cps[runEnd] != '\r') {
                ++runEnd;
            }
        }
        int runH = 0;
        for (size_t k = i; k < runEnd; ++k) runH += advOf(k < gids.size() ? gids[k] : 0);

        if (wrap && maxHeight > 0 && curH > 0 && curH + runH > maxHeight) flush();
        for (size_t k = i; k < runEnd; ++k) {
            // 单元本身比一列还高（超长编号/URL）：仍然逐字放，至少不会整段消失
            if (wrap && maxHeight > 0 && curH > 0 && curH + advOf(k < gids.size() ? gids[k] : 0) > maxHeight) {
                flush();
            }
            pushGlyph(k < gids.size() ? gids[k] : 0, k);
        }
        i = runEnd - 1;
    }
    flush();

    out.width = cols > 0 ? cols * colW : colW;
    out.height = maxColH > 0 ? maxColH : lh;
    // 竖排的 TextLine 是"列"：命中测试/光标目前只按横排口径实现，这里给出 lineHeight 供量高用。
    out.lineHeight = lh;

    if (layoutCache().capacity > 0) {
        LayoutCache& cache = layoutCache();
        std::lock_guard<std::mutex> lock(cache.mu);
        if (cache.map.find(cacheKey) == cache.map.end()) {
            auto shared = std::make_shared<const TextLayout>(out);
            cache.order.push_front(cacheKey);
            cache.bytes += layoutBytes(out);
            cache.map.emplace(cacheKey, LayoutCacheEntry{shared, cache.order.begin()});
            while ((cache.order.size() > cache.capacity || cache.bytes > (16u << 20)) && !cache.order.empty()) {
                const LayoutKey victim = cache.order.back();
                auto vit = cache.map.find(victim);
                if (vit != cache.map.end()) {
                    cache.bytes -= layoutBytes(*vit->second.layout);
                    cache.map.erase(vit);
                }
                cache.order.pop_back();
            }
        }
    }
    return out;
}

std::vector<uint8_t> subsetFontForText(FontId id, const std::string& utf8, std::string* error) {
    FontEngine* fe = fontEngine();
    if (fe == nullptr) {
        if (error) *error = "没有字体引擎";
        return {};
    }
    // 去重 + 补上 ASCII 可见字符：子集里没有基本字符，界面上一个英文单词就会掉字
    std::vector<uint32_t> cps;
    const std::vector<uint32_t> decoded = decodeUtf8(utf8);
    cps.reserve(decoded.size() + 96);
    for (uint32_t cp : decoded) {
        if (cp != 0x0D && cp != 0x0A) cps.push_back(cp);
    }
    for (uint32_t cp = 0x20; cp < 0x7F; ++cp) cps.push_back(cp);
    std::sort(cps.begin(), cps.end());
    cps.erase(std::unique(cps.begin(), cps.end()), cps.end());
    return fe->subsetFont(id, cps, error);
}

bool registerFontFile(const std::string& path) {
    FontEngine* fe = fontEngine();
    return fe != nullptr && fe->addFontFile(path);
}

bool registerFontMemory(const std::string& tag, std::vector<uint8_t> data) {
    FontEngine* fe = fontEngine();
    return fe != nullptr && fe->addFontMemory(tag, std::move(data));
}

RichTextLayout layoutRichText(const std::vector<TextSpan>& spans, float scale, int maxWidth, bool wrap) {
    RichTextLayout out;
    RichLine line;
    int penX = 0;        // 当前行已用宽度（= 下一个片段接着排的位置）
    bool touched = false;  // 当前行"开过"没有：空行也要占行高，所以不能只看 glyphs

    auto flush = [&]() {
        if (!touched) return;
        out.width = std::max(out.width, line.width);
        out.height += line.lineHeight;
        out.lines.push_back(std::move(line));
        line = RichLine{};
        penX = 0;
        touched = false;
    };

    for (std::size_t si = 0; si < spans.size(); ++si) {
        const TextSpan& s = spans[si];
        if (s.text.empty()) continue;
        const Font font(s.font, scale);
        if (!font.valid()) continue;
        // 片段一律按"整行宽"排，再把首行接到当前行尾、接不下就整段换行。
        //
        // 为什么不按"剩余宽度"排：剩余宽度不够时排版层会把拉丁单词拆成一行一个字，
        // 接完第一个字就变成一串单字竖条（试过，就这么丑）。按整行宽排一次、只判断
        // "首行放不放得下"，语义就是"单词级折行"，而且排版缓存键对所有片段恒定
        // （同字体同文本只排一次），比逐片段算剩余宽度省得多。
        TextLayout l = layoutText(s.text, font, wrap ? maxWidth : -1, wrap);
        if (wrap && penX > 0 && !l.lines.empty() && penX + l.lines[0].width > maxWidth) flush();
        for (std::size_t li = 0; li < l.lines.size(); ++li) {
            if (li > 0) flush();     // 段内换行：另起一行，penX 归零
            const int base = penX;   // 第一条接着当前行排；换行过的 base 恒为 0
            const TextLine& src = l.lines[li];
            for (const PlacedGlyph& g : src.glyphs) {
                RichGlyph rg;
                rg.glyph = g.glyph;
                rg.x = base + g.x;
                rg.sp = g.sp;
                rg.y = g.y;
                rg.span = static_cast<int>(si);
                line.glyphs.push_back(rg);
            }
            line.width = std::max(line.width, base + src.width);
            line.ascent = std::max(line.ascent, font.ascent());
            line.lineHeight = std::max(line.lineHeight, font.lineHeight());
            penX = base + src.width;
            touched = true;
        }
    }
    flush();
    return out;
}

Size measureTextStandalone(const std::string& utf8, const FontSpec& spec, float scale, int maxWidth, int flags) {
    Font f(spec, scale);
    if (!f.valid()) return Size(0, 0);
    // 竖排时 maxWidth 这个参数在语义上是"列高上限"（和 drawText 的 TextVertical 口径一致）
    const bool vertical = (flags & TextVertical) != 0;
    const TextLayout l = vertical ? layoutTextVertical(utf8, f, maxWidth, (flags & TextWordWrap) != 0)
                                  : layoutText(utf8, f, maxWidth, (flags & TextWordWrap) != 0);
    int w = l.width;
    int h = l.height;

    // 装饰线要预留空间：下划线画在基线下方，可能比 descender 还低（雅黑 upem2048 下
    // 下划线底边 = 178+129 单位，比 winDescent 更深），不预留就会被裁掉。
    if ((flags & (TextUnderline | TextStrikeOut)) != 0) {
        FontEngine* fe = fontEngine();
        const TextDecoration d = fe ? fe->decoration(f.id()) : TextDecoration{};
        if (vertical) {
            if ((flags & TextUnderline) != 0) {
                w += std::max(1, static_cast<int>(std::lround(d.underlineThickness)));
            }
        } else {
            const int descent = std::max(0, l.lineHeight - f.ascent());
            if ((flags & TextUnderline) != 0) {
                const int need = static_cast<int>(std::lround(d.underlinePosition + d.underlineThickness)) - descent;
                if (need > 0) h += need;
            }
        }
    }
    return Size(w, h);
}

} // namespace nui
#include "nfont/shape.h"

#include "face_data.h"
#include "gdef_data.h"
#include "gsub_data.h"

#include <algorithm>
#include <mutex>
#include <shared_mutex>

namespace nfont {

namespace {

using detail::ContextRule;
using detail::GsubData;
using detail::IgnoreRules;
using detail::LookupTable;

std::vector<uint32_t> decodeUtf8(const std::string& s) {
    std::vector<uint32_t> out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        const uint8_t c = static_cast<uint8_t>(s[i]);
        uint32_t cp = 0xFFFD;
        size_t len = 1;
        if (c < 0x80) {
            cp = c;
        } else if ((c & 0xE0) == 0xC0) {
            len = 2;
            cp = c & 0x1F;
        } else if ((c & 0xF0) == 0xE0) {
            len = 3;
            cp = c & 0x0F;
        } else if ((c & 0xF8) == 0xF0) {
            len = 4;
            cp = c & 0x07;
        } else {
            len = 1;
        }
        if (len > 1) {
            if (i + len > s.size()) {
                cp = 0xFFFD;
                len = 1;
            } else {
                bool bad = false;
                for (size_t k = 1; k < len; ++k) {
                    const uint8_t cc = static_cast<uint8_t>(s[i + k]);
                    if ((cc & 0xC0) != 0x80) {
                        bad = true;
                        break;
                    }
                    cp = (cp << 6) | (cc & 0x3F);
                }
                if (bad) {
                    cp = 0xFFFD;
                    len = 1;
                }
            }
        }
        out.push_back(cp);
        i += len;
    }
    return out;
}

uint32_t tagFromString(const std::string& s) {
    // OpenType 的 tag 定长 4 字节，不足补空格：语言系统最常见的是 3 字母
    // （"ZHS"/"JAN"/"TRK"），调用方不该被迫写成 "TRK " 这种带尾空格的样
    // 子，所以这里统一补齐。
    if (s.empty() || s.size() > 4) return 0;
    std::string p = s;
    while (p.size() < 4) p += ' ';
    return detail::makeTag(p[0], p[1], p[2], p[3]);
}

void ensureGsub(const detail::FaceData& d) {
    if (d.gsubTried.load(std::memory_order_acquire)) return;
    std::unique_lock<std::shared_mutex> lk(d.mu);
    if (d.gsubTried.load(std::memory_order_acquire)) return;
    const_cast<detail::FaceData&>(d).parseGsub();
}

void ensureGdef(const detail::FaceData& d) {
    if (d.gdefTried.load(std::memory_order_acquire)) return;
    std::unique_lock<std::shared_mutex> lk(d.mu);
    if (d.gdefTried.load(std::memory_order_acquire)) return;
    const_cast<detail::FaceData&>(d).parseGdef();
}

struct Work {
    const GsubData& gsub;
    const detail::GdefData* gdef = nullptr;
    std::size_t substitutions = 0;
    bool usedLigature = false;
    bool usedContext = false;
    bool usedMarkFilter = false;
};

// 前向声明：上下文替换里要递归执行嵌套 lookup
bool applyLookupAt(Work& w, uint16_t lookupIndex, std::vector<ShapedGlyph>& seq, std::size_t pos, int depth);

// 按文本内容猜脚本：CJK 走 hani、假名走 kana、阿拉伯/希伯来走各自脚本，其余走 latn。
// 不猜会踩坑：很多中日字体把 vert/vrt2 只挂在 hani/kana 下，用 latn 查不到；
// 阿拉伯文的 init/medi/fina 也只挂在 arab 下。
uint32_t guessScript(const std::vector<uint32_t>& cps) {
    bool kana = false;
    bool cjk = false;
    bool arab = false;
    bool hebr = false;
    for (uint32_t cp : cps) {
        if ((cp >= 0x3040 && cp <= 0x30FF) || (cp >= 0x31F0 && cp <= 0x31FF)) {
            kana = true;
        } else if ((cp >= 0x3400 && cp <= 0x4DBF) || (cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0xF900 && cp <= 0xFAFF) ||
                   (cp >= 0x20000 && cp <= 0x2FA1F)) {
            cjk = true;
        } else if ((cp >= 0x0600 && cp <= 0x06FF) || (cp >= 0x0750 && cp <= 0x077F) || (cp >= 0x08A0 && cp <= 0x08FF) ||
                   (cp >= 0xFB50 && cp <= 0xFDFF) || (cp >= 0xFE70 && cp <= 0xFEFF)) {
            arab = true;
        } else if (cp >= 0x0590 && cp <= 0x05FF) {
            hebr = true;
        }
    }
    if (kana) return detail::makeTag('k', 'a', 'n', 'a');
    if (cjk) return detail::makeTag('h', 'a', 'n', 'i');
    if (arab) return detail::makeTag('a', 'r', 'a', 'b');
    if (hebr) return detail::makeTag('h', 'e', 'b', 'r');
    return detail::makeTag('l', 'a', 't', 'n');
}

bool inSorted(const std::vector<uint16_t>& set, uint16_t gid) {
    return std::binary_search(set.begin(), set.end(), gid);
}

// 一条规则里"第 i 个输入位"的期望值：fmt1 是 gid、fmt2 是类号、fmt3 是 gid 集合
enum class MatchKind { Gid, Class, Set };

bool valueMatches(const detail::ClassDef& cd, MatchKind kind, uint16_t expected, uint16_t gid) {
    if (kind == MatchKind::Class) return cd.classOf(gid) == expected;
    return expected == gid;
}

// 序列里跳过被 lookupFlag 忽略的字形（mark / base / ligature / 指定 mark 集）
size_t nextActive(const std::vector<ShapedGlyph>& seq, size_t from, const IgnoreRules& ir) {
    while (from < seq.size() && ir.ignores(seq[from].gid)) ++from;
    return from;
}

// 从 pos 往前数 n 个"有效"字形（跳过被忽略的），结果按由近到远排列
bool collectBack(const std::vector<ShapedGlyph>& seq, size_t pos, size_t n, const IgnoreRules& ir,
                 std::vector<size_t>& out) {
    out.clear();
    size_t p = pos;
    while (out.size() < n) {
        if (p == 0) return false;
        --p;
        if (ir.ignores(seq[p].gid)) continue;
        out.push_back(p);
    }
    return true;
}

// 执行 context / chain context：fmt1 逐字形、fmt2 按类、fmt3 coverage 序列
bool applyContextAt(Work& w, const LookupTable& lk, const IgnoreRules& ir, std::vector<ShapedGlyph>& seq,
                    std::size_t pos, int depth) {
    if (depth > 8) return false;

    // 挑候选规则：fmt1 用首字形的 coverage 下标定位规则集；
    // fmt2 的规则集下标是"首字形所属的类号"（不是 coverage 下标，这两者经常不等）；
    // fmt3 靠 inSets[0] 命中。
    std::vector<size_t> candidates;
    if (lk.ruleSets.empty()) {
        for (size_t ri = 0; ri < lk.rules.size(); ++ri) {
            const ContextRule& rule = lk.rules[ri];
            if (rule.inSets.empty()) continue;
            if (!inSorted(rule.inSets[0], seq[pos].gid)) continue;
            candidates.push_back(ri);
        }
    } else {
        const int cov = lk.cov.indexOf(seq[pos].gid);
        if (cov < 0) return false;   // 不在 coverage 里：这条 lookup 不认这个字形
        const size_t setIndex = lk.classBased ? lk.inClass.classOf(seq[pos].gid) : static_cast<size_t>(cov);
        if (setIndex >= lk.ruleSets.size()) return false;
        candidates = lk.ruleSets[setIndex];
    }

    for (size_t ri : candidates) {
        if (ri >= lk.rules.size()) continue;
        const ContextRule& rule = lk.rules[ri];
        const bool setBased = !rule.inSets.empty();
        const MatchKind inKind = setBased ? MatchKind::Set : (lk.classBased ? MatchKind::Class : MatchKind::Gid);

        // 输入序列：matched[0] 是当前位，后续按有效字形逐个推进
        std::vector<size_t> matched;
        matched.push_back(pos);
        const size_t inCount = setBased ? rule.inSets.size() : rule.in.size() + 1;
        size_t cursor = pos;
        bool match = true;
        for (size_t i = 1; i < inCount; ++i) {
            cursor = nextActive(seq, cursor + 1, ir);
            if (cursor >= seq.size()) {
                match = false;
                break;
            }
            const uint16_t gid = seq[cursor].gid;
            if (setBased) {
                if (!inSorted(rule.inSets[i], gid)) {
                    match = false;
                    break;
                }
            } else if (!valueMatches(lk.inClass, inKind, rule.in[i - 1], gid)) {
                match = false;
                break;
            }
            matched.push_back(cursor);
        }
        if (!match) continue;

        // 前置（backtrack[0] 是最近的一个字）
        if (setBased) {
            if (!rule.backSets.empty()) {
                std::vector<size_t> back;
                if (!collectBack(seq, pos, rule.backSets.size(), ir, back)) continue;
                for (size_t i = 0; i < rule.backSets.size(); ++i) {
                    if (!inSorted(rule.backSets[i], seq[back[i]].gid)) {
                        match = false;
                        break;
                    }
                }
                if (!match) continue;
            }
        } else if (!rule.back.empty()) {
            std::vector<size_t> back;
            if (!collectBack(seq, pos, rule.back.size(), ir, back)) continue;
            for (size_t i = 0; i < rule.back.size(); ++i) {
                if (!valueMatches(lk.backClass, inKind, rule.back[i], seq[back[i]].gid)) {
                    match = false;
                    break;
                }
            }
            if (!match) continue;
        }

        // 后置
        if (setBased) {
            if (!rule.aheadSets.empty()) {
                size_t after = matched.back();
                for (size_t i = 0; i < rule.aheadSets.size(); ++i) {
                    after = nextActive(seq, after + 1, ir);
                    if (after >= seq.size() || !inSorted(rule.aheadSets[i], seq[after].gid)) {
                        match = false;
                        break;
                    }
                }
                if (!match) continue;
            }
        } else if (!rule.ahead.empty()) {
            size_t after = matched.back();
            for (size_t i = 0; i < rule.ahead.size(); ++i) {
                after = nextActive(seq, after + 1, ir);
                if (after >= seq.size() || !valueMatches(lk.aheadClass, inKind, rule.ahead[i], seq[after].gid)) {
                    match = false;
                    break;
                }
            }
            if (!match) continue;
        }

        // 命中：按记录依次执行嵌套 lookup（用输入序列里的实际下标）
        w.usedContext = true;
        for (const auto& rec : rule.recs) {
            if (rec.first >= matched.size()) break;
            const size_t at = matched[rec.first];
            if (at >= seq.size()) break;
            applyLookupAt(w, rec.second, seq, at, depth + 1);
        }
        return true;
    }
    return false;
}

bool applyLookupAt(Work& w, uint16_t lookupIndex, std::vector<ShapedGlyph>& seq, std::size_t pos, int depth) {
    if (depth > 8 || pos >= seq.size()) return false;
    if (lookupIndex >= w.gsub.lookups.size()) return false;
    const LookupTable& lk = w.gsub.lookups[lookupIndex];
    if (lk.type == 0) return false;

    IgnoreRules ir;
    ir.gdef = w.gdef;
    ir.flag = lk.flag;
    ir.markSet = lk.markFilteringSet;
    if (ir.ignores(seq[pos].gid)) return false;

    if (lk.type == 5 || lk.type == 6) {
        return applyContextAt(w, lk, ir, seq, pos, depth);
    }

    const int cov = lk.cov.indexOf(seq[pos].gid);
    if (cov < 0) return false;

    switch (lk.type) {
        case 1: {  // Single
            uint16_t gid = 0;
            if (lk.singleDelta) {
                gid = static_cast<uint16_t>(int(seq[pos].gid) + int(lk.delta));
            } else {
                if (static_cast<size_t>(cov) >= lk.singleSubst.size()) return false;
                gid = lk.singleSubst[static_cast<size_t>(cov)];
            }
            // 替换成 0 号字形没意义，按"没匹配"处理
            if (gid == 0) return false;
            seq[pos].gid = gid;
            ++w.substitutions;
            return true;
        }
        case 2:    // Multiple
        case 3: {  // Alternate（只取第一条）
            if (static_cast<size_t>(cov) >= lk.multi.size()) return false;
            const std::vector<uint16_t>& repl = lk.multi[static_cast<size_t>(cov)];
            if (repl.empty()) return false;
            const uint32_t cluster = seq[pos].cluster;
            if (lk.type == 3) {
                seq[pos].gid = repl.front();
                ++w.substitutions;
                return true;
            }
            ShapedGlyph first{repl.front(), cluster};
            seq[pos] = first;
            for (size_t i = 1; i < repl.size(); ++i) {
                seq.insert(seq.begin() + long(pos + i), ShapedGlyph{repl[i], cluster});
            }
            ++w.substitutions;
            return true;
        }
        case 4: {  // Ligature
            if (static_cast<size_t>(cov) >= lk.ligSets.size()) return false;
            const auto& set = lk.ligSets[static_cast<size_t>(cov)];
            for (const auto& lig : set) {
                // 部件之间允许夹着被忽略的 mark：只吃掉真正匹配上的字形
                std::vector<size_t> comps;
                size_t p = pos;
                bool match = true;
                for (size_t i = 0; i < lig.comps.size(); ++i) {
                    p = nextActive(seq, p + 1, ir);
                    if (p >= seq.size() || seq[p].gid != lig.comps[i]) {
                        match = false;
                        break;
                    }
                    comps.push_back(p);
                }
                if (!match) continue;
                // 命中：首字换成连字字形，按从后往前的顺序删掉部件（下标不会失效）
                seq[pos].gid = lig.lig;
                for (auto it = comps.rbegin(); it != comps.rend(); ++it) {
                    seq.erase(seq.begin() + long(*it));
                }
                w.usedLigature = true;
                ++w.substitutions;
                return true;
            }
            return false;
        }
        default:
            return false;
    }
}

// ---------------------------------------------------------------- 阿拉伯文的连接形式
//
// UAX#9 之外的另一个"看上下文"的地方：阿拉伯字母要按连接上下文选 4 种呈现形式
// （isol / init / medi / fina）。字体的 GSUB 里给的就是这 4 个 feature，
// 引擎负责"哪个字用哪种形式"，等价于 HarfBuzz 的 per-glyph mask。
//
// 连接类型表覆盖阿拉伯主区（0600–06FF）、补充区（0750–077F、08A0–08FF）
// 与叙利亚/它拿/NKo；罕用字母按"双连接"处理（多连一笔不算错，少连才难看）。

enum class Joining : uint8_t { U, R, L, D, C, T };

// T = 透明（组合标记，不参与连接但也不打断）；C = 连接诱因（ZWJ、tatweel）
Joining joiningTypeOf(uint32_t cp) {
    if (cp == 0x200D || cp == 0x0640) return Joining::C;   // ZWJ、tatweel
    if (cp == 0x200C || cp == 0x200E || cp == 0x200F) return Joining::U;  // ZWNJ 等
    // 组合标记：阿拉伯 harakat、古兰经标记、叙利亚/它拿的附标
    if ((cp >= 0x0610 && cp <= 0x061A) || (cp >= 0x064B && cp <= 0x065F) || cp == 0x0670 ||
        (cp >= 0x06D6 && cp <= 0x06ED) || (cp >= 0x08D3 && cp <= 0x08FF) || cp == 0x0711 ||
        (cp >= 0x0730 && cp <= 0x074A) || (cp >= 0x07EB && cp <= 0x07F3)) {
        return Joining::T;
    }
    // 只连前一个（右侧）的字母：ا د ذ ر ز و 家族
    if ((cp >= 0x0622 && cp <= 0x0625) || cp == 0x0627 || cp == 0x0629 || (cp >= 0x062F && cp <= 0x0632) ||
        cp == 0x0648 || (cp >= 0x0671 && cp <= 0x0673) || (cp >= 0x0675 && cp <= 0x0677) ||
        (cp >= 0x0688 && cp <= 0x0699) || cp == 0x06C0 || (cp >= 0x06C3 && cp <= 0x06CB) || cp == 0x06CD ||
        cp == 0x06CF || (cp >= 0x06D2 && cp <= 0x06D3) || cp == 0x06D5 || cp == 0x06EE || cp == 0x06EF) {
        return Joining::R;
    }
    // 阿拉伯字母主体：双连接
    if ((cp >= 0x0620 && cp <= 0x064A) || (cp >= 0x066E && cp <= 0x066F) || (cp >= 0x0678 && cp <= 0x0687) ||
        (cp >= 0x069A && cp <= 0x06BF) || cp == 0x06C1 || cp == 0x06C2 || cp == 0x06CC || cp == 0x06CE ||
        cp == 0x06D0 || cp == 0x06D1 || (cp >= 0x06FA && cp <= 0x06FC) || cp == 0x06FF) {
        return Joining::D;
    }
    // 阿拉伯补充 / 扩展：默认双连接
    if ((cp >= 0x0750 && cp <= 0x077F) || (cp >= 0x08A0 && cp <= 0x08C7)) return Joining::D;
    // 叙利亚：字母区默认双连接（R 家族极少，按 D 处理）
    if ((cp >= 0x0712 && cp <= 0x072F) || (cp >= 0x074D && cp <= 0x074F)) return Joining::D;
    // 它拿（Thaana）、NKo
    if (cp >= 0x0780 && cp <= 0x07B1) return Joining::D;
    if (cp >= 0x07CA && cp <= 0x07EA) return Joining::D;
    // 阿拉伯呈现形式（FB50–FDFF、FE70–FEFF）：已经是最终形式，不再重选
    if ((cp >= 0xFB50 && cp <= 0xFDFF) || (cp >= 0xFE70 && cp <= 0xFEFF)) return Joining::U;
    return Joining::U;
}

enum class Form : uint8_t { None, Isol, Init, Medi, Fina };

bool hasJoiningText(const std::vector<uint32_t>& cps) {
    for (uint32_t cp : cps) {
        if (joiningTypeOf(cp) != Joining::U) return true;
    }
    return false;
}

// 连接形式选择：T（附标）不占位，U 不参与；其余按"前一个/后一个非透明字符"决定。
std::vector<Form> arabicForms(const std::vector<uint32_t>& cps) {
    const size_t n = cps.size();
    std::vector<Joining> jt(n);
    for (size_t i = 0; i < n; ++i) jt[i] = joiningTypeOf(cps[i]);

    std::vector<Form> forms(n, Form::None);
    for (size_t i = 0; i < n; ++i) {
        const Joining j = jt[i];
        if (j == Joining::U || j == Joining::T) continue;

        // 往前/往后找最近的"非透明"字符
        size_t prev = i;
        bool hasPrev = false;
        while (prev > 0) {
            --prev;
            if (jt[prev] == Joining::T) continue;
            hasPrev = true;
            break;
        }
        size_t next = i;
        bool hasNext = false;
        while (next + 1 < n) {
            ++next;
            if (jt[next] == Joining::T) continue;
            hasNext = true;
            break;
        }

        const bool joinPrev =
            hasPrev && (jt[prev] == Joining::D || jt[prev] == Joining::L || jt[prev] == Joining::C) &&
            (j == Joining::D || j == Joining::R || j == Joining::C);
        const bool joinNext =
            hasNext && (jt[next] == Joining::D || jt[next] == Joining::R || jt[next] == Joining::C) &&
            (j == Joining::D || j == Joining::L || j == Joining::C);

        if (j == Joining::C) {
            forms[i] = Form::None;   // ZWJ/tatweel 本身不需要换形式
        } else if (joinPrev && joinNext) {
            forms[i] = Form::Medi;
        } else if (joinPrev) {
            forms[i] = Form::Fina;
        } else if (joinNext) {
            forms[i] = Form::Init;
        } else {
            forms[i] = Form::Isol;
        }
    }
    return forms;
}

uint32_t formTag(Form f) {
    switch (f) {
    case Form::Isol: return detail::makeTag('i', 's', 'o', 'l');
    case Form::Init: return detail::makeTag('i', 'n', 'i', 't');
    case Form::Medi: return detail::makeTag('m', 'e', 'd', 'i');
    case Form::Fina: return detail::makeTag('f', 'i', 'n', 'a');
    default: return 0;
    }
}

} // namespace

bool shape(const Face& face, const std::vector<uint32_t>& codepoints, const ShapeOptions& opt, ShapeResult& out,
           std::string* detail) {
    out = ShapeResult();
    const detail::FaceData* dp = detail::faceDataOf(face);
    if (dp == nullptr || !face.valid()) {
        if (detail) *detail = "字体不可用";
        return false;
    }
    const detail::FaceData& d = *dp;

    out.glyphs.reserve(codepoints.size());
    for (size_t i = 0; i < codepoints.size(); ++i) {
        out.glyphs.push_back(ShapedGlyph{face.glyphIndex(codepoints[i]), static_cast<uint32_t>(i)});
    }

    ensureGsub(d);
    ensureGdef(d);
    std::shared_lock<std::shared_mutex> lk(d.mu);
    if (!d.gsub.loaded) {
        // 没有 GSUB：原样返回（不是错误）
        out.ok = true;
        if (detail) *detail = d.gsub.note;
        return true;
    }

    // 脚本与语言
    uint32_t script = 0;
    if (!opt.script.empty()) {
        script = tagFromString(opt.script);
    } else {
        script = guessScript(codepoints);
    }
    const uint32_t lang = opt.language.empty() ? 0 : tagFromString(opt.language);

    // 阿拉伯/叙利亚/它拿：先按连接上下文选 isol/init/medi/fina。
    // 放在 ccmp 之前：这 4 个 feature 在实践里都是 1:1 单字形替换，位置不会移位，
    // 后面按"按位掩码"应用就安全；再往后才是 ccmp/连字/calt。
    if (hasJoiningText(codepoints)) {
        const std::vector<Form> forms = arabicForms(codepoints);
        Work wj{d.gsub, d.gdef.loaded ? &d.gdef : nullptr};
        for (Form f : {Form::Isol, Form::Fina, Form::Medi, Form::Init}) {
            const uint32_t tag = formTag(f);
            const std::vector<uint16_t> fo = d.gsub.lookupOrder(script, lang, std::vector<uint32_t>{tag});
            if (fo.empty()) continue;
            for (uint16_t li : fo) {
                IgnoreRules ir;
                ir.gdef = wj.gdef;
                ir.flag = li < d.gsub.lookups.size() ? d.gsub.lookups[li].flag : 0;
                ir.markSet = li < d.gsub.lookups.size() ? d.gsub.lookups[li].markFilteringSet : 0;
                for (size_t pos = 0; pos < out.glyphs.size() && pos < forms.size(); ++pos) {
                    if (forms[pos] != f) continue;
                    if (ir.ignores(out.glyphs[pos].gid)) continue;
                    applyLookupAt(wj, li, out.glyphs, pos, 0);
                }
            }
        }
        out.usedJoining = true;
        out.substitutions += wj.substitutions;
    }

    std::vector<uint32_t> tags;
    // locl 排最前：语言相关的字形变体（中日韩共用汉字的日中差异）必须在
    // 连字/calt 之前定下来，否则后面的替换是在"错的基础字形"上做的。
    tags.push_back(detail::makeTag('l', 'o', 'c', 'l'));
    // ccmp 是"必开"的整形特征：泰文/阿拉伯文的符号重排与组合都靠它，
    // 不开的话 mark 位置是错的（字体把 ccmp 挂在必需链上）。
    tags.push_back(detail::makeTag('c', 'c', 'm', 'p'));
    if (opt.ligatures) {
        tags.push_back(detail::makeTag('l', 'i', 'g', 'a'));
        tags.push_back(detail::makeTag('c', 'l', 'i', 'g'));
        tags.push_back(detail::makeTag('r', 'l', 'i', 'g'));
    }
    if (opt.contextual) tags.push_back(detail::makeTag('c', 'a', 'l', 't'));
    if (opt.vertical) {
        tags.push_back(detail::makeTag('v', 'e', 'r', 't'));
        tags.push_back(detail::makeTag('v', 'r', 't', '2'));
    }

    // 调用方额外点开的 feature（小型大写 smcp、比例数字 pnum、风格集 ss01…）：
    // 追加在默认链之后，重复的不再加一遍。
    for (const std::string& f : opt.extraFeatures) {
        const uint32_t t = tagFromString(f);
        if (t == 0) continue;
        if (std::find(tags.begin(), tags.end(), t) == tags.end()) tags.push_back(t);
    }
    // 明确关掉的：ccmp/locl 是前置，不允许关
    for (const std::string& f : opt.disabledFeatures) {
        const uint32_t t = tagFromString(f);
        if (t == 0 || t == detail::makeTag('c', 'c', 'm', 'p') || t == detail::makeTag('l', 'o', 'c', 'l')) continue;
        tags.erase(std::remove(tags.begin(), tags.end(), t), tags.end());
    }
    if (tags.empty()) {
        out.ok = true;
        return true;
    }

    const std::vector<uint16_t> order = d.gsub.lookupOrder(script, lang, tags);
    Work w{d.gsub, d.gdef.loaded ? &d.gdef : nullptr};
    for (uint16_t li : order) {
        IgnoreRules ir;
        ir.gdef = w.gdef;
        ir.flag = li < d.gsub.lookups.size() ? d.gsub.lookups[li].flag : 0;
        ir.markSet = li < d.gsub.lookups.size() ? d.gsub.lookups[li].markFilteringSet : 0;
        std::size_t pos = 0;
        while (pos < out.glyphs.size()) {
            // lookupFlag 说"这类字形不归我管"（阿拉伯文的 harakat 等）就直接跳过
            if (ir.ignores(out.glyphs[pos].gid)) {
                w.usedMarkFilter = true;
                ++pos;
                continue;
            }
            if (applyLookupAt(w, li, out.glyphs, pos, 0)) {
                // 替换后位置前进：单字形替换不前进会死循环，所以统一 pos+1；
                // 连字已把后续部件吃掉，后续位置自然顺延。
                ++pos;
            } else {
                ++pos;
            }
        }
    }

    out.substitutions = w.substitutions + out.substitutions;
    out.usedLigature = w.usedLigature;
    out.usedContext = w.usedContext;
    out.usedMarkFilter = w.usedMarkFilter;
    out.ok = true;
    return true;
}

bool shape(const Face& face, const std::string& utf8, const ShapeOptions& opt, ShapeResult& out, std::string* detail) {
    return shape(face, decodeUtf8(utf8), opt, out, detail);
}

bool hasFeature(const Face& face, const char* featureTag) {
    const detail::FaceData* dp = detail::faceDataOf(face);
    if (dp == nullptr || featureTag == nullptr) return false;
    const detail::FaceData& d = *dp;
    ensureGsub(d);
    std::shared_lock<std::shared_mutex> lk(d.mu);
    if (!d.gsub.loaded) return false;
    const std::string t(featureTag);
    if (t.size() != 4) return false;
    return d.gsub.feature(tagFromString(t)) != nullptr;
}

} // namespace nfont
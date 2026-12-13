#include "nfont/fallback.h"

#include <algorithm>
#include <cctype>

namespace nfont {

namespace {

std::string trimSpaces(const std::string& s) {
    size_t b = 0;
    size_t e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return s.substr(b, e - b);
}

std::string lowerAsciiCopy(const std::string& s) {
    std::string o = s;
    for (char& c : o) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return o;
}

// base 是 full 的"前缀 + 一串样式词"？如 base=arial full=arialbolditalic
// 返回值：0 = 不是；75 = 只有字重/斜体（同族，交给字重打分）；45 = 含宽窄变体
// （Narrow/Condensed/Extended 会明显改变字形宽度，只能算"亲戚"）。
int styleSuffixScore(const std::string& base, const std::string& full) {
    if (base.empty() || full.size() <= base.size()) return 0;
    if (full.compare(0, base.size(), base) != 0) return 0;
    std::string rest = full.substr(base.size());
    bool sawWidth = false;
    while (!rest.empty()) {
        bool cut = false;
        // 先试长词，避免 "extralight" 被 "light" 抢走
        for (const char* k : {"extralight", "ultralight", "semilight", "semibold", "demibold", "extrabold",
                              "ultrabold", "condensed", "extended", "hairline", "regular", "oblique",
                              "italic", "narrow", "heavy", "black", "light", "bold", "thin", "book",
                              "roman", "wide", "mt", "ui"}) {
            const size_t n = std::char_traits<char>::length(k);
            if (rest.compare(0, n, k) != 0) continue;
            const std::string w(k);
            if (w == "narrow" || w == "condensed" || w == "extended" || w == "wide") sawWidth = true;
            rest.erase(0, n);
            cut = true;
            break;
        }
        if (!cut) return 0;
    }
    return sawWidth ? 45 : 75;
}

} // namespace

std::string normalizeFamilyName(const std::string& name) {
    std::string out;
    out.reserve(name.size());
    for (size_t i = 0; i < name.size(); ++i) {
        const char c = name[i];
        if (c == ' ' || c == '\t' || c == '-' || c == '_') continue;
        // 全角空格 U+3000（E3 80 80）
        if (static_cast<unsigned char>(c) == 0xE3 && i + 2 < name.size() &&
            static_cast<unsigned char>(name[i + 1]) == 0x80 && static_cast<unsigned char>(name[i + 2]) == 0x80) {
            i += 2;
            continue;
        }
        out.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c);
    }
    return out;
}

int familyMatchScore(const std::string& requested, const std::string& candidate) {
    if (requested.empty() || candidate.empty()) return 0;
    const std::string r = lowerAsciiCopy(trimSpaces(requested));
    const std::string c = lowerAsciiCopy(trimSpaces(candidate));
    if (r == c) return 100;

    const std::string rn = normalizeFamilyName(requested);
    const std::string cn = normalizeFamilyName(candidate);
    if (rn.empty() || cn.empty()) return 0;
    if (rn == cn) return 90;
    // "X" ↔ "X UI"：Windows 的 UI 变体就是同一个设计
    if (rn + "ui" == cn || cn + "ui" == rn) return 80;
    // 同族不同字重/斜体：样式部分交给调用方的字重打分；宽窄变体只能算亲戚
    {
        const int a = styleSuffixScore(rn, cn);
        const int b = styleSuffixScore(cn, rn);
        if (a > 0 || b > 0) return std::max(a, b);
    }
    // 一方是另一方的前缀（"Noto Sans" ↔ "Noto Sans CJK SC"）
    if (rn.size() < cn.size() && cn.compare(0, rn.size(), rn) == 0) return 60;
    if (cn.size() < rn.size() && rn.compare(0, cn.size(), cn) == 0) return 60;
    if (cn.find(rn) != std::string::npos) return 40;
    if (rn.find(cn) != std::string::npos) return 40;
    return 0;
}

int FontStack::add(std::unique_ptr<Face> face) {
    if (!face || !face->valid()) return -1;
    faces_.push_back(std::move(face));
    cache_.clear();  // 字体表变了，缓存作废
    return static_cast<int>(faces_.size()) - 1;
}

int FontStack::addFile(const std::string& path, int index, Error* err) {
    std::unique_ptr<Face> f = Face::loadFile(path, index, err, nullptr);
    return add(std::move(f));
}

void FontStack::clear() {
    faces_.clear();
    cache_.clear();
    hits_ = misses_ = 0;
}

bool FontStack::covers(uint32_t codepoint) const {
    for (const auto& f : faces_) {
        if (f && f->hasGlyph(codepoint)) return true;
    }
    return false;
}

FontStack::Hit FontStack::resolve(uint32_t codepoint, bool allowCache) {
    if (allowCache) {
        auto it = cache_.find(codepoint);
        if (it != cache_.end()) {
            ++hits_;
            return it->second.hit;
        }
    }
    ++misses_;
    Hit h;
    for (std::size_t i = 0; i < faces_.size(); ++i) {
        Face* f = faces_[i].get();
        if (!f) continue;
        const uint16_t gid = f->glyphIndex(codepoint);
        if (gid != 0) {
            h.index = i;
            h.gid = gid;
            h.face = f;
            break;
        }
    }
    if (allowCache) cache_.emplace(codepoint, Entry{h});
    return h;
}

uint16_t FontStack::glyphIndex(uint32_t codepoint) { return resolve(codepoint).gid; }

int16_t FontStack::kerning(uint32_t left, uint32_t right) {
    if (faces_.empty()) return 0;
    const Hit a = resolve(left);
    const Hit b = resolve(right);
    // 只有两个字都在同一个字体里才谈得上字距
    if (!a.ok() || !b.ok() || a.face != b.face) return 0;
    return a.face->kerning(a.gid, b.gid);
}

} // namespace nfont
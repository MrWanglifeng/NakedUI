#include "core/json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace nui {

namespace {

const Json& nullValue() {
    static const Json kNull;
    return kNull;
}

// 解析器：递归下降，失败即整体丢弃（不做部分恢复——快照要么完整要么认输）
struct Parser {
    const char* p = nullptr;
    const char* end = nullptr;
    bool ok = true;

    static constexpr int kMaxDepth = 64;

    void skipSpace() {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) ++p;
    }

    bool fail() {
        ok = false;
        return false;
    }

    bool literal(const char* word, size_t n) {
        if (static_cast<size_t>(end - p) < n || std::memcmp(p, word, n) != 0) return fail();
        p += n;
        return true;
    }

    static void appendUtf8(std::string& out, unsigned cp) {
        if (cp <= 0x7F) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FF) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0xFFFF) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    bool hex4(unsigned& out) {
        if (end - p < 4) return fail();
        unsigned v = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = p[i];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<unsigned>(c - 'A' + 10);
            else return fail();
        }
        p += 4;
        out = v;
        return true;
    }

    bool parseString(std::string& out) {
        if (p >= end || *p != '"') return fail();
        ++p;
        out.clear();
        while (p < end) {
            const char c = *p++;
            if (c == '"') return true;
            if (c != '\\') {
                out.push_back(c);   // 直接透传 UTF-8
                continue;
            }
            if (p >= end) return fail();
            const char e = *p++;
            switch (e) {
            case '"': out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/': out.push_back('/'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case 'u': {
                unsigned cp = 0;
                if (!hex4(cp)) return false;
                if (cp >= 0xD800 && cp <= 0xDBFF) {
                    // 代理对：高 16 位后面必须跟 \uDC00-\uDFFF
                    if (end - p < 2 || p[0] != '\\' || p[1] != 'u') return fail();
                    p += 2;
                    unsigned lo = 0;
                    if (!hex4(lo)) return false;
                    if (lo < 0xDC00 || lo > 0xDFFF) return fail();
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                    return fail();   // 孤立的低位代理
                }
                appendUtf8(out, cp);
                break;
            }
            default: return fail();
            }
        }
        return fail();   // 没闭合
    }

    bool parseNumber(double& out) {
        const char* start = p;
        if (p < end && (*p == '-' || *p == '+')) ++p;
        bool digits = false;
        while (p < end && *p >= '0' && *p <= '9') { ++p; digits = true; }
        if (p < end && *p == '.') {
            ++p;
            while (p < end && *p >= '0' && *p <= '9') { ++p; digits = true; }
        }
        if (!digits) return fail();
        if (p < end && (*p == 'e' || *p == 'E')) {
            ++p;
            if (p < end && (*p == '-' || *p == '+')) ++p;
            bool expDigits = false;
            while (p < end && *p >= '0' && *p <= '9') { ++p; expDigits = true; }
            if (!expDigits) return fail();
        }
        const std::string text(start, static_cast<size_t>(p - start));
        out = std::strtod(text.c_str(), nullptr);   // 依赖 "C" 数值格式（本库没改过 locale）
        return true;
    }

    Json parseValue(int depth) {
        if (depth > kMaxDepth) { fail(); return Json(); }
        skipSpace();
        if (p >= end) { fail(); return Json(); }

        switch (*p) {
        case 'n':
            if (!literal("null", 4)) return Json();
            return Json();
        case 't':
            if (!literal("true", 4)) return Json();
            return Json(true);
        case 'f':
            if (!literal("false", 5)) return Json();
            return Json(false);
        case '"': {
            std::string s;
            if (!parseString(s)) return Json();
            return Json(std::move(s));
        }
        case '[': {
            ++p;
            Json arr = Json::array();
            skipSpace();
            if (p < end && *p == ']') { ++p; return arr; }
            for (;;) {
                Json item = parseValue(depth + 1);
                if (!ok) return Json();
                arr.push_back(std::move(item));
                skipSpace();
                if (p < end && *p == ',') { ++p; continue; }
                if (p < end && *p == ']') { ++p; return arr; }
                fail();
                return Json();
            }
        }
        case '{': {
            ++p;
            Json obj = Json::object();
            skipSpace();
            if (p < end && *p == '}') { ++p; return obj; }
            for (;;) {
                skipSpace();
                std::string key;
                if (!parseString(key)) return Json();
                skipSpace();
                if (p >= end || *p != ':') { fail(); return Json(); }
                ++p;
                Json value = parseValue(depth + 1);
                if (!ok) return Json();
                obj[key] = std::move(value);
                skipSpace();
                if (p < end && *p == ',') { ++p; continue; }
                if (p < end && *p == '}') { ++p; return obj; }
                fail();
                return Json();
            }
        }
        default: {
            double num = 0;
            if (!parseNumber(num)) return Json();
            return Json(num);
        }
        }
    }
};

void escapeInto(std::string& out, const std::string& s) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", c);
                out += buf;
            } else {
                out.push_back(static_cast<char>(c));   // UTF-8 原样输出，中文不进 \u 转义
            }
        }
    }
    out.push_back('"');
}

void numberInto(std::string& out, double v) {
    char buf[40];
    if (!std::isfinite(v)) { out += "0"; return; }
    // 整值按整数打印：快照里的 x/y/w/h/current/version 都是整数，这样 dump 出来干净
    if (v == std::floor(v) && std::fabs(v) < 9.0e15) {
        std::snprintf(buf, sizeof buf, "%lld", static_cast<long long>(v));
    } else {
        std::snprintf(buf, sizeof buf, "%.10g", v);
    }
    out += buf;
}

void newlineInto(std::string& out, int indent, int depth) {
    if (indent <= 0) return;
    out.push_back('\n');
    out.append(static_cast<size_t>(indent) * static_cast<size_t>(depth), ' ');
}

} // namespace

bool Json::contains(const std::string& key) const {
    if (type_ != Type::Object) return false;
    for (const auto& kv : members_) {
        if (kv.first == key) return true;
    }
    return false;
}

Json& Json::operator[](const std::string& key) {
    if (type_ != Type::Object) {
        // 非对象上取 key 属于用法错误，但快照代码里可能有空值兜底；转成对象而不是崩
        *this = object();
    }
    for (auto& kv : members_) {
        if (kv.first == key) return kv.second;
    }
    members_.emplace_back(key, Json());
    return members_.back().second;
}

const Json& Json::operator[](const std::string& key) const {
    if (type_ == Type::Object) {
        for (const auto& kv : members_) {
            if (kv.first == key) return kv.second;
        }
    }
    return nullValue();
}

Json& Json::operator[](size_t index) {
    if (type_ != Type::Array) *this = array();
    if (index >= items_.size()) items_.resize(index + 1);
    return items_[index];
}

const Json& Json::operator[](size_t index) const {
    if (type_ == Type::Array && index < items_.size()) return items_[index];
    return nullValue();
}

const std::string& Json::asString() const {
    static const std::string kEmpty;
    return type_ == Type::String ? string_ : kEmpty;
}

Json Json::parse(const std::string& text, bool /*allowExceptions*/) {
    Parser parser;
    parser.p = text.data();
    parser.end = text.data() + text.size();
    Json value = parser.parseValue(0);
    if (!parser.ok) {
        Json bad;
        bad.discarded_ = true;
        return bad;
    }
    parser.skipSpace();
    if (parser.p != parser.end) {   // 尾部还有垃圾，当作坏数据
        Json bad;
        bad.discarded_ = true;
        return bad;
    }
    return value;
}

void Json::dumpInto(std::string& out, int indent, int depth) const {
    if (discarded_) { out += "null"; return; }
    switch (type_) {
    case Type::Null: out += "null"; return;
    case Type::Bool: out += bool_ ? "true" : "false"; return;
    case Type::Number: numberInto(out, number_); return;
    case Type::String: escapeInto(out, string_); return;
    case Type::Array: {
        if (items_.empty()) { out += "[]"; return; }
        out.push_back('[');
        for (size_t i = 0; i < items_.size(); ++i) {
            if (i) out.push_back(',');
            newlineInto(out, indent, depth + 1);
            items_[i].dumpInto(out, indent, depth + 1);
        }
        newlineInto(out, indent, depth);
        out.push_back(']');
        return;
    }
    case Type::Object: {
        if (members_.empty()) { out += "{}"; return; }
        out.push_back('{');
        for (size_t i = 0; i < members_.size(); ++i) {
            if (i) out.push_back(',');
            newlineInto(out, indent, depth + 1);
            escapeInto(out, members_[i].first);
            out.push_back(':');
            if (indent > 0) out.push_back(' ');
            members_[i].second.dumpInto(out, indent, depth + 1);
        }
        newlineInto(out, indent, depth);
        out.push_back('}');
        return;
    }
    }
}

std::string Json::dump(int indent) const {
    std::string out;
    out.reserve(256);
    dumpInto(out, indent, 0);
    return out;
}

} // namespace nui
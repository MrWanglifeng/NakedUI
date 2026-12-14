// NakedUI · 极简 JSON（只够存布局/配置：对象、数组、字符串、数字、布尔、null）
//
// 为什么自己写：本库对外零依赖，不引第三方 JSON 库；宿主存 Ribbon 布局、
// 窗口位置这类小配置，用不着完整的 RFC 8259 实现。已知取舍：
//   · 数字统一按 double 存，整数输出不带小数点；
//   · `\uXXXX` 只解 BMP（代理对拼成 UTF-8 四字节，非 BMP 字符能读能写）；
//   · 解析失败时 err 里给一句人话 + 偏移，返回 Null；
//   · dump 默认 2 空格缩进（布局文件人眼要看得懂）。
#pragma once

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace nui {

class JsonValue {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    JsonValue() = default;
    JsonValue(bool v) : type_(Type::Bool), bool_(v) {}
    JsonValue(int v) : type_(Type::Number), num_(static_cast<double>(v)) {}
    JsonValue(double v) : type_(Type::Number), num_(v) {}
    JsonValue(const char* v) : type_(Type::String), str_(v ? v : "") {}
    JsonValue(std::string v) : type_(Type::String), str_(std::move(v)) {}

    static JsonValue array() {
        JsonValue v;
        v.type_ = Type::Array;
        return v;
    }
    static JsonValue object() {
        JsonValue v;
        v.type_ = Type::Object;
        return v;
    }

    Type type() const { return type_; }
    bool isNull() const { return type_ == Type::Null; }
    bool isBool() const { return type_ == Type::Bool; }
    bool isNumber() const { return type_ == Type::Number; }
    bool isString() const { return type_ == Type::String; }
    bool isArray() const { return type_ == Type::Array; }
    bool isObject() const { return type_ == Type::Object; }

    bool asBool(bool def = false) const { return type_ == Type::Bool ? bool_ : def; }
    double asNumber(double def = 0.0) const { return type_ == Type::Number ? num_ : def; }
    int asInt(int def = 0) const { return type_ == Type::Number ? static_cast<int>(num_) : def; }
    const std::string& asString() const {
        static const std::string empty;
        return type_ == Type::String ? str_ : empty;
    }

    size_t size() const {
        if (type_ == Type::Array) return arr_.size();
        if (type_ == Type::Object) return obj_.size();
        return 0;
    }
    bool empty() const { return size() == 0; }

    const JsonValue& at(size_t i) const {
        static const JsonValue null;
        return (type_ == Type::Array && i < arr_.size()) ? arr_[i] : null;
    }
    const JsonValue& operator[](const std::string& key) const {
        static const JsonValue null;
        for (const auto& kv : obj_) {
            if (kv.first == key) return kv.second;
        }
        return null;
    }
    const std::string& keyAt(size_t i) const {
        static const std::string empty;
        return (type_ == Type::Object && i < obj_.size()) ? obj_[i].first : empty;
    }
    bool has(const std::string& key) const {
        for (const auto& kv : obj_) {
            if (kv.first == key) return true;
        }
        return false;
    }

    void push(JsonValue v) {
        if (type_ != Type::Array) {
            type_ = Type::Array;
            arr_.clear();
        }
        arr_.push_back(std::move(v));
    }
    void set(std::string key, JsonValue v) {
        if (type_ != Type::Object) {
            type_ = Type::Object;
            obj_.clear();
        }
        for (auto& kv : obj_) {
            if (kv.first == key) {
                kv.second = std::move(v);
                return;
            }
        }
        obj_.emplace_back(std::move(key), std::move(v));
    }

    std::string dump(int indent = 2) const {
        std::string out;
        dumpTo(out, indent, 0);
        return out;
    }

    static JsonValue parse(const std::string& text, std::string* error = nullptr) {
        Parser p{text};
        JsonValue v = p.parseValue();
        p.skipSpace();
        if (p.err.empty() && p.i != text.size()) p.fail("多余的内容");
        if (error) *error = p.err;
        return p.err.empty() ? v : JsonValue();
    }

private:
    struct Parser {
        const std::string& s;
        size_t i = 0;
        std::string err{};

        void fail(const char* msg) {
            if (err.empty()) err = std::string(msg) + " @" + std::to_string(i);
        }
        void skipSpace() {
            while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
        }
        bool eat(char c) {
            skipSpace();
            if (i < s.size() && s[i] == c) {
                ++i;
                return true;
            }
            return false;
        }
        JsonValue parseValue() {
            skipSpace();
            if (i >= s.size()) {
                fail("意外结束");
                return JsonValue();
            }
            const char c = s[i];
            if (c == '{') return parseObject();
            if (c == '[') return parseArray();
            if (c == '"') {
                std::string str = parseString();
                return JsonValue(std::move(str));
            }
            if (s.compare(i, 4, "true") == 0) {
                i += 4;
                return JsonValue(true);
            }
            if (s.compare(i, 5, "false") == 0) {
                i += 5;
                return JsonValue(false);
            }
            if (s.compare(i, 4, "null") == 0) {
                i += 4;
                return JsonValue();
            }
            return parseNumber();
        }
        JsonValue parseNumber() {
            const char* begin = s.c_str() + i;
            char* end = nullptr;
            const double d = std::strtod(begin, &end);
            if (end == begin) {
                fail("不是数字");
                return JsonValue();
            }
            i += static_cast<size_t>(end - begin);
            return JsonValue(d);
        }
        std::string parseString() {
            std::string out;
            if (!eat('"')) {
                fail("字符串缺少引号");
                return out;
            }
            while (i < s.size()) {
                const char c = s[i++];
                if (c == '"') return out;
                if (c != '\\') {
                    out += c;
                    continue;
                }
                if (i >= s.size()) break;
                const char e = s[i++];
                switch (e) {
                    case '"': out += '"'; break;
                    case '\\': out += '\\'; break;
                    case '/': out += '/'; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case 'n': out += '\n'; break;
                    case 'r': out += '\r'; break;
                    case 't': out += '\t'; break;
                    case 'u': {
                        unsigned cp = 0;
                        for (int k = 0; k < 4 && i < s.size(); ++k) {
                            const char h = s[i++];
                            cp <<= 4;
                            if (h >= '0' && h <= '9') cp |= static_cast<unsigned>(h - '0');
                            else if (h >= 'a' && h <= 'f') cp |= static_cast<unsigned>(h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') cp |= static_cast<unsigned>(h - 'A' + 10);
                            else {
                                fail("\\u 后面不是十六进制");
                                return out;
                            }
                        }
                        // 代理对：高半 + 后面的 \uXXXX 低半
                        if (cp >= 0xD800 && cp <= 0xDBFF && s.compare(i, 2, "\\u") == 0) {
                            size_t save = i;
                            i += 2;
                            unsigned lo = 0;
                            bool ok = true;
                            for (int k = 0; k < 4 && i < s.size(); ++k) {
                                const char h = s[i++];
                                lo <<= 4;
                                if (h >= '0' && h <= '9') lo |= static_cast<unsigned>(h - '0');
                                else if (h >= 'a' && h <= 'f') lo |= static_cast<unsigned>(h - 'a' + 10);
                                else if (h >= 'A' && h <= 'F') lo |= static_cast<unsigned>(h - 'A' + 10);
                                else {
                                    ok = false;
                                    break;
                                }
                            }
                            if (ok && lo >= 0xDC00 && lo <= 0xDFFF) {
                                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                            } else {
                                i = save;
                            }
                        }
                        appendUtf8(out, cp);
                        break;
                    }
                    default: out += e; break;
                }
            }
            fail("字符串没有收尾");
            return out;
        }
        JsonValue parseArray() {
            JsonValue arr = JsonValue::array();
            eat('[');
            skipSpace();
            if (eat(']')) return arr;
            for (;;) {
                arr.push(parseValue());
                if (err.size()) return arr;
                if (eat(',')) continue;
                if (eat(']')) return arr;
                fail("数组缺少 , 或 ]");
                return arr;
            }
        }
        JsonValue parseObject() {
            JsonValue obj = JsonValue::object();
            eat('{');
            skipSpace();
            if (eat('}')) return obj;
            for (;;) {
                skipSpace();
                if (i >= s.size() || s[i] != '"') {
                    fail("对象的键必须是字符串");
                    return obj;
                }
                std::string key = parseString();
                if (!eat(':')) {
                    fail("键后面缺 :");
                    return obj;
                }
                obj.set(std::move(key), parseValue());
                if (err.size()) return obj;
                if (eat(',')) continue;
                if (eat('}')) return obj;
                fail("对象缺少 , 或 }");
                return obj;
            }
        }
    };

    static void appendUtf8(std::string& out, unsigned cp) {
        if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800) {
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (cp >> 18));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }

    static void dumpString(std::string& out, const std::string& s) {
        out += '"';
        for (unsigned char c : s) {
            switch (c) {
                case '"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:
                    if (c < 0x20) {
                        char buf[8];
                        std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                        out += buf;
                    } else {
                        out += static_cast<char>(c);
                    }
            }
        }
        out += '"';
    }

    static void dumpNumber(std::string& out, double v) {
        if (v == std::floor(v) && std::fabs(v) < 1e15) {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(v));
            out += buf;
        } else {
            char buf[40];
            std::snprintf(buf, sizeof(buf), "%.10g", v);
            out += buf;
        }
    }

    void dumpTo(std::string& out, int indent, int depth) const {
        switch (type_) {
            case Type::Null: out += "null"; break;
            case Type::Bool: out += bool_ ? "true" : "false"; break;
            case Type::Number: dumpNumber(out, num_); break;
            case Type::String: dumpString(out, str_); break;
            case Type::Array: {
                if (arr_.empty()) {
                    out += "[]";
                    break;
                }
                out += '[';
                for (size_t i = 0; i < arr_.size(); ++i) {
                    if (i) out += ',';
                    if (indent > 0) {
                        out += '\n';
                        out.append(static_cast<size_t>(indent * (depth + 1)), ' ');
                    }
                    arr_[i].dumpTo(out, indent, depth + 1);
                }
                if (indent > 0) {
                    out += '\n';
                    out.append(static_cast<size_t>(indent * depth), ' ');
                }
                out += ']';
                break;
            }
            case Type::Object: {
                if (obj_.empty()) {
                    out += "{}";
                    break;
                }
                out += '{';
                for (size_t i = 0; i < obj_.size(); ++i) {
                    if (i) out += ',';
                    if (indent > 0) {
                        out += '\n';
                        out.append(static_cast<size_t>(indent * (depth + 1)), ' ');
                    }
                    dumpString(out, obj_[i].first);
                    out += indent > 0 ? ": " : ":";
                    obj_[i].second.dumpTo(out, indent, depth + 1);
                }
                if (indent > 0) {
                    out += '\n';
                    out.append(static_cast<size_t>(indent * depth), ' ');
                }
                out += '}';
                break;
            }
        }
    }

    Type type_ = Type::Null;
    bool bool_ = false;
    double num_ = 0.0;
    std::string str_;
    std::vector<JsonValue> arr_;
    std::vector<std::pair<std::string, JsonValue>> obj_;
};

}   // namespace nui
// NakedUI - 极简 JSON（内部使用，不进公共头）
//
// 为什么自己写而不用 nlohmann/json：
//   整个库只有布局快照用到 JSON，需求就是"建对象/数组、按 key 取、遍历数组、带缩进 dump、容错解析"，
//   引进来的单头 24,765 行（920KB）里 99% 是模板器械（迭代器、allocator、SAX、binary 格式、用户自定义类型…），
//   与本库"零依赖、可读、可控"的口径不划算；解析失败的行为也要自己说了算——坏数据只返回 discarded，绝不抛异常。
//
// 支持范围（够用即止，不追求完整 RFC）：
//   - 值类型：null / bool / number(double) / string / array / object（对象保持插入顺序，dump 出来稳定可比对）
//   - 解析：标准 JSON 语法；允许 \uXXXX 与代理对；深度上限 64（防手写文件把栈打穿）
//   - dump：缩进 ≤0 走紧凑格式；数字整值按整数打印，其余 %.10g
//   - 不支持：注释、尾逗号、单引号字符串、指数溢出的极端精度（这几样手改文件时容易踩，明确不做）
#ifndef NUI_CORE_JSON_H
#define NUI_CORE_JSON_H

#include <cstddef>
#include <initializer_list>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace nui {

class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Json() = default;
    Json(std::nullptr_t) {}
    Json(bool v) : type_(Type::Bool), bool_(v) {}
    Json(int v) : type_(Type::Number), number_(static_cast<double>(v)) {}
    Json(long long v) : type_(Type::Number), number_(static_cast<double>(v)) {}
    Json(double v) : type_(Type::Number), number_(v) {}
    Json(const char* s) : type_(Type::String), string_(s ? s : "") {}
    Json(std::string s) : type_(Type::String), string_(std::move(s)) {}

    static Json array() {
        Json j;
        j.type_ = Type::Array;
        return j;
    }
    static Json array(std::initializer_list<Json> items) {
        Json j = array();
        j.items_.assign(items.begin(), items.end());
        return j;
    }
    static Json object() {
        Json j;
        j.type_ = Type::Object;
        return j;
    }

    // 解析失败返回 isDiscarded() 为 true 的值（**永不抛异常**）。
    // allowExceptions 只为对齐调用点的书写习惯，实际不抛。
    static Json parse(const std::string& text, bool allowExceptions = false);

    Type type() const { return type_; }
    bool isNull() const { return type_ == Type::Null; }
    bool isBool() const { return type_ == Type::Bool; }
    bool isNumber() const { return type_ == Type::Number; }
    bool isString() const { return type_ == Type::String; }
    bool isArray() const { return type_ == Type::Array; }
    bool isObject() const { return type_ == Type::Object; }
    bool isDiscarded() const { return discarded_; }

    bool empty() const {
        switch (type_) {
        case Type::Array: return items_.empty();
        case Type::Object: return members_.empty();
        case Type::String: return string_.empty();
        case Type::Null: return true;
        default: return false;
        }
    }
    size_t size() const {
        switch (type_) {
        case Type::Array: return items_.size();
        case Type::Object: return members_.size();
        default: return 0;
        }
    }

    bool contains(const std::string& key) const;
    // 对象：key 不存在时插入 null（用于 `j["tree"] = ...` 这种写法）；非对象时返回一个共享的空值
    Json& operator[](const std::string& key);
    const Json& operator[](const std::string& key) const;
    Json& operator[](size_t index);
    const Json& operator[](size_t index) const;

    bool asBool() const { return type_ == Type::Bool ? bool_ : false; }
    long long asInt() const {
        if (type_ == Type::Number) return static_cast<long long>(number_ < 0 ? number_ - 0.5 : number_ + 0.5);
        if (type_ == Type::Bool) return bool_ ? 1 : 0;
        return 0;
    }
    double asNumber() const { return type_ == Type::Number ? number_ : 0.0; }
    const std::string& asString() const;

    template <typename T>
    T get() const {
        if constexpr (std::is_same_v<T, std::string>) {
            return asString();
        } else if constexpr (std::is_same_v<T, const char*>) {
            return asString().c_str();
        } else if constexpr (std::is_same_v<T, bool>) {
            return asBool();
        } else if constexpr (std::is_floating_point_v<T>) {
            return static_cast<T>(asNumber());
        } else if constexpr (std::is_integral_v<T>) {
            return static_cast<T>(asInt());
        } else {
            static_assert(sizeof(T) == 0, "Json::get<T> 只支持 bool / 整数 / 浮点 / std::string");
        }
    }

    // 数组遍历（range-for 用；非数组时 begin==end，静默空循环）
    const std::vector<Json>& items() const { return items_; }
    std::vector<Json>::const_iterator begin() const { return items_.begin(); }
    std::vector<Json>::const_iterator end() const { return items_.end(); }
    void push_back(Json v) {
        if (type_ != Type::Array) *this = array();
        items_.push_back(std::move(v));
    }

    // 对象成员（保持插入顺序）
    const std::vector<std::pair<std::string, Json>>& members() const { return members_; }

    std::string dump(int indent = -1) const;

private:
    void dumpInto(std::string& out, int indent, int depth) const;

    Type type_ = Type::Null;
    bool discarded_ = false;
    bool bool_ = false;
    double number_ = 0.0;
    std::string string_;
    std::vector<Json> items_;                             // Type::Array
    std::vector<std::pair<std::string, Json>> members_;   // Type::Object
};

using json = Json;

} // namespace nui

#endif // NUI_CORE_JSON_H
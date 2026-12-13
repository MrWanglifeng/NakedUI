// NakedFont - 按码位的字体回退链
//
// 中文排版最常踩的坑：主字体缺某个码位，直接掉到 .notdef（方框）。
// 这个模块维护一条有序的 Face 列表，按优先级逐级查码位，并把结果记住，
// 之后同一个码位不再重复走链表。
#pragma once

#include "face.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace nfont {

// ---------------------------------------------------------------- 族名匹配
//
// 用户写的族名和字体里的族名很少逐字节相同：
//   "Microsoft YaHei"  ↔  实际族名 "Microsoft YaHei UI"
//   "microsoft yahei"  ↔  "Microsoft YaHei"（大小写/空格）
//   "微软雅黑"          ↔  name 表里的中文记录
//   "Arial"            ↔  "Arial Bold"（同族不同字重，字重交给调用方挑）
// 这个函数给出 0–100 的匹配分，调用方再叠加"字重/斜体是否吻合"来选。

// 归一化：ASCII 小写、去掉空格 / 连字符 / 下划线 / 全角空格。
std::string normalizeFamilyName(const std::string& name);

// 匹配分：
//   100 完全一致（忽略大小写）
//    90 归一化后一致（忽略空格/连字符）
//    80 对方是本族 + " UI"（或反过来）
//    75 对方 = 本族 + 样式词（Bold/Light/Italic/Black/Semibold/Narrow/Condensed…）
//    60 本族是对方的前缀（"Noto Sans" ↔ "Noto Sans CJK SC"）
//    40 本族出现在对方中间
//     0 不相关
// 任一参数为空返回 0。
int familyMatchScore(const std::string& requested, const std::string& candidate);

class FontStack {
public:
    FontStack() = default;

    // 追加一个字体；返回它的下标（同时作为回退优先级，越小越优先）。
    // face 为空直接返回 -1。
    int add(std::unique_ptr<Face> face);
    int addFile(const std::string& path, int index = 0, Error* err = nullptr);

    std::size_t size() const { return faces_.size(); }
    const Face* face(std::size_t i) const { return i < faces_.size() ? faces_[i].get() : nullptr; }
    Face* face(std::size_t i) { return i < faces_.size() ? faces_[i].get() : nullptr; }
    void clear();

    struct Hit {
        std::size_t index = 0;      // 命中的字体下标
        uint16_t gid = 0;           // 该字体里的字形号（0 = 缺字）
        const Face* face = nullptr; // 命中的字体
        bool ok() const { return face != nullptr && gid != 0; }
    };

    // 按优先级查码位；结果缓存。找不到返回 ok()==false。
    Hit resolve(uint32_t codepoint, bool allowCache = true);

    // 只要字形号（主字体优先，缺字走链），找不到返回 0。
    uint16_t glyphIndex(uint32_t codepoint);

    // 同一字体里连续两个字形的字距；跨字体时返回 0（不同字体的字距表不可混用）。
    int16_t kerning(uint32_t left, uint32_t right);

    // 缓存与统计
    void clearCache() { cache_.clear(); }
    std::size_t cacheSize() const { return cache_.size(); }
    std::size_t hits() const { return hits_; }
    std::size_t misses() const { return misses_; }

    // 某个码位是否被任意字体覆盖（不写缓存）
    bool covers(uint32_t codepoint) const;

private:
    struct Entry {
        Hit hit;
    };
    std::vector<std::unique_ptr<Face>> faces_;
    std::unordered_map<uint32_t, Entry> cache_;
    std::size_t hits_ = 0;
    std::size_t misses_ = 0;
};

} // namespace nfont
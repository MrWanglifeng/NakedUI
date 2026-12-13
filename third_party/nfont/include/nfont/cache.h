// NakedFont - 字形轮廓缓存与折线容差
//
// 为什么要缓存：face.outline() 每次都要重新解 glyf/CFF、跑 gvar 增量、
// 展开复合字形。同一段文字每次重排都会走到这一步，在 4K 屏滚动时开销很显眼。
// 这里给出一个不依赖平台、不依赖渲染器的 LRU 轮廓缓存，键是
// (Face 指针, gid, 可变字体轴坐标哈希)，所以不同字号共享同一份字体单位轮廓。
// 全接口线程安全：命中原语在锁内完成，未命中时先放锁去解析，回来再插入（双检）。
#pragma once

#include "face.h"

#include <cstddef>
#include <cstdint>
#include <list>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace nfont {

class OutlineCache {
public:
    explicit OutlineCache(std::size_t capacity = 512);

    void setCapacity(std::size_t capacity);
    std::size_t capacity() const;
    std::size_t size() const;
    std::size_t hits() const;
    std::size_t misses() const;
    void clear();

    // 命中直接拷出；未命中调用 face.outline() 并放入缓存。
    bool get(const Face& face, uint16_t gid, GlyphOutline& out);

    // 不取轮廓，只查询缓存里是否已有（调试/统计用）
    bool contains(const Face& face, uint16_t gid) const;

private:
    struct Key {
        const void* face = nullptr;
        uint32_t gid = 0;
        uint32_t varHash = 0;
        bool operator==(const Key& o) const {
            return face == o.face && gid == o.gid && varHash == o.varHash;
        }
    };
    struct KeyHash {
        std::size_t operator()(const Key& k) const {
            std::size_t h = reinterpret_cast<std::size_t>(k.face);
            h ^= (static_cast<std::size_t>(k.gid) << 7);
            h ^= (static_cast<std::size_t>(k.varHash) << 19);
            return h;
        }
    };

    void touch(std::list<Key>::iterator it);   // 调用方持锁

    mutable std::mutex mu_;
    std::size_t capacity_ = 512;
    std::size_t hits_ = 0;
    std::size_t misses_ = 0;
    std::list<Key> lru_;  // 头部是最新
    std::unordered_map<Key, std::pair<GlyphOutline, std::list<Key>::iterator>, KeyHash> map_;
};

// 折线容差：给定字号，返回建议的曲线拍平容差（像素）。
// 小字用相对粗的容差（点少、栅格化快），大字收紧保证笔画不塌。
float suggestFlattenTolerance(float pixelSize);

// 自适应容差：在 suggestFlattenTolerance 基础上，按曲线长度做上限收窄。
// lengthInPx 为该段曲线的估算长度（像素），传 0 表示未知。
float adaptiveFlattenTolerance(float pixelSize, float lengthInPx);

} // namespace nfont
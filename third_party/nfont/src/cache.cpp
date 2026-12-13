#include "nfont/cache.h"

#include <algorithm>

namespace nfont {

OutlineCache::OutlineCache(std::size_t capacity) : capacity_(capacity == 0 ? 1 : capacity) {}

std::size_t OutlineCache::capacity() const {
    std::lock_guard<std::mutex> lk(mu_);
    return capacity_;
}
std::size_t OutlineCache::size() const {
    std::lock_guard<std::mutex> lk(mu_);
    return map_.size();
}
std::size_t OutlineCache::hits() const {
    std::lock_guard<std::mutex> lk(mu_);
    return hits_;
}
std::size_t OutlineCache::misses() const {
    std::lock_guard<std::mutex> lk(mu_);
    return misses_;
}

void OutlineCache::setCapacity(std::size_t capacity) {
    std::lock_guard<std::mutex> lk(mu_);
    capacity_ = capacity == 0 ? 1 : capacity;
    while (map_.size() > capacity_) {
        const Key& k = lru_.back();
        map_.erase(k);
        lru_.pop_back();
    }
}

void OutlineCache::clear() {
    std::lock_guard<std::mutex> lk(mu_);
    map_.clear();
    lru_.clear();
}

void OutlineCache::touch(std::list<Key>::iterator it) {
    if (it != lru_.begin()) lru_.splice(lru_.begin(), lru_, it);
}

bool OutlineCache::contains(const Face& face, uint16_t gid) const {
    const Key k{&face, gid, face.variationHash()};
    std::lock_guard<std::mutex> lk(mu_);
    return map_.find(k) != map_.end();
}

bool OutlineCache::get(const Face& face, uint16_t gid, GlyphOutline& out) {
    const Key k{&face, gid, face.variationHash()};
    {
        std::lock_guard<std::mutex> lk(mu_);
        auto it = map_.find(k);
        if (it != map_.end()) {
            ++hits_;
            touch(it->second.second);
            out = it->second.first;
            return true;
        }
        ++misses_;
    }
    // 解析放到锁外：glyf/gvar 展开可能上万条指令，占着锁会让其它线程排队。
    GlyphOutline fresh;
    if (!face.outline(gid, fresh)) return false;
    out = fresh;
    std::lock_guard<std::mutex> lk(mu_);
    auto it = map_.find(k);
    if (it == map_.end()) {
        lru_.push_front(k);
        map_.emplace(k, std::make_pair(fresh, lru_.begin()));
        while (map_.size() > capacity_) {
            const Key& victim = lru_.back();
            map_.erase(victim);
            lru_.pop_back();
        }
    }
    return true;
}

float suggestFlattenTolerance(float pixelSize) {
    if (!(pixelSize > 0.f)) return 0.2f;
    // 8px 以下：0.45px（点少、笔画不抖）；48px 以上：0.12px；中间线性过渡
    const float lo = 0.45f;
    const float hi = 0.12f;
    if (pixelSize <= 8.f) return lo;
    if (pixelSize >= 48.f) return hi;
    const float t = (pixelSize - 8.f) / 40.f;
    return lo + (hi - lo) * t;
}

float adaptiveFlattenTolerance(float pixelSize, float lengthInPx) {
    float tol = suggestFlattenTolerance(pixelSize);
    if (lengthInPx > 0.f) {
        // 长曲线按长度再收紧，避免大字号下圆弧明显分段
        const float byLength = lengthInPx / 240.f;
        if (byLength < tol) tol = byLength;
        if (tol < 0.05f) tol = 0.05f;
    }
    return tol;
}

} // namespace nfont
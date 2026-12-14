// NakedUI 内核：字形图集（8 位覆盖率，shelf packing + LRU 淘汰）
//
// v0.3 起的变化：
//   1) 图集扩容到 2048²（4K 屏 + 中文大字号的常用场景），尺寸可配置；
//   2) 装不下时不再"整体清空重来"，而是按 LRU 淘汰最久未用的字形，
//      碎片化时再做一次重打包（repack），把存活字形紧凑排布；
//   3) 每个字形的覆盖率位图留一份副本，重打包时不需要重新栅格化；
//   4) 暴露淘汰/重打包计数，便于调试面板观察图集压力。
#pragma once

#include "nakedui/graphics/font.h"

#include <cstdint>
#include <list>
#include <unordered_map>
#include <vector>

namespace nui {

class GlyphAtlas {
public:
    struct Entry {
        int x = 0;
        int y = 0;
        int w = 0;
        int h = 0;
        int offsetX = 0;  // 位图左上角相对字形原点
        int offsetY = 0;  // 相对基线（y 向下，上为负）
        int advance = 0;
    };

    GlyphAtlas();
    explicit GlyphAtlas(int size, std::size_t maxGlyphs = 0);

    // phase = 水平亚像素相位（0..3，四分之一像素）。同一字形最多缓存 4 份。
    const Entry* get(FontId font, GlyphId glyph, int phase = 0);
    const std::vector<uint8_t>& pixels() const { return data_; }
    int width() const { return w_; }
    int height() const { return h_; }
    size_t glyphCount() const { return slots_.size(); }

    // 统计（调试面板 / 单测用）
    std::size_t evictions() const { return evictions_; }
    std::size_t repacks() const { return repacks_; }
    std::size_t residentGlyphs() const { return resident_; }
    std::size_t maxGlyphs() const { return maxGlyphs_; }
    void setMaxGlyphs(std::size_t n) { maxGlyphs_ = n; }

    // 清空（换字体 / 换 DPI 时用）
    void clear();

private:
    struct Slot {
        Entry e;
        std::vector<uint8_t> bits;  // 覆盖率副本，repack 时用
        uint64_t tick = 0;
        bool resident = false;      // 是否在图集里有像素
    };
    struct Shelf {
        int y = 0;
        int x = 0;
        int h = 0;
    };

    bool place(int gw, int gh, int& outX, int& outY);
    void rebuild();
    void evictOne();
    void touch(uint64_t key);

    std::vector<uint8_t> data_;
    int w_ = 2048;
    int h_ = 2048;
    std::vector<Shelf> shelves_;
    std::unordered_map<uint64_t, Slot> slots_;
    std::list<uint64_t> lru_;  // 头部最新，尾部最旧
    std::size_t maxGlyphs_ = 0;
    std::size_t evictions_ = 0;
    std::size_t repacks_ = 0;
    std::size_t resident_ = 0;
    uint64_t clock_ = 0;
};

} // namespace nui
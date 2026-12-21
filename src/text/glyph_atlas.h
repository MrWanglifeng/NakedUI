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

    // ---- 并行栅格化（T2）----
    // Raster 是图集之外的中间态：只承载"轮廓 → 相位位移 → 笔画吸附 → 包围盒 → 覆盖率"。
    // 这一层刻意不碰图集、也不额外调引擎的 advance()（TtfFontEngine 的 advanceCache 是
    // **无锁** unordered_map，并行写就是数据竞争），所以可以在任意线程上跑。
    struct Raster {
        int w = 0;
        int h = 0;
        int offsetX = 0;   // 位图左上角相对字形原点
        int offsetY = 0;   // 相对基线（y 向下，上为负）
        int advance = 0;
        bool blank = false;  // 空字形（空格等）：只有步进，不占图集空间
        std::vector<uint8_t> mask;
    };

    // 纯计算、无共享状态，可任意线程调用。
    // false = 引擎给不出轮廓（调用方自己决定要不要退 bitmap() 兜底）。
    static bool rasterizeGlyph(FontId font, GlyphId glyph, int phase, Raster& out);

    // 仅主线程：装进图集（上限淘汰 + shelf packing + 像素拷贝），返回稳定 Entry。
    // blank 时只登记 advance，不占位图空间。
    const Entry* insertRaster(FontId font, GlyphId glyph, int phase, Raster&& r);

    // 该 (font,glyph,phase) 是否已经处理过（含不占位图的空白字形）。
    // 预热用它跳过：已经装过的不再栅格化。
    bool contains(FontId font, GlyphId glyph, int phase) const;

    // 缓存键：低位塞相位（字形号实际只用低 26 位，左移 2 位不会撞）
    static uint64_t keyOf(FontId font, GlyphId glyph, int phase);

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

    // 图集坐标代际：clear()、重打包（rebuild）、淘汰（evictOne）都会让**已经发出去的
    // Entry 坐标失效**（字形被搬到别处或被别的字形覆盖）。任何把 Entry 坐标烘进缓存
    // 图元的地方（Renderer 的跨帧 Prim 复用）都必须拿这个值当版本号比对，
    // 变了就必须丢弃旧坐标，否则会把邻字的覆盖率当成本字画出来 —— 显示上是整片"花屏"。
    std::uint64_t generation() const { return generation_; }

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
    std::uint64_t generation_ = 0;
};

} // namespace nui
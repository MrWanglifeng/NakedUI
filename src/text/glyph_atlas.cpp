#include "glyph_atlas.h"

#include "../raster/rasterizer.h"
#include "../raster/text_tuning.h"

#include <algorithm>

namespace nui {

namespace {
constexpr int kPadding = 1;
}

GlyphAtlas::GlyphAtlas() = default;

GlyphAtlas::GlyphAtlas(int size, std::size_t maxGlyphs) : maxGlyphs_(maxGlyphs) {
    if (size >= 256) {
        w_ = size;
        h_ = size;
    }
}

void GlyphAtlas::clear() {
    ++generation_;   // 坐标全部作废
    data_.assign(static_cast<size_t>(w_) * static_cast<size_t>(h_), 0);
    shelves_.clear();
    slots_.clear();
    lru_.clear();
    resident_ = 0;
}

bool GlyphAtlas::place(int gw, int gh, int& outX, int& outY) {
    if (gw <= 0 || gh <= 0) return false;
    if (gw + kPadding * 2 > w_ || gh + kPadding * 2 > h_) return false;
    if (data_.empty()) data_.assign(static_cast<size_t>(w_) * static_cast<size_t>(h_), 0);

    // 先找已有 shelf（高度够、剩余宽度够）
    for (Shelf& s : shelves_) {
        if (s.h >= gh && s.x + gw + kPadding <= w_) {
            outX = s.x;
            outY = s.y;
            s.x += gw + kPadding;
            return true;
        }
    }
    // 开新 shelf
    const int y = shelves_.empty() ? kPadding : shelves_.back().y + shelves_.back().h + kPadding;
    if (y + gh + kPadding > h_) return false;
    Shelf s;
    s.y = y;
    s.x = kPadding + gw + kPadding;
    s.h = gh;
    shelves_.push_back(s);
    outX = kPadding;
    outY = y;
    return true;
}

void GlyphAtlas::rebuild() {
    ++generation_;   // 重打包会搬动所有存活字形，旧坐标全部作废
    ++repacks_;
    data_.assign(static_cast<size_t>(w_) * static_cast<size_t>(h_), 0);
    shelves_.clear();
    resident_ = 0;

    std::vector<uint64_t> keys;
    keys.reserve(slots_.size());
    for (auto& kv : slots_) {
        if (kv.second.resident && !kv.second.bits.empty()) keys.push_back(kv.first);
    }
    // 高的先放，减少碎片
    std::sort(keys.begin(), keys.end(), [this](uint64_t a, uint64_t b) {
        return slots_[a].e.h > slots_[b].e.h;
    });
    for (uint64_t k : keys) {
        Slot& s = slots_[k];
        int ax = 0, ay = 0;
        if (!place(s.e.w, s.e.h, ax, ay)) {
            s.resident = false;  // 实在放不下就退回未驻留，下次取用时再栅格化
            continue;
        }
        s.e.x = ax;
        s.e.y = ay;
        for (int y = 0; y < s.e.h; ++y) {
            uint8_t* dst = data_.data() + static_cast<size_t>(ay + y) * w_ + ax;
            const uint8_t* src = s.bits.data() + static_cast<size_t>(y) * s.e.w;
            std::copy(src, src + s.e.w, dst);
        }
        ++resident_;
    }
}

void GlyphAtlas::evictOne() {
    // 淘汰后这块坐标会被后续字形复用，旧坐标同样不能再用
    ++generation_;
    while (!lru_.empty()) {
        const uint64_t key = lru_.back();
        lru_.pop_back();
        auto it = slots_.find(key);
        if (it == slots_.end()) continue;
        if (it->second.resident) --resident_;
        slots_.erase(it);
        ++evictions_;
        return;
    }
}

void GlyphAtlas::touch(uint64_t key) {
    auto& slot = slots_[key];
    slot.tick = ++clock_;
    for (auto it = lru_.begin(); it != lru_.end(); ++it) {
        if (*it == key) {
            lru_.splice(lru_.begin(), lru_, it);
            return;
        }
    }
    lru_.push_front(key);
}

uint64_t GlyphAtlas::keyOf(FontId font, GlyphId glyph, int phase) {
    // 低位塞相位：字形号实际只用低 26 位（槽位<<16 | gid），左移 2 位不会撞
    return (static_cast<uint64_t>(font) << 32) | ((static_cast<uint64_t>(glyph) & 0x3FFFFFFFull) << 2) |
           static_cast<uint64_t>(phase & 3);
}

bool GlyphAtlas::contains(FontId font, GlyphId glyph, int phase) const {
    // 判"这个 key 处理过没有"，不是"图集里有没有像素"：空白字形（空格）插入后
    // resident=false（它确实不占位图），但再栅格化一次也不会有别的结果，
    // 预取必须能跳过它，否则每帧都要重排一次空格。
    return slots_.find(keyOf(font, glyph, phase)) != slots_.end();
}

// 纯计算的一段：轮廓 → 相位位移 → 竖笔/横笔吸附 → 掩码包围盒 → 覆盖率。
// 不读写任何成员，因此可以并行跑。注意这里**不调 fe->advance()**：
// TtfFontEngine::outline() 自己会取 advance（advanceCache 无锁），所以调用方要保证
// 那双读是安全的——预取路径的做法是在并行前先把 advance 全部填进缓存。
bool GlyphAtlas::rasterizeGlyph(FontId font, GlyphId glyph, int phase, Raster& out) {
    out.w = 0;
    out.h = 0;
    out.offsetX = 0;
    out.offsetY = 0;
    out.advance = 0;
    out.blank = false;
    out.mask.clear();

    FontEngine* fe = fontEngine();
    if (!fe) return false;

    GlyphOutline outline;
    if (!fe->outline(font, glyph, outline)) return false;
    if (outline.contours.empty()) {
        // 空字形（空格、不占位控制符）：只有步进。advance 由 insertRaster 在主线程补。
        out.blank = true;
        return true;
    }

    // 亚像素：整张掩码按相位右移 sp/4，落笔时仍用整数位置，偏移量由 offsetX 吸收。
    // 位移后的轮廓再交给竖笔吸附（吸附目标是"绝对整数像素"，与相位叠加正好对齐）。
    const float phasePx = static_cast<float>(phase & 3) * 0.25f;
    if (phasePx != 0.f) {
        for (auto& c : outline.contours) {
            for (auto& p : c) p.x += phasePx;
        }
    }
    // 轮廓已是像素坐标：先做笔画吸附，再算掩码包围盒（吸附可能把边推到整数边界外一点点）。
    // 竖笔管"左右"的锐利，横笔管"上下"的锐利；小字发糊两边都有份。
    if (textTuning().stemAlign) alignVerticalStems(outline.contours, 1.f);
    if (textTuning().hStemAlign) alignHorizontalStems(outline.contours, 1.f);
    const Rect b = contoursBounds(outline.contours);
    out.advance = static_cast<int>(outline.advance);
    out.offsetX = b.x;
    out.offsetY = b.y;
    out.w = b.w + 1;
    out.h = b.h + 1;
    if (out.w <= 0 || out.h <= 0) {
        out.blank = true;
        return true;
    }
    for (auto& c : outline.contours) {
        for (auto& p : c) {
            p.x -= static_cast<float>(b.x);
            p.y -= static_cast<float>(b.y);
        }
    }
    Rasterizer::coverage(outline.contours, out.w, out.h, out.mask);
    return true;
}

const GlyphAtlas::Entry* GlyphAtlas::insertRaster(FontId font, GlyphId glyph, int phase, Raster&& r) {
    const uint64_t key = keyOf(font, glyph, phase);

    if (r.blank || r.w <= 0 || r.h <= 0 || r.mask.empty()) {
        // 空白字形（空格等）：只记 advance，不占位图空间。
        // advance 必须走引擎（与 outline.advance 的口径不同），这一步只在主线程发生。
        FontEngine* fe = fontEngine();
        Slot& s = slots_[key];
        s.e = Entry();
        s.e.advance = fe ? fe->advance(font, glyph) : 0;
        s.resident = false;
        s.bits.clear();
        touch(key);
        return &slots_[key].e;
    }

    // 上限保护：先按上限淘汰
    if (maxGlyphs_ > 0 && slots_.size() >= maxGlyphs_) {
        while (slots_.size() >= maxGlyphs_ && !lru_.empty()) evictOne();
    }

    int ax = 0, ay = 0;
    bool ok = place(r.w, r.h, ax, ay);
    if (!ok) {
        // 碎片化：重打包一次再试
        rebuild();
        ok = place(r.w, r.h, ax, ay);
    }
    while (!ok) {
        if (lru_.empty()) return nullptr;
        evictOne();
        rebuild();
        ok = place(r.w, r.h, ax, ay);
    }

    for (int y = 0; y < r.h; ++y) {
        uint8_t* dst = data_.data() + static_cast<size_t>(ay + y) * w_ + ax;
        const uint8_t* src = r.mask.data() + static_cast<size_t>(y) * r.w;
        std::copy(src, src + r.w, dst);
    }

    Entry e;
    e.x = ax;
    e.y = ay;
    e.w = r.w;
    e.h = r.h;
    e.offsetX = r.offsetX;
    e.offsetY = r.offsetY;
    e.advance = r.advance;

    Slot& s = slots_[key];
    s.e = e;
    s.bits = std::move(r.mask);
    s.resident = true;
    ++resident_;
    touch(key);
    return &slots_[key].e;
}

const GlyphAtlas::Entry* GlyphAtlas::get(FontId font, GlyphId glyph, int phase) {
    phase &= 3;
    const uint64_t key = keyOf(font, glyph, phase);
    auto it = slots_.find(key);
    if (it != slots_.end() && it->second.resident) {
        touch(key);
        return &it->second.e;
    }

    Raster r;
    if (!rasterizeGlyph(font, glyph, phase, r) || r.blank) {
        // 轮廓这条路给不出掩码：退回引擎位图（GDI 的 DC 绑定线程，这条只在主线程走）
        FontEngine* fe = fontEngine();
        GlyphBitmap bm;
        if (fe && fe->bitmap(font, glyph, bm) && bm.width > 0 && bm.height > 0) {
            r = Raster();
            r.w = bm.width;
            r.h = bm.height;
            r.offsetX = bm.offsetX;
            r.offsetY = bm.offsetY;
            r.advance = bm.advance;
            r.mask = std::move(bm.coverage);
        } else {
            r = Raster();
            r.blank = true;
        }
    }
    return insertRaster(font, glyph, phase, std::move(r));
}

} // namespace nui
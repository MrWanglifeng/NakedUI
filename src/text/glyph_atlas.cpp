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

const GlyphAtlas::Entry* GlyphAtlas::get(FontId font, GlyphId glyph, int phase) {
    phase &= 3;
    // 低位塞相位：字形号实际只用低 26 位（槽位<<16 | gid），左移 2 位不会撞
    const uint64_t key = (static_cast<uint64_t>(font) << 32) | ((static_cast<uint64_t>(glyph) & 0x3FFFFFFFull) << 2) |
                         static_cast<uint64_t>(phase);
    auto it = slots_.find(key);
    if (it != slots_.end() && it->second.resident) {
        touch(key);
        return &it->second.e;
    }

    FontEngine* fe = fontEngine();
    if (!fe) return nullptr;

    Entry e;
    bool have = false;
    std::vector<uint8_t> mask;
    int maskW = 0;
    int maskH = 0;

    GlyphOutline outline;
    if (fe->outline(font, glyph, outline) && !outline.contours.empty()) {
        // 亚像素：整张掩码按相位右移 sp/4，落笔时仍用整数位置，偏移量由 offsetX 吸收。
        // 位移后的轮廓再交给竖笔吸附（吸附目标是"绝对整数像素"，与相位叠加正好对齐）。
        const float phasePx = static_cast<float>(phase) * 0.25f;
        if (phasePx != 0.f) {
            for (auto& c : outline.contours) {
                for (auto& p : c) p.x += phasePx;
            }
        }
        // 轮廓已是像素坐标：先做笔画吸附，再算掩码包围盒（吸附可能把边推到整数边界外一点点）。
        // 竖笔管"左右"的锐利，横笔管"上下"的锐利；小字发糊两边都有份。
        if (textTuning().stemAlign) alignVerticalStems(outline.contours, 1.f);
        if (textTuning().hStemAlign) alignHorizontalStems(outline.contours, 1.f);
        Rect b = contoursBounds(outline.contours);
        e.advance = outline.advance;
        e.offsetX = b.x;
        e.offsetY = b.y;
        maskW = b.w + 1;
        maskH = b.h + 1;
        if (maskW > 0 && maskH > 0) {
            for (auto& c : outline.contours) {
                for (auto& p : c) {
                    p.x -= static_cast<float>(b.x);
                    p.y -= static_cast<float>(b.y);
                }
            }
            Rasterizer::coverage(outline.contours, maskW, maskH, mask);
            have = true;
        }
    } else {
        GlyphBitmap bm;
        if (fe->bitmap(font, glyph, bm) && bm.width > 0 && bm.height > 0) {
            e.advance = bm.advance;
            e.offsetX = bm.offsetX;
            e.offsetY = bm.offsetY;
            maskW = bm.width;
            maskH = bm.height;
            mask = std::move(bm.coverage);
            have = true;
        }
    }

    if (!have) {
        // 空白字形（空格等）：只记 advance，不占位图空间
        Slot& s = slots_[key];
        s.e = Entry();
        s.e.advance = fe->advance(font, glyph);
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
    bool ok = place(maskW, maskH, ax, ay);
    if (!ok) {
        // 碎片化：重打包一次再试
        rebuild();
        ok = place(maskW, maskH, ax, ay);
    }
    while (!ok) {
        if (lru_.empty()) return nullptr;
        evictOne();
        rebuild();
        ok = place(maskW, maskH, ax, ay);
    }

    for (int y = 0; y < maskH; ++y) {
        uint8_t* dst = data_.data() + static_cast<size_t>(ay + y) * w_ + ax;
        const uint8_t* src = mask.data() + static_cast<size_t>(y) * maskW;
        std::copy(src, src + maskW, dst);
    }

    e.x = ax;
    e.y = ay;
    e.w = maskW;
    e.h = maskH;

    Slot& s = slots_[key];
    s.e = e;
    s.bits = std::move(mask);
    s.resident = true;
    ++resident_;
    touch(key);
    return &slots_[key].e;
}

} // namespace nui
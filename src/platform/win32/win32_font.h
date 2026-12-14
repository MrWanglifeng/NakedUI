// NakedUI Win32 字体引擎：用 GDI 取字形轮廓（GGO_NATIVE），不做栅格化
#pragma once

#include "nakedui/graphics/font.h"

#include <windows.h>

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace nui {
namespace win32 {

class Win32FontEngine : public FontEngine {
public:
    Win32FontEngine();
    ~Win32FontEngine() override;

    FontId createFont(const FontSpec& spec, float scale) override;
    int lineHeight(FontId id) override;
    int ascent(FontId id) override;
    GlyphId glyph(FontId id, uint32_t codepoint) override;
    int advance(FontId id, GlyphId glyph) override;
    bool outline(FontId id, GlyphId glyph, GlyphOutline& out) override;
    bool bitmap(FontId id, GlyphId glyph, GlyphBitmap& out) override;

private:
    struct Face {
        HFONT hfont = nullptr;
        int lineHeight = 0;
        int ascent = 0;
        double unitsToPx = 1.0;
        std::unordered_map<uint32_t, GlyphId> glyphCache;
        std::unordered_map<GlyphId, int> advanceCache;
    };

    Face* face(FontId id);
    bool selectFont(Face* f);
    void unselectFont(HGDIOBJ old);

    HDC dc_ = nullptr;
    HBITMAP bmp_ = nullptr;
    HBITMAP oldBmp_ = nullptr;
    std::vector<std::unique_ptr<Face>> faces_;
    std::unordered_map<std::string, FontId> cache_;
};

} // namespace win32
} // namespace nui
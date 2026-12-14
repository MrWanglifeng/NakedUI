#include "win32_font.h"

#include "nakedui/data/string.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace nui {
namespace win32 {

namespace {

inline double fixedToDouble(const FIXED& f) {
    return static_cast<double>(f.value) + static_cast<double>(f.fract) / 65536.0;
}

inline PointF toPoint(const POINTFX& p, double unitsToPx) {
    return PointF(static_cast<float>(fixedToDouble(p.x) * unitsToPx),
                  static_cast<float>(-fixedToDouble(p.y) * unitsToPx));
}

inline POINTFX midpointFx(const POINTFX& a, const POINTFX& b) {
    POINTFX m{};
    m.x.value = static_cast<SHORT>((a.x.value + b.x.value) / 2);
    m.x.fract = static_cast<WORD>((a.x.fract + b.x.fract) / 2);
    m.y.value = static_cast<SHORT>((a.y.value + b.y.value) / 2);
    m.y.fract = static_cast<WORD>((a.y.fract + b.y.fract) / 2);
    return m;
}

void flattenQuad(std::vector<PointF>& out, const PointF& p0, const PointF& c, const PointF& p1) {
    const float dx = p1.x - p0.x;
    const float dy = p1.y - p0.y;
    const float len = std::sqrt(dx * dx + dy * dy);
    int steps = static_cast<int>(len * 0.6f) + 3;
    if (steps < 3) steps = 3;
    if (steps > 20) steps = 20;
    for (int i = 1; i <= steps; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        const float mt = 1.f - t;
        out.push_back(PointF(mt * mt * p0.x + 2.f * mt * t * c.x + t * t * p1.x,
                             mt * mt * p0.y + 2.f * mt * t * c.y + t * t * p1.y));
    }
}

bool parseNativeOutline(const BYTE* buf, DWORD size, double unitsToPx, GlyphOutline& out) {
    const BYTE* p = buf;
    const BYTE* end = buf + size;
    while (p + sizeof(TTPOLYGONHEADER) <= end) {
        const auto* poly = reinterpret_cast<const TTPOLYGONHEADER*>(p);
        if (poly->cb < sizeof(TTPOLYGONHEADER)) break;
        const BYTE* polyEnd = p + poly->cb;
        if (polyEnd > end) break;

        std::vector<PointF> contour;
        PointF start = toPoint(poly->pfxStart, unitsToPx);
        contour.push_back(start);

        const BYTE* q = p + sizeof(TTPOLYGONHEADER);
        POINTFX cur = poly->pfxStart;
        while (q + offsetof(TTPOLYCURVE, apfx) <= polyEnd) {
            const auto* curve = reinterpret_cast<const TTPOLYCURVE*>(q);
            const size_t need = offsetof(TTPOLYCURVE, apfx) + static_cast<size_t>(curve->cpfx) * sizeof(POINTFX);
            if (q + need > polyEnd || curve->cpfx == 0) break;

            if (curve->wType == TT_PRIM_LINE) {
                for (WORD i = 0; i < curve->cpfx; ++i) contour.push_back(toPoint(curve->apfx[i], unitsToPx));
                cur = curve->apfx[curve->cpfx - 1];
            } else if (curve->wType == TT_PRIM_QSPLINE) {
                for (WORD i = 0; i + 1 < curve->cpfx; ++i) {
                    const POINTFX ctrl = curve->apfx[i];
                    POINTFX dest{};
                    if (i + 2 < curve->cpfx) {
                        dest = midpointFx(curve->apfx[i], curve->apfx[i + 1]);
                    } else {
                        dest = curve->apfx[curve->cpfx - 1];
                    }
                    flattenQuad(contour, toPoint(cur, unitsToPx), toPoint(ctrl, unitsToPx), toPoint(dest, unitsToPx));
                    cur = dest;
                }
            }
            q += need;
        }

        if (contour.size() >= 3) out.contours.push_back(std::move(contour));
        p = polyEnd;
    }
    return !out.contours.empty();
}

} // namespace

Win32FontEngine::Win32FontEngine() {
    dc_ = CreateCompatibleDC(nullptr);
    if (dc_) {
        bmp_ = CreateCompatibleBitmap(dc_, 1, 1);
        if (bmp_) oldBmp_ = static_cast<HBITMAP>(SelectObject(dc_, bmp_));
        SetBkMode(dc_, TRANSPARENT);
        SetTextColor(dc_, RGB(255, 255, 255));
    }
}

Win32FontEngine::~Win32FontEngine() {
    for (auto& f : faces_) {
        if (f->hfont) DeleteObject(f->hfont);
    }
    faces_.clear();
    if (dc_) {
        if (oldBmp_) SelectObject(dc_, oldBmp_);
        DeleteDC(dc_);
    }
    if (bmp_) DeleteObject(bmp_);
}

Win32FontEngine::Face* Win32FontEngine::face(FontId id) {
    if (id == 0 || id > faces_.size()) return nullptr;
    return faces_[id - 1].get();
}

bool Win32FontEngine::selectFont(Face* f) { return f && dc_ && f->hfont; }

void Win32FontEngine::unselectFont(HGDIOBJ old) {
    if (dc_ && old) SelectObject(dc_, old);
}

FontId Win32FontEngine::createFont(const FontSpec& spec, float scale) {
    if (!dc_) return 0;

    const int px = std::max(1, static_cast<int>(std::lround(spec.pointSize * scale * 96.0 / 72.0)));

    // GDI 没有可变字体：wght 轴退化成字重（就近取 100 的整数倍），别的轴只能忽略。
    // 这样至少 wght 400/700 的界面在这条后端上不会整段变成同一个粗细。
    int weight = spec.bold ? FW_BOLD : FW_NORMAL;
    for (const FontAxis& a : spec.axes) {
        if (a.tag != "wght") continue;
        const int w = static_cast<int>(std::lround(a.value / 100.f)) * 100;
        weight = std::max(100, std::min(900, w));
    }

    char key[320];
    std::snprintf(key, sizeof(key), "%s|%d|%d|%d|%d", spec.family.c_str(), px, spec.bold ? 1 : 0,
                  spec.italic ? 1 : 0, weight);
    const auto it = cache_.find(key);
    if (it != cache_.end()) return it->second;

    LOGFONTW lf{};
    lf.lfHeight = -px;
    lf.lfWeight = weight;
    lf.lfItalic = spec.italic ? TRUE : FALSE;
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfOutPrecision = OUT_TT_PRECIS;
    lf.lfQuality = ANTIALIASED_QUALITY;
    const std::wstring wfam = toWide(spec.family);
    // 不用 wcsncpy：MSVC 会报 C4996（弃用），MinGW 又没有 wcsncpy_s，两边都不干净。
    // lfFaceName 是定长数组，手工截断拷贝即可，尾部补 0。
    lf.lfFaceName[0] = L'\0';
    if (!wfam.empty()) {
        const size_t n = (std::min)(wfam.size(), static_cast<size_t>(LF_FACESIZE - 1));
        std::memcpy(lf.lfFaceName, wfam.data(), n * sizeof(wchar_t));
        lf.lfFaceName[n] = L'\0';
    }

    HFONT hf = CreateFontIndirectW(&lf);
    if (!hf) return 0;

    HGDIOBJ old = SelectObject(dc_, hf);
    TEXTMETRICW tm{};
    GetTextMetricsW(dc_, &tm);

    auto f = std::make_unique<Face>();
    f->hfont = hf;
    f->lineHeight = tm.tmHeight;
    f->ascent = tm.tmAscent;

    const UINT size = GetOutlineTextMetricsW(dc_, 0, nullptr);
    if (size > 0) {
        std::vector<BYTE> buf(size);
        auto* otm = reinterpret_cast<OUTLINETEXTMETRICW*>(buf.data());
        GetOutlineTextMetricsW(dc_, size, otm);
        // 说明：GGO_NATIVE 返回的坐标已经是"当前字体像素尺寸"下的设备像素（y 向上），
        // 实测字形包围盒与 GLYPHMETRICS.gmBlackBox 完全一致，因此不再做任何缩放。
        f->unitsToPx = 1.0;
    }

    SelectObject(dc_, old);

    if (f->lineHeight <= 0) f->lineHeight = px;
    if (f->ascent <= 0) f->ascent = px * 3 / 4;

    faces_.push_back(std::move(f));
    const FontId id = static_cast<FontId>(faces_.size());
    cache_[key] = id;
    return id;
}

int Win32FontEngine::lineHeight(FontId id) {
    Face* f = face(id);
    return f ? f->lineHeight : 0;
}

int Win32FontEngine::ascent(FontId id) {
    Face* f = face(id);
    return f ? f->ascent : 0;
}

GlyphId Win32FontEngine::glyph(FontId id, uint32_t codepoint) {
    Face* f = face(id);
    if (!f || !dc_) return 0;
    const auto it = f->glyphCache.find(codepoint);
    if (it != f->glyphCache.end()) return it->second;

    wchar_t wbuf[2] = {0, 0};
    int wlen = 0;
    if (codepoint < 0x10000) {
        wbuf[0] = static_cast<wchar_t>(codepoint);
        wlen = 1;
    } else {
        const uint32_t v = codepoint - 0x10000;
        wbuf[0] = static_cast<wchar_t>(0xD800 + (v >> 10));
        wbuf[1] = static_cast<wchar_t>(0xDC00 + (v & 0x3FF));
        wlen = 2;
    }

    HGDIOBJ old = SelectObject(dc_, f->hfont);
    WORD idx[2] = {0, 0};
    const DWORD got = GetGlyphIndicesW(dc_, wbuf, wlen, idx, GGI_MARK_NONEXISTING_GLYPHS);
    SelectObject(dc_, old);

    GlyphId g = 0;
    if (got != GDI_ERROR && got > 0 && idx[0] != 0xFFFF) g = idx[0];
    f->glyphCache[codepoint] = g;
    return g;
}

int Win32FontEngine::advance(FontId id, GlyphId glyph) {
    Face* f = face(id);
    if (!f || !dc_) return 0;
    const auto it = f->advanceCache.find(glyph);
    if (it != f->advanceCache.end()) return it->second;

    HGDIOBJ old = SelectObject(dc_, f->hfont);
    MAT2 mat{};
    mat.eM11.value = 1;
    mat.eM22.value = 1;
    GLYPHMETRICS gm{};
    const DWORD r = GetGlyphOutlineW(dc_, glyph, GGO_METRICS | GGO_GLYPH_INDEX, &gm, 0, nullptr, &mat);
    SelectObject(dc_, old);

    const int adv = (r != GDI_ERROR) ? gm.gmCellIncX : 0;
    f->advanceCache[glyph] = adv;
    return adv;
}

bool Win32FontEngine::outline(FontId id, GlyphId glyph, GlyphOutline& out) {
    Face* f = face(id);
    if (!f || !dc_) return false;

    HGDIOBJ old = SelectObject(dc_, f->hfont);
    MAT2 mat{};
    mat.eM11.value = 1;
    mat.eM22.value = 1;
    GLYPHMETRICS gm{};
    const DWORD flags = GGO_NATIVE | GGO_GLYPH_INDEX;

    const DWORD size = GetGlyphOutlineW(dc_, glyph, flags, &gm, 0, nullptr, &mat);
    bool ok = false;
    if (size != GDI_ERROR && size > 0) {
        std::vector<BYTE> buf(size);
        if (GetGlyphOutlineW(dc_, glyph, flags, &gm, size, buf.data(), &mat) != GDI_ERROR) {
            ok = parseNativeOutline(buf.data(), size, f->unitsToPx, out);
        }
    }
    SelectObject(dc_, old);

    out.advance = gm.gmCellIncX;
    if (ok) f->advanceCache[glyph] = out.advance;
    return ok;
}

bool Win32FontEngine::bitmap(FontId id, GlyphId glyph, GlyphBitmap& out) {
    Face* f = face(id);
    if (!f || !dc_) return false;

    HGDIOBJ old = SelectObject(dc_, f->hfont);
    MAT2 mat{};
    mat.eM11.value = 1;
    mat.eM22.value = 1;
    GLYPHMETRICS gm{};
    const DWORD flags = GGO_GRAY8_BITMAP | GGO_GLYPH_INDEX;

    const DWORD size = GetGlyphOutlineW(dc_, glyph, flags, &gm, 0, nullptr, &mat);
    bool ok = false;
    if (size != GDI_ERROR && size > 0 && gm.gmBlackBoxX > 0 && gm.gmBlackBoxY > 0) {
        std::vector<BYTE> buf(size);
        if (GetGlyphOutlineW(dc_, glyph, flags, &gm, size, buf.data(), &mat) != GDI_ERROR) {
            const int stride = (gm.gmBlackBoxX + 3) & ~3;
            out.width = static_cast<int>(gm.gmBlackBoxX);
            out.height = static_cast<int>(gm.gmBlackBoxY);
            out.offsetX = gm.gmptGlyphOrigin.x;
            out.offsetY = gm.gmptGlyphOrigin.y;
            out.advance = gm.gmCellIncX;
            out.coverage.resize(static_cast<size_t>(out.width) * static_cast<size_t>(out.height));
            for (int y = 0; y < out.height; ++y) {
                const BYTE* src = buf.data() + static_cast<size_t>(y) * stride;
                uint8_t* dst = out.coverage.data() + static_cast<size_t>(y) * out.width;
                for (int x = 0; x < out.width; ++x) {
                    const int v = src[x] * 255 / 64;  // GGO_GRAY8 是 0..64
                    dst[x] = static_cast<uint8_t>(std::min(255, v));
                }
            }
            ok = true;
        }
    }
    SelectObject(dc_, old);
    return ok;
}

} // namespace win32
} // namespace nui
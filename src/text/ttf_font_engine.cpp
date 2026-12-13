#include "ttf_font_engine.h"

#include "nakedui/image.h"

#include "nfont/cache.h"
#include "nfont/color.h"
#include "nfont/embolden.h"
#include "nfont/face.h"
#include "nfont/fallback.h"
#include "nfont/hint.h"
#include "nfont/outline.h"
#include "nfont/position.h"
#include "nfont/shape.h"
#include "nfont/subset.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <cstring>
#include <list>
#include <map>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace nui {

namespace {

// nfont 不内置 PNG/inflate（它零依赖），位图字形只给原始 PNG 字节；
// 解码直接复用内核已有的 png::decodePng，出预乘 BGRA，和 Surface 同一套表示。
bool decodePngForGlyph(const uint8_t* data, size_t size, int& w, int& h,
                       std::vector<uint32_t>& pixels, std::string* error) {
    const ImageRef img = png::decodePng(data, size);
    if (!img || img->width <= 0 || img->height <= 0) {
        if (error) *error = png::lastError();
        return false;
    }
    w = img->width;
    h = img->height;
    pixels = img->pixels;
    return true;
}

// 缺字时的回退链。顺序即优先级，前两个覆盖中文与西文正文，
// 后三个只负责"符号/emoji 一定有字"——没有它们，emoji 与冷僻符号会画成方框。
constexpr const char* kFallbackFamilies[] = {"Microsoft YaHei UI", "Segoe UI", "Arial",
                                             "Segoe UI Symbol",  "Segoe UI Emoji", "Tahoma"};

// 按码位判断"这串字符更该由谁画"：emoji 直接找 Emoji 字体，别让正文族去抢。
// 返回的字符串是优先族名（可空 = 走上面的默认顺序）。
const char* preferredFallbackFor(uint32_t cp) {
    if ((cp >= 0x1F000 && cp <= 0x1FAFF) || (cp >= 0x2600 && cp <= 0x27BF) || (cp >= 0xFE00 && cp <= 0xFE0F) ||
        (cp >= 0x1F1E6 && cp <= 0x1F1FF) || cp == 0x200D) {
        return "Segoe UI Emoji";
    }
    // 箭头、几何图形、制表符：Segoe UI Symbol 覆盖最全
    if ((cp >= 0x2190 && cp <= 0x21FF) || (cp >= 0x25A0 && cp <= 0x25FF) || (cp >= 0x2500 && cp <= 0x257F) ||
        (cp >= 0x2B00 && cp <= 0x2BFF)) {
        return "Segoe UI Symbol";
    }
    if ((cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0x3400 && cp <= 0x4DBF) || (cp >= 0x3000 && cp <= 0x303F) ||
        (cp >= 0xFF00 && cp <= 0xFFEF) || (cp >= 0x20000 && cp <= 0x2FA1F)) {
        return "Microsoft YaHei UI";
    }
    return nullptr;
}

// ---- COLR 扁平化：把 nfont 的 Paint 树/图层表换成"gid 轮廓 + brush + 仿射" ----
// 所有几何变换（Transform/Rotate/Skew/Scale/Translate）都精确累乘进 A，
// 到叶子时把 A 拆成"相对基础缩放"的矩阵挂到 ColorLayer::m 上，渐变几何直接用 A 变换。
// 仍属近似的只有 Composite 的混合模式（统一按 source-over 叠放，背景先、前景后）。

Color scaleAlpha(const Color& c, float alpha) {
    const int a = static_cast<int>(static_cast<float>(c.a) * alpha + 0.5f);
    return Color(c.r, c.g, c.b, static_cast<uint8_t>(a < 0 ? 0 : (a > 255 ? 255 : a)));
}

Color paletteColor(const std::vector<nfont::ColorRGBA>& pal, uint16_t index, const Color& fg) {
    if (index == 0xFFFF || index >= pal.size()) return fg;
    return Color(pal[index].r, pal[index].g, pal[index].b, pal[index].a);
}

// 字体单位 → 设备像素的仿射：x' = a*x + c*y + e，y' = b*x + d*y + f
// 和 COLR v1 affine2x2 的字段顺序一致（a=xx, b=yx, c=xy, d=yy），少一次转置。
struct Aff {
    float a = 1.f, b = 0.f, c = 0.f, d = 1.f, e = 0.f, f = 0.f;
};

// 单轴换算（用基础缩放时走这两个，等价于 A 只含 s 与 -s）
inline float px(float v, float scale) { return v * scale; }
inline float py(float v, float scale) { return -v * scale; }

Aff affMul(const Aff& A, const Aff& B) {  // A∘B：先 B 后 A
    Aff r;
    r.a = A.a * B.a + A.c * B.b;
    r.b = A.b * B.a + A.d * B.b;
    r.c = A.a * B.c + A.c * B.d;
    r.d = A.b * B.c + A.d * B.d;
    r.e = A.a * B.e + A.c * B.f + A.e;
    r.f = A.b * B.e + A.d * B.f + A.f;
    return r;
}

PointF affApply(const Aff& A, float x, float y) {
    return PointF(A.a * x + A.c * y + A.e, A.b * x + A.d * y + A.f);
}

Aff affTranslate(float e, float f) {
    Aff m;
    m.e = e;
    m.f = f;
    return m;
}

Aff aroundCenter(const Aff& M, float cx, float cy) {  // T(c)·M·T(-c)
    return affMul(affTranslate(cx, cy), affMul(M, affTranslate(-cx, -cy)));
}

// 把一个绘制节点的几何变换翻成仿射（角度单位是弧度，正方向为字体坐标系的逆时针）
Aff nodeTransform(const nfont::PaintNode& n) {
    Aff t;
    switch (n.kind) {
    case nfont::PaintKind::Translate:
        t.e = n.e;
        t.f = n.f;
        return t;
    case nfont::PaintKind::Transform:
        t.a = n.a;
        t.b = n.b;
        t.c = n.c;
        t.d = n.d;
        t.e = n.e;
        t.f = n.f;
        return t;
    case nfont::PaintKind::Scale:
    case nfont::PaintKind::ScaleUniform:
        t.a = n.a;
        t.d = n.d;
        return t;
    case nfont::PaintKind::ScaleAroundCenter:
    case nfont::PaintKind::ScaleUniformAroundCenter:
        t.a = n.a;
        t.d = n.d;
        return aroundCenter(t, n.e, n.f);
    case nfont::PaintKind::Rotate:
    case nfont::PaintKind::RotateAroundCenter: {
        const float cs = std::cos(n.startAngle);
        const float sn = std::sin(n.startAngle);
        t.a = cs;
        t.c = -sn;
        t.b = sn;
        t.d = cs;
        if (n.kind == nfont::PaintKind::RotateAroundCenter) return aroundCenter(t, n.e, n.f);
        return t;
    }
    case nfont::PaintKind::Skew:
    case nfont::PaintKind::SkewAroundCenter: {
        t.c = std::tan(n.startAngle);  // xSkewAngle：x' = x + tan(a)*y
        t.b = std::tan(n.endAngle);    // ySkewAngle：y' = tan(a)*x + y
        if (n.kind == nfont::PaintKind::SkewAroundCenter) return aroundCenter(t, n.e, n.f);
        return t;
    }
    default:
        return t;
    }
}

Brush brushOf(const nfont::PaintNode& node, const std::vector<nfont::ColorRGBA>& pal, const Color& fg,
              const Aff& A, float alpha) {
    // 渐变几何按 A 直接变到设备空间；色标顺序遇到镜像（det<0）要反转，否则颜色会绕着走
    const float det = A.a * A.d - A.b * A.c;
    auto emitStops = [&](Brush& b, const std::vector<nfont::GradientStop>& stops) {
        if (det >= 0.f) {
            for (const nfont::GradientStop& st : stops) {
                b.stop(st.offset, scaleAlpha(paletteColor(pal, st.paletteIndex, fg), alpha * st.alpha));
            }
        } else {
            for (auto it = stops.rbegin(); it != stops.rend(); ++it) {
                b.stop(1.f - it->offset,
                       scaleAlpha(paletteColor(pal, it->paletteIndex, fg), alpha * it->alpha));
            }
        }
    };

    switch (node.kind) {
    case nfont::PaintKind::Solid:
        return Brush::solid(scaleAlpha(paletteColor(pal, node.paletteIndex, fg), alpha));
    case nfont::PaintKind::LinearGradient: {
        const PointF p0 = affApply(A, node.p0x, node.p0y);
        const PointF p1 = affApply(A, node.p1x, node.p1y);
        Brush b = Brush::linear(p0, p1);
        emitStops(b, node.stops);
        return b;
    }
    case nfont::PaintKind::RadialGradient: {
        // 用外圆（c1/r1）：内圆在 UI 尺寸下几乎看不出来
        const PointF c1 = affApply(A, node.p1x, node.p1y);
        const float r = std::max(1.f, px(node.r1, std::sqrt(std::fabs(det))));
        Brush b = Brush::radial(c1, r);
        emitStops(b, node.stops);
        return b;
    }
    case nfont::PaintKind::SweepGradient: {
        const PointF c = affApply(A, node.p0x, node.p0y);
        // 角度要跟着线性部分转，y 翻转/镜像会改方向
        auto devAngle = [&](float phi) {
            const float cx = std::cos(phi);
            const float sy = std::sin(phi);
            return std::atan2(A.b * cx + A.d * sy, A.a * cx + A.c * sy);
        };
        const float start = devAngle(node.startAngle);
        float end = devAngle(node.endAngle);
        Brush b;
        if (end < start) {
            // 采样器只按"逆时针递增"扫，方向反了就换成等价的一条弧
            b = Brush::sweep(c, end, start);
            std::vector<nfont::GradientStop> rev(node.stops.rbegin(), node.stops.rend());
            for (nfont::GradientStop& st : rev) st.offset = 1.f - st.offset;
            emitStops(b, rev);
        } else {
            b = Brush::sweep(c, start, end);
            emitStops(b, node.stops);
        }
        return b;
    }
    default:
        return Brush();
    }
}

// A：当前"绘制"的变换（影响 brush 几何）；shape：字形轮廓的变换。
// COLR v1 里 PaintGlyph 之后的 Transform 只作用于 paint（渐变等），不再动轮廓，
// 所以这两条变换链必须分开走，否则字形会被旋转/放错地方。
void appendPaint(const nfont::Face& face, const nfont::PaintNode& node,
                 const std::vector<nfont::ColorRGBA>& pal, const Color& fg, float scale, const Aff& A,
                 const Aff& shape, float alpha, uint16_t shapeGlyph, int depth,
                 std::vector<ColorLayer>& out) {
    if (depth > 16 || out.size() > 256) return;
    const float a = alpha * node.alpha;

    switch (node.kind) {
    case nfont::PaintKind::Layers:
        for (const nfont::PaintNode& child : node.children) {
            appendPaint(face, child, pal, fg, scale, A, shape, a, shapeGlyph, depth + 1, out);
        }
        return;
    case nfont::PaintKind::Glyph:
        for (const nfont::PaintNode& child : node.children) {
            appendPaint(face, child, pal, fg, scale, A, A, a, node.glyph, depth + 1, out);
        }
        return;
    case nfont::PaintKind::ColrGlyph: {
        nfont::PaintNode sub;
        if (face.colorPaint(node.glyph, sub, nullptr)) {
            appendPaint(face, sub, pal, fg, scale, A, shape, a, shapeGlyph, depth + 1, out);
        }
        return;
    }
    case nfont::PaintKind::Composite: {
        // 混合模式仍按 source-over 近似：背景（children[1]）先画，前景（children[0]）后画。
        // 不再额外压 alpha——COLR v1 的 alpha 已经由节点自身给出。
        if (node.children.size() >= 2) {
            appendPaint(face, node.children[1], pal, fg, scale, A, shape, a, shapeGlyph, depth + 1, out);
            appendPaint(face, node.children[0], pal, fg, scale, A, shape, a, shapeGlyph, depth + 1, out);
        } else {
            for (const nfont::PaintNode& child : node.children) {
                appendPaint(face, child, pal, fg, scale, A, shape, a, shapeGlyph, depth + 1, out);
            }
        }
        return;
    }
    case nfont::PaintKind::Translate:
    case nfont::PaintKind::Transform:
    case nfont::PaintKind::Scale:
    case nfont::PaintKind::ScaleAroundCenter:
    case nfont::PaintKind::ScaleUniform:
    case nfont::PaintKind::ScaleUniformAroundCenter:
    case nfont::PaintKind::Rotate:
    case nfont::PaintKind::RotateAroundCenter:
    case nfont::PaintKind::Skew:
    case nfont::PaintKind::SkewAroundCenter: {
        const Aff A2 = affMul(A, nodeTransform(node));
        for (const nfont::PaintNode& child : node.children) {
            appendPaint(face, child, pal, fg, scale, A2, shape, a, shapeGlyph, depth + 1, out);
        }
        return;
    }
    case nfont::PaintKind::Solid:
    case nfont::PaintKind::LinearGradient:
    case nfont::PaintKind::RadialGradient:
    case nfont::PaintKind::SweepGradient: {
        if (shapeGlyph == 0) return;
        ColorLayer layer;
        layer.glyph = shapeGlyph;
        layer.brush = brushOf(node, pal, fg, A, a);
        if (!layer.brush.valid()) return;
        layer.alpha = 1.f;  // alpha 已经乘进 brush 颜色
        // 轮廓来自 outline()，已经带基础缩放 + y 翻转；挂上去的必须是"相对基础变换"的矩阵，
        // 并且只跟 PaintGlyph 那一刻的变换（shape）走。
        const float inv = 1.f / scale;
        layer.m[0] = shape.a * inv;
        layer.m[1] = shape.b * inv;
        layer.m[2] = -shape.c * inv;
        layer.m[3] = -shape.d * inv;
        layer.m[4] = shape.e;
        layer.m[5] = shape.f;
        out.push_back(std::move(layer));
        return;
    }
    default:
        return;
    }
}

// GlyphId 的高 8 位留给"回退字体槽位"：0 = 主字体，n = fallbackFaces[n-1]。
// 低 24 位是字体内部字形号（numGlyphs <= 65535，够用）。
constexpr GlyphId kSlotShift = 24;
inline GlyphId encodeGlyph(size_t slot, uint16_t gid) {
    return static_cast<GlyphId>((slot << kSlotShift) | gid);
}
inline size_t glyphSlot(GlyphId g) { return static_cast<size_t>(g >> kSlotShift); }
inline uint16_t glyphIndexInSlot(GlyphId g) { return static_cast<uint16_t>(g & 0xFFFFFFu); }

std::string lowerAscii(const std::string& s) {
    std::string o = s;
    for (char& c : o) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return o;
}

#if defined(_WIN32)
// 只用标准库把 UTF-8 解成 UTF-16，避免为了中文文件名把 windows.h 带进内核
std::wstring utf8ToWide(const std::string& s) {
    std::wstring out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        uint32_t cp = 0;
        size_t extra = 0;
        if (c < 0x80) {
            cp = c;
        } else if ((c & 0xE0) == 0xC0) {
            cp = c & 0x1F;
            extra = 1;
        } else if ((c & 0xF0) == 0xE0) {
            cp = c & 0x0F;
            extra = 2;
        } else if ((c & 0xF8) == 0xF0) {
            cp = c & 0x07;
            extra = 3;
        } else {
            out.push_back(L'?');
            ++i;
            continue;
        }
        if (i + extra >= s.size()) break;
        for (size_t k = 1; k <= extra; ++k) {
            const unsigned char cc = static_cast<unsigned char>(s[i + k]);
            if ((cc & 0xC0) != 0x80) {
                cp = '?';
                break;
            }
            cp = (cp << 6) | (cc & 0x3F);
        }
        i += extra + 1;
        if (cp < 0x10000) {
            out.push_back(static_cast<wchar_t>(cp));
        } else {
            cp -= 0x10000;
            out.push_back(static_cast<wchar_t>(0xD800 + (cp >> 10)));
            out.push_back(static_cast<wchar_t>(0xDC00 + (cp & 0x3FF)));
        }
    }
    return out;
}
#endif

std::unique_ptr<nfont::Face> openFace(const std::string& path, int index) {
    nfont::Error err = nfont::Error::Ok;
#if defined(_WIN32)
    return nfont::Face::loadFile(utf8ToWide(path), index, &err, nullptr);
#else
    return nfont::Face::loadFile(path, index, &err, nullptr);
#endif
}

int countFaces(const std::string& path) {
#if defined(_WIN32)
    return nfont::Face::countFaces(utf8ToWide(path));
#else
    return nfont::Face::countFaces(path);
#endif
}

struct FontInstance {
    std::shared_ptr<nfont::Face> face;
    std::string path;
    int faceIndex = 0;
    float px = 12.f;        // em 高度（像素）
    float pxPerUnit = 0.f;  // px / 字体单位
    float italicShear = 0.f;
    // 合成粗体强度（字体单位）：请求 bold 但该字面本身不是粗体时才有值
    float emboldenUnits = 0.f;
    int lineHeight = 0;
    int ascent = 0;
    // 回退字体（按优先级），槽位 1..n 与 Impl::fallbackFaces 一一对应
    std::vector<std::shared_ptr<nfont::Face>> extraFaces;
    std::unordered_map<uint32_t, GlyphId> glyphCache;
    std::unordered_map<GlyphId, int> advanceCache;
    // 竖排：字高推进与垂直原点（同样按字形缓存，vmtx 查表不便宜）
    std::unordered_map<GlyphId, int> advHeightCache;
    std::unordered_map<GlyphId, int> vOrgCache;
    // 整形上下文：语言系统与 feature 开关（来自 FontSpec，随实例固定）
    std::string script;
    std::string language;
    std::vector<std::string> features;
    std::vector<std::string> disabledFeatures;
};

// 实例去重键的"整形上下文"后缀：两个 FontSpec 只有 features 不同也必须是不同实例
std::string shapeStyleKeyOf(const FontSpec& spec) {
    if (spec.script.empty() && spec.language.empty() && spec.features.empty() && spec.disabledFeatures.empty()) {
        return std::string();
    }
    std::string k = "|s:" + spec.script + "|l:" + spec.language + "|f:";
    for (const std::string& f : spec.features) k += f + ",";
    k += "|d:";
    for (const std::string& f : spec.disabledFeatures) k += f + ",";
    return k;
}

std::string axesKeyOf(const std::vector<FontAxis>& axes, char sep);

std::string keyOf(const std::string& family, int px, bool bold, bool italic,
                  const std::vector<FontAxis>& axes = {}) {
    std::string k = lowerAscii(family);
    k += '|';
    k += std::to_string(px);
    k += bold ? "|b" : "|n";
    k += italic ? "|i" : "|r";
    if (!axes.empty()) k += axesKeyOf(axes, '@');
    return k;
}

// 轴配置的规范化字符串：按 tag 排序、去重（同一 tag 后写的覆盖先写的），
// 这样 {"wght",700}{"wdth",100} 和换序写出来的结果共用一个实例。
std::string axesKeyOf(const std::vector<FontAxis>& axes, char sep) {
    std::vector<std::pair<std::string, float>> v;
    v.reserve(axes.size());
    for (const FontAxis& a : axes) {
        if (a.tag.size() != 4) continue;  // OpenType 轴 tag 固定 4 字符
        bool replaced = false;
        for (auto& e : v) {
            if (e.first == a.tag) {
                e.second = a.value;
                replaced = true;
                break;
            }
        }
        if (!replaced) v.emplace_back(a.tag, a.value);
    }
    std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::string k;
    for (const auto& e : v) {
        k += sep;
        k += e.first;
        k += '=';
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.3f", static_cast<double>(e.second));
        k += buf;
    }
    return k;
}

// spec 是否把粗细交给了可变轴（tag 为 wght，且值有限）。
// 给了轴就不再叠加合成粗体——否则 bold 与 wght 会双加粗。
bool hasWeightAxis(const std::vector<FontAxis>& axes) {
    for (const FontAxis& a : axes) {
        if (a.tag == "wght" && std::isfinite(a.value)) return true;
    }
    return false;
}

// 整形缓存键：字体实例 + 横/竖排 + 码位序列（二进制拼，避免每帧拼字符串时转义）
std::string shapeKeyOf(FontId id, bool vertical, const uint32_t* cps, std::size_t count) {
    std::string k;
    k.reserve(sizeof(FontId) + 1 + count * sizeof(uint32_t));
    k.append(reinterpret_cast<const char*>(&id), sizeof(FontId));
    k.push_back(vertical ? 1 : 0);
    k.append(reinterpret_cast<const char*>(cps), count * sizeof(uint32_t));
    return k;
}

// 综合评分：族名精确命中必须满足，然后偏好 bold/italic 与请求一致的那个 face。
// 一个 face 对请求族名的匹配分：英文族名与 name 表里的其它写法（含中文名）都算
int familyScoreOf(const nfont::Face& face, const std::string& requested) {
    int best = nfont::familyMatchScore(requested, face.family());
    for (const std::string& alias : face.familyAliases()) {
        const int s = nfont::familyMatchScore(requested, alias);
        if (s > best) best = s;
    }
    return best;
}

int scoreFace(const nfont::Face& face, bool bold, bool italic) {
    const nfont::Metrics& m = face.metrics();
    int score = 0;
    score += (m.bold == bold) ? 3 : 0;
    score += (m.italic == italic) ? 3 : 0;
    // 权重接近的优先（避免把 Thin 当成 Regular）
    const int target = bold ? 700 : 400;
    score += std::max(0, 2 - std::abs(static_cast<int>(m.weightClass) - target) / 150);
    return score;
}

} // namespace

struct TtfFontEngine::Impl {
    struct Resolved {
        std::shared_ptr<nfont::Face> face;
        std::string path;
        int index = 0;
    };

    FontFileResolver resolver;
    std::vector<std::unique_ptr<FontInstance>> instances;
    std::unordered_map<std::string, FontId> instanceKeys;
    std::unordered_map<std::string, std::vector<std::string>> filesByFamily;
    std::unordered_map<std::string, Resolved> resolved;
    // 回退链与引擎级轮廓缓存
    std::vector<std::shared_ptr<nfont::Face>> fallbackFaces;
    // 与 fallbackFaces 一一对应的族名：按码位优先找某个族时要用
    std::vector<std::string> fallbackFamilyNames;
    bool fallbackResolved = false;
    nfont::OutlineCache outlineCache{4096};
    std::size_t fallbackHits = 0;
    // face 级缓存：msyh.ttc 有 20MB，同一文件不能按字重反复读
    std::unordered_map<std::string, std::shared_ptr<nfont::Face>> faces;
    // 位图字形解码结果：PNG 解码不便宜，同一 emoji 一帧里会被问很多次
    std::map<std::pair<uintptr_t, uint32_t>, GlyphImagePtr> glyphImages;
    // 应用注册的字体：小写族名 → face 列表。查找时优先于系统字体（打包字体要压过同名系统字体）。
    std::unordered_map<std::string, std::vector<std::shared_ptr<nfont::Face>>> appFaces;
    // 内存字体：face 指向这块内存，必须活到引擎析构
    std::vector<std::shared_ptr<std::vector<uint8_t>>> appData;
    // 应用字体的原始路径（可变轴要重新开一份 Face 才能设坐标，共享的那份不能动）
    std::unordered_map<const nfont::Face*, std::string> appPaths;
    // 轴配置 → 独立的 Face。可变字体的坐标是 Face 级状态，和共享的默认实例混用会串味，
    // 所以按 (path#index@axes) 各开一份，读一次字体文件、之后复用。
    std::unordered_map<std::string, std::shared_ptr<nfont::Face>> varFaces;

    // 整形缓存：GSUB + GPOS 是排版最贵的两步，同一段文字一帧里会被排两遍（量尺寸 + 画）。
    // 只缓存成功结果（缺字要走回退链，不能把"失败"记住）。
    struct ShapeEntry {
        std::vector<ShapedGlyph> glyphs;
        std::list<std::string>::iterator lru;
    };
    std::mutex shapeMu;
    std::size_t shapeCapacity = 512;
    std::size_t shapeHits = 0;
    std::size_t shapeMisses = 0;
    std::list<std::string> shapeOrder;
    std::unordered_map<std::string, ShapeEntry> shapeCache;

    // 小字 hinting（nfont 轻量 hinting：竖/横笔整像素归整 + 笔画不粘连）
    bool hinting = true;
    float hintMaxPx = 16.f;

    // 与 createFont 的 ascent 公式保持一致（usWinAscent 折算；可变字体走 MVAR），
// 这样回退补偿和内核量到的行顶是同一把尺子。
    float ascentPx(const nfont::Face& face, float px) const {
        const nfont::Metrics& m = face.metrics();
        const int upem = m.unitsPerEm > 0 ? m.unitsPerEm : 1000;
        double asc = m.winAscent > 0 ? static_cast<double>(m.winAscent) : static_cast<double>(upem) * 0.8;
        if (face.hasMvar()) asc = static_cast<double>(face.layoutMetrics().ascender);
        return static_cast<float>(px * asc / static_cast<double>(upem));
    }

    bool shapeLookup(const std::string& key, std::vector<ShapedGlyph>& out) {
        std::lock_guard<std::mutex> lock(shapeMu);
        auto it = shapeCache.find(key);
        if (it == shapeCache.end()) {
            ++shapeMisses;
            return false;
        }
        shapeOrder.splice(shapeOrder.begin(), shapeOrder, it->second.lru);
        ++shapeHits;
        out = it->second.glyphs;
        return true;
    }

    void shapeStore(const std::string& key, const std::vector<ShapedGlyph>& glyphs) {
        std::lock_guard<std::mutex> lock(shapeMu);
        if (shapeCapacity == 0 || shapeCache.find(key) != shapeCache.end()) return;
        shapeOrder.push_front(key);
        shapeCache.emplace(key, ShapeEntry{glyphs, shapeOrder.begin()});
        while (shapeOrder.size() > shapeCapacity) {
            shapeCache.erase(shapeOrder.back());
            shapeOrder.pop_back();
        }
    }

    void registerFace(const std::shared_ptr<nfont::Face>& face) {
        if (!face || !face->valid()) return;
        const std::string fam = lowerAscii(face->family());
        if (fam.empty()) return;
        std::vector<std::shared_ptr<nfont::Face>>& list = appFaces[fam];
        for (const std::shared_ptr<nfont::Face>& f : list) {
            if (f.get() == face.get()) return;
        }
        list.push_back(face);
        // 新字体可能改了这个族的解析结果：把旧缓存清掉（实例缓存 key 是族名开头）
        resolved.clear();
        for (auto it = instanceKeys.begin(); it != instanceKeys.end();) {
            if (it->first.rfind(fam + "|", 0) == 0) {
                it = instanceKeys.erase(it);
            } else {
                ++it;
            }
        }
    }

    std::shared_ptr<nfont::Face> faceAt(const std::string& path, int index) {
        const std::string k = path + "#" + std::to_string(index);
        auto it = faces.find(k);
        if (it != faces.end()) return it->second;
        std::unique_ptr<nfont::Face> face = openFace(path, index);
        std::shared_ptr<nfont::Face> shared;
        if (face && face->valid()) shared = std::shared_ptr<nfont::Face>(face.release());
        faces.emplace(k, shared);
        return shared;
    }

    // 按轴配置取一份独立 Face。非可变字体 / 没有该轴 / 内存字体没路径 → 返回 nullptr，
    // 调用方退回默认实例（不报错：调用方可能只是把同一份 spec 用在两种字体上）。
    std::shared_ptr<nfont::Face> faceWithAxes(const Resolved& r, const std::vector<FontAxis>& axes,
                                              const std::string& key) {
        std::string path = r.path;
        if (path == "<app-font>") {
            auto p = appPaths.find(r.face.get());
            if (p == appPaths.end()) return nullptr;
            path = p->second;
        }
        if (path.empty()) return nullptr;

        const std::string k = path + "#" + std::to_string(r.index) + key;
        auto it = varFaces.find(k);
        if (it != varFaces.end()) return it->second;

        std::unique_ptr<nfont::Face> face = openFace(path, r.index);
        if (!face || !face->valid()) return nullptr;
        std::vector<nfont::AxisValue> vals;
        vals.reserve(axes.size());
        for (const FontAxis& a : axes) vals.push_back(nfont::AxisValue{a.tag, a.value});
        std::string detail;
        if (!face->setVariations(vals, &detail)) return nullptr;  // 不是可变字体：静态字体直接忽略
        std::shared_ptr<nfont::Face> shared(face.release());
        varFaces.emplace(k, shared);
        return shared;
    }

    const std::vector<std::string>& filesFor(const std::string& family) {
        const std::string k = lowerAscii(family);
        auto it = filesByFamily.find(k);
        if (it != filesByFamily.end()) return it->second;
        std::vector<std::string> files;
        if (resolver) files = resolver(family);
        return filesByFamily.emplace(k, std::move(files)).first->second;
    }

    Resolved resolve(const std::string& family, bool bold, bool italic) {
        const std::string k = keyOf(family, 0, bold, italic);
        auto cached = resolved.find(k);
        if (cached != resolved.end()) return cached->second;

        Resolved best;
        int bestScore = -1;

        // 应用自带字体优先：同名族不再走系统目录，避免"打包字体被系统旧版盖掉"
        for (const auto& entry : appFaces) {
            for (const std::shared_ptr<nfont::Face>& face : entry.second) {
                const int m = familyScoreOf(*face, family);
                if (m < 40) continue;
                const int s = m * 10 + scoreFace(*face, bold, italic);
                if (s > bestScore) {
                    bestScore = s;
                    best.face = face;
                    best.path = "<app-font>";
                    best.index = 0;
                }
            }
        }
        if (best.face) {
            resolved.emplace(k, best);
            return best;
        }

        // 系统字体：族名不再要求逐字节相等，"Microsoft YaHei" 也要能命中 "Microsoft YaHei UI"，
        // "微软雅黑" 要能命中 name 表里的中文记录。族名分 ×10 后叠加字重分，让"同族但字重对"的胜出。
        const std::vector<std::string>& files = filesFor(family);
        for (const std::string& path : files) {
            const int facesCount = std::max(1, countFaces(path));
            for (int i = 0; i < facesCount; ++i) {
                std::shared_ptr<nfont::Face> face = faceAt(path, i);
                if (!face) continue;
                const int m = familyScoreOf(*face, family);
                if (m < 40) continue;
                const int s = m * 10 + scoreFace(*face, bold, italic);
                if (s > bestScore) {
                    bestScore = s;
                    best.face = face;
                    best.path = path;
                    best.index = i;
                }
            }
        }

        // 族名完全对不上（拼错了、字体没装）：退到系统里一定存在的几个族，别让文字整块消失。
// 只允许退一层：回退族彼此之间再互相回退会无限递归。
        static thread_local bool inFallbackLookup = false;
        if (!best.face && !inFallbackLookup) {
            inFallbackLookup = true;
            for (const char* fallback : kFallbackFamilies) {
                if (nfont::familyMatchScore(fallback, family) == 100) continue;
                Impl::Resolved r = resolve(fallback, bold, italic);
                if (r.face) {
                    best = r;
                    break;
                }
            }
            inFallbackLookup = false;
        }

        resolved.emplace(k, best);
        return best;
    }
};

TtfFontEngine::TtfFontEngine(FontFileResolver resolver) : impl_(std::make_unique<Impl>()) {
    impl_->resolver = std::move(resolver);
    // 进程内一份就够：钩子无状态，多个引擎实例注册同一个函数是幂等的
    nfont::setPngDecoder(&decodePngForGlyph);
}

TtfFontEngine::~TtfFontEngine() = default;

bool TtfFontEngine::addFontFile(const std::string& path) {
    if (path.empty()) return false;
    const int faces = std::max(1, countFaces(path));
    bool any = false;
    for (int i = 0; i < faces; ++i) {
        std::shared_ptr<nfont::Face> face = impl_->faceAt(path, i);
        if (!face) continue;
        impl_->registerFace(face);
        // 记下路径：请求可变轴时要另开一份 Face 设坐标（共享的这份不能动）
        impl_->appPaths.emplace(face.get(), path);
        any = true;
    }
    return any;
}

bool TtfFontEngine::addFontMemory(const std::string& tag, std::vector<uint8_t> data) {
    if (data.empty()) return false;
    auto buffer = std::make_shared<std::vector<uint8_t>>(std::move(data));
    impl_->appData.push_back(buffer);  // Face 只引用这块内存，生命周期挂在引擎上
    nfont::Error err = nfont::Error::Ok;
    std::unique_ptr<nfont::Face> face = nfont::Face::loadMemory(*buffer, 0, &err, nullptr);
    if (!face || !face->valid()) {
        std::printf("[nui] 内存字体 %s 解析失败：%s\n", tag.c_str(), face ? face->errorDetail().c_str() : "null");
        return false;
    }
    impl_->registerFace(std::shared_ptr<nfont::Face>(face.release()));
    return true;
}

FontId TtfFontEngine::createFont(const FontSpec& spec, float scale) {
    if (!(scale > 0.f)) scale = 1.f;
    int px = static_cast<int>(std::lround(static_cast<double>(spec.pointSize) * scale * 96.0 / 72.0));
    if (px < 1) px = 1;

    const std::string key = keyOf(spec.family, px, spec.bold, spec.italic, spec.axes) + shapeStyleKeyOf(spec);
    auto found = impl_->instanceKeys.find(key);
    if (found != impl_->instanceKeys.end()) return found->second;

    Impl::Resolved resolved = impl_->resolve(spec.family, spec.bold, spec.italic);
    if (!resolved.face) return 0;  // 一个可用字体都没有：交给内核按"无字形"处理

    // 可变轴：按坐标取一份独立 Face。字体不支持可变或没有该轴时静默退回默认实例。
    std::shared_ptr<nfont::Face> axisFace;
    if (!spec.axes.empty()) {
        axisFace = impl_->faceWithAxes(resolved, spec.axes, axesKeyOf(spec.axes, '@'));
        if (axisFace) resolved.face = axisFace;
    }

    auto inst = std::make_unique<FontInstance>();
    inst->face = resolved.face;
    inst->path = resolved.path;
    inst->faceIndex = resolved.index;
    inst->px = static_cast<float>(px);
    inst->script = spec.script;
    inst->language = spec.language;
    inst->features = spec.features;
    inst->disabledFeatures = spec.disabledFeatures;

    const nfont::Metrics& m = resolved.face->metrics();
    const int upem = m.unitsPerEm > 0 ? m.unitsPerEm : 1000;
    inst->pxPerUnit = inst->px / static_cast<float>(upem);

    // 与 GDI 对齐的等价公式（Win32FontEngine 实测一致）：
    //   em = px，行高与 ascent 按 usWinAscent/usWinDescent 折算
    // 可变字体例外：字体自己用 MVAR 声明了随轴变化的度量时，走 hhea + MVAR 增量，
    // 否则换了 opsz/wght 之后行距会停在默认实例的数上。
    double winAsc = m.winAscent > 0 ? static_cast<double>(m.winAscent) : static_cast<double>(upem) * 0.8;
    double winDesc = m.winDescent > 0 ? static_cast<double>(m.winDescent) : static_cast<double>(upem) * 0.2;
    if (resolved.face->hasMvar()) {
        const nfont::Face::LayoutMetrics lm = resolved.face->layoutMetrics();
        winAsc = static_cast<double>(lm.ascender);
        winDesc = static_cast<double>(-lm.descender) + static_cast<double>(lm.lineGap);
    }
    inst->ascent = static_cast<int>(std::lround(inst->px * winAsc / upem));
    inst->lineHeight = static_cast<int>(std::lround(inst->px * (winAsc + winDesc) / upem));
    if (inst->lineHeight <= 0) inst->lineHeight = px;

    // 字面没有斜体时做合成倾斜（和 GDI 一样约 12°，这里取 tan≈0.20）
    if (spec.italic && !m.italic) inst->italicShear = 0.20f;
    // 字面没有真粗体：轮廓外扩合成（GDI 的"模拟加粗"）。真粗体存在时不碰轮廓。
    // 例外：spec 里显式给了 wght 轴时，轴才是唯一权威的粗细来源——此时 bold 只用于
    // 挑字面（resolve 阶段），不再叠加轮廓外扩，否则 wght 300 会被加粗成 400 的样子。
    if (spec.bold && !m.bold && !(axisFace && hasWeightAxis(spec.axes))) {
        inst->emboldenUnits = nfont::suggestEmboldenStrength(inst->px, static_cast<float>(upem));
    }

    const FontId id = static_cast<FontId>(impl_->instances.size() + 1);
    impl_->instances.push_back(std::move(inst));
    impl_->instanceKeys.emplace(key, id);
    return id;
}

int TtfFontEngine::lineHeight(FontId id) {
    if (id == 0 || static_cast<size_t>(id) > impl_->instances.size()) return 0;
    return impl_->instances[static_cast<size_t>(id - 1)]->lineHeight;
}

int TtfFontEngine::baselineShift(FontId id, GlyphId glyphId) {
    if (id == 0 || static_cast<size_t>(id) > impl_->instances.size()) return 0;
    const FontInstance& inst = *impl_->instances[static_cast<size_t>(id - 1)];
    const size_t slot = glyphSlot(glyphId);
    if (slot == 0 || slot > inst.extraFaces.size()) return 0;  // 主字体字形不需要补偿
    const nfont::Face* face = inst.extraFaces[slot - 1].get();
    if (!face || !inst.face) return 0;
    return static_cast<int>(std::lround(impl_->ascentPx(*face, inst.px) - impl_->ascentPx(*inst.face, inst.px)));
}

int TtfFontEngine::ascent(FontId id) {
    if (id == 0 || static_cast<size_t>(id) > impl_->instances.size()) return 0;
    return impl_->instances[static_cast<size_t>(id - 1)]->ascent;
}

TextDecoration TtfFontEngine::decoration(FontId id) {
    TextDecoration d;
    if (id == 0 || static_cast<size_t>(id) > impl_->instances.size()) {
        d.underlinePosition = -2.f;
        return d;
    }
    const FontInstance& inst = *impl_->instances[static_cast<size_t>(id - 1)];
    const float em = inst.px > 0.f ? inst.px : 12.f;
    // 走 layoutMetrics：可变字体换了 wght/opsz 之后，下划线的位置和粗细本身也会变
    // （Sitka wght700 的下划线就从 -154/102 变成 -75/50），这里不能读静态 metrics()。
    const nfont::Face::LayoutMetrics m = inst.face->layoutMetrics();

    // 下划线：post.underlinePosition 在基线下方为负，正好是"y 向下"的正方向，不用翻。
    const bool hasUnderline = m.underlineThickness > 0;
    if (hasUnderline) {
        d.underlinePosition = -static_cast<float>(m.underlinePosition) * inst.pxPerUnit;
        d.underlineThickness = static_cast<float>(m.underlineThickness) * inst.pxPerUnit;
    }
    // 删除线：OS/2 给的是"基线以上"的正当高度，y 向下要取负。
    const bool hasStrike = m.strikeoutSize > 0;
    if (hasStrike) {
        d.strikeoutPosition = -static_cast<float>(m.strikeoutPosition) * inst.pxPerUnit;
        d.strikeoutSize = static_cast<float>(m.strikeoutSize) * inst.pxPerUnit;
    }
    d.fromFont = hasUnderline && hasStrike;

    // 字体没给（post 3.0 的 CFF 字体、缺 OS/2 的老字体）：按字号推一套等价的。
    // 比例取自常见度量：下划线在基线下 0.11em、粗 0.055em；删除线在字腰（xHeight 一半）。
    if (!hasUnderline) {
        d.underlinePosition = em * 0.11f;
        d.underlineThickness = em * 0.055f;
    }
    if (!hasStrike) {
        const float upemF = static_cast<float>(inst.face->metrics().unitsPerEm);
        const double xh = m.xHeight > 0.f ? static_cast<double>(m.xHeight) : static_cast<double>(upemF) * 0.5;
        d.strikeoutPosition = -static_cast<float>(xh * 0.5 * inst.pxPerUnit);
        d.strikeoutSize = d.underlineThickness;
    }
    // 小字号下 0.055em 会算成 0.4px，线会直接被抹掉：至少 1px。
    d.underlineThickness = std::max(1.f, std::round(d.underlineThickness));
    d.strikeoutSize = std::max(1.f, std::round(d.strikeoutSize));
    d.underlinePosition = std::round(d.underlinePosition);
    d.strikeoutPosition = std::round(d.strikeoutPosition);
    return d;
}

GlyphId TtfFontEngine::glyph(FontId id, uint32_t codepoint) {
    if (id == 0 || static_cast<size_t>(id) > impl_->instances.size()) return 0;
    FontInstance& inst = *impl_->instances[static_cast<size_t>(id - 1)];

    auto it = inst.glyphCache.find(codepoint);
    if (it != inst.glyphCache.end()) return it->second;

    uint16_t gid = inst.face->glyphIndex(codepoint);
    GlyphId encoded = gid;
    if (gid == 0) {
        // 主字体缺字：按优先级走回退字体
        if (!impl_->fallbackResolved) {
            impl_->fallbackResolved = true;
            for (const char* fam : kFallbackFamilies) {
                Impl::Resolved r = impl_->resolve(fam, false, false);
                if (r.face) {
                    impl_->fallbackFaces.push_back(r.face);
                    impl_->fallbackFamilyNames.push_back(fam);
                }
            }
        }
        if (inst.extraFaces.empty()) inst.extraFaces = impl_->fallbackFaces;
        // 按码位挑"最该画它的族"先试：emoji 找 Emoji 族、箭头找 Symbol 族、
        // 汉字找中文族。否则"Arial + emoji"会先命中 Arial 里的黑白轮廓版本。
        const char* prefer = preferredFallbackFor(codepoint);
        auto trySlot = [&](size_t i) {
            const nfont::Face* f = inst.extraFaces[i].get();
            if (!f || f == inst.face.get()) return false;
            const uint16_t fg = f->glyphIndex(codepoint);
            if (fg == 0) return false;
            encoded = encodeGlyph(i + 1, fg);
            ++impl_->fallbackHits;
            return true;
        };
        bool hit = false;
        if (prefer != nullptr) {
            for (size_t i = 0; i < inst.extraFaces.size() && !hit; ++i) {
                if (i >= impl_->fallbackFamilyNames.size()) break;
                if (nfont::familyMatchScore(prefer, impl_->fallbackFamilyNames[i]) < 75) continue;
                hit = trySlot(i);
            }
        }
        for (size_t i = 0; i < inst.extraFaces.size() && !hit; ++i) hit = trySlot(i);
    }
    inst.glyphCache.emplace(codepoint, encoded);
    return encoded;
}

int TtfFontEngine::advance(FontId id, GlyphId glyphId) {
    if (id == 0 || static_cast<size_t>(id) > impl_->instances.size()) return 0;
    FontInstance& inst = *impl_->instances[static_cast<size_t>(id - 1)];

    auto it = inst.advanceCache.find(glyphId);
    if (it != inst.advanceCache.end()) return it->second;

    const size_t slot = glyphSlot(glyphId);
    const uint16_t gid = glyphIndexInSlot(glyphId);
    const nfont::Face* face = inst.face.get();
    if (slot > 0 && slot <= inst.extraFaces.size()) face = inst.extraFaces[slot - 1].get();
    if (!face) return 0;
    const float upem = static_cast<float>(face->metrics().unitsPerEm ? face->metrics().unitsPerEm : 1000);
    const float scale = inst.px / upem;
    const int adv = static_cast<int>(
        std::lround(static_cast<double>(face->advanceWidth(gid)) * scale));
    inst.advanceCache.emplace(glyphId, adv);
    return adv;
}

float TtfFontEngine::advanceF(FontId id, GlyphId glyphId) {
    if (id == 0 || static_cast<size_t>(id) > impl_->instances.size()) return 0.f;
    FontInstance& inst = *impl_->instances[static_cast<size_t>(id - 1)];
    const size_t slot = glyphSlot(glyphId);
    const uint16_t gid = glyphIndexInSlot(glyphId);
    const nfont::Face* face = inst.face.get();
    if (slot > 0 && slot <= inst.extraFaces.size()) face = inst.extraFaces[slot - 1].get();
    if (!face) return 0.f;
    const float upem = static_cast<float>(face->metrics().unitsPerEm ? face->metrics().unitsPerEm : 1000);
    // 不取整：125%/150% 缩放下正是这半像素决定了字距要不要跳一格
    return static_cast<float>(face->advanceWidth(gid)) * (inst.px / upem);
}

std::vector<uint8_t> TtfFontEngine::subsetFont(FontId id, const std::vector<uint32_t>& codepoints,
                                               std::string* error) {
    const auto fail = [&](const std::string& why) {
        if (error) *error = why;
        return std::vector<uint8_t>();
    };
    if (id == 0 || static_cast<size_t>(id) > impl_->instances.size()) return fail("FontId 无效");
    if (codepoints.empty()) return fail("码位列表为空");
    // 子集化只处理主字体：回退槽位里的字形号在别的文件里，混进来会指错
    const nfont::Face* face = impl_->instances[static_cast<size_t>(id - 1)]->face.get();
    if (!face) return fail("实例没有字体");

    std::vector<uint8_t> out;
    nfont::SubsetStats stats;
    std::string detail;
    if (!nfont::subsetFont(*face, codepoints, out, &stats, &detail)) {
        return fail(detail.empty() ? "子集化失败" : detail);
    }
    return out;
}

bool TtfFontEngine::shapeRun(FontId id, const uint32_t* codepoints, size_t count,
                              std::vector<ShapedGlyph>& out) {
    out.clear();
    if (id == 0 || codepoints == nullptr || count == 0) return false;
    if (static_cast<size_t>(id) > impl_->instances.size()) return false;
    FontInstance& inst = *impl_->instances[static_cast<size_t>(id - 1)];
    const nfont::Face* face = inst.face.get();
    if (!face || inst.pxPerUnit <= 0.f) return false;
    // 单个码位且没有整形上下文时，整形没有意义，直接交给逐字路径（省一次 GSUB 查询）。
    // 但一旦指定了 language/features，一个字也要过 GSUB：locl 与 smcp 这类
    // 替换本身就是 1:1 的，单字同样会变。
    const bool shaped1 = !inst.language.empty() || !inst.script.empty();
    if (count == 1 && !shaped1 && inst.features.empty() && inst.disabledFeatures.empty()) return false;

    const std::string cacheKey = shapeKeyOf(id, false, codepoints, count);
    if (impl_->shapeLookup(cacheKey, out)) return true;

    const std::vector<uint32_t> points(codepoints, codepoints + count);
    nfont::ShapeResult shaped;
    nfont::ShapeOptions sopt;  // 默认：locl + ccmp + liga + clig + calt
    sopt.script = inst.script;
    sopt.language = inst.language;
    sopt.extraFeatures = inst.features;
    sopt.disabledFeatures = inst.disabledFeatures;
    std::string detail;
    if (!nfont::shape(*face, points, sopt, shaped, &detail) || shaped.glyphs.empty()) return false;
    // 单字走过 GSUB 后如果没被替换、也没连字，交回逐字路径更快
    if (count == 1 && shaped.glyphs.size() == 1 && shaped.substitutions == 0) return false;
    // 有缺字说明主字体没覆盖这段文字：交回逐字路径走回退字体链
    for (const nfont::ShapedGlyph& g : shaped.glyphs) {
        if (g.gid == 0) return false;
    }

    const float s = inst.pxPerUnit;
    std::vector<nfont::PositionedGlyph> placed;
    nfont::PositionOptions popt;  // kern + mark + mkmk + curs
    std::string pdetail;
    if (nfont::position(*face, shaped.glyphs, popt, placed, &pdetail) && placed.size() == shaped.glyphs.size()) {
        out.reserve(placed.size());
        for (const nfont::PositionedGlyph& p : placed) {
            ShapedGlyph g;
            g.glyph = static_cast<GlyphId>(p.gid);  // 槽位 0：主字体
            g.x = static_cast<float>(p.x) * s;
            g.y = -static_cast<float>(p.y) * s;  // 字体单位 y 向上，内核 y 向下
            g.advance = static_cast<float>(p.advance) * s;
            out.push_back(g);
        }
        impl_->shapeStore(cacheKey, out);
        return true;
    }

    // 没有 GPOS（或定位失败）：仍用整形后的字形，步进取 hmtx
    float pen = 0.f;
    out.reserve(shaped.glyphs.size());
    for (const nfont::ShapedGlyph& sg : shaped.glyphs) {
        ShapedGlyph g;
        g.glyph = static_cast<GlyphId>(sg.gid);
        g.x = pen;
        g.y = 0.f;
        g.advance = static_cast<float>(face->advanceWidth(sg.gid)) * s;
        pen += g.advance;
        out.push_back(g);
    }
    if (out.empty()) return false;
    impl_->shapeStore(cacheKey, out);
    return true;
}

int TtfFontEngine::advanceHeight(FontId id, GlyphId glyphId) {
    if (id == 0 || static_cast<size_t>(id) > impl_->instances.size()) return 0;
    FontInstance& inst = *impl_->instances[static_cast<size_t>(id - 1)];
    auto it = inst.advHeightCache.find(glyphId);
    if (it != inst.advHeightCache.end()) return it->second;

    const size_t slot = glyphSlot(glyphId);
    const uint16_t gid = glyphIndexInSlot(glyphId);
    const nfont::Face* face = inst.face.get();
    if (slot > 0 && slot <= inst.extraFaces.size()) face = inst.extraFaces[slot - 1].get();
    if (!face) return 0;
    const float upem = static_cast<float>(face->metrics().unitsPerEm ? face->metrics().unitsPerEm : 1000);
    const int adv = static_cast<int>(std::lround(static_cast<double>(face->advanceHeight(gid)) * (inst.px / upem)));
    inst.advHeightCache.emplace(glyphId, adv);
    return adv;
}

int TtfFontEngine::verticalOrigin(FontId id, GlyphId glyphId) {
    if (id == 0 || static_cast<size_t>(id) > impl_->instances.size()) return 0;
    FontInstance& inst = *impl_->instances[static_cast<size_t>(id - 1)];
    auto it = inst.vOrgCache.find(glyphId);
    if (it != inst.vOrgCache.end()) return it->second;

    const size_t slot = glyphSlot(glyphId);
    const uint16_t gid = glyphIndexInSlot(glyphId);
    const nfont::Face* face = inst.face.get();
    if (slot > 0 && slot <= inst.extraFaces.size()) face = inst.extraFaces[slot - 1].get();
    if (!face) return 0;
    const float upem = static_cast<float>(face->metrics().unitsPerEm ? face->metrics().unitsPerEm : 1000);
    const int y = static_cast<int>(std::lround(static_cast<double>(face->verticalOriginY(gid)) * (inst.px / upem)));
    inst.vOrgCache.emplace(glyphId, y);
    return y;
}

bool TtfFontEngine::shapeRunVertical(FontId id, const uint32_t* codepoints, size_t count,
                                     std::vector<ShapedGlyph>& out) {
    out.clear();
    if (id == 0 || codepoints == nullptr || count == 0) return false;
    if (static_cast<size_t>(id) > impl_->instances.size()) return false;
    FontInstance& inst = *impl_->instances[static_cast<size_t>(id - 1)];
    const nfont::Face* face = inst.face.get();
    if (!face) return false;

    const std::string cacheKey = shapeKeyOf(id, true, codepoints, count);
    if (impl_->shapeLookup(cacheKey, out)) return true;

    const std::vector<uint32_t> points(codepoints, codepoints + count);
    nfont::ShapeResult shaped;
    nfont::ShapeOptions sopt;
    sopt.vertical = true;  // vert + vrt2
    // 竖排特征通常挂在 hani/kana 下，找不到会自动退 DFLT；调用方显式指定脚本时以它为准
    sopt.script = inst.script.empty() ? "hani" : inst.script;
    sopt.language = inst.language;
    sopt.extraFeatures = inst.features;
    sopt.disabledFeatures = inst.disabledFeatures;
    std::string detail;
    if (!nfont::shape(*face, points, sopt, shaped, &detail) || shaped.glyphs.empty()) return false;
    for (const nfont::ShapedGlyph& g : shaped.glyphs) {
        if (g.gid == 0) return false;  // 缺字：交回逐字路径走回退字体链
    }
    if (shaped.glyphs.size() != count) return false;  // 连字/多替换：竖排按字算格子，不做一对多

    out.reserve(shaped.glyphs.size());
    for (const nfont::ShapedGlyph& sg : shaped.glyphs) {
        ShapedGlyph g;
        g.glyph = static_cast<GlyphId>(sg.gid);
        out.push_back(g);
    }
    impl_->shapeStore(cacheKey, out);
    return true;
}

bool TtfFontEngine::outline(FontId id, GlyphId glyphId, GlyphOutline& out) {
    out.contours.clear();
    out.advance = 0;
    if (id == 0 || static_cast<size_t>(id) > impl_->instances.size()) return false;
    FontInstance& inst = *impl_->instances[static_cast<size_t>(id - 1)];

    const size_t slot = glyphSlot(glyphId);
    const uint16_t gid = glyphIndexInSlot(glyphId);
    const nfont::Face* face = inst.face.get();
    if (slot > 0 && slot <= inst.extraFaces.size()) face = inst.extraFaces[slot - 1].get();
    if (!face) return false;

    // 轮廓按"字体单位"缓存：不同字号共享同一份解析结果，只重算缩放/折线
    nfont::GlyphOutline src;
    if (!impl_->outlineCache.get(*face, gid, src)) {
        // 空字形（空格、不占位控制符）：只要步进，别当失败重试
        out.advance = advance(id, glyphId);
        return true;
    }

    const float upem = static_cast<float>(face->metrics().unitsPerEm ? face->metrics().unitsPerEm : 1000);
    // 合成粗体：在"字体单位"上外扩（缓存里是共享的原始轮廓，必须拷一份再改）
    nfont::GlyphOutline shaped = src;
    if (inst.emboldenUnits > 0.f) nfont::emboldenOutline(shaped, inst.emboldenUnits);
    // 小字 hinting：把竖/横笔的直线边整像素归整（曲线不动），边缘从两列灰边变一列实笔。
    // 放在 embolden 之后：外扩后的笔画才是最终要落格的那一根。
    if (impl_->hinting && inst.px >= 1.f) {
        nfont::HintOptions ho;
        ho.ppem = inst.px;
        ho.maxPpem = impl_->hintMaxPx;
        nfont::hintOutline(face->metrics(), shaped, ho, nullptr);
    }
    nfont::Transform t;
    t.scale = inst.px / upem;
    t.flipY = true;  // 内核坐标系：y 向下、原点在基线左端
    const std::vector<std::vector<nfont::Point>> paths = nfont::flatten(shaped, t, 0.15f);

    out.contours.reserve(paths.size());
    for (const std::vector<nfont::Point>& path : paths) {
        if (path.size() < 3) continue;
        std::vector<PointF> contour;
        contour.reserve(path.size());
        for (const nfont::Point& p : path) {
            const float x = inst.italicShear != 0.f ? p.x - inst.italicShear * p.y : p.x;
            contour.emplace_back(x, p.y);
        }
        out.contours.push_back(std::move(contour));
    }
    out.advance = advance(id, glyphId);
    return true;
}

GlyphImagePtr TtfFontEngine::image(FontId id, GlyphId glyphId, int pixelSize) {
    if (id == 0 || static_cast<size_t>(id) > impl_->instances.size()) return nullptr;
    const FontInstance& inst = *impl_->instances[static_cast<size_t>(id - 1)];
    const size_t slot = glyphSlot(glyphId);
    const uint16_t gid = glyphIndexInSlot(glyphId);
    const nfont::Face* face = inst.face.get();
    if (slot > 0 && slot <= inst.extraFaces.size()) face = inst.extraFaces[slot - 1].get();
    if (!face) return nullptr;

    // 先看能力位：绝大多数文本字体没有 sbix/CBDT，早退比走一遍查找便宜得多
    const nfont::ColorInfo info = face->colorInfo();
    if (!info.hasSbix && !info.hasCbdt) return nullptr;

    int pxSize = pixelSize > 0 ? pixelSize : static_cast<int>(std::lround(static_cast<double>(inst.px)));
    if (pxSize < 1) pxSize = 1;
    if (pxSize > 65535) pxSize = 65535;

    const std::pair<uintptr_t, uint32_t> key{reinterpret_cast<uintptr_t>(face),
                                            (static_cast<uint32_t>(gid) << 16) | static_cast<uint32_t>(pxSize)};
    auto cached = impl_->glyphImages.find(key);
    if (cached != impl_->glyphImages.end()) return cached->second;

    nfont::BitmapImage decoded;
    if (!face->bitmapImage(gid, static_cast<uint16_t>(pxSize), decoded, nullptr)) {
        // 解不出来也记一条空结果，避免每帧重试（换字号会走另一个 key）
        impl_->glyphImages.emplace(key, nullptr);
        return nullptr;
    }

    auto img = std::make_shared<GlyphImage>();
    img->width = decoded.width;
    img->height = decoded.height;
    img->bearingX = decoded.bearingX;
    img->bearingY = decoded.bearingY;
    // sbix 不带像素步进（nfont 置 0）：按 hmtx 换算；CBDT 自带就沿用
    img->advance = decoded.advance;
    if (img->advance == 0) {
        const int upem = face->metrics().unitsPerEm ? face->metrics().unitsPerEm : 1000;
        img->advance = static_cast<int>(std::lround(static_cast<double>(inst.px) / upem *
                                                    static_cast<double>(face->advanceWidth(gid))));
    }
    img->pixels = std::move(decoded.pixels);

    if (impl_->glyphImages.size() > 256) impl_->glyphImages.clear();
    GlyphImagePtr shared = img;
    impl_->glyphImages.emplace(key, shared);
    return shared;
}

std::vector<ColorLayer> TtfFontEngine::colorLayers(FontId id, GlyphId glyphId) {
    std::vector<ColorLayer> out;
    if (id == 0 || static_cast<size_t>(id) > impl_->instances.size()) return out;
    const FontInstance& inst = *impl_->instances[static_cast<size_t>(id - 1)];
    const size_t slot = glyphSlot(glyphId);
    const uint16_t gid = glyphIndexInSlot(glyphId);
    const nfont::Face* face = inst.face.get();
    if (slot > 0 && slot <= inst.extraFaces.size()) face = inst.extraFaces[slot - 1].get();
    if (!face || !face->hasColor()) return out;

    const int upem = face->metrics().unitsPerEm ? face->metrics().unitsPerEm : 1000;
    const float scale = inst.px / static_cast<float>(upem);
    const std::vector<nfont::ColorRGBA>& pal = face->colorPalette();
    const Color fg;  // 前景色：COLR 里 paletteIndex == 0xFFFF 表示"用文字颜色"

    // COLR v1 优先：规范里同一个字形可能同时有 v0 图层表和 v1 Paint 树，
    // v1 才是字体的"新画法"（带渐变/变换/合成），有 v1 就不该退回 v0。
    nfont::PaintNode tree;
    if (nfont::colorPaint(*face, gid, tree)) {
        Aff base;  // 字体单位 → 设备像素 + y 翻转；叶子上再除掉它得到"相对基础变换"的矩阵
        base.a = scale;
        base.b = 0.f;
        base.c = 0.f;
        base.d = -scale;
        appendPaint(*face, tree, pal, fg, scale, base, base, 1.f, 0, 0, out);
        if (!out.empty()) return out;
    }

    // COLR v0：图层表最简单，v1 没有时走它
    std::vector<nfont::ColorLayer> v0;
    if (face->colorLayers(gid, v0) && !v0.empty()) {
        out.reserve(v0.size());
        for (const nfont::ColorLayer& layer : v0) {
            ColorLayer cl;
            cl.glyph = layer.gid;
            cl.brush = Brush::solid(paletteColor(pal, layer.paletteIndex, fg));
            cl.alpha = 1.f;
            out.push_back(std::move(cl));
        }
        return out;
    }

    return out;
}

std::size_t TtfFontEngine::fallbackHits() const { return impl_ ? impl_->fallbackHits : 0; }
std::size_t TtfFontEngine::outlineCacheHits() const { return impl_ ? impl_->outlineCache.hits() : 0; }
std::size_t TtfFontEngine::outlineCacheMisses() const { return impl_ ? impl_->outlineCache.misses() : 0; }
void TtfFontEngine::clearOutlineCache() {
    if (impl_) impl_->outlineCache.clear();
}

std::size_t TtfFontEngine::shapeCacheHits() const {
    if (!impl_) return 0;
    std::lock_guard<std::mutex> lock(impl_->shapeMu);
    return impl_->shapeHits;
}

std::size_t TtfFontEngine::shapeCacheMisses() const {
    if (!impl_) return 0;
    std::lock_guard<std::mutex> lock(impl_->shapeMu);
    return impl_->shapeMisses;
}

void TtfFontEngine::clearShapeCache() {
    if (!impl_) return;
    std::lock_guard<std::mutex> lock(impl_->shapeMu);
    impl_->shapeCache.clear();
    impl_->shapeOrder.clear();
}

void TtfFontEngine::setShapeCacheCapacity(std::size_t entries) {
    if (!impl_) return;
    std::lock_guard<std::mutex> lock(impl_->shapeMu);
    impl_->shapeCapacity = entries;
    while (impl_->shapeOrder.size() > entries) {
        impl_->shapeCache.erase(impl_->shapeOrder.back());
        impl_->shapeOrder.pop_back();
    }
    if (entries == 0) {
        impl_->shapeCache.clear();
        impl_->shapeOrder.clear();
    }
}

void TtfFontEngine::setHintingEnabled(bool on) {
    if (!impl_) return;
    impl_->hinting = on;
}

bool TtfFontEngine::hintingEnabled() const { return impl_ ? impl_->hinting : false; }

void TtfFontEngine::setHintingMaxPx(float px) {
    if (!impl_) return;
    impl_->hintMaxPx = px > 0.f ? px : 0.f;
}

bool TtfFontEngine::hintsPixels() const { return impl_ ? (impl_->hinting && impl_->hintMaxPx > 0.f) : false; }

FaceFormat inspectFaceFormat(const std::string& path, int faceIndex) {
    FaceFormat f;
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        f.glyfMissing = true;
        return f;
    }
    const auto readU32 = [&in](uint32_t& v) {
        unsigned char b[4];
        if (!in.read(reinterpret_cast<char*>(b), 4)) return false;
        v = (static_cast<uint32_t>(b[0]) << 24) | (static_cast<uint32_t>(b[1]) << 16) |
            (static_cast<uint32_t>(b[2]) << 8) | static_cast<uint32_t>(b[3]);
        return true;
    };
    // TTC：先跳到第 faceIndex 个 face 的 offset
    std::streamoff base = 0;
    uint32_t tag = 0;
    if (!readU32(tag)) {
        f.glyfMissing = true;
        return f;
    }
    if (tag == 0x74746366u) {  // 'ttcf'
        uint32_t version = 0, numFonts = 0;
        if (!readU32(version) || !readU32(numFonts) || faceIndex < 0 ||
            static_cast<uint32_t>(faceIndex) >= numFonts) {
            f.glyfMissing = true;
            return f;
        }
        uint32_t offset = 0;
        for (int i = 0; i <= faceIndex; ++i) {
            if (!readU32(offset)) {
                f.glyfMissing = true;
                return f;
            }
        }
        base = static_cast<std::streamoff>(offset);
        in.seekg(base);
        if (!readU32(tag)) {
            f.glyfMissing = true;
            return f;
        }
    }
    if (tag == 0x4F54544Fu) f.cff = true;  // 'OTTO'：CFF 容器（具体是 CFF 还是 CFF2 看表）
    // sfnt 头：version(4) numTables(2) searchRange(2) entrySelector(2) rangeShift(2)，表记录从 +12 开始
    in.seekg(base + 4);
    unsigned char nb[2];
    if (!in.read(reinterpret_cast<char*>(nb), 2)) {
        f.glyfMissing = true;
        return f;
    }
    const uint32_t numTables = (static_cast<uint32_t>(nb[0]) << 8) | static_cast<uint32_t>(nb[1]);
    in.seekg(base + 12);
    for (uint32_t i = 0; i < numTables; ++i) {
        unsigned char rec[16];
        if (!in.read(reinterpret_cast<char*>(rec), 16)) break;
        const uint32_t t = (static_cast<uint32_t>(rec[0]) << 24) | (static_cast<uint32_t>(rec[1]) << 16) |
                           (static_cast<uint32_t>(rec[2]) << 8) | static_cast<uint32_t>(rec[3]);
        switch (t) {
            case 0x676C7966u: f.truetype = true; break;  // 'glyf'
            case 0x43464620u: f.cff = true; break;       // 'CFF '
            case 0x43464632u: f.cff2 = true; break;      // 'CFF2'
            case 0x434F4C52u: f.colr = true; break;      // 'COLR'
            case 0x73626978u: f.sbix = true; break;      // 'sbix'
            case 0x43424454u: f.cbdt = true; break;      // 'CBDT'
            case 0x47535542u: f.gsub = true; break;      // 'GSUB'
            case 0x47504F53u: f.gpos = true; break;      // 'GPOS'
            default: break;
        }
    }
    if (f.cff2) f.cff = false;  // CFF2 = 可变 CFF，和 CFF 1.0 的解析完全两套
    f.glyfMissing = !f.truetype && !f.cff && !f.cff2;
    return f;
}

std::string TtfFontEngine::describe(FontId id) const {
    if (id == 0 || static_cast<size_t>(id) > impl_->instances.size()) return std::string();
    const FontInstance& inst = *impl_->instances[static_cast<size_t>(id - 1)];
    if (!inst.face) return std::string();
    return inst.path + "#" + std::to_string(inst.faceIndex) + " (" + inst.face->family() + " " +
           inst.face->subfamily() + ", " + std::to_string(static_cast<int>(inst.px)) + "px)";
}

FaceFormat TtfFontEngine::format(FontId id) const {
    if (id == 0 || static_cast<size_t>(id) > impl_->instances.size()) return FaceFormat();
    const FontInstance& inst = *impl_->instances[static_cast<size_t>(id - 1)];
    if (inst.path.empty() || inst.path == "<app-font>") {
        // 内存字体没有路径：用实例里的 face 只能判"有没有轮廓源"，表级信息拿不到
        FaceFormat f;
        f.glyfMissing = !inst.face;
        return f;
    }
    return inspectFaceFormat(inst.path, inst.faceIndex);
}

} // namespace nui
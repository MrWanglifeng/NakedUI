// NakedFont - COLR v1 Paint 树解析
//
// 只解析"静态几何与颜色"，变体索引（varIndexBase、ClipList、VarStore）不参与求值：
// 可变字体在 COLR v1 上的颜色/几何变化属于进阶能力，先保证默认实例正确。
#include "color_data.h"
#include "face_data.h"
#include "reader.h"

#include <string>
#include <vector>

namespace nfont {
namespace detail {
namespace {

constexpr int kMaxDepth = 24;
constexpr int kMaxNodes = 512;

uint32_t u24(const Reader& r, uint32_t p) {
    return (uint32_t(r.u8(p)) << 16) | (uint32_t(r.u8(p + 1)) << 8) | uint32_t(r.u8(p + 2));
}

bool readColorLine(const Reader& r, const ColorData& cd, uint32_t lineOff, bool varStops, std::vector<GradientStop>& out) {
    const uint8_t extend = r.u8(lineOff);
    (void)extend;  // 0=pad 1=repeat 2=reflect，先交给渲染端按默认 pad 处理
    const uint16_t n = r.u16(lineOff + 1);
    if (!r.ok() || n == 0 || n > 256) return false;
    const uint32_t step = varStops ? 10u : 6u;
    out.reserve(n);
    for (uint16_t i = 0; i < n; ++i) {
        const uint32_t q = lineOff + 3 + uint32_t(i) * step;
        GradientStop st;
        st.offset = r.f2dot14(q);
        st.paletteIndex = r.u16(q + 2);
        st.alpha = r.f2dot14(q + 4);
        if (!r.ok()) return false;
        (void)cd;
        out.push_back(st);
    }
    return true;
}

bool parsePaint(const Reader& r, const ColorData& cd, uint32_t off, PaintNode& out, int depth, int& budget,
                std::string* why);

bool parseChild(const Reader& r, const ColorData& cd, uint32_t parent, uint32_t relOffset, PaintNode& out,
                int depth, int& budget, std::string* why) {
    if (relOffset == 0) return false;
    return parsePaint(r, cd, parent + relOffset, out, depth, budget, why);
}

bool parsePaint(const Reader& r, const ColorData& cd, uint32_t off, PaintNode& out, int depth, int& budget,
                std::string* why) {
    if (depth > kMaxDepth) {
        if (why) *why = "Paint 树递归过深";
        return false;
    }
    if (--budget < 0) {
        if (why) *why = "Paint 节点数超限";
        return false;
    }
    out = PaintNode{};
    out.format = r.u8(off);
    if (!r.ok()) {
        if (why) *why = "Paint format 越界";
        return false;
    }
    switch (out.format) {
        case 1: {  // PaintColrLayers
            out.kind = PaintKind::Layers;
            const uint8_t numLayers = r.u8(off + 1);
            const uint32_t firstLayer = r.u32(off + 2);  // firstLayerIndex 是 uint32，不是 uint8
            if (!r.ok() || cd.v1LayerList == 0) return false;
            const uint32_t layerCount = r.u32(cd.v1LayerList);
            if (firstLayer + numLayers > layerCount) {
                if (why) *why = "PaintColrLayers 图层区间越界";
                return false;
            }
            out.children.reserve(numLayers);
            for (uint8_t i = 0; i < numLayers; ++i) {
                const uint32_t q = cd.v1LayerList + 4 + (firstLayer + i) * 4u;
                const uint32_t rel = r.u32(q);
                if (!r.ok()) return false;
                PaintNode child;
                if (!parsePaint(r, cd, cd.v1LayerList + rel, child, depth + 1, budget, why)) return false;
                out.children.push_back(std::move(child));
            }
            return true;
        }
        case 2:
        case 3: {  // PaintSolid / PaintVarSolid
            out.kind = PaintKind::Solid;
            out.variable = (out.format == 3);
            out.paletteIndex = r.u16(off + 1);
            out.alpha = r.f2dot14(off + 3);
            return r.ok();
        }
        case 4:
        case 5: {  // PaintLinearGradient(Var)
            out.kind = PaintKind::LinearGradient;
            out.variable = (out.format == 5);
            const uint32_t line = off + u24(r, off + 1);
            out.p0x = r.i16(off + 4);
            out.p0y = r.i16(off + 6);
            out.p1x = r.i16(off + 8);
            out.p1y = r.i16(off + 10);
            out.p2x = r.i16(off + 12);
            out.p2y = r.i16(off + 14);
            return r.ok() && readColorLine(r, cd, line, out.variable, out.stops);
        }
        case 6:
        case 7: {  // PaintRadialGradient(Var)
            out.kind = PaintKind::RadialGradient;
            out.variable = (out.format == 7);
            const uint32_t line = off + u24(r, off + 1);
            out.p0x = r.i16(off + 4);
            out.p0y = r.i16(off + 6);
            out.r0 = r.u16(off + 8);
            out.p1x = r.i16(off + 10);
            out.p1y = r.i16(off + 12);
            out.r1 = r.u16(off + 14);
            return r.ok() && readColorLine(r, cd, line, out.variable, out.stops);
        }
        case 8:
        case 9: {  // PaintSweepGradient(Var)
            out.kind = PaintKind::SweepGradient;
            out.variable = (out.format == 9);
            const uint32_t line = off + u24(r, off + 1);
            out.p0x = r.i16(off + 4);
            out.p0y = r.i16(off + 6);
            out.startAngle = r.f2dot14(off + 8);
            out.endAngle = r.f2dot14(off + 10);
            return r.ok() && readColorLine(r, cd, line, out.variable, out.stops);
        }
        case 10: {  // PaintGlyph
            out.kind = PaintKind::Glyph;
            out.glyph = r.u16(off + 4);
            PaintNode child;
            if (!parseChild(r, cd, off, u24(r, off + 1), child, depth + 1, budget, why)) return false;
            out.children.push_back(std::move(child));
            return true;
        }
        case 11: {  // PaintColrGlyph
            out.kind = PaintKind::ColrGlyph;
            out.glyph = r.u16(off + 1);
            return r.ok();
        }
        case 12:
        case 13: {  // PaintTransform(Var)
            out.kind = PaintKind::Transform;
            out.variable = (out.format == 13);
            const uint32_t tr = off + u24(r, off + 4);
            out.a = r.fixed16_16(tr);
            out.b = r.fixed16_16(tr + 4);
            out.c = r.fixed16_16(tr + 8);
            out.d = r.fixed16_16(tr + 12);
            // Affine2x2 只有 xx/yx/xy/yy 四个 Fixed（16 字节），没有平移分量；
            // 平移在 COLR v1 里由独立的 PaintTranslate 节点表达。
            out.e = 0.f;
            out.f = 0.f;
            PaintNode child;
            if (!parseChild(r, cd, off, u24(r, off + 1), child, depth + 1, budget, why)) return false;
            out.children.push_back(std::move(child));
            return r.ok();
        }
        case 14:
        case 15: {  // PaintTranslate(Var)
            out.kind = PaintKind::Translate;
            out.variable = (out.format == 15);
            out.e = r.i16(off + 4);
            out.f = r.i16(off + 6);
            PaintNode child;
            if (!parseChild(r, cd, off, u24(r, off + 1), child, depth + 1, budget, why)) return false;
            out.children.push_back(std::move(child));
            return r.ok();
        }
        case 16:
        case 17: {  // PaintScale(Var)
            out.kind = PaintKind::Scale;
            out.variable = (out.format == 17);
            out.a = r.f2dot14(off + 4);
            out.d = r.f2dot14(off + 6);
            PaintNode child;
            if (!parseChild(r, cd, off, u24(r, off + 1), child, depth + 1, budget, why)) return false;
            out.children.push_back(std::move(child));
            return r.ok();
        }
        case 18:
        case 19: {  // PaintScaleAroundCenter(Var)
            out.kind = PaintKind::ScaleAroundCenter;
            out.variable = (out.format == 19);
            out.a = r.f2dot14(off + 4);
            out.d = r.f2dot14(off + 6);
            out.e = r.i16(off + 8);
            out.f = r.i16(off + 10);
            PaintNode child;
            if (!parseChild(r, cd, off, u24(r, off + 1), child, depth + 1, budget, why)) return false;
            out.children.push_back(std::move(child));
            return r.ok();
        }
        case 20:
        case 21: {  // PaintScaleUniform(Var)
            out.kind = PaintKind::ScaleUniform;
            out.variable = (out.format == 21);
            out.a = out.d = r.f2dot14(off + 4);
            PaintNode child;
            if (!parseChild(r, cd, off, u24(r, off + 1), child, depth + 1, budget, why)) return false;
            out.children.push_back(std::move(child));
            return r.ok();
        }
        case 22:
        case 23: {  // PaintScaleUniformAroundCenter(Var)
            out.kind = PaintKind::ScaleUniformAroundCenter;
            out.variable = (out.format == 23);
            out.a = out.d = r.f2dot14(off + 4);
            out.e = r.i16(off + 6);
            out.f = r.i16(off + 8);
            PaintNode child;
            if (!parseChild(r, cd, off, u24(r, off + 1), child, depth + 1, budget, why)) return false;
            out.children.push_back(std::move(child));
            return r.ok();
        }
        case 24:
        case 25: {  // PaintRotate(Var)
            out.kind = PaintKind::Rotate;
            out.variable = (out.format == 25);
            out.startAngle = r.f2dot14(off + 4);  // 角度
            PaintNode child;
            if (!parseChild(r, cd, off, u24(r, off + 1), child, depth + 1, budget, why)) return false;
            out.children.push_back(std::move(child));
            return r.ok();
        }
        case 26:
        case 27: {  // PaintRotateAroundCenter(Var)
            out.kind = PaintKind::RotateAroundCenter;
            out.variable = (out.format == 27);
            out.startAngle = r.f2dot14(off + 4);
            out.e = r.i16(off + 6);
            out.f = r.i16(off + 8);
            PaintNode child;
            if (!parseChild(r, cd, off, u24(r, off + 1), child, depth + 1, budget, why)) return false;
            out.children.push_back(std::move(child));
            return r.ok();
        }
        case 28:
        case 29: {  // PaintSkew(Var)
            out.kind = PaintKind::Skew;
            out.variable = (out.format == 29);
            out.startAngle = r.f2dot14(off + 4);
            out.endAngle = r.f2dot14(off + 6);
            PaintNode child;
            if (!parseChild(r, cd, off, u24(r, off + 1), child, depth + 1, budget, why)) return false;
            out.children.push_back(std::move(child));
            return r.ok();
        }
        case 30:
        case 31: {  // PaintSkewAroundCenter(Var)
            out.kind = PaintKind::SkewAroundCenter;
            out.variable = (out.format == 31);
            out.startAngle = r.f2dot14(off + 4);
            out.endAngle = r.f2dot14(off + 6);
            out.e = r.i16(off + 8);
            out.f = r.i16(off + 10);
            PaintNode child;
            if (!parseChild(r, cd, off, u24(r, off + 1), child, depth + 1, budget, why)) return false;
            out.children.push_back(std::move(child));
            return r.ok();
        }
        case 32: {  // PaintComposite
            out.kind = PaintKind::Composite;
            out.compositeMode = r.u8(off + 4);
            PaintNode src;
            if (!parseChild(r, cd, off, u24(r, off + 1), src, depth + 1, budget, why)) return false;
            PaintNode backdrop;
            if (!parseChild(r, cd, off, u24(r, off + 5), backdrop, depth + 1, budget, why)) return false;
            out.children.push_back(std::move(src));
            out.children.push_back(std::move(backdrop));
            return r.ok();
        }
        default:
            if (why) *why = "不支持的 Paint format " + std::to_string(out.format);
            return false;
    }
}

} // namespace

bool colrPaintLookup(const FaceData& f, uint16_t gid, PaintNode& out, std::string* detail) {
    const ColorData& cd = f.colorData;
    if (!cd.colrV1) {
        if (detail) *detail = "该字体没有 COLR v1 数据";
        return false;
    }
    auto it = cd.paintIndex.find(gid);
    if (it == cd.paintIndex.end()) {
        if (detail) *detail = "该字形没有 v1 Paint 记录";
        return false;
    }
    Reader r(f.data.data(), f.data.size());
    int budget = kMaxNodes;
    if (!parsePaint(r, cd, it->second, out, 0, budget, detail)) return false;
    if (!r.ok()) {
        if (detail) *detail = "Paint 数据越界";
        return false;
    }
    return true;
}

} // namespace detail
} // namespace nfont
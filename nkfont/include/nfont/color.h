// NakedFont - 彩色字形（COLR v0 + CPAL）
//
// 覆盖范围说明：
//   * COLR v0：字形 = 一组彩色图层，每层是"另一个字形的轮廓 + 调色板索引"，
//     解析成图层列表后，渲染端按顺序用调色板颜色填色即可，不需要额外位图。
//   * COLR v1（Paint 图）：只报"存在 v1 数据"，不做解释（Paint 树体量和 v0 完全不是一个量级，
//     放进核心解析器会显著膨胀；渲染端可以降级成单色）。
//   * CBDT/CBLC、sbix：只报可用性，不解析位图（位图解码属于渲染端/编解码层）。
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace nfont {

class Face;

struct ColorRGBA {
    uint8_t r = 0, g = 0, b = 0, a = 255;
};

// 一个彩色图层：用 gid 的轮廓 + 调色板第 paletteIndex 项的颜色
struct ColorLayer {
    uint16_t gid = 0;
    uint16_t paletteIndex = 0;
};

// ---- COLR v1：Paint 树（渲染端按树逐层绘制） ----
enum class PaintKind : uint8_t {
    None,
    Layers,                   // PaintColrLayers：按 children 顺序叠放
    Solid,                    // PaintSolid / PaintVarSolid
    LinearGradient,           // PaintLinearGradient(Var)
    RadialGradient,           // PaintRadialGradient(Var)
    SweepGradient,            // PaintSweepGradient(Var)
    Glyph,                    // PaintGlyph：用 glyph 的轮廓裁剪子树
    ColrGlyph,                // PaintColrGlyph：引用另一个彩色字形
    Transform,                // PaintTransform(Var)：仿射
    Translate,                // PaintTranslate(Var)
    Scale,                    // PaintScale(Var)
    ScaleAroundCenter,        // PaintScaleAroundCenter(Var)
    ScaleUniform,             // PaintScaleUniform(Var)
    ScaleUniformAroundCenter, // PaintScaleUniformAroundCenter(Var)
    Rotate,                   // PaintRotate(Var)
    RotateAroundCenter,       // PaintRotateAroundCenter(Var)
    Skew,                     // PaintSkew(Var)
    SkewAroundCenter,         // PaintSkewAroundCenter(Var)
    Composite                 // PaintComposite：children = {源, 背景}
};

struct GradientStop {
    float offset = 0.f;       // F2Dot14
    uint16_t paletteIndex = 0;
    float alpha = 1.f;        // F2Dot14
};

struct PaintNode {
    PaintKind kind = PaintKind::None;
    uint16_t format = 0;      // 原始 paint format（调试用）
    uint16_t glyph = 0;       // Glyph / ColrGlyph
    uint16_t paletteIndex = 0;
    float alpha = 1.f;
    std::vector<PaintNode> children;  // Layers 为多层，其余最多两个（Composite: src+backdrop）
    // 仿射：x' = a*x + c*y + e, y' = b*x + d*y + f
    float a = 1.f, b = 0.f, c = 0.f, d = 1.f, e = 0.f, f = 0.f;
    // 渐变几何（线性用 p0/p1/p2，径向用 p0/r0 与 p1/r1，扫描用 p0 与起止角）
    float p0x = 0.f, p0y = 0.f, p1x = 0.f, p1y = 0.f, p2x = 0.f, p2y = 0.f;
    float r0 = 0.f, r1 = 0.f;
    float startAngle = 0.f, endAngle = 0.f;
    std::vector<GradientStop> stops;
    uint8_t compositeMode = 0;  // Composite 的混合模式
    bool variable = false;      // 该节点带 varIndexBase（当前按静态值解析）
};

// 彩色字形能力描述
struct ColorInfo {
    bool hasColrV0 = false;   // COLR v0 图层可用（本模块解析）
    bool hasColrV1 = false;   // 有 v1 Paint 数据，但未解析
    bool hasCpal = false;
    bool hasSbix = false;     // Apple 位图
    bool hasCbdt = false;     // 内嵌 PNG 位图（EBLC/CBDT 或 CBLC/CBDT）
    uint16_t numPaletteEntries = 0;
    uint16_t numPalettes = 0;
};

// ---- 位图字形（sbix / CBDT+CBLC）----
enum class BitmapFormat : uint8_t { None, Png, Jpeg, Tiff, Duplicate, Bgra };

struct BitmapGlyph {
    uint16_t ppem = 0;        // 该 strike 的像素尺寸
    uint16_t width = 0;       // 图像宽（像素）
    uint16_t height = 0;
    int16_t bearingX = 0;     // 相对字形原点的偏移
    int16_t bearingY = 0;
    int16_t advance = 0;      // 水平推进（像素；0 表示用 hmtx 换算）
    BitmapFormat format = BitmapFormat::None;
    bool fromSbix = false;
    std::vector<uint8_t> data;  // 原始编码数据（PNG/JPEG/TIFF），解码交给渲染端
};

// 取最接近 preferPpem 的位图字形；没有位图数据返回 false
bool bitmapGlyph(const Face& face, uint16_t gid, uint16_t preferPpem, BitmapGlyph& out,
                 std::string* detail = nullptr);

// ---- 解码后的位图（像素已解出来，直接给渲染端）----
// 像素格式固定 0xAARRGGBB（BGRA 字节序）、**预乘**，与 NakedUI 的 Surface 一致。
struct BitmapImage {
    uint16_t ppem = 0;
    int width = 0;
    int height = 0;
    int16_t bearingX = 0;
    int16_t bearingY = 0;
    int16_t advance = 0;
    bool fromSbix = false;
    std::vector<uint32_t> pixels;
};

// 库内不实现 PNG/inflate（那是另一个库的活），解码器由使用方注入：
// NakedUI 传的就是内核自带的 nui::png::decodePng。回调约定：
//   data/size 是一整张 PNG；成功时填 w/h/pixels（0xAARRGGBB 预乘），返回 true。
using PngDecodeFn = bool (*)(const uint8_t* data, size_t size, int& w, int& h,
                             std::vector<uint32_t>& pixels, std::string* error);
void setPngDecoder(PngDecodeFn fn);
PngDecodeFn pngDecoder();

// 取位图字形并解码成像素；PNG 需要先 setPngDecoder，CBDT imageFormat 19（裸 BGRA）不需要
bool bitmapImage(const Face& face, uint16_t gid, uint16_t preferPpem, BitmapImage& out,
                 std::string* detail = nullptr);

// 把已取到的原始位图字节解码成像素（bitmapImage 就是 bitmapGlyph + 这一层）
bool decodeBitmap(const BitmapGlyph& raw, BitmapImage& out, std::string* detail = nullptr);

// 取字形的 COLR v1 Paint 树；没有 v1 数据返回 false（detail 说明原因）
bool colorPaint(const Face& face, uint16_t gid, PaintNode& out, std::string* detail = nullptr);

} // namespace nfont
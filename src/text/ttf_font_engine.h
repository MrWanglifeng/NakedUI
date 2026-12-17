// NakedUI 内核：纯 TTF 字体引擎（于于 third_party/nfont，不再经过 GDI）
//
// 平台侧只需要提供一件事：族名 → 候选字体文件路径（Windows 走注册表）。
// 其余（族名→face、码位→字形、设计单位→设备像素、轮廓展开）全部在这里做，
// 因此这个文件不允许出现 windows.h —— 换平台只要换 resolver。
#pragma once

#include "nakedui/graphics/font.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace nui {

// 字体文件里有哪些表：诊断用（"文字为什么不显示"十有八九是格式不支持）
struct FaceFormat {
    bool truetype = false;  // glyf/loca
    bool cff = false;       // CFF 1.0（OTTO）
    bool cff2 = false;      // CFF2（可变 CFF）：本库不解析，需要静态实例
    bool colr = false;
    bool sbix = false;
    bool cbdt = false;
    bool gsub = false;
    bool gpos = false;
    bool glyfMissing = false;  // 既没 glyf 也没 CFF/CFF2：轮廓不可能有
};

// 读文件头判断格式（不解析整个字体，几十微秒）
FaceFormat inspectFaceFormat(const std::string& path, int faceIndex);

// 族名 → 候选字体文件绝对路径（可能多个字重各一个文件，也可能为空）
using FontFileResolver = std::function<std::vector<std::string>(const std::string& family)>;

class TtfFontEngine : public FontEngine {
public:
    explicit TtfFontEngine(FontFileResolver resolver);
    ~TtfFontEngine() override;

    TtfFontEngine(const TtfFontEngine&) = delete;
    TtfFontEngine& operator=(const TtfFontEngine&) = delete;

    FontId createFont(const FontSpec& spec, float scale) override;
    int lineHeight(FontId id) override;
    int ascent(FontId id) override;
    TextDecoration decoration(FontId id) override;
    GlyphId glyph(FontId id, uint32_t codepoint) override;
    // 回退字形按回退族的 ascent 对齐：值 = 回退族 ascent(px) - 主族 ascent(px)，向下为正
    int baselineShift(FontId id, GlyphId glyph) override;
    int advance(FontId id, GlyphId glyph) override;
    float advanceF(FontId id, GlyphId glyph) override;
    bool outline(FontId id, GlyphId glyph, GlyphOutline& out) override;
    // bitmap() 故意不实现：轮廓走内核 Rasterizer，覆盖位图那条回退路径不再需要

    // 彩色位图字形（sbix / CBDT）：像素 0xAARRGGBB 预乘，解码结果按 (face, gid, ppem) 缓存。
    // pixelSize <= 0 时用该实例自身的 em 高度。字体没有位图字形返回 nullptr。
    GlyphImagePtr image(FontId id, GlyphId glyph, int pixelSize) override;

    // 矢量彩色字形（COLR v0/v1）：扁平成"gid 轮廓 + brush"图层，brush 已换算到设备像素。
    std::vector<ColorLayer> colorLayers(FontId id, GlyphId glyph) override;

    // 应用自带字体：注册后同族名优先于系统字体命中（发布时把字体打进包里用）
    bool addFontFile(const std::string& path) override;
    bool addFontMemory(const std::string& tag, std::vector<uint8_t> data) override;

    // 子集化：走 nfont 的 TrueType/CFF 子集，输出可直接落盘的字体字节
    std::vector<uint8_t> subsetFont(FontId id, const std::vector<uint32_t>& codepoints,
                                    std::string* error) override;

    // 整形 + 定位（GSUB liga/calt + GPOS kern/mark）：主字体覆盖不了时返回 false，
    // 由排版层退回逐字 advance（那条路才会走回退字体链）。
    bool shapeRun(FontId id, const uint32_t* codepoints, size_t count,
                  std::vector<ShapedGlyph>& out) override;

    // 竖排：advanceHeight/vOrg 直接来自 vhea/vmtx/VORG（没有表时 nfont 自己兜底成字身）；
    // shapeRunVertical 只做 vert/vrt2 的字形替换，位置由排版层按字高计算。
    int advanceHeight(FontId id, GlyphId glyph) override;
    int verticalOrigin(FontId id, GlyphId glyph) override;
    bool shapeRunVertical(FontId id, const uint32_t* codepoints, size_t count,
                          std::vector<ShapedGlyph>& out) override;

    // 诊断：当前实例实际用到的字体文件与 face 序号（找不到字体时为空）
    std::string describe(FontId id) const;

    // 诊断：当前实例所用字体文件的格式（CFF2 / CID 这类"不支持的格式"看这里）
    FaceFormat format(FontId id) const;

    // 诊断：一个字形最后是由哪个字体画的（族名/字重，如 "Malgun Gothic/700"）。
    // 槽位 0（主字体）返回主族；GlyphId 无效时返回空。
    std::string glyphSource(FontId id, GlyphId glyph) const;

    // 诊断：回退命中次数 / 轮廓缓存命中率
    std::size_t fallbackHits() const;
    std::size_t outlineCacheHits() const;
    std::size_t outlineCacheMisses() const;
    void clearOutlineCache();

    // 诊断：整形缓存（GSUB+GPOS 结果，按字体实例 + 横竖排 + 码位序列缓存）
    std::size_t shapeCacheHits() const;
    std::size_t shapeCacheMisses() const;
    void clearShapeCache();
    void setShapeCacheCapacity(std::size_t entries);

    // 小字 hinting：8–16px 的竖/横笔整像素归整（曲线不动）
    void setHintingEnabled(bool on);
    bool hintingEnabled() const;
    void setHintingMaxPx(float px); // 超过这个字号不 hint，默认 16
    bool hintsPixels() const override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace nui
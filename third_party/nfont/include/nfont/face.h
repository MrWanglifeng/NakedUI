// NakedFont - 字体面（Face）公共接口
#pragma once

#include "color.h"
#include "types.h"
#include "variation.h"

#include <memory>
#include <string>
#include <vector>

namespace nfont {

namespace detail {
struct FaceAccess;  // 内部访问入口（子集化用）
}

enum class Format : uint8_t {
    TrueType,  // glyf 轮廓，本模块支持
    CFF,       // OTF/CFF：度量可用，轮廓不支持（明确报错而不是给空轮廓）
    Unknown,
};

enum class Error : uint8_t {
    Ok = 0,
    FileNotFound,
    ReadFailed,
    NotAFont,
    UnsupportedContainer,  // WOFF / WOFF2
    TruncatedTable,
    BadTable,
    BadGlyphData,
    IndexOutOfRange,
    OutOfMemory,
};

const char* errorName(Error e);

// 与匹配、排版相关的度量，全部是字体单位。
struct Metrics {
    uint16_t unitsPerEm = 1000;

    // hhea（排版默认走这一组，和 GDI/浏览器一致）
    int16_t ascender = 0;
    int16_t descender = 0;
    int16_t lineGap = 0;

    // OS/2 sTypoAscender/Descender/LineGap
    int16_t typoAscender = 0;
    int16_t typoDescender = 0;
    int16_t typoLineGap = 0;

    // OS/2 usWinAscent/Descent（裁剪框用）
    uint16_t winAscent = 0;
    uint16_t winDescent = 0;

    int16_t xHeight = 0;
    int16_t capHeight = 0;

    // vhea（竖排）。字体没有 vhea 时，这组由 ascender/descender 兜底推出来，
    // hasVerticalMetrics 仍为 false，调用方可据此决定要不要走"假竖排"（旋转拉丁）。
    int16_t vertAscender = 0;
    int16_t vertDescender = 0;
    int16_t vertLineGap = 0;
    bool hasVerticalMetrics = false;

    int16_t underlinePosition = 0;
    int16_t underlineThickness = 0;
    int16_t strikeoutPosition = 0;
    int16_t strikeoutSize = 0;

    int16_t subscriptXSize = 0, subscriptYSize = 0, subscriptXOffset = 0, subscriptYOffset = 0;
    int16_t superscriptXSize = 0, superscriptYSize = 0, superscriptXOffset = 0, superscriptYOffset = 0;

    float italicAngle = 0.f;

    uint16_t weightClass = 400;  // usWeightClass
    uint16_t widthClass = 5;     // usWidthClass
    bool bold = false;
    bool italic = false;
    bool regular = true;

    // OS/2 fsType：嵌入许可位，导出 PDF 前应当检查
    uint16_t fsType = 0;
    uint32_t unicodeRange[4] = {0, 0, 0, 0};
    uint32_t codepageRange[2] = {0, 0};
    uint16_t firstCharIndex = 0;
    uint16_t lastCharIndex = 0;

    // 0x0000 = Installable Embedding，可自由嵌入
    bool installableEmbedding() const { return (fsType & 0x000F) == 0x0000; }
    // 0x0002 = Restricted License，不允许嵌入
    bool restrictedEmbedding() const { return (fsType & 0x0002) != 0; }
};

class Face {
public:
    Face();
    ~Face();
    Face(Face&&) noexcept;
    Face& operator=(Face&&) noexcept;
    Face(const Face&) = delete;
    Face& operator=(const Face&) = delete;

    // 失败返回 nullptr，*err 给出原因（err 可为空）。
    // index 用于 TTC；非集合字体只有 index 0。
    static std::unique_ptr<Face> loadFile(const std::string& path, int index, Error* err,
                                          std::string* detail = nullptr);
    static std::unique_ptr<Face> loadFile(const std::string& path, Error* err = nullptr);
    static std::unique_ptr<Face> loadMemory(std::vector<uint8_t> data, int index, Error* err,
                                            std::string* detail = nullptr);

    // TTC 里的 face 数量；普通字体为 1；读不到返回 0
    static int countFaces(const std::string& path);

#if defined(_WIN32)
    // Windows 专用重载：用 _wfopen 直接吃宽字符路径。
    // 系统字体目录里就有"方正粗黑宋简体.ttf"这类名字，走窄字符会因代码页不匹配打不开。
    static std::unique_ptr<Face> loadFile(const std::wstring& path, int index, Error* err,
                                          std::string* detail = nullptr);
    static std::unique_ptr<Face> loadFile(const std::wstring& path, Error* err = nullptr);
    static int countFaces(const std::wstring& path);
#endif

    bool valid() const;
    Error lastError() const;
    const std::string& errorDetail() const;

    Format format() const;
    bool isCollection() const;
    int faceIndex() const;
    int faceCount() const;

    const Metrics& metrics() const;

    const std::string& family() const;
    const std::string& subfamily() const;
    const std::string& fullName() const;
    const std::string& postScriptName() const;

    // 该族在 name 表里的全部写法（nameID 1 / 16，各语言与平台，已去重）。
    // "Microsoft YaHei" 与 "微软雅黑" 是同一族的两条记录，用户传哪个都要能命中。
    const std::vector<std::string>& familyAliases() const;

    bool isVariable() const;   // 有 fvar

    // ---------------- 可变字体
    size_t variationAxisCount() const;
    VariationAxis variationAxis(size_t index) const;  // index 越界返回空轴
    // 设置轴（未指定的轴回到默认值）；坐标会经 avar 重映射。
    // 注意：已经拿到的 GlyphOutline 不会自动刷新，调用方需要重新取。
    bool setVariations(const std::vector<AxisValue>& axes, std::string* detail = nullptr);
    void clearVariations();
    float variationValue(const std::string& tag) const;  // 当前用户值（不是归一化值）

    // ---- 命名实例（fvar instanceRecord）
    size_t variationInstanceCount() const;
    VariationInstance variationInstance(size_t index) const;   // 越界返回空实例
    bool setVariationInstance(size_t index, std::string* detail = nullptr);

    // ---- MVAR：字体级度量变化（hasc/hdsc/hlgp/undo/strs ...），没有对应记录返回 0
    bool hasMvar() const;
    float metricDelta(const std::string& tag) const;
    // 带 MVAR 增量的排版度量（字体单位，未启用变化时与 metrics() 完全一致）。
    // ascender 为正、descender 为负；行距由调用方按 ascender - descender + lineGap 算。
    // vertical = true 时取 vhea 那组（vasc/vdsc/vlgp）。
    struct LayoutMetrics {
        float ascender = 0.f;
        float descender = 0.f;
        float lineGap = 0.f;
        float xHeight = 0.f;
        float capHeight = 0.f;
        float underlinePosition = 0.f;
        float underlineThickness = 0.f;
        float strikeoutPosition = 0.f;
        float strikeoutSize = 0.f;
    };
    LayoutMetrics layoutMetrics(bool vertical = false) const;
    // ---- cvar：是否存在 CVT 变化数据（不做 hinting，仅暴露能力与增量计算）
    bool hasCvar() const;

    // ---- COLR v1 Paint 树；没有 v1 数据（或该字形没有 Paint 记录）返回 false
    bool colorPaint(uint16_t gid, PaintNode& out, std::string* detail = nullptr) const;

    // ---- 位图字形（sbix / CBDT）：挑最接近 preferPpem 的一张
    bool bitmapGlyph(uint16_t gid, uint16_t preferPpem, BitmapGlyph& out, std::string* detail = nullptr) const;
    // 同上，但把像素解出来（PNG 需先 nfont::setPngDecoder）
    bool bitmapImage(uint16_t gid, uint16_t preferPpem, BitmapImage& out, std::string* detail = nullptr) const;
    // 当前实例的归一化坐标哈希：轮廓缓存用它区分"同一个字形的不同实例"
    uint32_t variationHash() const;
    bool hasGvar() const;
    bool hasHvar() const;
    bool hasColor() const;     // 有 COLR/CPAL/CBDT/sbix：彩色字形（本模块不解析图层）
    bool hasKerning() const;
    uint16_t cmapFormat() const;

    uint16_t glyphCount() const;

    // 码位 → 字形索引。0 表示缺字（.notdef）。
    uint16_t glyphIndex(uint32_t codepoint) const;
    bool hasGlyph(uint32_t codepoint) const;

    uint16_t advanceWidth(uint16_t gid) const;
    int16_t leftSideBearing(uint16_t gid) const;

    // 竖排度量。advanceHeight 在没有 vmtx 时退化为 ascender - descender（即字身）；
    // verticalOriginY 优先 VORG（CFF），否则取 ascender（TrueType 的约定）。
    // 竖排落笔：垂直原点 (advanceWidth/2, verticalOriginY) 与基线原点重合。
    uint16_t advanceHeight(uint16_t gid) const;
    int16_t topSideBearing(uint16_t gid) const;
    int16_t verticalOriginY(uint16_t gid) const;
    bool hasVerticalMetrics() const;

    // 只读 glyf 头的包围盒，不展开轮廓（列宽估算/裁剪用）
    bool glyphBounds(uint16_t gid, int16_t& xMin, int16_t& yMin, int16_t& xMax, int16_t& yMax) const;

    // 展开轮廓：简单字形 + 复合字形（含缩放/2x2/点对齐）。
    // 返回 false：gid 越界、空字形、CFF 字体、数据损坏。
    bool outline(uint16_t gid, GlyphOutline& out) const;

    // ---------------- 彩色字形（COLR v0 + CPAL）
    ColorInfo colorInfo() const;
    // 该字形是否有 COLR v0 图层；没有返回 0
    size_t colorLayerCount(uint16_t gid) const;
    // 取图层列表（按绘制顺序）；不可用返回 false
    bool colorLayers(uint16_t gid, std::vector<ColorLayer>& out) const;
    // 0 号调色板（已从 BGRA 转成 RGBA）
    const std::vector<ColorRGBA>& colorPalette() const;

    // kern format 0（MS 与 Apple 两种头都支持）。没有配对时返回 0。
    int16_t kerning(uint16_t left, uint16_t right) const;

    // 原始文件字节（内嵌字体、导出子集时用）。
    // 返回的是只读视图：字体是 file mapping 时这段内存映射在文件上，不做拷贝。
    const uint8_t* bytes() const;
    std::size_t byteSize() const;
    // 是否走了内存映射（诊断用；loadMemory 建的 Face 恒为 false）
    bool memoryMapped() const;

private:
    // 仅供本库内部（子集化等）访问解析结果，不对外承诺 ABI
    const void* rawFaceData() const;
    friend struct detail::FaceAccess;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace nfont
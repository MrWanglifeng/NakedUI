// NakedUI - 字体与字形（内核）
// 平台只提供"字形轮廓"与"度量"，轮廓到像素的光栅化全部在内核完成。
#pragma once

#include "brush.h"
#include "canvas.h"
#include "geometry.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace nui {

using FontId = uint32_t;
using GlyphId = uint32_t;

struct GlyphOutline {
    // 设备像素坐标，原点在字形原点（基线左端），y 向下
    std::vector<std::vector<PointF>> contours;
    int advance = 0;
};

// 彩色位图字形（emoji 等 sbix / CBDT）：像素是 0xAARRGGBB 预乘，和 Surface 同一套表示
struct GlyphImage {
    int width = 0;
    int height = 0;
    int bearingX = 0;  // 相对字形原点（像素）
    int bearingY = 0;  // 基线以上（像素）
    int advance = 0;   // 水平推进（像素）
    std::vector<uint32_t> pixels;
};
using GlyphImagePtr = std::shared_ptr<const GlyphImage>;

// 矢量彩色字形的一层（COLR v0/v1 扁平化后）：用 glyph 的轮廓 + brush 填充。
// brush 的几何已换算到"设备像素、字形原点、y 向下"，渲染端只需平移到落笔点。
struct ColorLayer {
    GlyphId glyph = 0;
    Brush brush;
    float alpha = 1.f;
    // 作用在"字形原点、设备像素"轮廓上的仿射（COLR v1 的 Transform/Rotate/Skew/Scale），
    // 默认单位矩阵；x' = m[0]*x + m[2]*y + m[4]，y' = m[1]*x + m[3]*y + m[5]。
    float m[6] = {1.f, 0.f, 0.f, 1.f, 0.f, 0.f};
};

// 已栅格化的字形覆盖图（仅作为轮廓失败时的回退路径）
struct GlyphBitmap {
    int width = 0;
    int height = 0;
    int offsetX = 0;
    int offsetY = 0;
    int advance = 0;
    std::vector<uint8_t> coverage;  // width*height
};

// 平台字体引擎：只负责取矢量与度量，不做栅格化
// 整形结果：一个字形的落点（设备像素，相对行首基线）
struct ShapedGlyph {
    GlyphId glyph = 0;
    float x = 0.f;        // 字形原点
    float y = 0.f;        // 相对基线，向上为正
    float advance = 0.f;  // 这一格推进（已含字距修正）
};

// 文本装饰线的字体度量（设备像素，y 向下、以基线为 0）
// underlinePosition / strikeoutPosition 为负表示在基线下方；thickness/size 已保证 >= 1。
struct TextDecoration {
    float underlinePosition = 0.f;
    float underlineThickness = 1.f;
    float strikeoutPosition = 0.f;
    float strikeoutSize = 1.f;
    bool fromFont = false;  // true = 三个位置/粗细都来自 post / OS/2，false = 按字号推的兜底值
};

class FontEngine {
public:
    virtual ~FontEngine() = default;

    virtual FontId createFont(const FontSpec& spec, float scale) = 0;
    virtual int lineHeight(FontId id) = 0;
    virtual int ascent(FontId id) = 0;
    virtual GlyphId glyph(FontId id, uint32_t codepoint) = 0;
    virtual int advance(FontId id, GlyphId glyph) = 0;
    // 亚像素步进（设备像素，未取整）。默认退化成整数版本，支持小数步进的引擎覆盖它。
    virtual float advanceF(FontId id, GlyphId glyph) { return static_cast<float>(advance(id, glyph)); }

    // 竖排度量（设备像素）：竖排时字与字的推进是"字高"而不是"字宽"，
    // 落笔点由垂直原点（advance/2, verticalOrigin）对齐单元格顶边。
    // 默认返回 0，表示引擎没有竖排表，排版层用 lineHeight / ascent 兜底。
    virtual int advanceHeight(FontId, GlyphId) { return 0; }
    virtual int verticalOrigin(FontId, GlyphId) { return 0; }

    // 下划线 / 删除线的位置与粗细（设备像素）。默认按字号给兜底值，引擎能读 post / OS/2 就覆盖它。
    virtual TextDecoration decoration(FontId id);

    // 返回 true 表示成功填充轮廓；advance 单位设备像素
    virtual bool outline(FontId id, GlyphId glyph, GlyphOutline& out) = 0;

    // 回退路径：平台直接给覆盖位图。默认不支持。
    virtual bool bitmap(FontId, GlyphId, GlyphBitmap&) { return false; }

    // 该字形相对主字体基线的垂直补偿（设备像素，向下为正）。
    // 主字体缺字时字形来自别的族，而不同族的 ascent 差很多：不定这一项，中英/emoji
    // 混排就会看到基线一跳一跳。默认 0（单字体引擎不用管）。
    // 排版层把它加到 PlacedGlyph::y 上，位图/彩色/灰度三条路径都用同一个 y。
    virtual int baselineShift(FontId, GlyphId) { return 0; }

    // 彩色位图字形：没有返回 nullptr；实现方应自带缓存（一帧里同一个 emoji 会被反复问）。
    // pixelSize <= 0 表示用该 FontId 实例自身的 em 像素高度。
    // 引擎是否已经把字形对齐到整像素（hinting）。为 true 时排版端关掉 1/4px 亚像素相位，
    // 否则"归整过的边"又会被相位推回半像素上，白忙一场。
    virtual bool hintsPixels() const { return false; }

    virtual GlyphImagePtr image(FontId, GlyphId, int /*pixelSize*/) { return nullptr; }

    // 矢量彩色字形（COLR）：按绘制顺序返回扁平图层；不是彩色字形返回空。
    virtual std::vector<ColorLayer> colorLayers(FontId, GlyphId) { return {}; }

    // 应用自带字体：注册后族名优先命中（同名时压过系统字体），不受"没装这个字体"影响。
    // path 版直接读文件；memory 版把字体字节交给引擎（tag 仅用于诊断）。
    virtual bool addFontFile(const std::string& /*path*/) { return false; }
    virtual bool addFontMemory(const std::string& /*tag*/, std::vector<uint8_t> /*data*/) { return false; }

    // 子集化：把该实例用的字体裁成"只含这些码位"的字体文件字节。
    // 用于把字体打进安装包、许可证限制下的按需分发。失败返回空并给原因。
    virtual std::vector<uint8_t> subsetFont(FontId, const std::vector<uint32_t>& /*codepoints*/,
                                            std::string* /*error*/ = nullptr) {
        return {};
    }

    // 整形 + 定位：一整串"同体文字"（不含空白/换行）的码位 → 字形 + 位置（设备像素）。
    // 连字（fi）、字距（AV）、附标贴合都在这里发生。默认不支持，排版层回退成逐字 advance。
    virtual bool shapeRun(FontId, const uint32_t* /*codepoints*/, size_t /*count*/,
                          std::vector<ShapedGlyph>& /*out*/) {
        return false;
    }

    // 竖排整形：同上，但打开 vert/vrt2（、。，（）等换成竖排专用字形）。
    // 默认不支持，排版层退回逐字取字形。
    virtual bool shapeRunVertical(FontId, const uint32_t* /*codepoints*/, size_t /*count*/,
                                  std::vector<ShapedGlyph>& /*out*/) {
        return false;
    }
};

// 全局字体引擎（由后端在 Application::init 时注入）
FontEngine* fontEngine();
// 每次替换引擎都会递增，供依赖字形的离屏缓存判定失效。
std::uint64_t fontEngineGeneration();
std::vector<std::string> installedFontFamilies();
void setFontEngine(FontEngine* engine);

// 便捷入口：把 utf8 里出现的字符做成子集字体（自动去重，含 ASCII 基础字符）
std::vector<uint8_t> subsetFontForText(FontId id, const std::string& utf8, std::string* error = nullptr);

// 便捷入口：往当前全局引擎注册一个自带字体（引擎不支持时返回 false）
bool registerFontFile(const std::string& path);
bool registerFontMemory(const std::string& tag, std::vector<uint8_t> data);

// 内核字体对象：包装 FontId + 度量
class Font {
public:
    Font() = default;
    Font(const FontSpec& spec, float scale);

    bool valid() const { return id_ != 0; }
    FontId id() const { return id_; }
    int lineHeight() const { return lineHeight_; }
    int ascent() const { return ascent_; }
    float scale() const { return scale_; }
    const FontSpec& spec() const { return spec_; }

private:
    FontId id_ = 0;
    int lineHeight_ = 0;
    int ascent_ = 0;
    float scale_ = 1.f;
    FontSpec spec_;
};

// 排版结果
struct PlacedGlyph {
    GlyphId glyph = 0;
    int x = 0;    // 相对行首（整像素，已向下取整）
    int sp = 0;   // 亚像素相位 0..3（四分之一像素），实际位置 = x + sp/4
    int y = 0;    // 相对基线（整像素，向下为正）：附标贴合与上下标会用到
};

// 插入点：x 相对行首（像素，含亚像素误差），index 是逻辑码位下标。
struct TextCaret {
    float x = 0.f;   // 横排：行内横向位置；竖排：列内横向偏移（一般 0 或居中，光标画在列上）
    float y = 0.f;   // 竖排：列内纵向位置（列顶为 0）。横排恒为 0，表示"就在本行基线上"
    int index = 0;
};

struct TextLine {
    std::vector<PlacedGlyph> glyphs;
    int width = 0;
    // 插入点表（x 升序）：x 是行内位置，index 是这个位置对应的**逻辑码位下标**（整串口径）。
    // LTR 行 index 随 x 递增；RTL 行反过来（行首在右边），所以下游不能假设 index 单调。
    std::vector<TextCaret> carets;
    int start = 0;  // 本行第一个字符在整串中的码位下标
};

struct TextLayout {
    std::vector<TextLine> lines;
    int width = 0;
    int height = 0;
    // 竖排：lines 是"列"，PlacedGlyph.y 是相对列顶部的整像素偏移（已扣垂直原点），
    // 渲染时基线取矩形顶部而不是 top+ascent。
    bool vertical = false;
    // 右起段（阿拉伯/希伯来）：没有显式对齐标志时渲染器按右对齐落笔。
    bool rtl = false;
    // 行高（像素）：命中测试与光标/选区的纵向量尺，等于 height / lines.size()。
    int lineHeight = 0;
};

// 内核排版：贪心换行 + 基础对齐（LATIN/CJK；不支持复杂文种 shaping）
TextLayout layoutText(const std::string& utf8, const Font& font, int maxWidth, bool wrap);

// ---- 富文本排版（S3b）----
// 一个字形：span 是它在 spans 里的下标（渲染端据此取字体/颜色/装饰线）
struct RichGlyph {
    GlyphId glyph = 0;
    int x = 0;    // 相对行首（整像素）
    int sp = 0;   // 亚像素相位 0..3
    int y = 0;    // 相对本行基线（向下为正）
    int span = 0;
};

struct RichLine {
    std::vector<RichGlyph> glyphs;
    int width = 0;
    int ascent = 0;      // 本行"基线以上"高度：本行所有片段取最大
    int lineHeight = 0;  // 本行行高：本行所有片段取最大
};

struct RichTextLayout {
    std::vector<RichLine> lines;
    int width = 0;
    int height = 0;
};

// 富文本排版：每个片段各自整形（各自的字体、连字、字距都在片段内完成），片段之间共享行、
// 以"剩余宽度"续排 —— 所以换行可以落在片段内部，也可以正好落在片段边界上。
// spans 里的字体必须已解析完（family 非空、pointSize > 0，见 resolveTextSpanFont）。
// maxWidth < 0 表示不换行；wrap 为 false 时不看 maxWidth。
RichTextLayout layoutRichText(const std::vector<TextSpan>& spans, float scale, int maxWidth, bool wrap);

// 竖排排版（上→下，列左→右）：maxHeight 是列高上限，不是列宽。
// 标点走 vert/vrt2（、。，（）等换成竖排字形）；拉丁字母保持正立（不做 90° 旋转）。
TextLayout layoutTextVertical(const std::string& utf8, const Font& font, int maxHeight, bool wrap);

// UTF-8 解码
std::vector<uint32_t> decodeUtf8(const std::string& s);

// ---- UTF-16 下标互转 ----
// 内核下标是码点（UTF-8 字节用来切串），Win32 的插入符 / IME 组合串 / 编辑控件消息都按
// UTF-16 码元计：一个 emoji 在内核算 1 个下标，到 Win32 是 2 个。平台层接 IME 或给
// EDIT 控件回位置时必须过这一层，否则 emoji 之后的光标会整体偏一位。
// 越界一律夹紧到两端；落在代理对中间时归到该码点起点（和 Win32 光标行为一致）。
std::size_t utf16Length(const std::string& utf8);
std::size_t utf8ByteToUtf16(const std::string& utf8, std::size_t byteOffset);
std::size_t utf16ToUtf8Byte(const std::string& utf8, std::size_t utf16Offset);
int utf16ToCodepoint(const std::string& utf8, std::size_t utf16Offset);
std::size_t codepointToUtf16(const std::string& utf8, int codepointIndex);

// ---- 命中测试与光标/选区（坐标都相对排版原点，和 TextLine::glyphs 同一口径）----
// y → 行号；越界夹到首/末行，空排版返回 -1。
int textLineAt(const TextLayout& layout, float y);

// (x, y) → 逻辑码位下标。行内按插入点表取"最近的边界"，所以点字符中间会靠向近的一侧；
// RTL 行同样成立（点最右边得到该行最小的逻辑下标）。
int hitTestText(const TextLayout& layout, float x, float y);

// 逻辑下标 → 行内 x。下标落在换行/连字中间时取最近的插入点。
// 竖排返回该列左边（列内 x 恒为 0），纵向位置用 caretY。
float caretX(const TextLayout& layout, int index);

// 逻辑下标 → 纵向位置：横排返回行顶（行号 × lineHeight），竖排返回列内 y。
float caretY(const TextLayout& layout, int index);

// 插入点：横排是 1px 竖线（高 = lineHeight）；竖排是 2px 横杠（宽 = 列宽）。
Rect caretRect(const TextLayout& layout, int index);

// 选区 [begin, end) 的逐行矩形（不含行尾换行符那一格）；跨行时每行一个矩形。
// 起止顺序任意，内部按 min/max 处理。
std::vector<Rect> selectionRects(const TextLayout& layout, int begin, int end);

// ---- 排版缓存 ----
// 键 = 引擎代号 + 字体 + 宽度 + 换行/竖排 + 亚像素开关 + 文字；命中直接返回布局（连插入点表一起）。
// 默认 256 条、最多 16MB。setLayoutCacheCapacity(0) 关闭。返回的都是副本，调用方可以随便改。
void setLayoutCacheCapacity(std::size_t entries);
std::size_t layoutCacheSize();
std::size_t layoutCacheHits();
std::size_t layoutCacheMisses();
void clearLayoutCache();

} // namespace nui

// NakedUI - 绘图接口（后端无关）
// 后端实现：GDI（当前）/ Direct2D / DirectWrite / CoreGraphics ...
#pragma once

#include "blend.h"
#include "curve_path.h"
#include "brush.h"
#include "nakedui/core/color.h"
#include "geometry.h"
#include "image.h"
#include "mask.h"
#include "mask8.h"
#include "path.h"
#include "stroke.h"
#include "transform.h"

#include <string>
#include <vector>

namespace nui {

// 可变字体轴：用户值（不是归一化值），tag 是 4 字符，例如 "wght" / "wdth" / "opsz" / "ital" / "slnt"。
// 例：FontSpec{..., .axes = {{"wght", 650.f}}} 拿到比 Bold(700) 稍细一点的同一族真字重。
struct FontAxis {
    std::string tag;
    float value = 0.f;
};

struct FontSpec {
    std::string family = "Microsoft YaHei UI";
    int pointSize = 10;
    bool bold = false;
    bool italic = false;
    // 空 = 字体自带的默认实例；非空时引擎按这些坐标取字形（走 gvar/HVAR 插值）。
    // 字体不是可变字体、或没有对应的轴，引擎会忽略这一组并退回默认实例。
    std::vector<FontAxis> axes{};
    // OpenType 脚本 / 语言系统（都能留空）。
    // language 用来选 langsys：中日韩共用码位的汉字要靠它 + 字体的 locl 拿到
    // 对应语言的字形（"直"在日文字体里是另一套写法）。常用值 "ZHS"/"ZHT"/"JAN"/"KOR"。
    std::string script{};    // 空 = 由文本自动判断（先 latn，再 DFLT）
    std::string language{};  // 空 = 该脚本的默认 langsys
    // 额外启用的 feature（"smcp"/"pnum"/"onum"/"ss01"…）与明确关闭的默认 feature
    // （"liga"/"calt"…）。tag 必须是 4 个字符，其它忽略；ccmp/locl 不允许关。
    std::vector<std::string> features{};
    std::vector<std::string> disabledFeatures{};
};

inline bool operator==(const FontSpec& a, const FontSpec& b) {
    if (a.family != b.family || a.pointSize != b.pointSize || a.bold != b.bold || a.italic != b.italic) {
        return false;
    }
    if (a.script != b.script || a.language != b.language) return false;
    if (a.features != b.features || a.disabledFeatures != b.disabledFeatures) return false;
    if (a.axes.size() != b.axes.size()) return false;
    for (std::size_t i = 0; i < a.axes.size(); ++i) {
        if (a.axes[i].tag != b.axes[i].tag || a.axes[i].value != b.axes[i].value) return false;
    }
    return true;
}

// 文本对齐 / 排版标志
enum TextFlag {
    AlignLeft = 0x01,
    AlignHCenter = 0x02,
    AlignRight = 0x04,
    AlignTop = 0x10,
    AlignVCenter = 0x20,
    AlignBottom = 0x40,
    TextWordWrap = 0x100,   // 自动换行
    TextEllipsis = 0x200,   // 单行省略号
    // 硬裁剪到文本矩形：超出的字形直接不画。
    // 默认不开 —— 有些调用方故意传 w=1 的矩形当"不限宽"用（LineEdit 的滚动文本就是这样），
    // 一律裁剪会把那些文字整段抹掉。表格的格子/表头需要它（窄列不能让字压到隔壁）。
    TextClip = 0x400,
    // 分散对齐：把一行里的字形间距拉开，铺满文本矩形宽度（表格「分散对齐」用）。
    // 只有一个字、或者行宽已经超过矩形时不拉伸，按原样画。
    TextJustify = 0x800,
    // 竖排：文字自上而下排，矩形宽度用来看列距、高度决定换列（配合 TextWordWrap）。
    // 标点走 vert/vrt2，拉丁字母保持正立（不做 90° 旋转）。
    TextVertical = 0x1000,
    // 下划线：线的位置与粗细取自字体自己的 post 表（没有就按字号推），不是固定的 1px。
    // 和字形同色、跟着字形落在每行基线下方；竖排下忽略。
    TextUnderline = 0x2000,
    // 删除线：位置/粗细取自 OS/2 的 yStrikeoutPosition/yStrikeoutSize，穿在字腰上。
    TextStrikeOut = 0x4000,
    // 整段逆时针转 90°（等价 PipeUI 的 painter.rotate(-90)）：字头朝左、自下而上读。
    // 与 TextVertical 的区别是"字本身也转了"，拉丁字母同样侧躺 —— 自动隐藏条的竖条
    // 就是这一种。只支持单行（多行时退回正常方向，不画错位的东西）。
    TextRotate90 = 0x8000,
};

// 富文本片段（S3b）：一段连续文字 + 自己的颜色/字体。
//
// font 的继承规则（只写关心的字段）：
//   * font 全是默认值（family 空、pointSize <= 0、bold/italic 假、axes/features 空）
//     → 整份继承画布当前字体，等价于"只换颜色"；
//   * 否则 family 空就继承 family、pointSize <= 0 就继承字号，其余字段（bold/italic/
//     axes/features/script/language）按本片段自己给的算 —— 它们没有"未填"状态。
struct TextSpan {
    std::string text;
    Color color;
    FontSpec font;
};

// 把片段的"部分填写"字体补成实际字体（继承规则见 TextSpan 的注释）。
// 三个后端（默认 / DisplayListCanvas / 将来的平台后端）必须用同一份规则，否则同一段
// 富文本换个后端就换字号。
FontSpec resolveTextSpanFont(const FontSpec& spanFont, const FontSpec& baseFont);

// 后端能力查询（S6）：让上层知道自己跑在什么后端上，而不是画错了才发现被静默降级。
//
// 口径（重要，别当成性能档位）：
//   true  = 本后端真的按语义实现了，且有单测兜着（tests/raster/canvas_caps_test.cpp）；
//   false = 基类默认实现会给出不画错、只是不做的降级（各虚函数注释写明了是哪种），
//           调用方若要非它不可的效果，得自己做替代方案。
// 新增能力时先加字段、先给 false，等真实现落地再翻 true —— 反过来做就等于撒谎。
struct CanvasCaps {
    bool clipPath = false;         // clipPath 真生效（false: 空转，什么都不裁）
    bool clipRoundCorners = false; // 四角独立圆角裁剪（false: 退化成矩形 / 轮廓路径裁剪）
    bool corners = false;          // fillRoundRect / strokeRoundRect 的四角独立圆角
    bool strokeAlign = false;      // StrokeAlign::Inner / Outer 的描边落位
    bool shadow = false;           // drawShadow（false: 空转，什么都不画）
    bool ninePatch = false;        // drawNinePatch 是原生单指令（false: 退化成 9 次 drawImage）
    bool imageXform = false;       // drawImage 的目标矩形可带旋转/斜切
    bool backdropBlur = false;     // drawBackdropBlur 是原生指令（false: 空转）
    bool imageQuality = false;     // ImageQuality 的 Box / CatmullRom / Lanczos3（false: 只有 Nearest/Bilinear）
    bool mask = false;             // beginMask 软遮罩（图像 / 渐变）
    bool blendModes = false;       // 混合模式
    bool mipmap = false;           // 缩略图 mipmap
    bool subpixel = false;         // 浮点几何坐标（G3）
    bool gradientStroke = false;   // 渐变描边
    bool anisotropic = false;      // ImageQuality::Anisotropic（I2，斜看时按椭圆足迹采样）
    bool richText = false;         // drawRichText 真排版（false: 退化成逐片段 drawText）
    bool rotatedText = false;      // drawTextRotated 真旋转（false: 退回 drawText）
    bool fillRule = false;         // setFillRule(EvenOdd) 真生效（false: 一律按非零环绕）
    bool curvePath = false;        // CurvePath 原生/适配绘制
    bool strokeClip = false;       // 描边路径裁剪
    bool nestedMask = false;       // 嵌套软遮罩
    bool pdfBlendModes = false;    // PDF 混合模式语义
    bool areaCoverage = false;     // AGG 风格面积覆盖率
    int maxGradientStops = kMaxGradientStops;  // 渐变 stop 上限（超出截断，不会画错）
};
class Canvas {
public:
    void fillPath(const CurvePath&, const Brush&);
    void fillPath(const CurvePath& p, const Color& c) { fillPath(p, Brush::solid(c)); }
    void strokePath(const CurvePath&, const Brush&, const StrokeStyle&, float width = 1.f);
    void strokePath(const CurvePath& p, const Color& c, const StrokeStyle& s, float width = 1.f) {
        strokePath(p, Brush::solid(c), s, width);
    }
    // Same-colour paths in paint order. A zero count separates paints.
    // All contours within a paint share one nonzero winding accumulator.
    virtual void fillStrokeBatch(const PathRef& path, const Color& color);
    void clipPath(const CurvePath&);
    void clipStrokePath(const CurvePath&, const StrokeStyle&, float width = 1.f);

    // 阴影参数（设备无关：所有长度都是逻辑像素，录制时按 DPI 缩放成设备像素）。
    //   dx/dy    投影方向（正 = 右下），默认"往下 2px"
    //   blur     高斯模糊半径（sigma）。0 = 硬阴影；内部用三次盒式模糊逼近
    //   spread   形状先向外扩这么多再模糊（负值内缩）。内阴影忽略它
    //   inset    true = 内阴影（只画在形状内部，暗边在 -dx/-dy 那一侧）
    //   color    阴影颜色；其 alpha 是"最深处"的不透明度，边缘由模糊自然衰减
    struct ShadowSpec {
        float dx = 0.f;
        float dy = 2.f;
        float blur = 8.f;
        float spread = 0.f;
        Color color = Color(0, 0, 0, 96);
        bool inset = false;
    };
    virtual ~Canvas() = default;

    // 本后端能力（默认全部 false：这是最保守也最诚实的默认值）
    virtual CanvasCaps caps() const { return CanvasCaps(); }

    // 设备缩放比（96 DPI = 1.0）
    virtual float scaleFactor() const = 0;
    // 逻辑像素 -> 设备像素
    int dp(int logical) const {
        const float v = static_cast<float>(logical) * scaleFactor();
        return static_cast<int>(v < 0 ? v - 0.5f : v + 0.5f);
    }

    // 状态栈
    virtual void save() = 0;
    virtual void restore() = 0;

    // 坐标平移（逻辑像素）
    virtual void translate(int dx, int dy) = 0;

    // ---- 变换（对齐 QPainter：translate/scale/rotate 都是"乘在当前变换上"）----
    // 默认实现空转：不支持变换的后端只是不缩放/不旋转，不会画错位置。
    // 本库唯一的内核实现 DisplayListCanvas 在**录制阶段**把变换烘进几何，
    // 所以渲染端拿到的永远是设备像素，没有第二套坐标系。
    virtual void scale(float sx, float sy) {
        (void)sx;
        (void)sy;
    }
    void scale(float s) { scale(s, s); }
    virtual void rotate(float degrees) { (void)degrees; }
    virtual Mat2x3 transform() const { return Mat2x3(); }
    virtual void setTransform(const Mat2x3& m) { (void)m; }

    // ---- 描边样式 ----
    // 虚线/线帽/拐角。设置后对**之后**的描边生效（save/restore 会一起回滚）。
    // 默认空实现：后端不支持就按实线平头画，不会画错结构。
    virtual void setStrokeStyle(const StrokeStyle& s) { (void)s; }
    virtual StrokeStyle strokeStyle() const { return StrokeStyle(); }

    // ---- 混合模式（C2）----
    // 设置后对**之后**录制的每条指令生效（save/restore 一起回滚），语义是"图层隔离"：
    // 该指令先在自己的透明缓冲里照常画完（抗锯齿、渐变、字形全部走 SourceOver），
    // 画完再整片按 B(Cb,Cs) 合到背景上 —— 边缘不会出现"半覆盖像素被混两次"的暗边。
    // 默认空实现：后端不支持就按 SourceOver 画（颜色对、只是少一层压暗/提亮），不会画错结构。
    virtual void setBlendMode(BlendMode m) { (void)m; }
    virtual BlendMode blendMode() const { return BlendMode::SourceOver; }

    // ---- 填充规则（G7）----
    // 影响"之后录制的填充"（fillPath / fillRect 等走轮廓的填充）与"之后建立的路径裁剪"。
    // save/restore 一起回滚 —— 它是绘制属性，不是几何属性（同 SVG fill-rule / clip-rule、
    // PDF 的 f 与 f*）。描边**不受**它影响：描边轮廓必须按非零环绕填，
    // 否则粗线在尖角自交处会被奇偶规则捅出一个洞（SVG 也是这个口径）。
    // 默认空实现：后端不支持就一律按非零环绕画（简单形状全对，只有自交轮廓会多涂）。
    virtual void setFillRule(FillRule r) { (void)r; }
    virtual FillRule fillRule() const { return FillRule::NonZero; }

    // ---- 派生表面填充透明度 ----
    // 当前控件树沿袭下来的“表面填充派生强度”（默认 1 = 不派生）。
    // 本值不再由 Canvas 自动套用到所有 fill*：各控件在自己的 paint() 分支里只对真正的
    // 表面底色调用 deriveSurfaceFill()，边框、文字、图标、交互指示器等保持不透明。
    // save/restore 会一并回滚。
    virtual void setSurfaceFillOpacity(float alpha) { (void)alpha; }
    virtual float surfaceFillOpacity() const { return 1.f; }

    // 按 surfaceFillOpacity() 派生一个表面填充色：只衰减完全不透明的实心底色，
    // 半透明叠层（hover 反馈、着色层）保持原样。供各控件的 paint() 显式调用。
    Color deriveSurfaceFill(const Color& fill) const {
        const float k = surfaceFillOpacity();
        if (k >= 0.999f || fill.a < 255) return fill;
        const float clamped = k <= 0.f ? 0.f : k;
        int a = static_cast<int>(255.f * clamped + 0.5f);
        if (a < 0) a = 0;
        if (a > 255) a = 255;
        return fill.withAlpha(a);
    }

    // 任意几何描边（带当前描边样式）。默认实现什么都不画——
    // 只有真正实现了轮廓笔画的后端才该响应，静默退化成"少画一条线"比画错好。
    virtual void strokePath(const PathRef& path, const Point& at, const Color& c, int width) {
        (void)path;
        (void)at;
        (void)c;
        (void)width;
    }

    // 裁剪：与当前裁剪区求交，坐标为当前局部坐标
    virtual void clipRect(const Rect& r) = 0;
    // 圆角裁剪：继续与当前裁剪区求交。用于"卡片里的子控件不许溢出圆角"。
    // 光栅器不会逐像素现算圆角，而是把这张圆角遮罩按尺寸缓存成 8 位覆盖图，
    // 之后每个像素只多一次乘法（详见 docs/OVERVIEW.md 第二节「架构」的预乘 alpha 约定）。
    virtual void clipRoundRect(const Rect& r, int radius) = 0;
    // 四角独立圆角裁剪。默认实现退化成"按轮廓路径裁剪"（clipPath），
    // 不支持的后端宁可少切（外接轮廓与圆角矩形差在角上），也不会多露出内容。
    virtual void clipRoundRect(const Rect& r, const Corners& corners) {
        if (corners.uniform()) {
            clipRoundRect(r, static_cast<int>(std::lround(corners.tl)));
            return;
        }
        PathData path;
        fillRoundRectPath(r, corners, path);
        path.computeBounds(1);
        clipPath(PathRef(new PathData(path)), Point(0, 0));
    }
    // 任意路径裁剪：几何是本地坐标，at 是它在本地的落点。与当前裁剪区求交。
    // 旋转/斜切下才是真裁剪（矩形裁剪只剩外接框）。默认实现退化成包围盒矩形裁剪：
    // 不支持的后端宁可少切，不可多切。
    virtual void clipPath(const PathRef& path, const Point& at) {
        (void)path;
        (void)at;
    }
    virtual Rect clip() const = 0;

    // ---- 组透明 ----
    // begin/endOpacity 之间画的所有东西先在离屏缓冲里合成，再整体乘 alpha 叠上去。
    // 这才是真正的"组透明"：内部多次重叠的地方不会互相透出（层叠 alpha 会）。
    // 代价是一次 tile 级离屏 + 一次合成，只在 alpha < 1 时产生。
    virtual void beginOpacity(float alpha) = 0;
    virtual void endOpacity() = 0;

    // ---- 图层 ----
    // beginLayer 之后的绘制被录进一个独立的子树；渲染器把它光栅化一次后缓存，
    // 之后只要内容哈希没变就只做 blit（滚动、平移、重绘都退化成拷贝）。
    // localRect 是本控件坐标系里的图层范围（通常是 rect()）。
    // 返回 false 表示当前画布不支持图层，调用方照常直接画即可。
    virtual bool beginLayer(int layerId, const Rect& localRect) {
        (void)layerId;
        (void)localRect;
        return false;
    }
    virtual void endLayer() {}

    // 填充 / 描边
    virtual void fillRect(const Rect& r, const Color& c) = 0;
    // 渐变版本：Brush::solid 也行，但纯色请用上面的重载（少一次分支、少一份指令体积）
    virtual void fillRect(const Rect& r, const Brush& b) = 0;
    virtual void fillRoundRect(const Rect& r, int radius, const Color& c) = 0;
    virtual void fillRoundRect(const Rect& r, int radius, const Brush& b) = 0;
    virtual void strokeRect(const Rect& r, const Color& c, int width = 1) = 0;
    virtual void strokeRoundRect(const Rect& r, int radius, const Color& c, int width = 1) = 0;
    // 四角独立圆角（填充/描边）。默认实现走路径：轮廓一致，只是多一条指令。
    virtual void fillRoundRect(const Rect& r, const Corners& corners, const Color& c) {
        if (corners.uniform()) {
            fillRoundRect(r, static_cast<int>(std::lround(corners.tl)), c);
            return;
        }
        PathData path;
        fillRoundRectPath(r, corners, path);
        path.computeBounds(1);
        fillPath(PathRef(new PathData(path)), Point(0, 0), c);
    }
    virtual void fillRoundRect(const Rect& r, const Corners& corners, const Brush& b) {
        if (corners.uniform()) {
            fillRoundRect(r, static_cast<int>(std::lround(corners.tl)), b);
            return;
        }
        // 退化路径：走"渐变填任意路径"的默认实现（代表色单色），形状对、渐变换成中点色。
        // DisplayListCanvas 重写了这个重载（录成一条 FillRoundRect + brush），不受影响。
        PathData path;
        fillRoundRectPath(r, corners, path);
        path.computeBounds(1);
        fillPath(PathRef(new PathData(path)), Point(0, 0), b);
    }
    virtual void strokeRoundRect(const Rect& r, const Corners& corners, const Color& c, int width = 1) {
        if (corners.uniform()) {
            strokeRoundRect(r, static_cast<int>(std::lround(corners.tl)), c, width);
            return;
        }
        PathData path;
        strokeRoundRectPath(r, corners, static_cast<float>(std::max(1, width)) * scaleFactor(), strokeStyle(), path);
        path.computeBounds(1);
        fillPath(PathRef(new PathData(path)), Point(0, 0), c);
    }
    virtual void drawLine(const Point& a, const Point& b, const Color& c, int width = 1) = 0;
    virtual void fillEllipse(const Rect& r, const Color& c) = 0;
    virtual void fillEllipse(const Rect& r, const Brush& b) = 0;
    virtual void strokeEllipse(const Rect& r, const Color& c, int width = 1) = 0;
    virtual void drawPolyline(const Point* pts, int count, const Color& c, int width = 1) = 0;

    // ---- 渐变描边（C6）+ 渐变填任意路径 ----
    //
    // 画刷坐标和 fillRect/fillRoundRect 的 Brush 重载完全同口径（当前画布局部坐标），
    // 录制时按当前变换烘成设备坐标 —— 于是"同一块矩形上的渐变填充和渐变描边"
    // 用的是同一个 t，接缝处颜色天然连着，不需要调用方自己算偏移。
    //
    // 默认实现一律退化成"代表色纯色"（Brush::representativeColor()，即渐变中点色）：
    // 形状、线宽、虚线、圆角全对，只是少一层渐变。**不用 b.color** ——
    // 渐变里那是未赋值的默认值（不透明黑），降级会变成整块涂黑。
    virtual void strokeRect(const Rect& r, const Brush& b, int width = 1) {
        strokeRect(r, b.representativeColor(), width);
    }
    virtual void strokeRoundRect(const Rect& r, int radius, const Brush& b, int width = 1) {
        strokeRoundRect(r, radius, b.representativeColor(), width);
    }
    virtual void strokeRoundRect(const Rect& r, const Corners& corners, const Brush& b, int width = 1) {
        if (corners.uniform()) {
            strokeRoundRect(r, static_cast<int>(std::lround(corners.tl)), b, width);
            return;
        }
        PathData path;
        strokeRoundRectPath(r, corners, static_cast<float>(std::max(1, width)) * scaleFactor(), strokeStyle(), path);
        path.computeBounds(1);
        fillPath(PathRef(new PathData(path)), Point(0, 0), b);
    }
    virtual void strokeEllipse(const Rect& r, const Brush& b, int width = 1) {
        strokeEllipse(r, b.representativeColor(), width);
    }
    virtual void drawLine(const Point& a, const Point& b, const Brush& br, int width = 1) {
        drawLine(a, b, br.representativeColor(), width);
    }
    virtual void drawPolyline(const Point* pts, int count, const Brush& b, int width = 1) {
        for (int i = 1; i < count; ++i) drawLine(pts[i - 1], pts[i], b, width);
    }
    // 任意几何的渐变描边（半宽 = width/2，中心线口径同 SVG/PDF）
    virtual void strokePath(const PathRef& path, const Point& at, const Brush& b, int width) {
        (void)path;
        (void)at;
        (void)b;
        (void)width;
    }
    // 任意几何的渐变填充（非零环绕）。图标多色渐变、PDF 的 sh 着色都走这条。
    // 默认实现退化成代表色单色填充。
    virtual void fillPath(const PathRef& path, const Point& at, const Brush& b) {
        fillPath(path, at, b.representativeColor());
    }

    // ---- 亚像素几何（G3）----
    //
    // 上面那套 Rect/Point 接口的坐标是**整像素索引**，"10 到 60"就是第 10~59 列。
    // 下面这套 RectF/PointF 的坐标是**几何位置的边**，"10.0 到 60.0"同样是第 10~59 列
    // （左边压在第 10 列的外沿），所以整数进整数出与上面的结果一致 —— 这也是判定口径：
    // 四条边都在整像素上时，实现**必须**转调整数重载，输出逐位相同（由
    // tests/raster/subpixel_geom_test.cpp 的 [A] 组钉住）。
    //
    // 亚像素只在这三处真正产生价值，也是它存在的理由：
    //   1. 非整数 DPI（125%/150%/175%）：控件边不再被 lround 拽到整像素，细线不再忽有忽无；
    //   2. PDF/矢量内容：页面坐标天生是浮点的，1:1 录制时不该先丢精度再谈"还原";
    //   3. 动画：0.5px 的位移不再跳成 1px 的台阶。
    //
    // 默认实现一律"抹成覆盖盒再转调整数重载"：不支持的后端不会崩、不会少画，
    // 只是那半个像素被拉齐（宁可钝一点，不可漏一点）。真实现看 caps().subpixel。
    virtual void fillRect(const RectF& r, const Color& c) { fillRect(coveringRect(r), c); }
    virtual void fillRect(const RectF& r, const Brush& b) { fillRect(coveringRect(r), b); }
    virtual void fillRoundRect(const RectF& r, float radius, const Color& c) {
        fillRoundRect(coveringRect(r), static_cast<int>(std::lround(radius)), c);
    }
    virtual void fillRoundRect(const RectF& r, float radius, const Brush& b) {
        fillRoundRect(coveringRect(r), static_cast<int>(std::lround(radius)), b);
    }
    // 四角独立 + 亚像素：uniform 时转上面那个（与整数路径同一口径），否则抹成覆盖盒走路径
    virtual void fillRoundRect(const RectF& r, const Corners& corners, const Color& c) {
        if (corners.uniform()) {
            fillRoundRect(r, corners.tl, c);
            return;
        }
        fillRoundRect(coveringRect(r), corners, c);
    }
    virtual void fillRoundRect(const RectF& r, const Corners& corners, const Brush& b) {
        if (corners.uniform()) {
            fillRoundRect(r, corners.tl, b);
            return;
        }
        fillRoundRect(coveringRect(r), corners, b);
    }
    virtual void strokeRect(const RectF& r, const Color& c, float width = 1.f) {
        strokeRect(coveringRect(r), c, std::max(1, static_cast<int>(std::lround(width))));
    }
    virtual void strokeRoundRect(const RectF& r, float radius, const Color& c, float width = 1.f) {
        strokeRoundRect(coveringRect(r), static_cast<int>(std::lround(radius)), c,
                        std::max(1, static_cast<int>(std::lround(width))));
    }
    virtual void fillEllipse(const RectF& r, const Color& c) { fillEllipse(coveringRect(r), c); }
    virtual void fillEllipse(const RectF& r, const Brush& b) { fillEllipse(coveringRect(r), b); }
    virtual void strokeEllipse(const RectF& r, const Color& c, float width = 1.f) {
        strokeEllipse(coveringRect(r), c, std::max(1, static_cast<int>(std::lround(width))));
    }
    virtual void drawLine(const PointF& a, const PointF& b, const Color& c, float width = 1.f) {
        drawLine(Point(static_cast<int>(std::lround(a.x)), static_cast<int>(std::lround(a.y))),
                 Point(static_cast<int>(std::lround(b.x)), static_cast<int>(std::lround(b.y))), c,
                 std::max(1, static_cast<int>(std::lround(width))));
    }
    // 路径的浮点落点：几何本体已经是浮点（PathData），这里只补上"落点也带小数"。
    // 老接口的 at 是整像素，PDF 那种"每页 CTM 带小数"的场景会被抹掉半像素。
    virtual void fillPath(const PathRef& path, const PointF& at, const Color& c) {
        fillPath(path, Point(static_cast<int>(std::lround(at.x)), static_cast<int>(std::lround(at.y))), c);
    }
    virtual void strokePath(const PathRef& path, const PointF& at, const Color& c, float width) {
        strokePath(path, Point(static_cast<int>(std::lround(at.x)), static_cast<int>(std::lround(at.y))), c,
                   std::max(1, static_cast<int>(std::lround(width))));
    }
    // 浮点落点 + 渐变（C6）：PDF 的着色路径（带小数 CTM）走这条，落点不取整、线宽不取整。
    virtual void fillPath(const PathRef& path, const PointF& at, const Brush& b) {
        fillPath(path, Point(static_cast<int>(std::lround(at.x)), static_cast<int>(std::lround(at.y))), b);
    }
    virtual void strokePath(const PathRef& path, const PointF& at, const Brush& b, float width) {
        strokePath(path, Point(static_cast<int>(std::lround(at.x)), static_cast<int>(std::lround(at.y))), b,
                   std::max(1, static_cast<int>(std::lround(width))));
    }

    // 带落位的描边（S2）：Center 且四角 uniform 时直接转调上面的老接口（快路，逐位不变）；
    // 其它组合走轮廓路径 —— 像素正确，代价是每条指令多构造一次 PathData。
    // 之所以不把 align 塞进快路：StrokeRect 的快速实现是"四条内带"，只有 Inner 语义，
    // 硬塞 align 就得改渲染内核的取整口径，收益抵不上风险（默认路径也会被动到）。
    virtual void strokeRect(const Rect& r, const Color& c, int width, StrokeAlign align) {
        if (align == StrokeAlign::Inner) {
            strokeRect(r, c, width);
            return;
        }
        PathData outline;
        strokeRectOutline(r, static_cast<float>(std::max(1, width)) * scaleFactor(), strokeStyle(), outline, align);
        outline.computeBounds(1);
        fillPath(PathRef(new PathData(outline)), Point(0, 0), c);
    }
    virtual void strokeRoundRect(const Rect& r, int radius, const Color& c, int width, StrokeAlign align) {
        if (align == StrokeAlign::Center) {
            strokeRoundRect(r, radius, c, width);
            return;
        }
        PathData outline;
        strokeRoundRectPath(r, static_cast<float>(dp(radius)), static_cast<float>(std::max(1, width)) * scaleFactor(),
                            strokeStyle(), outline, align);
        outline.computeBounds(1);
        fillPath(PathRef(new PathData(outline)), Point(0, 0), c);
    }
    virtual void strokeRoundRect(const Rect& r, const Corners& corners, const Color& c, int width,
                                 StrokeAlign align) {
        if (align == StrokeAlign::Center) {
            strokeRoundRect(r, corners, c, width);
            return;
        }
        PathData outline;
        strokeRoundRectPath(r, corners, static_cast<float>(std::max(1, width)) * scaleFactor(), strokeStyle(), outline,
                            align);
        outline.computeBounds(1);
        fillPath(PathRef(new PathData(outline)), Point(0, 0), c);
    }
    // ---- 软遮罩（S5）----
    // beginMask 之后、endMask 之前的绘制都乘上遮罩的覆盖率（软边界，逐像素可任意值）：
    //   * 渐变遮罩：覆盖率 = stop 颜色的 alpha（长列表上下边缘淡出、模态层虚化边）
    //   * 图像遮罩：覆盖率 = 图片 alpha 通道（圆形头像、镂空图标、噪声边缘）
    // 与裁剪的分工：裁剪是硬边（0/255），遮罩是软边；两者可叠加（先裁后遮）。
    // 默认实现什么都不做 —— 上层用 caps().mask 判断要不要自己做降级，别靠猜。
    void beginMask(const Mask8& alpha, const Rect& src, const Rect& dst);
    virtual void beginMask(const Rect& dst, const Brush& gradient) {
        (void)dst;
        (void)gradient;
    }
    virtual void beginMask(const ImageRef& alpha, const Rect& src, const Rect& dst) {
        (void)alpha;
        (void)src;
        (void)dst;
    }
    virtual void endMask() {}
    // 阴影：把 rect（圆角 radius）投一层模糊阴影。rect 是"卡片本身"的矩形，
    // 不是阴影的矩形 —— 外扩量由 blur/spread/偏移算出来，绘制范围自动包含它，
    // 调用方不用管"我要往外画多少"（Widget::shadowExtent() 报的就是这个外扩量）。
    // 默认实现空转（不画阴影），不重写的后端不会因此崩。
    virtual void drawShadow(const Rect& rect, int radius, const ShadowSpec& spec) {
        (void)rect;
        (void)radius;
        (void)spec;
    }

    // 背景模糊（磨砂玻璃）：把 rect 覆盖区域内**已经画好的内容**抓出来模糊，再按圆角
    // （corners，或单半径 radius）与 alpha 合成回去。blur 是模糊量（设备像素，<=0 等于不画）。
    //
    // 使用注意（语义，不是限制）：它依赖"下面的内容已经落盘"，所以渲染端遇到它会把帧切成几段
    // 依次光栅化 —— 含它的帧比纯叠加帧贵，且脏区渲染对它不生效。滚动/动画里只该给
    // "位置稳定的浮层"用它，不要每帧给整屏用。
    // 默认实现空转（不画），不重写的后端不会因此崩，也不会画出黑块。
    virtual void drawBackdropBlur(const Rect& rect, float blur, const Corners& corners = Corners(),
                                  float alpha = 1.f) {
        (void)rect;
        (void)blur;
        (void)corners;
        (void)alpha;
    }
    void drawBackdropBlur(const Rect& rect, float blur, float radius, float alpha = 1.f) {
        drawBackdropBlur(rect, blur, Corners(radius), alpha);
    }

    // 任意多边形集合填充（非零环绕）。at 是几何原点的落点（当前局部坐标）。
    // 几何本身是共享的：图标这类"同一形状多处复用"的场景只付一次构造成本。
    virtual void fillPath(const PathRef& path, const Point& at, const Color& c) = 0;
    // 一次性指定填充规则：内部改状态、画、改回来。给"就这一个星形要挖洞"的场合用，
    // 免得调用方自己 save/setFillRule/restore 三行（那三行容易漏 restore）。
    void fillPath(const PathRef& path, const Point& at, const Color& c, FillRule rule) {
        const FillRule prev = fillRule();
        setFillRule(rule);
        fillPath(path, at, c);
        setFillRule(prev);
    }
    void fillPath(const PathRef& path, const Point& at, const Brush& b, FillRule rule) {
        const FillRule prev = fillRule();
        setFillRule(rule);
        fillPath(path, at, b);
        setFillRule(prev);
    }
    // 位图：src 是图片像素矩形（1:1 对应图片像素，不是逻辑像素），dst 是设备像素目标矩形。
    // quality 决定取源像素的方式：
    //   Nearest    最近邻（像素画、单像素线）
    //   Bilinear   双线性，在预乘空间插值（默认，最快，边缘不渗黑）
    //   Box        面积平均，缩小专用（非整数倍也正确，无摩尔纹）
    //   CatmullRom 双三次，放大首选（锐利、无过冲）
    //   Lanczos3   三瓣 Lanczos，最高质量（边缘略 ring）
    // 后三档只对轴对齐目标生效；带旋转/斜切的指令仍按双线性逆映射采样。
    // alpha 是整体不透明度。图片本身已经是预乘格式，这里不再做任何通道换算。
    virtual void drawImage(const ImageRef& img, const Rect& src, const Rect& dst, float alpha = 1.f,
                           ImageQuality quality = ImageQuality::Bilinear) = 0;

    // 兼容旧调用：smooth=true 等价于 Bilinear，false 等价于 Nearest（逐位不变）。
    void drawImage(const ImageRef& img, const Rect& src, const Rect& dst, float alpha, bool smooth) {
        drawImage(img, src, dst, alpha, smooth ? ImageQuality::Bilinear : ImageQuality::Nearest);
    }

    // 九宫格（聊天气泡、按钮皮肤、面板底纹的标准做法）：
    //   insets 是四边**固定宽度**，与 dst 同一坐标系（跟 dst 一样按当前变换缩放成设备像素）；
    //   角块按 insets 的原尺寸画，边块单轴拉伸，中心双轴拉伸 —— 边框粗细不随控件尺寸变化。
    // 默认实现退化成 9 次 drawImage（子类不重写也能正确出图）；
    // DisplayListCanvas 重写成单条指令，接缝与切片只算一遍。
    virtual void drawNinePatch(const ImageRef& img, const Rect& src, const Margins& insets, const Rect& dst,
                              float alpha = 1.f, ImageQuality quality = ImageQuality::Bilinear);

    // 文本
    virtual void setFont(const FontSpec& f) = 0;
    virtual FontSpec font() const = 0;
    virtual void drawText(const Rect& r, const std::string& utf8, const Color& c, int flags) = 0;

    // 任意角度文本：先按 0° 排版，再把整块绕矩形中心转 degrees（顺时针为正，屏幕坐标）。
    // 非 90° 倍数的角度不进字形图集，而是逐字形取轮廓→旋转→填充，所以：
    //   * 每个字形都按原始轮廓重新光栅化，任意角度都是全精度，不会出现位图旋转的锯齿；
    //   * hinting 仍然在字形坐标系里做（笔宽统一到整像素，旋转保持长度），
    //     但"边落在设备整像素上"在斜角下不存在，别指望它；
    //   * 装饰线、彩色位图字形（emoji）不参与旋转，跟 TextRotate90 的取舍一致。
    // 默认实现退回 drawText：不支持旋转的画布不会画错，只是不转。
    virtual void drawTextRotated(const Rect& r, const std::string& utf8, float degrees, const Color& c,
                                 int flags) {
        (void)degrees;
        drawText(r, utf8, c, flags);
    }

    // 富文本（S3b）：一次排版，多个片段共享同一基线；换行既能发生在片段内部，
    // 也能落在片段边界上（前一段排到剩余宽度的尽头，后一段从下一行行首继续）。
    //
    // 支持的 flags：AlignLeft/AlignHCenter/AlignRight、AlignTop/AlignVCenter/AlignBottom、
    // TextWordWrap、TextClip、TextUnderline、TextStrikeOut。
    // 明确不支持（忽略，不画错位的东西）：TextVertical 竖排、TextRotate90 与任意角度旋转、
    // TextJustify 分散对齐、TextEllipsis 省略号 —— 要这些效果就用同字体的单次 drawText。
    //
    // 默认实现退化成"逐片段 drawText + 手工推进 x"：单行且不换行时与真排版等价，多行/
    // 混合字号时基线不会自动对齐。DisplayListCanvas 走真排版并把 caps().richText 置 true。
    virtual void drawRichText(const Rect& r, const std::vector<TextSpan>& spans, int flags);
    // 与 drawRichText 同一套排版；口径与 measureText 一致（含 scaleFactor，maxWidth < 0 不约束）
    virtual Size measureRichText(const std::vector<TextSpan>& spans, int maxWidth = -1, int flags = 0);

    // maxWidth < 0 表示不约束宽度
    virtual Size measureText(const std::string& utf8, int maxWidth = -1, int flags = 0) = 0;
};

// 无画布环境下的文本测量（用于 sizeHint），内部使用共享测量 DC
Size measureTextStandalone(const std::string& utf8, const FontSpec& font, float scale, int maxWidth = -1,
                           int flags = 0);

} // namespace nui

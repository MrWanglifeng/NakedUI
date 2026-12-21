// NakedUI - 样式函数：控件外观的「去身份」版本
//
// 为什么要有这一层
//   控件的 paint(Canvas&) 只能画在「自己身上」——它读 rect()、theme()、isEnabled()、
//   hasFocus()。一旦你想在别的地方复用这套外观（表格单元格、托盘、自绘面板），
//   就只剩两条路：造一个真控件（数量失控），或者把 paint 逻辑抄一遍（两份会漂移）。
//
//   这一层把外观抽成自由函数：只认「矩形 + token + 状态」，不认实例。
//   Button::paint 只是转调它，于是「控件」和「外观」变成两件事：
//     控件 = 身份（几何、事件、焦点、生命周期）
//     外观 = 函数（矩形、颜色、状态）
//
// 四条硬约束
//   1. 函数内部**不得**引用任何 Widget 实例：不许读 theme()、isEnabled()、hasFocus()。
//      状态一律经 VisualState 和显式参数传入 —— 一旦反查实例，脱树调用时拿到的就是假状态。
//   2. 尺寸换算统一走传入 Canvas 的 scaleFactor，与 Widget::dp 同一口径
//      （lround(v * scaleFactor)），保证控件内外像素一致。
//   3. 坐标是 Canvas 当前坐标系。在控件的 paint 里调用时就是控件局部坐标（原点在控件左上）。
//   4. 三个自定义入口一律「可空」：shape 接管底板、decor 追加装饰、内容槽扩图标。
//      不设就与内置外观逐像素一致，设了才生效。
#pragma once

#include "nakedui/graphics/canvas.h"
#include "nakedui/graphics/icon.h"
#include "nakedui/theme/style.h"
#include "visual_paint.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace nui {

// dp 换算：与 Widget::dp 完全一致，供样式函数内部使用
inline int visualDp(const Canvas& c, int v) {
    return static_cast<int>(v * c.scaleFactor() + (v >= 0 ? 0.5f : -0.5f));
}

// 描边宽度专用换算：细线不能因为 DPI 取整而翻倍。
// visualDp 是四舍五入，1dp 在 150% 下会算成 2px —— 表现就是
// "窗口从 2K 拖到 4K 屏，容器边框反而粗了一倍"。
// 线宽改成向下取整并保底 1px：125% / 150% / 175% 一律 1px，200% 才是 2px。
inline int visualStroke(const Canvas& c, int v) {
    if (v <= 0) return 0;
    const int n = static_cast<int>(v * c.scaleFactor());
    return n < 1 ? 1 : n;
}

// 物理像素 px 对应的逻辑圆角值：取换算后最接近 px 的逻辑整数（误差相同时取小，
// 避免内层圆角反超外轮廓）。只用于几何本来按物理像素算出来的部件（如胶囊半径、圆形滑块），
// 常规圆角直接传样式里的逻辑 dp 值即可 —— Canvas 自己会换算一次。
inline int visualLogicalRadiusForPx(int paintPx, float scale, int minLogical = 0) {
    if (paintPx <= 0) return std::max(0, minLogical);
    const float sc = std::max(0.01f, scale);
    const int lo = std::max(static_cast<int>(std::floor(static_cast<float>(paintPx) / sc)), minLogical);
    const int hi = lo + 1;
    const auto rendered = [sc](int logical) {
        const float f = static_cast<float>(logical) * sc;
        return static_cast<int>(f < 0 ? f - 0.5f : f + 0.5f);
    };
    const int errLo = std::abs(rendered(lo) - paintPx);
    const int errHi = std::abs(rendered(hi) - paintPx);
    return errHi < errLo ? hi : lo;
}

// ---------------------------------------------------------------------------
// 统一的表面几何：hover 底色、边框、顶层光晕共用同一套尺寸/圆角算法。
//
//   - outer      边框外轮廓，同时也是顶层光晕的目标矩形；
//   - fill       底色；有边框时四边各内收 borderPx，边框正好比底色每边大 1px；
//   - radius     逻辑 dp 圆角（直接传给 Canvas::fillRoundRect / strokeRoundRect）；
//   - fillRadius 底色圆角（逻辑 dp），由外轮廓物理圆角减去边框物理宽度后反算，
//                保证任意 DPI 下与边框同心；
//   - glowRadius 传给 FocusGlowSpec::radius 的逻辑圆角。FocusGlowSpec::radius 与
//                Canvas 圆角同为逻辑 dp，Window 只换算一次，因此它与 radius 恒等。
// 所有交互表面（hover / 按下 / 激活 / 选中 / 焦点环 / 顶层光晕）都必须经由本函数取几何，
// 不允许各控件自行 dp(radius) 后再交给 Canvas（那会被换算两次）。
// ---------------------------------------------------------------------------
struct SurfaceGeometry {
    Rect outer;
    Rect fill;
    int radius = 0;
    int fillRadius = 0;
    int glowRadius = 0;
    int borderWidth = 0;

    bool hasBorder() const { return borderWidth > 0; }
};

inline int surfaceGlowRadius(int radius, float scale) {
    (void)scale;
    return std::max(0, radius);
}

inline SurfaceGeometry makeSurfaceGeometry(const Rect& bounds, int radius, int borderWidth, bool showBorder,
                                           float scale) {
    SurfaceGeometry g;
    g.outer = bounds;
    g.radius = std::max(0, radius);
    const int bw = (showBorder && borderWidth > 0) ? borderWidth : 0;
    const float sc = std::max(0.01f, scale);
    const int bpx = bw > 0 ? std::max(1, static_cast<int>(static_cast<float>(bw) * sc)) : 0;
    if (bpx > 0 && bounds.w > bpx * 2 && bounds.h > bpx * 2) {
        g.borderWidth = bw;
        g.fill = Rect(bounds.x + bpx, bounds.y + bpx, bounds.w - bpx * 2, bounds.h - bpx * 2);
        const int outerPx = static_cast<int>(static_cast<float>(g.radius) * sc + 0.5f);
        g.fillRadius = visualLogicalRadiusForPx(std::max(0, outerPx - bpx), sc);
    } else {
        g.borderWidth = 0;
        g.fill = bounds;
        g.fillRadius = g.radius;
    }
    g.glowRadius = surfaceGlowRadius(g.radius, sc);
    return g;
}

inline void paintSurfaceFill(Canvas& c, const SurfaceGeometry& g, const Color& color) {
    if (color.a <= 0 || g.fill.isEmpty()) return;
    c.fillRoundRect(g.fill, g.fillRadius, color);
}

inline void paintSurfaceBorder(Canvas& c, const SurfaceGeometry& g, const Color& color) {
    if (!g.hasBorder() || color.a <= 0) return;
    c.strokeRoundRect(g.outer, g.radius, color, std::max(1, visualStroke(c, g.borderWidth)));
}

inline void paintSurfaceBorderEllipse(Canvas& c, const SurfaceGeometry& g, const Color& color) {
    if (!g.hasBorder() || color.a <= 0) return;
    c.strokeEllipse(g.outer, color, std::max(1, visualStroke(c, g.borderWidth)));
}

// 按钮内容：文字 + 可选前置图标 + 排布方式
// alignFlags 为 0 时保持内置行为（整体居中）；给 AlignLeft 则从 padX 开始排
struct ButtonContent {
    std::string text;
    IconId icon = IconId::None;
    int iconPx = 14;   // 图标边长（dp）
    int gap = 6;       // 图标与文字间距（dp）
    int alignFlags = 0;
};

// 按钮。fontPtOverride > 0 时覆盖 style 的字号（对应控件的 setFontSize）
void paintButtonVisual(Canvas& c, const Rect& r, const Theme& t, const ButtonStyle& s,
                       const VisualState& st, const std::string& text, int fontPtOverride = 0);

// 带内容槽的版本（图标 + 文字 + 排布）
void paintButtonVisual(Canvas& c, const Rect& r, const Theme& t, const ButtonStyle& s,
                       const VisualState& st, const ButtonContent& content, int fontPtOverride = 0);

// 文字。alignFlags 用 AlignLeft/AlignHCenter 等位或；wordWrap 打开自动换行
void paintLabelVisual(Canvas& c, const Rect& r, const Theme& t, const LabelStyle& s,
                      const VisualState& st, const std::string& text, int alignFlags,
                      bool wordWrap = false, int fontPtOverride = 0);

// 滑块。value01 是 0..1 的归一化位置；useAccent 时用 accent 替掉 style 的填充色
void paintSliderVisual(Canvas& c, const Rect& r, const Theme& t, const SliderStyle& s,
                       const VisualState& st, float value01, bool useAccent = false,
                       const Color& accent = Color());

// 下拉框（只画按钮部分，不含浮层列表）。hasValue=false 时画 placeholder 色
// arrowFlip：右侧箭头的翻转进度（0 = 朝下，1 = 朝上，中间值用于打开/收起动画）；
// 负值 = 按 open 直接取 0/1，兼容旧的静态调用。
void paintComboVisual(Canvas& c, const Rect& r, const Theme& t, const ComboStyle& s,
                      const VisualState& st, const std::string& text, bool hasValue, bool open,
                      int fontPtOverride = 0, float arrowFlip = -1.f);

// 面板底板。shape 非空时由它接管，否则画圆角矩形
void paintPanelVisual(Canvas& c, const Rect& r, const Theme& t, const PanelStyle& s,
                      const VisualState& st);

// 分组框：底板 + 标题带（Card）/ 描边（Frame）+ 标题文字。
// bandHeight 与 titleRect 由控件按实测行高算好传进来 —— 样式函数不做布局；
// 标题文字在这里画（换 shape 也不该丢掉标题）。
// highlightHeight / highlight01：标题带上的行反馈（hover / 按下），
// 只作用在带内一条、跟着卡片圆角裁；0 = 不画。
// highlightRadius：行反馈自己的圆角（dp）；-1 = 跟卡片圆角走。
// highlightInset：Flat 行反馈左右各内缩的设备像素（PipeUI 的 fillHMargin = pagePad），0 = 铺满整行。
// highlightSpacingAfterDp：该行与下一段之间的间距（dp），Flat 行反馈据此把"到下一段上沿分隔线"的距离
// 与"到本行上沿分隔线"的距离算成相等。
void paintGroupBoxVisual(Canvas& c, const Rect& r, const Theme& t, const GroupBoxStyle& s,
                         const VisualState& st, const std::string& title, GroupBoxLook look,
                         int bandHeight, const Rect& titleRect, bool accentVisible,
                         int highlightHeight = 0, float highlight01 = 0.f, int highlightRadius = -1,
                         int highlightInset = 0, int highlightSpacingAfterDp = 0);

// 勾选框 / 单选框。box 是盒子的矩形（控件里靠左、垂直居中；单元格里由布局给）；
// check01 是勾选过渡 0..1（半选时也用它淡入）；label 为空时只画盒子。
// labelRect 是文字区，由调用方按自己的布局算（传入的矩形为空则不画文字）。
// 两个控件本来各有一份 paintFrame/paintMark，抽到这里之后表格单元格也能直接用，
// 不用再造一个 CheckBox 控件。
void paintCheckVisual(Canvas& c, const Rect& box, const Theme& t, const CheckStyle& s,
                      const VisualState& st, float check01, bool indeterminate, CheckShape shape,
                      const std::string& label, const Rect& labelRect, int fontPtOverride = 0);

// 进度条。trackRect 是轨道矩形（高度即 thickness，由调用方按 Style 算好）；
// progress01 是 0..1 的完成度，indeterminate 时改用滚动条纹、phase01 是条纹相位 0..1。
// label 为空则不画文字，labelRect 由调用方按自己的布局给。
void paintProgressVisual(Canvas& c, const Rect& trackRect, const Theme& t, const ProgressStyle& s,
                         const VisualState& st, float progress01, bool indeterminate, float phase01,
                         const std::string& label, const Rect& labelRect, int fontPtOverride = 0);

// 开关。trackRect 是胶囊轨道的矩形；knob01 是滑块位置（0=关、1=开，tween 中间值直接用）。
void paintSwitchVisual(Canvas& c, const Rect& trackRect, const Theme& t, const SwitchStyle& s,
                       const VisualState& st, float knob01, const std::string& label, const Rect& labelRect,
                       int fontPtOverride = 0);

// 圆角外发光（hover / pressed / focus 的"柔光"）。
// 只在 rect 的圆角轮廓外侧铺柔光，轮廓内一个像素都不叠 ——
// 所以它画在半透明底、渐变底、纯色底上都不会二次染色，也不会在圆角边留下缝。
// strength 是 0..1 的渐入系数（淡入用），color 的 alpha 是满档时的强度。
// 整个库只此一份实现：控件整体走 Widget::paintOwnGlow，自绘子部件
// （日历翻页按钮、页签这类不是独立控件的热区）直接调它，外观不会再各画一套。
void paintSurfaceGlow(Canvas& c, const Rect& rect, int radiusDp, Color color, float strength);
}  // namespace nui
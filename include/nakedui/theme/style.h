// NakedUI - 控件 Style（纯数据）
//
// 每个控件一个 Style，**只有字段、没有逻辑**：可聚合、可拷贝、可按值比较。
// 解析函数 resolve*() 负责"从 token 造出 Style"，控件 paint() 里只允许读字段，
// 不查表、不判断状态组合 —— 这条直接决定每帧成本。
//
// 状态色（normal/hover/pressed）预先全部算进结构体，切换状态只是"取不同字段"，
// 零重算成本。渐进过渡（hover 渐变）交给 anim::tween 动一个 0..1 的系数。
#pragma once

#include "nakedui/graphics/brush.h"
#include "nakedui/core/color.h"
#include "nakedui/anim/easing.h"
#include "theme.h"
#include "nakedui/core/visual_paint.h"

namespace nui {

enum class ButtonVariant { Primary, Secondary, Ghost, Danger };

struct ButtonStyle {
    Color bg = Color(0, 0, 0, 0);
    Color bgHover = Color(0, 0, 0, 0);
    Color bgPressed = Color(0, 0, 0, 0);
    Color fg;
    Color border = Color(0, 0, 0, 0);
    Color focusRing;
    int radius = 6;
    int padX = 14;
    int padY = 6;
    int borderWidth = 1;
    int fontPt = 10;
    bool bold = false;
    int hoverMs = 90;
    Easing hoverEasing = ease::outCubic();

    // ---- 自定义入口（都可空；不设就是内置外观）----
    // brush：hasBrush 为真时用它填充（渐变 / 纯色），替掉 bg 的单色
    Brush brush;
    bool hasBrush = false;
    // shape：接管「背景板」——背景 + 边框 + 焦点环。设了它，库里只负责画内容
    VisualPaint shape;
    // decor：内容画完后追加一次——阴影、角标、发光、进度条都走这里
    VisualPaint decor;

    bool operator==(const ButtonStyle& o) const {
        return bg == o.bg && bgHover == o.bgHover && bgPressed == o.bgPressed && fg == o.fg && border == o.border &&
               focusRing == o.focusRing && radius == o.radius && padX == o.padX && padY == o.padY &&
               borderWidth == o.borderWidth && fontPt == o.fontPt && bold == o.bold && hoverMs == o.hoverMs &&
               hasBrush == o.hasBrush && brush == o.brush && shape == o.shape && decor == o.decor;
    }
    bool operator!=(const ButtonStyle& o) const { return !(*this == o); }
};

struct LabelStyle {
    Color color;
    int fontPt = 10;
    bool bold = false;

    bool operator==(const LabelStyle& o) const {
        return color == o.color && fontPt == o.fontPt && bold == o.bold;
    }
};

struct PanelStyle {
    Color bg = Color(0, 0, 0, 0);
    Color border = Color(0, 0, 0, 0);
    int radius = 8;
    int borderWidth = 1;
    VisualPaint shape;   // 接管整个面板底板（异形面板、图片底、玻璃质感）

    bool operator==(const PanelStyle& o) const {
        return bg == o.bg && border == o.border && radius == o.radius && borderWidth == o.borderWidth &&
               shape == o.shape;
    }
};

struct LineEditStyle {
    Color bg;
    Color border;
    Color borderFocus;
    Color text;
    Color placeholder;
    Color selection;
    Color caret;
    int radius = 6;
    int padX = 10;
    int padY = 5;
    int borderWidth = 1;
    int fontPt = 10;
    int caretBlinkMs = 530;

    bool operator==(const LineEditStyle& o) const {
        return bg == o.bg && border == o.border && borderFocus == o.borderFocus && text == o.text &&
               placeholder == o.placeholder && selection == o.selection && caret == o.caret && radius == o.radius &&
               padX == o.padX && padY == o.padY && borderWidth == o.borderWidth && fontPt == o.fontPt &&
               caretBlinkMs == o.caretBlinkMs;
    }
};

// ---- 解析：token → Style ----

// 滑块：轨道分「未填充 / 已填充」，旋钮是"实心点 + 强调内环"
struct SliderStyle {
    Color track;
    Color filled;
    Color knob;
    Color disabled;
    Color focusRing;
    int trackHeight = 5;
    int knobRadius = 9;
    int ringWidth = 1;
    int knobInset = 3;    // 旋钮内圈收缩量（dp）
    VisualPaint decor;    // 轨道画完后追加（刻度、色带、气泡）

    bool operator==(const SliderStyle& o) const {
        return track == o.track && filled == o.filled && knob == o.knob && disabled == o.disabled &&
               focusRing == o.focusRing && trackHeight == o.trackHeight && knobRadius == o.knobRadius &&
               ringWidth == o.ringWidth && knobInset == o.knobInset && decor == o.decor;
    }
};

// 盒形：勾选框是圆角方框、单选框是正圆。归外观层，不归控件——
// 这样 paintCheckVisual 一个函数就能同时服务两个控件和表格单元格。
enum class CheckShape {
    Box,
    Circle,
};

// 标题栏：窗口级 chrome，高度与按钮悬停色都进 token
// 勾选框 / 单选框共用：两者只有"盒子形状"和互斥语义不同，其余（文字、
// 焦点环、hover 过渡、禁用态）完全一致，所以合成一个 Style。
struct CheckStyle {
    Color text;
    Color textDisabled;
    Color boxBg;
    Color boxBgHover;
    Color boxBorder;
    Color boxBorderHover;
    Color boxBorderChecked;
    Color boxBgChecked;
    Color mark;         // 勾 / 圆点
    Color markDisabled;
    Color focusRing;
    int boxSize = 14;   // 逻辑像素
    int radius = 3;     // 方框圆角（单选框不用）
    int gap = 8;        // 盒子与文字间距
    int fontPt = 10;
    int borderWidth = 1;
    int hoverMs = 90;
    int checkMs = 120;  // 勾出现的过渡时长

    bool operator==(const CheckStyle& o) const {
        return text == o.text && textDisabled == o.textDisabled && boxBg == o.boxBg && boxBgHover == o.boxBgHover &&
               boxBorder == o.boxBorder && boxBorderHover == o.boxBorderHover &&
               boxBorderChecked == o.boxBorderChecked && boxBgChecked == o.boxBgChecked && mark == o.mark &&
               markDisabled == o.markDisabled && focusRing == o.focusRing && boxSize == o.boxSize &&
               radius == o.radius && gap == o.gap && fontPt == o.fontPt && borderWidth == o.borderWidth &&
               hoverMs == o.hoverMs && checkMs == o.checkMs;
    }
    bool operator!=(const CheckStyle& o) const { return !(*this == o); }
};

// 下拉框：按钮部分 + 浮层列表共用一套 token（列表是同一个控件的延伸，
// 分成两个 Style 只会让换主题时容易漏改其中一个）。
struct ComboStyle {
    Color bg;
    Color bgHover;
    Color border;
    Color borderFocus;
    Color text;
    Color textDisabled;
    Color placeholder;
    Color arrow;
    Color focusRing;
    Color popupBg;
    Color popupBorder;
    Color itemHover;
    Color itemText;
    Color itemTextCurrent;
    Color itemTextDisabled;
    int radius = 6;
    int padX = 10;
    int arrowArea = 22;   // 右侧箭头预留宽度
    int rowHeight = 26;
    int borderWidth = 1;
    int fontPt = 10;
    int popupPadY = 4;    // 列表上下内边距
    int hoverMs = 90;
    VisualPaint shape;    // 接管下拉按钮底板
    VisualPaint decor;    // 内容画完后追加

    bool operator==(const ComboStyle& o) const {
        return bg == o.bg && bgHover == o.bgHover && border == o.border && borderFocus == o.borderFocus &&
               text == o.text && textDisabled == o.textDisabled && placeholder == o.placeholder &&
               arrow == o.arrow && focusRing == o.focusRing && popupBg == o.popupBg &&
               popupBorder == o.popupBorder && itemHover == o.itemHover && itemText == o.itemText &&
               itemTextCurrent == o.itemTextCurrent && itemTextDisabled == o.itemTextDisabled &&
               radius == o.radius && padX == o.padX && arrowArea == o.arrowArea && rowHeight == o.rowHeight &&
               borderWidth == o.borderWidth && fontPt == o.fontPt && popupPadY == o.popupPadY &&
               hoverMs == o.hoverMs && shape == o.shape && decor == o.decor;
    }
    bool operator!=(const ComboStyle& o) const { return !(*this == o); }
};

// 工具条见 ToolbarStyle（在 TitleBarStyle 之前）
// 功能区 Ribbon：页签条 + 页面（分组 + 大/小项）。项不建控件，全部一次绘制
// 功能区的三种纵向密度（与 PipeUI 的 RibbonDensity 同语义）：
//   Loose   —— 宽松：组内小项一列三行，页最高；
//   Normal  —— 常规：一列两行（v1.39 的默认档）；
//   Compact —— 紧凑：所有项单行横排，且不画底部组标题，页最矮。
// 密度是整条功能区的属性（不是单个组的）：页高、折叠按钮、弹层锚点共用一套数，
// 才不会出现"这组三行、那组一行"的锯齿。
enum class RibbonDensity {
    Loose,
    Normal,
    Compact,
};

struct RibbonStyle {
    Color barBg;
    Color tabStripBg;
    Color tabText;
    Color tabTextSelected;
    Color tabHoverUnderline;   // 未选中页签的悬停：一条灰线
    Color tabIndicator;        // 选中页签的底部强调线
    Color pageBg;
    Color pageSurface;         // 页底板的纯色填充（由主题派生，不描边）
    Color groupTitle;
    Color divider;             // 组与组之间、页签条与页面之间
    Color btnBgHover;
    Color btnBgPressed;
    Color btnBgChecked;
    Color text;
    Color textDisabled;
    Color icon;
    Color focusRing;
    int tabHeight = 30;
    int tabPadX = 14;
    int pageHeight = 70;       // 页面总高（含组标题那一条）
    int contentHeight = 50;    // 组内项区高度
    int titleHeight = 14;      // 组标题条高度
    int smallRowH = 24;        // 小项一行的高度（两组一列）
    int largeW = 58;           // 大项一列宽
    int groupPadX = 8;
    int itemGap = 2;
    int rowGap = 3;            // 同一列里上下两行按钮之间的距离（PipeUI 口径 3）
    int contentRadius = 8;     // 页底板卡片的圆角（PipeUI theme.borderRadius）
    int contentSideMargin = 10;// 页底板卡片左右离页沿的距离（PipeUI contentSideMargin）
    int iconLarge = 24;
    int iconSmall = 14;
    int iconGap = 6;
    // ---- PipeUI RibbonMetrics 的输入口径（v1.41 起 Ribbon 的几何全部由它们现算）----
    int spacing = 8;           // PipeUI theme.spacing：功能区所有间距的基数
    int controlMedium = 24;    // PipeUI theme.controlHeightMedium：页签高下限
    int controlSmall = 20;     // PipeUI theme.controlHeightSmall：小项行高下限
    int iconMedium = 24;       // PipeUI theme.iconSizeMedium：大图标基准
    int largeTextLines = 2;    // 大项最多几行字（Normal 档压到 1 行）
    int fontPt = 10;
    int titlePt = 9;
    int tabPt = 0;             // 页签字号；0 = 由 fontPt 派生（+2 号）
    int radius = 5;
    int overflowWidth = 22;
    int launcherPx = 12;
    int compactGroupW = 44;    // 组折叠成"组名按钮"时的最小宽（整字竖排）
    int scrollArrowW = 18;     // 滚动档左右翻页箭头的宽
    int popupPad = 8;          // 弹层内边距
    int popupGap = 4;          // 弹层里 chip 之间的间距
    int popupIcon = 16;        // 弹层 chip 的图标边长
    Color popupBg;             // 弹层底板
    Color popupBorder;         // 弹层描边
    Color chipBgHover;         // chip 悬停底片（弹层 / 画廊共用）
    VisualPaint shape;
    VisualPaint decor;

    bool operator==(const RibbonStyle& o) const {
        return barBg == o.barBg && tabStripBg == o.tabStripBg && tabText == o.tabText &&
               tabTextSelected == o.tabTextSelected && tabHoverUnderline == o.tabHoverUnderline &&
               tabIndicator == o.tabIndicator && pageBg == o.pageBg && pageSurface == o.pageSurface && groupTitle == o.groupTitle &&
               divider == o.divider && btnBgHover == o.btnBgHover && btnBgPressed == o.btnBgPressed &&
               btnBgChecked == o.btnBgChecked && text == o.text && textDisabled == o.textDisabled &&
               icon == o.icon && focusRing == o.focusRing && tabHeight == o.tabHeight &&
               tabPadX == o.tabPadX && pageHeight == o.pageHeight && contentHeight == o.contentHeight &&
               titleHeight == o.titleHeight && smallRowH == o.smallRowH && largeW == o.largeW &&
               groupPadX == o.groupPadX && itemGap == o.itemGap && iconLarge == o.iconLarge &&
               iconSmall == o.iconSmall && iconGap == o.iconGap && fontPt == o.fontPt && tabPt == o.tabPt &&
               titlePt == o.titlePt && radius == o.radius && overflowWidth == o.overflowWidth &&
               launcherPx == o.launcherPx && compactGroupW == o.compactGroupW &&
               scrollArrowW == o.scrollArrowW && popupPad == o.popupPad && popupGap == o.popupGap &&
               popupIcon == o.popupIcon && popupBg == o.popupBg && popupBorder == o.popupBorder &&
               chipBgHover == o.chipBgHover && shape == o.shape && decor == o.decor;
    }
    bool operator!=(const RibbonStyle& o) const { return !(*this == o); }
};

// 功能区的几何派生量：**逐条照抄** PipeUI `lib/src/ribbon/RibbonMetrics.hpp`。
// PipeUI 是在逻辑像素里算的，这里按设备像素算（style 里的 dp 值 × scale，字高直接用
// 字体引擎量出来的设备像素），落到屏幕上与 PipeUI 的 dp 结果一致，且 125%/200% 不失真。
struct RibbonMetrics {
    RibbonDensity density = RibbonDensity::Loose;
    int spacing = 8;
    int rows = 3;                 // 3 / 2 / 1
    // 页签条
    int tabHeight = 24;
    int tabBarHeight = 32;
    int tabTextPadX = 9;
    int tabMinWidth = 42;
    int controlSide = 24;         // 折叠箭头 / 翻页按钮的边长
    int tabIcon = 18;             // 页签条右侧按钮（搜索 / 折叠 / QAT）的图标边长
    // 项
    int smallRowHeight = 22;
    int largeIcon = 30;
    int mediumIcon = 23;
    int smallIcon = 16;
    int largeButtonWidth = 62;
    int mediumButtonWidth = 47;
    int largeTextLines = 2;
    int largeTextGap = 3;
    int largeButtonHeight = 70;
    int mediumRowHeight = 35;
    int smallTextPad = 4;         // PipeUI: spacing/2
    int minSmallWidth = 40;
    // 组 / 页
    int groupTitleHeight = 16;
    int groupTopPadding = 3;
    int groupBottomPadding = 2;
    int contentHeight = 70;
    int groupHeight = 91;
    int pageHeight = 95;
    int separatorWidth = 9;
    int pageSidePadding = 4;
    int compactGroupMinWidth = 44;
    int launcherSize = 12;
    int popupPadding = 8;
    int flowGroupPadding = 4;

    int smallCapacity() const { return density == RibbonDensity::Loose ? 3 : (density == RibbonDensity::Normal ? 2 : 1); }
    int mediumCapacity() const { return density == RibbonDensity::Compact ? 1 : 2; }
};

RibbonMetrics resolveRibbonMetrics(const Theme& t, const RibbonStyle& s, RibbonDensity density,
                                   bool showTitles, int fontHeight, int lineSpacing, float scale,
                                   int tabFontHeight = 0);

// 标签页：标签条底板 + 每个标签的三种态（普通 / hover / 选中）。
// 选中态用一条底部指示条而不是整块底色 —— 标签条和页面背景常常是同一个色调，
// 只有那 2dp 的强调线在动，换主题、换密度都不会脏。
struct TabStyle {
    Color barBg;
    Color divider;         // 标签条与页面之间那一根线
    Color tabBgHover;
    Color tabBgPressed;
    Color hoverUnderline;     // 未选中标签的悬停态：只画这一条灰线，不铺整块底色
    Color tabBgSelected = Color(0, 0, 0, 0);  // 默认只靠指示条，不铺底色
    Color text;
    Color textSelected;
    Color textDisabled;
    Color indicator;
    Color focusRing;
    Color closeGlyph;
    Color closeGlyphHover;
    Color closeBgHover;
    int barHeight = 36;
    int padX = 14;           // 标签左右内边距
    int minTabWidth = 44;    // 压缩下限（文字区从这里开始出省略号）
    int iconSize = 14;
    int iconGap = 6;
    int closeRoom = 22;      // 关闭按钮占的宽度（含它自己的留白）
    int closePx = 12;
    int radius = 6;          // hover 底片圆角
    int hoverInset = 4;      // hover 底片上下内缩
    int indicatorHeight = 2;
    int indicatorInset = 6;
    int borderWidth = 1;
    int fontPt = 10;
    VisualPaint shape;       // 接管整条标签条底板（渐变条、图片底）
    VisualPaint decor;       // 标签条画完后追加

    bool operator==(const TabStyle& o) const {
        return barBg == o.barBg && divider == o.divider && tabBgHover == o.tabBgHover &&
               hoverUnderline == o.hoverUnderline &&
               tabBgPressed == o.tabBgPressed && tabBgSelected == o.tabBgSelected && text == o.text &&
               textSelected == o.textSelected && textDisabled == o.textDisabled && indicator == o.indicator &&
               focusRing == o.focusRing && closeGlyph == o.closeGlyph && closeGlyphHover == o.closeGlyphHover &&
               closeBgHover == o.closeBgHover && barHeight == o.barHeight && padX == o.padX &&
               minTabWidth == o.minTabWidth && iconSize == o.iconSize && iconGap == o.iconGap &&
               closeRoom == o.closeRoom && closePx == o.closePx && radius == o.radius &&
               hoverInset == o.hoverInset && indicatorHeight == o.indicatorHeight &&
               indicatorInset == o.indicatorInset && borderWidth == o.borderWidth && fontPt == o.fontPt &&
               shape == o.shape && decor == o.decor;
    }
    bool operator!=(const TabStyle& o) const { return !(*this == o); }
};

// 进度条：一条轨道 + 一段填充。填充段是"已完成的长度"，不确定态时变成滚动的条纹带。
// 与滑块的区别：滑块是**输入**（有旋钮、可拖），进度条是**输出**（无旋钮、不吃鼠标），
// 所以两者的 Style 不合并 —— 旋钮那几个字段对进度条毫无意义。
struct ProgressStyle {
    Color track;             // 未完成段
    Color fill;              // 已完成段
    Color stripe;            // 不确定态的条纹（叠在 track 上）
    Color border;            // 轨道描边（透明即无边框）
    Color text;              // 百分比文字
    Color textDisabled;
    int thickness = 6;       // 轨道高度（dp）
    int radius = 3;          // 圆角；给 0 是方头
    int borderWidth = 1;
    int fontPt = 10;
    int textGap = 8;         // 文字与条之间的间距
    int stripeWidth = 8;     // 条纹宽度（dp，斜向条纹的横向周期里实心那部分）
    int stripeGap = 8;       // 条纹间隔
    int indeterminateMs = 1100;  // 条纹走完一个周期的时长
    VisualPaint decor;       // 条画完后追加（刻度线、分段刻度）

    bool operator==(const ProgressStyle& o) const {
        return track == o.track && fill == o.fill && stripe == o.stripe && border == o.border &&
               text == o.text && textDisabled == o.textDisabled && thickness == o.thickness &&
               radius == o.radius && borderWidth == o.borderWidth && fontPt == o.fontPt &&
               textGap == o.textGap && stripeWidth == o.stripeWidth && stripeGap == o.stripeGap &&
               indeterminateMs == o.indeterminateMs && decor == o.decor;
    }
    bool operator!=(const ProgressStyle& o) const { return !(*this == o); }
};

// 开关：一根胶囊轨道 + 一个滑块。开态靠滑块位置 + 轨道变色两个信号同时表达，
// 不靠"文字变不变"——所以它没有勾选框那种 check01，只有 knob01（滑块位置 0..1）。
struct SwitchStyle {
    Color trackOff;
    Color trackOn;
    Color trackDisabled;
    Color knob;
    Color knobDisabled;
    Color text;
    Color textDisabled;
    Color focusRing;
    int trackWidth = 36;
    int trackHeight = 20;
    int knobInset = 2;       // 滑块与轨道边缘的留白
    int gap = 8;             // 轨道与文字间距
    int fontPt = 10;
    int borderWidth = 1;
    int hoverMs = 90;
    int animMs = 140;        // 滑块滑过去的时长
    VisualPaint decor;

    bool operator==(const SwitchStyle& o) const {
        return trackOff == o.trackOff && trackOn == o.trackOn && trackDisabled == o.trackDisabled &&
               knob == o.knob && knobDisabled == o.knobDisabled && text == o.text &&
               textDisabled == o.textDisabled && focusRing == o.focusRing &&
               trackWidth == o.trackWidth && trackHeight == o.trackHeight && knobInset == o.knobInset &&
               gap == o.gap && fontPt == o.fontPt && borderWidth == o.borderWidth &&
               hoverMs == o.hoverMs && animMs == o.animMs && decor == o.decor;
    }
    bool operator!=(const SwitchStyle& o) const { return !(*this == o); }
};

// 工具条：一条底板 + 一串"图标/文字按钮"。按钮不建控件，只按矩形画 + 命中；
// 与 TabStyle 是同一套取舍（外观归样式、身份归控件），所以这里是纯 token。
struct ToolbarStyle {
    Color bg;
    Color border;        // 底板描边（透明 = 不描边，浮在卡片上时用）
    Color divider;       // 分隔条那条竖线
    Color bgHover;
    Color bgPressed;
    Color bgChecked;     // 选中（toggle 按下）时铺的底
    Color fg;
    Color fgChecked;
    Color fgDisabled;
    Color focusRing;
    int height = 30;     // 单项高度（水平工具条时 = 整条高度减 2dp 内边距）
    int padX = 4;        // 首尾留白
    int gap = 2;         // 项与项之间的缝
    int btnPadX = 8;     // 按钮内左右留白
    int radius = 6;
    int iconSize = 16;
    int iconGap = 6;
    int fontSize = 10;
    int borderWidth = 1;
    int overflowWidth = 22;   // 末尾"更多"按钮的宽度
    int textUnderExtra = 14;  // TextUnderIcon 时多出来的高度（图标 + 文字两行）
    VisualPaint shape;        // 接管整条底板
    VisualPaint decor;        // 底板画完后追加

    bool operator==(const ToolbarStyle& o) const {
        return bg == o.bg && border == o.border && divider == o.divider && bgHover == o.bgHover &&
               bgPressed == o.bgPressed && bgChecked == o.bgChecked && fg == o.fg &&
               fgChecked == o.fgChecked && fgDisabled == o.fgDisabled && focusRing == o.focusRing &&
               height == o.height && padX == o.padX && gap == o.gap && btnPadX == o.btnPadX &&
               radius == o.radius && iconSize == o.iconSize && iconGap == o.iconGap &&
               fontSize == o.fontSize && borderWidth == o.borderWidth &&
               overflowWidth == o.overflowWidth && textUnderExtra == o.textUnderExtra && shape == o.shape &&
               decor == o.decor;
    }
    bool operator!=(const ToolbarStyle& o) const { return !(*this == o); }
};

struct TitleBarStyle {


    Color background;
    Color border;
    Color title;
    Color buttonHover;
    Color buttonPressed;
    Color closeHover;
    Color closePressed;
    Color buttonGlyph;
    Color buttonGlyphActive;
    int height = 34;
    int fontPt = 10;

    bool operator==(const TitleBarStyle& o) const {
        return background == o.background && border == o.border && title == o.title &&
               buttonHover == o.buttonHover && buttonPressed == o.buttonPressed && closeHover == o.closeHover &&
               closePressed == o.closePressed && buttonGlyph == o.buttonGlyph &&
               buttonGlyphActive == o.buttonGlyphActive && height == o.height && fontPt == o.fontPt;
    }
};

// 菜单：一行的高度、内边距、悬停底色、箭头色
struct MenuStyle {
    Color background;
    Color border;
    Color separator;
    Color itemHover;
    Color text;
    Color textDisabled;
    Color arrow;
    Color check;
    int radius = 6;
    int borderWidth = 1;
    int rowHeight = 30;
    int padX = 12;
    int arrowRoom = 22;
    int fontPt = 10;

    bool operator==(const MenuStyle& o) const {
        return background == o.background && border == o.border && separator == o.separator && itemHover == o.itemHover &&
               text == o.text && textDisabled == o.textDisabled && arrow == o.arrow && check == o.check &&
               radius == o.radius && borderWidth == o.borderWidth && rowHeight == o.rowHeight && padX == o.padX &&
               arrowRoom == o.arrowRoom && fontPt == o.fontPt;
    }
};

// 分组框的两种外观。共用一套 token，只换底板/标题区的取色与排布：
//   Frame —— 只有一圈描边，标题在框内左上，底板透明（能叠在任意背景上）
//   Card  —— 卡片：底板 + 顶部标题带 + 左侧强调条 + 外框（原 CardGroupBox 的样子）
enum class GroupBoxLook { Frame, Card };

// 分组框：标题条 + 内容区。标题带高度不在这里 —— 它取决于字体行高，
// 由控件按实测行高算出来（样式只给上下留白）。
struct GroupBoxStyle {
    Color background = Color(0, 0, 0, 0);      // 卡片底；Frame 下透明
    Color bandBackground = Color(0, 0, 0, 0);  // 顶部标题带；仅 Card 用
    Color border;
    Color title;
    Color accent;         // 左侧强调条；仅 Card 用
    int radius = 8;
    int borderWidth = 1;
    int contentPad = 10;  // 内容区四周留白（dp）
    int titlePadX = 12;   // 标题左右留白（dp）
    int bandPadY = 7;     // 标题带上下留白（dp）
    int accentWidth = 3;  // 强调条宽度（dp）
    int accentGap = 6;    // 强调条与标题文字之间（dp）
    int titleGap = 6;     // Frame：标题与内容之间（dp）
    int fontPt = 10;
    bool titleBold = true;
    // 接管整块底板（异形卡片、图片底）。设了它，内置底板整段跳过，标题照画。
    VisualPaint shape;

    bool operator==(const GroupBoxStyle& o) const {
        return background == o.background && bandBackground == o.bandBackground && border == o.border &&
               title == o.title && accent == o.accent && radius == o.radius && borderWidth == o.borderWidth &&
               contentPad == o.contentPad && titlePadX == o.titlePadX && bandPadY == o.bandPadY &&
               accentWidth == o.accentWidth && accentGap == o.accentGap && titleGap == o.titleGap &&
               fontPt == o.fontPt && titleBold == o.titleBold && shape == o.shape;
    }
    bool operator!=(const GroupBoxStyle& o) const { return !(*this == o); }
};

// 清单底板（ContentPanel）：树/列表/表格的圆角容器。底板色与卡片同色，
// 靠描边勾出"井"，子控件按同一圆角裁掉四角。
struct ContentPanelStyle {
    Color background;
    Color border;
    int radius = 8;
    int borderWidth = 1;
    int padding = 4;      // 内容留白（dp）：让子控件的直角落在圆角里面
    VisualPaint shape;    // 接管整块底板

    bool operator==(const ContentPanelStyle& o) const {
        return background == o.background && border == o.border && radius == o.radius &&
               borderWidth == o.borderWidth && padding == o.padding && shape == o.shape;
    }
    bool operator!=(const ContentPanelStyle& o) const { return !(*this == o); }
};

// 分段控件（SegmentedControl）：一条轨道 + N 个等分段落，选中段落是一块滑块。
// 段不建子控件 —— 一段就是一次绘制 + 一个矩形命中（与 TabWidget / Toolbar 同一套取舍）。
struct SegmentedStyle {
    Color track;          // 轨道底
    Color trackDisabled;  // 禁用轨道
    Color trackBorder;    // 轨道描边（透明 = 不描边）
    Color thumb;          // 选中段滑块
    Color thumbBorder;    // 滑块描边（透明 = 不描边）
    Color bgHover;        // 未选中段悬停
    Color bgPressed;      // 未选中段按下
    Color text;           // 未选中文字
    Color textHover;      // 未选中段悬停文字
    Color textSelected;   // 选中文字
    Color textDisabled;
    Color focusRing;
    int height = 28;      // 整条高度（dp）
    int padding = 2;      // 轨道内边距：滑块与轨道边缘的留白
    int radius = 7;       // 轨道圆角
    int thumbRadius = 5;  // 滑块圆角
    int padX = 10;        // 段内左右留白
    int fontPt = 10;
    int borderWidth = 1;
    VisualPaint decor;    // 滑块画完后追加

    bool operator==(const SegmentedStyle& o) const {
        return track == o.track && trackDisabled == o.trackDisabled && trackBorder == o.trackBorder &&
               thumb == o.thumb &&
               thumbBorder == o.thumbBorder && bgHover == o.bgHover && bgPressed == o.bgPressed &&
               text == o.text && textHover == o.textHover && textSelected == o.textSelected &&
               textDisabled == o.textDisabled &&
               focusRing == o.focusRing && height == o.height && padding == o.padding &&
               radius == o.radius && thumbRadius == o.thumbRadius && padX == o.padX &&
               fontPt == o.fontPt && borderWidth == o.borderWidth && decor == o.decor;
    }
    bool operator!=(const SegmentedStyle& o) const { return !(*this == o); }
};

// 面包屑：一段文字（可点）+ 段间 V 形箭头。宽度不够时从左边折进"…"。
struct BreadcrumbStyle {
    Color text;
    Color textHover;
    Color textCurrent;    // 最后一段（当前目录）常驻加重
    Color textDisabled;
    Color bgHover;        // 段悬停底
    Color bgPressed;
    Color separator;      // 箭头
    Color focusRing;
    int height = 26;      // 整条高度
    int padX = 6;         // 段内左右留白
    int gap = 2;          // 段与箭头之间
    int fontSize = 9;
    int iconSize = 12;    // 箭头尺寸
    int radius = 4;       // 段悬停底圆角
    int overflowWidth = 22;  // "…" 段宽度

    bool operator==(const BreadcrumbStyle& o) const {
        return text == o.text && textHover == o.textHover && textCurrent == o.textCurrent &&
               textDisabled == o.textDisabled && bgHover == o.bgHover && bgPressed == o.bgPressed &&
               separator == o.separator && focusRing == o.focusRing && height == o.height &&
               padX == o.padX && gap == o.gap && fontSize == o.fontSize && iconSize == o.iconSize &&
               radius == o.radius && overflowWidth == o.overflowWidth;
    }
    bool operator!=(const BreadcrumbStyle& o) const { return !(*this == o); }
};

// 状态条：底部一条底板 + 左边一个临时消息槽 + 右侧常驻槽位。
struct StatusBarStyle {
    Color background;
    Color border;      // 顶边那条线（透明 = 无线）
    Color text;
    Color textDisabled;
    int height = 26;
    int padX = 10;
    int gap = 10;
    int fontPt = 9;
    int borderWidth = 1;
    VisualPaint shape;

    bool operator==(const StatusBarStyle& o) const {
        return background == o.background && border == o.border && text == o.text &&
               textDisabled == o.textDisabled && height == o.height && padX == o.padX && gap == o.gap &&
               fontPt == o.fontPt && borderWidth == o.borderWidth && shape == o.shape;
    }
    bool operator!=(const StatusBarStyle& o) const { return !(*this == o); }
};

ButtonStyle resolveButton(const Theme& t, ButtonVariant v);
LabelStyle resolveLabel(const Theme& t, bool bold = false, bool muted = false);
ContentPanelStyle resolveContentPanel(const Theme& t);
SegmentedStyle resolveSegmented(const Theme& t);
BreadcrumbStyle resolveBreadcrumb(const Theme& t);
StatusBarStyle resolveStatusBar(const Theme& t);
PanelStyle resolvePanel(const Theme& t);
GroupBoxStyle resolveGroupBox(const Theme& t, GroupBoxLook look = GroupBoxLook::Frame);
LineEditStyle resolveLineEdit(const Theme& t);
SliderStyle resolveSlider(const Theme& t);
TitleBarStyle resolveTitleBar(const Theme& t);
MenuStyle resolveMenu(const Theme& t);
CheckStyle resolveCheck(const Theme& t);
ComboStyle resolveCombo(const Theme& t);
TabStyle resolveTab(const Theme& t);
ToolbarStyle resolveToolbar(const Theme& t);
RibbonStyle resolveRibbon(const Theme& t, RibbonDensity density = RibbonDensity::Normal);
ProgressStyle resolveProgress(const Theme& t);
SwitchStyle resolveSwitch(const Theme& t);

inline ButtonVariant variantOf(bool primary) { return primary ? ButtonVariant::Primary : ButtonVariant::Secondary; }

} // namespace nui

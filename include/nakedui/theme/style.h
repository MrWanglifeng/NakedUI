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

// ---- 一段动效：时长 + 曲线，合成一个字段 ----
//
// 以前每个 Style 把它拆成两个字段（`int hoverMs` + `Easing hoverEasing`），调用处要
// 分别取、分别记，换曲线得改 N 个地方。合起来之后：
//   * Style 里声明一个 Motion，时长与曲线不可能漏配；
//   * 换手感只改主题的 fastMotion()/normalMotion()/slowMotion() 三处，全库一起变；
//   * 宿主想给单个控件换手感，`s.hover = Motion{200, ease::inOutCubic()}` 一处搞定。
struct Motion {
    int ms = 0;
    Easing ease = ease::outCubic();

    bool operator==(const Motion& o) const { return ms == o.ms && ease == o.ease; }
    bool operator!=(const Motion& o) const { return !(*this == o); }
};

// 便捷构造：只给时长时用主题里最常见的标准曲线
inline Motion motion(int ms, Easing e = ease::outCubic()) { return Motion{ms, e}; }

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
    Motion hover{90, ease::outCubic()};  // 悬停淡入（时长 + 曲线）
    Motion press{60, ease::outCubic()};  // 按下/回弹过渡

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
               borderWidth == o.borderWidth && fontPt == o.fontPt && bold == o.bold && hover == o.hover &&
               press == o.press && hasBrush == o.hasBrush && brush == o.brush && shape == o.shape && decor == o.decor;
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
    Motion focus{150, ease::outCubic()};   // 焦点边框过渡
    // 纯文本编辑器的行号栏（LineEdit 不用这两项，输入框这一族共用结构，就不再多造一种 Style）
    Color gutterBg;
    Color gutterText;

    bool operator==(const LineEditStyle& o) const {
        return bg == o.bg && border == o.border && borderFocus == o.borderFocus && text == o.text &&
               placeholder == o.placeholder && selection == o.selection && caret == o.caret && radius == o.radius &&
               padX == o.padX && padY == o.padY && borderWidth == o.borderWidth && fontPt == o.fontPt &&
               caretBlinkMs == o.caretBlinkMs && focus == o.focus && gutterBg == o.gutterBg && gutterText == o.gutterText;
    }
};

// ---- 解析：token → Style ----

// 滑块：轨道分「未填充 / 已填充」，旋钮是"实心点 + 强调内环"
struct SliderStyle {
    Color track;
    Color filled;
    Color knob;
    Color knobHover;      // 悬停时滑块外圈颜色（默认向 accent 轻混一档）
    Color disabled;
    Color focusRing;
    int trackHeight = 5;
    int knobRadius = 9;
    int ringWidth = 1;
    int knobInset = 3;    // 旋钮内圈收缩量（dp）
    Motion hover{90, ease::outCubic()};   // 滑块 hover 变色
    Motion press{90, ease::outCubic()};   // 拖动/按下时滑块放大过渡
    VisualPaint decor;    // 轨道画完后追加（刻度、色带、气泡）

    bool operator==(const SliderStyle& o) const {
        return track == o.track && filled == o.filled && knob == o.knob && knobHover == o.knobHover &&
               disabled == o.disabled &&
               focusRing == o.focusRing && trackHeight == o.trackHeight && knobRadius == o.knobRadius &&
               ringWidth == o.ringWidth && knobInset == o.knobInset && hover == o.hover && press == o.press &&
               decor == o.decor;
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
    int boxSize = 18;   // 逻辑像素（默认尺寸稍大，视觉上与文字行高和 PipeUI 图标尺度更匹配）
    int radius = 3;     // 方框圆角（单选框不用）
    int gap = 8;        // 盒子与文字间距
    int fontPt = 10;
    int borderWidth = 1;
    Motion hover{90, ease::outCubic()};
    Motion press{70, ease::outCubic()};  // 按下/松开光晕过渡
    Motion check{120, ease::outCubic()};  // 勾出现的过渡

    bool operator==(const CheckStyle& o) const {
        return text == o.text && textDisabled == o.textDisabled && boxBg == o.boxBg && boxBgHover == o.boxBgHover &&
               boxBorder == o.boxBorder && boxBorderHover == o.boxBorderHover &&
               boxBorderChecked == o.boxBorderChecked && boxBgChecked == o.boxBgChecked && mark == o.mark &&
               markDisabled == o.markDisabled && focusRing == o.focusRing && boxSize == o.boxSize &&
               radius == o.radius && gap == o.gap && fontPt == o.fontPt && borderWidth == o.borderWidth &&
               hover == o.hover && press == o.press && check == o.check;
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
    Motion hover{90, ease::outCubic()};
    Motion focus{150, ease::outCubic()};          // 焦点边框/外圈光晕过渡
    Motion arrowFlip{160, ease::outCubic()};      // 下拉箭头翻转
    Motion itemHoverMotion{90, ease::outCubic()}; // 列表项 hover 渐变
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
               hover == o.hover && focus == o.focus && arrowFlip == o.arrowFlip && itemHoverMotion == o.itemHoverMotion &&
               shape == o.shape && decor == o.decor;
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
    // 快速访问栏（QAT）方按钮与图标的逻辑边长。口径照 PipeUI RibbonQuickAccessBar
    // 的 _buttonSize{26} / _iconExtent{18}：图标占按钮的 0.69，而不是从 controlMedium
    // 再折 3/5（那样只有 14.4，视觉上永远是"图标缩在中间一圈空"）。
    int quickAccessButton = 26;
    int quickAccessIcon = 18;
    int compactGroupW = 44;    // 组折叠成"组名按钮"时的最小宽（整字竖排）
    int scrollArrowW = 18;     // 滚动档左右翻页箭头的宽
    int popupPad = 8;          // 弹层内边距
    int popupGap = 4;          // 弹层里 chip 之间的间距
    int popupIcon = 16;        // 弹层 chip 的图标边长
    Color popupBg;             // 弹层底板
    Color popupBorder;         // 弹层描边
    Color chipBgHover;         // chip 悬停底片（弹层 / 画廊共用）
    // ---- 半透明取色：从绘制期 withAlpha 收敛成字段 ----
    // 这些颜色原本散在 ribbon.cpp 各绘制分支里（withAlpha(某色, 200) 之类），
    // 换肤时改不动、也无法整体调档。现在一律由 resolveRibbon 现算，绘制只读字段。
    Color groupIconIdle;       // 折叠组图标未激活：icon @200
    Color chevronHot;          // 折叠组下拉箭头 悬停：groupTitle @217
    Color chevronIdle;         // 折叠组下拉箭头 常态：groupTitle @166
    Color titleUnderline;      // 组名下的细线：groupTitle @110
    Color galleryEdge;         // 画廊面板描边：divider 全透明时退化为 groupTitle @40
    Color galleryDivider;      // 画廊 面板/导轨 分隔线：galleryEdge 提亮（alpha×1.8、下限 115）
    Color railAccent;          // 画廊导轨 hover/press 取色基：tabIndicator，为空时退 text
    Color railCellHover;       // 导轨格子悬停：railAccent @41
    Color railCellPressed;     // 导轨格子按下：railAccent @82
    Color splitSeparator;      // SplitButton 悬停分隔线：groupTitle @46
    Color splitSeparatorDisabled;   // 同上，禁用态：textDisabled @46
    Color scrollArrowHot;      // 滚动档左右箭头 悬停：groupTitle @230
    Color scrollArrowIdle;     // 滚动档左右箭头 常态：groupTitle @158
    // 翻页按钮的 hover / 按下底色：主题色（accent）半透明。常态**不铺底**，鼠标进来才
    // 渐显成一块"看得出的按钮" —— 只靠 chevron 提亮，反馈太弱（用户反馈"交互反馈比较差"）。
    Color scrollArrowBgHover;  // accent @150
    Color scrollArrowBgPressed;// accent @225
    // 翻页器（只剩 chevron，不铺常态挡片）的两档透明度：常态很淡，hover / 按下按
    // 悬停进度派生到 hot 档，乘在箭头颜色上。
    float scrollArrowIdleOpacity = 0.4f;
    float scrollArrowHotOpacity = 1.f;
    Color tabCloseIdle;        // 页签关闭 × 常态：tabText @200
    Color placeholder;         // 弹层输入框占位字：text @110
    Color searchIcon;          // 页签条搜索图标：text @185
    // ---- 动效：Ribbon 内交互/翻页统一从这里取 ----
    Motion hover{90, ease::outCubic()};                 // 按钮、QAT、关闭叉等 hover 渐变
    Motion tabHover{140, ease::outCubic()};             // 页签 hover 下划线展开
    Motion tabIndicatorMotion{200, ease::inOutCubic()};       // 选中页签底部指示条滑动
    Motion pageScroll{180, ease::outCubic()};           // 功能区横向翻页
    Motion galleryPage{180, ease::outCubic()};          // 画廊首屏翻页
    Motion popup{140, ease::outCubic()};                // 组折叠/溢出面板展开
    // 外观钩子（L5：对象与外观分离）。留空即走库内默认绘制，像素完全不变。
    //   shape —— 接管 ribbon 项的**底板**（常态 / hover / 按下 / 选中 的填充、描边、焦点环）。
    //            VisualState 里：enabled / hovered / pressed / checkT（=选中）。
    //            SplitButton 的箭头区高亮仍由库画（分两块命中区的裁剪只有库知道）。
    //   decor —— 图标与文字画完之后追加一层（选中强调条、角标、描边）。
    //   pageShape —— 接管"页底板"那张卡片（PipeUI 的 ribbon 页面圆角卡片）。
    //                主题想换"描边卡片 / 渐变 / 毛玻璃"就在这里画，库不再铺 pageSurface。
    VisualPaint shape;
    VisualPaint decor;
    VisualPaint pageShape;
    // 面板级钩子：一整个命令组的那块矩形（含底部组标题条）。
    //   groupShape —— 接管组面板底板（底色、描边、圆角、分组卡片、渐变都行）。
    //                 VisualState：enabled / hovered（组名按钮悬停）/ checked（折叠面板正展开）。
    //   groupDecor —— 整组的项都画完之后追加一层（组角标、右侧渐隐、组级高亮）。
    VisualPaint groupShape;
    VisualPaint groupDecor;
    //   popupShape —— 接管折叠组展开后那张弹层的底板（popupBg + popupBorder）。
    VisualPaint popupShape;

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
               quickAccessButton == o.quickAccessButton && quickAccessIcon == o.quickAccessIcon &&
               scrollArrowW == o.scrollArrowW && popupPad == o.popupPad && popupGap == o.popupGap &&
               popupIcon == o.popupIcon && popupBg == o.popupBg && popupBorder == o.popupBorder &&
               chipBgHover == o.chipBgHover && groupIconIdle == o.groupIconIdle &&
               chevronHot == o.chevronHot && chevronIdle == o.chevronIdle &&
               titleUnderline == o.titleUnderline && galleryEdge == o.galleryEdge &&
               galleryDivider == o.galleryDivider && railAccent == o.railAccent &&
               railCellHover == o.railCellHover && railCellPressed == o.railCellPressed &&
               splitSeparator == o.splitSeparator &&
               splitSeparatorDisabled == o.splitSeparatorDisabled &&
               scrollArrowHot == o.scrollArrowHot && scrollArrowIdle == o.scrollArrowIdle &&
               scrollArrowBgHover == o.scrollArrowBgHover && scrollArrowBgPressed == o.scrollArrowBgPressed &&
               scrollArrowIdleOpacity == o.scrollArrowIdleOpacity &&
               scrollArrowHotOpacity == o.scrollArrowHotOpacity &&
               tabCloseIdle == o.tabCloseIdle && placeholder == o.placeholder &&
               searchIcon == o.searchIcon && hover == o.hover && tabHover == o.tabHover &&
               tabIndicatorMotion == o.tabIndicatorMotion && pageScroll == o.pageScroll &&
               galleryPage == o.galleryPage && popup == o.popup &&
               shape == o.shape && decor == o.decor &&
               pageShape == o.pageShape && groupShape == o.groupShape && groupDecor == o.groupDecor &&
               popupShape == o.popupShape;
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

// ---------------------------------------------------------------------------
// 命令按钮（CommandButton）
//
// 命令组 / 侧栏 / 工具条共用的命令单元。为什么要有它：命令组里必须是**真控件**
// ——各自有 hover 过渡、焦点、键盘、可单独换皮、能被无障碍看到；在组的 paint 里
// 画一排假按钮做不到这些，也没法单独定制外观。
//
// 三档不做成三套硬编码外观：几何是 `large/medium/small` 三份 `CommandButtonMetrics`，
// 换档只换一份数；**配色只有一套字段**，三档共用。宿主（CommandGroup）按可用空间选档，
// 这就是「组按 Ribbon 三档自动适配」的落点。
enum class CommandButtonSize { Large, Medium, Small };

// 一档的几何，**全部是设备像素**（调用方负责按 DPI 换算好再塞进来，
// 与 RibbonMetrics 同口径，避免控件内部再乘一次缩放出错）。
struct CommandButtonMetrics {
    int iconPx = 24;             // 图标边长
    int gap = 4;                 // 图标与文字之间
    int padX = 8;                // 左右内边距
    int padY = 4;                // 上下内边距
    int minWidth = 47;           // 自由宽度的下限（内容再窄也不小于它）
    int height = 35;             // 行高；0 = 只按内容算
    int fontPt = 10;
    bool iconAboveText = false;  // Large：图标在上、文字在下；中/小档图标在左

    bool operator==(const CommandButtonMetrics& o) const {
        return iconPx == o.iconPx && gap == o.gap && padX == o.padX && padY == o.padY &&
               minWidth == o.minWidth && height == o.height && fontPt == o.fontPt &&
               iconAboveText == o.iconAboveText;
    }
    bool operator!=(const CommandButtonMetrics& o) const { return !(*this == o); }
};

struct CommandButtonStyle {
    Color bg = Color(0, 0, 0, 0);
    Color bgHover = Color(0, 0, 0, 0);
    Color bgPressed = Color(0, 0, 0, 0);
    Color bgChecked = Color(0, 0, 0, 0);      // 选中（互斥组里的当前项）
    Color bgDisabled = Color(0, 0, 0, 0);
    Color border = Color(0, 0, 0, 0);
    Color fg;
    Color fgHover;
    Color fgChecked;
    Color fgDisabled;
    Color icon;
    Color iconHover;
    Color iconChecked;
    Color iconDisabled;
    Color focusRing;
    int radius = 5;
    int borderWidth = 1;
    Motion hover{90, ease::outCubic()};
    Motion press{60, ease::outCubic()};

    // 三档几何（L2「分档外观」落在这一层，换档不改任何绘制代码）
    CommandButtonMetrics large;
    CommandButtonMetrics medium;
    CommandButtonMetrics small;

    // ---- 自定义入口（语义同 ButtonStyle）----
    Brush brush;
    bool hasBrush = false;
    VisualPaint shape;   // 接管底板：背景 + 边框 + 焦点环，设了库里只画内容
    VisualPaint decor;   // 内容之后追加一次

    const CommandButtonMetrics& metricsFor(CommandButtonSize sz) const {
        return sz == CommandButtonSize::Large ? large : (sz == CommandButtonSize::Medium ? medium : small);
    }
    CommandButtonMetrics& metricsFor(CommandButtonSize sz) {
        return sz == CommandButtonSize::Large ? large : (sz == CommandButtonSize::Medium ? medium : small);
    }

    bool operator==(const CommandButtonStyle& o) const {
        return bg == o.bg && bgHover == o.bgHover && bgPressed == o.bgPressed && bgChecked == o.bgChecked &&
               bgDisabled == o.bgDisabled && border == o.border && fg == o.fg && fgHover == o.fgHover &&
               fgChecked == o.fgChecked && fgDisabled == o.fgDisabled && icon == o.icon &&
               iconHover == o.iconHover && iconChecked == o.iconChecked && iconDisabled == o.iconDisabled &&
               focusRing == o.focusRing && radius == o.radius && borderWidth == o.borderWidth &&
               hover == o.hover && press == o.press && large == o.large && medium == o.medium && small == o.small &&
               hasBrush == o.hasBrush && brush == o.brush && shape == o.shape && decor == o.decor;
    }
    bool operator!=(const CommandButtonStyle& o) const { return !(*this == o); }
};

// 命令组自身的外观：**默认是透明的**（PipeUI 的组不画底板），只提供
// 选中底、悬停底、分割线、溢出箭头这几样"组级"的可调色。
struct CommandGroupStyle {
    Color pill;                    // 当前项底（PipeUI：主色 22% 压在中性底上）
    Color itemHover;               // 未选中悬停
    Color itemPressed;             // 未选中按下
    Color separator;               // 分类分割线
    Color arrow;                   // 溢出一端的箭头
    Color arrowDisabled;           // 滚到头那一端
    Color arrowHover;              // 箭头悬停（原硬编码 theme().textPrimary，换肤改不动）
    Color arrowBgHover;            // 箭头底片（已停用：默认绘制不再铺底片，字段仅为兼容保留）
    Color arrowBgPressed;          // 箭头上底片（同上，兼容保留）
    int radius = 5;
    int spacing = 6;
    int separatorInset = 6;        // 分割线两端内缩
    int separatorWidth = 1;        // 分割线粗细（横排是竖线，竖排是横线）
    int arrowIconPx = 14;
    int arrowExtent = 0;           // 箭头区沿轴宽/高；0 = 自动（按图标算）
    int arrowRadius = 4;           // 箭头底片圆角（底片已不绘制，字段仅为兼容保留）
    // 溢出箭头透明度两档：翻页器不铺底片，只把这两档乘在**箭头颜色**上。
    // 常态压得很淡（只有一个 chevron 浮在内容边上，不该抢注意力），hover / 按下按
    // 悬停进度派生到 hot 档 —— 落差要大，才看得出来"这一块能翻"。
    float arrowIdleOpacity = 0.4f;
    float arrowHotOpacity = 1.f;
    Motion hover{90, Easing{}};    // 箭头悬停/底片渐显（和 CommandButton.hover 同口径）
    Motion scroll{160, Easing{}};  // 翻页滑动：ms = 0 时直接落位（不滑）
    Motion pillMotion{220, ease::inOutCubic()};  // 选中滑块在按钮间滑动
    VisualPaint shape;             // 组底板（默认不画）
    VisualPaint decor;

    bool operator==(const CommandGroupStyle& o) const {
        return pill == o.pill && itemHover == o.itemHover && itemPressed == o.itemPressed &&
               separator == o.separator && arrow == o.arrow && arrowDisabled == o.arrowDisabled &&
               arrowHover == o.arrowHover && arrowBgHover == o.arrowBgHover &&
               arrowBgPressed == o.arrowBgPressed && separatorWidth == o.separatorWidth &&
               arrowExtent == o.arrowExtent && arrowRadius == o.arrowRadius && hover == o.hover && scroll == o.scroll &&
               arrowIdleOpacity == o.arrowIdleOpacity && arrowHotOpacity == o.arrowHotOpacity &&
               pillMotion == o.pillMotion &&
               radius == o.radius && spacing == o.spacing && separatorInset == o.separatorInset &&
               arrowIconPx == o.arrowIconPx && shape == o.shape && decor == o.decor;
    }
    bool operator!=(const CommandGroupStyle& o) const { return !(*this == o); }
};

// ribbon 非空时三档几何直接取功能区度量 —— 命令组与同页按钮同一份口径，不自己凑数。
CommandButtonStyle resolveCommandButton(const Theme& t, float scale, const RibbonMetrics* ribbon = nullptr);
CommandGroupStyle resolveCommandGroup(const Theme& t, float scale);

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
    Motion hover{140, ease::outCubic()};        // hover 下划线展开
    Motion indicatorMotion{200, ease::inOutCubic()};  // 选中指示条滑动
    Motion close{90, ease::outCubic()};         // 关闭按钮 hover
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
               hover == o.hover && indicatorMotion == o.indicatorMotion && close == o.close &&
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
    Motion value{180, ease::outCubic()};  // 确定进度数值变化过渡
    VisualPaint decor;       // 条画完后追加（刻度线、分段刻度）

    bool operator==(const ProgressStyle& o) const {
        return track == o.track && fill == o.fill && stripe == o.stripe && border == o.border &&
               text == o.text && textDisabled == o.textDisabled && thickness == o.thickness &&
               radius == o.radius && borderWidth == o.borderWidth && fontPt == o.fontPt &&
               textGap == o.textGap && stripeWidth == o.stripeWidth && stripeGap == o.stripeGap &&
               indeterminateMs == o.indeterminateMs && value == o.value && decor == o.decor;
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
    Motion hover{90, ease::outCubic()};
    Motion press{70, ease::outCubic()};      // 按下/松开光晕过渡
    Motion knobMove{140, ease::outCubic()};  // 滑块滑过去的动效（knob 是颜色，别混）
    VisualPaint decor;

    bool operator==(const SwitchStyle& o) const {
        return trackOff == o.trackOff && trackOn == o.trackOn && trackDisabled == o.trackDisabled &&
               knob == o.knob && knobDisabled == o.knobDisabled && text == o.text &&
               textDisabled == o.textDisabled && focusRing == o.focusRing &&
               trackWidth == o.trackWidth && trackHeight == o.trackHeight && knobInset == o.knobInset &&
               gap == o.gap && fontPt == o.fontPt && borderWidth == o.borderWidth &&
               hover == o.hover && press == o.press && knobMove == o.knobMove && decor == o.decor;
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
    int radius = 6;      // 按钮底片圆角
    // 底板（"面板"）描边圆角，和按钮分开给：面板常要直角、按钮要圆角。
    // < 0 → 跟随 radius（老行为；默认值不动，免得改到别的宿主的像素）
    int panelRadius = -1;
    int iconSize = 16;
    int iconGap = 6;
    int fontSize = 10;
    int borderWidth = 1;
    int overflowWidth = 22;   // 末尾"更多"按钮的宽度
    int textUnderExtra = 14;  // TextUnderIcon 时多出来的高度（图标 + 文字两行）
    Motion hover{90, ease::outCubic()};
    Motion press{60, ease::outCubic()};
    VisualPaint shape;        // 接管整条底板
    VisualPaint decor;        // 底板画完后追加

    bool operator==(const ToolbarStyle& o) const {
        return bg == o.bg && border == o.border && divider == o.divider && bgHover == o.bgHover &&
               bgPressed == o.bgPressed && bgChecked == o.bgChecked && fg == o.fg &&
               fgChecked == o.fgChecked && fgDisabled == o.fgDisabled && focusRing == o.focusRing &&
               height == o.height && padX == o.padX && gap == o.gap && btnPadX == o.btnPadX &&
               radius == o.radius && panelRadius == o.panelRadius && iconSize == o.iconSize &&
               iconGap == o.iconGap &&
               fontSize == o.fontSize && borderWidth == o.borderWidth &&
               overflowWidth == o.overflowWidth && textUnderExtra == o.textUnderExtra &&
               hover == o.hover && press == o.press && shape == o.shape &&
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
    Motion hover{90, ease::outCubic()};
    Motion press{60, ease::outCubic()};

    bool operator==(const TitleBarStyle& o) const {
        return background == o.background && border == o.border && title == o.title &&
               buttonHover == o.buttonHover && buttonPressed == o.buttonPressed && closeHover == o.closeHover &&
               closePressed == o.closePressed && buttonGlyph == o.buttonGlyph &&
               buttonGlyphActive == o.buttonGlyphActive && height == o.height && fontPt == o.fontPt &&
               hover == o.hover && press == o.press;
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
    Motion hover{90, ease::outCubic()};  // 菜单项 hover 渐变

    bool operator==(const MenuStyle& o) const {
        return background == o.background && border == o.border && separator == o.separator && itemHover == o.itemHover &&
               text == o.text && textDisabled == o.textDisabled && arrow == o.arrow && check == o.check &&
               radius == o.radius && borderWidth == o.borderWidth && rowHeight == o.rowHeight && padX == o.padX &&
               arrowRoom == o.arrowRoom && fontPt == o.fontPt && hover == o.hover;
    }
};

// 分组框的两种外观。共用一套 token，只换底板/标题区的取色与排布：
//   Frame —— 只有一圈描边，标题在框内左上，底板透明（能叠在任意背景上）
//   Card  —— 卡片：底板 + 顶部标题带 + 左侧强调条 + 外框（原 CardGroupBox 的样子）
//   Flat  —— 平铺行：没有底板/描边/强调条，只有一行标题（字号加粗、行高固定），
//            内容和标题同属一张更大的底板上。PipeUI 手风琴的段标题就是这个形状：
//            一列段共用一块底板，靠通长分割线分层，而不是每个段各自一张卡。
enum class GroupBoxLook { Frame, Card, Flat };

// 分组框：标题条 + 内容区。标题带高度不在这里 —— 它取决于字体行高，
// 由控件按实测行高算出来（样式只给上下留白）。
struct GroupBoxStyle {
    Color background = Color(0, 0, 0, 0);      // 卡片底；Frame 下透明
    Color bandBackground = Color(0, 0, 0, 0);  // 顶部标题带；仅 Card 用
    Color border;
    Color title;          // 常态标题 / 段图标色
    Color titleHover = Color(0, 0, 0, 0);    // Flat 行 hover 时标题 / 图标提亮色；透明 = 不提亮
    Color headerHover = Color(0, 0, 0, 0);   // Flat 行 hover 填充（实色，按 hover01 淡入）；透明 = 走旧混色
    Color headerPressed = Color(0, 0, 0, 0); // Flat 行按下填充；透明 = 同 hover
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
    Motion hover{90, ease::outCubic()};           // 标题 hover 渐变
    Motion expand{210, ease::outCubic()};         // 展开
    Motion collapse{140, ease::inQuad()};         // 收起
    Motion chevron{180, ease::outCubic()};        // 箭头旋转
    // 接管整块底板（异形卡片、图片底）。设了它，内置底板整段跳过，标题照画。
    VisualPaint shape;

    bool operator==(const GroupBoxStyle& o) const {
        return background == o.background && bandBackground == o.bandBackground && border == o.border &&
               title == o.title && titleHover == o.titleHover && headerHover == o.headerHover &&
               headerPressed == o.headerPressed &&
               accent == o.accent && radius == o.radius && borderWidth == o.borderWidth &&
               contentPad == o.contentPad && titlePadX == o.titlePadX && bandPadY == o.bandPadY &&
               accentWidth == o.accentWidth && accentGap == o.accentGap && titleGap == o.titleGap &&
               fontPt == o.fontPt && titleBold == o.titleBold && hover == o.hover &&
               expand == o.expand && collapse == o.collapse && chevron == o.chevron && shape == o.shape;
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
    int gap = 6;          // 相邻段/按钮之间的间距（dp）
    int radius = 7;       // 轨道圆角
    int thumbRadius = 5;  // 滑块圆角
    int padX = 10;        // 段内左右留白
    int fontPt = 10;
    int borderWidth = 1;
    Motion hover{90, ease::outCubic()};          // 未选中段 hover 渐变
    Motion thumbMotion{220, ease::inOutCubic()};       // 滑块滑动
    VisualPaint decor;    // 滑块画完后追加

    bool operator==(const SegmentedStyle& o) const {
        return track == o.track && trackDisabled == o.trackDisabled && trackBorder == o.trackBorder &&
               thumb == o.thumb &&
               thumbBorder == o.thumbBorder && bgHover == o.bgHover && bgPressed == o.bgPressed &&
               text == o.text && textHover == o.textHover && textSelected == o.textSelected &&
               textDisabled == o.textDisabled &&
               focusRing == o.focusRing && height == o.height && padding == o.padding && gap == o.gap &&
               radius == o.radius && thumbRadius == o.thumbRadius && padX == o.padX &&
               fontPt == o.fontPt && borderWidth == o.borderWidth && hover == o.hover && thumbMotion == o.thumbMotion &&
               decor == o.decor;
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
    Motion hover{90, ease::outCubic()};

    bool operator==(const BreadcrumbStyle& o) const {
        return text == o.text && textHover == o.textHover && textCurrent == o.textCurrent &&
               textDisabled == o.textDisabled && bgHover == o.bgHover && bgPressed == o.bgPressed &&
               separator == o.separator && focusRing == o.focusRing && height == o.height &&
               padX == o.padX && gap == o.gap && fontSize == o.fontSize && iconSize == o.iconSize &&
               radius == o.radius && overflowWidth == o.overflowWidth && hover == o.hover;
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
    int gap = 4;       // 状态栏槽位间距：按钮统一紧凑排布，4dp
    int fontPt = 9;
    int borderWidth = 1;
    // 图标簇（H 版 StatusBarButton）：方块边长 / 图标边长 / 四边留白，全 dp。
    // 收紧前这三项是宿主自己算的（28 见方 + 16 图标 + 上下各 3），
    // 每个簇写一遍，还容易把 dp 乘两次。放这里之后 addIconCluster() 直接用。
    int buttonSide = 28;
    int buttonIcon = 16;
    VisualPaint shape;

    bool operator==(const StatusBarStyle& o) const {
        return background == o.background && border == o.border && text == o.text &&
               textDisabled == o.textDisabled && height == o.height && padX == o.padX && gap == o.gap &&
               fontPt == o.fontPt && borderWidth == o.borderWidth && buttonSide == o.buttonSide &&
               buttonIcon == o.buttonIcon && shape == o.shape;
    }
    bool operator!=(const StatusBarStyle& o) const { return !(*this == o); }
};

// 侧栏（Sidebar）：外框 + 窄条 + 标题带 + 关闭键 + 抓手的全部颜色，
// 外加收起动效。原来这十几处取色与 mixColor(border, accent, .12) 全写在 paint 里，
// 换肤只能改 token、改不了"侧栏比工作区亮多少"。
struct SidebarStyle {
    Color frameBg;            // 内容区底
    Color stripBg;            // 窄条底（页面按钮压在上面）
    Color divider;            // 窄条内侧分隔线 + 标题带下沿（原 mix(border, accent, .12)）
    Color headerBg;
    Color titleText;
    Color titleTextDisabled;
    Color closeHoverBg;
    Color closeGlyph;
    Color closeGlyphHover;
    Color gripDot;            // 抓手三颗点（静止）
    Color gripDotHover;       // 抓手三颗点（悬停/拖动）
    Color gripTrack;          // 抓手胶囊填充（默认透明，与文件对话框分割器一致只描边）
    Color gripActive;         // 拖动中的抓手胶囊填充
    Color gripLine;           // 分割细线 + 胶囊描边（静止）
    Color gripLineHover;      // 分割细线 + 胶囊描边（悬停/拖动）
    Color frameBorder;
    int dividerWidth = 1;     // 逻辑像素
    int closeRadius = 4;
    int headerPadX = 10;      // 标题左右内边距
    int closeGap = 6;         // 标题与关闭键之间的距离
    int gripDotSize = 3;
    int gripDotGap = 5;
    int gripTrackWidth = 7;   // 胶囊宽度（逻辑像素）
    int gripTrackPadY = 6;    // 胶囊上下外扩（逻辑像素）
    int gripRadius = 3;
    // 收起 / 展开（时长与曲线都进主题口径）
    Motion collapse{240, ease::outCubic()};
    Motion hover{90, ease::outCubic()};       // 按钮/关闭键/抓手 hover 渐变
    VisualPaint shape;        // 接管整个侧栏底板
    VisualPaint decor;        // 画完后追加

    bool operator==(const SidebarStyle& o) const {
        return frameBg == o.frameBg && stripBg == o.stripBg && divider == o.divider &&
               headerBg == o.headerBg && titleText == o.titleText &&
               titleTextDisabled == o.titleTextDisabled && closeHoverBg == o.closeHoverBg &&
               closeGlyph == o.closeGlyph && closeGlyphHover == o.closeGlyphHover &&
               gripDot == o.gripDot && gripDotHover == o.gripDotHover && gripTrack == o.gripTrack &&
               gripActive == o.gripActive && gripLine == o.gripLine && gripLineHover == o.gripLineHover &&
               frameBorder == o.frameBorder &&
               dividerWidth == o.dividerWidth && closeRadius == o.closeRadius &&
               headerPadX == o.headerPadX && closeGap == o.closeGap &&
               gripDotSize == o.gripDotSize && gripDotGap == o.gripDotGap &&
               gripTrackWidth == o.gripTrackWidth && gripTrackPadY == o.gripTrackPadY &&
               gripRadius == o.gripRadius &&
               collapse == o.collapse && hover == o.hover && shape == o.shape && decor == o.decor;
    }
    bool operator!=(const SidebarStyle& o) const { return !(*this == o); }
};

// 列筛选面板：底板 + 值列表 + 「仅筛选此项」浮出按钮 + 滚动条 + 空态文案。
// 里面的勾选框和按钮本来就复用 CheckStyle / ButtonStyle，这里只补面板自己的部分。
struct FilterPanelStyle {
    Color bg;
    Color border;
    int borderWidth = 1;
    int radius = -1;          // < 0 → 用 theme.radius
    Color text;               // 值文字
    Color textMuted;          // 空态、计数
    Color rowHover;
    int rowHoverRadius = 3;
    Color accent;             // 「仅筛选此项」按钮底
    Color accentText;         // 该按钮文字（悬停实态）
    Color barTrack;           // 列表滚动条轨道
    Color barThumb;
    Color barThumbActive;
    int barWidth = 4;
    Motion hover{90, ease::outCubic()};  // 筛选行 hover 渐变
    VisualPaint shape;
    VisualPaint decor;

    bool operator==(const FilterPanelStyle& o) const {
        return bg == o.bg && border == o.border && borderWidth == o.borderWidth && radius == o.radius &&
               text == o.text && textMuted == o.textMuted && rowHover == o.rowHover &&
               rowHoverRadius == o.rowHoverRadius && accent == o.accent && accentText == o.accentText &&
               barTrack == o.barTrack && barThumb == o.barThumb && barThumbActive == o.barThumbActive &&
               barWidth == o.barWidth && hover == o.hover && shape == o.shape && decor == o.decor;
    }
    bool operator!=(const FilterPanelStyle& o) const { return !(*this == o); }
};

// 滚动条：轨道 + 滑块，含"浮层/预留"两种摆放的显形透明度与动效。
// 以前这些 alpha（90/150/150/215/120/35/95）和 130ms 全写死在 paint 里，
// 换肤只能改颜色、改不了"轨道多淡、滑块多亮、显形多快"。
struct ScrollBarStyle {
    Color track;
    Color thumb;
    Color thumbHover;
    // 轨道不透明度（0..255）：静止 / 悬停或拖动
    int trackAlphaIdle = 90;
    int trackAlphaActive = 150;
    // 滑块不透明度：浮层模式（静止/悬停）、预留模式的基准 + 悬停增益
    int thumbAlphaOverlayIdle = 150;
    int thumbAlphaOverlayActive = 215;
    int thumbAlphaBase = 120;
    int thumbAlphaIdleGain = 35;
    int thumbAlphaHoverGain = 95;
    // 显形动画：一条 Motion 就是全部（以前是 revealMs + easing 两行）
    Motion reveal{130, ease::outCubic()};
    Motion hover{90, ease::outCubic()};   // 悬停加粗/变色过渡
    // 滑块最短长度（逻辑像素）：太短就抓不住了
    int minThumb = 26;

    bool operator==(const ScrollBarStyle& o) const {
        return track == o.track && thumb == o.thumb && thumbHover == o.thumbHover &&
               trackAlphaIdle == o.trackAlphaIdle && trackAlphaActive == o.trackAlphaActive &&
               thumbAlphaOverlayIdle == o.thumbAlphaOverlayIdle &&
               thumbAlphaOverlayActive == o.thumbAlphaOverlayActive &&
               thumbAlphaBase == o.thumbAlphaBase && thumbAlphaIdleGain == o.thumbAlphaIdleGain &&
               thumbAlphaHoverGain == o.thumbAlphaHoverGain && reveal == o.reveal && hover == o.hover &&
               minThumb == o.minThumb;
    }
    bool operator!=(const ScrollBarStyle& o) const { return !(*this == o); }
};

// 数字输入框：外框 + 右侧箭头列。以前箭头列宽 18/边距 2/箭头 3×2 全写死，
// 换肤想改"箭头列多宽、箭头多大"只能改库。
struct SpinBoxStyle {
    Color bg;
    Color bgDisabled;
    Color border;
    Color borderFocus;
    Color separator;
    Color arrow;
    Color arrowHover;
    Color arrowDisabled;
    Color buttonHover;
    Color buttonPressed;
    // 几何（逻辑像素）
    int radiusLog = -1;     // -1 = 用主题 radiusSmall
    int arrowColW = 18;
    int arrowColPad = 2;
    int arrowPadY = 2;
    int arrowW = 3;
    int arrowH = 2;
    int heightLog = -1;     // -1 = 用主题 controlHeight
    int minWidth = 44;
    Motion hover{90, ease::outCubic()};   // 上下按钮 hover
    Motion press{60, ease::outCubic()};   // 上下按钮按下
    Motion focus{150, ease::outCubic()};  // 焦点边框过渡
    VisualPaint shape;      // 接管整框（背景+边框+焦点环）
    VisualPaint decor;      // 画完箭头后追加

    bool operator==(const SpinBoxStyle& o) const {
        return bg == o.bg && bgDisabled == o.bgDisabled && border == o.border &&
               borderFocus == o.borderFocus && separator == o.separator && arrow == o.arrow &&
               arrowHover == o.arrowHover && arrowDisabled == o.arrowDisabled &&
               buttonHover == o.buttonHover && buttonPressed == o.buttonPressed &&
               radiusLog == o.radiusLog && arrowColW == o.arrowColW &&
               arrowColPad == o.arrowColPad && arrowPadY == o.arrowPadY && arrowW == o.arrowW &&
               arrowH == o.arrowH && heightLog == o.heightLog && minWidth == o.minWidth &&
               hover == o.hover && press == o.press && focus == o.focus &&
               shape == o.shape && decor == o.decor;
    }
    bool operator!=(const SpinBoxStyle& o) const { return !(*this == o); }
};

// 滚动视图：视口底板 + 可选边缘装饰。
// 两条滚动条本身的外观走 ScrollBarStyle（ScrollView 把它透传给 ScrollBar），
// 所以这里只有"视口背景"这一层——以前是写死的 theme().surface。
struct ScrollViewStyle {
    Color background;
    VisualPaint shape;   // 接管整个滚动区底板
    VisualPaint decor;   // 内容画完后叠加（边缘渐变遮罩 / 内阴影）

    bool operator==(const ScrollViewStyle& o) const {
        return background == o.background && shape == o.shape && decor == o.decor;
    }
    bool operator!=(const ScrollViewStyle& o) const { return !(*this == o); }
};

// 分隔器：拖动条的底色 + 三颗抓握点。
// 以前 handleBg 只有"画/不画"一个开关，画出来永远是 surfaceAlt/controlHover，
// 点的尺寸和间距（3dp 点 / 6dp 间距）也是写死的。
struct SplitterStyle {
    Color handleIdle;
    Color handleHover;
    Color gripIdle;
    Color gripHover;
    int handleLogical = 6;   // 拖动条厚度（逻辑像素）
    int dotSize = 3;
    int dotGap = 6;
    int dotCount = 3;        // 抓握点个数（1..5，奇数更好看）
    bool showGrip = true;
    // 抓握胶囊 + 拉线：三点外面包一颗实心胶囊，一条细线贯穿把手、从胶囊两端接入。
    // 胶囊边框用"外圈填边框色 + 内圈填底色"两次实心圆角填充画出（不走描边路径）。
    // 默认全透明：普通窗体不画胶囊；透明（Acrylic）窗体由 Splitter::paint 补一层底色。
    // 注意 Color 默认构造是 a=255 的不透明黑，这两个字段必须显式给 0 alpha，否则会画出一颗黑胶囊。
    Color gripCapFill = Color(0, 0, 0, 0);       // 胶囊底色；透明 = 不画胶囊
    Color gripCapBorder = Color(0, 0, 0, 0);     // 胶囊边框色；透明 = 无边框
    int gripCapPadX = 0;     // 胶囊相对三点包围盒的外扩（逻辑像素）
    int gripCapPadY = 0;
    int gripRailLogical = 0; // 贯穿把手的拉线宽度（逻辑像素，0 = 不画）
    Motion hover{90, ease::outCubic()};
    VisualPaint shape;       // 接管拖动条（背景+抓握点一起画）
    VisualPaint decor;

    bool operator==(const SplitterStyle& o) const {
        return handleIdle == o.handleIdle && handleHover == o.handleHover &&
               gripIdle == o.gripIdle && gripHover == o.gripHover &&
               handleLogical == o.handleLogical && dotSize == o.dotSize && dotGap == o.dotGap &&
               dotCount == o.dotCount && showGrip == o.showGrip && hover == o.hover && shape == o.shape &&
               decor == o.decor && gripCapFill == o.gripCapFill && gripCapBorder == o.gripCapBorder &&
               gripCapPadX == o.gripCapPadX && gripCapPadY == o.gripCapPadY &&
               gripRailLogical == o.gripRailLogical;
    }
    bool operator!=(const SplitterStyle& o) const { return !(*this == o); }
};

// 树 / 表格：表头、行背景（选中·悬停·当前·斑马）、网格线、树列折线、拖放与框选提示。
// 以前这些从 theme() 顺手取色，其中"当前行"和"斑马行"还在绘制期做 Color::lerp 硬混色，
// 主题改不动、也没法解释"为什么这两行是这种偏色"。
// 视图族公共段（ItemView）：TreeView 与 TableView 长得像的地方都收在这里。
//
// 两层关系（按用户口径"各自的样式优先，合并的样式备用"）：
//   1. 控件自己的 setStyle(TreeViewStyle/TableViewStyle) —— 最优先，整份接管；
//   2. ItemViewStyle —— 族级备用：窗口级 Window::setItemViewStyle() 或单实例
//      setItemViewStyle() 设过才生效，只覆盖下面这些公共字段，其余仍是各自的默认。
// 名字不同但语义相同的字段在这里对齐：headerBorderStrong/headerBottomLine → headerBottomLine，
// headerBorder/headerDivider → headerDivider，rowAltBg/rowAlt → rowAlt。
struct ItemViewStyle {
    // 表头
    Color headerBg;
    Color headerBottomLine;   // 表头下沿主线
    Color headerDivider;      // 列分隔线
    Color headerText;
    Color sortArrow;
    // 行
    Color rowBg;
    Color rowAlt;
    Color rowHover;
    Color rowSelected;
    Color rowCurrent;         // 键盘当前行（表格没有这个字段，会忽略）
    Color gridLine;
    // 文字
    Color text;
    Color textDisabled;
    Motion hover{90, ease::outCubic()};        // 行 hover 渐变
    Motion selection{140, ease::outCubic()};   // 选中态过渡
    Motion sort{140, ease::outCubic()};        // 排序箭头过渡
    VisualPaint headerShape;
    VisualPaint rowShape;
    VisualPaint decor;

    bool operator==(const ItemViewStyle& o) const {
        return headerBg == o.headerBg && headerBottomLine == o.headerBottomLine &&
               headerDivider == o.headerDivider && headerText == o.headerText &&
               sortArrow == o.sortArrow && rowBg == o.rowBg && rowAlt == o.rowAlt &&
               rowHover == o.rowHover && rowSelected == o.rowSelected &&
               rowCurrent == o.rowCurrent && gridLine == o.gridLine && text == o.text &&
               textDisabled == o.textDisabled && hover == o.hover && selection == o.selection &&
               sort == o.sort && headerShape == o.headerShape &&
               rowShape == o.rowShape && decor == o.decor;
    }
    bool operator!=(const ItemViewStyle& o) const { return !(*this == o); }
};

// 族级默认（只覆盖公共字段，取值偏中性；两个控件各自的 resolve* 仍负责独有字段）
ItemViewStyle resolveItemView(const Theme& t);

struct TreeViewStyle {
    // 表头
    Color headerBg;
    Color headerPressedBg;
    Color headerText;
    Color headerBorder;        // 列之间的竖线
    Color headerBorderStrong;  // 表头下沿那条主线
    Color sortArrow;
    // 行
    Color rowBg;
    Color rowAltBg;
    Color rowHover;
    Color rowSelected;
    Color rowCurrent;          // 键盘当前行（未选中）
    Color gridLine;
    // 文字
    Color text;
    Color textDisabled;
    // 首列树：折叠箭头 + 层级折线
    Color chevron;
    Color chevronSelected;
    Color treeLine;
    // 拖放与框选
    Color dropBg;
    Color dropBorder;
    Color dropLine;
    Color rubberBg;
    Color rubberBorder;
    Motion hover{90, ease::outCubic()};
    Motion expand{180, ease::outCubic()};      // 节点展开/箭头旋转
    Motion drop{120, ease::outCubic()};        // 拖放提示过渡
    VisualPaint headerShape;   // 接管表头底板
    VisualPaint rowShape;      // 接管单行底板（选中/悬停状态已填进 VisualState）
    VisualPaint decor;         // 整表画完追加

    bool operator==(const TreeViewStyle& o) const {
        return headerBg == o.headerBg && headerPressedBg == o.headerPressedBg &&
               headerText == o.headerText && headerBorder == o.headerBorder &&
               headerBorderStrong == o.headerBorderStrong && sortArrow == o.sortArrow &&
               rowBg == o.rowBg && rowAltBg == o.rowAltBg && rowHover == o.rowHover &&
               rowSelected == o.rowSelected && rowCurrent == o.rowCurrent && gridLine == o.gridLine &&
               text == o.text && textDisabled == o.textDisabled && chevron == o.chevron &&
               chevronSelected == o.chevronSelected && treeLine == o.treeLine && dropBg == o.dropBg &&
               dropBorder == o.dropBorder && dropLine == o.dropLine && rubberBg == o.rubberBg &&
               rubberBorder == o.rubberBorder && hover == o.hover && expand == o.expand && drop == o.drop &&
               headerShape == o.headerShape &&
               rowShape == o.rowShape && decor == o.decor;
    }
    bool operator!=(const TreeViewStyle& o) const { return !(*this == o); }
};

// 数据表：表头（含排序箭头与筛选漏斗）、行/格底、网格线、格内部件兜底色。
// 格里的按钮/勾选框仍走 Button/Check 自己的外观函数——这里只管表格这层"容器观感"。
struct TableViewStyle {
    // 表头
    Color headerBg;
    Color headerText;
    Color headerBottomLine;    // 表头下沿主线
    Color headerDivider;       // 列分隔线（表头里那段）
    Color sortArrow;
    Color filterIcon;
    Color filterIconHot;
    Color filterIconActive;
    Color filterGlyph;         // 漏斗内部反白
    Color filterBgHover;
    // 行与格
    Color rowSelected;
    Color rowAlt;
    Color rowHover;            // 只染鼠标所在的那一格
    Color cellSelected;
    Color gridLine;
    // 文字
    Color text;
    Color textDisabled;
    // 格内部件兜底（模型没指定前景时）
    Color dot;
    Color badge;
    Color badgeDisabled;
    Color badgeText;
    Motion hover{90, ease::outCubic()};
    Motion sort{140, ease::outCubic()};
    Motion selection{140, ease::outCubic()};
    VisualPaint headerShape;   // 接管表头底板
    VisualPaint rowShape;      // 接管单行底板
    VisualPaint decor;         // 整表画完追加

    bool operator==(const TableViewStyle& o) const {
        return headerBg == o.headerBg && headerText == o.headerText &&
               headerBottomLine == o.headerBottomLine && headerDivider == o.headerDivider &&
               sortArrow == o.sortArrow && filterIcon == o.filterIcon && filterIconHot == o.filterIconHot &&
               filterIconActive == o.filterIconActive && filterGlyph == o.filterGlyph &&
               filterBgHover == o.filterBgHover && rowSelected == o.rowSelected && rowAlt == o.rowAlt &&
               rowHover == o.rowHover && cellSelected == o.cellSelected && gridLine == o.gridLine &&
               text == o.text && textDisabled == o.textDisabled && dot == o.dot && badge == o.badge &&
               badgeDisabled == o.badgeDisabled && badgeText == o.badgeText &&
               hover == o.hover && sort == o.sort && selection == o.selection &&
               headerShape == o.headerShape && rowShape == o.rowShape && decor == o.decor;
    }
    bool operator!=(const TableViewStyle& o) const { return !(*this == o); }
};

// 停靠体系：一套 Style 管住 DockArea 框架、标题带页签、标题带按钮、拖动插入线、
// 落点预览五格、自动隐藏滑轨与浮出面板、容器空白提示、浮动窗口标题条。
// 拆成五个 Style 会让"换一套皮肤"变成改五处，所以按"用户看到的是一块停靠区"来组织。
struct DockStyle {
    // 停靠区动效：自动隐藏滑出（原来写死 140ms 线性）
    Motion flyout{140, Easing{}};
    Motion hover{90, ease::outCubic()};
    Motion tab{200, ease::inOutCubic()};
    Motion drop{140, ease::outCubic()};
    // 区域框架（DockArea 底板）
    Color frameBg;
    Color frameBorder;
    int frameRadius = 5;       // 设备像素（与原先的 kFrameRadius 同口径，不是 dp）
    int frameBorderWidth = 1;
    // 标题带
    Color titleBg;
    Color titleDivider;        // 页签之间的竖线
    Color titleBottomLine;     // 标题带下沿
    Color tabHover;
    Color tabIndicator;        // 活动页签底部色条
    Color tabText;
    Color tabTextActive;
    Color tabIcon;
    Color tabIconActive;
    // 标题带上的按钮（浮动/关闭/自定义）
    Color buttonHover;
    Color buttonCloseHover;
    Color buttonGlyph;
    Color buttonGlyphOnClose;
    // 页签溢出时的滚动键
    Color scrollArrow;
    Color scrollArrowDisabled;
    Color scrollArrowHover;
    // 拖页签时的插入线 / 占位槽
    Color insertLine;
    Color dropSlotFill;
    Color dropSlotEdge;
    // 落点预览（五格）
    Color previewLitBg;
    Color previewIdleBg;
    Color previewLitEdge;
    Color previewIdleEdge;
    Color previewLitGlyph;
    Color previewIdleGlyph;
    // 拖到屏幕边缘时的吸附预览框
    Color snapFill;
    Color snapEdge;
    // 自动隐藏滑轨
    Color railBg;
    Color railEdge;
    Color railCellHover;
    Color railIcon;
    Color railText;
    Color railActiveBar;
    // 自动隐藏浮出面板
    Color flyoutBg;
    Color flyoutBorder;
    Color flyoutHeaderBg;
    Color flyoutHeaderText;
    // 容器空白处
    Color emptyBg;
    Color emptyText;
    // 浮动窗口标题条
    Color floatTitleBg;
    Color floatTitleText;
    Color floatBorder;
    Color floatButtonHover;
    // 停靠区之外的窗口底
    Color windowBg;
    // 钩子
    VisualPaint frameShape;    // 接管 DockArea 底板（圆角/描边/毛玻璃）
    VisualPaint titleShape;    // 接管标题带底板
    VisualPaint railShape;     // 接管自动隐藏滑轨底板
    VisualPaint previewShape;  // 接管落点预览格
    VisualPaint decor;         // 整个停靠体系画完追加（贴在 DockArea 上）

    bool operator==(const DockStyle& o) const {
        return frameBg == o.frameBg && frameBorder == o.frameBorder && frameRadius == o.frameRadius &&
               frameBorderWidth == o.frameBorderWidth && titleBg == o.titleBg &&
               titleDivider == o.titleDivider && titleBottomLine == o.titleBottomLine &&
               tabHover == o.tabHover && tabIndicator == o.tabIndicator && tabText == o.tabText &&
               tabTextActive == o.tabTextActive &&
               tabIcon == o.tabIcon && tabIconActive == o.tabIconActive && buttonHover == o.buttonHover &&
               buttonCloseHover == o.buttonCloseHover && buttonGlyph == o.buttonGlyph &&
               buttonGlyphOnClose == o.buttonGlyphOnClose && scrollArrow == o.scrollArrow &&
               scrollArrowDisabled == o.scrollArrowDisabled && scrollArrowHover == o.scrollArrowHover &&
               insertLine == o.insertLine && dropSlotFill == o.dropSlotFill && dropSlotEdge == o.dropSlotEdge &&
               previewLitBg == o.previewLitBg && previewIdleBg == o.previewIdleBg &&
               previewLitEdge == o.previewLitEdge && previewIdleEdge == o.previewIdleEdge &&
               previewLitGlyph == o.previewLitGlyph && previewIdleGlyph == o.previewIdleGlyph &&
               snapFill == o.snapFill && snapEdge == o.snapEdge &&
               railBg == o.railBg && railEdge == o.railEdge && railCellHover == o.railCellHover &&
               railIcon == o.railIcon && railText == o.railText && railActiveBar == o.railActiveBar &&
               flyoutBg == o.flyoutBg && flyoutBorder == o.flyoutBorder &&
               flyoutHeaderBg == o.flyoutHeaderBg && flyoutHeaderText == o.flyoutHeaderText &&
               emptyBg == o.emptyBg && emptyText == o.emptyText && floatTitleBg == o.floatTitleBg &&
               floatTitleText == o.floatTitleText && floatBorder == o.floatBorder &&
               floatButtonHover == o.floatButtonHover && windowBg == o.windowBg &&
               hover == o.hover && tab == o.tab && drop == o.drop &&
               frameShape == o.frameShape && titleShape == o.titleShape && railShape == o.railShape &&
               previewShape == o.previewShape && decor == o.decor;
    }
    bool operator!=(const DockStyle& o) const { return !(*this == o); }
};

// ---- 浮层卡片：Tooltip / Dialog / Toast 共用一份 ----
//
// 三者共用，是因为它们经常叠在一起出现（对话框里弹 toast、对话框上的提示气泡），
// 同色同圆角才不会打架。挂在 Window 上（Window::setOverlayStyle），一块窗口里的
// 所有浮层一起换皮；单个控件也可以自己 setStyle 覆盖。
//
// 阴影是"错位半透明圆角块"：软件光栅没有模糊，卡片四周按 shadowPad 外扩，
// 再在右下偏移 shadowDx/shadowDy 处画一块，就是硬投影的样子。
struct OverlayStyle {
    // 卡片本体
    Color cardBg;
    Color cardBorder;
    // 对话框专用两级底（PipeUI FramelessWindow：正文 main1、标题栏 main2 偏移一档）。
    // alpha 为 0 时对话框退回 cardBg / dialogBg（toast 等仍用 cardBg，不受影响）。
    Color dialogBg = Color(0, 0, 0, 0);
    Color dialogHeaderBg = Color(0, 0, 0, 0);
    Color text;        // 主文本
    Color textMuted;   // 次级文本（对话框正文用）
    int borderWidth = 1;

    // 圆角分开给：三类浮层原有半径就不同（对话框 = 主题 radius，提示气泡 6，
    // toast 是 radiusSmall + 2）。合并成一个数会破坏既有像素。
    int dialogRadius = 6;   // dp
    int tooltipRadius = 6;  // dp
    int toastRadius = 4;    // dp

    // 硬阴影
    Color shadow;
    int shadowPad = 2;  // dp：卡片四周外扩，让阴影落在控件内
    int shadowDx = 0;   // dp
    int shadowDy = 2;   // dp

    Motion enter{180, ease::outCubic()};
    Motion leave{140, Easing{}};
    int dialogShadowBlur = 12;
    int dialogBackdropBlur = 0;

    // ---- Dialog ----
    Color scrim;  // 整窗压暗
    Color titleText;
    Color closeHoverBg;
    Color closeGlyph;
    Color closeGlyphHover;
    Color headerLine;    // 标题带下沿
    Color footerLine;    // 按钮区上沿
    bool footerSeparator = false;  // 默认不开，保持与既有观感一致
    int footerSepPad = 12;         // dp，分隔线左右内缩

    // ---- Toast ----
    Color toastBorder;  // toast 边框比对话框重一档（原来用 borderStrong）
    // toast 默认没有阴影（原来就没画），alpha 为 0 时整块跳过；想加投影给它赋值即可
    Color toastShadow = Color(0, 0, 0, 0);
    // 淡入 / 淡出（原来写死 120 / 180，线性）
    Motion toastIn{120, Easing{}};
    Motion toastOut{180, Easing{}};
    Color toastInfo;
    Color toastSuccess;
    Color toastWarning;
    Color toastError;
    int toastStripe = 3;       // dp，左侧语义竖条宽
    int toastStripeInset = 8;  // dp，竖条上下内缩
    int toastGap = 8;          // dp，两条之间的间距

    // ---- 钩子 ----
    // shape：接管卡片本体（阴影 + 底 + 边），给了就不再画默认三件套
    // decor：内容画完之后追加（纹理、内发光、角标）
    VisualPaint shape;
    VisualPaint decor;

    bool operator==(const OverlayStyle& o) const {
        return cardBg == o.cardBg && cardBorder == o.cardBorder && dialogBg == o.dialogBg &&
               dialogHeaderBg == o.dialogHeaderBg && text == o.text &&
               textMuted == o.textMuted && borderWidth == o.borderWidth &&
               dialogRadius == o.dialogRadius && tooltipRadius == o.tooltipRadius &&
               toastRadius == o.toastRadius && shadow == o.shadow && shadowPad == o.shadowPad &&
               shadowDx == o.shadowDx && shadowDy == o.shadowDy && scrim == o.scrim &&
               titleText == o.titleText && closeHoverBg == o.closeHoverBg && closeGlyph == o.closeGlyph &&
               closeGlyphHover == o.closeGlyphHover && headerLine == o.headerLine &&
               footerLine == o.footerLine && footerSeparator == o.footerSeparator &&
               footerSepPad == o.footerSepPad && toastBorder == o.toastBorder &&
               toastShadow == o.toastShadow && enter == o.enter && leave == o.leave &&
               dialogShadowBlur == o.dialogShadowBlur && dialogBackdropBlur == o.dialogBackdropBlur &&
               toastIn == o.toastIn && toastOut == o.toastOut &&
               toastInfo == o.toastInfo &&
               toastSuccess == o.toastSuccess && toastWarning == o.toastWarning &&
               toastError == o.toastError && toastStripe == o.toastStripe &&
               toastStripeInset == o.toastStripeInset && toastGap == o.toastGap &&
               shape == o.shape && decor == o.decor;
    }
    bool operator!=(const OverlayStyle& o) const { return !(*this == o); }
};

ButtonStyle resolveButton(const Theme& t, ButtonVariant v);
ScrollBarStyle resolveScrollBar(const Theme& t);
SpinBoxStyle resolveSpinBox(const Theme& t);
ScrollViewStyle resolveScrollView(const Theme& t);
SplitterStyle resolveSplitter(const Theme& t);
TreeViewStyle resolveTreeView(const Theme& t);
TableViewStyle resolveTableView(const Theme& t);

// 族级公共段叠加：只覆盖公共字段（各自的独有字段保持不动）。
void applyItemView(TreeViewStyle& s, const ItemViewStyle& iv);
void applyItemView(TableViewStyle& s, const ItemViewStyle& iv);
DockStyle resolveDock(const Theme& t);
OverlayStyle resolveOverlay(const Theme& t);
LabelStyle resolveLabel(const Theme& t, bool bold = false, bool muted = false);
ContentPanelStyle resolveContentPanel(const Theme& t);
SegmentedStyle resolveSegmented(const Theme& t);
BreadcrumbStyle resolveBreadcrumb(const Theme& t);
StatusBarStyle resolveStatusBar(const Theme& t);
SidebarStyle resolveSidebar(const Theme& t);
FilterPanelStyle resolveFilterPanel(const Theme& t);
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
RibbonStyle resolveRibbon(const Theme& t, RibbonDensity density = RibbonDensity::Normal,
                          float scale = 1.f, int tabFontHeight = 0,
                          int fontHeightPx = 0, int lineSpacingPx = 0);
ProgressStyle resolveProgress(const Theme& t);
SwitchStyle resolveSwitch(const Theme& t);

inline ButtonVariant variantOf(bool primary) { return primary ? ButtonVariant::Primary : ButtonVariant::Secondary; }

} // namespace nui

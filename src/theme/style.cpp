#include "nakedui/theme/style.h"

#include "nakedui/core/color_util.h"
#include "nakedui/graphics/canvas.h"

#include <algorithm>
#include <string>

namespace nui {

namespace {
// hover 淡入统一时长：太短（60~90ms）在 60Hz 上只有 3~5 帧，肉眼基本等同于瞬切。
Motion hoverMotion(const Theme& t) {
    return Motion{std::max(200, t.motionNormalMs + 60), ease::outCubic()};
}
} // namespace

ButtonStyle resolveButton(const Theme& t, ButtonVariant v) {
    ButtonStyle s;
    s.radius = t.radiusSmall + 2;
    s.padX = t.padX;
    s.padY = t.padY;
    s.borderWidth = t.borderWidth;
    s.fontPt = t.fontNormal;
    s.hover = hoverMotion(t);
    s.press = Motion{std::max(40, t.motionFastMs * 2 / 3), t.motionStandard};
    s.focusRing = t.focusRing;

    switch (v) {
    case ButtonVariant::Primary:
        s.bg = t.accent;
        s.bgHover = t.accentHover;
        s.bgPressed = t.accentPressed;
        s.fg = t.accentText;
        s.bold = true;
        break;
    case ButtonVariant::Danger:
        s.bg = t.danger;
        s.bgHover = lighten(t.danger, 0.14f);
        s.bgPressed = darken(t.danger, 0.12f);
        s.fg = readableOn(t.danger);
        s.bold = true;
        break;
    case ButtonVariant::Ghost:
        s.bg = Color(0, 0, 0, 0);
        s.bgHover = withAlpha(t.textPrimary, 18);
        s.bgPressed = withAlpha(t.textPrimary, 30);
        s.fg = t.textSecondary;
        s.border = Color(0, 0, 0, 0);
        break;
    case ButtonVariant::Secondary:
    default:
        s.bg = t.controlBg;
        s.bgHover = t.controlHover;
        s.bgPressed = t.controlPressed;
        s.fg = t.textPrimary;
        s.border = t.border;
        break;
    }
    return s;
}

LabelStyle resolveLabel(const Theme& t, bool bold, bool muted) {
    LabelStyle s;
    s.color = muted ? t.textSecondary : t.textPrimary;
    s.fontPt = t.fontNormal;
    s.bold = bold;
    return s;
}

PanelStyle resolvePanel(const Theme& t) {
    PanelStyle s;
    s.bg = t.surface;
    s.border = t.border;
    s.radius = t.radius;
    s.borderWidth = t.borderWidth;
    return s;
}

GroupBoxStyle resolveGroupBox(const Theme& t, GroupBoxLook look) {
    GroupBoxStyle s;
    s.border = t.border;
    s.radius = t.radius;
    s.borderWidth = t.borderWidth;
    s.fontPt = t.fontNormal;
    s.hover = hoverMotion(t);
    s.expand = Motion{t.motionLayoutMs, t.motionEnter};
    s.collapse = Motion{t.motionExitMs, t.motionExit};
    s.chevron = Motion{std::max(140, t.motionNormalMs), t.motionStandard};
    s.accent = t.accent;
    if (look == GroupBoxLook::Card) {
        s.background = t.surface;
        s.bandBackground = t.surfaceAlt;
        s.title = t.textPrimary;
    } else if (look == GroupBoxLook::Flat) {
        // Flat 是一列段共用一块底板里的"一行"：自己不铺底、不描边，标题照样用主文字色，
        // 靠字重和行高和下面的子项拉开层级（PipeUI 手风琴的段标题口径）。
        s.background = Color(0, 0, 0, 0);
        s.bandBackground = Color(0, 0, 0, 0);
        s.title = t.textPrimary;
        // PipeUI 手风琴行反馈：hover 底 = backgroundColorMain3 实色（按 hover 进度淡入，
        // 不是和页面底混一半的灰），按下 = main4；文字 / 图标从 secondaryColor 提亮到
        // secondaryColorHovered（这里用主文字色向 textOnAccent 提 55% 得到同档亮度差）。
        s.titleHover = mixColor(t.textPrimary, t.textOnAccent, 0.55f);
        s.headerHover = t.controlHover;
        s.headerPressed = t.controlPressed;
        s.border = Color(0, 0, 0, 0);
        s.radius = 0;
        s.borderWidth = 0;
        s.contentPad = 8;
        s.titlePadX = 10;
        s.bandPadY = 0;
    } else {
        // Frame 不铺底：它要能叠在卡片、侧栏、对话框任何一层上而不带出自己的色块。
        s.background = Color(0, 0, 0, 0);
        s.bandBackground = Color(0, 0, 0, 0);
        s.title = t.textSecondary;
    }
    return s;
}

LineEditStyle resolveLineEdit(const Theme& t) {
    LineEditStyle s;
    s.bg = t.controlBg;
    s.border = t.border;
    s.borderFocus = t.accent;
    s.text = t.textPrimary;
    s.placeholder = t.textDisabled;
    s.selection = t.selection;
    s.caret = t.textPrimary;
    s.radius = t.radiusSmall + 2;
    s.padX = t.padX;
    s.padY = t.padY;
    s.borderWidth = t.borderWidth;
    s.fontPt = t.fontNormal;
    s.focus = Motion{t.motionNormalMs, t.motionStandard};
    s.gutterBg = withAlpha(t.surfaceAlt, 110);
    s.gutterText = t.textDisabled;
    return s;
}

CheckStyle resolveCheck(const Theme& t) {
    CheckStyle s;
    s.text = t.textPrimary;
    s.textDisabled = t.textDisabled;
    s.boxBg = t.controlBg;
    s.boxBgHover = t.controlHover;
    s.boxBorder = t.borderStrong;
    s.boxBorderHover = t.textSecondary;
    s.boxBorderChecked = t.accent;
    s.boxBgChecked = t.accent;
    s.mark = t.textOnAccent;
    s.markDisabled = t.textDisabled;
    s.focusRing = t.focusRing;
    s.boxSize = 18;
    s.radius = (t.radiusSmall >= 6 ? 4 : 3);  // 工业主题方一点，现代主题圆一点
    s.gap = t.padX;
    s.fontPt = t.fontNormal;
    s.borderWidth = t.borderWidth;
    s.hover = hoverMotion(t);
    s.press = Motion{std::max(50, t.motionFastMs), t.motionStandard};
    s.check = Motion{t.motionFastMs + t.motionFastMs / 3, t.motionStandard};  // 勾比悬停慢三分之一
    return s;
}

ComboStyle resolveCombo(const Theme& t) {
    ComboStyle s;
    s.bg = t.controlBg;
    s.bgHover = t.controlHover;
    s.border = t.border;
    s.borderFocus = t.accent;
    s.text = t.textPrimary;
    s.textDisabled = t.textDisabled;
    s.placeholder = t.textDisabled;
    s.arrow = t.textSecondary;
    s.focusRing = t.focusRing;
    s.popupBg = t.popupSurface;
    s.popupBorder = t.borderStrong;
    s.itemHover = t.controlHover;
    s.itemText = t.textPrimary;
    s.itemTextCurrent = t.accent;
    s.itemTextDisabled = t.textDisabled;
    s.radius = t.radiusSmall + 2;
    s.padX = t.padX;
    s.arrowArea = 22;
    s.rowHeight = static_cast<int>(t.controlHeight * 0.82f);
    s.borderWidth = t.borderWidth;
    s.fontPt = t.fontNormal;
    s.popupPadY = 4;
    s.hover = hoverMotion(t);
    s.focus = Motion{t.motionNormalMs, t.motionStandard};
    s.arrowFlip = Motion{t.motionNormalMs, t.motionStandard};
    s.itemHoverMotion = hoverMotion(t);
    return s;
}



TabStyle resolveTab(const Theme& t) {
    TabStyle s;
    // 标签条用 surface、页面通常也是 surface —— 两者只隔一根 divider，
    // 选中与否全靠文字色 + 指示条，不靠底色深浅（换主题最不容易翻车的一条路）
    s.barBg = t.surface;
    s.divider = t.border;
    s.tabBgHover = t.controlHover;
    s.tabBgPressed = t.controlPressed;
    // 悬停的"高亮"只给一条灰线：整块底色在标签条上太重，和选中态抢注意力
    s.hoverUnderline = withAlpha(t.textSecondary, 200);
    s.tabBgSelected = Color(0, 0, 0, 0);
    s.text = t.textSecondary;
    s.textSelected = t.textPrimary;
    s.textDisabled = t.textDisabled;
    s.indicator = t.accent;
    s.focusRing = t.focusRing;
    s.closeGlyph = t.textSecondary;
    s.closeGlyphHover = t.textPrimary;
    s.closeBgHover = withAlpha(t.textPrimary, 28);
    s.barHeight = t.controlHeight + 2;
    s.padX = t.padX;
    s.minTabWidth = 44;
    s.iconSize = 14;
    s.iconGap = t.gapSmall;
    s.closeRoom = 22;
    s.closePx = 12;
    s.radius = t.radiusSmall + 2;
    s.hoverInset = 4;
    s.indicatorHeight = 2;
    s.indicatorInset = t.gapSmall;
    s.borderWidth = t.borderWidth;
    s.fontPt = t.fontNormal;
    s.hover = hoverMotion(t);
    s.indicatorMotion = Motion{std::max(200, t.motionNormalMs + 60), ease::inOutCubic()};
    s.close = hoverMotion(t);
    return s;
}

RibbonStyle resolveRibbon(const Theme& t, RibbonDensity density, float scale, int tabFontHeight,
                        int fontHeightPx, int lineSpacingPx) {
    RibbonStyle s;
    // 页签条与页面同底色：两者只隔一根 divider，和 TabWidget 一个思路
    // （Office 那种"页签条深、页面浅"的对比在暗色主题下会显得脏）
    s.barBg = t.surface;
    s.tabStripBg = t.surface;
    s.tabText = t.textSecondary;
    s.tabTextSelected = t.textPrimary;
    s.tabHoverUnderline = withAlpha(t.textSecondary, 200);
    s.tabIndicator = t.accent;
    s.pageBg = t.surface;
    // 页底板：纯色填充、不描边。底色从主题派生——把 surface 往正文色方向抬一点点，
    // 暗色主题上就是"比页签条亮一档"，亮色主题上则是"比页签条灰一档"。
    s.pageSurface = Color::lerp(t.surface, t.textPrimary, 0.045f);
    s.groupTitle = t.textDisabled;
    s.divider = t.border;
    s.btnBgHover = t.controlHover;
    s.btnBgPressed = t.controlPressed;
    s.btnBgChecked = withAlpha(t.accent, 40);
    s.text = t.textPrimary;
    s.textDisabled = t.textDisabled;
    s.icon = t.textSecondary;
    s.focusRing = t.focusRing;
    s.tabPadX = t.padX;
    s.fontPt = t.fontNormal;                // 10：9pt 中文在 125% 上会糊
    s.titlePt = t.fontSmall;                // 组标题是小一号的灰字
    s.radius = t.radiusSmall + 2;
    s.rowGap = 3;                        // 同列上下两行按钮只隔 3（PipeUI 口径）
    s.contentRadius = t.radius;          // 页底板卡片圆角 = 主题圆角（PipeUI 默认 8）
    s.contentSideMargin = 10;            // 卡片左右留白（PipeUI RibbonAppearance 默认 10）
    s.popupGap = 4;
    s.popupIcon = 16;
    s.popupBg = t.popupSurface;
    s.popupBorder = t.border;
    s.chipBgHover = t.controlHover;

    // ---- 半透明取色（原散在 ribbon.cpp 绘制分支里的 withAlpha 字面量）----
    // 口径与搬出来的那一版逐字相同：alpha 值不变，渲染结果必须像素级一致。
    s.groupIconIdle = withAlpha(s.icon, 200);
    s.chevronHot = withAlpha(s.groupTitle, 217);
    s.chevronIdle = withAlpha(s.groupTitle, 166);
    s.titleUnderline = withAlpha(s.groupTitle, 110);
    // 画廊：divider 全透明（某些主题不描边）时退化成一条很淡的组名色边
    s.galleryEdge = s.divider.a == 0 ? withAlpha(s.groupTitle, 40) : s.divider;
    s.galleryDivider = withAlpha(s.galleryEdge, std::max(115, std::min(255, s.galleryEdge.a * 9 / 5)));
    s.railAccent = s.tabIndicator.a > 0 ? s.tabIndicator : s.text;
    s.railCellHover = withAlpha(s.railAccent, 41);
    s.railCellPressed = withAlpha(s.railAccent, 82);
    s.splitSeparator = withAlpha(s.groupTitle, 46);
    s.splitSeparatorDisabled = withAlpha(s.textDisabled, 46);
    s.scrollArrowHot = withAlpha(s.groupTitle, 230);
    s.scrollArrowIdle = withAlpha(s.groupTitle, 158);
    // 翻页按钮的 hover / 按下底色：直接取主题色。常态不铺，鼠标进来才渐显 —— 反馈靠
    // "下面多了一块主题色"而不是单纯把 chevron 提亮（后者太弱，像没反应）。
    s.scrollArrowBgHover = withAlpha(t.accent, 84);
    s.scrollArrowBgPressed = withAlpha(t.accent, 140);
    s.tabCloseIdle = withAlpha(s.tabText, 200);
    s.placeholder = withAlpha(s.text, 110);
    s.searchIcon = withAlpha(s.text, 185);

    // ---- 几何一律由 resolveRibbonMetrics 现算（PipeUI RibbonMetrics 的逐条移植）----
    //   style 里只留字体与几个"口径"输入；真几何按运行时字高算，换字号/换 DPI 都不失真。
    //
    // 字高口径（**重要，别再混**）：
    //   这里填的是"设计态逻辑像素"，缺省 16/19（12pt 中文的经验值）。
    //   真正驱动布局的是 RibbonBar::metrics() —— 它有自己的无画布实测（带 scaleFactor），
    //   算出来的 RibbonMetrics 是**物理像素**。两套数不能互相套 dp()：
    //   `dp(style().smallRowH)` 是逻辑→物理，`metrics().smallRowHeight` 已经是物理。
    //   宿主若想用实测值填镜像，就把实测结果从 fontHeightPx/lineSpacingPx 传进来；
    //   传 0 则用设计态基准（默认行为，保证 theme resolve 早于字体引擎就绪时也稳定）。
    const auto D = [scale](int v) {
        return static_cast<int>(std::lround(static_cast<double>(v) * static_cast<double>(scale)));
    };
    const int fontHeight = fontHeightPx > 0 ? fontHeightPx : 16;
    const int lineSpacing = lineSpacingPx > 0 ? lineSpacingPx : 19;
    int tabH = tabFontHeight;
    if (tabH <= 0) {
        // 页签字号比正文大一号（字号派生，不是写死的像素），和 RibbonBar::tabPointSize() 同源
        FontSpec tabFont;
        tabFont.family = t.fontFamily;
        tabFont.pointSize = s.tabPt;
        tabFont.bold = true;
        tabH = measureTextStandalone("国Ag", tabFont, scale).h;
        if (tabH <= 0) tabH = fontHeight + 3;
    }
    (void)D;
    const RibbonMetrics m = resolveRibbonMetrics(t, s, density, true, fontHeight, lineSpacing, scale, tabH);
    s.tabHeight = m.tabHeight;
    s.pageHeight = m.pageHeight;
    s.contentHeight = m.contentHeight;
    s.titleHeight = m.groupTitleHeight;
    s.smallRowH = m.smallRowHeight;
    s.largeW = m.largeButtonWidth;
    s.groupPadX = m.spacing;
    s.itemGap = m.spacing;
    s.iconLarge = m.largeIcon;
    s.iconSmall = m.smallIcon;
    s.iconGap = m.spacing / 2;
    s.overflowWidth = m.controlSide;
    s.launcherPx = m.launcherSize;
    s.compactGroupW = m.compactGroupMinWidth;
    s.scrollArrowW = m.controlSide;
    s.popupPad = m.popupPadding;
    s.hover = hoverMotion(t);
    s.tabHover = hoverMotion(t);
    s.tabIndicatorMotion = Motion{std::max(200, t.motionNormalMs + 60), ease::inOutCubic()};
    s.pageScroll = Motion{std::max(180, t.motionNormalMs + 40), t.motionStandard};
    s.galleryPage = s.pageScroll;
    s.popup = Motion{t.motionNormalMs, t.motionEnter};
    return s;
}

RibbonMetrics resolveRibbonMetrics(const Theme& t, const RibbonStyle& s, RibbonDensity density,
                                   bool showTitles, int fontHeight, int lineSpacing, float scale,
                                   int tabFontHeight) {
    RibbonMetrics m;
    m.density = density;
    auto D = [scale](int v) { return static_cast<int>(std::lround(static_cast<double>(v) * scale)); };
    const int sp = D(std::max(0, s.spacing));
    m.spacing = sp;
    m.rows = density == RibbonDensity::Compact ? 1 : (density == RibbonDensity::Normal ? 2 : 3);

    // 页签条：**严格照 PipeUI RibbonMetrics::metricsFor**
    //   tabHeight    = max(controlHeightMedium, 行高 + spacing/2)
    //   tabBarHeight = tabHeight + 8（固定 8，不是整档 spacing —— 以前多加了一档，条子高 8px）
    // 页签字号若被宿主调大（tabPt），行高取"正文/页签二者较大"，避免页签被裁。
    const int tfh = std::max(fontHeight, tabFontHeight);
    m.tabHeight = std::max(D(s.controlMedium), tfh + sp / 2);
    m.tabBarHeight = m.tabHeight + D(8);
    m.tabTextPadX = D(9);
    m.tabMinWidth = D(42);
    // QAT / 搜索 / 折叠按钮：PipeUI 由页签条推 controlSide，这里保持既有口径
    m.controlSide = std::max(D(18), m.tabHeight - sp / 2 - D(1));
    m.tabIcon = std::max(D(14), m.controlSide - D(7));

    // 项：图标三档 → 按钮三档。**每个常数都照 PipeUI 原式，不再自己加档**：
    //   大图标 = max(28, iconMedium + spacing/2 + 2)            → 8dp 基数下 30
    //   大按钮宽 = 大图标 + spacing*4                            → 62
    //   中图标 = max(20, (大图标 + iconSize)/2)                  → 23
    //   中按钮宽 = 中图标 + spacing*3                             → 47
    //   大按钮高 = 大图标 + 3 + lineSpacing*行数 + 6               → Loose 两行
    // 以前这几处分别加了 +9/+5/+2 之类的"补偿"，结果三档整体比 H 版大一圈
    // （大按钮 71×~76 vs 62×~70），页高、组宽、滚动分页位置全部跟着漂。
    m.smallRowHeight = std::max(D(s.controlSmall), fontHeight + D(6));
    const int largeIconBase = std::max(D(28), D(s.iconMedium) + sp / 2 + D(2));
    m.largeIcon = density == RibbonDensity::Normal ? std::max(D(24), largeIconBase - D(4)) : largeIconBase;
    m.mediumIcon = std::max(D(20), (m.largeIcon + D(std::max(16, s.iconSmall))) / 2);
    m.smallIcon = std::max(D(s.iconSmall), D(16));
    m.largeButtonWidth = m.largeIcon + sp * 4;
    m.mediumButtonWidth = m.mediumIcon + sp * 3;
    m.largeTextLines = density == RibbonDensity::Normal ? 1 : std::max(1, s.largeTextLines);
    m.largeTextGap = D(3);
    m.smallTextPad = sp / 2;
    m.minSmallWidth = D(40);

    m.largeButtonHeight = m.largeTextLines > 0
                              ? m.largeIcon + m.largeTextGap + lineSpacing * m.largeTextLines + D(6)
                              : m.largeIcon + D(6);
    m.groupTitleHeight = (density == RibbonDensity::Compact || !showTitles)
                             ? 0
                             : fontHeight + (density == RibbonDensity::Normal ? D(1) : D(3));
    m.groupTopPadding = density == RibbonDensity::Normal ? D(2) : D(3);
    m.groupBottomPadding = D(2);
    m.contentHeight = density == RibbonDensity::Compact
                          ? std::max(m.smallRowHeight, D(s.controlMedium)) + sp
                          : std::max(m.largeButtonHeight, m.smallRowHeight * m.rows);
    m.groupHeight = m.groupTopPadding + m.contentHeight + m.groupTitleHeight + m.groupBottomPadding;
    m.pageHeight = m.groupHeight + D(4);
    m.mediumRowHeight = m.contentHeight / std::max(1, m.mediumCapacity());
    m.separatorWidth = std::max(D(7), sp + D(1));
    m.pageSidePadding = std::max(D(2), sp / 2);
    m.compactGroupMinWidth = std::max(D(44), fontHeight + sp * 3);
    // 组启动器（右下角那个小箭头）：PipeUI 是 max(10, 字高/2 + 4)
    m.launcherSize = std::max(D(10), fontHeight / 2 + D(4));
    m.popupPadding = sp;
    m.flowGroupPadding = sp / 2;
    (void)t;
    return m;
}

// 命令按钮：三档几何 + 一套配色。ribbon 非空时几何直接取功能区度量，
// 保证命令组里的按钮与同页其他按钮同高同宽口径（PipeUI 的做法）。
CommandButtonStyle resolveCommandButton(const Theme& t, float scale, const RibbonMetrics* ribbon) {
    CommandButtonStyle s;
    auto D = [scale](int v) { return static_cast<int>(std::lround(static_cast<double>(v) * scale)); };

    // ---- 配色（一套，三档共用）----
    // 默认档逐值对齐旧 CommandGroup 的自绘口径：hover/pressed 取主题控制色，
    // 选中底是"主色 22% 压在中性面上"——以前是绘制期 mixColor 现算，现在算进字段。
    s.bg = Color(0, 0, 0, 0);
    s.bgHover = t.controlHover;
    s.bgPressed = t.controlPressed;
    s.bgChecked = mixColor(t.surface, t.accent, 0.22f);
    s.bgDisabled = Color(0, 0, 0, 0);
    s.border = Color(0, 0, 0, 0);
    // 常态就用正文色：H 版命令按钮的标签一律 textPrimary，只有禁用态才降灰。
    // 以前常态取 textSecondary，于是"选中那枚是白的、其余全是灰的"，
    // 一排命令按钮看着像一半是禁用的。
    s.fg = t.textPrimary;
    s.fgHover = t.textPrimary;
    s.fgChecked = t.textPrimary;
    s.fgDisabled = t.textDisabled;
    s.icon = t.textSecondary;
    s.iconHover = t.textPrimary;
    s.iconChecked = t.accent;
    s.iconDisabled = t.textDisabled;
    s.focusRing = t.focusRing;
    // 逻辑像素；绘制时由控件按 DPI 换算。
    // 取主题的"控件级圆角"（默认主题 6 / 工业 4），而不是 radiusSmall + 1：
    // 命令组里选中底片（滑块）与按钮的 hover / 按下 / 光晕必须同值，
    // 且要和同屏其它控件（输入框、卡片）同一档，角才不会忽大忽小。
    s.radius = t.radius;
    s.borderWidth = t.borderWidth;
    s.hover = hoverMotion(t);
    s.press = Motion{std::max(40, t.motionFastMs * 2 / 3), t.motionStandard};

    if (ribbon) {
        const RibbonMetrics& m = *ribbon;
        const int halfGap = m.spacing / 2;

        s.large.iconPx = m.largeIcon;
        s.large.gap = halfGap;
        s.large.padX = halfGap;
        s.large.padY = D(4);
        s.large.minWidth = m.largeButtonWidth;
        s.large.height = m.largeButtonHeight;
        s.large.fontPt = t.fontNormal;
        s.large.iconAboveText = true;

        // 中档刻意保留旧命令组的留白口径（10 / 8）：组内的视觉密度由这一档决定，
        // 换成 spacing 派生会让整条命令带比 H 版松一圈。
        s.medium.iconPx = m.mediumIcon;
        s.medium.gap = D(8);
        s.medium.padX = D(10);
        s.medium.padY = D(4);
        s.medium.minWidth = m.mediumButtonWidth;
        s.medium.height = m.mediumRowHeight;
        s.medium.fontPt = t.fontNormal;
        s.medium.iconAboveText = false;

        s.small.iconPx = m.smallIcon;
        s.small.gap = D(6);
        s.small.padX = D(6);
        s.small.padY = D(2);
        s.small.minWidth = m.minSmallWidth;
        s.small.height = m.smallRowHeight;
        s.small.fontPt = t.fontSmall;
        s.small.iconAboveText = false;
        return s;
    }

    // 没有功能区度量（独立使用 / 侧栏）：按主题给一套能自立的默认三档
    s.large.iconPx = D(28);
    s.large.gap = D(4);
    s.large.padX = D(8);
    s.large.padY = D(4);
    s.large.minWidth = s.large.iconPx + D(24);
    s.large.height = D(std::max(56, t.controlHeight * 2 + 8));
    s.large.fontPt = t.fontNormal;
    s.large.iconAboveText = true;

    s.medium.iconPx = D(20);
    s.medium.gap = D(8);
    s.medium.padX = D(10);
    s.medium.padY = D(4);
    s.medium.minWidth = D(47);
    s.medium.height = D(std::max(t.controlHeight, 28));
    s.medium.fontPt = t.fontNormal;

    s.small.iconPx = D(16);
    s.small.gap = D(6);
    s.small.padX = D(6);
    s.small.padY = D(2);
    s.small.minWidth = D(40);
    s.small.height = D(std::max(t.controlHeight - 4, 22));
    s.small.fontPt = t.fontSmall;
    return s;
}

CommandGroupStyle resolveCommandGroup(const Theme& t, float scale) {
    CommandGroupStyle s;
    auto D = [scale](int v) { return static_cast<int>(std::lround(static_cast<double>(v) * scale)); };
    // 分组割线与选中底：旧实现是绘制期混出来的两个色，现在落成字段
    s.pill = mixColor(t.surface, t.accent, 0.22f);
    s.itemHover = t.controlHover;
    s.itemPressed = t.controlPressed;
    s.separator = mixColor(t.border, t.accent, 0.10f);
    s.arrow = t.textSecondary;
    s.arrowDisabled = t.textDisabled;
    s.arrowHover = t.textPrimary;
    // 箭头 hover / 按下底色改成主题色：以前是 controlHover/controlPressed 的灰片，
    // 跟按钮区隔不开、也看不出"点了没有"；现在常态不铺，hover 渐显主题色、按下更深。
    s.arrowBgHover = withAlpha(t.accent, 84);
    s.arrowBgPressed = withAlpha(t.accent, 140);
    s.radius = t.radius;   // 与 resolveCommandButton 同源：组级装饰（滑块/游标环）不再比按钮小一档
    s.spacing = D(6);
    s.separatorInset = D(6);
    s.separatorWidth = std::max(1, D(1));
    s.arrowIconPx = D(14);
    s.arrowExtent = 0;
    s.arrowRadius = D(4);
    s.hover = hoverMotion(t);
    s.scroll = Motion{std::max(180, t.motionNormalMs + 40), t.motionStandard};
    s.pillMotion = Motion{std::max(220, t.motionNormalMs + 80), ease::inOutCubic()};
    return s;
}

ToolbarStyle resolveToolbar(const Theme& t) {
    ToolbarStyle s;
    // 工具条通常贴在卡片顶边：用 surfaceAlt 跟卡片底色差半档，不描边也不糊在一起
    s.bg = t.surfaceAlt;
    s.border = t.border;
    s.divider = t.borderStrong;
    s.bgHover = t.controlHover;
    s.bgPressed = t.controlPressed;
    s.bgChecked = withAlpha(t.accent, 40);
    s.fg = t.textSecondary;
    s.fgChecked = t.textPrimary;
    s.fgDisabled = t.textDisabled;
    s.focusRing = t.focusRing;
    s.height = t.controlHeightSmall;   // 28：比标准控件矮一档，工具条才不显笨
    s.padX = t.gapSmall;
    s.gap = 2;
    s.btnPadX = t.gapSmall + 2;
    s.radius = t.radiusSmall + 2;
    s.iconSize = 16;
    s.iconGap = t.gapSmall;
    s.fontSize = t.fontNormal;          // 9pt 的中文在 11px 上会糊成一片，工具条用常规字号
    s.borderWidth = t.borderWidth;
    s.overflowWidth = 23;
    s.textUnderExtra = 14;
    s.hover = hoverMotion(t);
    s.press = Motion{std::max(40, t.motionFastMs * 2 / 3), t.motionStandard};
    return s;
}

ProgressStyle resolveProgress(const Theme& t) {
    ProgressStyle s;
    // 轨道比底色略暗一档：进度条的"未完成段"必须能看见，又不能比填充还抢眼
    s.track = t.track;
    s.fill = t.accent;
    s.stripe = withAlpha(t.accent, 120);
    s.border = Color(0, 0, 0, 0);   // 默认无描边：细条上再加 1px 线只会显脏
    s.text = t.textSecondary;
    s.textDisabled = t.textDisabled;
    s.thickness = 6;
    s.radius = 3;                   // 默认胶囊头（= thickness/2），方头用 0
    s.borderWidth = t.borderWidth;
    s.fontPt = t.fontSmall;
    s.textGap = t.gapSmall;
    s.stripeWidth = 8;
    s.stripeGap = 8;
    s.indeterminateMs = 1100;
    s.value = Motion{t.motionNormalMs, t.motionStandard};
    return s;
}

SwitchStyle resolveSwitch(const Theme& t) {
    SwitchStyle s;
    s.trackOff = t.controlBg;
    s.trackOn = t.accent;
    s.trackDisabled = t.surfaceAlt;
    s.knob = t.knob;
    s.knobDisabled = t.textDisabled;
    s.text = t.textPrimary;
    s.textDisabled = t.textDisabled;
    s.focusRing = t.focusRing;
    s.trackWidth = 36;
    s.trackHeight = 20;
    s.knobInset = 2;
    s.gap = t.gapSmall + 2;
    s.fontPt = t.fontNormal;
    s.borderWidth = t.borderWidth;
    s.hover = hoverMotion(t);
    s.press = Motion{std::max(50, t.motionFastMs), t.motionStandard};
    s.knobMove = Motion{t.motionNormalMs, t.motionStandard};
    return s;
}

SliderStyle resolveSlider(const Theme& t) {
    SliderStyle s;
    s.track = t.track;
    s.filled = t.accent;
    s.knob = t.knob;
    s.knobHover = mixColor(t.knob, t.accent, 0.26f);
    s.disabled = t.textDisabled;
    s.focusRing = t.focusRing;
    s.trackHeight = 5;
    s.knobRadius = 9;
    s.ringWidth = t.focusRingWidth;
    s.hover = hoverMotion(t);
    s.press = Motion{t.motionFastMs, t.motionStandard};
    return s;
}

TitleBarStyle resolveTitleBar(const Theme& t) {
    TitleBarStyle s;
    s.background = t.surface;
    s.border = t.border;
    s.title = t.textPrimary;
    s.buttonHover = t.controlHover;
    s.buttonPressed = t.controlPressed;
    // 关闭键的红用 danger token，不用字面量
    s.closeHover = t.danger;
    s.closePressed = darken(t.danger, 0.12f);
    s.buttonGlyph = t.textSecondary;
    s.buttonGlyphActive = t.textPrimary;
    s.height = t.controlHeight + 8;
    s.fontPt = t.fontNormal;
    s.hover = hoverMotion(t);
    s.press = Motion{std::max(40, t.motionFastMs * 2 / 3), t.motionStandard};
    return s;
}


MenuStyle resolveMenu(const Theme& t) {
    MenuStyle s;
    s.background = t.popupSurface;
    s.border = t.borderStrong;
    s.separator = t.border;
    s.itemHover = t.controlHover;
    s.text = t.textPrimary;
    s.textDisabled = t.textDisabled;
    s.arrow = t.textSecondary;
    s.check = t.accent;
    s.radius = t.radiusSmall + 2;
    s.borderWidth = t.borderWidth;
    s.rowHeight = static_cast<int>(t.controlHeight * 0.92f);
    s.padX = t.padX;
    s.arrowRoom = 22;
    s.fontPt = t.fontNormal;
    s.hover = hoverMotion(t);
    return s;
}

ContentPanelStyle resolveContentPanel(const Theme& t) {
    ContentPanelStyle s;
    s.background = t.surface;
    s.border = t.border;
    s.radius = t.radius;
    s.borderWidth = t.borderWidth;
    s.padding = 4;
    return s;
}

SegmentedStyle resolveSegmented(const Theme& t) {
    SegmentedStyle s;
    // 轨道与滑块都不描边：分段控件是一块实底 + 一块更亮的实底，
    // 圆角矩形边框在深色纸上会显得像"两个套起来的框"，也和学习成本无关。
    s.track = t.surfaceAlt;
    s.trackDisabled = t.surface;
    s.trackBorder = Color(0, 0, 0, 0);
    s.thumb = mixColor(t.surfaceAlt, t.accent, 0.28f);
    s.thumbBorder = Color(0, 0, 0, 0);
    s.bgHover = t.controlHover;
    s.bgPressed = t.controlPressed;
    s.text = t.textSecondary;
    s.textHover = t.textPrimary;
    s.textSelected = t.textPrimary;
    s.textDisabled = t.textDisabled;
    s.focusRing = t.focusRing;
    s.height = 28;
    s.padding = 2;
    s.gap = 6;
    s.radius = t.radius - 1;
    s.thumbRadius = t.radius - 2;
    s.padX = 10;
    s.fontPt = t.fontNormal;
    s.borderWidth = t.borderWidth;
    s.hover = hoverMotion(t);
    s.thumbMotion = Motion{std::max(220, t.motionNormalMs + 80), ease::inOutCubic()};
    return s;
}

BreadcrumbStyle resolveBreadcrumb(const Theme& t) {
    BreadcrumbStyle s;
    s.text = t.textSecondary;
    s.textHover = t.textPrimary;
    s.textCurrent = t.textPrimary;
    s.textDisabled = t.textDisabled;
    s.bgHover = t.controlHover;
    s.bgPressed = t.controlPressed;
    s.separator = t.textDisabled;
    s.focusRing = t.focusRing;
    s.height = 26;
    s.padX = 6;
    s.gap = 2;
    s.fontSize = t.fontNormal;
    s.iconSize = 12;
    s.radius = 4;
    s.overflowWidth = 22;
    s.hover = hoverMotion(t);
    return s;
}

StatusBarStyle resolveStatusBar(const Theme& t) {
    StatusBarStyle s;
    s.background = t.surfaceAlt;
    s.border = t.border;
    s.text = t.textSecondary;
    s.textDisabled = t.textDisabled;
    s.height = 26;
    s.padX = 10;
    s.gap = 4;
    s.fontPt = std::max(8, t.fontNormal - 1);
    s.borderWidth = t.borderWidth;
    return s;
}

// 侧栏：窄条比工作区低一档、标题带比内容区高一档，分隔线掺 12% 主色 —— 这三个层次
// 是原来 paint 里的口径，换成字段之后仍然逐像素等价。
SidebarStyle resolveSidebar(const Theme& t) {
    SidebarStyle s;
    s.frameBg = t.surface;
    s.stripBg = t.windowBackground;
    s.divider = mixColor(t.border, t.accent, 0.12f);
    s.headerBg = t.surfaceAlt;
    s.titleText = t.textPrimary;
    s.titleTextDisabled = t.textDisabled;
    s.closeHoverBg = t.controlHover;
    s.closeGlyph = t.textSecondary;
    s.closeGlyphHover = t.textPrimary;
    // 抓手默认外观与文件对话框分割器保持一致：细竖线 + 三颗点 + 描边胶囊，悬停时线变亮、点变主色。
    s.gripDot = t.windowFrame;
    s.gripDotHover = t.accent;
    s.gripTrack = Color(0, 0, 0, 0);
    s.gripActive = Color(0, 0, 0, 0);
    // 抓手竖线沿用侧栏边框的粗细/颜色，悬停只让三颗点变主色，不再给线单独换色。
    s.gripLine = t.border;
    s.gripLineHover = t.border;
    s.frameBorder = t.border;
    s.dividerWidth = 1;
    s.closeRadius = 4;
    s.headerPadX = 10;
    s.closeGap = 6;
    s.gripDotSize = 3;
    s.gripDotGap = 5;
    s.gripTrackWidth = 7;
    s.gripTrackPadY = 6;
    s.gripRadius = 3;
    s.collapse = Motion{t.motionSlowMs, t.motionStandard};
    s.hover = hoverMotion(t);
    return s;
}

FilterPanelStyle resolveFilterPanel(const Theme& t) {
    FilterPanelStyle s;
    s.bg = t.surface;
    s.border = t.borderStrong;
    s.borderWidth = 1;
    s.radius = -1;  // 跟 theme.radius
    s.text = t.textPrimary;
    s.textMuted = t.textSecondary;
    s.rowHover = t.controlHover;
    s.rowHoverRadius = 3;
    s.accent = t.accent;
    s.accentText = t.textOnAccent;
    s.barTrack = t.border.withAlpha(70);
    s.barThumb = t.textSecondary.withAlpha(150);
    s.barThumbActive = t.textSecondary;
    s.barWidth = 4;
    s.hover = hoverMotion(t);
    return s;
}

ScrollBarStyle resolveScrollBar(const Theme& t) {
    ScrollBarStyle s;
    s.track = t.track;
    s.thumb = t.textSecondary;
    s.thumbHover = t.accent;
    // 显形时长跟主题的"快速"档走：滚动条显形属于"跟随光标"的即时反馈
    s.reveal = Motion{t.motionFastMs + t.motionFastMs / 3, t.motionStandard};
    s.hover = hoverMotion(t);
    return s;
}

SpinBoxStyle resolveSpinBox(const Theme& t) {
    SpinBoxStyle s;
    s.bg = t.controlBg;
    s.bgDisabled = t.surface;
    s.border = t.border;
    s.borderFocus = t.focusRing;
    s.separator = t.border;
    s.arrow = t.textSecondary;
    s.arrowHover = t.textPrimary;
    s.arrowDisabled = t.textDisabled;
    s.buttonHover = t.controlHover;
    s.buttonPressed = t.controlPressed;
    s.hover = hoverMotion(t);
    s.press = Motion{std::max(40, t.motionFastMs * 2 / 3), t.motionStandard};
    s.focus = Motion{t.motionNormalMs, t.motionStandard};
    return s;
}

ScrollViewStyle resolveScrollView(const Theme& t) {
    ScrollViewStyle s;
    s.background = t.surface;
    return s;
}

SplitterStyle resolveSplitter(const Theme& t) {
    SplitterStyle s;
    s.handleIdle = t.surfaceAlt;
    s.handleHover = t.controlHover;
    s.gripIdle = t.textDisabled;
    s.gripHover = t.accent;   // hover 抓握点变成主题色（以前是 textSecondary，和主题强调色脱节）
    s.hover = hoverMotion(t);
    return s;
}

TreeViewStyle resolveTreeView(const Theme& t) {
    TreeViewStyle s;
    s.headerBg = t.controlBg;
    s.headerPressedBg = t.controlPressed;
    s.headerText = t.textPrimary;
    s.headerBorder = t.border;
    s.headerBorderStrong = t.borderStrong;
    s.sortArrow = t.textSecondary;
    s.rowBg = Color(0, 0, 0, 0);   // 透明 = 露出滚动视图底板，与以前一致
    // 斑马行与当前行原来是绘制期 lerp：这里落成字段，主题想换直接改两色
    s.rowAltBg = Color::lerp(t.surface, t.controlHover, 0.35f);
    s.rowHover = t.controlHover;
    s.rowSelected = t.selection;
    s.rowCurrent = Color::lerp(t.controlHover, t.accent, 0.18f);
    s.gridLine = t.border;
    s.text = t.textPrimary;
    s.textDisabled = t.textDisabled;
    s.chevron = t.textSecondary;
    s.chevronSelected = t.textPrimary;
    s.treeLine = t.borderStrong;
    s.dropBg = withAlpha(t.accent, 44);
    s.dropBorder = t.accent;
    s.dropLine = t.accent;
    s.rubberBg = withAlpha(t.accent, 36);
    s.rubberBorder = t.accent;
    s.hover = hoverMotion(t);
    s.expand = Motion{t.motionNormalMs + 30, ease::outCubic()};
    s.drop = Motion{t.motionFastMs, t.motionStandard};
    return s;
}

ItemViewStyle resolveItemView(const Theme& t) {
    ItemViewStyle s;
    // 中性基线：表头比面板稍亮一档、行底透明（露出滚动视图底板），两控件都适用
    s.headerBg = t.surfaceAlt;
    s.headerBottomLine = t.borderStrong;
    s.headerDivider = t.border;
    s.headerText = t.textSecondary;
    s.sortArrow = t.textSecondary;
    s.rowBg = Color(0, 0, 0, 0);
    s.rowAlt = Color::lerp(t.surface, t.controlHover, 0.35f);
    s.rowHover = t.controlHover;
    s.rowSelected = t.selection;
    s.rowCurrent = Color::lerp(t.controlHover, t.accent, 0.18f);
    s.gridLine = t.border;
    s.text = t.textPrimary;
    s.textDisabled = t.textDisabled;
    s.hover = hoverMotion(t);
    s.selection = Motion{t.motionNormalMs, t.motionStandard};
    s.sort = Motion{t.motionNormalMs, t.motionStandard};
    return s;
}

void applyItemView(TreeViewStyle& s, const ItemViewStyle& iv) {
    s.headerBg = iv.headerBg;
    s.headerBorderStrong = iv.headerBottomLine;
    s.headerBorder = iv.headerDivider;
    s.headerText = iv.headerText;
    s.sortArrow = iv.sortArrow;
    s.rowBg = iv.rowBg;
    s.rowAltBg = iv.rowAlt;
    s.rowHover = iv.rowHover;
    s.rowSelected = iv.rowSelected;
    s.rowCurrent = iv.rowCurrent;
    s.gridLine = iv.gridLine;
    s.text = iv.text;
    s.textDisabled = iv.textDisabled;
    if (iv.headerShape) s.headerShape = iv.headerShape;
    if (iv.rowShape) s.rowShape = iv.rowShape;
    if (iv.decor) s.decor = iv.decor;
}

void applyItemView(TableViewStyle& s, const ItemViewStyle& iv) {
    s.headerBg = iv.headerBg;
    s.headerBottomLine = iv.headerBottomLine;
    s.headerDivider = iv.headerDivider;
    s.headerText = iv.headerText;
    s.sortArrow = iv.sortArrow;
    s.rowAlt = iv.rowAlt;
    s.rowHover = iv.rowHover;
    s.rowSelected = iv.rowSelected;
    s.gridLine = iv.gridLine;
    s.text = iv.text;
    s.textDisabled = iv.textDisabled;
    if (iv.headerShape) s.headerShape = iv.headerShape;
    if (iv.rowShape) s.rowShape = iv.rowShape;
    if (iv.decor) s.decor = iv.decor;
}
TableViewStyle resolveTableView(const Theme& t) {
    TableViewStyle s;
    s.headerBg = t.surfaceAlt;
    s.headerText = t.textSecondary;
    s.headerBottomLine = t.borderStrong;
    s.headerDivider = t.border;
    s.sortArrow = t.accent;
    s.filterIcon = t.textSecondary;
    s.filterIconHot = t.textPrimary;
    s.filterIconActive = t.accent;
    s.filterGlyph = t.textOnAccent;
    s.filterBgHover = t.controlHover;
    s.rowSelected = t.selection;
    s.rowAlt = Color::lerp(t.surface, t.controlHover, 0.35f);
    s.rowHover = t.controlHover;
    s.cellSelected = t.selection;
    s.gridLine = t.border;
    s.text = t.textPrimary;
    s.textDisabled = t.textDisabled;
    s.dot = t.accent;
    s.badge = t.accent;
    s.badgeDisabled = t.border;
    s.badgeText = t.textOnAccent;
    s.hover = hoverMotion(t);
    s.sort = Motion{t.motionNormalMs, t.motionStandard};
    s.selection = Motion{t.motionNormalMs, t.motionStandard};
    return s;
}

DockStyle resolveDock(const Theme& t) {
    DockStyle s;
    s.frameBg = t.surface;
    s.frameBorder = t.border;
    s.frameRadius = 5;   // 设备像素，与 kFrameRadius 一致
    s.frameBorderWidth = 1;
    s.titleBg = t.surfaceAlt;
    s.titleDivider = t.border;
    s.titleBottomLine = t.border;
    s.tabHover = t.controlHover;
    s.tabIndicator = t.accent;
    s.tabText = t.textPrimary;
    s.tabTextActive = t.accent;
    s.tabIcon = t.textPrimary;
    s.tabIconActive = t.accent;
    s.buttonHover = t.controlHover;
    s.buttonCloseHover = t.danger;
    s.buttonGlyph = t.textSecondary;
    s.buttonGlyphOnClose = Color(255, 255, 255, 255);
    s.scrollArrow = t.textSecondary;
    s.scrollArrowDisabled = t.textDisabled;
    s.scrollArrowHover = t.controlHover;
    s.insertLine = withAlpha(t.accent, 230);
    s.dropSlotFill = withAlpha(t.accent, 26);
    s.dropSlotEdge = withAlpha(t.accent, 140);
    // 落点预览：命中格 24% 底 / 95% 边，未命中 12% 底 / 50% 边（与 PipeUI 三档浓度一致）
    s.previewLitBg = withAlpha(t.accent, static_cast<int>(255 * 0.24f + 0.5f));
    s.previewIdleBg = withAlpha(t.textSecondary, static_cast<int>(255 * 0.12f + 0.5f));
    s.previewLitEdge = withAlpha(t.accent, static_cast<int>(255 * 0.95f + 0.5f));
    s.previewIdleEdge = withAlpha(t.textSecondary, static_cast<int>(255 * 0.50f + 0.5f));
    s.previewLitGlyph = withAlpha(t.accent, static_cast<int>(255 * 0.90f + 0.5f));
    s.previewIdleGlyph = withAlpha(t.textSecondary, static_cast<int>(255 * 0.52f + 0.5f));
    s.snapFill = withAlpha(t.accent, 36);
    s.snapEdge = withAlpha(t.accent, 179);
    s.railBg = t.surfaceAlt;
    s.railEdge = t.border;
    s.railCellHover = t.controlHover;
    s.railIcon = t.textSecondary;
    s.railText = t.textPrimary;
    s.railActiveBar = t.accent;
    s.flyoutBg = t.surface;
    s.flyoutBorder = t.border;
    s.flyoutHeaderBg = t.surfaceAlt;
    s.flyoutHeaderText = t.textPrimary;
    s.emptyBg = t.surface;
    s.emptyText = t.textDisabled;
    s.floatTitleBg = t.surfaceAlt;
    s.floatTitleText = t.textPrimary;
    s.floatBorder = t.border;
    s.floatButtonHover = t.controlHover;
    s.windowBg = t.windowBackground;
    s.hover = hoverMotion(t);
    s.tab = hoverMotion(t);
    s.drop = Motion{t.motionNormalMs, t.motionEnter};
    return s;
}

// 浮层卡片默认值 = 三个控件此前的字面量，逐像素等价：
//   对话框：卡片 = surfaceAlt / border / borderWidth / radius，阴影 0,0,0,90 外扩 2 右移 0 下移 4
//   提示气泡：卡片 = surfaceAlt / border / 1px，半径 6，阴影同色但只有 1px 偏移
//   toast：卡片 = surfaceAlt / borderStrong，半径 radiusSmall + 2
OverlayStyle resolveOverlay(const Theme& t) {
    OverlayStyle s;
    s.cardBg = t.surfaceAlt;
    s.cardBorder = t.border;
    // 对话框照 PipeUI Dialog / FramelessWindow：正文 backgroundColorMain1（= surface），
    // 标题栏 backgroundColorMain2 再提一档（= surfaceAlt）；toast 继续吃 cardBg。
    s.dialogBg = t.surface;
    s.dialogHeaderBg = t.surfaceAlt;
    s.text = t.textPrimary;
    s.textMuted = t.textSecondary;
    s.borderWidth = t.borderWidth;

    s.dialogRadius = t.radius;
    s.tooltipRadius = 6;
    s.toastRadius = t.radiusSmall + 2;

    // 对话框的阴影原本是"左 -2、下 +4、宽高 +4"，也就是 pad=2、dy=2；
    // 提示气泡是 pad=0、dy=1。这里取对话框口径，气泡自己用 shadowPad=0 覆盖。
    s.shadow = Color(0, 0, 0, 90);
    s.shadowPad = 2;
    s.shadowDx = 0;
    s.shadowDy = 2;
    s.enter = motion(t.motionEnterMs, t.motionEnter);
    s.leave = motion(t.motionExitMs, t.motionExit);
    s.dialogShadowBlur = t.dialogShadowBlur;
    s.dialogBackdropBlur = t.dialogBackdropBlur;

    s.scrim = t.overlay;
    s.titleText = t.textPrimary;
    // PipeUI TitleBarButton：常态图标 iconColor，hover 整格 danger 底 + 前景色（白）图标
    s.closeHoverBg = t.danger;
    s.closeGlyph = t.textSecondary;
    s.closeGlyphHover = t.textOnAccent;
    s.headerLine = withAlpha(t.border, 0.85f);
    s.footerLine = t.border;
    s.footerSeparator = false;

    s.toastBorder = t.borderStrong;
    s.toastInfo = t.accent;
    s.toastSuccess = t.success;
    s.toastWarning = t.warning;
    s.toastError = t.danger;
    s.toastStripe = 3;
    s.toastStripeInset = 8;
    s.toastGap = 8;

    return s;
}

} // namespace nui



#include "nakedui/theme/style.h"

#include "nakedui/core/color_util.h"

#include <algorithm>

namespace nui {

ButtonStyle resolveButton(const Theme& t, ButtonVariant v) {
    ButtonStyle s;
    s.radius = t.radiusSmall + 2;
    s.padX = t.padX;
    s.padY = t.padY;
    s.borderWidth = t.borderWidth;
    s.fontPt = t.fontNormal;
    s.hoverMs = t.motionFastMs;
    s.hoverEasing = t.motionStandard;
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
    s.accent = t.accent;
    if (look == GroupBoxLook::Card) {
        s.background = t.surface;
        s.bandBackground = t.surfaceAlt;
        s.title = t.textPrimary;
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
    s.boxSize = 14;
    s.radius = (t.radiusSmall >= 6 ? 4 : 3);  // 工业主题方一点，现代主题圆一点
    s.gap = t.padX;
    s.fontPt = t.fontNormal;
    s.borderWidth = t.borderWidth;
    s.hoverMs = 90;
    s.checkMs = 120;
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
    s.popupBg = t.surfaceAlt;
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
    s.hoverMs = 90;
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
    return s;
}

RibbonStyle resolveRibbon(const Theme& t, RibbonDensity density) {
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
    s.popupBg = t.surfaceAlt;
    s.popupBorder = t.border;
    s.chipBgHover = t.controlHover;

    // ---- 几何一律由 resolveRibbonMetrics 现算（PipeUI RibbonMetrics 的逐条移植）----
    //   style 里只留字体与几个"口径"输入；真几何按运行时字高算，换字号/换 DPI 都不失真。
    const RibbonMetrics m = resolveRibbonMetrics(t, s, density, true, 16, 19, 1.f);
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

    // 页签条：页签字号单独派生（默认比正文大 2 号），页签高按"页签字高 / controlHeightMedium
    // 二者取大 + 整档 spacing"，条高 = 页签高 + 整档 spacing —— 页签文字变大后条子同步长高，
    // 页签条右侧的 QAT / 搜索 / 折叠按钮取 controlSide = 页签高 - spacing，与条子一起变大。
    const int tfh = tabFontHeight > 0 ? tabFontHeight : std::max(fontHeight, D(s.controlSmall));
    m.tabHeight = std::max(D(s.controlMedium), tfh) + sp;
    m.tabBarHeight = m.tabHeight + sp;
    m.tabTextPadX = D(9);
    m.tabMinWidth = D(42);
    // QAT / 搜索 / 折叠按钮：跟着条高一起长，但比"条高 - 半档"再收 3dp ——
    // 和页签同高时这几个方按钮显得比页签还重，收一点之后页签才是主角。
    m.controlSide = std::max(D(18), m.tabHeight - sp / 2 - D(1));
    m.tabIcon = std::max(D(14), m.controlSide - D(7));

    // 项：图标三档 → 按钮三档
    m.smallRowHeight = std::max(D(s.controlSmall), fontHeight + D(6));
    // 大图标再大一档：PipeUI 的 28 是按 100% 定的，放到 125% 的屏幕上大按钮里
    // "图标四周一圈空"特别明显（组面板高度够、图标偏小）。放大后按钮宽跟着走
    // （largeButtonWidth = 图标 + 4 档 spacing），一次改动同时满足"图标更大 / 按钮更宽"。
    // 大图标：PipeUI 是 28/30（100%），我们这里仍比它大一圈，但不再一路放大 ——
    // 大按钮高 = 图标 + 文字两行，图标每大 4px，整个功能区就高 4px，三行档尤其明显。
    // 38 → 35 是"图标看着还够大、页高收回来 3px"的那个点。
    const int largeIconBase = std::max(D(35), D(s.iconMedium) + sp / 2 + D(9));
    m.largeIcon = density == RibbonDensity::Normal ? std::max(D(28), largeIconBase - D(4)) : largeIconBase;
    m.mediumIcon = std::max(D(20), (m.largeIcon + D(s.iconSmall)) / 2);
    m.smallIcon = std::max(D(s.iconSmall), D(16));
    m.largeButtonWidth = m.largeIcon + sp * 4 + D(2);
    m.mediumButtonWidth = m.mediumIcon + sp * 3;
    m.largeTextLines = density == RibbonDensity::Normal ? 1 : std::max(1, s.largeTextLines);
    m.largeTextGap = D(3);
    m.smallTextPad = sp / 2;
    m.minSmallWidth = D(40);

    m.largeButtonHeight = m.largeTextLines > 0
                              ? m.largeIcon + m.largeTextGap + lineSpacing * m.largeTextLines + D(5)
                              : m.largeIcon + D(5);
    m.groupTitleHeight = (density == RibbonDensity::Compact || !showTitles)
                             ? 0
                             : fontHeight + (density == RibbonDensity::Normal ? D(1) : D(2));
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
    // 组启动器（右下角那个小箭头）：太小的话 45° 斜杆和箭嘴挤在一起就成了一团，
    // 给到 12dp 起、随字高走
    m.launcherSize = std::max(D(12), fontHeight / 2 + D(6));
    m.popupPadding = sp;
    m.flowGroupPadding = sp / 2;
    (void)t;
    return m;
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
    s.overflowWidth = 22;
    s.textUnderExtra = 14;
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
    s.hoverMs = t.motionFastMs;
    s.animMs = 140;
    return s;
}

SliderStyle resolveSlider(const Theme& t) {
    SliderStyle s;
    s.track = t.track;
    s.filled = t.accent;
    s.knob = t.knob;
    s.disabled = t.textDisabled;
    s.focusRing = t.focusRing;
    s.trackHeight = 5;
    s.knobRadius = 9;
    s.ringWidth = t.focusRingWidth;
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
    return s;
}


MenuStyle resolveMenu(const Theme& t) {
    MenuStyle s;
    s.background = t.surfaceAlt;
    s.border = t.border;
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
    s.radius = t.radius - 1;
    s.thumbRadius = t.radius - 2;
    s.padX = 10;
    s.fontPt = t.fontNormal;
    s.borderWidth = t.borderWidth;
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
    s.fontSize = std::max(8, t.fontNormal - 1);
    s.iconSize = 12;
    s.radius = 4;
    s.overflowWidth = 22;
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
    s.gap = 10;
    s.fontPt = std::max(8, t.fontNormal - 1);
    s.borderWidth = t.borderWidth;
    return s;
}

} // namespace nui



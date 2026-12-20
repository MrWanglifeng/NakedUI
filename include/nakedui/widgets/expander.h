// NakedUI - 折叠段落（Expander）与手风琴（AccordionMenu）
//
// Expander 就是"能收起的 GroupBox"：标题带右侧多一个折叠箭头，点标题带 / 空格 / 回车切换，
// 收起时只剩标题带（Card 外观下整张卡都是标题带，标题垂直居中），内容整棵子树隐藏。
// 外观直接复用 GroupBox 的 Frame / Card 两套 token，不另开一套折叠头样式。
//
// AccordionMenu 是一列 Expander 段：默认一次只展开一段（点另一段会自动收起前一段），
// 关掉 autoCollapse 后可以多段同时展开，expandedSection() 返回最后展开的那段。
// 段的高度各自按 sizeHint 摆，剩余空间留白 —— 不做"段被拉高"的均分。
#pragma once

#include "nakedui/graphics/icon.h"
#include "nakedui/widgets/groupbox.h"

#include <string>
#include <vector>

namespace nui {

class Button;
class Popover;

class Expander : public GroupBox {
public:
    explicit Expander(Widget* parent = nullptr);
    Expander(std::string title, Widget* parent = nullptr);

    bool isExpanded() const { return expanded_; }
    void setExpanded(bool on);
    void toggleExpanded() { setExpanded(!expanded_); }
    // 展开态变化后才新增的内容部件也要立刻跟随当前显隐状态，
    // 否则收起段里的新控件会留在可见状态并画到段落外面。
    void addContentWidget(Widget* widget, int stretch = 0) override;

    // 标题右侧的折叠箭头（默认显示）。关掉后只能靠代码 / 键盘切换。
    bool isChevronVisible() const { return chevronVisible_; }
    void setChevronVisible(bool on);

    // 标题左侧的段图标（PipeUI AccordionMenu 的 setSectionIcon）。None = 只显示文字。
    IconId headerIcon() const { return headerIcon_; }
    void setHeaderIcon(IconId icon);
    // 图标边长（逻辑像素），默认 14；传 0 等于不显示图标。
    int headerIconSize() const { return headerIconSize_; }
    void setHeaderIconSize(int dpSize);

    // 行反馈（hover / 按下那条提亮）的圆角（逻辑像素）；负值 = 跟卡片圆角走。
    int headerHighlightRadius() const { return headerRadius_; }
    void setHeaderHighlightRadius(int dpRadius);
    // 段标题字体（手风琴折叠栏）：标题字号 / 加粗覆盖，0 = 跟随样式。
    void setTitleFontPointSize(int pointSize);
    void setTitleBold(bool on);

// 本段与下一段之间的间距（dp），手风琴按 sectionSpacing 注入，用于 Flat 行反馈上下等距。
    void setHeaderHighlightSpacingAfterDp(int dp) { headerHighlightSpacingAfterDp_ = std::max(0, dp); }

    // 行 hover 进度 0..1（Flat 外观下由它驱动整行底色 / 文字提亮；动画 140ms outCubic）。
    float headerHoverProgress() const { return hover01_; }
    // 折叠箭头旋转进度 0..1：0 = 朝右（收起，PipeUI 的 ›），1 = 朝下（展开，⌄）。
    float chevronProgress() const { return chevron01_; }

    // 标题带（可点区域）的高度（设备像素），供宿主对齐。
    int headerHeightPx() const;

    // 内容区左侧额外缩进（逻辑像素）。手风琴的 Flat 段用它把子项排到段标题右侧的层级上。
    int contentIndent() const { return contentIndent_; }
    void setContentIndent(int dpIndent);

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

    void setGeometry(const Rect& r) override;
    void paint(Canvas& c) override;
    bool animate(double dtMs) override;

    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    void leaveEvent() override;
    bool keyPressEvent(KeyEvent& e) override;
    bool acceptsFocus() const override { return true; }
    void focusInEvent() override;
    void focusOutEvent() override;
    bool focusGlow(FocusGlowSpec& out) const override;
    int shadowExtent() const override { return dp(10); }

    // 展开 / 收起完成（收起时内容已隐藏、尺寸提示已变）
    Signal<bool> expandedChanged;

protected:
    // 收起时整张卡都是标题带
    int paintBandHeightPx() const override;
    int titleTrailingRoomPx() const override;
    int titleLeadingRoomPx() const override;
    float headerHighlight01() const override;
    int headerHighlightHeightPx() const override;
    int headerHighlightRadiusDp() const override;
    int contentLeftIndentPx() const override;
    bool groupMinHeightFloor() const override;
    bool headerHighlightPressed() const override;
    int headerHighlightInsetPx() const override;
    int headerHighlightSpacingAfterDp() const override;
    int headerContentOffsetYPx() const override;

private:
    bool hitHeader(const Point& p) const;
    void applyContentVisibility();
    void updateAnimationClip();
    void animateHoverTo(float target);
    void animateChevronTo(float target);
    int collapsedHeightPx() const;
    int iconGlyphPx() const;
    Rect iconRect() const;

    bool expanded_ = true;
    float reveal_ = 1.f;
    float transitionFrom_ = 1.f;
    float transitionTime_ = 0.f;
    bool chevronVisible_ = true;
    bool pressed_ = false;
    bool hovered_ = false;
    float hover01_ = 0.f;    // Flat 行 hover 动画进度（PipeUI 140ms OutCubic）
    float chevron01_ = 1.f;  // 箭头旋转 0..1（PipeUI 180ms OutCubic）
    IconId headerIcon_ = IconId::None;
    int headerIconSize_ = 14;
    int headerRadius_ = -1;
    int headerHighlightSpacingAfterDp_ = 0;
    int contentIndent_ = 0;
    int titleFontPt_ = 0;      // 0 = 跟随样式
    int titleBold_ = -1;       // -1 = 跟随样式
};

class AccordionMenu : public Widget {
public:
    // 三档密度（对齐 PipeUI：行高 / 内容留白 / 段间距 / 图标联动）。
    // Normal 就是逐个字段的默认值，所以切回 Normal 等于恢复原观感。
    enum class Density { Compact, Normal, Comfortable };

    explicit AccordionMenu(Widget* parent = nullptr);
    ~AccordionMenu() override;

    void setTitle(std::string title);
    const std::string& title() const { return title_; }
    // 顶部标题栏左侧的身份图标（PipeUI AccordionMenu 的 HeaderBar titleIcon，18dp）。
    IconId titleIcon() const { return titleIcon_; }
    void setTitleIcon(IconId icon);
    // 标题栏（标题 + 图标 + 右侧折叠键）占的高度（设备像素）；都没设时为 0。
    int titleBarHeightPx() const;
    Button* addSectionAction(int index, std::string text, std::function<void()> action = {});
    // 追加一段，返回索引。第一段默认展开，其余默认收起。
    int addSection(std::string title);
    void clearSections();

    int sectionCount() const { return static_cast<int>(sections_.size()); }
    Expander* section(int index) const;
    std::string sectionTitle(int index) const;
    void setSectionTitle(int index, std::string title);

    // 段标题左侧图标（PipeUI AccordionMenu::setSectionIcon）。None 表示只显示文字。
    IconId sectionIcon(int index) const;
    void setSectionIcon(int index, IconId icon);
    // 段图标边长（逻辑像素）；0 = 隐藏全部段图标。默认 22。
    int sectionIconSize() const { return sectionIconSize_; }
    void setSectionIconSize(int dpSize);

    // ---- 折叠栏 / 内部菜单项字号（point size）----
    // 折叠栏（段标题）加粗，字号默认 = theme().fontNormal + 2；内部菜单项不加粗，字号比折叠栏小 2。
    // 传 0 恢复跟随主题默认；显式设置后所有段标题与 addSectionAction 生成的菜单项同步更新。
    int sectionFontSize() const;
    void setSectionFontSize(int pointSize);
    int itemFontSize() const;

    // 段外观。默认 Flat：一列段共用一块底板，段标题是平铺行 + 通长分割线
    // （PipeUI AccordionMenu 的形状）。Frame 塞进表单里用；Card 是每段各自一张卡。
    GroupBoxLook sectionLook() const { return sectionLook_; }
    void setSectionLook(GroupBoxLook look);

    // -1 = 全部收起；多段同开时返回最后展开的那段。
    int expandedSection() const { return expandedSection_; }
    void setExpandedSection(int index);

    // 真手风琴（默认 true）：展开一段就收起其他段。
    bool isAutoCollapseSections() const { return autoCollapse_; }
    void setAutoCollapseSections(bool on);

    int sectionSpacing() const { return sectionSpacing_; }
    void setSectionSpacing(int dp);

    // ---- 密度 / 行底色 / 分割线（对齐 PipeUI AccordionMenu）----
    Density density() const { return density_; }
    // 一次性改标题带高度、内容留白、段间距、图标尺寸；之后单独设过的值会被覆盖。
    void setDensity(Density d);

    // 段标题带的行底色圆角（逻辑像素），默认 6；负值 = 跟卡片圆角走。
    int itemCornerRadius() const { return itemCornerRadius_; }
    void setItemCornerRadius(int dpRadius);

    // 顶级段之间的通长 1px 分割线（画在段间距的中线上），默认显示。
    bool isSectionSeparatorsVisible() const { return sectionSeparators_; }
    void setSectionSeparatorsVisible(bool on);

    // ---- 窄轨折叠（PipeUI 的 collapsed rail）----
    // 收起后整列缩成图标轨：段标题退化成图标钮、内容全部隐藏。
    // 窄轨下点击图标不再自动展开整列，而是用弹出面板显示该段的内容；
    // 宽度不会自己改（布局会覆盖），宿主要按 railWidth() 同步宽度，
    // collapsedChanged 用来通知宿主。
    bool isCollapsed() const { return collapsed_; }
    void setCollapsed(bool on);
    // 收窄轨的宽度（逻辑像素）：图标 + 左右留白。
    int railWidth() const;
    float railProgress() const { return railProgress_; }   // 0 = 展开宽，1 = 窄轨（驱动宿主联动动画）

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

    void resizeEvent(const Size& oldSize) override;
    void notifyStyleChanged() override;
    void paint(Canvas& c) override;
    bool animate(double dtMs) override;
    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    void leaveEvent() override;

    // 展开段变化时发一次；-1 表示全收
    bool acceptsFocus() const override { return collapsed_; }
    bool keyPressEvent(KeyEvent& e) override;
    void focusInEvent() override;
    void focusOutEvent() override { update(); }
    bool focusGlow(FocusGlowSpec& out) const override;
    int shadowExtent() const override { return dp(10); }
    Signal<int> expandedSectionChanged;
    // 窄轨状态变化
    Signal<bool> collapsedChanged;

private:
    friend class Expander;
    int indexOf(const Expander* who) const;
    void onSectionToggled(Expander* who, bool on);
    void reflow();
    void applySectionStyle();
    void applySectionFonts();
    void applyRailState();
    bool activateRailSection(int index, bool keyboard);
    bool showRailPopup(int index);
    void restoreRailPopup();
    void closeRailPopup();
    int nextRailSection(int index, int direction) const;
    bool hasHeader() const;
    int titleHeight() const;
    int listPadPx() const;
    Rect toggleRect() const;
    void paintHeader(Canvas& c);
    Rect railRowRect(int index) const;
    Rect railButtonRect(int index) const;
    int railRowAt(const Point& p) const;

    std::vector<Expander*> sections_;
    std::string title_;
    IconId titleIcon_ = IconId::None;
    bool toggleHover_ = false;
    bool togglePressed_ = false;
    float toggleHover01_ = 0.f;
    float railHover01_ = 0.f;
    int headerHeight_ = 36;   // dp，随密度（PipeUI headerHeight 30/36/42）
    int pagePad_ = 8;         // dp，段列表上下留白（PipeUI pagePad 6/8/10）
    int headerPad_ = 12;      // dp，标题栏左右留白（PipeUI pagePad + 4）
    int expandedSection_ = -1;
    bool autoCollapse_ = true;
    bool syncing_ = false;
    int sectionSpacing_ = 3;
    int sectionIconSize_ = 22;
    int sectionFontSize_ = 0;   // 0 = 跟随主题（fontNormal + 2）
    int itemCornerRadius_ = 6;
    bool sectionSeparators_ = true;
    Density density_ = Density::Normal;
    bool collapsed_ = false;
    float railProgress_ = 0.f;
    float railFrom_ = 0.f;
    float railTime_ = 0.f;
    bool railPressed_ = false;
    int railHover_ = -1;
    int railPressedIndex_ = -1;
    int railCurrent_ = -1;
    GroupBoxLook sectionLook_ = GroupBoxLook::Flat;

    // 窄轨弹出面板：打开期间把对应段的内容控件临时托管到弹出面板里，
    // 关闭时按原顺序和 stretch 迁回 Expander，保证控件状态/信号不丢。
    struct RailPopupItem {
        Widget* widget = nullptr;
        Guard guard;
        int stretch = 0;
    };
    struct RailPopupState {
        bool active = false;
        Popover* popover = nullptr;
        Guard popoverGuard;
        Widget* panel = nullptr;
        Guard panelGuard;
        int sectionIndex = -1;
        std::vector<RailPopupItem> items;
    };
    RailPopupState railPopup_;
};

} // namespace nui


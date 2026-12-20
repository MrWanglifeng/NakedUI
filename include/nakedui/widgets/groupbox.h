// NakedUI - 分组框（带标题的内容容器）
//
// 一个控件、两种外观（GroupBoxLook）：
//   Frame —— 经典分组框：只有描边，标题在框内左上，底板透明；
//   Card  —— 卡片分组框：底板 + 顶部标题带 + 左侧强调条 + 外框。
// Card 就是 PipeUI 里 CardGroupBox 的对应物，`CardGroupBox` 子类把外观固定成它，
// 其余 API（title / accentVisible / contentPadding / contentRect / addContentWidget）完全一致。
//
// 内容加到 contentLayout()（即 layout()）里；不要自己再 setLayout 覆盖。
// 标题带高度由字体行高实测得出，内容区的上边距会自动跳过它 —— 内容不会压在标题上。
#pragma once

#include "nakedui/theme/style.h"
#include "nakedui/core/widget.h"

#include <string>

namespace nui {

class GroupBox : public Widget {
public:
    explicit GroupBox(Widget* parent = nullptr);
    GroupBox(std::string title, Widget* parent = nullptr);

    // ---- 外观 ----
    GroupBoxLook look() const { return look_; }
    void setLook(GroupBoxLook look);
    // Card / Flat 都是"标题带在上、内容在下"的带式结构（Frame 是标题落在描边框内）。
    // Flat 只是不画底板/描边/强调条，骨架与 Card 完全相同 —— 折叠件靠它统一算高度。
    bool isBanded() const { return look_ != GroupBoxLook::Frame; }

    const std::string& title() const { return title_; }
    void setTitle(std::string text);

    // 标题带左侧的强调竖条（仅 Card 生效，默认显示）
    bool isAccentVisible() const { return accentVisible_; }
    void setAccentVisible(bool on);

    // ---- 内容区 ----
    // 留白（逻辑像素）；-1 表示跟随样式（默认 10）。
    // 设为 0 时内容可以铺满卡片，此时子控件应自己按 contentRadius() 裁圆角。
    int contentPadding() const;
    void setContentPadding(int padding);

    // 内容区可用矩形（本控件坐标）与对应内圆角，供自绘子控件对齐卡片外形。
    Rect contentRect() const;
    int contentRadius() const;

    // 内容布局：往里加控件。等价于 layout()，只是为了和 CardGroupBox 的用法对齐。
    Layout* contentLayout() const;
    virtual void addContentWidget(Widget* widget, int stretch = 0);

    // ---- 样式 ----
    // 显式样式覆盖（优先级高于主题解析）
    void setStyle(const GroupBoxStyle& s);
    const GroupBoxStyle& style() const;
    void notifyStyleChanged() override;

    // 标题带固定高度（逻辑像素），0 = 自动（标题行 + 上下留白）。
    // 手风琴的三档密度用它，宿主要精确对齐标题带时也能用。
    void setBandHeight(int dpHeight);
    int bandHeightDp() const { return bandHeightDp_; }

    // 标题左右留白（逻辑像素）；负值（默认）= 跟随样式 titlePadX。
    // 手风琴段按 PipeUI 的三档密度给（hpad + pagePad = 18 / 16 / 14），标题文字起点才对得上。
    void setTitlePadX(int dpPad);
    int titlePadX() const { return titlePadXDp_ >= 0 ? titlePadXDp_ : style().titlePadX; }

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

    void paint(Canvas& c) override;
    void setGeometry(const Rect& r) override;

    Signal<> titleChanged;

protected:
    int titleRowHeight() const;    // 标题一行的高度（设备像素）
    int bandHeightPx() const;      // 标题区总高：Card = 标题行 + 上下留白；Frame = 标题行
    int contentPadPx() const;
    // 标题字体覆盖（点字号 > 0 生效；bold < 0 表示跟随样式）。手风琴用它把段标题加粗放大。
    void setTitleFontOverride(int pointSize, int bold);
    // 绘制时标题带占的高度。Expander 收起时让整张卡都是标题带（标题垂直居中）。
    virtual int paintBandHeightPx() const { return bandHeightPx(); }
    // 标题右侧要给别的元素留出的宽度（设备像素）。Expander 的折叠箭头占这里。
    virtual int titleTrailingRoomPx() const { return 0; }
    // 标题左侧要多让出的宽度（设备像素）。Expander 的段图标占这里。
    virtual int titleLeadingRoomPx() const { return 0; }
    // 标题带的 hover/按下高亮 0..1（Card 外观）。Expander 用来做行反馈。
    virtual float headerHighlight01() const { return 0.f; }
    virtual int headerHighlightHeightPx() const { return 0; }
    // 行反馈的圆角（逻辑像素）；-1 = 跟卡片圆角走。手风琴用它做 itemCornerRadius。
    virtual int headerHighlightRadiusDp() const { return -1; }
    // 行反馈是否处于按下态（Flat 用它换 pressed 层色，对齐 PipeUI main4）。
    virtual bool headerHighlightPressed() const { return false; }
    // Flat 行反馈左右内缩（设备像素）。手风琴用它做 fillHMargin = pagePad。
    virtual int headerHighlightInsetPx() const { return 0; }
    // Flat 行反馈所在段与下一段之间的间距（dp）；用于把 hover 底到上下两条段分隔线的距离算成相等。
    virtual int headerHighlightSpacingAfterDp() const { return 0; }
    // 标题带内容（文字/图标/箭头）整体垂直下移量（设备像素）。Flat 段因为分隔线居中基准
    // 比几何中心低 (线宽+段间距)/2，标题内容要跟着下移，才能和 hover 底片垂直居中。
    virtual int headerContentOffsetYPx() const { return 0; }
    // 内容区左侧额外缩进（设备像素）。手风琴的 Flat 段要给子项留出层级缩进。
    virtual int contentLeftIndentPx() const { return 0; }
    // 非动画/正常展开态才给空内容兜底 40dp 最小体高；Expander 折叠动画中途关掉它，
    // 否则高度会被兜底值卡在“一半”处、到动画末尾才跳到标题带高度。
    virtual bool groupMinHeightFloor() const { return true; }

private:
    bool updateContentMargins();   // 返回边距是否变了

    std::string title_;
    GroupBoxLook look_ = GroupBoxLook::Frame;
    bool accentVisible_ = true;
    int contentPadding_ = -1;
    int bandHeightDp_ = 0;   // 0 = 自动
    int titlePadXDp_ = -1;   // -1 = 跟随样式

    mutable GroupBoxStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;
    int titleFontPtOverride_ = 0;    // 0 = 跟随样式
    int titleBoldOverride_ = -1;     // -1 = 跟随样式

    // 标题行高缓存：按缩放比失效（窗口拖到另一块屏时 scaleFactor 会变）
    mutable int cachedTitleH_ = 0;
    mutable float cachedScale_ = -1.f;
};

// PipeUI CardGroupBox 的对应物：固定卡片外观的 GroupBox。构造即 Card。
class CardGroupBox : public GroupBox {
public:
    explicit CardGroupBox(Widget* parent = nullptr);
    CardGroupBox(std::string title, Widget* parent = nullptr);
};

} // namespace nui


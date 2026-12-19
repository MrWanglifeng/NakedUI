// NakedUI - 自绘标题栏（配合无边框窗口）
#pragma once

#include "nakedui/theme/style.h"
#include "nakedui/core/widget.h"
#include "nakedui/graphics/icon.h"
#include "nakedui/graphics/image.h"
#include "nakedui/widgets/image.h"

#include <string>
#include <vector>

namespace nui {

class TitleBarButton;

// 标题栏：左边标题文字，右边 最小化 / 最大化 / 关闭 三个按钮。
//
// 用法：
//     win->setFrameless(true);
//     auto* bar = new TitleBar(win->title(), win);
//     win->layout()->addWidget(bar);      // 放在竖排布局的第一个
//
// 行为：
//   · 按住非按钮区 → Window::startDrag()，走系统拖动循环：Aero Snap / 贴边 /
//     拖到顶部最大化 / 多屏拖动全部由系统完成，内核不掺和。
//   · 双击非按钮区 → 最大化/还原。
//   · 三个按钮会把自己的窗口矩形上报给窗口，平台层据此在 WM_NCHITTEST 里
//     返回 HTREDUCE / HTZOOM / HTCLOSE——Windows 11 的 Snap Layouts 浮窗
//     只认这个返回值，所以按钮必须"报坐标"，不能只在客户端里画。
//   · 平台层接管了按钮点击（Windows）时，本控件只负责 hover/press 视觉，
//     不再自己调 minimize/close，避免动作执行两次；平台层不接管时
//     （Android 等）由本控件执行。
class TitleBar : public Widget {
public:
    explicit TitleBar(const std::string& title = std::string(), Widget* parent = nullptr);

    void setTitle(const std::string& title);
    const std::string& title() const { return title_; }

    void setMinimizeVisible(bool on);
    void setMaximizeVisible(bool on);
    void setCloseVisible(bool on);

    // ---- 尺寸（产品口味差很多：有的要 40px 的条，有的要 28px 的细条）----
    // 全部按**逻辑像素**给，内部乘 DPI。0 表示用默认值。
    void setBarHeight(int logicalPx);    // 标题栏高度，默认 30dp
    void setButtonWidth(int logicalPx);  // 单个窗口按钮宽度，默认 38dp
    void setGlyphSize(int logicalPx);    // 图标格子边长，默认 16dp（内部对齐到偶数设备像素）
    void setGlyphStroke(float px);       // 图标线宽（设备像素），0 = 按格子的 1/10 自动
    // 标题对齐：默认靠左（贴着 leading 插槽）。
    // 置 true 时以**整条标题栏**为参考水平居中 —— 左上角有 QAT、右侧有系统按钮时，
    // 靠左的标题会整块偏到 QAT 右边去，看起来像"标题没归位"。
    // 居中后若与插槽相撞，自动夹回插槽之间的空档里，不会压到按钮。
    void setTitleCentered(bool on);
    bool isTitleCentered() const { return titleCentered_; }
    void resetMetrics();                 // 回到全部默认

    // ---- 插槽：标题栏里放自己的控件 ----
    //
    // 布局是一行：[左内边距][leading...][标题][弹性空白][trailing...][最小化][最大化][关闭]
    //
    // · leading 排在标题左边（返回按钮、应用图标、面包屑）
    // · trailing 排在窗口按钮左边（搜索框、头像菜单、设置按钮）
    // · 两者都**按控件自己的 sizeHint 取宽，不固定**：内容变大布局就跟着长，
    //   窗口不够宽时按可用空间截断，不会把标题挤没。
    // · 高度统一取控件内容的行长（居中），不会被拉成标题栏全高。
    // · 插槽里的控件是普通子控件：正常参与绘制、悬停、点击、焦点、样式。
    //   平台层会把它们的矩形从 caption 区里挖出来报 HTCLIENT，所以点得到。
    // · 弹性空白仍报 HTCAPTION 交给系统：拖动、双击最大化、贴边吸附照旧。
    //
    // 所有权：addChild 接管，removeSlotWidget 释放（调用方自己 delete）。
    void addLeadingWidget(Widget* w);
    // index = -1 追加在末尾；给 0 就插到最左边（trailing 的顺序是"先加的在左"，
    // 与窗口按钮那一侧相反，库侧统一按这个口径排）
    void addTrailingWidget(Widget* w, int index = -1);
    void removeSlotWidget(Widget* w);

    // 应用图标：在 leading 最前面插一个固定 dp20 的图片控件；空 ImageRef 等价 clearIcon。
    void setIcon(const ImageRef& img);
    void clearIcon();
    ImageRef icon() const { return icon_; }
    const std::vector<Widget*>& leadingWidgets() const { return leading_; }
    const std::vector<Widget*>& trailingWidgets() const { return trailing_; }

    // ---- "图标 + 文字"按钮（标题栏里最常加的那件东西）----
    // 一枚 TitleBarButton，高度自动取主题的 26dp 档（与快速访问栏齐平），
    // 宿主不用再 new Toolbar / setButtonStyle / setItemHeight / setOverflowEnabled。
    // leading = 排在标题左边；trailing = 排在窗口按钮左边。
    TitleBarButton* addTextButton(IconId icon, const std::string& text,
                                  const std::string& tip = std::string(), bool leading = false);
    // 只要图标的方按钮（设置、帮助、搜索那一类）
    TitleBarButton* addIconButton(IconId icon, const std::string& tip = std::string(),
                                  bool leading = false);

    int barHeight() const;
    int buttonWidth() const;

    void setStyle(const TitleBarStyle& s);
    const TitleBarStyle& style() const;
    void notifyStyleChanged() override;

    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    void paint(Canvas& c) override;
    void paintTree(Canvas& c) override;

    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    bool mouseDoubleClickEvent(MouseEvent& e) override;
    void leaveEvent() override;
    void resizeEvent(const Size& oldSize) override;
    bool focusGlow(FocusGlowSpec& out) const override;
    int shadowExtent() const override { return dp(10); }

private:
    enum class Btn { None, Minimize, Maximize, Close };

    Btn hitTest(const Point& p) const;
    Rect buttonRect(Btn b) const;
    // 插槽控件的可用高度：等于控件的标准行高，随主题/DPI 变
    int slotHeight() const;
    // 按当前宽度重排插槽控件（resize / 增删插槽 / 主题切换后调用）
    void layoutSlots();
    // 标题占的区域：leading 之后到 trailing 之前，中间全给它（带省略号）
    Rect titleRect() const;
    // 把三个按钮的窗口矩形交给平台层（NCHITTEST 用）；按钮不可见就交空矩形
    void syncCaptionRects();
    void perform(Btn b);
    void drawGlyph(Canvas& c, Btn b, const Rect& r, const Color& color);

    std::string title_;
    bool showMinimize_ = true;
    bool showMaximize_ = true;
    bool showClose_ = true;
    Btn hover_ = Btn::None;
    Btn lastHover_ = Btn::None;
    Btn pressed_ = Btn::None;
    float hover01_ = 0.f;   // 当前窗口按钮 hover 渐入系数（TitleBarStyle.hover）
    std::vector<Widget*> leading_;
    std::vector<Widget*> trailing_;
    // 应用图标控件（setIcon 懒建，clearIcon 销毁），始终在 leading 最前
    Image* iconWidget_ = nullptr;
    ImageRef icon_;
    // paint 里每次都会重报给平台层，用成员复用避免每帧分配
    std::vector<Rect> interactiveScratch_;

    // 尺寸覆盖（0 = 用默认值）。默认比"主题控件行高 + 8"矮一档，
    // 图标也比按钮里的文字小一档 —— 系统标题栏本来就该比正文控件更紧凑。
    int barHeightDp_ = 0;
    int buttonWidthDp_ = 0;
    int glyphSizeDp_ = 0;
    float glyphStrokePx_ = 0.f;
    bool titleCentered_ = false;

    mutable TitleBarStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;
};

} // namespace nui
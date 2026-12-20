// NakedUI - 侧边栏（Sidebar）
//
// PipeUI Sidebar 的对应物：外侧一条窄条（互斥图标按钮）+ 内侧内容区
// （顶部标题带 + 页面栈）。放在窗口一侧时它通栏，视觉上是窗口自己的左/右边界。
//
// 交互口径和 VS Code 的 activity bar / PipeUI Sidebar 完全一致：
//   点未选中的按钮 → 切那一页（收起态下顺带展开）
//   点当前按钮     → 收起（只剩窄条，按钮取消选中）
//   收起态点任意按钮 → 展开并切到那一页
//   标题带右侧的关闭键 → 收起，并发出 pageCloseRequested（想真删页就在槽里 removePage）
//
// 尺寸：宽度自己管。收起/展开是把**本控件宽度**动画到 (frameMargin*2 + 窄条) / (+ 内容宽)，
// 所以它适合直接摆在窗口或停靠窗里用 setGeometry 控制；放进 Layout 时只能吃到静态
// sizeHint（布局会按自己的分配覆盖每帧宽度，动画就看不见了）。
//
// 页面内容是普通 Widget，加进来后由 Sidebar 摆到内容区、跟着切页显示/隐藏。
#pragma once

#include "nakedui/graphics/icon.h"
#include "nakedui/graphics/path.h"
#include "nakedui/core/widget.h"
#include "nakedui/theme/style.h"

#include <memory>
#include <string>
#include <vector>

namespace nui {

class CommandGroup;
namespace detail { class PageSlide; }

class Sidebar : public Widget {
public:
    enum class Side { Left, Right };
    // 抓手绘制位置：Inside = 面板内部贴边；BorderMiddle = 骑在面板边框上（默认，
    // 与文件对话框分割器同款细线 + 三颗点胶囊）；Outside = 画在边框外侧；
    // None = 不绘制，但边框位置仍保留拖拽命中区。
    // Inside / Outside 退化为只画三颗点；所有模式都保持可拖动。
    enum class GripPlacement { Inside, BorderMiddle, Outside, None };

    explicit Sidebar(Widget* parent = nullptr);
    explicit Sidebar(Side side, Widget* parent = nullptr);
    ~Sidebar() override;

    // ---- 页面 ----
    int addPage(IconId icon, std::string title, Widget* content);
    int insertPage(int index, IconId icon, std::string title, Widget* content);
    // 摘走页面内容（所有权交回调用方），同时删掉这一页。
    Widget* takePage(int index);
    void removePage(int index);
    void clearPages();
    int pageCount() const { return static_cast<int>(pages_.size()); }

    int currentIndex() const { return currentIndex_; }
    void setCurrentIndex(int index);
    Widget* currentPage() const;
    Widget* pageAt(int index) const;

    std::string pageTitle(int index) const;
    void setPageTitle(int index, std::string title);
    IconId pageIcon(int index) const;
    void setPageIcon(int index, IconId icon);

    // ---- 收起 / 宽度 ----
    bool isCollapsed() const { return collapsed_; }
    void setCollapsed(bool collapsed);
    void toggleCollapsed() { setCollapsed(!collapsed_); }

    // 展开时给内容区的宽度。**单位历史遗留：设备像素**（与 sizeHint().w 同一坐标系），
    // 所以宿主以前要自己算 chrome = sizeHint().w - expandedWidth() 再减。
    // 新代码请用 setExpandedWidthDp / setExpandedTotalWidth，口径统一为 dp。
    int expandedWidth() const { return expandedWidth_; }
    void setExpandedWidth(int px);
    // 内容区宽（dp，库内乘一次缩放）
    void setExpandedWidthDp(int dp);
    // 展开时的**总宽**（dp，含窄条、抓手、外框留白）—— 宿主对齐版面时想说的是这个。
    // 以前只能自己算 chrome = sizeHint().w - expandedWidth() 再减，换个外框留白就错。
    void setExpandedTotalWidth(int totalDp);
    int expandedTotalWidth() const { return totalWidthFor(expandedWidth_); }
    void setWidthLimits(int minPx, int maxPx);

    int stripThickness() const;
    // 单位历史遗留：设备像素（窄条命令组的图标尺寸）。新代码用 setIconSizeDp。
    int iconSize() const { return iconSize_; }
    void setIconSize(int px);
    // 窄条图标边长（dp）
    void setIconSizeDp(int dp);

    // 窄条上的那一条命令组：切页按钮就是它的按钮（竖向、互斥、可滚动）。
    // 宿主可以直接拿它加自定义按钮 / 改间距，但它维护的是"页面按钮"这一组，
    // 改内容前先想清楚：Sidebar 每次增删页都会按 pages_ 重建它。
    CommandGroup* strip() const { return strip_; }

    // 第 index 枚页面按钮在 Sidebar 坐标系里的矩形（真几何来自窄条命令组）
    Rect pageButtonRect(int index) const { return buttonRect(index); }

    Side side() const { return side_; }
    void setSide(Side side);

    // 内侧（贴工作区那一侧）那条抓手：拖动改内容区宽度。
    // 绘制位置由 GripPlacement 控制；默认 BorderMiddle，骑着边框线与文件对话框的分割器同款。
    bool isResizable() const { return resizable_; }
    void setResizable(bool on);
    int gripWidth() const { return gripWidth_; }
    void setGripWidth(int dpWidth);
    GripPlacement gripPlacement() const { return gripPlacement_; }
    void setGripPlacement(GripPlacement placement);

    // ---- 外观 ----
    bool isPageHeaderVisible() const { return headerVisible_; }
    void setPageHeaderVisible(bool on);
    int pageHeaderHeight() const;                 // 返回实算高度
    void setPageHeaderHeight(int px);             // 0 = 自动
    bool isPageCloseVisible() const { return closeVisible_; }
    void setPageCloseVisible(bool on);

    bool isBorderVisible() const { return borderVisible_; }
    void setBorderVisible(bool on);
    // 只圆贴工作区那两个角（外框那一侧永远是直角），0 = 直角，负值 = 跟随主题 radius
    int cornerRadius() const { return cornerRadius_; }
    void setCornerRadius(int dpRadius);
    int frameMargin() const { return frameL_; }
    void setFrameMargin(int dpMargin);
    // 四边分开给（对齐 PipeUI 的 QMargins 口径）：外面贴窗口边缘那侧通常给 0，
    // 上下给一道缝，内侧留给抓手。
    void setFrameMargins(int dpLeft, int dpTop, int dpRight, int dpBottom);
    int frameMarginLeft() const { return frameL_; }
    int frameMarginTop() const { return frameT_; }
    int frameMarginRight() const { return frameR_; }
    int frameMarginBottom() const { return frameB_; }

    // ---- 外观（外观与对象分离：只持 Style，绘制端不反查主题）----
    void setStyle(const SidebarStyle& s);
    void clearStyle();
    bool hasExplicitStyle() const { return hasStyle_; }
    const SidebarStyle& style() const;

    // ---- 状态（index / collapsed / width 三项）----
    std::string saveState() const;
    bool restoreState(const std::string& state);

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

    void paint(Canvas& c) override;
    bool focusGlow(FocusGlowSpec& out) const override;
    int shadowExtent() const override { return dp(10); }
    void resizeEvent(const Size& oldSize) override;
    bool animate(double dtMs) override;
    void notifyStyleChanged() override;

    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    void leaveEvent() override;

    Signal<int> currentIndexChanged;
    Signal<bool> collapsedChanged;
    Signal<int> expandedWidthChanged;
    Signal<int> pageButtonClicked;
    Signal<int> pageCloseRequested;

private:
    struct Page {
        IconId icon = IconId::None;
        std::string title;
        Widget* content = nullptr;
    };

    // ---- 几何 ----
    Rect frameRect() const;
    Rect stripRect() const;
    Rect contentRect() const;
    Rect headerRect() const;
    Rect pageAreaRect() const;
    Rect buttonRect(int index) const;
    Rect closeButtonRect() const;
    Rect gripRect() const;
    Rect gripHitRect() const;
    int gripInsideExtent() const;
    int gripOutsideExtent() const;
    int buttonAt(const Point& p) const;
    int stripWidthPx() const;
    int radiusPx() const;   // cornerRadius_ 解析成设备像素（负值取主题 radius）
    int totalWidthFor(int contentWidth) const;
    int currentContentWidth() const;
    int headerHeightPx() const;

    // ---- 内部 ----
    void applyContentState();
    void updateChildGeometry();
    // 按 pages_ 重建窄条命令组（图标 / 选中态 / 尺寸都跟着刷新）
    void syncStrip();
    void onStripClicked(int index);
    void animateWidthTo(int targetTotal);
    void applyWidthNow(int totalWidth);
    void invalidatePaths();
    // 形状按"失效版本"缓存：几何/半径/换边一变就版本 +1，静态重绘不重建路径
    void buildShapes() const;
    void paintFrameBorder(Canvas& c);

    std::vector<Page> pages_;
    int currentIndex_ = -1;

    bool collapsed_ = false;
    int expandedWidth_ = 240;   // 逻辑像素
    int minExpandedWidth_ = 140;
    int maxExpandedWidth_ = 480;

    int iconSize_ = 18;
    Side side_ = Side::Left;
    bool resizable_ = true;
    GripPlacement gripPlacement_ = GripPlacement::BorderMiddle;
    bool headerVisible_ = true;
    bool closeVisible_ = true;
    bool borderVisible_ = true;
    int cornerRadius_ = -1;     // -1 = 跟随主题 radius
    int frameL_ = 0;            // 外框四边留白（逻辑像素）
    int frameT_ = 0;
    int frameR_ = 0;
    int frameB_ = 0;
    int gripWidth_ = 9;         // 抓手带宽（逻辑像素）：BorderMiddle 时一半在框内一半在框外

    int headerHeightOverride_ = 0;

    CommandGroup* strip_ = nullptr;
    std::unique_ptr<detail::PageSlide> pageSlide_;

    // 动画
    int animFrom_ = 0;
    int animTo_ = 0;
    float animT_ = 0.f;
    bool animating_ = false;

    // 交互
    bool hoverClose_ = false;
    bool hoverGrip_ = false;
    float close01_ = 0.f;   // 关闭键 hover 渐入（SidebarStyle.hover）
    float grip01_ = 0.f;    // 外侧抓手 hover 渐入（SidebarStyle.hover）
    bool draggingGrip_ = false;
    int dragStartX_ = 0;
    int dragStartWidth_ = 0;
    bool applyingGeometry_ = false;

    // 形状缓存（路径按"失效版本"缓存，静态重绘不重建几何）
    // 版本号之外还比对建路径时用到的几何输入：漏调 invalidatePaths() 的旧洞
    // （典型是 setCollapsed 改了 collapsed_ 却没作废）靠这一层兜住。
    mutable PathRef framePath_;
    mutable PathRef ringPath_;
    // 收起态：窄条自己就是那块面板，圆角长在靠工作区那一侧的两个角上。
    // 和展开面板的路径分开存 —— 两块几何本来就不是一回事，混用会画出"收不干净"的弧。
    mutable PathRef stripPanelPath_;
    mutable PathRef headerPath_;
    mutable int shapeVersion_ = 1;
    mutable int builtVersion_ = 0;
    mutable Rect builtFrame_;
    mutable Rect builtHeader_;
    mutable int builtRadius_ = -1;
    mutable Side builtSide_ = Side::Left;

    // 外观缓存
    mutable SidebarStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;
    void ensureStyle() const;
};

} // namespace nui

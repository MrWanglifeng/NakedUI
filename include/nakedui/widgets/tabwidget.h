// NakedUI - 标签页（自绘标签条 + 页面宿主）
#pragma once

#include "nakedui/graphics/icon.h"
#include "nakedui/theme/style.h"
#include "nakedui/core/widget.h"

#include <memory>
#include <string>
#include <vector>

namespace nui {
namespace detail { class PageSlide; }

// 标签页：一条自绘的标签条 + 一块页面区。
//
// 三条取舍（和 Table 是同一套思路，改之前先看 docs/DEVELOPMENT.md §4.8）：
//   1. **标签不建控件** —— 一个标签就是一次绘制 + 一个矩形命中。N 个标签是 N 个 rect，
//      不是 N 个 Button；没有 N 个 hover 动画在跑，标签多也不会把控件树撑大。
//   2. **页面是真控件** —— 每页一棵子树，切页只 setVisible，不销毁不重建，页面状态全留着。
//   3. **只画当前页** —— 非当前页 visible=false，录制时整棵子树被跳过，命中也不参与。
//
// 标签条宽度不够时按"下限 + 等比压缩"收缩文字区（超出部分出省略号）；
// 连下限都放不下时，放不下的标签宽度记 0（不画、不可点），键盘仍然能切过去。
class TabWidget : public Widget {
public:
    explicit TabWidget(Widget* parent = nullptr);
    ~TabWidget() override;

    // ---- 页 ----
    // page 可为空（只要一条标签条）；非空时接管所有权。
    // 返回新标签的下标；失败（页面已挂在别的容器里）返回 -1。
    int addTab(const std::string& text, Widget* page);
    int insertTab(int index, const std::string& text, Widget* page);
    // 摘掉标签：页面 releaseChild 并隐藏，所有权还给调用方（不 delete，与 Qt 一致）
    Widget* removeTab(int index);
    void clearTabs();

    int count() const { return static_cast<int>(tabs_.size()); }
    int currentIndex() const { return current_; }
    // -1 表示"没有选中页"；越界会被忽略。只在真的变了时发 currentChanged
    void setCurrentIndex(int index);
    Widget* currentPage() const;
    Widget* pageAt(int index) const;
    // 页面区（本地坐标）：标签条以下整块
    Rect pageRect() const;
    int tabBarHeight() const;

    // ---- 标签 ----
    const std::string& tabText(int index) const;
    void setTabText(int index, const std::string& text);
    IconId tabIcon(int index) const;
    void setTabIcon(int index, IconId icon);
    bool isTabEnabled(int index) const;
    void setTabEnabled(int index, bool on);
    // 一键给所有标签开/关关闭按钮（之后新加的标签也跟随）；单个用 setTabClosable
    void setTabsClosable(bool on);
    bool tabsClosable() const { return closableAll_; }
    void setTabClosable(int index, bool on);
    bool isTabClosable(int index) const;

    void setFontSize(int pointSize);

    // ---- 几何（本地坐标；测试与外部命中都用它，不另开一套口子）----
    Rect tabRect(int index) const;    // 放不下的标签返回空矩形
    Rect closeRect(int index) const;  // 不显示关闭按钮时返回空矩形
    int tabAt(const Point& local) const;  // -1 = 空白处 / 不在标签条上

    // ---- 样式 ----
    void setStyle(const TabStyle& s);
    void clearStyle();
    bool hasExplicitStyle() const { return hasStyle_; }
    const TabStyle& style() const;
    void notifyStyleChanged() override;

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

    bool acceptsFocus() const override { return true; }
    void paint(Canvas& c) override;
    void resizeEvent(const Size& oldSize) override;

    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    bool keyPressEvent(KeyEvent& e) override;
    void enterEvent() override;
    void leaveEvent() override;
    void focusInEvent() override { update(); }
    void focusOutEvent() override { update(); }
    bool focusGlow(FocusGlowSpec& out) const override;
    int shadowExtent() const override { return dp(10); }

    Signal<int> currentChanged;     // (index) -1 表示一页都不剩
    Signal<int> tabClicked;         // (index) 每次点到标签都发，含本来就选中的那个
    // 只发信号，删不删由调用方决定。**槽里别直接 delete 这个 TabWidget**
    // （这里没有 deleteLater）：要连控件一起销毁，先 removeTab 再延后删。
    Signal<int> tabCloseRequested;  // (index)

private:
    struct Tab {
        std::string text;
        IconId icon = IconId::None;
        Widget* page = nullptr;
        bool enabled = true;
        bool closable = false;
    };

    bool validTab(int index) const { return index >= 0 && index < static_cast<int>(tabs_.size()); }
    const Tab* tabOrNull(int index) const { return validTab(index) ? &tabs_[static_cast<size_t>(index)] : nullptr; }

    // 宽度只算一次：文字度量是这条线里最贵的一步，不能每帧每标签各量一次
    void ensureWidths() const;
    int naturalWidth(const Tab& t) const;
    int textWidth(const std::string& s) const;
    void invalidateTabs() const;

    void syncPages();            // 页面几何 + 可见性（切页/增删页/改尺寸都走这里）
    void startPageSlide(Widget* oldPage, Widget* newPage, int direction, int ms, Easing ease);
    int nextEnabled(int from, int dir, bool wrap) const;

    // 滑块 / hover 动画的几何与状态
    Rect indicatorRectFor(const Rect& tabR) const;
    Rect selectedTabRect() const;
    Rect selectedIndicatorRect() const;
    void snapSelectionAnim();
    void updateHoverIndex(int index);

    std::vector<Tab> tabs_;
    int current_ = -1;
    bool closableAll_ = false;
    std::unique_ptr<detail::PageSlide> pageSlide_;

    mutable std::vector<int> widths_;
    mutable std::vector<int> starts_;
    mutable bool widthsDirty_ = true;
    mutable int cachedWidth_ = -1;

    int hovered_ = -1;      // 光标压着的标签
    bool closeHover_ = false;
    float close01_ = 0.f;   // 关闭按钮 hover 渐入系数（TabStyle.close）
    int pressedTab_ = -1;
    int pressedClose_ = -1;
    int lastCloseTab_ = -1;

    // 选中滑块（底部指示条 + 可选选中底片）从上一次选中的标签滑到当前标签
    Rect selFrom_, selTo_;
    float indicatorProgress_ = 1.f;
    int indicatorFadeFrom_ = -1;  // 动画中旧标签文字颜色逐渐退回普通色

    // 未选中标签的 hover 下划线：进入时从中心展开，离开时向中心收缩
    int hoverAnimIndex_ = -1;
    float hoverProgress_ = 0.f;

    mutable TabStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;

    int fontSize_ = 0;  // 0 = 跟随 style
};

} // namespace nui
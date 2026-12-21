// NakedUI - 分隔器（Splitter）
//
// 与 `QSplitter` 的分工一致：子控件自己还是普通控件，Splitter 只负责"沿一条轴
// 排开 + 中间插分隔条 + 拖分隔条时**相邻两格**交换尺寸"。
//
// 和 BoxLayout 的区别：布局是"每次重排都重新算"，Splitter 记的是**用户拖出来的
// 尺寸**。窗口变大变小只按比例缩放这份尺寸表，不会把用户拉过的位置抹掉 —— 这
// 正是它不能拿 Layout 顶替的原因。
//
// 约束：
//   - 每一格不小于它自己的 minimumSizeHint（沿轴那一维）；
//   - 拖动只动被拖的两格，其余各格位置不动（总长守恒）；
//   - 拉不开就停在边上，不把相邻格挤成负数。
#pragma once
#include "nakedui/anim/hover.h"

#include "nakedui/theme/style.h"
#include "nakedui/core/widget.h"

#include <vector>

namespace nui {

class Splitter : public Widget {
public:
    enum class Orientation {
        Horizontal,  // 左右分栏（分隔条是竖的）
        Vertical,    // 上下分栏（分隔条是横的）
    };

    explicit Splitter(Orientation o = Orientation::Horizontal, Widget* parent = nullptr);

    Orientation orientation() const { return orientation_; }
    void setOrientation(Orientation o);

    // 接管所有权：w 会成为本控件的子控件
    void addWidget(Widget* w);
    // 插到第 index 格（0..count）。新格先按均分拿份额，需要精确比例时紧跟 setSizes。
    void insertWidget(int index, Widget* w);
    // 摘掉一格（不 delete，parent 置空）。用于把子控件搬到别处再插回来。
    void removeWidget(Widget* w);
    int indexOf(const Widget* w) const;
    int count() const { return static_cast<int>(panes_.size()); }
    Widget* widgetAt(int index) const;

    void setHandleWidth(int logicalPx);
    int handleWidth() const { return handleLogical_; }

    // 分隔条的底色块。关掉之后只留中间那三颗握把点（Cursor 与点的亮度仍然随悬停变），
    // 适合"分栏两侧本身就是有色面板、不希望中间多一条灰条"的场景。
    void setHandleBackgroundVisible(bool on) {
        if (handleBg_ == on) return;
        handleBg_ = on;
        update();
    }
    void setGripVisible(bool visible) { gripVisible_ = visible; update(); }
    bool handleBackgroundVisible() const { return handleBg_; }

    // ---- 外观（L5）----
    // 设了 style 之后：handleIdle/handleHover 取代原来的 surfaceAlt/controlHover，
    // dotSize/dotGap/dotCount 接管抓握点的形状；setHandleBackgroundVisible /
    // setGripVisible 这两个老开关仍然生效（前者等同 handleIdle 透明，后者等同 showGrip）。
    void setStyle(const SplitterStyle& s);
    void clearStyle();
    bool hasStyle() const { return hasStyle_; }
    const SplitterStyle& style() const;

    std::vector<int> sizes() const;
    void setSizes(std::vector<int> sizes);  // 沿轴像素；长度不足的按均分补

    // 0 尺寸的折叠：关掉后每格至少 minimumSizeHint（默认关，和 Qt 的 childrenCollapsible=false 等价）
    void setChildrenCollapsible(bool on) { collapsible_ = on; }
    bool childrenCollapsible() const { return collapsible_; }

    // 第 i 个分隔条在 widget i 与 widget i+1 之间；没有则返回空矩形
    Rect handleRect(int index) const;
    int handleAt(const Point& p) const;  // -1 = 不在任何分隔条上

    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    void paint(Canvas& c) override;

    bool mousePressEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    void resizeEvent(const Size& oldSize) override;
    // 鼠标离开本控件（移到两侧面板/窗口外）时清掉把手悬停态：
    // 只在 mouseMoveEvent 里更新 hoverHandle_ 是不够的，移出后收不到移动事件，
    // 高亮会一直停在 hover 态。
    void leaveEvent() override;

    Signal<int> splitterMoved;  // 拖动结束后发：第几个分隔条动了

private:
    int axisLength() const;   // 可分的那一维总长
    int paneMin(int index) const;
    void normalize();         // 尺寸表补齐 / 夹进合法范围
    void relayout(bool rescale);
    void applySizes(const std::vector<int>& s);

    Orientation orientation_ = Orientation::Horizontal;
    int handleLogical_ = 6;
    bool handleBg_ = true;
    bool gripVisible_ = true;
    SplitterStyle style_;
    mutable SplitterStyle cached_;
    bool hasStyle_ = false;
    bool collapsible_ = false;
    std::vector<Widget*> panes_;
    std::vector<int> sizes_;         // 沿轴像素（每次布局按份额重算）
    std::vector<double> weights_;    // 每格占的份额：窗口缩放按它重算，不攒累计误差
    int hoverHandle_ = -1;
    detail::ItemHover<int> handles_;
    int dragHandle_ = -1;
    int dragStart_ = 0;
    std::vector<int> dragBase_;
};

}  // namespace nui
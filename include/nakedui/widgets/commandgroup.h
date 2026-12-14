// NakedUI - 命令组（CommandGroup）
//
// PipeUI CommandGroup 的对应物：一排（或一列）互斥命令按钮。
// **组本身只是容器**：不画底板、不画边框/阴影，边距为零；唯一定期自绘的是
// "选中滑块"——当前按钮底下一块 22% 主色的圆角淡底（`itemCornerRadius`）。
//
// 取舍与 SegmentedControl / Toolbar 一致：**按钮不建子控件**，一枚按钮就是一次绘制
// 加一个矩形命中；命令多也不会把控件树撑大，hover 也不会有 N 个动画在跑。
//
// 两个可调的行为位（照 PipeUI 的口径）：
//   - `scrollable`（默认 true）：内容放不下时整条带子平移，两头出现箭头、滚轮可滚；
//     关掉之后最小尺寸 = 内容总长，按钮永远不被挤压。
//   - `addSeparator()`：按分类插一条 1px 分割线（两侧留出完整间距），分割线不参与按钮索引。
//
// 横竖两向：`Orientation::Vertical` 就是侧栏那条窄轨（按钮见方、只画图标）。
// 交叉方向放不下"图标 + 文字"时自动退化成只画图标，文字进 tooltip。
#pragma once

#include "nakedui/graphics/icon.h"
#include "nakedui/core/widget.h"

#include <string>
#include <vector>

namespace nui {

class CommandGroup : public Widget {
public:
    enum class Orientation { Horizontal, Vertical };

    explicit CommandGroup(Widget* parent = nullptr);
    explicit CommandGroup(Orientation orientation, Widget* parent = nullptr);

    // ---- 内容 ----
    int addButton(std::string text, IconId icon = IconId::None);
    void addSeparator();
    void clearItems();
    int count() const;              // 按钮数（分割线不算）
    int separatorCount() const;
    std::string buttonText(int index) const;
    IconId buttonIcon(int index) const;
    void setButtonText(int index, std::string text);
    void setButtonIcon(int index, IconId icon);

    // ---- 选择 ----
    int currentIndex() const { return current_; }      // -1 = 不选
    void setCurrentIndex(int index);
    // true（默认）单选：点已选项不改选择；false：点已选项取消选择
    bool isExclusive() const { return exclusive_; }
    void setExclusive(bool on);

    // ---- 尺寸 ----
    int spacing() const { return spacing_; }           // 逻辑像素，默认 6
    void setSpacing(int dp);
    int iconSize() const { return iconSize_; }         // 逻辑像素，默认 16
    void setIconSize(int dp);
    int itemCornerRadius() const { return itemRadius_; }  // 行底色圆角，默认 6
    void setItemCornerRadius(int dp);
    int itemMinExtent() const { return minExtent_; }   // 按钮沿轴最小尺寸，默认 30
    void setItemMinExtent(int dp);
    bool isScrollable() const { return scrollable_; }
    void setScrollable(bool on);

    Orientation orientation() const { return orientation_; }
    void setOrientation(Orientation o);

    // ---- 几何（本地坐标）----
    Rect buttonRect(int index) const;   // 按钮矩形（已含滚动平移）
    int buttonAt(const Point& local) const;
    int scrollOffset() const { return scrollOffset_; }
    bool hasOverflow() const;

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

    void paint(Canvas& c) override;
    void resizeEvent(const Size& oldSize) override;

    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    bool wheelEvent(MouseEvent& e) override;
    void leaveEvent() override;
    bool keyPressEvent(KeyEvent& e) override;
    bool acceptsFocus() const override { return true; }
    void focusInEvent() override { update(); }
    void focusOutEvent() override { update(); }

    Signal<int> currentIndexChanged;   // 选择变了
    Signal<int> buttonClicked;         // 点了某枚按钮（含点已选项）

private:
    struct Item {
        bool separator = false;
        std::string text;
        IconId icon = IconId::None;
    };

    const Item* itemByButton(int button) const;
    int buttonIndexOf(const Item* item) const;   // 分割线返回 -1
    int iconPx() const;
    int arrowExtentPx() const;
    int contentExtentPx() const;                 // 扣掉两头箭头后的可视长度
    int totalExtentPx() const;
    int maxScrollPx() const;
    void clampScroll();
    int itemExtentPx(int itemIndex) const;       // 沿轴长度
    int crossExtentPx() const;
    bool textFits(int itemIndex) const;
    Rect itemRectAt(int itemIndex) const;        // 含分割线，已含滚动平移
    void scrollBy(int px);
    int hitArrow(const Point& local) const;      // -1 起始端 / +1 结束端 / 0 无

    std::vector<Item> items_;
    int current_ = -1;
    int hovered_ = -1;         // 按钮索引
    int pressed_ = -1;
    int hoverArrow_ = 0;
    int pressedArrow_ = 0;
    int scrollOffset_ = 0;

    Orientation orientation_ = Orientation::Horizontal;
    bool exclusive_ = true;
    bool scrollable_ = true;
    int spacing_ = 6;
    int iconSize_ = 16;
    int itemRadius_ = 6;
    int minExtent_ = 30;
};

}   // namespace nui

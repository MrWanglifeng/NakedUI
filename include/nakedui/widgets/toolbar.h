// NakedUI - 工具条（自绘条目 + 溢出收纳）
//
// 三条取舍（与 TabWidget / TableView 同一套，改之前先看 docs/DEVELOPMENT.md §4.13）：
//   1. **按钮不建控件** —— 一个按钮是一次绘制 + 一个矩形命中。50 个按钮就是 50 个 rect，
//      不是 50 个 Button 实例，也没有 50 份 hover 状态在跑。
//   2. **可容纳真控件** —— `addWidget()` 放进去的是真控件（搜索框、下拉框、进度条），
//      它们照常吃鼠标、走自己的 paint 与焦点；工具条只负责摆位置。
//   3. **溢出是本控件的责任** —— 宽度放不下时，末尾的按钮收进"»"里用菜单弹出，
//      而不是把整条工具条横向滚动（Qt 的 extension button 就是这个语义）。
//
// 与 Qt 的对应关系：`ToolButtonStyle{IconOnly, TextOnly, TextUnderIcon, TextBesideIcon}` 同名同义；
// 条目 id 相当于 `QAction`，`clicked/toggled` 相当于 `triggered/toggled`。
#pragma once

#include "nakedui/graphics/icon.h"
#include "nakedui/graphics/image.h"
#include "nakedui/theme/style.h"
#include "nakedui/core/widget.h"
#include "nakedui/widgets/menu.h"

#include <string>
#include <vector>

namespace nui {

class Toolbar : public Widget {
public:
    enum class Orientation { Horizontal, Vertical };
    // 同 QToolBar::ToolButtonStyle
    enum class ButtonStyle { IconOnly, TextOnly, TextUnderIcon, TextBesideIcon };

    explicit Toolbar(Orientation o = Orientation::Horizontal, Widget* parent = nullptr);

    // ---- 加东西 ----
    // 都返回条目下标（>=0）；id 是给调用方认的，同一个工具条里应当唯一。
    int addButton(int id, const std::string& text, IconId icon = IconId::None,
                  const std::string& tooltip = std::string());
    int addToggle(int id, const std::string& text, IconId icon = IconId::None,
                  const std::string& tooltip = std::string());
    // 带下拉菜单的按钮：点按钮主体发 clicked，点右侧小箭头弹菜单，选中的项发 menuTriggered
    int addDropDown(int id, const std::string& text, IconId icon, std::vector<MenuItem> items,
                    const std::string& tooltip = std::string());
    int addSeparator();
    // 弹性空白：把后面的项顶到另一端（竖向时同理）
    int addSpacer();
    // 真控件：接管所有权（setParent），工具条负责摆几何；sizeHint 变化要自己调 updateGeometry
    int addWidget(Widget* w);
    void clear();
    // 替换为指定命令列表并保持同步。0 表示分隔线。
    void setCommands(CommandRegistry& registry, std::vector<int> ids);
    int count() const { return static_cast<int>(items_.size()); }

    // ---- 条目属性（按 id 找；找不到就静默忽略）----
    void setItemEnabled(int id, bool on);
    bool isItemEnabled(int id) const;
    void setItemChecked(int id, bool on);
    bool isItemChecked(int id) const;
    void setItemText(int id, const std::string& text);
    std::string itemText(int id) const;
    void setItemIcon(int id, IconId icon);
    IconId itemIcon(int id) const;
    // 位图图标（非 SVG）：非空优先于矢量；传空 ImageRef 清除，回到矢量 icon
    void setItemBitmapIcon(int id, const ImageRef& bitmap);
    ImageRef itemBitmapIcon(int id) const;
    void setItemToolTip(int id, const std::string& tip);
    void setDropDownItems(int id, std::vector<MenuItem> items);
    bool hasDropDown(int id) const;

    // ---- 外观 ----
    void setOrientation(Orientation o);
    Orientation orientation() const { return orientation_; }
    void setButtonStyle(ButtonStyle s);
    ButtonStyle buttonStyle() const { return buttonStyle_; }
    void setIconSize(int logicalPx);          // 0 = 跟随 style
    int iconSize() const { return iconSize_; }
    void setFontSize(int pointSize);          // 0 = 跟随 style
    void setItemHeight(int logicalPx);        // 0 = 跟随 style
    // 关掉溢出：放不下的项直接裁掉（不弹"»"）。默认开启
    void setOverflowEnabled(bool on);
    bool overflowEnabled() const { return overflowEnabled_; }

    // ---- 自动换行（与溢出「»」共存）----
    // 打开后：主轴摆不下就往侧面换一行（横向条往下换行，竖向条往右换列），
    // 直到用完**给到的高度**；连换行也装不下时，才把剩下的收进「»」。
    // 换行需要高度，所以 height 得由外层给够 —— setPreferredRows() 决定 sizeHint 报几行高。
    void setWrapEnabled(bool on);
    bool wrapEnabled() const { return wrapEnabled_; }
    void setPreferredRows(int rows);   // sizeHint 的高度按几行算（默认 1 行，即老行为）
    int preferredRows() const { return preferredRows_; }
    void setMaxRows(int rows);         // 最多换几行（0 = 高度能放几行就几行）
    int maxRows() const { return maxRows_; }
    int rows() const;                  // 当前用到的行数（1 = 单行）

    // 真控件（addWidget 的条目）按自身 sizeHint 高度垂直居中，而不是填满整格。
    // 默认关 = 老行为（填满）；工具条比控件高很多时（比如 54dp 按钮配 26dp 输入框），
    // 填满会把输入框拉成一根粗柱子，居中才对。
    void setCenterWidgets(bool on);
    bool centerWidgets() const { return centerWidgets_; }

    void setStyle(const ToolbarStyle& s);
    void clearStyle();
    bool hasExplicitStyle() const { return hasStyle_; }
    const ToolbarStyle& style() const;
    void notifyStyleChanged() override;

    // ---- 几何（本地坐标；测试与自定义命中都用它）----
    Rect itemRect(int index) const;      // 收进溢出 / 放不下的项返回空矩形
    Rect dropDownArrowRect(int index) const;  // 只有下拉按钮非空
    Rect overflowRect() const;           // 溢出按钮；没有溢出时为空
    int itemAt(const Point& local) const;      // 命中条目下标；-1 = 空白 / 溢出按钮
    bool isOverflowing() const;
    int hiddenCount() const;             // 收进溢出的条目数

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

    bool acceptsFocus() const override { return true; }
    int shadowExtent() const override { return dp(10); }
    bool focusGlow(FocusGlowSpec& out) const override;
    void paint(Canvas& c) override;
    void resizeEvent(const Size& oldSize) override;

    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    bool keyPressEvent(KeyEvent& e) override;
    void leaveEvent() override;
    void focusInEvent() override;
    void focusOutEvent() override;

    Signal<int> clicked;                      // (id)
    Signal<int, bool> toggled;                 // (id, checked)
    Signal<int, int> menuTriggered;           // (itemId, menuItemId)

private:
    enum class Kind { Button, Toggle, DropDown, Separator, Spacer, Widget };
    struct Item {
        Kind kind = Kind::Button;
        int id = 0;
        std::string text;
        std::string tooltip;
        IconId icon = IconId::None;
        bool enabled = true;
        bool checked = false;
        Widget* widget = nullptr;
        std::vector<MenuItem> menu;
        // 位图图标（PNG 等，非 SVG）：非空时优先于矢量 icon 绘制
        ImageRef bitmapIcon;
    };

    int indexOfId(int id) const;
    int append(Item it);
    bool isButtonLike(int index) const;
    bool interactive(int index) const;
    int currentHeight() const;
    int currentIconSize() const;
    int textWidth(int index) const;
    int naturalLength(int index) const;   // 主轴方向的自然长度
    // 排一遍：算出每项矩形、hidden 标记、溢出按钮矩形。所有几何查询都走它
    void ensureLayout() const;
    void syncWidgets();
    void invalidate() const;
    void openMenu(int index);
    void activate(int index);
    void moveCurrent(int dir);

    std::vector<Item> items_;
    Connection actionsChanged_, actionTriggered_, actionsClosing_;
    bool commandsBound_ = false;
    Orientation orientation_ = Orientation::Horizontal;
    ButtonStyle buttonStyle_ = ButtonStyle::IconOnly;
    bool overflowEnabled_ = true;
    bool wrapEnabled_ = false;
    bool centerWidgets_ = false;
    int preferredRows_ = 1;
    int maxRows_ = 0;
    int iconSize_ = 0;
    int fontSize_ = 0;
    int itemHeight_ = 0;

    int hovered_ = -1;
    int pressed_ = -1;
    float hover01_ = 0.f;   // 当前项 hover 渐入系数（ToolbarStyle.hover）
    float press01_ = 0.f;   // 当前项按下渐入/回弹系数（ToolbarStyle.press）
    int lastHoverItem_ = -1;   // 移出后保留最后悬停项，hover 淡出时仍有光晕目标
    int lastPressItem_ = -1;   // 松开后保留最后按下项，按下光晕才能淡出
    // 按下的是下拉按钮的"箭头"还是"主体"：两者的底色分别画，互不牵连。
    // 箭头按下不立刻弹菜单 —— 等松开还在箭头上才弹，这样按下后拖走可以反悔，
    // 也和 Windows 的拆分按钮一致。（以前按下即弹，菜单一出来就把藻开事件吃掉了）
    bool pressedOnArrow_ = false;
    int current_ = -1;     // 键盘当前项（-1 = 没进过键盘导航）

    // 布局缓存：宽度/内容/样式任一变化都作废
    mutable std::vector<Rect> rects_;
    mutable std::vector<bool> hidden_;
    mutable Rect overflowRect_;
    mutable bool layoutDirty_ = true;
    mutable int cachedWidth_ = -1;
    mutable int cachedHeight_ = -1;
    mutable int rowsUsed_ = 1;

    mutable ToolbarStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;
};

} // namespace nui

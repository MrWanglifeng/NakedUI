// NakedUI - 菜单控件（支持子菜单级联）
// 菜单本身是个浮层控件：调用 Menu::popup(anchor, items) 就会在锚点旁翻转型展开；
// 悬停到带 submenu 的项上会在右侧（放不下则左侧）再开一层，形成级联链。
#pragma once
#include "nakedui/anim/hover.h"

#include "nakedui/core/placement.h"
#include "nakedui/graphics/canvas.h"
#include "nakedui/graphics/icon.h"
#include "nakedui/graphics/image.h"
#include "nakedui/theme/style.h"
#include "nakedui/core/widget.h"

#include <string>
#include <vector>

namespace nui {

class CommandRegistry;
class PopupWindow;

struct MenuItem {
    std::string label;
    int id = 0;
    bool enabled = true;
    bool separator = false;
    bool checked = false;
    std::vector<MenuItem> submenu{};  // 非空 = 有子菜单
    // 这一行画不画勾选框：自定义面板最底下那条"清空快速访问栏"是动作不是开关。
    // 放在最后：MenuItem 到处用聚合初始化，插在中间会把后面那个 submenu 顶错位。
    bool showCheck = true;
    // 行首图标（可选）。**放在最后**，理由同 showCheck：聚合初始化按位置对号。
    // 一行里只要有任意一条带图标，整个菜单就统一让出一格图标列；
    // 没有图标的行留空位占着，文字才不会一高一低地错开（宿主不用自己补占位图标）。
    IconId icon = IconId::None;
    std::string labelKey{};
    std::vector<std::string> labelArgs{};
};

struct MenuQuickAction {
    int id = 0;
    IconId icon = IconId::None;
    std::string tooltip;
    bool enabled = true;
    float iconRotationDeg = 0.f;
    // 图标着色（可选）。默认透明 = 沿用菜单主题文字色；非透明时按此颜色绘制图标。
    Color iconColor{0, 0, 0, 0};
};

class Menu : public Widget {
public:
    explicit Menu(std::vector<MenuItem> items, Widget* parent = nullptr);
    // 用命令表替换当前菜单项，列表中的 0 表示分隔线。
    void setCommands(CommandRegistry& registry, std::vector<int> ids);
    static Menu* popupCommandsAt(Widget* owner, const Rect& anchor, CommandRegistry& registry,
                                 std::vector<int> ids, Placement pref = Placement::Auto);

    // 在 anchor 旁边弹出；返回新菜单指针（所有权归窗口，关闭时自动释放）
    static Menu* popup(Widget* anchor, std::vector<MenuItem> items, Placement pref = Placement::Auto,
                       std::vector<MenuQuickAction> quick = {});
    // 锚点是一块区域而不是整个控件：工具条的一格、表格的一列、列表的一行。
    // owner 只用于取窗口与"关掉后把焦点还回去"，anchorRect 是**窗口客户区坐标**。
    static Menu* popupAt(Widget* owner, const Rect& anchorRect, std::vector<MenuItem> items,
                         Placement pref = Placement::Auto, std::vector<MenuQuickAction> quick = {});
    // 独立顶层弹窗版：保留原 popup/popupAt（窗口内浮层），本组 API 用 PopupWindow 承载，
    // 可越出主窗口边界显示，多屏/贴边按工作区翻转。返回的 Menu 所有权归其 PopupWindow。
    static Menu* popupTopLevel(Widget* anchor, std::vector<MenuItem> items, Placement pref = Placement::Auto,
                               std::vector<MenuQuickAction> quick = {});
    static Menu* popupTopLevelAt(Widget* owner, const Rect& anchorRect, std::vector<MenuItem> items,
                                 Placement pref = Placement::Auto, std::vector<MenuQuickAction> quick = {});
    bool isTopLevel() const { return popupHost_ != nullptr; }
    PopupWindow* popupHost() const { return popupHost_; }

    const std::vector<MenuItem>& items() const { return items_; }
    int selectedIndex() const { return selected_; }

    Size sizeHint() const override;
    Size minimumSizeHint() const override { return sizeHint(); }
    bool acceptsFocus() const override { return true; }
    bool usesBackdropBlur() const override { return true; }
    int overlayCornerRadius() const override { return std::max(0, style().radius); }

    // 显式样式覆盖（菜单是浮层，换主题时要靠 Application::setTheme 单独通知）
    // 每一行都摆一个勾选框（未勾选也画空框）—— 自定义快速访问栏这类"清单"用它，
    // 视觉走 paintCheckVisual，跟真 CheckBox 是同一套外观函数。
    void setCheckable(bool on);
    bool isCheckable() const { return checkable_; }

    // 勾选"清单"模式：点一行只翻它自己的勾，**不关菜单**，可以连着勾好几行；
    // 关菜单交给"点外面/Esc"。快速访问栏自定义就是这种用法（勾一项就收太难受了）。
    void setKeepOpenOnCheck(bool on) { keepOpenOnCheck_ = on; }
    bool keepOpenOnCheck() const { return keepOpenOnCheck_; }

    // 滚动位置 / 可滚范围：给宿主脚本和单测读，别自己算（轨道几何是菜单内部的）
    int scrollOffset() const { return scrollY_; }
    int scrollRange() const { return maxScroll(); }
    // 内容溢出时在菜单上、下两端显示的滚动箭头（不再画滚动条）
    bool scrollArrowsVisible() const { return maxScroll() > 0; }
    Rect scrollArrowRect(bool up) const;

    void setStyle(const MenuStyle& s);
    const MenuStyle& style() const;
    void notifyStyleChanged() override;
    // 菜单顶部横向纯图标操作条（可空）。文字通过 tooltip 显示。
    void setQuickActions(std::vector<MenuQuickAction> actions);
    const std::vector<MenuQuickAction>& quickActions() const { return quickActions_; }
    Rect quickActionRect(int index) const;
    int quickRowHeight() const;

    void paint(Canvas& c) override;
    void resizeEvent(const Size& oldSize) override;
    // 菜单有外投影：告诉窗口把浮层裁剪框放大，否则阴影被整圈切掉、角上留黑三角
    int shadowExtent() const override;
    bool focusGlow(FocusGlowSpec& out) const override;
    // 项数超过窗口高度时，菜单自己滚（PipeUI 的下拉也这样：不撑出屏幕，超了滚）
    bool wheelEvent(MouseEvent& e) override;
    bool mousePressEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool keyPressEvent(KeyEvent& e) override;
    void leaveEvent() override;
    // 窗口强制关闭浮层（Esc / 点外部）之前回调：把焦点还给打开它的控件
    void overlayClosing() override;
    // 浮层已经从窗口摘掉之后回调：打开者可以在这里复位自己的瞬时状态
    void overlayClosed() override;

    // 叶子项被点中 / 回车确认
    Signal<int> triggered;
    // 菜单彻底关闭（选完 / Esc / 点外部）后发一次
    Signal<> closed;

private:
    int rowHeight() const;
    bool overflowing() const;
    int scrollInset() const;
    int maxScroll() const;                 // 内容高 + 上下箭头带 - 可视高（>= 0）
    void ensureRowVisible(int index);      // 键盘/悬停走到看不见的行时把它滚进来
    int indexAt(const Point& localPos) const;
    Rect rowRect(int index) const;
    bool itemEnabled(int index) const;
    void moveSelection(int dir);
    void openSubmenu(int index);
    void closeSubmenu();
    void dismissChain();
    void activate(int index);
    Menu* childMenu() const;  // 当前开着的子菜单（在窗口浮层里找）
    Menu* parentMenu() const { return parentMenu_; }
    void reachable(int dir);
    // 菜单项文本按最终尺寸预光栅成位图：弹出/收起缩放动画里整图缩放，不再逐帧重排文字导致抖动。
    ImageRef textImage(size_t index, const std::string& label, const Color& color, int w, int h, float scale,
                       const FontSpec& font);

    struct TextCacheEntry {
        std::string label;
        int w = 0;
        int h = 0;
        float scale = 0.f;
        Color color{};
        FontSpec font;
        ImageRef image;
    };
    std::vector<TextCacheEntry> textCache_;

    void layoutQuickActions();
    void activateQuick(int id);

    class QuickButton;
    std::vector<MenuQuickAction> quickActions_;
    std::vector<QuickButton*> quickButtons_;
    std::vector<MenuItem> items_;
    Connection actionsChanged_, actionTriggered_, actionsClosing_;
    void resetCommands(std::vector<MenuItem> items);
    void refitMenu();
    detail::ItemHover<int> rowFade_, arrowFade_;
    bool pointerSelection_ = false;
    int selected_ = -1;
    int hovered_ = -1;
    int lastHovered_ = -1;  // 淡出期间保留最后一个发光项
    float hover01_ = 0.f;   // 鼠标悬停项渐入系数（MenuStyle.hover）
    int openSub_ = -1;  // 当前展开子菜单的项下标
    int pressedItem_ = -1;  // 按下时压住的行（松开还在这一行才激活）
    int scrollY_ = 0;   // 内容纵向滚动（项多到撑不下时才有非零值）
    bool checkable_ = false;
    bool keepOpenOnCheck_ = false;   // 点勾选行不关菜单（自定义清单）
    bool draggingThumb_ = false;   // 保留字段：滚动条拖拽已移除（改用上下箭头按钮）
    int hoverArrow_ = -1;          // 0 上箭头 / 1 下箭头 / -1 无
    int dragOffsetY_ = 0;
    Menu* parentMenu_ = nullptr;
    PopupWindow* popupHost_ = nullptr;  // 非空 = 由独立顶层窗承载
    Menu* topChild_ = nullptr;          // 顶层模式下的级联子菜单
    Widget* anchor_ = nullptr;   // 打开它的控件（关掉时把焦点还回去）
    Widget* prevFocus_ = nullptr;  // 打开前的焦点
    mutable int rowHeightPx_ = 0;  // 缓存：只跟缩放比有关（sizeHint 是 const）

    mutable MenuStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;
};

} // namespace nui

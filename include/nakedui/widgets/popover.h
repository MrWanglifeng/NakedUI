// NakedUI - Popover（非模态浮层容器）
//
// 和 Menu 的区别只有一条：内容可以是**任意控件**（Menu 只能是一列文字）。
// 属性面板、取色器、迷你表单都靠它。生命周期、贴边翻转、点外/Esc 关闭
// 全部复用窗口的浮层机制（OverlayPolicy::DismissOnOutsideClick）：
//   · 层级：后加入的浮层在上面；它天然压在 Menu 之下？—— 不，浮层链是"后加在上"，
//     所以 ColorButton 里点开取色器时，取色器就是最上面那层；菜单先开后弹浮层同理；
//   · 关闭：点外部 / Esc 由 Window 统一处理；Popover 自己在 overlayClosing 里
//     发 dismissed 并把焦点还给打开它的控件。
#pragma once

#include "nakedui/core/placement.h"
#include "nakedui/theme/style.h"
#include "nakedui/core/widget.h"

namespace nui {

class PopupWindow;

class Popover : public Widget {
public:
    // content 的所有权交给 Popover（会成为它的子控件，随它一起销毁）
    explicit Popover(Widget* content, Widget* parent = nullptr);
    ~Popover() override;

    // anchor 整个控件 / 一块区域（客户区坐标）
    static Popover* popup(Widget* anchor, Widget* content, Placement pref = Placement::Auto);
    static Popover* popupAt(Widget* owner, const Rect& anchorRect, Widget* content,
                            Placement pref = Placement::Auto);

    Widget* content() const { return content_; }
    // 关掉自己（窗口会延迟释放，调用后不要再碰 this）
    void dismiss();

    int padding() const { return padding_; }
    void setPadding(int logicalPx);

    // 卡片外观复用菜单样式（同一套底色/边框/圆角 token），不新增 Style 结构
    void setStyle(const MenuStyle& s);
    const MenuStyle& style() const;
    void notifyStyleChanged() override;

    Size sizeHint() const override;
    void paint(Canvas& c) override;
    bool keyPressEvent(KeyEvent& e) override;
    bool acceptsFocus() const override { return true; }
    bool usesBackdropBlur() const override { return true; }
    int overlayCornerRadius() const override { return std::max(0, style().radius); }
    void overlayClosing() override;
    void resizeEvent(const Size& oldSize) override;

    // 关闭时发一次（窗口延迟释放之前）
    Signal<> dismissed;

private:
    void layoutContent();
    std::vector<Widget*> focusables() const;
    bool focusFirstInside();
    bool focusNextInside(bool forward);

    Widget* content_ = nullptr;
    Widget* owner_ = nullptr;      // 打开它的控件（关闭时把焦点还回去）
    Widget* prevFocus_ = nullptr;  // 打开前的焦点
    Window* ownerWindow_ = nullptr;
    PopupWindow* popupHost_ = nullptr;
    int padding_ = 10;

    mutable MenuStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;
};

} // namespace nui

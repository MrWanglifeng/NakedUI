// NakedUI - 勾选框 / 单选框
//
// 两者共用一套实现：盒子形状和"点下去之后发生什么"不同，其余（文字、hover 过渡、
// 焦点环、禁用态、键盘）完全一样。所以 RadioButton 只是覆盖 paintMark() 和 activate()。
//
// 单选框的分组规则跟 Qt 一致：**同一个父控件下的 RadioButton 自动互斥**。
// 要分成多组，就各自包一个 Panel 当容器（比维护 group id 更直观，也省掉解绑清理）。
#pragma once

#include "nakedui/theme/style.h"
#include "nakedui/core/widget.h"

#include <string>

namespace nui {

class CheckBox : public Widget {
public:
    explicit CheckBox(const std::string& text = std::string(), Widget* parent = nullptr);

    void setText(const std::string& text);
    const std::string& text() const { return text_; }

    // 程序设置不触发 toggled（避免"回填数据"把业务逻辑又跑一遍）
    void setChecked(bool on);
    bool isChecked() const { return checked_; }

    // 三态：额外允许"半选"。setIndeterminate 只在 tristate 打开时有意义。
    void setTristate(bool on);
    bool isTristate() const { return tristate_; }
    void setIndeterminate(bool on);
    bool isIndeterminate() const { return indeterminate_; }

    // 用户交互式切换（会发 toggled，单选框会自动清掉同组的其他项）
    void toggle();

    void setFontSize(int pointSize) { fontSize_ = pointSize; updateGeometry(); }

    // ---- 样式 ----
    void setStyle(const CheckStyle& s);
    void clearStyle();
    bool hasExplicitStyle() const { return hasStyle_; }
    const CheckStyle& style() const;

    void notifyStyleChanged() override;

    bool acceptsFocus() const override { return true; }
    int shadowExtent() const override { return dp(10); }
    bool focusGlow(FocusGlowSpec& out) const override;

    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    void paint(Canvas& c) override;

    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    bool keyPressEvent(KeyEvent& e) override;
    void enterEvent() override;
    void leaveEvent() override;
    void focusInEvent() override { update(); }
    void focusOutEvent() override { update(); }

    Signal<bool> toggled;
    Signal<> clicked;   // 用户点出来的每次都发（与 QAbstractButton 一致），程序 setChecked 不发

protected:
    // 盒形（方框 / 正圆）。外观本体在 paintCheckVisual（visual.h），
    // 这里只决定用哪种形状——单选框覆写成圆。
    virtual CheckShape shape() const { return CheckShape::Box; }
    // 用户交互后的状态迁移。默认：切换 checked_；单选框覆盖成"设为 true + 清同组"
    virtual void activate();
    // 盒子在控件内的位置（垂直居中，靠左）
    Rect boxRect() const;
    void animateCheckTo(float target);

    bool checked_ = false;
    bool indeterminate_ = false;
    bool tristate_ = false;
    bool hovered_ = false;
    bool pressed_ = false;
    int fontSize_ = 0;
    float hover01_ = 0.f;
    float press01_ = 0.f;   // 按下/松开光晕过渡（CheckStyle.press）
    float check01_ = 0.f;
    void animatePressTo(float target);

private:
    void animateHoverTo(float target);
    void ensureStyle() const;

    std::string text_;
    mutable CheckStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;
};

// 单选框：圆形盒子 + 圆点；点中后把同一父控件下的其他 RadioButton 全部取消
class RadioButton : public CheckBox {
public:
    explicit RadioButton(const std::string& text = std::string(), Widget* parent = nullptr);

protected:
    CheckShape shape() const override { return CheckShape::Circle; }
    void activate() override;
};

} // namespace nui
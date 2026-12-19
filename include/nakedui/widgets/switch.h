// NakedUI - 开关（Switch / Toggle）
//
// 与 CheckBox 的差别只在"长什么样"：开关用"滑块位置 + 轨道颜色"两个信号同时表达状态，
// 勾选框用"盒子里有没有勾"。语义完全一样（二态、Space 切换、toggled 信号、禁用态），
// 所以两者不继承 —— 继承会把 CheckStyle 带进来，而开关那几个字段（boxSize/radius/mark）
// 对它一个都用不上。
//
// 状态迁移的规矩与 CheckBox 一致：
//   - setChecked() 是程序设置：不播动画、不发 toggled
//   - toggle() / 点击 / Space 是用户操作：播动画、发 toggled
#pragma once

#include "nakedui/theme/style.h"
#include "nakedui/core/widget.h"

#include <string>

namespace nui {

class Switch : public Widget {
public:
    explicit Switch(const std::string& text = std::string(), Widget* parent = nullptr);

    void setText(const std::string& text);
    const std::string& text() const { return text_; }

    void setChecked(bool on);
    bool isChecked() const { return checked_; }

    // 用户交互式切换（会发 toggled）
    void toggle();

    void setFontSize(int pointSize);

    // ---- 样式 ----
    void setStyle(const SwitchStyle& s);
    void clearStyle();
    bool hasExplicitStyle() const { return hasStyle_; }
    const SwitchStyle& style() const;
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
    // 与 QAbstractButton 一致：用户点出来的每次都发 clicked（不论开还是关），
    // 程序 setChecked 不发。宿主想"点一下干件事、不关心状态"时连这条就行。
    Signal<> clicked;

    // ---- 几何（本地坐标）----
    Rect trackRect() const;   // 胶囊轨道
    Rect labelRect() const;   // 文字区；无文字时宽度为 0

private:
    void animateHoverTo(float target);
    void animateKnobTo(float target);
    void ensureStyle() const;

    std::string text_;
    bool checked_ = false;
    bool hovered_ = false;
    bool pressed_ = false;
    int fontSize_ = 0;
    float hover01_ = 0.f;
    float press01_ = 0.f;   // 按下/松开光晕过渡（SwitchStyle.press）
    float knob01_ = 0.f;
    void animatePressTo(float target);

    mutable SwitchStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;
};

}  // namespace nui
// NakedUI - 按钮
#pragma once

#include "nakedui/theme/style.h"
#include "nakedui/core/widget.h"

#include <string>

namespace nui {

class Button : public Widget {
public:
    explicit Button(const std::string& text = std::string(), Widget* parent = nullptr);

    void setText(const std::string& text);
    const std::string& text() const { return text_; }

    // 主按钮（强调色底）。等价于 setVariant(ButtonVariant::Primary)
    void setPrimary(bool primary);
    bool isPrimary() const { return variant_ == ButtonVariant::Primary; }

    void setVariant(ButtonVariant v);
    ButtonVariant variant() const { return variant_; }

    void setFontSize(int pointSize) { fontSize_ = pointSize; update(); }

    // ---- 样式 ----
    // 显式覆盖：优先级高于从主题解析出来的结果。clearStyle() 就回到跟随主题。
    void setStyle(const ButtonStyle& s);
    void clearStyle();
    bool hasExplicitStyle() const { return hasStyle_; }
    // 生效样式（按需解析一次并缓存；换主题时由 notifyStyleChanged 失效）
    const ButtonStyle& style() const;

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

    Signal<> clicked;

private:
    void animateHoverTo(float target);
    void ensureStyle() const;

    std::string text_;
    ButtonVariant variant_ = ButtonVariant::Secondary;
    bool hovered_ = false;
    bool pressed_ = false;
    int fontSize_ = 0;

    mutable ButtonStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;

    // hover 过渡系数 0..1：由 anim::tween 每帧推进，paint 只做一次颜色混合
    float hover01_ = 0.f;
    float press01_ = 0.f;
    void animatePressTo(float target);
};

} // namespace nui
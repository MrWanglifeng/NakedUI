// NakedUI - 水平滑块
#pragma once

#include "nakedui/theme/style.h"
#include "nakedui/core/widget.h"

namespace nui {

class Slider : public Widget {
public:
    explicit Slider(Widget* parent = nullptr);

    void setRange(int minimum, int maximum);
    int minimum() const { return min_; }
    int maximum() const { return max_; }

    void setValue(int value);
    int value() const { return value_; }

    void setAccentColor(const Color& c);

    // 显式样式覆盖（优先级高于主题解析出来的 SliderStyle）
    void setStyle(const SliderStyle& s);
    const SliderStyle& style() const;
    void notifyStyleChanged() override;

    bool acceptsFocus() const override { return true; }
    int shadowExtent() const override { return dp(10); }
    bool focusGlow(FocusGlowSpec& out) const override;

    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    void paint(Canvas& c) override;

    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    void cancelDrag();
    bool mouseMoveEvent(MouseEvent& e) override;
    bool keyPressEvent(KeyEvent& e) override;
    void enterEvent() override;
    void leaveEvent() override;

    Signal<int> valueChanged;

private:
    int trackLeft() const;
    int trackWidth() const;
    int knobRadius() const;
    int valueToX(int v) const;
    int xToValue(int x) const;
    void setValueInternal(int v, bool emit);
    void tweenHover(float target);

    int min_ = 0;
    int max_ = 100;
    int value_ = 40;
    bool hovered_ = false;
    float hover01_ = 0.f;
    float press01_ = 0.f;   // 拖动时旋钮放大过渡（SliderStyle.press）
    bool dragging_ = false;
    void tweenPress(float target);
    bool hasAccent_ = false;
    Color accent_;

    mutable SliderStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;
};

} // namespace nui

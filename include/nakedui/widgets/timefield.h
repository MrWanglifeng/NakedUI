#pragma once
#include "nakedui/core/widget.h"
#include "nakedui/data/date.h"
namespace nui {

// 单列滚动轮：只显示"上一格 / 当前格 / 下一格"，滚轮、点上下格、方向键都能改。
// 值变化时从 ±1 过渡回 0，看起来是真的滚了一格，而不是数字瞬切。
class TimeWheel final : public Widget {
public:
    explicit TimeWheel(int count = 60, Widget* parent = nullptr);
    int count() const { return count_; }
    void setCount(int count);
    int value() const { return value_; }
    void setValue(int value);
    void step(int delta) { setValue(value_ + delta); }
    Size sizeHint() const override { return {dp(40), dp(80)}; }
    Size minimumSizeHint() const override;
    bool acceptsFocus() const override { return true; }
    void setEnabled(bool on) override;
    bool mousePressEvent(MouseEvent& e) override;
    bool wheelEvent(MouseEvent& e) override;
    bool keyPressEvent(KeyEvent& e) override;
    void focusInEvent() override;
    void focusOutEvent() override;
    void paint(Canvas& canvas) override;
    Signal<int> changed;

private:
    int rowHeight() const;
    int rowTop() const;
    int rowAt(Point p) const;
    int count_ = 60;
    int value_ = 0;
    float shift_ = 0.f;
    float focus_ = 0.f;
};

// 时分秒时间设置组件：三列滚动轮 + 两个冒号，不含日期。
// 想只要"设置一个时刻"的界面就直接放它，不用为了时间拖一整个 DateTimeEdit 的日历出来。
class TimeField final : public Widget {
public:
    explicit TimeField(Widget* parent = nullptr);
    Time time() const;
    void setTime(const Time& value);
    bool isValid() const { return time().isValid(); }
    TimeWheel* wheel(int index) const { return wheels_[index]; } // 0=时 1=分 2=秒
    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    void setGeometry(const Rect& r) override;
    void resizeEvent(const Size& size) override;
    void setEnabled(bool on) override;
    void paint(Canvas& canvas) override;
    Signal<Time> changed;

private:
    void layoutWheels();
    void emitChanged();
    TimeWheel* wheels_[3] = {nullptr, nullptr, nullptr};
};
} // namespace nui

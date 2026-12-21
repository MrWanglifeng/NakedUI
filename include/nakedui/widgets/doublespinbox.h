#pragma once
#include "spinbox.h"
#include <string_view>

namespace nui {
// 小数位 0..9。使用 64 位十进制刻度，不累加二进制浮点误差。
// 范围和步长无法按指定精度表示时返回 false，不修改原配置。
class DoubleSpinBox : public AbstractSpinBox {
public:
    explicit DoubleSpinBox(Widget* parent = nullptr);
    int decimals() const { return digits_; }
    bool setDecimals(int digits);
    bool setRange(double minimum, double maximum);
    double minimum() const { return number(min_); }
    double maximum() const { return number(max_); }
    bool setSingleStep(double amount);
    double singleStep() const { return number(step_); }
    bool setPageStep(double amount);
    double pageStep() const { return number(page_); }
    bool setValue(double value);
    double value() const { return number(value_); }
    std::string text() const override;
    // 校验原始编辑框内容，返回不含前后缀的定点串。不会改变控件状态。
    bool normalizedValue(std::string& text) const;
    // 属性模型与实际编辑器使用完全相同的十进制舍入及边界判定。
    static bool normalize(std::string_view input, double minimum, double maximum, int digits,
                          double step, std::string& text);
    void stepBy(int steps) override;
    Signal<double> valueChanged;
    Signal<> inputRejected;

private:
    using Tick = std::int64_t;
    double number(Tick ticks) const;
    std::string format(Tick ticks) const;
    bool parseField(Tick& ticks) const;
    void change(Tick value, bool refresh);
    void readField(bool commit) override;
    void stepPage(int direction) override;
    void advance(int count, Tick amount);
    std::pair<std::string, std::string> rangeTexts() const override;
    int digits_ = 2;
    Tick min_ = 0, max_ = 9999, value_ = 0, step_ = 100, page_ = 1000;
};
} // namespace nui

#include "nakedui/widgets/doublespinbox.h"
#include "nakedui/widgets/lineedit.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <string_view>

namespace nui {
namespace {
using Tick = std::int64_t;
constexpr Tick maxTicks = 9007199254740991LL;
constexpr Tick powers[] = {1, 10, 100, 1000, 10000, 100000, 1000000, 10000000, 100000000, 1000000000};

// 以第一位舍弃的小数做四舍五入，正负数在中点都向远离零的方向舍入。
bool parseDecimal(std::string_view text, int digits, Tick& out) {
    if (text.empty()) return false;
    const bool negative = text.front() == '-';
    if (negative || text.front() == '+') text.remove_prefix(1);
    bool dot = false, seenDigit = false;
    Tick value = 0;
    int fraction = 0;
    for (char ch : text) {
        if (ch == '.' && !dot) { dot = true; continue; }
        if (ch < '0' || ch > '9') return false;
        seenDigit = true;
        if (dot && ++fraction > digits) {
            if (fraction == digits + 1 && ch >= '5') ++value;
            continue;
        }
        if (value > maxTicks / 10) return false;
        value = value * 10 + (ch - '0');
    }
    if (!seenDigit || value > maxTicks) return false;
    if (fraction < digits) {
        const auto factor = powers[digits - fraction];
        if (value > maxTicks / factor) return false;
        value *= factor;
    }
    out = negative ? -value : value;
    return true;
}

bool ticksFor(double n, int digits, Tick& ticks) {
    if (!std::isfinite(n)) return false;
    char buffer[768];
    // fixed 的最短往返表示让 1.005 这样的十进制输入在两位精度下得到 1.01。
    const auto r = std::to_chars(buffer, buffer + sizeof buffer, n, std::chars_format::fixed);
    return r.ec == std::errc{} && parseDecimal({buffer, r.ptr}, digits, ticks);
}
} // namespace

DoubleSpinBox::DoubleSpinBox(Widget* parent) : AbstractSpinBox(parent) { refreshText(); }

double DoubleSpinBox::number(Tick ticks) const {
    return static_cast<double>(ticks) / static_cast<double>(powers[digits_]);
}

static std::string formatDecimal(Tick ticks, int digits) {
    std::string s = std::to_string(ticks < 0 ? -ticks : ticks);
    if (digits) {
        if (s.size() <= static_cast<size_t>(digits)) s.insert(0, digits + 1 - s.size(), '0');
        s.insert(s.size() - digits, 1, '.');
    }
    if (ticks < 0) s.insert(0, 1, '-');
    return s;
}

std::string DoubleSpinBox::format(Tick ticks) const { return formatDecimal(ticks, digits_); }

bool DoubleSpinBox::normalize(std::string_view input, double minimum, double maximum, int digits,
                              double step, std::string& text) {
    Tick lo, hi, value, amount;
    if (digits < 0 || digits > 9 || !ticksFor(minimum, digits, lo) || !ticksFor(maximum, digits, hi) ||
        lo > hi || !ticksFor(step, digits, amount) || amount < 1 ||
        !parseDecimal(input, digits, value) || value < lo || value > hi) return false;
    text = formatDecimal(value, digits);
    return true;
}

std::string DoubleSpinBox::text() const { return prefix() + format(value_) + suffix(); }

std::pair<std::string, std::string> DoubleSpinBox::rangeTexts() const {
    return {prefix() + format(min_) + suffix(), prefix() + format(max_) + suffix()};
}

bool DoubleSpinBox::setDecimals(int digits) {
    if (digits < 0 || digits > 9) return false;
    if (digits == digits_) return true;
    Tick lo{}, hi{}, current{}, single{}, page{};
    if (!parseDecimal(format(min_), digits, lo) || !parseDecimal(format(max_), digits, hi) ||
        !parseDecimal(format(value_), digits, current) || !parseDecimal(format(step_), digits, single) ||
        !parseDecimal(format(page_), digits, page)) return false;
    const double old = value();
    digits_ = digits;
    min_ = lo;
    max_ = hi;
    value_ = current;
    step_ = std::max<Tick>(1, single);
    page_ = std::max<Tick>(1, page);
    updateGeometry();
    const auto life = guard();
    refreshText();
    if (life.alive() && old != value()) valueChanged.emit(value());
    return true;
}

bool DoubleSpinBox::setRange(double minimum, double maximum) {
    Tick lo, hi;
    if (!ticksFor(minimum, digits_, lo) || !ticksFor(maximum, digits_, hi)) return false;
    if (lo > hi) std::swap(lo, hi);
    min_ = lo;
    max_ = hi;
    updateGeometry();
    change(std::clamp(value_, min_, max_), true);
    return true;
}

bool DoubleSpinBox::setSingleStep(double amount) {
    Tick step;
    if (!ticksFor(amount, digits_, step) || step <= 0) return false;
    step_ = step;
    return true;
}

bool DoubleSpinBox::setPageStep(double amount) {
    Tick step;
    if (!ticksFor(amount, digits_, step) || step <= 0) return false;
    page_ = step;
    return true;
}

void DoubleSpinBox::change(Tick ticks, bool refresh) {
    const bool changed = ticks != value_;
    value_ = ticks;
    const auto life = guard();
    if (refresh) refreshText();
    if (life.alive() && changed) valueChanged.emit(value());
}

bool DoubleSpinBox::setValue(double n) {
    Tick ticks;
    if (!ticksFor(n, digits_, ticks)) return false;
    change(std::clamp(ticks, min_, max_), true);
    return true;
}

bool DoubleSpinBox::parseField(Tick& ticks) const {
    std::string raw;
    return numericPart(editor()->text(), raw) && parseDecimal(raw, digits_, ticks) && ticks >= min_ && ticks <= max_;
}

bool DoubleSpinBox::normalizedValue(std::string& text) const {
    Tick ticks;
    if (!parseField(ticks)) return false;
    text = format(ticks);
    return true;
}

void DoubleSpinBox::readField(bool commit) {
    Tick ticks;
    if (parseField(ticks)) change(ticks, false);
    else if (commit) inputRejected.emit();
}

void DoubleSpinBox::advance(int count, Tick amount) {
    if (!isEnabled() || isReadOnly() || !count) return;
    const Tick n = count < 0 ? -Tick(count) : Tick(count);
    if (wrapping()) {
        const Tick span = max_ - min_ + 1;
        Tick offset = value_ - min_;
        Tick delta = (count < 0 ? -amount : amount) % span;
        // 极大步数也不会产生 n * amount 的有符号溢出。
        for (Tick i = n; i; i >>= 1) {
            if (i & 1) offset = (offset + delta + span) % span;
            delta = (delta * 2) % span;
        }
        change(min_ + offset, true);
    } else if (count > 0) {
        change(n > (max_ - value_) / amount ? max_ : value_ + n * amount, true);
    } else {
        change(n > (value_ - min_) / amount ? min_ : value_ - n * amount, true);
    }
}

void DoubleSpinBox::stepPage(int direction) { advance(direction, page_); }
void DoubleSpinBox::stepBy(int steps) { advance(steps, step_); }
} // namespace nui

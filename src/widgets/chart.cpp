#include "nakedui/widgets/chart.h"
#include "nakedui/core/language.h"
#include "nakedui/graphics/path.h"
#include "nakedui/theme/theme.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <numbers>

namespace nui {
namespace {
std::string formatValue(double value) {
    char buf[48];
    auto result = std::to_chars(buf, buf + sizeof buf, value, std::chars_format::general, 5);
    return {buf, result.ptr};
}

const char* stateKey(Chart::State state) {
    switch (state) {
    case Chart::State::Empty: return "chart.empty";
    case Chart::State::Invalid: return "chart.invalid";
    case Chart::State::InvalidPie: return "chart.pieInvalid";
    case Chart::State::TooSmall: return "chart.small";
    default: return "";
    }
}

Color sectorColor(const Theme& theme, size_t index) {
    const Color colors[]{theme.accent, theme.success, theme.warning, Color::fromHex(0xA979DB),
                         Color::fromHex(0x22AFC6), theme.danger};
    return colors[index % std::size(colors)];
}
} // namespace

Chart::Chart(Widget* parent) : Widget(parent) {
    bindLanguage(*this, [this] { update(); });
}
Size Chart::sizeHint() const { return {dp(440), dp(240)}; }

void Chart::setType(Type type) {
    if (type == type_) return;
    type_ = type;
    update();
}

void Chart::setData(std::string name, std::vector<Datum> data) {
    name_ = std::move(name);
    data_ = std::move(data);
    setAccessibleLabel(name_);
    update();
}

Chart::Geometry Chart::chartGeometry() const {
    Geometry g;
    if (data_.empty()) return g;
    for (const auto& d : data_) {
        if (!std::isfinite(d.value)) { g.state = State::Invalid; return g; }
        g.minimum = std::min(g.minimum, d.value);
        g.maximum = std::max(g.maximum, d.value);
    }
    if (type_ == Type::Pie && (g.minimum < 0 || g.maximum == 0)) {
        g.state = State::InvalidPie;
        return g;
    }
    if (width() < dp(130) || height() < dp(82)) { g.state = State::TooSmall; return g; }
    g.state = State::Ready;
    const int pad = dp(10), header = name_.empty() ? pad : dp(32);
    if (type_ == Type::Pie) {
        const int legend = std::min(width() / 2, dp(150));
        const int available = width() - legend - 2 * pad;
        const int diameter = std::min(available, height() - header - pad);
        g.plot = {pad + (available - diameter) / 2, header + (height() - header - pad - diameter) / 2,
                  diameter, diameter};
        g.legend = {width() - legend, header, legend - pad, height() - header - pad};
        // 先除最大值再求和，避免两个合法的大数相加溢出。
        double total = 0;
        size_t last = 0;
        for (size_t i = 0; i < data_.size(); ++i) {
            total += data_[i].value / g.maximum;
            if (data_[i].value > 0) last = i;
        }
        double start = 0;
        for (size_t i = 0; i < data_.size(); ++i) {
            const double angle = data_[i].value / g.maximum * 360.0 / total;
            const double end = i == last ? 360.0 : std::min(360.0, start + angle);
            g.sectors.push_back({start, end - start});
            start = end;
        }
        return g;
    }

    g.plot = rect().adjusted(dp(62), header, pad, dp(26));
    g.legend = {g.plot.x, 0, g.plot.w, header};
    if (g.minimum == 0 && g.maximum == 0) { g.minimum = -1; g.maximum = 1; }
    const double scale = std::max(-g.minimum, g.maximum);
    const double high = g.maximum / scale, low = g.minimum / scale;
    const auto y = [&](double value) {
        const double offset = (high - value / scale) / (high - low);
        return g.plot.y + static_cast<int>(std::lround(offset * (g.plot.h - 1)));
    };
    g.zeroY = y(0);
    const double step = static_cast<double>(g.plot.w) / data_.size();
    const int barWidth = std::max(1, static_cast<int>(std::lround(step * 0.64)));
    for (size_t i = 0; i < data_.size(); ++i) {
        const int x = g.plot.x + std::min(g.plot.w - 1, static_cast<int>((i + 0.5) * step));
        const int top = y(data_[i].value);
        g.points.push_back({x, top});
        if (type_ == Type::Bar)
            g.bars.emplace_back(x - barWidth / 2, std::min(g.zeroY, top), barWidth, std::abs(g.zeroY - top));
    }
    return g;
}

void Chart::paintPie(Canvas& canvas, const Geometry& g) const {
    const auto& t = theme();
    const double radius = g.plot.w * 0.5;
    const double cx = g.plot.x + radius, cy = g.plot.y + radius;
    const int row = dp(22);
    const int capacity = std::max(1, g.legend.h / row);
    const int count = static_cast<int>(data_.size());
    for (int i = 0; i < count; ++i) {
        const auto [start, sweep] = g.sectors[i];
        const auto color = sectorColor(t, i);
        if (sweep == 360.0) canvas.fillEllipse(g.plot, color);
        else if (sweep > 0) {
            const double radians = sweep * std::numbers::pi / 180.0;
            // 采样弦的弓高小于四分之一设备像素。
            const int steps = std::max(1, static_cast<int>(std::ceil(radians * std::sqrt(radius / 2.0))));
            auto path = std::make_shared<PathData>();
            path->beginContour();
            path->addPoint(static_cast<float>(cx), static_cast<float>(cy));
            for (int j = 0; j <= steps; ++j) {
                const double angle = start * std::numbers::pi / 180.0 + radians * j / steps;
                path->addPoint(static_cast<float>(cx + radius * std::sin(angle)),
                               static_cast<float>(cy - radius * std::cos(angle)));
            }
            path->computeBounds();
            canvas.fillPath(path, Point{}, color);
        }
        if (i >= capacity) continue;
        const Rect line(g.legend.x, g.legend.y + row * i, g.legend.w, row);
        if (i == capacity - 1 && count > capacity) {
            canvas.drawText(line, tr("chart.more", {std::to_string(count - i)}), t.textSecondary, AlignLeft | AlignVCenter);
            continue;
        }
        const int side = dp(9);
        canvas.fillRect(Rect(line.x, line.y + (row - side) / 2, side, side), color);
        canvas.drawText(line.adjusted(dp(15), 0, 0, 0), data_[i].label + "  " + formatValue(data_[i].value),
                        t.textPrimary, AlignLeft | AlignVCenter);
    }
}

void Chart::paintAxes(Canvas& canvas, const Geometry& g) const {
    const auto& t = theme();
    const auto& plot = g.plot;
    const auto mark = [&](int y, double value) {
        canvas.drawLine(Point(plot.x, y), Point(plot.right() - 1, y), value == 0 ? t.borderStrong : t.border);
        canvas.drawText({0, y - dp(10), plot.x - dp(6), dp(20)}, formatValue(value), t.textSecondary,
                        AlignRight | AlignVCenter);
    };
    mark(plot.y, g.maximum);
    mark(plot.bottom() - 1, g.minimum);
    if (g.zeroY != plot.y && g.zeroY != plot.bottom() - 1) {
        if (std::min(g.zeroY - plot.y, plot.bottom() - 1 - g.zeroY) >= dp(18)) mark(g.zeroY, 0);
        else canvas.drawLine(Point(plot.x, g.zeroY), Point(plot.right() - 1, g.zeroY), t.borderStrong);
    }
    const int radius = dp(3);
    const int slots = std::max(1, plot.w / dp(52));
    const int every = std::max(1, (static_cast<int>(g.points.size()) + slots - 1) / slots);
    const int labelWidth = std::min(dp(76), static_cast<int>(plot.w * double(every) / g.points.size()));
    for (size_t i = 0; i < g.points.size(); ++i) {
        const auto point = g.points[i];
        if (type_ == Type::Bar) {
            if (!g.bars[i].isEmpty()) canvas.fillRect(g.bars[i], t.accent);
        } else {
            if (i) canvas.drawLine(g.points[i-1], point, t.accent, dp(2));
            canvas.fillEllipse(Rect(point.x - radius, point.y - radius, 2 * radius, 2 * radius), t.accent);
        }
        if (i % every == 0) {
            const int x = std::clamp(point.x - labelWidth / 2, plot.x, plot.right() - labelWidth);
            canvas.drawText({x, plot.bottom() + dp(2), labelWidth, dp(21)}, data_[i].label,
                            t.textSecondary, AlignHCenter | AlignVCenter);
        }
    }
}

void Chart::paint(Canvas& canvas) {
    const auto& t = theme();
    const auto g = chartGeometry();
    canvas.fillRect(rect(), t.surface);
    canvas.setFont({t.fontFamily, t.fontSmall, false, false});
    if (g.state != State::Ready) {
        canvas.drawText(rect(), tr(stateKey(g.state)), t.textSecondary, AlignHCenter | AlignVCenter);
        return;
    }
    if (!name_.empty()) {
        const int x = type_ == Type::Pie ? dp(10) : g.legend.x;
        if (type_ != Type::Pie) canvas.fillRect(Rect(x, dp(11), dp(12), dp(8)), t.accent);
        const int left = x + (type_ == Type::Pie ? 0 : dp(18));
        canvas.drawText({left, 0, width() - left, dp(30)}, name_, t.textPrimary, AlignLeft | AlignVCenter);
    }
    if (type_ == Type::Pie) paintPie(canvas, g);
    else paintAxes(canvas, g);
}
} // namespace nui

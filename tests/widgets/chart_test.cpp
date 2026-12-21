#include "nakedui/core/application.h"
#include "nakedui/core/language.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/widgets/chart.h"
#include "raster/display_list_canvas.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

using namespace nui;
namespace {
int failures = 0;
#define CHECK(expr) do { if (!(expr)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #expr); } } while (0)

DisplayList commands(Chart& chart) {
    DisplayList list;
    DisplayListCanvas canvas(list, chart.rect(), chart.scaleFactor());
    chart.paint(canvas);
    return list;
}

void state(Chart& chart, Chart::State expected, const std::string& key) {
    CHECK(chart.chartGeometry().state == expected);
    auto list = commands(chart);
    CHECK(std::any_of(list.cmds.begin(), list.cmds.end(), [&](const auto& cmd) {
        return cmd.type == CmdType::Text && cmd.text == tr(key);
    }));
}

void axes(Chart& chart) {
    chart.setData("温差", {{"甲",-10}, {"乙",10}, {"丙",30}, {"丁",0}});
    for (auto type : {Chart::Type::Line, Chart::Type::Bar}) {
        chart.setType(type);
        auto g = chart.chartGeometry();
        CHECK(g.state == Chart::State::Ready && g.minimum == -10 && g.maximum == 30);
        CHECK(g.points.size() == 4);
        if (g.points.size() != 4) return;
        const auto list = commands(chart);
        for (int i = 0; i < 4; ++i) {
            const double value = chart.data()[i].value;
            const double x = g.plot.x + (i + 0.5) * g.plot.w / 4;
            const double y = g.plot.y + (g.plot.h - 1) * (30 - value) / 40;
            CHECK(std::abs(g.points[i].x - x) <= 1 && std::abs(g.points[i].y - y) <= 1);
            if (type == Chart::Type::Line) {
                CHECK(std::any_of(list.cmds.begin(), list.cmds.end(), [&](const auto& cmd) {
                    return cmd.type == CmdType::FillEllipse && std::abs(cmd.rect.x + cmd.rect.w * 0.5 - x) <= 1 &&
                           std::abs(cmd.rect.y + cmd.rect.h * 0.5 - y) <= 1;
                }));
            } else {
                CHECK(g.bars.size() == 4);
                if (g.bars.size() != 4) return;
                const auto bar = g.bars[i];
                CHECK(std::abs(bar.h - std::abs(value) * (g.plot.h - 1) / 40.0) <= 1);
                CHECK(value < 0 ? bar.y == g.zeroY : bar.bottom() == g.zeroY);
                if (value != 0) CHECK(std::any_of(list.cmds.begin(), list.cmds.end(), [&](const auto& cmd) {
                    return cmd.type == CmdType::FillRect && cmd.rect == bar;
                }));
            }
        }
    }
    chart.setData("单项", {{"甲", -10}});
    auto g = chart.chartGeometry();
    CHECK(g.points.size() == 1 && g.points[0].x == g.plot.x + g.plot.w / 2);
    CHECK(g.zeroY == g.plot.y && g.bars[0].h == g.plot.h - 1);
    chart.setData("全零", {{"甲",0}, {"乙",0}});
    g = chart.chartGeometry();
    CHECK(g.minimum < 0 && g.maximum > 0 && g.bars[0].isEmpty() && g.points[1].y == g.zeroY);
    const auto max = std::numeric_limits<double>::max();
    chart.setData("极值", {{"a", max}, {"b",-max}});
    g = chart.chartGeometry();
    CHECK(g.points[0].y == g.plot.y && g.points[1].y == g.plot.bottom() - 1);
}

void pie(Chart& chart) {
    chart.setType(Chart::Type::Pie);
    chart.setData("管材", {{"甲", 1}, {"乙", 2}, {"丙", 3}, {"丁", 0}});
    auto g = chart.chartGeometry();
    CHECK(g.sectors.size() == 4 && g.plot.w == g.plot.h);
    if (g.sectors.size() != 4) return;
    CHECK(g.sectors[0].sweep == 60 && g.sectors[1].sweep == 120 && g.sectors[2].sweep == 180);
    CHECK(g.sectors[2].start == 180 && g.sectors[3].sweep == 0);
    int drawn = 0;
    for (const auto& cmd : commands(chart).cmds) {
        if (cmd.type != CmdType::FillPath) continue;
        CHECK(cmd.path && cmd.path->pointCount() > 2);
        if (!cmd.path || cmd.path->pointCount() < 3) continue;
        const auto& points = cmd.path->pts;
        const auto center = points[0];
        const auto radius = g.plot.w * 0.5;
        CHECK(std::abs(center.x - g.plot.x - radius) <= 1 && std::abs(center.y - g.plot.y - radius) <= 1);
        double degrees = 0;
        for (size_t i = 2; i < points.size(); ++i) {
            const double ax = points[i - 1].x - center.x, ay = points[i - 1].y - center.y;
            const double bx = points[i].x - center.x, by = points[i].y - center.y;
            CHECK(std::abs(std::hypot(bx, by) - radius) <= 1);
            degrees += std::atan2(ax * by - ay * bx, ax * bx + ay * by) * 180.0 / std::acos(-1.0);
        }
        CHECK(drawn < 3 && std::abs(degrees - g.sectors[drawn].sweep) < 0.01);
        ++drawn;
    }
    CHECK(drawn == 3);
    for (auto value : {1.0, std::numeric_limits<double>::max(), std::numeric_limits<double>::min()}) {
        chart.setData("等分", std::vector<Chart::Datum>(17, {"x", value}));
        double sum = 0;
        for (const auto sector : chart.chartGeometry().sectors) {
            CHECK(std::abs(sector.start - sum) < 1e-10);
            sum += sector.sweep;
        }
        CHECK(std::abs(sum - 360) < 1e-10);
    }
    chart.setData("负值", {{"a", -1}, {"b", 2}});
    state(chart, Chart::State::InvalidPie, "chart.pieInvalid");
    chart.setData("零", {{"a", 0}});
    state(chart, Chart::State::InvalidPie, "chart.pieInvalid");
    chart.setData("单项", {{"a", 1}});
    CHECK(chart.chartGeometry().sectors[0].sweep == 360);
    const auto full = commands(chart);
    CHECK(std::any_of(full.cmds.begin(), full.cmds.end(), [](const auto& c) { return c.type == CmdType::FillEllipse; }));
}
} // namespace
int main() {
    if (!Application::instance().init()) return 2;
    Chart chart;
    for (int width : {340, 650, 1241}) {
        chart.resize(chart.dp(width), chart.dp(width / 2));
        chart.setData("", {});
        state(chart, Chart::State::Empty, "chart.empty");
        axes(chart);
        pie(chart);
    }
    chart.setData("错误", {{"a",std::numeric_limits<double>::infinity()}});
    state(chart, Chart::State::Invalid, "chart.invalid");
    chart.resize(50, 30);
    chart.setData("尺寸", {{"a", 1}});
    state(chart, Chart::State::TooSmall, "chart.small");
    std::printf("chart failures=%d\n", failures);
    return failures ? 1 : 0;
}

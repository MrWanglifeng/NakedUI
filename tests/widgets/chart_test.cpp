#include "nakedui/core/application.h"
#include "nakedui/core/language.h"
#include "nakedui/core/window.h"
#include "nakedui/anim/anim.h"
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
// 饼图表面：分片必须是平涂，片间用背景色切缝，不能有"每片一块亮斑 + 中央白球"的伪立体。
void pieSurface(Chart& chart) {
    chart.setType(Chart::Type::Pie);
    chart.setData("管材", {{"甲", 1}, {"乙", 2}, {"丙", 3}, {"丁", 4}});
    const auto g = chart.chartGeometry();
    CHECK(g.sectors.size() == 4);
    const auto list = commands(chart);
    Color surface;
    for (const auto& cmd : list.cmds)
        if (cmd.type == CmdType::FillRect && cmd.rect == chart.rect()) surface = cmd.color;
    const int radius = g.plot.w / 2;
    // 圆心按绘制端的口径算（plot.w 为奇数时半径是 .5，lround 进位），否则会差半个像素
    const Point center(static_cast<int>(std::lround(g.plot.x + g.plot.w * 0.5)),
                       static_cast<int>(std::lround(g.plot.y + g.plot.h * 0.5)));
    int paths = 0, separators = 0, glowBalls = 0;
    for (const auto& cmd : list.cmds) {
        if (cmd.type == CmdType::FillPath) {
            ++paths;
            CHECK(!cmd.brush.isGradient()); // 平涂：视角统一，不会每片各亮一块
        }
        if (cmd.type == CmdType::FillEllipse) {
            CHECK(!cmd.brush.isGradient());
            // 白色球面高光已经删掉，任何大而淡的白团都算回归
            if (cmd.color.r > 200 && cmd.color.g > 200 && cmd.color.b > 200 && cmd.color.a < 96) ++glowBalls;
        }
        if (cmd.type == CmdType::Line && cmd.color == surface) {
            ++separators;
            CHECK(cmd.p0 == center); // 切缝从圆心起，端点落在圆周上
            const double dx = cmd.p1.x - center.x, dy = cmd.p1.y - center.y;
            CHECK(std::abs(std::hypot(dx, dy) - radius) <= 2);
        }
    }
    CHECK(paths == 4);
    CHECK(separators == 4); // 四片 = 四条分界，每条只画一次（0° 那条不会重复）
    CHECK(glowBalls == 0);
    // 单一片额占满整圆时没有缝，也就没有切缝线
    chart.setData("独占", {{"甲", 5}});
    const auto full = commands(chart);
    CHECK(std::none_of(full.cmds.begin(), full.cmds.end(),
                       [&](const auto& c) { return c.type == CmdType::Line && c.color == surface; }));
}
// 入场与数据切换：动画只在"挂上窗口"时播，几何 API 始终给终态。
void animations() {
    Window host("chart anim");
    host.resize(620, 420);
    auto* chartPtr = new Chart(&host);
    Chart& chart = *chartPtr;
    chart.resize(chart.dp(440), chart.dp(240));

    // ---- 柱状入场：第一帧高度为 0，中间帧在长，收尾精确落到终态 ----
    chart.setType(Chart::Type::Bar);
    chart.setData("温差", {{"甲", 10}, {"乙", 20}, {"丙", 5}});
    const auto g = chart.chartGeometry();
    CHECK(g.bars.size() == 3);
    if (g.bars.size() != 3) return;
    const Rect target = g.bars[1];
    // 柱体正面是唯一一条"同 x、同宽"的 FillRect（左侧高光只有 1px 宽）
    const auto faceHeight = [&]() {
        for (const auto& c : commands(chart).cmds)
            if (c.type == CmdType::FillRect && c.rect.x == target.x && c.rect.w == target.w) return c.rect.h;
        return -1;
    };
    const int born = faceHeight();
    CHECK(born <= 0); // 入场起点：还没长出来（高度为 0 时整根柱不画，返回 -1）
    anim::tickAll(48.0);
    const int mid = faceHeight();
    CHECK(mid > 0 && mid < target.h);
    for (int i = 0; i < 30; ++i) anim::tickAll(16.0);
    CHECK(faceHeight() == target.h);

    // ---- 折线入场：按弧长描线，笔尖从左往右走，中间帧的线还没走到最后一个点 ----
    chart.setType(Chart::Type::Line);
    const auto lineEnds = [&](Chart& c) {
        // 只认折线本身的线（主色）：网格/零轴线也是 Line 指令，不能混进来。
        // 每条折线段画两次（辉光 + 主色），辉光 alpha 48、主色 255 —— 两者端点都是笔尖。
        const Color accent = c.theme().accent;
        int count = 0, furthest = -1000000;
        for (const auto& cmd : commands(c).cmds) {
            if (cmd.type != CmdType::Line) continue;
            if (cmd.color.r != accent.r || cmd.color.g != accent.g || cmd.color.b != accent.b) continue;
            ++count;
            furthest = std::max(furthest, cmd.p1.x);
        }
        return std::pair<int, int>{count, furthest};
    };
    const auto finalPts = chart.chartGeometry().points;
    CHECK(finalPts.size() >= 3);
    if (finalPts.size() < 3) return;
    const int lastX = finalPts.back().x;

    const auto [startCount, startX] = lineEnds(chart);
    CHECK(startCount == 0);                       // 入场起点：一笔都还没画
    anim::tickAll(120.0);
    const auto [midCount, midX] = lineEnds(chart);
    CHECK(midCount > 0);                          // 中间帧在描线
    CHECK(midX < lastX);                          // 还没走到尽头（不是整条一次出现）
    for (int i = 0; i < 40; ++i) anim::tickAll(16.0);
    const auto [endCount, endX] = lineEnds(chart);
    CHECK(endX == lastX);                         // 收尾精确落到最后一个数据点
    CHECK(endCount == 2 * (static_cast<int>(finalPts.size()) - 1));  // 终态：每段各一条辉光 + 一条主色

    // ---- 饼图入场：扇区扫开，起点无填充路径，终态四片 ----
    chart.setType(Chart::Type::Pie);
    chart.setData("管材", {{"甲", 1}, {"乙", 2}, {"丙", 3}, {"丁", 4}});
    const auto countPaths = [&](Chart& c) {
        int n = 0;
        for (const auto& cmd : commands(c).cmds)
            if (cmd.type == CmdType::FillPath) ++n;
        return n;
    };
    CHECK(countPaths(chart) == 0);
    anim::tickAll(48.0);
    const int sweeping = countPaths(chart);
    CHECK(sweeping > 0 && sweeping <= 4);
    for (int i = 0; i < 30; ++i) anim::tickAll(16.0);
    CHECK(countPaths(chart) == 4);

    // ---- 数据切换：同项数时逐项插值，不能一帧跳到新值 ----
    chart.setType(Chart::Type::Bar);
    chart.setData("温差", {{"甲", 10}, {"乙", 20}, {"丙", 5}});
    for (int i = 0; i < 30; ++i) anim::tickAll(16.0);
    const int beforeHeight = chart.chartGeometry().bars[1].h;
    chart.setData("温差", {{"甲", 10}, {"乙", 4}, {"丙", 20}});
    const Rect next = chart.chartGeometry().bars[1];
    const auto nextHeight = [&]() {
        for (const auto& c : commands(chart).cmds)
            if (c.type == CmdType::FillRect && c.rect.x == next.x && c.rect.w == next.w) return c.rect.h;
        return -1;
    };
    const int start = nextHeight();
    CHECK(start != next.h);                 // 没有先跳到新值
    CHECK(std::abs(start - beforeHeight) <= 2); // 从旧值这一侧起步
    anim::tickAll(96.0);
    const int between = nextHeight();
    CHECK(between < std::max(start, next.h) && between > std::min(start, next.h));
    for (int i = 0; i < 40; ++i) anim::tickAll(16.0);
    CHECK(std::abs(nextHeight() - next.h) <= 1);
    delete chartPtr;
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
        pieSurface(chart);
    }
    chart.setData("错误", {{"a",std::numeric_limits<double>::infinity()}});
    state(chart, Chart::State::Invalid, "chart.invalid");
    chart.resize(50, 30);
    chart.setData("尺寸", {{"a", 1}});
    state(chart, Chart::State::TooSmall, "chart.small");
    animations();
    std::printf("chart failures=%d\n", failures);
    return failures ? 1 : 0;
}

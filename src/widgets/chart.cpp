#include "nakedui/widgets/chart.h"
#include "nakedui/anim/anim.h"
#include "nakedui/anim/easing.h"
#include "nakedui/core/color_util.h"
#include "nakedui/core/language.h"
#include "nakedui/graphics/brush.h"
#include "nakedui/graphics/path.h"
#include "nakedui/theme/theme.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <memory>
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

// 立体化配色：亮面提亮、暗面压深，都从基础色按比例混合，换主题时整套自动跟着变。
Color lift(Color base) { return mixColor(base, Color(255, 255, 255), 0.28f); }
Color sink(Color base) { return mixColor(base, Color(0, 0, 0), 0.30f); }

// 一块四边形（3D 柱体的侧面/顶面）。用路径填充，四角都能精确落位。
void fillQuad(Canvas& c, Point a, Point b, Point d, Point e, const Color& color) {
    auto path = std::make_shared<PathData>();
    path->beginContour();
    path->addPoint(static_cast<float>(a.x), static_cast<float>(a.y));
    path->addPoint(static_cast<float>(b.x), static_cast<float>(b.y));
    path->addPoint(static_cast<float>(d.x), static_cast<float>(d.y));
    path->addPoint(static_cast<float>(e.x), static_cast<float>(e.y));
    path->computeBounds();
    c.fillPath(path, Point{}, color);
}

// 柱体：正面用上亮下暗的竖向渐变，右侧加一块压暗的侧面、顶部（正向柱）或底部（负向柱）
// 再补一块提亮的收口面，读出"厚度"。正面必须还是 fillRect(bar) 这一条指令——
// 几何不变，chart_test 里按 bars[i] 精确比对矩形的那条断言才继续成立。
void paintBar3d(Canvas& c, const Rect& bar, bool positive, const Theme& t) {
    const int depth = std::max(2, std::min(t.radiusLarge / 2, std::max(2, bar.w / 3)));
    const int liftY = std::max(1, depth / 2);
    const Color base = t.accent;
    const Color light = lift(base);
    const Color dark = sink(base);

    if (positive) {
        // 顶部收口
        fillQuad(c, Point(bar.x, bar.y), Point(bar.right(), bar.y), Point(bar.right() + depth, bar.y - liftY),
                 Point(bar.x + depth, bar.y - liftY), light);
        // 右侧厚度
        fillQuad(c, Point(bar.right(), bar.y), Point(bar.right() + depth, bar.y - liftY),
                 Point(bar.right() + depth, bar.bottom() - liftY), Point(bar.right(), bar.bottom()), dark);
    } else {
        fillQuad(c, Point(bar.x, bar.bottom()), Point(bar.right(), bar.bottom()),
                 Point(bar.right() + depth, bar.bottom() + liftY), Point(bar.x + depth, bar.bottom() + liftY), dark);
        fillQuad(c, Point(bar.right(), bar.y), Point(bar.right() + depth, bar.y + liftY),
                 Point(bar.right() + depth, bar.bottom() + liftY), Point(bar.right(), bar.bottom()), sink(dark));
    }
    // 正面：渐变让柱体有体积感
    Brush face = Brush::linear(bar, true).stop(0.f, positive ? light : base).stop(1.f, positive ? base : light);
    c.fillRect(bar, face);
    // 正面左侧一条 1px 高光，模拟受光边
    c.fillRect(Rect(bar.x, bar.y, std::max(1, c.scaleFactor() >= 1.5f ? 2 : 1), bar.h), lift(light));
}
} // namespace

Chart::Chart(Widget* parent) : Widget(parent) {
    bindLanguage(*this, [this] { update(); });
}
Size Chart::sizeHint() const { return {dp(440), dp(240)}; }

void Chart::setType(Type type) {
    if (type == type_) return;
    type_ = type;
    // 换图型等于换一套形状，逐项插值没有意义：直接重播入场。
    if (window()) startEnter();
    else enter01_ = 1.f;
    update();
}

void Chart::setData(std::string name, std::vector<Datum> data) {
    // 入场/数据切换只在"真的上屏"时播：没进窗口（单元测试、离屏构造）就是终态，
    // 免得绘制结果依赖挂表回调的时机。
    const bool animate = window() != nullptr;
    const bool sameShape = !data_.empty() && !data.empty() && data_.size() == data.size();
    name_ = std::move(name);
    if (animate && enter01_ >= 0.999f && dataMix01_ >= 0.999f && sameShape) {
        prevData_ = data_;
        data_ = std::move(data);
        startDataMix();
    } else {
        data_ = std::move(data);
        prevData_.clear();
        dataMix01_ = 1.f;
        if (animate) startEnter();
        else enter01_ = 1.f;
    }
    setAccessibleLabel(name_);
    update();
}

void Chart::startEnter() {
    enterStarted_ = true;
    enter01_ = 0.f;
    // 折线的"描线"是这一组动画里唯一有方向性的动作，180ms 只够眨一下眼：
    // 按总长度给足时间（但仍受"减少动画"总开关管），其余图型沿用主题的入场时长。
    const int baseMs = theme().motionEnterMs > 0 ? theme().motionEnterMs : 180;
    // 折线画线用 inOutCubic：outCubic 前 1/4 时间就走完一半多，笔尖会"窜"到中间再磨蹭收尾；
    // 进出对称的曲线才像一支匀速起笔、收笔的笔。
    const int ms = type_ == Type::Line ? std::max(kLineDrawMs, baseMs) : baseMs;
    anim::transition(this, enter01_, 1.f, ms, type_ == Type::Line ? ease::inOutCubic() : ease::outCubic());
    update();
}

void Chart::startDataMix() {
    dataMix01_ = 0.f;
    anim::transition(this, dataMix01_, 1.f, 200, ease::outCubic());
    if (dataMix01_ >= 0.999f) prevData_.clear();   // 动效被关掉：不留旧数据
    update();
}

Chart::Geometry Chart::chartGeometry() const { return geometryFor(data_); }

Chart::Geometry Chart::geometryFor(const std::vector<Datum>& data) const {
    Geometry g;
    if (data.empty()) return g;
    for (const auto& d : data) {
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
        for (size_t i = 0; i < data.size(); ++i) {
            total += data[i].value / g.maximum;
            if (data[i].value > 0) last = i;
        }
        double start = 0;
        for (size_t i = 0; i < data.size(); ++i) {
            const double angle = data[i].value / g.maximum * 360.0 / total;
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
    const double step = static_cast<double>(g.plot.w) / data.size();
    const int barWidth = std::max(1, static_cast<int>(std::lround(step * 0.64)));
    for (size_t i = 0; i < data.size(); ++i) {
        const int x = g.plot.x + std::min(g.plot.w - 1, static_cast<int>((i + 0.5) * step));
        const int top = y(data[i].value);
        g.points.push_back({x, top});
        if (type_ == Type::Bar)
            g.bars.emplace_back(x - barWidth / 2, std::min(g.zeroY, top), barWidth, std::abs(g.zeroY - top));
    }
    return g;
}

Chart::Geometry Chart::effectiveGeometry() const {
    Geometry g = geometryFor(data_);
    if (g.state != State::Ready) return g;
    // 1) 数据切换：新旧两份几何逐项插值（项数/图型不一致时上面已退回"直接换 + 重播入场"）
    if (dataMix01_ < 0.999f && !prevData_.empty() && prevData_.size() == data_.size()) {
        const Geometry p = geometryFor(prevData_);
        if (p.state == State::Ready && p.bars.size() == g.bars.size() && p.points.size() == g.points.size() &&
            p.sectors.size() == g.sectors.size()) {
            const float m = std::clamp(dataMix01_, 0.f, 1.f);
            for (size_t i = 0; i < g.bars.size(); ++i) g.bars[i] = anim::lerp(p.bars[i], g.bars[i], m);
            for (size_t i = 0; i < g.points.size(); ++i) g.points[i] = anim::lerp(p.points[i], g.points[i], m);
            for (size_t i = 0; i < g.sectors.size(); ++i) {
                g.sectors[i].start = anim::lerp(p.sectors[i].start, g.sectors[i].start, m);
                g.sectors[i].sweep = anim::lerp(p.sectors[i].sweep, g.sectors[i].sweep, m);
            }
            g.zeroY = anim::lerp(p.zeroY, g.zeroY, m);
            g.minimum = anim::lerp(p.minimum, g.minimum, m);
            g.maximum = anim::lerp(p.maximum, g.maximum, m);
        }
    }
    // 2) 入场：柱从零轴长出、扇区顺时针扫开（折线在 paintAxes 里用裁切揭示）
    if (enter01_ < 0.999f) {
        const float e = std::clamp(enter01_, 0.f, 1.f);
        if (type_ == Type::Bar) {
            for (auto& bar : g.bars) {
                const int h = static_cast<int>(std::lround(bar.h * e));
                bar.y = bar.bottom() - h;
                bar.h = h;
            }
        } else if (type_ == Type::Pie) {
            for (auto& s : g.sectors) {
                s.start *= e;
                s.sweep *= e;
            }
        }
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
    // 饼底投影：让圆盘从底面上"浮"起来，避免纯平面色块的廉价感
    if (canvas.caps().shadow && radius > 4) {
        Canvas::ShadowSpec shadow;
        shadow.dy = static_cast<float>(dp(4));
        shadow.blur = static_cast<float>(dp(16));
        shadow.color = Color(0, 0, 0, 46);
        canvas.drawShadow(g.plot, static_cast<int>(radius), shadow);
    }
    const auto sectorPoint = [&](double degrees) {
        const double angle = degrees * std::numbers::pi / 180.0;
        return Point(static_cast<int>(std::lround(cx + radius * std::sin(angle))),
                     static_cast<int>(std::lround(cy - radius * std::cos(angle))));
    };
    for (int i = 0; i < count; ++i) {
        const auto [start, sweep] = g.sectors[i];
        const auto color = sectorColor(t, i);
        // 平涂本色。原来每片都以整饼圆心为基准做径向渐变，六片各自在圆心偏左的位置亮一块，
        // 拼起来就是一圈互不衔接的斑块——商务图表最忌讳这种"塑料球面"伪立体。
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
    }
    if (count > 1 && radius > 6) {
        // 分片用背景色切缝：留白比描边干净，颜色关系也不依赖主题色深浅。
        // 只切 1dp：深色主题下背景色偏黑，缝一宽就变成一圈粗黑描边。
        const int gap = std::max(1, dp(1));
        for (int i = 0; i < count; ++i) {
            const auto [start, sweep] = g.sectors[i];
            // 最后一片的起始角等于 360°，和第一片的 0° 是同一条缝，跳过避免叠两道
            if (sweep >= 359.9 || start >= 359.9) continue;
            canvas.drawLine(Point(static_cast<int>(std::lround(cx)), static_cast<int>(std::lround(cy))),
                            sectorPoint(start), t.surface, gap);
        }
    }
    for (int i = 0; i < count; ++i) {
        if (i >= capacity) break;
        const auto color = sectorColor(t, i);
        const Rect line(g.legend.x, g.legend.y + row * i, g.legend.w, row);
        if (i == capacity - 1 && count > capacity) {
            canvas.drawText(line, tr("chart.more", {std::to_string(count - i)}), t.textSecondary, AlignLeft | AlignVCenter);
            continue;
        }
        const int side = dp(9);
        const Rect swatch(line.x, line.y + (row - side) / 2, side, side);
        canvas.fillRoundRect(swatch, dp(2),
                             Brush::linear(swatch, true).stop(0.f, lift(color)).stop(1.f, sink(color)));
        canvas.drawText(line.adjusted(dp(15), 0, 0, 0), data_[i].label + "  " + formatValue(data_[i].value),
                        t.textPrimary, AlignLeft | AlignVCenter);
    }
}

void Chart::paintAxes(Canvas& canvas, const Geometry& g) const {
    const auto& t = theme();
    const auto& plot = g.plot;
    // 刻度线压淡：立体化的柱/线才是主体，网格只做参考
    const auto mark = [&](int y, double value) {
        canvas.drawLine(Point(plot.x, y), Point(plot.right() - 1, y),
                        value == 0 ? t.borderStrong.withAlpha(200) : t.border.withAlpha(150));
        canvas.drawText({0, y - dp(10), plot.x - dp(6), dp(20)}, formatValue(value), t.textSecondary,
                        AlignRight | AlignVCenter);
    };
    mark(plot.y, g.maximum);
    mark(plot.bottom() - 1, g.minimum);
    if (g.zeroY != plot.y && g.zeroY != plot.bottom() - 1) {
        if (std::min(g.zeroY - plot.y, plot.bottom() - 1 - g.zeroY) >= dp(18)) mark(g.zeroY, 0);
        else canvas.drawLine(Point(plot.x, g.zeroY), Point(plot.right() - 1, g.zeroY), t.borderStrong);
    }

    const double zero = g.zeroY;
    if (type_ == Type::Line) {
        paintLineDraw(canvas, g);
        return;
    }
    const int slots = std::max(1, plot.w / dp(52));
    const int every = std::max(1, (static_cast<int>(g.points.size()) + slots - 1) / slots);
    const int labelWidth = std::min(dp(76), static_cast<int>(plot.w * double(every) / g.points.size()));
    for (size_t i = 0; i < g.points.size(); ++i) {
        const auto point = g.points[i];
        if (!g.bars[i].isEmpty()) paintBar3d(canvas, g.bars[i], g.bars[i].bottom() == zero, t);
        if (i % every == 0) {
            const int x = std::clamp(point.x - labelWidth / 2, plot.x, plot.right() - labelWidth);
            canvas.drawText({x, plot.bottom() + dp(2), labelWidth, dp(21)}, data_[i].label,
                            t.textSecondary, AlignHCenter | AlignVCenter);
        }
    }
}

// 折线入场：按弧长把曲线"描"出来，笔尖处带一颗亮点，数据点随笔尖到达逐个弹出。
// 之前用的是"按宽度裁切 + 整块淡入"：裁切线扫过的同时整体还在变亮，两件事互相掩盖，
// 观感上几乎看不出在画线（尤其曲线斜着走的时候，宽度裁切的前几帧只是露出一个很小的三角）。
void Chart::paintLineDraw(Canvas& canvas, const Geometry& g) const {
    const auto& t = theme();
    const auto& plot = g.plot;
    const auto& pts = g.points;
    if (pts.size() < 2) return;

    // 弧长参数化：progress ∈ [0,1] 映射到折线总长上的一个位置。
    std::vector<float> cum(pts.size(), 0.f);
    for (size_t i = 1; i < pts.size(); ++i) {
        cum[i] = cum[i - 1] + static_cast<float>(std::hypot(static_cast<double>(pts[i].x - pts[i - 1].x),
                                                           static_cast<double>(pts[i].y - pts[i - 1].y)));
    }
    const float total = cum.back();
    const float progress = std::clamp(enter01_, 0.f, 1.f);
    const float head = total * progress;

    // 已经完整走过的最后一段下标 + 笔尖位置（在最后一段上做线性插值）。
    size_t lastFull = 0;
    Point headPt = pts.front();
    for (size_t i = 1; i < pts.size(); ++i) {
        if (cum[i] <= head) {
            lastFull = i;
            headPt = pts[i];
            continue;
        }
        const float seg = cum[i] - cum[i - 1];
        const float f = seg > 0.0001f ? (head - cum[i - 1]) / seg : 0.f;
        headPt = Point(static_cast<int>(std::lround(pts[i - 1].x + (pts[i].x - pts[i - 1].x) * f)),
                       static_cast<int>(std::lround(pts[i - 1].y + (pts[i].y - pts[i - 1].y) * f)));
        break;
    }
    const bool drawing = progress < 0.999f;
    const int zeroY = std::clamp<int>(g.zeroY, plot.y, plot.bottom());

    // 面积渐变只铺到笔尖：整块面积一次出现会把"正在画"的感觉冲淡。
    // 起笔那一帧面积还是零宽，画出来是一条 1px 竖线，直接跳过。
    if (progress > 0.01f) {
        auto area = std::make_shared<PathData>();
        area->beginContour();
        area->addPoint(static_cast<float>(pts.front().x), static_cast<float>(zeroY));
        for (size_t i = 0; i <= lastFull; ++i)
            area->addPoint(static_cast<float>(pts[i].x), static_cast<float>(pts[i].y));
        area->addPoint(static_cast<float>(headPt.x), static_cast<float>(headPt.y));
        area->addPoint(static_cast<float>(headPt.x), static_cast<float>(zeroY));
        area->computeBounds();
        canvas.fillPath(area, Point{}, Brush::linear(plot, true)
                                  .stop(0.f, t.accent.withAlpha(96))
                                  .stop(1.f, t.accent.withAlpha(6)));
    }

    // 线：先一条低透明粗线做辉光，再压主色细线；最后一段只画到笔尖。
    for (size_t i = 1; i <= lastFull; ++i) {
        canvas.drawLine(pts[i - 1], pts[i], t.accent.withAlpha(48), dp(6));
        canvas.drawLine(pts[i - 1], pts[i], t.accent, dp(2));
    }
    if (drawing && (headPt.x != pts[lastFull].x || headPt.y != pts[lastFull].y)) {
        canvas.drawLine(pts[lastFull], headPt, t.accent.withAlpha(48), dp(6));
        canvas.drawLine(pts[lastFull], headPt, t.accent, dp(2));
    }

    // 数据点：外圈柔光 + 中心实点 + 一圈底色描边，做出"浮起的小球"；
    // 入场时随笔尖到达原地放大，笔尖没到的点不画。起笔前（笔还没走）什么都不画，
    // 否则第一颗点会以 15% 大小落在轴上，看着像一粒灰。
    const int radius = dp(3);
    const bool penStarted = !drawing || progress > 0.02f;
    for (size_t i = 0; penStarted && i < pts.size(); ++i) {
        if (drawing && cum[i] > head) break;
        float pop = 1.f;
        if (drawing) {
            const float travel = std::max(1.f, static_cast<float>(dp(16)));
            pop = std::clamp((head - cum[i]) / travel + 0.15f, 0.15f, 1.f);
        }
        const int r = std::max(1, static_cast<int>(std::lround(static_cast<float>(radius) * pop)));
        const int halo = r + static_cast<int>(std::lround(static_cast<float>(dp(3)) * pop));
        canvas.fillEllipse(Rect(pts[i].x - halo, pts[i].y - halo, 2 * halo, 2 * halo),
                           t.accent.withAlpha(static_cast<int>(48.f * pop)));
        canvas.fillEllipse(Rect(pts[i].x - r - 1, pts[i].y - r - 1, 2 * r + 2, 2 * r + 2), t.surface);
        canvas.fillEllipse(Rect(pts[i].x - r, pts[i].y - r, 2 * r, 2 * r),
                           Brush::radial(PointF(static_cast<float>(pts[i].x - r * 0.35f),
                                                static_cast<float>(pts[i].y - r * 0.45f)),
                                         static_cast<float>(r * 1.6f))
                               .stop(0.f, lift(t.accent))
                               .stop(1.f, sink(t.accent)));
    }

    // 笔尖高亮：画到最后自然消失（不然终点会多出一颗和末点重合的双点）。
    // 起笔那一两帧也不画：进度 0 时线长为 0，只留一颗亮点会像"凭空多了一个点"。
    if (drawing && progress > 0.02f) {
        const float fadeTail = std::clamp((1.f - progress) / 0.12f, 0.f, 1.f);
        const int hx = headPt.x, hy = headPt.y;
        const int glow = dp(7);
        canvas.fillEllipse(Rect(hx - glow, hy - glow, 2 * glow, 2 * glow),
                           t.accent.withAlpha(static_cast<int>(90.f * fadeTail)));
        canvas.fillEllipse(Rect(hx - dp(3), hy - dp(3), dp(6), dp(6)),
                           lift(t.accent).withAlpha(static_cast<int>(255.f * fadeTail)));
    }

    // x 轴标签：入场时只标已经走过的点，跟着笔尖一个个出现。
    const int slots = std::max(1, plot.w / dp(52));
    const int every = std::max(1, (static_cast<int>(pts.size()) + slots - 1) / slots);
    const int labelWidth = std::min(dp(76), static_cast<int>(plot.w * double(every) / pts.size()));
    for (size_t i = 0; i < pts.size(); ++i) {
        if (i % every != 0) continue;
        if (drawing && cum[i] > head) continue;
        const int x = std::clamp(pts[i].x - labelWidth / 2, plot.x, plot.right() - labelWidth);
        canvas.drawText({x, plot.bottom() + dp(2), labelWidth, dp(21)}, data_[i].label,
                        t.textSecondary, AlignHCenter | AlignVCenter);
    }
}

void Chart::paint(Canvas& canvas) {
    const auto& t = theme();
    // 数据先设好、之后才挂上窗口的控件：第一次上屏时补播入场（只补一次）
    if (window() && !enterStarted_) startEnter();
    const auto g = effectiveGeometry();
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
    // 入场时整块淡入：饼图靠扇区扫开、柱状靠长高，各自动作已经够清楚；
    // 折线是"笔尖描线"，再叠整块淡入会把描线过程糊掉，所以折线不吃这一层。
    const bool fading = enter01_ < 0.999f && type_ != Type::Line;
    if (fading) canvas.beginOpacity(std::clamp(enter01_, 0.f, 1.f));
    if (type_ == Type::Pie) paintPie(canvas, g);
    else paintAxes(canvas, g);
    if (fading) canvas.endOpacity();
}
} // namespace nui

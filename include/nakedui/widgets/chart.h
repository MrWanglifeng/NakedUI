#pragma once
#include "nakedui/core/widget.h"
#include <string>
#include <vector>

namespace nui {

// 单系列分类图。三种图共用数据和图例，坐标为控件局部设备像素。
class Chart final : public Widget {
public:
    enum class Type { Line, Bar, Pie };
    enum class State { Ready, Empty, Invalid, InvalidPie, TooSmall };
    struct Datum { std::string label; double value = 0; };
    // 正上方为 0°，顺时针。零值保留一个角度为零的扇区，索引与数据一致。
    struct Sector { double start, sweep; };
    struct Geometry {
        State state = State::Empty;
        Rect plot, legend;
        double minimum = 0, maximum = 0;
        int zeroY = 0;
        std::vector<Point> points;
        std::vector<Rect> bars;
        std::vector<Sector> sectors;
    };
    explicit Chart(Widget* parent = nullptr);
    void setType(Type type);
    Type type() const { return type_; }
    void setData(std::string seriesName, std::vector<Datum> data);
    const std::vector<Datum>& data() const { return data_; }
    const std::string& seriesName() const { return name_; }
    Geometry chartGeometry() const;
    Size sizeHint() const override;
    void paint(Canvas& canvas) override;
private:
    void paintPie(Canvas& canvas, const Geometry& geometry) const;
    void paintAxes(Canvas& canvas, const Geometry& geometry) const;
    // 折线入场：按弧长把曲线描到 enter01_ 对应的位置，笔尖带亮点、数据点逐个弹出
    void paintLineDraw(Canvas& canvas, const Geometry& geometry) const;
    // 折线描线时长：方向性动作需要时间才看得出来（其余图型沿用 theme().motionEnterMs）
    static constexpr int kLineDrawMs = 520;
    // 按数据算出终态几何（chartGeometry 就是它 + 当前数据）
    Geometry geometryFor(const std::vector<Datum>& data) const;
    // 入场（柱高从零轴长出 / 折线按弧长描线 / 饼图扇区扫开）
    void startEnter();
    // 数据切换：旧数据 → 新数据逐项插值（调用前把旧数据放进 prevData_）
    void startDataMix();
    // paint 用的几何：把数据混合与入场进度揉进 bars / points / sectors
    Geometry effectiveGeometry() const;
    bool animating() const { return enter01_ < 0.999f || dataMix01_ < 0.999f; }

    std::string name_;
    std::vector<Datum> data_;
    Type type_ = Type::Line;
    // ---- 动画状态（只影响绘制，chartGeometry() 永远返回终态）----
    float enter01_ = 1.f;
    float dataMix01_ = 1.f;
    bool enterStarted_ = false;
    std::vector<Datum> prevData_;
};
} // namespace nui

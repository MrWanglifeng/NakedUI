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
    std::string name_;
    std::vector<Datum> data_;
    Type type_ = Type::Line;
};
} // namespace nui

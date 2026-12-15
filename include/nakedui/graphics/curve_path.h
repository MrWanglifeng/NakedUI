#pragma once

#include "geometry.h"
#include "path.h"
#include "stroke.h"
#include "transform.h"

#include <cstdint>
#include <vector>

namespace nui {

// A compact PDF/SVG-like path. Control points are retained until the caller
// chooses a device-space tolerance for flattening.
class CurvePath {
public:
    enum class Command : uint8_t { Move, Line, Quad, Cubic, Close };
    void clear();
    void moveTo(float x, float y);
    void lineTo(float x, float y);
    void quadTo(float cx, float cy, float x, float y);
    void cubicTo(float c1x, float c1y, float c2x, float c2y, float x, float y);
    void close();
    bool empty() const { return commands_.empty(); }
    size_t commandCount() const { return commands_.size(); }

    void flatten(const Mat2x3& transform, PathData& out,
                 std::vector<uint8_t>& closed, float tolerance = 0.125f) const;

private:
    std::vector<Command> commands_;
    std::vector<PointF> points_;
};

// Liang-Barsky clip of a centre line against a closed rectangle. On
// rejection the inputs are unchanged. Expand the box first for thick strokes.
bool clipSegment(PointF& a, PointF& b, const Rect& bounds);

// Generates one continuous stroked outline for a flattened subpath.
void strokeContinuous(const PointF* points, int count, float width,
                      const StrokeStyle& style, bool closed, PathData& out,
                      float approximationScale = 1.f);

} // namespace nui

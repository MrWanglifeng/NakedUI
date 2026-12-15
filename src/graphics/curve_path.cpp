// AGG 2.3 geometry adapter. See third_party/agg23/NOTICE.md and copying.
#include "nakedui/graphics/canvas.h"
#include "../../third_party/agg23/agg_curves.h"
#include "../../third_party/agg23/agg_vcgen_stroke.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace nui {
namespace ag = nui_agg23::agg;

void CurvePath::clear() { commands_.clear(); points_.clear(); }
void CurvePath::moveTo(float x, float y) {
    commands_.push_back(Command::Move);
    points_.push_back({x,y});
}
void CurvePath::lineTo(float x, float y) {
    commands_.push_back(Command::Line);
    points_.push_back({x,y});
}
void CurvePath::quadTo(float cx, float cy, float x, float y) {
    commands_.push_back(Command::Quad);
    points_.insert(points_.end(), {{cx,cy}, {x,y}});
}
void CurvePath::cubicTo(float ax, float ay, float bx, float by, float x, float y) {
    commands_.push_back(Command::Cubic);
    points_.insert(points_.end(), {{ax,ay}, {bx,by}, {x,y}});
}
void CurvePath::close() { commands_.push_back(Command::Close); }

namespace {
void checkPoint(PointF p) {
    if (!(std::abs(p.x) < 1.e9f && std::abs(p.y) < 1.e9f))
        throw std::range_error("curve coordinate outside safe device range");
}
constexpr size_t maxVertices = 1u << 23;
}

void CurvePath::flatten(const Mat2x3& m, PathData& out,
                        std::vector<uint8_t>& closed, float tolerance) const {
    out.clear();
    closed.clear();
    if (!(tolerance > 0 && std::isfinite(tolerance)))
        throw std::invalid_argument("invalid curve tolerance");
    thread_local ag::curve4_div curve;
    curve.tolerance = tolerance;
    size_t i = 0;
    auto read = [&] {
        auto p = m.apply(points_[i++]);
        checkPoint(p);
        return p;
    };
    PointF start{}, pos{};
    auto begin = [&](PointF p) {
        out.beginContour();
        closed.push_back(0);
        out.addPoint(p.x,p.y);
        start = pos = p;
    };
    for (auto cmd : commands_) {
        if (cmd == Command::Move) { begin(read()); continue; }
        if (cmd == Command::Close) {
            if (!closed.empty()) closed.back() = 1;
            pos = start;
            continue;
        }
        if (closed.empty() || closed.back()) begin(pos);
        if (cmd == Command::Line) {
            pos = read();
            out.addPoint(pos.x, pos.y);
        } else {
            auto a = read(), b = read();
            PointF end;
            if (cmd == Command::Quad) {
                end = b;
                b = {(end.x+2*a.x)/3, (end.y+2*a.y)/3};
                a = {(pos.x+2*a.x)/3, (pos.y+2*a.y)/3};
            } else end = read();
            curve.init(pos.x,pos.y,a.x,a.y,b.x,b.y,end.x,end.y);
            float x, y;
            curve.vertex(&x,&y); // move_to already emitted
            while (curve.vertex(&x,&y) != ag::path_cmd_stop) out.addPoint(x,y);
            pos = end;
        }
        if (out.pts.size() > maxVertices) throw std::length_error("curve vertex limit");
    }
    if (!out.empty()) out.computeBounds();
}

namespace {
void solid(const PointF* p, int n, float width, const StrokeStyle& s,
           bool closed, PathData& out, float scale) {
    if (n==2 && s.cap==StrokeCap::Butt) {
        // vcgen_stroke's two butt caps. Preserve the operation order to keep
        // subpixel quantization identical to the general outline generator.
        const float dx=p[1].x-p[0].x, dy=p[1].y-p[0].y;
        const float len=std::sqrt(dx*dx+dy*dy);
        if (len<=ag::vertex_dist_epsilon) return;
        const float x=dy/len*(width*.5f), y=dx/len*(width*.5f);
        out.beginContour();
        out.addPoint(p[0].x-x,p[0].y+y);
        out.addPoint(p[0].x+x,p[0].y-y);
        out.addPoint(p[1].x+x,p[1].y-y);
        out.addPoint(p[1].x-x,p[1].y+y);
        if (out.pts.size()>maxVertices) throw std::length_error("stroke vertex limit");
        return;
    }
    thread_local ag::vcgen_stroke stroke;
    stroke.remove_all();
    stroke.width(width);
    stroke.approximation_scale(scale);
    stroke.miter_limit(std::max(1.f,s.miterLimit));
    stroke.line_cap(s.cap == StrokeCap::Round ? ag::round_cap :
                    s.cap == StrokeCap::Square ? ag::square_cap : ag::butt_cap);
    stroke.line_join(s.join == StrokeJoin::Round ? ag::round_join :
                     s.join == StrokeJoin::Bevel ? ag::bevel_join : ag::miter_join_revert);
    for (int i=0; i<n; ++i)
        stroke.add_vertex(p[i].x,p[i].y, i ? ag::path_cmd_line_to : ag::path_cmd_move_to);
    if (closed) stroke.add_vertex(0,0,unsigned(ag::path_cmd_end_poly) | ag::path_flags_close);
    stroke.rewind(0);
    const auto before = out.pts.size();
    for (;;) {
        float x,y;
        const auto cmd = stroke.vertex(&x,&y);
        if (ag::is_stop(cmd)) break;
        if (!ag::is_vertex(cmd)) continue;
        if (ag::is_move_to(cmd)) out.beginContour();
        checkPoint({x,y});
        out.addPoint(x,y);
        if (out.pts.size()>maxVertices) throw std::length_error("stroke vertex limit");
    }
    // A zero length round-capped segment paints a disk.
    if (n>=2 && before==out.pts.size() && s.cap==StrokeCap::Round) {
        const float r = width/2;
        int count = int(std::clamp(std::ceil(3.141593 / std::acos(r/(r+0.125/double(scale)))),8.,4096.));
        out.beginContour();
        for (int k=0; k<count; ++k) {
            float angle = 6.2831853f*k/count;
            out.addPoint(p[0].x+r*std::cos(angle),p[0].y+r*std::sin(angle));
        }
    }
}
}

bool clipSegment(PointF& a, PointF& b, const Rect& bounds) {
    if (bounds.isEmpty()) return false;
    checkPoint(a);
    checkPoint(b);
    const double dx=double(b.x)-a.x, dy=double(b.y)-a.y;
    double first=0, last=1;
    auto cut=[&](double p, double q) {
        if (p==0) return q>=0;
        const double t=q/p;
        if (p<0) first=std::max(first,t);
        else last=std::min(last,t);
        return first<=last;
    };
    if (!cut(-dx,double(a.x)-bounds.x) || !cut(dx,double(bounds.x)+bounds.w-a.x) ||
        !cut(-dy,double(a.y)-bounds.y) || !cut(dy,double(bounds.y)+bounds.h-a.y)) return false;
    b={float(a.x+last*dx), float(a.y+last*dy)};
    a={float(a.x+first*dx),float(a.y+first*dy)};
    return true;
}

void strokeContinuous(const PointF* p, int n, float width, const StrokeStyle& style,
                      bool closed, PathData& out, float scale) {
    if (!p || n<2 || width<=0) return;
    if (!(width<1.e8f && scale>0 && scale<1.e9f && std::isfinite(style.miterLimit)))
        throw std::range_error("invalid stroke parameters");
    for (int i=0; i<n; ++i) checkPoint(p[i]);
    const auto& d = style.dashes;
    if (d.empty()) return solid(p,n,width,style,closed,out,scale);

    // Adapted from vcgen_dash. Walk the original arc length once. Keep the
    // intermediate vertices of a run so a corner never becomes two end caps.
    double period = 0;
    for (float v : d) {
        if (!(v>=0 && std::isfinite(v))) throw std::invalid_argument("invalid dash length");
        period += v;
    }
    if (d.size()&1) period *= 2;
    if (!(period>0 && std::isfinite(style.offset))) throw std::invalid_argument("invalid dash cycle");
    double phase = std::fmod(style.offset,period);
    if (phase<0) phase += period;
    size_t part = 0, steps = 0;
    while (phase>0 && part<2*d.size() && phase>=d[part%d.size()]) phase -= d[part++%d.size()];
    double left = d[part%d.size()]-phase;
    std::vector<PointF> first, run;
    auto flush = [&] {
        if (run.size()>=2) solid(run.data(),int(run.size()),width,style,false,out,scale);
        run.clear();
    };
    bool head = closed && !(part&1);
    for (int j=1; j<n+int(closed); ++j) {
        auto a = p[j-1], b = p[j%n];
        const double dx = double(b.x)-a.x, dy = double(b.y)-a.y;
        const double len = std::hypot(dx,dy);
        double at = 0;
        auto point = [&](double t) -> PointF {
            return {float(a.x+dx*(t/len)),float(a.y+dy*(t/len))};
        };
        while (at<len) {
            if (++steps>2000000) throw std::length_error("dash subdivision limit");
            const double take = std::min(left,len-at);
            if (!(part&1)) {
                if (run.empty()) run.push_back(point(at));
                run.push_back(point(at+take));
            }
            at += take;
            left -= take;
            if (left<=0) {
                if (!(part&1)) {
                    if (head) { first.swap(run); head=false; }
                    else flush();
                }
                left = d[++part%d.size()];
            }
        }
    }
    if (head && run.size()>1) return solid(run.data(),int(run.size()),width,style,true,out,scale);
    if (!first.empty()) run.insert(run.end(), first.begin()+int(!run.empty()), first.end());
    flush();
}

namespace {
PathRef geometry(const CurvePath& path, const Mat2x3& m, const StrokeStyle* style, float width) {
    auto result = std::make_shared<PathData>();
    std::vector<uint8_t> closed;
    // Stroke in user space before applying the original affine transform.
    const float scale = std::max(1.e-5f, std::hypot(m.scaleX(),m.scaleY()));
    if (!style) path.flatten({},*result,closed,0.125f/scale);
    else {
        PathData flat;
        path.flatten({},flat,closed,0.125f/scale);
        size_t off = 0;
        for (size_t i=0; i<flat.counts.size(); ++i) {
            strokeContinuous(flat.pts.data()+off,flat.counts[i],width,*style,closed[i]!=0,*result,scale);
            off += flat.counts[i];
        }
        if (!result->empty()) result->computeBounds();
    }
    return result;
}
}
void Canvas::fillPath(const CurvePath& path, const Brush& brush) {
    fillPath(geometry(path,transform(),nullptr,0),Point(),brush);
}
void Canvas::strokePath(const CurvePath& path, const Brush& brush, const StrokeStyle& s, float width) {
    auto outline = geometry(path,transform(),&s,width);
    fillPath(outline,Point(),brush,FillRule::NonZero);
}
void Canvas::fillStrokeBatch(const PathRef& path, const Color& color) {
    if (!path) return;
    size_t at=0;
    auto one=std::make_shared<PathData>();
    auto flush=[&] {
        if (one->empty()) return;
        one->computeBounds();
        fillPath(one,Point(),color,FillRule::NonZero);
        one=std::make_shared<PathData>();
    };
    for (int count : path->counts) {
        if (!count) { flush(); continue; }
        if (count<0 || size_t(count)>path->pts.size()-at)
            throw std::invalid_argument("invalid stroke batch");
        one->counts.push_back(count);
        one->pts.insert(one->pts.end(),path->pts.begin()+at,path->pts.begin()+at+count);
        at+=count;
    }
    flush();
}

void Canvas::clipPath(const CurvePath& path) {
    auto shape=geometry(path,transform(),nullptr,0);
    if (shape->empty()) clipRect(Rect());
    else clipPath(shape,Point());
}
void Canvas::clipStrokePath(const CurvePath& path, const StrokeStyle& s, float width) {
    auto outline = geometry(path,transform(),&s,width);
    if (outline->empty()) { clipRect(Rect()); return; }
    auto prev = fillRule();
    setFillRule(FillRule::NonZero);
    clipPath(outline,Point());
    setFillRule(prev);
}
} // namespace nui

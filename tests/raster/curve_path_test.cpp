#include "nakedui/graphics/curve_path.h"

#include "raster/display_list_canvas.h"
#include "raster/renderer.h"
#include <cmath>
#include <cstdio>
#include <stdexcept>

using namespace nui;

static void check(bool ok, const char* why) { if (!ok) throw std::runtime_error(why); }

int main() {
    CurvePath curve;
    curve.moveTo(0, 0);
    curve.cubicTo(0, 100, 100, 100, 100, 0);
    curve.close();
    PathData flat;
    std::vector<uint8_t> closed;
    curve.flatten(Mat2x3::identity(), flat, closed, .125f);
    check(flat.contourCount() == 1 && flat.pointCount() > 4, "cubic was not flattened");
    check(closed.size() == 1 && closed[0], "closed curve state lost");
    PathData outline;
    strokeContinuous(flat.pts.data(), static_cast<int>(flat.pts.size()), 2.f,
                     StrokeStyle{}, true, outline);
    check(!outline.empty() && outline.pointCount() >= flat.pointCount(), "continuous stroke missing");
    curve.moveTo(4,8);
    curve.quadTo(20,32,36,8);
    curve.flatten(Mat2x3::scaling(4,2),flat,closed);
    check(flat.contourCount()==2 && closed[0] && !closed[1] && flat.pts.back().x==144,"quad/compound");
    PointF a(-100000,15),b(100000,15);
    check(clipSegment(a,b,{0,0,32,32}) && a.x==0 && b.x==32,"Liang-Barsky through clip");
    a={4,40}; b={32,40};
    check(!clipSegment(a,b,{0,0,32,32}) && a.x==4 && b.x==32,"parallel rejection");
    const PointF centre[]={{0,0},{0,0},{6,0},{6,6},{9,6}};
    StrokeStyle style;
    style.dashes={10,2,3}; style.offset=-30; style.join=StrokeJoin::Round;
    outline.clear();
    strokeContinuous(centre,5,1,style,false,outline);
    check(outline.contourCount()==2 && outline.counts[0]>4,"dash must cross the corner");
    style.dashes={0,0};
    bool caught=false;
    try { strokeContinuous(centre,5,1,style,false,outline); }
    catch(const std::invalid_argument&) { caught=true; }
    check(caught,"unbounded dash cycle");
    style.dashes.clear();
    style.cap=StrokeCap::Round;
    outline.clear();
    strokeContinuous(centre,2,4,style,false,outline);
    check(outline.pointCount()>=8,"zero length round cap");
    for (auto join : {StrokeJoin::Miter,StrokeJoin::Round,StrokeJoin::Bevel}) {
        style.join=join;
        for (auto cap : {StrokeCap::Round,StrokeCap::Square,StrokeCap::Butt}) {
            style.cap=cap;
            outline.clear();
            const PointF fold[]={{1,1},{25,2},{1,1},{8,5}};
            strokeContinuous(fold,4,2,style,false,outline);
            check(outline.pointCount()>4,"folded path missing");
            for (auto q:outline.pts)
                check(std::abs(q.x)<50 && std::abs(q.y)<50,"unbounded miter");
        }
    }
    DisplayList list;
    DisplayListCanvas c(list,{0,0,96,64},1.f);
    check(c.caps().curvePath && c.caps().strokeClip,"missing caps");
    CurvePath line;
    line.moveTo(8,24); line.lineTo(36,24);
    c.setTransform(Mat2x3::scaling(2,1));
    c.save();
    c.clipStrokePath(line,StrokeStyle{},8);
    c.setTransform({});
    c.fillRect(Rect(0,0,96,64),Color::fromHex(0xff0000));
    c.restore();
    c.setTransform({});
    c.strokePath(line,Brush::solid(Color::fromHex(0x00ff00)),StrokeStyle{},2);
    auto cfg=engineConfig();
    cfg.rasterAlgorithm=RasterAlgorithm::AreaCoverage;
    setEngineConfig(cfg);
    Renderer renderer;
    std::vector<uint32_t> pixels(96*64);
    auto surface=Surface::fromBuffer(pixels.data(),96,64,96,PixelFormat::BGRA8);
    renderer.render(surface,list);
    check(pixels[24*96+60]==0xffff0000 && pixels[28*96+60]==0,"stroke clip affine width");
    check(pixels[24*96+10]==0xff00ff00 && pixels[24*96+75]==0,"restore and butt cap");
    std::puts("PASS: curves, clips, affine stroke, dashes, degenerates and joins");
    return 0;
}

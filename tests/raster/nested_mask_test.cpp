#include "nakedui/core/engine.h"
#include "nakedui/graphics/image.h"
#include "nakedui/graphics/surface.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"
#include <cstdio>
#include <vector>

using namespace nui;
namespace {
constexpr int side = 128;
const Rect viewport(0,0,side,side);
const Color white = Color::fromHex(0xffffff);
Brush constantAlpha(int a) {
    Color color = Color::fromHex(0xffffff,a);
    return Brush::linear(PointF{0,0},PointF{100,0}).stop(0,color).stop(1,color);
}
}
int main() {
    int errors=0;
    Renderer renderer;
    std::vector<uint32_t> pixels(side*side);
    for (int parent : {128,255}) {
        DisplayList list;
        DisplayListCanvas c(list,viewport,1.f);
        c.beginMask(Rect(32,0,96,128), constantAlpha(parent));
        c.save();
        c.beginMask(Mask8{2,1,{128,128}},Rect(0,0,2,1),Rect(16,32,80,64));
        c.fillRect(viewport,white);
        c.endMask();
        c.fillRect(Rect(40,10,2,2),white);
        c.restore();
        c.fillRect(Rect(40,110,2,2),white);
        c.endMask();
        c.fillRect(Rect(4,4,2,2),white);
        std::fill(pixels.begin(),pixels.end(),0u);
        auto surface = Surface::fromBuffer(pixels.data(),side,side,side,PixelFormat::BGRA8);
        renderer.render(surface,list);
        auto check = [&](int x,int y,int expected) {
            const int a = pixels[y*side+x] >> 24;
            if (a!=expected) {
                std::printf("FAIL parent=%d (%d,%d) alpha %d expected %d\n",parent,x,y,a,expected);
                ++errors;
            }
        };
        check(64,64,parent==128?64:128);
        check(20,64,0);
        check(100,64,0);
        check(40,10,parent);
        check(40,110,parent);
        check(4,4,255);
    }
    // A large source with a sub-rectangle and a skewed reflection must use
    // the same sampling phase across 128-row bands and small tile boundaries.
    auto image=std::make_shared<ImageData>();
    image->width=image->height=1024;
    image->pixels.resize(1024*1024);
    for (unsigned i=0;i<image->pixels.size();++i)
        image->pixels[i]=0xff000000u | ((i*0x9e3779b9u)&0xffffffu);
    constexpr int dim=320;
    DisplayList scan;
    DisplayListCanvas cv(scan,Rect(0,0,dim,dim),1.f);
    cv.setTransform(Mat2x3{-1,.125f,.25f,1,270,-10});
    cv.drawImage(image,Rect(22,13,956,973),Rect(8,8,300,300),.75f,ImageQuality::Bilinear);
    auto renderScan=[&](int tile) {
        auto cfg=engineConfig();
        cfg.rasterAlgorithm=RasterAlgorithm::AreaCoverage;
        cfg.tileSize=tile;
        cfg.multithreaded=tile<128;
        setEngineConfig(cfg);
        std::vector<uint32_t> out(dim*dim);
        auto surface=Surface::fromBuffer(out.data(),dim,dim,dim,PixelFormat::BGRA8);
        Renderer scanRenderer;
        scanRenderer.render(surface,scan);
        return out;
    };
    const auto bands=renderScan(512);
    const auto tiles=renderScan(64);
    if (bands!=tiles || !bands[160*dim+160] || bands[dim-1]) {
        std::puts("FAIL large image band/tile sampling or transformed bounds");
        ++errors;
    }
    std::printf("%s nested mask, bounds, save/restore, cache, image bands\n",errors?"FAIL":"PASS");
    return errors?1:0;
}

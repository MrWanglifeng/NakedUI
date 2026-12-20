#include "nakedui/android/page.h"
#include "nakedui/core/window.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/scrollarea.h"
#include "nakedui/widgets/slider.h"
#include "nakedui/graphics/font.h"
#include "platform/android/pixels.h"
#include "platform/win32/win32_font_catalog.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"
#include "text/ttf_font_engine.h"
#include <algorithm>
#include <chrono>
#include <cstdio>

using namespace nui;
using Clock = std::chrono::steady_clock;
#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #test); return 1; } } while (0)

template<class T>
T* find(Widget& w) {
    if (auto* match = dynamic_cast<T*>(&w)) return match;
    for (auto* child : w.children())
        if (auto* match = find<T>(*child)) return match;
    return nullptr;
}

struct Host {
    std::unique_ptr<android::Page> page;
    Window window;
    DisplayList list;
    Renderer renderer;
    std::vector<uint32_t> input, output;
    std::string message;
    int count = 0;
    long long renderUs = 0, convertUs = 0;

    explicit Host(const std::string& view) : page(android::createPage(view == "main" ? "standalone" : "embedded", view)) {
        window.Widget::setVisible(true);
        window.frameDpiChanged(3.f);
        page->build(window, "#07182A", [this](auto s) { ++count; message = s; });
    }
    bool draw(Size size) {
        input.resize(size.w * size.h);
        output.resize(input.size());
        window.frameResize(size);
        window.invalidateAll();
        auto start = Clock::now();
        window.beginFrame(size);
        list.clear();
        DisplayListCanvas canvas(list, {0,0,size.w,size.h}, window.scaleFactor());
        window.framePaint(canvas, size);
        auto surface = Surface::fromBuffer(input.data(), size.w, size.h, size.w, PixelFormat::BGRA8);
        renderer.render(surface, list, window.frameDirtyRects());
        auto converted = Clock::now();
        bool valid = android::copyRgba(surface, output.data(), size.w*4, surface.bounds());
        auto end = Clock::now();
        window.endFrame();
        renderUs += std::chrono::duration_cast<std::chrono::microseconds>(converted-start).count();
        convertUs += std::chrono::duration_cast<std::chrono::microseconds>(end-converted).count();
        return valid && output.front() != 0 && std::count_if(output.begin(), output.end(),
                [&](auto pixel) { return pixel != output.front(); }) > 1000;
    }
};

int main(int argc, char** argv) {
    TtfFontEngine fonts(&win32::resolveFontFiles);
    setFontEngine(&fonts);
    CHECK(!android::createPage("missing", "main"));
    auto invalid = android::createPage("embedded", "controls");
    Window fallback;
    invalid->build(fallback, "deleted", {});
    CHECK(!invalid->acceptsSavedWidgets() && invalid->saveModel() == "#358AD4");
    Host full("main"), a("palette"), b("controls");
    CHECK(full.draw({1080,1920}) && a.draw({1080,960}) && b.draw({1080,960}));
    if (argc == 2 && std::string(argv[1]) == "--snapshots") {
        auto save = [](const Host& host, int h, const char* path) {
            auto pixels = Bitmap::fromBuffer(1080, h, 1080*4, host.input.data());
            return pixels.scaled(540, h/2).savePng(path);
        };
        CHECK(save(full, 1920, "win-main.png"));
        CHECK(save(a, 960, "win-palette.png"));
        CHECK(save(b, 960, "win-controls.png"));
        auto* root = find<ScrollArea>(full.window);
        root->setScrollOffset(0, root->maximumScrollY());
        CHECK(full.draw({1080,1920}) && save(full, 1920, "win-scrolled.png"));
        root->setScrollOffset(0, 0);
    }
    for (auto* v : {&full, &a, &b}) {
        auto* scroll = find<ScrollArea>(v->window);
        CHECK(scroll && scroll->width() == 1080 && scroll->maximumScrollX() == 0);
        CHECK(find<LineEdit>(v->window)->height() > 0);
        CHECK(v->page->saveModel() == "#07182A");
        v->page->receive("#1234xz");
        CHECK(v->page->saveModel() == "#07182A");
        v->page->receive("#AA22FF");
        CHECK(v->page->saveModel() == "#AA22FF" && v->count == 0);
    }
    CHECK(find<ScrollArea>(full.window)->maximumScrollY() > 0);
    auto* slider = find<Slider>(b.window);
    CHECK(slider && slider->value() == 170);
    slider->setValue(2);
    CHECK(b.count == 1 && b.message == "#0222FF");
    a.page->receive(b.message);
    CHECK(a.count == 0 && a.page->saveModel() == "#0222FF");
    CHECK(full.page->saveModel() == "#AA22FF");
    find<LineEdit>(a.window)->setText("左");
    CHECK(find<LineEdit>(b.window)->text().empty());
    full.renderUs = full.convertUs = a.renderUs = a.convertUs = b.renderUs = b.convertUs = 0;
    constexpr int repetitions = 8;
    for (int i=0; i<repetitions; ++i)
        CHECK(full.draw({1080,1920}) && a.draw({1080,960}) && b.draw({1080,960}));
    std::printf("Windows CPU, 1080x1920, %d full repaints, mean us, one render=%lld copy=%lld, two render=%lld copy=%lld, pixel buffers per arrangement=%zu bytes\n",
        repetitions, full.renderUs/repetitions, full.convertUs/repetitions,
        (a.renderUs+b.renderUs)/repetitions, (a.convertUs+b.convertUs)/repetitions, full.input.size()*8);
    CHECK(full.draw({1920,1080}));
    CHECK(find<ScrollArea>(full.window)->width() == 1920);
    std::puts("PASS shared pages, real software rendering, two-way messaging, isolation, resize");
}

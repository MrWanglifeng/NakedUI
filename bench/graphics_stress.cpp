#include "nakedui/core/application.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/surface.h"
#include "nakedui/widgets/graphicsview.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"

#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <charconv>
#include <string_view>
#include <random>
#include <vector>

using namespace nui;
namespace {
using Clock = std::chrono::steady_clock;
using Id = GraphicsScene::Id;
constexpr Color palette[] = {Color(36, 126, 196), Color(22, 160, 133), Color(220, 112, 54), Color(128, 102, 210)};

double milliseconds(Clock::time_point a, Clock::time_point b) {
    return std::chrono::duration<double, std::milli>(b - a).count();
}
double percentile(std::vector<double> values, double q) {
    std::sort(values.begin(), values.end());
    if (q == .5) return (values[(values.size()-1)/2] + values[values.size()/2]) / 2;
    return values[static_cast<size_t>(std::ceil(values.size() * q)) - 1];
}

struct Sample {
    GraphicsScene scene;
    GraphicsView view;
    DisplayList list;
    std::vector<uint32_t> pixels;
    Surface surface;
    Renderer renderer;
    Sample(int width, int height) : view(nullptr), pixels(static_cast<size_t>(width) * height, 0),
                                    surface(Surface::fromBuffer(pixels.data(), width, height, width, PixelFormat::BGRA8)) {
        view.resize(width, height);
        view.setScene(&scene);
    }
    double recordMs = 0;
    void recordAndRender() {
        const auto start = Clock::now();
        list.clear();
        DisplayListCanvas canvas(list, view.rect(), view.scaleFactor());
        view.paint(canvas);
        recordMs = milliseconds(start, Clock::now());
        renderer.render(surface, list);
    }
};

bool require(bool condition, const char* message) {
    if (!condition) std::fprintf(stderr, "FAIL %s\n", message);
    return condition;
}

int mainImpl(int count, bool compare) {
    if (!Application::instance().init()) return 2;
    Sample sample(1280, 720);
    std::mt19937 random(0x47565354);
    std::vector<Id> ids;
    ids.reserve(count);
    for (int i = 0; i < count; ++i) {
        const double x = static_cast<int>(random() % 12000) - 6000;
        const double y = static_cast<int>(random() % 8000) - 4000;
        const double w = 8 + random() % 90, h = 6 + random() % 60;
        const Color color = palette[random() % (sizeof(palette) / sizeof(palette[0]))];
        Id id = i % 3 == 0 ? sample.scene.addLine({x, y}, {x + w, y + h}, color, 1 + random() % 3, i % 11)
                           : (i % 3 == 1 ? sample.scene.addRect({x, y, w, h}, color, i % 11)
                                         : sample.scene.addText({x, y, w, h}, "P-" + std::to_string(i), color, 9, i % 11));
        if (!id) return 3;
        ids.push_back(id);
    }
    std::vector<double> renderMs, pickMs, selectMs, editMs, panMs, historyMs;
    sample.recordAndRender();
    const auto visible = sample.view.paintedItems().size();
    for (int frame = 0; frame < 30; ++frame) {
        sample.view.panBy({frame % 2 ? -1. : 1., 0});
        const auto a = Clock::now();
        sample.recordAndRender();
        renderMs.push_back(milliseconds(a, Clock::now()));
        if (!require(!sample.view.paintedItems().empty(), "visible items")) return 4;
    }
    int hits = 0;
    for (int i = 0; i < 200; ++i) {
        Point p{static_cast<int>(random() % 1280), static_cast<int>(random() % 720)};
        const auto a = Clock::now();
        const auto id = sample.view.itemAt(p);
        sample.view.setSelection(id ? std::vector<Id>{id} : std::vector<Id>{});
        pickMs.push_back(milliseconds(a, Clock::now()));
        if (id) ++hits;
        if (i < 32) {
            const auto q = sample.view.mapToScene({double(p.x), double(p.y)});
            Id expected = 0;
            for (Id candidate : ids) {
                const auto* item = sample.scene.item(candidate);
                if (item->contains(q, sample.view.dp(2) / sample.view.scaleFactor()) &&
                    (!expected || item->layer >= sample.scene.item(expected)->layer)) expected = candidate;
            }
            if (!require(id == expected, "topmost pick")) return 5;
        }
    }
    size_t largest = 0;
    for (int frame = 0; frame < 30; ++frame) {
        const RectD area{-5000.0 + frame * 140, -3000.0 + frame * 70, 10000, 6000};
        const auto a = Clock::now();
        sample.view.setSelection(sample.scene.itemsIn(area));
        selectMs.push_back(milliseconds(a, Clock::now()));
        const auto& picked = sample.view.selection();
        largest = std::max(largest, picked.size());
        if (!require(!picked.empty(), "selection candidates")) return 5;
        if (frame % 10 == 0) {
            std::vector<Id> reference;
            for (Id id : ids) if (sample.scene.item(id)->intersects(area)) reference.push_back(id);
            if (!require(reference == picked, "rectangle selection")) return 5;
        }
    }
    auto editIds = sample.scene.itemsIn({0,0,3000,2000});
    editIds.resize(std::min<size_t>(512, editIds.size()));
    if (!require(!editIds.empty(), "edit group")) return 6;
    sample.view.setSelection(editIds);
    const PointD delta{0.25,-0.125};
    for (int frame = 0; frame < 30; ++frame) {
        std::vector<PointD> before;
        for (Id id : editIds) before.push_back(sample.scene.item(id)->a);
        auto matches = [&](PointD offset) {
            for (size_t i=0; i<editIds.size(); ++i)
                if (sample.scene.item(editIds[i])->a != before[i] + offset) return false;
            return true;
        };
        const auto a = Clock::now();
        const auto result = sample.scene.moveItems(editIds, delta, &sample.view.undoStack());
        if (!require(bool(result), "batch edit")) return 6;
        sample.recordAndRender();
        editMs.push_back(milliseconds(a, Clock::now()));
        if (!require(matches(delta), "edit position")) return 7;
        const auto h = Clock::now();
        if (!require(sample.view.undoStack().undo() && matches({}), "undo edit")) return 8;
        if (!require(sample.view.undoStack().redo() && matches(delta), "redo edit")) return 9;
        historyMs.push_back(milliseconds(h, Clock::now()));
    }
    for (int i = 0; i < 40; ++i) {
        const auto a = Clock::now();
        if (!sample.view.setZoomAt(0.5 + (i % 8) * 0.25, {640, 360})) return 10;
        sample.view.panBy({(i % 2) ? 9.0 : -9.0, 3.0});
        sample.recordAndRender();
        panMs.push_back(milliseconds(a, Clock::now()));
    }
    std::printf("items=%d dpi=%.2f visible=%zu hits=%d largest=%zu edit=%zu\n", count, sample.view.scaleFactor(), visible, hits, largest, editIds.size());
    const auto report = [](const char* name, const std::vector<double>& times) {
        std::printf("%s n=%zu median_ms=%.6f p95_ms=%.6f\n",name,times.size(),percentile(times,.5),percentile(times,.95));
    };
    report("render",renderMs); report("pick",pickMs); report("select",selectMs);
    report("edit_refresh",editMs); report("undo_redo",historyMs); report("zoom_pan",panMs);
    // 指针拖动与批量写回分开测，验证预览阶段不改变源几何。
    sample.view.resetView();
    const Point startPoint = [&] {
        for (int y = 12; y < 720; y += 5)
            for (int x = 12; x < 1280; x += 5)
                if (sample.view.itemAt({x, y})) return Point{x, y};
        return Point{-1, -1};
    }();
    const auto anchor = sample.view.itemAt(startPoint);
    if (!require(anchor != 0, "drag anchor")) return 12;
    if (std::find(editIds.begin(), editIds.end(), anchor) == editIds.end()) editIds.front() = anchor;
    sample.view.setSelection(editIds);
    const auto origin = sample.scene.item(anchor)->a;
    MouseEvent press(MousePress, startPoint, {}, MouseButton::Left, LeftButton, 0, 0);
    if (!sample.view.mousePressEvent(press)) return 13;
    std::vector<double> preview;
    for (int i = 1; i <= 30; ++i) {
        MouseEvent move(MouseMove, startPoint + Point{i,i}, {}, MouseButton::None, LeftButton, 0, 0);
        const auto start = Clock::now();
        if (!sample.view.mouseMoveEvent(move)) return 14;
        sample.recordAndRender();
        preview.push_back(milliseconds(start, Clock::now()));
        if (!require(sample.scene.item(anchor)->a == origin, "preview is read-only")) return 15;
    }
    MouseEvent release(MouseRelease, startPoint + Point{30,30}, {}, MouseButton::Left, NoButton, 0, 0);
    if (!require(sample.view.mouseReleaseEvent(release) && sample.scene.item(anchor)->a != origin &&
                 sample.view.undoStack().undo() && sample.scene.item(anchor)->a == origin, "drag and undo")) return 16;
    report("drag_preview", preview);
    sample.view.resetView();
    sample.view.setSelection({});
    sample.view.setZoomAt(.085 / sample.view.scaleFactor(), {});
    sample.view.panBy({640,360});
    std::vector<double> dense, record, prepare, raster;
    auto fingerprint = [&] {
        uint64_t h = 14695981039346656037ull;
        for (auto p : sample.pixels) h = (h ^ p) * 1099511628211ull;
        return h;
    };
    for (int frame = 0; frame < 10; ++frame) {
        sample.view.panBy({frame % 2 ? -1. : 1., 0});
        const auto start = Clock::now();
        sample.recordAndRender();
        dense.push_back(milliseconds(start,Clock::now()));
        record.push_back(sample.recordMs);
        prepare.push_back(sample.renderer.lastPrepareMs());
        raster.push_back(sample.renderer.lastRasterMs());
        std::printf("dense frame=%d total=%.3f record=%.3f prepare=%.3f raster=%.3f bins=%d cmds=%zu pixels=%016llx\n",
                    frame, dense.back(), record.back(), prepare.back(), raster.back(),
                    int(sample.renderer.lastPathBinning()), sample.list.cmds.size(),
                    static_cast<unsigned long long>(fingerprint()));
        if (!require(sample.view.paintedItems().size() == ids.size(), "full scene visible")) return 11;
    }
    report("all_visible_render", dense);
    report("dense_record",record); report("dense_prepare",prepare); report("dense_raster",raster);
    std::vector<double> sweep;
    for (int i=0; i<20; ++i) {
        sample.view.panBy({3.,0.});
        const auto a = Clock::now();
        sample.recordAndRender();
        sweep.push_back(milliseconds(a,Clock::now()));
        if (!require(sample.view.paintedItems().size() == ids.size(), "sweep visible")) return 17;
        std::printf("sweep frame=%d pixels=%016llx\n",i,static_cast<unsigned long long>(fingerprint()));
    }
    report("dense_pan",sweep);
    if (compare) {
        GraphicsView reference;
        reference.setOverviewCacheEnabled(false);
        reference.resize(sample.view.width(), sample.view.height());
        reference.setScene(&sample.scene);
        reference.setZoomAt(sample.view.zoom(), {});
        reference.panBy(sample.view.pan());
        std::vector<uint32_t> pixels(sample.pixels.size());
        auto target = Surface::fromBuffer(pixels.data(),1280,720,1280,PixelFormat::BGRA8);
        Renderer renderer;
        Point hit{640,360};
        while (hit.x < 900 && !sample.view.itemAt(hit)) ++hit.x;
        if (!sample.view.itemAt(hit)) return 20;
        std::vector<double> dragTimes, moveTimes;
        for (int step=0; step<8; ++step) {
            if (step==1) { reference.panBy({-60,0}); sample.view.panBy({-60,0}); }
            if (step==2) { reference.panBy({1,0}); sample.view.panBy({1,0}); }
            if (step==3) { reference.setSelection({ids[0],ids[1],ids[2]}); sample.view.setSelection(reference.selection()); }
            if (step==4 && !sample.scene.moveItems({ids[0],ids[1]}, {30,16})) return 18;
            if (step==5) {
                for (auto* view : {&sample.view, &reference}) {
                    view->setSelection({});
                    MouseEvent down(MousePress, hit, {}, MouseButton::Left, LeftButton, 0, 0);
                    if (!view->mousePressEvent(down)) return 21;
                }
                for (int i = 1; i <= 20; ++i) {
                    MouseEvent drag(MouseMove, hit + Point{i, i}, {}, MouseButton::None, LeftButton, 0, 0);
                    if (!reference.mouseMoveEvent(drag)) return 22;
                    const auto t = Clock::now();
                    if (!sample.view.mouseMoveEvent(drag)) return 23;
                    sample.recordAndRender();
                    dragTimes.push_back(milliseconds(t, Clock::now()));
                }
                report("dense_drag", dragTimes);
            }
            if (step==6) {
                reference.mouseCaptureLostEvent();
                sample.view.mouseCaptureLostEvent();
                for (int i = 0; i < 20; ++i) {
                    const auto t = Clock::now();
                    if (!sample.scene.moveItems(sample.view.selection(), {16, -8})) return 24;
                    sample.recordAndRender();
                    moveTimes.push_back(milliseconds(t, Clock::now()));
                }
                report("dense_edit", moveTimes);
            }
            if (step==7) {
                reference.panBy({.25,.5});
                sample.view.panBy({.25,.5});
            }
            sample.recordAndRender();
            DisplayList commands;
            DisplayListCanvas canvas(commands, reference.rect(),reference.scaleFactor());
            reference.paint(canvas);
            renderer.render(target, commands);
            if (!require(reference.paintedItems() == sample.view.paintedItems(), "identical layer order")) return 19;
            int different=0, worst=0;
            for (size_t i=0; i<pixels.size(); ++i) {
                if (pixels[i]==sample.pixels[i]) continue;
                if (step >= 2 && different < 8) std::printf("mismatch %d,%d ref=%08x test=%08x\n", int(i%1280), int(i/1280), pixels[i], sample.pixels[i]);
                ++different;
                for(int shift : {0,8,16,24})
                    worst = std::max(worst, std::abs(int((pixels[i]>>shift)&255)-int((sample.pixels[i]>>shift)&255)));
            }
            std::printf("comparison step=%d different=%d worst_channel_delta=%d\n", step, different, worst);
            // 浮点抗锯齿在整数平移后允许单通道一个量化级差异。
            if (worst > (step < 2 ? 1 : 0)) return 19;
        }
    }
    return 0;
}
} // namespace

int main(int argc, char** argv) {
    int count = 10000;
    if (argc > 3 || (argc == 3 && std::string_view(argv[2]) != "--compare")) return 2;
    if (argc >= 2) {
        const std::string_view arg(argv[1]);
        const auto parsed = std::from_chars(arg.data(),arg.data()+arg.size(),count);
        if (parsed.ec != std::errc{} || parsed.ptr != arg.data()+arg.size() || count < 10000 || count > 1000000) {
            std::fprintf(stderr,"Expected a scene size from 10000 to 1000000\n");
            return 2;
        }
    }
    return mainImpl(count, argc==3);
}

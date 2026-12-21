#include "nakedui/core/application.h"
#include "nakedui/core/window.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/widgets/graphicsview.h"
#include "raster/display_list_canvas.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <random>

using namespace nui;
namespace {
using Id = GraphicsScene::Id;
constexpr Color ink(22, 148, 209);
int failures = 0, checks = 0;
#define CHECK(...) do { ++checks; if (!(__VA_ARGS__)) { if (++failures < 24) std::printf("FAIL %d: %s\n", __LINE__, #__VA_ARGS__); } } while (0)

void boundaries() {
    GraphicsScene scene;
    const auto line = scene.addLine({-10,0},{20,0},ink,2);
    CHECK(scene.pick({-11,0}) == line && scene.pick({20,1}) == line);
    CHECK(scene.pick({-11,1}) == 0 && scene.pick({0,1.01}) == 0);
    CHECK(scene.pick({0,3}, 2) == line && scene.pick({0,3.1}, 2) == 0);
    const auto point = scene.addLine({5,4},{5,4},ink,2);
    CHECK(scene.pick({6,4}) == point && scene.pick({6.01,4}) == 0);
    const auto box = scene.addRect({0,-1,20,10},ink,1);
    CHECK(scene.pick({20,9}) == box && scene.pick({20.01,9.01}) == 0);
    const auto text = scene.addText({0,0,30,18},"管线",ink,10,1);
    CHECK(scene.pick({0,0}) == text && scene.pick({30,18}) == text);
    CHECK(scene.setLayer(line,2) && scene.pick({0,0}) == line);
    CHECK(scene.itemsIn({0,0,1,1}) == std::vector<Id>{box,text,line});
    CHECK(scene.remove(line) && !scene.remove(line) && scene.pick({0,0}) == text);
    CHECK(scene.setLayer(text,0) && scene.pick({0,0}) == box);
    CHECK(!scene.addRect({1,1,-1,2},ink));
    CHECK(!scene.addText({0,0,4,4},"",ink));
    CHECK(!scene.addLine({0,0},{1,1},ink,std::numeric_limits<double>::quiet_NaN()));
    scene.clear();
    CHECK(!scene.count() && !scene.pick({0,0}));
    const auto oblique = scene.addLine({0,0},{100,100},ink,2);
    CHECK(oblique > text && scene.itemsIn({10,80,10,5}).empty());
    CHECK(scene.itemsIn({10,5,20,10}) == std::vector<Id>{oblique});
    CHECK(scene.itemsIn({20,21,1,1}) == std::vector<Id>{oblique});
}

bool referenceHit(const GraphicsScene::Item& item, PointD p) {
    if (item.kind != GraphicsScene::Kind::Line)
        return p.x >= item.a.x && p.x <= item.b.x && p.y >= item.a.y && p.y <= item.b.y;
    const auto d = item.b - item.a, f = p - item.a;
    const auto length2 = d.x * d.x + d.y * d.y;
    const auto t = length2 ? std::clamp((f.x * d.x + f.y * d.y) / length2, 0., 1.) : 0.;
    const auto v = f - d * t;
    return v.x * v.x + v.y * v.y <= item.strokeWidth * item.strokeWidth / 4;
}

void compareAll() {
    GraphicsScene scene;
    std::mt19937 random(0x4E554921);
    std::vector<GraphicsScene::Item> all;
    for (int i = 0; i < 10000; ++i) {
        const double x = int(random() % 4000) - 2000, y = int(random() % 4000) - 2000;
        const double w = 10 + random() % 95, h = 5 + random() % 62;
        const int layer = int(random() % 9) - 4;
        Id id = 0;
        if (i % 3 == 0) id = scene.addLine({x,y},{x + w, y - h}, ink, 2 + random() % 5, layer);
        if (i % 3 == 1) id = scene.addRect({x,y,w,h}, ink, layer);
        if (i % 3 == 2) id = scene.addText({x,y,w,h}, "DN50", ink, 11, layer);
        CHECK(id != 0);
        all.push_back(*scene.item(id));
    }
    int hits = 0;
    for (int check = 0; check < 1000; ++check) {
        const PointD p{double(random() % 4000) - 2000, double(random() % 4000) - 2000};
        const GraphicsScene::Item* best = nullptr;
        for (const auto& candidate : all)
            if (referenceHit(candidate, p) && (!best || candidate.layer >= best->layer)) best = &candidate;
        if (best) ++hits;
        CHECK(scene.pick(p) == (best ? best->id : 0));
    }
    CHECK(hits > 300 && hits < 1000);
    std::printf("10000 items, 1000 reference picks, hits=%d misses=%d\n", hits, 1000 - hits);
}

struct View final : GraphicsView {
    using GraphicsView::GraphicsView;
    float scale = 1;
    float scaleFactor() const override { return scale; }
};
void transforms() {
    View view;
    view.resize(317, 251);
    for (float scale : {1.f, 1.25f, 1.5f, 2.f}) {
        view.scale = scale;
        view.resetView();
        view.panBy({-32100.125, -103800.75});
        const PointD mouse{173,73};
        const auto world = view.mapToScene(mouse);
        for (int i = 0; i < 500; ++i) {
            CHECK(view.setZoomAt(i % 2 ? .021 : 63.875, mouse));
            const auto anchor = view.mapFromScene(world);
            CHECK(std::hypot(anchor.x - mouse.x, anchor.y - mouse.y) <= 1);
            const PointD local{double(i % 317),double(i % 251)};
            const auto restored = view.mapFromScene(view.mapToScene(local));
            CHECK(std::hypot(restored.x - local.x, restored.y - local.y) <= 1);
        }
        CHECK(!view.setZoomAt(0, mouse));
        CHECK(!view.setZoomAt(std::numeric_limits<double>::quiet_NaN(), mouse));
    }
}

void selectionGeometry() {
    for (float dpi : {1.f, 1.25f, 1.5f, 2.f}) for (double zoom : {.75, 1., 1.5}) {
        for (PointD end : {PointD{20,60}, PointD{60,20}, PointD{60,60}}) {
            GraphicsScene scene;
            View view;
            view.scale = dpi;
            view.resize(320,240);
            view.setScene(&scene);
            const auto id = scene.addLine({20,20}, end, ink, 5);
            view.setSelection({id});
            CHECK(view.setZoomAt(zoom, {}));
            DisplayList list;
            DisplayListCanvas canvas(list, view.rect(), dpi);
            view.paint(canvas);
            const size_t n = end.x == end.y ? 4 : 3;
            CHECK(list.cmds.size() == n);
            if (list.cmds.size() != n) continue;
            const auto& a = list.cmds[n - 2];
            const auto& b = list.cmds[n - 1];
            if (end.x == end.y) {
                CHECK(list.cmds[1].type == CmdType::Line && list.cmds[1].p0 == b.p0 &&
                      list.cmds[1].p1 == b.p1 && list.cmds[1].thickness == b.thickness);
                CHECK(a.type == CmdType::Line && b.type == CmdType::Line);
                CHECK(a.p0 == b.p0 && a.p1 == b.p1 && a.thickness > b.thickness);
            } else {
                CHECK(a.type == CmdType::FillRoundRect && b.type == CmdType::StrokeRect);
                const int center = static_cast<int>(std::lround(20 * dpi * zoom));
                CHECK((end.x == 20 ? a.rect.x + a.rect.w / 2 : a.rect.y + a.rect.h / 2) == center);
                CHECK(b.rect == a.rect.adjusted(-view.dp(2), -view.dp(2), -view.dp(2), -view.dp(2)));
                CHECK(view.itemAt({center,center}) == id);
                const Rect expected = b.rect;
                scene.addRect({end.x-4, end.y-4, 18, 18}, ink, 1);
                list.clear();
                view.paint(canvas);
                CHECK(list.cmds.size() == 4 && list.cmds.back().type == CmdType::StrokeRect &&
                      list.cmds.back().rect == expected);
            }
        }
    }
}

void overviewCache() {
    GraphicsScene scene;
    View v;
    v.resize(400, 400);
    v.setScene(&scene);
    const auto a = scene.addRect({12,12,4,4}, ink);
    for (int i = 1; i < 4096; ++i) scene.addRect({12. + (i%64)*5, 12. + (i/64)*5, 4, 4}, ink);
    auto frame = [&] {
        DisplayList list;
        DisplayListCanvas c(list, v.rect(), v.scaleFactor());
        v.paint(c);
        return list.cmds.size() > 1 && list.cmds[1].type == CmdType::Image ? list.cmds[1].image : ImageRef{};
    };
    const auto first = frame();
    CHECK(first && v.paintedItems().size() == 4096);
    v.panBy({3,4});
    CHECK(frame() == first && v.itemAt({16,17}) == a);
    v.setSelection({a});
    CHECK(frame() == first);
    CHECK(scene.moveItems({a}, {2,3}, &v.undoStack()));
    const auto moved = frame();
    CHECK(moved && moved != first && moved->pixels != first->pixels);
    CHECK(v.undoStack().undo());
    const auto restored = frame();
    CHECK(restored && first && restored->pixels == first->pixels);
    CHECK(scene.setLayer(a, 42));
    const auto reordered = frame();
    CHECK(reordered && reordered != restored && v.paintedItems().back() == a);
    v.panBy({.5,.25});
    const auto fractional = frame();
    CHECK(fractional && fractional != reordered);
    CHECK(v.setZoomAt(.75, {}));
    const auto zoomed = frame();
    CHECK(zoomed && zoomed != fractional);
    v.setOverviewCacheEnabled(false);
    CHECK(!frame());
    v.setOverviewCacheEnabled(true);
    CHECK(frame());
    CHECK(scene.remove(a) && !frame() && v.selection().empty());
}

void viewport() {
    GraphicsScene scene;
    View view;
    view.resize(320,240);
    view.setScene(&scene);
    const auto box = scene.addRect({5,10,40,40},ink);
    const auto cross = scene.addLine({-300,80},{900,80},ink,2,1);
    const auto text = scene.addText({301,30,150,30},"visible",ink,10,2);
    scene.addRect({-70,50,10,10}, ink);
    scene.addText({-200,-60,100,10},"outside",ink);
    scene.addLine({300,400},{450,200},ink,1);
    for (int i = 0; i < 10000; ++i) scene.addRect({500. + i,300,10,10},ink);
    DisplayList list;
    DisplayListCanvas canvas(list, view.rect(), 1);
    view.paint(canvas);
    CHECK(view.paintedItems() == std::vector<Id>{box,cross,text});
    CHECK(list.cmds.size() == 4);
    for (const auto& c : list.cmds) CHECK(c.text != "outside");
    view.panBy({-1e6,0});
    list.clear();
    view.paint(canvas);
    CHECK(view.paintedItems().empty() && list.cmds.size() == 1);
}

void gestures() {
    Window owner;
    owner.resize(640,440);
    auto* v = new View(&owner);
    v->setGeometry(owner.rect());
    auto scene = std::make_unique<GraphicsScene>();
    const Id a = scene->addRect({20,30,40,30},ink), b = scene->addText({100,30,30,20},"B",ink);
    v->setScene(scene.get());
    const auto left = [&](PointerAction action, Point p, int mods = 0) {
        owner.framePointer(action,p,action == PointerAction::Move ? MouseButton::None : MouseButton::Left,
                           action == PointerAction::Release ? NoButton : LeftButton,0,mods);
    };
    left(PointerAction::Press,{5,5});
    left(PointerAction::Move,{150,70});
    left(PointerAction::Release,{150,70});
    CHECK(v->selection() == std::vector<Id>{a,b});
    for (int i = 0; i < 100; ++i) {
        left(PointerAction::Press,{40,40});
        left(PointerAction::Move,{65,70});
        CHECK(scene->item(a)->a == PointD{20,30} && v->undoStack().index() == 0);
        left(PointerAction::Release,{65,70});
        CHECK(v->undoStack().count() == 1 && scene->item(a)->a == PointD{45,60} && scene->item(b)->a == PointD{125,60});
        owner.frameKeyPress('Z', ControlModifier);
        CHECK(scene->item(a)->a == PointD{20,30} && scene->item(b)->a == PointD{100,30});
    }
    left(PointerAction::Press,{40,40});
    left(PointerAction::Move,{90,70});
    owner.setMouseGrab(nullptr);
    left(PointerAction::Release,{90,70});
    CHECK(scene->item(a)->a == PointD{20,30} && !v->undoStack().canUndo());
    left(PointerAction::Press,{40,40});
    left(PointerAction::Move,{90,70});
    owner.frameKeyPress(Key_Escape,0);
    left(PointerAction::Release,{90,70});
    CHECK(scene->item(a)->a == PointD{20,30});
    left(PointerAction::Press,{110,40},ControlModifier);
    left(PointerAction::Release,{110,40},ControlModifier);
    CHECK(v->selection() == std::vector<Id>{a});
    owner.framePointer(PointerAction::Press,{60,60},MouseButton::Middle,MiddleButton,0,0);
    owner.framePointer(PointerAction::Move,{90,100},MouseButton::None,MiddleButton,0,0);
    owner.framePointer(PointerAction::Release,{90,100},MouseButton::Middle,NoButton,0,0);
    CHECK(v->pan() == PointD{30,40});
    const auto old = v->mapToScene({70,80});
    MouseEvent wheel(MouseWheel,{70,80},{},MouseButton::None,0,120,0);
    CHECK(v->sendEvent(wheel) && v->zoom() > 1 && v->itemAt({70,80}) == a);
    const auto after = v->mapFromScene(old);
    CHECK(std::hypot(after.x - 70, after.y - 80) <= 1);
    CHECK(scene->moveItems({a,b},{20,10},&v->undoStack()));
    CHECK(scene->moveItems({b},{2,0}));
    auto blocked = v->undoStack().undo();
    CHECK(blocked.error == UndoError::Conflict && blocked.record == b);
    CHECK(scene->item(a)->a == PointD{40,40} && scene->item(b)->a == PointD{122,40});
    CHECK(scene->remove(a) && v->selection().empty());
    CHECK(v->undoStack().undo().error == UndoError::MissingTarget);
    scene.reset();
    CHECK(!v->scene() && v->selection().empty() && !v->undoStack().count());
}
} // namespace

int main() {
    if (!Application::instance().init()) return 2;
    boundaries();
    compareAll();
    transforms();
    selectionGeometry();
    overviewCache();
    viewport();
    gestures();
    std::printf("graphics checks=%d failures=%d\n", checks, failures);
    return failures ? 1 : 0;
}

#include "nakedui/core/window.h"
#include "nakedui/core/touch_target.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/scrollarea.h"
#include "nakedui/widgets/slider.h"
#include <cmath>
#include <cstdio>

using namespace nui;
#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #test); return 1; } } while (0)

struct Probe : Widget, TouchTarget {
    using Widget::Widget;
    TouchGestureResult last{TouchGestureKind::Cancel, -1};
    bool touchGestureEvent(const TouchGestureResult& g) override { last = g; return true; }
};

int main() {
    Window w;
    w.Widget::setVisible(true);
    auto* button = new Button("tap", &w);
    button->setGeometry({0,0,140,50});
    int clicks = 0;
    button->clicked.connect([&] { ++clicks; });
    using A = TouchAction;
    using R = TouchResponse;
    CHECK(w.frameTouch({A::Down, 5, {30,20}}) == R::Pending);
    CHECK(w.touchActive() && clicks == 0);
    w.frameTouchCancel();
    CHECK(!w.touchActive() && clicks == 0);
    w.frameTouch({A::Down, 3, {30,20}});
    CHECK(w.frameTouch({A::Move, 3, {32,36}}) == R::Scroll);
    w.frameTouch({A::Up, 3, {32,36}});
    CHECK(clicks == 0);
    w.frameTouch({A::Down, 5, {30,20}});
    w.frameTouch({A::Up, 5, {30,20}});
    CHECK(clicks == 1);

    auto* s1 = new Slider(&w);
    auto* s2 = new Slider(&w);
    s1->setGeometry({0,60,200,40});
    s2->setGeometry({0,110,200,40});
    int original = s1->value();
    w.frameTouch({A::Down, 2, {10,80}});
    w.frameTouch({A::Move, 2, {13,130}});
    w.frameTouch({A::Up, 2, {13,130}});
    CHECK(s1->value() == original);
    w.frameTouch({A::Down, 8, {80,80}});
    w.frameTouch({A::Down, 2, {80,130}});
    w.frameTouch({A::Move, 2, {15,130}});
    w.frameTouch({A::Move, 8, {160,80}});
    CHECK(s1->value() > 65 && s2->value() < 20);
    w.frameTouch({A::Up, 8, {160,80}});
    CHECK(w.touchActive());
    w.frameTouch({A::Move, 2, {170,130}});
    CHECK(s2->value() > 75);
    w.frameTouchCancel();
    CHECK(!w.touchActive());

    auto* custom = new Probe(&w);
    custom->setGeometry({250,0,300,300});
    w.frameTouch({A::Down, 6, {280,40}});
    w.frameTouch({A::Down, 1, {300,40}});
    w.frameTouch({A::Move, 1, {280,80}});
    CHECK(custom->last.kind == TouchGestureKind::PinchRotate);
    CHECK(std::abs(custom->last.scale-2.f) < 0.01f);
    CHECK(std::abs(custom->last.rotationRadians-1.5708f) < 0.01f);
    w.frameTouch({A::Up, 1, {280,80}});
    CHECK(custom->last.ended && w.touchActive());
    w.frameTouch({A::Move, 6, {281,42}});
    CHECK(custom->last.scrollY == 2.f && custom->last.pointerId == 6);
    w.frameTouchCancel();
    CHECK(custom->last.kind == TouchGestureKind::Cancel);
    w.frameTouch({A::Down, 11, {300,80}});
    CHECK(w.frameTouch({A::Up, 11, {300,80}, 8, true}) == R::Tap);
    CHECK(custom->last.kind == TouchGestureKind::DoubleTap);
    w.frameTouch({A::Down, 2, {300,80}});
    w.frameTouch({A::LongPress, 2, {300,80}});
    CHECK(custom->last.kind == TouchGestureKind::LongPress);
    CHECK(w.frameTouch({A::Up, 2, {300,80}}) == R::Handled);
    CHECK(custom->last.kind == TouchGestureKind::LongPress);
    w.frameTouch({A::Down, 2, {300,80}});
    delete custom;
    CHECK(w.frameTouch({A::Up, 2, {300,80}}) == R::Ignored);

    auto* outer = new ScrollArea(&w);
    outer->setGeometry({0,200,200,180});
    auto* content = new Widget;
    content->setMinimumSize({170,500});
    outer->setContent(content);
    auto* inner = new ScrollArea(content);
    inner->setGeometry({0,0,150,120});
    auto* list = new Widget;
    list->setMinimumSize({100,300});
    inner->setContent(list);
    w.frameTouch({A::Down, 2, {40,270}});
    CHECK(w.frameTouch({A::Move, 2, {40,240}}) == R::Scroll);
    CHECK(w.frameTouchScroll({0, 30}).y == 30);
    CHECK(inner->scrollY() == 30 && outer->scrollY() == 0);
    auto rest = w.frameTouchScroll({0, 2000});
    CHECK(rest.y == inner->maximumScrollY() + outer->maximumScrollY() - 30);
    CHECK(rest.y < 2000 && outer->scrollY() > 0);
    w.frameTouchCancel();
    CHECK(w.frameTouchScroll({0,-30}).y == 0);
    std::puts("PASS delayed tap, cancel, two sliders, pinch, target lifetime, nested scroll");
}

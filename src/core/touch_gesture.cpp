#include "nakedui/core/touch_gesture.h"
#include <cmath>

namespace nui {
TouchGestureResult pinchGesture(int id, Point startA, Point startB, Point a, Point b) {
    TouchGestureResult g{TouchGestureKind::PinchRotate, id, {(a.x+b.x)/2, (a.y+b.y)/2}};
    const float x = float(startB.x-startA.x), y = float(startB.y-startA.y);
    const float u = float(b.x-a.x), v = float(b.y-a.y);
    const float initial = std::hypot(x, y);
    if (initial > 0) {
        g.scale = std::hypot(u, v) / initial;
        g.rotationRadians = std::atan2(x*v - y*u, x*u + y*v);
    }
    return g;
}
} // namespace nui

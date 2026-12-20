#pragma once

#include "touch_gesture.h"

namespace nui {

// Optional interface for custom widgets that want independent multi-touch.
// It is intentionally separate from Widget so existing controls keep mouse behavior.
class TouchTarget {
public:
    virtual ~TouchTarget() = default;
    virtual void touchPointEvent(const TouchEvent&) {}
    virtual bool touchGestureEvent(const TouchGestureResult& result) = 0;
};

} // namespace nui

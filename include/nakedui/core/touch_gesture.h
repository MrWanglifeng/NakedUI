#pragma once
#include "touch.h"

namespace nui {
enum class TouchGestureKind { Tap, DoubleTap, LongPress, Scroll, PinchRotate, Cancel };
struct TouchGestureResult {
    TouchGestureKind kind;
    int pointerId;
    Point centroid{};
    bool ended = false;
    float scrollX = 0.f, scrollY = 0.f;
    float scale = 1.f, rotationRadians = 0.f;
};

// 两个触点从开始配对时算起的绝对变换，单指移动则报告本次位移。
TouchGestureResult pinchGesture(int id, Point startA, Point startB, Point a, Point b);
} // namespace nui

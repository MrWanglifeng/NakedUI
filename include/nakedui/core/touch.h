#pragma once
#include "nakedui/graphics/geometry.h"

namespace nui {
// 一个事件对应一根手指。id 在这次接触结束前保持不变，坐标为窗口客户区物理像素。
enum class TouchAction { Down, Move, Up, LongPress, Cancel };
struct TouchEvent {
    TouchAction action;
    int id;
    Point position;
    int slop = 8;
    bool doubleTap = false;
};
enum class TouchResponse { Pending, Handled, Scroll, Tap, Editor, Ignored };
} // namespace nui

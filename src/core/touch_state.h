#pragma once
#include "nakedui/core/window.h"
#include <map>

namespace nui {
struct Window::TouchState {
    enum class Mode { Pending, Drag, Scroll, Custom, Suppressed };
    struct Contact {
        Widget* target;
        Guard guard;
        Point start, last;
        Mode mode = Mode::Pending;
        int partner = -1;
        bool moved = false, multiple = false, held = false;
    };
    std::map<int, Contact> contacts;
    Widget* scroller = nullptr;
    Guard scrollGuard;
};
} // namespace nui

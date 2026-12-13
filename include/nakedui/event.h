// NakedUI - 输入事件
#pragma once

#include "geometry.h"

#include <string>

namespace nui {

enum class MouseButton {
    None = 0,
    Left = 1,
    Right = 2,
    Middle = 3,
};

enum MouseButtonMask {
    NoButton = 0,
    LeftButton = 1 << 0,
    RightButton = 1 << 1,
    MiddleButton = 1 << 2,
};

enum KeyboardModifier {
    NoModifier = 0,
    ShiftModifier = 1 << 0,
    ControlModifier = 1 << 1,
    AltModifier = 1 << 2,
};

// 常用键值（与 Win32 VK_* 对齐，便于后端直传）
enum Key {
    Key_Unknown = 0,
    Key_Backspace = 0x08,
    Key_Tab = 0x09,
    Key_Return = 0x0D,
    Key_Escape = 0x1B,
    Key_Space = 0x20,
    Key_PageUp = 0x21,
    Key_PageDown = 0x22,
    Key_End = 0x23,
    Key_Home = 0x24,
    Key_Left = 0x25,
    Key_Up = 0x26,
    Key_Right = 0x27,
    Key_Down = 0x28,
    Key_Delete = 0x2E,
    Key_F2 = 0x71,       // 表格里"编辑当前格"的通用键（Windows 下与 VK_F2 同值）
};

enum MouseAction {
    MousePress,
    MouseRelease,
    MouseMove,
    MouseDoubleClick,
    MouseWheel,
};

class MouseEvent {
public:
    MouseEvent() = default;
    MouseEvent(MouseAction action, const Point& localPos, const Point& globalPos, MouseButton button, int buttons,
               int wheelDelta, int modifiers)
        : action_(action),
          localPos_(localPos),
          globalPos_(globalPos),
          button_(button),
          buttons_(buttons),
          wheelDelta_(wheelDelta),
          modifiers_(modifiers) {}

    MouseAction action() const { return action_; }
    // 相对当前接收控件左上角
    Point pos() const { return localPos_; }
    Point globalPos() const { return globalPos_; }
    MouseButton button() const { return button_; }
    int buttons() const { return buttons_; }        // 位掩码 MouseButtonMask
    int wheelDelta() const { return wheelDelta_; }  // 一格 = 120
    int modifiers() const { return modifiers_; }

    bool isAccepted() const { return accepted_; }
    void accept() { accepted_ = true; }
    void ignore() { accepted_ = false; }

    void setLocalPos(const Point& p) { localPos_ = p; }

private:
    MouseAction action_ = MouseMove;
    Point localPos_;
    Point globalPos_;
    MouseButton button_ = MouseButton::None;
    int buttons_ = NoButton;
    int wheelDelta_ = 0;
    int modifiers_ = NoModifier;
    bool accepted_ = false;
};

class KeyEvent {
public:
    KeyEvent() = default;
    KeyEvent(int key, int modifiers, const std::string& text)
        : key_(key), modifiers_(modifiers), text_(text) {}

    int key() const { return key_; }
    int modifiers() const { return modifiers_; }
    // 字符输入时的 UTF-8 文本（可能为空，如功能键）
    const std::string& text() const { return text_; }

    bool isAccepted() const { return accepted_; }
    void accept() { accepted_ = true; }
    void ignore() { accepted_ = false; }

private:
    int key_ = Key_Unknown;
    int modifiers_ = NoModifier;
    std::string text_;
    bool accepted_ = false;
};

} // namespace nui
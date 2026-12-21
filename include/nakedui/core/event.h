// NakedUI - 输入事件
#pragma once

#include "nakedui/graphics/geometry.h"

#include <string>
#include <utility>
#include <vector>

namespace nui {

// ---------------------------------------------------------------- 事件类型
//
// 统一的事件分类。Qt 用 QEvent::Type 做同一件事：让"拦截"这件事只需要认一个
// 整数，而不是认 N 个虚函数签名。库内**所有**输入与系统通知都走这张表。
enum class EventType {
    None = 0,
    // 输入
    MousePress,
    MouseRelease,
    MouseMove,
    MouseDoubleClick,
    Wheel,
    KeyPress,
    KeyRelease,
    CharInput,
    Drop,
    // 结构/状态
    Resize,
    Show,
    Hide,
    Close,
    FocusIn,
    FocusOut,
    // 系统/环境（这几条是 PDFWidget 那类"自绘大画布"控件真正需要的）
    ScreenChange,   // 窗口换到了另一块屏幕（DPI 可能没变）
    DpiChange,      // 缩放比例变了（换屏/系统设置/拖动到另一块屏）
    // 宿主自定义起点
    User = 1000,
};

// 事件基类：只带"类型 + 是否被吃掉"。
// 具体载荷在各派生类里（MouseEvent / KeyEvent / DropEvent / ...），
// 与 Qt 的 QMouseEvent : QInputEvent : QEvent 同构，但**不做隐式分配**。
class Event {
public:
    explicit Event(EventType t) : type_(t) {}
    virtual ~Event() = default;

    EventType type() const { return type_; }

    bool isAccepted() const { return accepted_; }
    void accept() { accepted_ = true; }
    void ignore() { accepted_ = false; }

    // 被过滤器吃掉：调用方据此不再走默认处理（也不需要再看 accepted）
    bool isFiltered() const { return filtered_; }
    void setFiltered(bool on = true) { filtered_ = on; }

    // 通用判定：这件事已经有人认领了
    bool isHandled() const { return accepted_ || filtered_; }

protected:
    void setType(EventType t) { type_ = t; }

private:
    EventType type_ = EventType::None;
    bool accepted_ = false;   // 默认"没人要"：与库内既有 mousePressEvent 返回 false 的语义一致
    bool filtered_ = false;
};

// ---------------------------------------------------------------- 输入事件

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
    Key_F3 = 0x72,
    Key_F4 = 0x73,
};

enum MouseAction {
    MousePress,
    MouseRelease,
    MouseMove,
    MouseDoubleClick,
    MouseWheel,
};

class MouseEvent : public Event {
public:
    MouseEvent() : Event(EventType::MouseMove) {}
    MouseEvent(MouseAction action, const Point& localPos, const Point& globalPos, MouseButton button, int buttons,
               int wheelDelta, int modifiers)
        : Event(typeOf(action)),
          action_(action),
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

    void setLocalPos(const Point& p) { localPos_ = p; }

private:
    static EventType typeOf(MouseAction a) {
        switch (a) {
        case MousePress: return EventType::MousePress;
        case MouseRelease: return EventType::MouseRelease;
        case MouseMove: return EventType::MouseMove;
        case MouseDoubleClick: return EventType::MouseDoubleClick;
        case MouseWheel: return EventType::Wheel;
        }
        return EventType::MouseMove;
    }

    MouseAction action_ = MouseMove;
    Point localPos_;
    Point globalPos_;
    MouseButton button_ = MouseButton::None;
    int buttons_ = NoButton;
    int wheelDelta_ = 0;
    int modifiers_ = NoModifier;
};

class KeyEvent : public Event {
public:
    KeyEvent() : Event(EventType::KeyPress) {}
    KeyEvent(int key, int modifiers, const std::string& text)
        : Event(EventType::KeyPress), key_(key), modifiers_(modifiers), text_(text) {}
    // 字符输入（WM_CHAR）与按键（WM_KEYDOWN）共用载荷，只差一个类型标签
    KeyEvent(int key, int modifiers, const std::string& text, EventType kind)
        : Event(kind), key_(key), modifiers_(modifiers), text_(text) {}

    int key() const { return key_; }
    int modifiers() const { return modifiers_; }
    // 字符输入时的 UTF-8 文本（可能为空，如功能键）
    const std::string& text() const { return text_; }

private:
    int key_ = Key_Unknown;
    int modifiers_ = NoModifier;
    std::string text_;
};

// 拖放所处的阶段。对齐 OLE IDropTarget 的四个回调，一一对应。
//
// 为什么不用"一个 Drop 事件 + 在别处再发悬停回调"：拖动过程中的四次通知
// 载荷完全一样（同一批文件、同一个位置、同一组修饰键），拆成两套类型只会让
// 调用方写两遍解析逻辑。用一个带 phase 的事件，dropEvent 里判一下 phase 就行。
enum class DropPhase {
    Enter,  // 刚进入目标区域，只发一次
    Over,   // 在目标上移动，高频（别在这里做重活）
    Leave,  // 离开，没放下
    Drop,   // 松手放下了
};

// 拖放效果位。数值与 Win32 的 DROPEFFECT_* 一致（拷贝 1 / 移动 2 / 链接 4），
// 平台层直接 cast 即可，不需要维护一张换算表。
enum DropEffect : unsigned {
    DropEffectNone = 0,
    DropEffectCopy = 1,
    DropEffectMove = 2,
    DropEffectLink = 4,
};

// 文件拖入（对齐 Qt 的 dropEvent + QMimeData.urls）。
//
// 覆盖"从资源管理器拖文件进来"的完整过程：Enter → Over* →（Drop | Leave）。
// 路径是 UTF-8 绝对路径（与 nui::file 一致），pos 是**接收控件自己的局部坐标**
// （派发时由窗口换算），修饰键是当前键盘状态。
//
// 悬停反馈靠 dropEffect：DragOver 阶段把 effect 设成 Copy 还是 Move，
// 决定用户看到的鼠标是"复制"还是"移动"，也决定松手后源方会不会删原文件。
class DropEvent : public Event {
public:
    DropEvent() : Event(EventType::Drop) {}
    DropEvent(std::vector<std::string> files, const Point& localPos, int modifiers,
              DropPhase phase = DropPhase::Drop,
              unsigned allowedEffects = DropEffectCopy,
              unsigned dropEffect = DropEffectNone)
        : Event(EventType::Drop),
          files_(std::move(files)),
          pos_(localPos),
          modifiers_(modifiers),
          phase_(phase),
          allowedEffects_(allowedEffects),
          dropEffect_(dropEffect) {}

    const std::vector<std::string>& files() const { return files_; }
    bool hasFiles() const { return !files_.empty(); }
    // 第一个文件（"拖一个 PDF 进来打开"是绝对主场景，省掉宿主每次判空）
    std::string firstFile() const { return files_.empty() ? std::string() : files_.front(); }
    Point pos() const { return pos_; }
    int modifiers() const { return modifiers_; }

    DropPhase phase() const { return phase_; }
    // 源方愿意接受的效果（可能是 Multiple）
    unsigned allowedEffects() const { return allowedEffects_; }
    // 目标方想要的效果。Enter/Over 里设置它，平台层会把它变成鼠标光标。
    unsigned dropEffect() const { return dropEffect_; }
    void setDropEffect(unsigned effect) {
        // 只接受源方允许的效果：源方只给了 Copy，目标偏要 Move，
        // 平台层会把光标画成禁止符，然后用户松手什么都没发生 —— 这种静默失败最难查。
        dropEffect_ = effect & (allowedEffects_ | DropEffectNone);
    }

    void setPos(const Point& p) { pos_ = p; }

private:
    std::vector<std::string> files_;
    Point pos_;
    int modifiers_ = NoModifier;
    DropPhase phase_ = DropPhase::Drop;
    unsigned allowedEffects_ = DropEffectCopy;
    unsigned dropEffect_ = DropEffectNone;
};

// ---------------------------------------------------------------- 结构 / 系统事件

class ResizeEvent : public Event {
public:
    ResizeEvent(const Size& oldSize, const Size& size)
        : Event(EventType::Resize), oldSize_(oldSize), size_(size) {}
    const Size& oldSize() const { return oldSize_; }
    const Size& size() const { return size_; }

private:
    Size oldSize_;
    Size size_;
};

// Show / Hide / Close / FocusIn / FocusOut：只带类型，没有额外载荷
class NotifyEvent : public Event {
public:
    explicit NotifyEvent(EventType t) : Event(t) {}
};

// 窗口换屏：换到另一块显示器（DPI 可能完全一样，所以 DpiChange 覆盖不到这件事）
class ScreenChangeEvent : public Event {
public:
    ScreenChangeEvent() : Event(EventType::ScreenChange) {}
    ScreenChangeEvent(int index, const Rect& screenRect, float scale, const Rect& windowRect)
        : Event(EventType::ScreenChange), index_(index), screenRect_(screenRect), scale_(scale),
          windowRect_(windowRect) {}

    int index() const { return index_; }              // 显示器序号（0 起，主屏为 0）
    const Rect& screenRect() const { return screenRect_; }   // 设备像素，虚拟桌面坐标
    float scale() const { return scale_; }            // 这块屏的缩放（1.0 / 1.25 / 1.5 / 2.0）
    const Rect& windowRect() const { return windowRect_; }   // 换屏后窗口应该占的客户区

private:
    int index_ = 0;
    Rect screenRect_;
    float scale_ = 1.f;
    Rect windowRect_;
};

// 缩放比例变化：自绘位图（PDF 页、缩略图）必须按新 DPR 重采样，否则一放大就糊
class DpiChangeEvent : public Event {
public:
    DpiChangeEvent() : Event(EventType::DpiChange) {}
    DpiChangeEvent(float oldScale, float newScale, const Rect& suggested)
        : Event(EventType::DpiChange), oldScale_(oldScale), newScale_(newScale), suggested_(suggested) {}

    float oldScale() const { return oldScale_; }
    float newScale() const { return newScale_; }
    // WM_DPICHANGED 建议的新窗口矩形（设备像素）；空矩形表示"平台没给建议"
    const Rect& suggestedRect() const { return suggested_; }

private:
    float oldScale_ = 1.f;
    float newScale_ = 1.f;
    Rect suggested_;
};

// 事件过滤器：装在控件上，比控件自己的虚函数**先**跑。
// 返回 true = 这件事到此为止（控件收到 isFiltered()==true，可据此跳过默认处理）。
class Widget;

class EventFilter {
public:
    virtual ~EventFilter() = default;
    virtual bool eventFilter(Widget& w, Event& e) = 0;
};

} // namespace nui

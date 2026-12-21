#pragma once

#include "nakedui/core/guard.h"
#include "nakedui/core/signal.h"

#include <string_view>
#include <vector>

namespace nui {
class Widget;
class Window;
class CommandRegistry;

struct Shortcut {
    int key = 0;
    int modifiers = 0;
    static Shortcut parse(std::string_view sequence);
    bool operator==(const Shortcut&) const = default;
    explicit operator bool() const { return key != 0; }
};

enum class ShortcutScope { Focus, Popup, Window, Application };

struct ShortcutConflict {
    Shortcut shortcut;
    ShortcutScope scope;
    int first, second;
};

// 命令文本变化时更新绑定。每层只允许一个可执行者，冲突时不执行也不向下层传递。
class ShortcutRegistry {
public:
    int bind(CommandRegistry& commands, ShortcutScope scope, Widget* owner = nullptr);
    void unbind(int token);
    std::vector<ShortcutConflict> conflicts(Window& window) const;
    bool dispatch(Window& window, ShortcutScope scope, Shortcut key);
    Signal<ShortcutConflict> ambiguous;

private:
    struct KeyBinding { Shortcut key; int id; };
    struct Source {
        int token;
        CommandRegistry* commands;
        Guard commandLife;
        ShortcutScope scope;
        Widget* owner;
        Guard ownerLife;
        Connection changed;
        std::vector<KeyBinding> keys;
        bool alive() const;
        bool applies(Window& window) const;
    };
    void refresh(int token);
    std::vector<Source> sources_;
    int nextToken_ = 1;
};

} // namespace nui

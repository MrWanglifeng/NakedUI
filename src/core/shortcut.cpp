#include "nakedui/core/shortcut.h"

#include "nakedui/core/command.h"
#include "nakedui/core/window.h"

#include <algorithm>
#include <charconv>
#include <string>

namespace nui {

Shortcut Shortcut::parse(std::string_view sequence) {
    Shortcut result;
    while (!sequence.empty()) {
        const size_t plus = sequence.find('+');
        std::string token(sequence.substr(0, plus));
        for (char& c : token) if ('a' <= c && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        if (plus != std::string_view::npos) {
            const int bit = token == "CTRL" ? ControlModifier : token == "SHIFT" ? ShiftModifier :
                            token == "ALT" ? AltModifier : 0;
            if (!bit || (bit & result.modifiers)) return {};
            result.modifiers |= bit;
            sequence.remove_prefix(plus + 1);
            continue;
        }
        if (token.size() == 1 && ((token[0] >= 'A' && token[0] <= 'Z') || (token[0] >= '0' && token[0] <= '9')))
            result.key = token[0];
        else if (token == "ESC" || token == "ESCAPE") result.key = Key_Escape;
        else if (token == "ENTER" || token == "RETURN") result.key = Key_Return;
        else if (token == "TAB") result.key = Key_Tab;
        else if (token == "SPACE") result.key = Key_Space;
        else if (token == "DEL" || token == "DELETE") result.key = Key_Delete;
        else if (token.size() > 1 && token[0] == 'F') {
            int n = 0;
            const auto end = token.data() + token.size();
            const auto parsed = std::from_chars(token.data() + 1, end, n);
            if (parsed.ec != std::errc() || parsed.ptr != end || n < 1 || n > 24) return {};
            result.key = 0x70 + n - 1;
        } else return {};
        return result;
    }
    return {};
}

bool ShortcutRegistry::Source::alive() const {
    return commandLife.alive() && (!owner || ownerLife.alive());
}

bool ShortcutRegistry::Source::applies(Window& window) const {
    if (!alive()) return false;
    if (scope == ShortcutScope::Application) return true;
    if (owner->window() != &window || !owner->isEnabled() || !owner->isVisible()) return false;
    if (scope == ShortcutScope::Window) return true;
    if (scope == ShortcutScope::Focus) return owner == window.focusWidget();
    if (window.isPopup()) return true;
    Widget* top = window.topOverlay();
    for (auto* p = owner; p; p = p->parent()) if (p == top) return true;
    return false;
}

int ShortcutRegistry::bind(CommandRegistry& commands, ShortcutScope scope, Widget* owner) {
    if ((scope == ShortcutScope::Application) != (owner == nullptr)) return 0;
    std::erase_if(sources_, [](const Source& source) { return !source.alive(); });
    for (const auto& source : sources_)
        if (source.commands == &commands && source.owner == owner && source.scope == scope) return source.token;
    const int token = nextToken_++;
    Source source{token, &commands, commands.guard(), scope, owner, owner ? owner->guard() : Guard{}, {}, {}};
    source.changed = commands.changed.scopedConnect([this, token] { refresh(token); });
    sources_.push_back(std::move(source));
    refresh(token);
    return token;
}

void ShortcutRegistry::unbind(int token) {
    std::erase_if(sources_, [token](const Source& source) { return source.token == token || !source.alive(); });
}

void ShortcutRegistry::refresh(int token) {
    for (auto& source : sources_) {
        if (source.token != token || !source.alive()) continue;
        source.keys.clear();
        for (const auto& action : source.commands->commands()) {
            if (!action.enabled || !source.commands->visibleForRole(action)) continue;
            if (auto key = Shortcut::parse(action.shortcut)) source.keys.push_back({key, action.id});
        }
        break;
    }
}

std::vector<ShortcutConflict> ShortcutRegistry::conflicts(Window& window) const {
    std::vector<ShortcutConflict> result;
    for (size_t i = 0; i < sources_.size(); ++i) {
        const auto& first = sources_[i];
        if (!first.applies(window)) continue;
        for (size_t j = i; j < sources_.size(); ++j) {
            const auto& next = sources_[j];
            if (first.scope != next.scope || !next.applies(window)) continue;
            for (const auto& a : first.keys) for (const auto& b : next.keys) {
                if (i == j && a.id >= b.id) continue;
                if (first.commands == next.commands && a.id == b.id) continue;
                if (a.key == b.key) result.push_back({a.key, first.scope, a.id, b.id});
            }
        }
    }
    return result;
}

bool ShortcutRegistry::dispatch(Window& window, ShortcutScope scope, Shortcut key) {
    CommandRegistry* selected = nullptr;
    int id = 0;
    for (const auto& source : sources_) {
        if (source.scope != scope || !source.applies(window)) continue;
        for (const auto& binding : source.keys) {
            if (binding.key != key) continue;
            if (selected && (selected != source.commands || id != binding.id)) {
                ambiguous.emit({key, scope, id, binding.id});
                return true;
            }
            selected = source.commands;
            id = binding.id;
        }
    }
    return selected && selected->trigger(id);
}
} // namespace nui

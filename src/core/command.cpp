#include "nakedui/core/command.h"
#include "nakedui/core/language.h"

#include <algorithm>
#include <unordered_set>
#include <utility>

namespace nui {

CommandRegistry::CommandRegistry() {
    languageConnection_ = languageChanged().scopedConnect(guard(), [this] {
        bool dirty = false;
        for (auto& item : items_) {
            if (item.textKey.empty()) continue;
            auto label = tr(item.textKey, {}, item.fallbackText);
            if (item.text == label) continue;
            item.text = std::move(label);
            dirty = true;
        }
        if (dirty) touch();
    });
}

void CommandRegistry::add(Action cmd) {
    if (!cmd.textKey.empty()) {
        if (cmd.fallbackText.empty()) cmd.fallbackText = cmd.text;
        cmd.text = tr(cmd.textKey, {}, cmd.fallbackText);
    }
    if (cmd.id == 0) return;
    for (Action& c : items_) {
        if (c.id == cmd.id) {
            c = std::move(cmd);
            if (c.checked) uncheckPeers(c.id);
            touch();
            return;
        }
    }
    items_.push_back(std::move(cmd));
    touch();
}

void CommandRegistry::add(int id, const std::string& text, IconId icon, const std::string& tooltip,
                                const std::string& shortcut, const std::string& keyTip) {
    Action c;
    c.id = id;
    c.text = text;
    c.icon = icon;
    c.tooltip = tooltip;
    c.shortcut = shortcut;
    c.keyTip = keyTip;
    add(std::move(c));
}

bool CommandRegistry::addIfAbsent(int id, const std::string& text, IconId icon,
                                        const std::string& tooltip, ActionKind kind) {
    if (id == 0) return false;
    if (find(id)) return false;
    Action c;
    c.id = id;
    c.text = text;
    c.icon = icon;
    c.tooltip = tooltip;
    c.kind = kind;
    // 静默入表：调用点正处在"往页里加项"的中途，这里若发 changed，
    // RibbonBar 的整页刷新会在半改状态上跑一遍。
    items_.push_back(std::move(c));
    return true;
}

void CommandRegistry::remove(int id) {
    for (size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].id == id) {
            items_.erase(items_.begin() + static_cast<long>(i));
            for (auto& group : groups_) std::erase(group.actions, id);
            touch();
            return;
        }
    }
}

// 按名称排序的 id 列表（视图，不改 items_ 物理顺序）。
std::vector<int> CommandRegistry::sortedCommandIds() const {
    std::vector<const Action*> list;
    list.reserve(items_.size());
    for (const Action& c : items_) list.push_back(&c);
    std::stable_sort(list.begin(), list.end(),
                     [](const Action* a, const Action* b) {
                         return a->text < b->text;
                     });
    std::vector<int> ids;
    ids.reserve(list.size());
    for (const Action* c : list) ids.push_back(c->id);
    return ids;
}

// 按「分组 → 名称」排序：给需要成组展示的地方用（自定义对话框左树）。
// 空分组（多数页签项可能没有）垫底，相当于"其他"。
std::vector<int> CommandRegistry::groupedCommandIds() const {
    std::vector<const Action*> list;
    list.reserve(items_.size());
    for (const Action& c : items_) list.push_back(&c);
    std::stable_sort(list.begin(), list.end(),
                     [](const Action* a, const Action* b) {
                         const bool ae = a->category.empty();
                         const bool be = b->category.empty();
                         if (ae != be) return !ae;            // 有分组的在前，空分组垫底
                         if (a->category != b->category) return a->category < b->category;
                         return a->text < b->text;
                     });
    std::vector<int> ids;
    ids.reserve(list.size());
    for (const Action* c : list) ids.push_back(c->id);
    return ids;
}

void CommandRegistry::clear() {
    if (items_.empty()) return;
    items_.clear();
    groups_.clear();
    touch();
}

void CommandRegistry::replaceFrom(const CommandRegistry& source) {
    if (&source == this) return;
    items_ = source.items_;
    role_ = source.role_;
    groups_ = source.groups_;
    touch();
}

void CommandRegistry::setRole(const std::string& role) {
    if (role_ == role) return;
    role_ = role;
    touch();
}

const Action* CommandRegistry::find(int id) const {
    for (const Action& c : items_) {
        if (c.id == id) return &c;
    }
    return nullptr;
}

Action* CommandRegistry::find(int id) {
    for (Action& c : items_) {
        if (c.id == id) return &c;
    }
    return nullptr;
}

bool CommandRegistry::setEnabled(int id, bool on) {
    Action* c = find(id);
    if (!c || c->enabled == on) return false;
    c->enabled = on;
    touch();
    return true;
}

bool CommandRegistry::setChecked(int id, bool on) {
    Action* c = find(id);
    if (!c || c->checked == on) return false;
    if (on) uncheckPeers(id);
    c->checked = on;
    touch();
    return true;
}

bool CommandRegistry::setText(int id, const std::string& text) {
    Action* c = find(id);
    if (!c || (c->text == text && c->textKey.empty())) return false;
    c->textKey.clear();
    c->fallbackText.clear();
    c->text = text;
    touch();
    return true;
}

bool CommandRegistry::setTextKey(int id, std::string key) {
    auto* item = find(id);
    if (!item || item->textKey == key) return false;
    if (item->textKey.empty()) item->fallbackText = item->text;
    item->textKey = std::move(key);
    item->text = item->textKey.empty() ? item->fallbackText : tr(item->textKey, {}, item->fallbackText);
    touch();
    return true;
}

bool CommandRegistry::setIcon(int id, IconId icon) {
    Action* c = find(id);
    if (!c || c->icon == icon) return false;
    c->icon = icon;
    touch();
    return true;
}

bool CommandRegistry::setBitmapIcon(int id, const ImageRef& bitmap) {
    Action* c = find(id);
    if (!c || c->bitmapIcon == bitmap) return false;
    c->bitmapIcon = bitmap;
    touch();
    return true;
}

bool CommandRegistry::setCategory(int id, const std::string& category) {
    Action* c = find(id);
    if (!c || c->category == category) return false;
    c->category = category;
    touch();
    return true;
}

bool CommandRegistry::setRoles(int id, std::vector<std::string> roles) {
    Action* c = find(id);
    if (!c || c->roles == roles) return false;
    c->roles = std::move(roles);
    touch();
    return true;
}

bool CommandRegistry::setKind(int id, ActionKind kind) {
    Action* c = find(id);
    if (!c || c->kind == kind) return false;
    c->kind = kind;
    touch();
    return true;
}

int CommandRegistry::setEnabledAll(bool on) {
    int n = 0;
    for (Action& c : items_) {
        if (c.enabled != on) {
            c.enabled = on;
            ++n;
        }
    }
    if (n > 0) touch();
    return n;
}

int CommandRegistry::setEnabledForCategory(const std::string& category, bool on) {
    int n = 0;
    for (Action& c : items_) {
        if (c.category != category || c.enabled == on) continue;
        c.enabled = on;
        ++n;
    }
    if (n > 0) touch();
    return n;
}

bool CommandRegistry::visibleForRole(const Action& cmd) const {
    if (role_.empty() || cmd.roles.empty()) return true;
    for (const std::string& r : cmd.roles) {
        if (r == role_) return true;
    }
    return false;
}


void CommandRegistry::touch() {
    if (depth_) dirty_ = true;
    else changed.emit();
}

void CommandRegistry::endUpdate() {
    if (--depth_ == 0 && std::exchange(dirty_, false)) changed.emit();
}

bool CommandRegistry::setShortcut(int id, std::string shortcut) {
    auto* action = find(id);
    if (!action || shortcut == action->shortcut) return false;
    action->shortcut = std::move(shortcut);
    touch();
    return true;
}

const ActionGroup* CommandRegistry::groupFor(int id) const {
    for (const auto& group : groups_)
        if (std::find(group.actions.begin(), group.actions.end(), id) != group.actions.end()) return &group;
    return nullptr;
}

bool CommandRegistry::setGroup(ActionGroup group) {
    if (!group.id || group.actions.empty()) return false;
    std::unordered_set<int> unique;
    for (int id : group.actions) {
        const ActionGroup* old = groupFor(id);
        if (!find(id) || !unique.insert(id).second || (old && old->id != group.id)) return false;
    }
    std::erase_if(groups_, [&](const ActionGroup& current) { return current.id == group.id; });
    bool checked = false;
    for (int id : group.actions) {
        Action& action = *find(id);
        action.kind = ActionKind::Toggle;
        if (group.exclusive && action.checked && std::exchange(checked, true)) action.checked = false;
    }
    groups_.push_back(std::move(group));
    touch();
    return true;
}

void CommandRegistry::removeGroup(int id) {
    if (std::erase_if(groups_, [id](const ActionGroup& g) { return g.id == id; })) touch();
}

void CommandRegistry::uncheckPeers(int id) {
    const auto* group = groupFor(id);
    if (!group || !group->exclusive) return;
    for (int peer : group->actions)
        if (peer != id) if (auto* other = find(peer)) other->checked = false;
}

bool CommandRegistry::canTrigger(int id) const {
    const auto* action = find(id);
    return action && action->enabled && visibleForRole(*action);
}

bool CommandRegistry::trigger(int id) { return activate(id, {}); }
bool CommandRegistry::triggerChecked(int id, bool checked) { return activate(id, checked); }

bool CommandRegistry::activate(int id, std::optional<bool> checked) {
    if (!canTrigger(id)) return false;
    const auto life = guard();
    if (const auto* action = find(id); checked.has_value() || action->kind == ActionKind::Toggle) {
        const auto* group = groupFor(id);
        setChecked(id, (group && group->exclusive) || checked.value_or(!action->checked));
    }
    if (life.expired() || !canTrigger(id)) return false;
    triggered.emit(id);
    return true;
}

} // namespace nui

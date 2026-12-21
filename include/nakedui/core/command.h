#pragma once

#include "nakedui/core/signal.h"
#include "nakedui/graphics/icon.h"
#include "nakedui/graphics/image.h"

#include <optional>
#include <string>
#include <vector>

namespace nui {

enum class ActionKind { Button, Toggle, Gallery, Menu, Other };

struct Action {
    int id = 0;
    std::string text;
    std::string tooltip;
    std::string shortcut;   // 显示用，如 "Ctrl+S"；搜索也认它
    std::string keyTip;     // 空 = 从 text 派生
    std::string category;   // 命令分组（搜索的第三路匹配、自定义对话框分组）
    std::vector<std::string> roles;   // 只对这些角色可见；空 = 所有角色
    ActionKind kind = ActionKind::Button;
    IconId icon = IconId::None;
    bool enabled = true;
    bool checked = false;
    // 位图图标（非 SVG）：非空时优先于矢量 icon
    ImageRef bitmapIcon;
    std::string textKey; // 可选语言资源键，缺失时沿用 text
    std::string fallbackText;
};

struct ActionGroup {
    int id = 0;
    std::vector<int> actions;
    bool exclusive = true;
};

class CommandRegistry : public Trackable {
public:
    CommandRegistry();
    ~CommandRegistry() override { closing.emit(); }
    void add(Action cmd);
    void add(int id, const std::string& text, IconId icon = IconId::None,
             const std::string& tooltip = std::string(), const std::string& shortcut = std::string(),
             const std::string& keyTip = std::string());
    // 幂等登记：id 已经有了就**原样不动**，返回 false。这是"任何一步加按钮都自动进命令工厂"
    // 的底座 —— 宿主先显式 add() 写全元数据（快捷键 / 分组 / KeyTip），后面简写的
    // addLargeButton(id, ...) 不会把那些元数据冲掉。静默（不发 changed）：
    // 调用点自己就在往页里加项，再回头发一次整页刷新只会在加项过程中重入。
    bool addIfAbsent(int id, const std::string& text, IconId icon = IconId::None,
                     const std::string& tooltip = std::string(),
                     ActionKind kind = ActionKind::Button);
    void remove(int id);
    void clear();
    void replaceFrom(const CommandRegistry& source);
    int count() const { return static_cast<int>(items_.size()); }
    bool contains(int id) const { return find(id) != nullptr; }
    const Action* find(int id) const;
    Action* find(int id);
    bool setEnabled(int id, bool on);
    bool setChecked(int id, bool on);
    bool setText(int id, const std::string& text);
    bool setTextKey(int id, std::string key);
    bool setIcon(int id, IconId icon);
    // 位图图标（非 SVG）：非空优先于矢量；传空清除
    bool setBitmapIcon(int id, const ImageRef& bitmap);
    // 元数据：分组 / 角色白名单 / 种类（都返回是否找到了这条命令）
    bool setCategory(int id, const std::string& category);
    bool setRoles(int id, std::vector<std::string> roles);
    bool setKind(int id, ActionKind kind);
    // 批量启停：整表，或按分组
    int setEnabledAll(bool on);
    int setEnabledForCategory(const std::string& category, bool on);

    // 当前角色：空 = 不做角色过滤。roles 为空的命令对所有角色可见。
    void setRole(const std::string& role);
    const std::string& role() const { return role_; }
    bool visibleForRole(const Action& cmd) const;

    const std::vector<Action>& commands() const { return items_; }
    std::vector<int> sortedCommandIds() const;
    std::vector<int> groupedCommandIds() const;
    bool setShortcut(int id, std::string shortcut);
    bool setGroup(ActionGroup group);
    void removeGroup(int id);
    bool canTrigger(int id) const;
    bool trigger(int id);
    // 三态复选框由部分选中转为全选时，明确给出目标状态。
    bool triggerChecked(int id, bool checked);
    Signal<int> triggered;
    Signal<> closing;
    Signal<> changed;

    // 嵌套批次只在最外层离开时发一次 changed。支持提前返回。
    class Update {
    public:
        explicit Update(CommandRegistry& registry) : owner_(registry), life_(registry.guard()) { ++owner_.depth_; }
        ~Update() { if (life_.alive()) owner_.endUpdate(); }
        Update(const Update&) = delete;
        Update& operator=(const Update&) = delete;
    private:
        CommandRegistry& owner_;
        Guard life_;
    };
    [[nodiscard]] Update batch() { return Update(*this); }
    void touch();

private:
    bool activate(int id, std::optional<bool> checked);
    void endUpdate();
    void uncheckPeers(int id);
    const ActionGroup* groupFor(int id) const;
    Connection languageConnection_;
    std::vector<Action> items_;
    std::string role_;
    std::vector<ActionGroup> groups_;
    int depth_ = 0;
    bool dirty_ = false;
};

} // namespace nui

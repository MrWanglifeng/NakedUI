#include "nakedui/core/language.h"
#include "nakedui/core/widget.h"
#include <charconv>
#include <memory>
#include <unordered_map>

namespace nui {
namespace {
struct Resource { const char* key; const char* zh; const char* en; };
constexpr Resource resources[] = {
    {"table.mergeSplit", "操作会拆散合并单元格", "The operation would split a merged cell"},
    {"chart.empty", "暂无数据", "No data"},
    {"chart.invalid", "数据必须为有限数值", "Values must be finite"},
    {"chart.pieInvalid", "饼图需要非负数值且总和大于零", "Pie values must be nonnegative with a positive sum"},
    {"chart.small", "图表空间不足", "Not enough space for this chart"},
    {"chart.more", "另有 {0} 项", "{0} more"},
    {"spinner.loading", "正在加载", "Loading"},
    {"wizard.back", "上一步", "Back"},
    {"wizard.next", "下一步", "Next"},
    {"wizard.finish", "完成", "Finish"},
    {"wizard.step", "第 {0} 步，共 {1} 步 · {2}", "Step {0} of {1} · {2}"},
    {"property.name", "属性", "Property"},
    {"property.value", "值", "Value"},
    {"property.missing", "找不到属性", "Property not found"},
    {"property.duplicate", "属性标识为空或重复", "Missing or duplicate property ID"},
    {"property.definition", "属性名称或分组路径无效", "Invalid property name or group path"},
    {"calendar.title", "{0}年{1}月", "{0}-{1}"},
    {"calendar.open", "打开日历", "Open calendar"},
    {"calendar.week0", "一", "Mon"},
    {"calendar.week1", "二", "Tue"},
    {"calendar.week2", "三", "Wed"},
    {"calendar.week3", "四", "Thu"},
    {"calendar.week4", "五", "Fri"},
    {"calendar.week5", "六", "Sat"},
    {"calendar.week6", "日", "Sun"},
    {"table.date", "请输入范围内的有效日期", "Enter a valid date in range"},
    {"table.datetime", "请输入有效的日期和时间", "Enter a valid date and time"},
    {"table.decimal", "请输入范围内的小数", "Enter a decimal number in range"},
    {"common.ok", "确定", "OK"},
    {"common.cancel", "取消", "Cancel"},
    {"common.close", "关闭", "Close"},
    {"common.apply", "应用", "Apply"},
    {"common.undo", "撤销", "Undo"},
    {"common.redo", "重做", "Redo"},
    {"common.other", "其他", "Other"},
    {"dialog.notice", "提示", "Notice"},
    {"dialog.gotIt", "知道了", "Got it"},
    {"table.column", "列 {0}", "Column {0}"},
    {"table.showAll", "显示全部列", "Show all columns"},
    {"table.reset", "重置列布局", "Reset column layout"},
    {"table.chooseValue", "请选择列表中的值", "Select a value from the list"},
    {"table.integer", "请输入范围内的整数", "Enter an integer in range"},
    {"table.noEditor", "无法创建编辑器", "Cannot create the editor"},
    {"table.invalid", "输入无效", "Invalid input"},
    {"table.readOnly", "单元格只读", "Read-only cell"},
    {"table.conflict", "单元格已由其他操作修改", "Another operation changed this cell"},
    {"table.rejected", "模型拒绝写入", "The model rejected this value"},
    {"filter.only", "仅筛选此项", "Only this"},
    {"filter.all", "全选", "Select all"},
    {"filter.none", "清空", "None"},
    {"filter.invert", "反选", "Invert"},
    {"filter.clear", "清除筛选", "Clear filter"},
    {"filter.search", "搜索值…", "Search values…"},
    {"filter.column", "搜索「{0}」的值…", "Search {0}…"},
    {"filter.empty", "这一列没有可选值", "No available values"},
    {"filter.noMatches", "没有匹配的值", "No matches"},
    {"filter.count", "已选 {0} / {1}", "{0} / {1} selected"},
    {"find.title", "查找和替换", "Find and replace"},
    {"find.text", "查找", "Find"},
    {"find.with", "替换为", "Replace with"},
    {"find.matchCase", "区分大小写", "Match case"},
    {"find.wholeCell", "全字匹配", "Entire cell"},
    {"find.previous", "查找上一个", "Find previous"},
    {"find.next", "查找下一个", "Find next"},
    {"find.replace", "替换", "Replace"},
    {"find.all", "全部替换", "Replace all"},
    {"find.missing", "未找到匹配项", "No matches"},
    {"find.changed", "已替换 {0} 个单元格", "Cells replaced: {0}"},
    {"ribbon.item", "项", "Item"},
    {"ribbon.group", "组", "Group"},
    {"ribbon.expand", "（单击展开该组）", " (click to expand)"},
    {"ribbon.expandAll", "展开全部", "Expand all"},
    {"ribbon.previous", "上一页", "Previous page"},
    {"ribbon.next", "下一页", "Next page"},
    {"ribbon.rename", "重命名此页", "Rename tab"},
    {"ribbon.hide", "隐藏此页", "Hide tab"},
    {"ribbon.restore", "恢复隐藏页", "Restore hidden tabs"},
    {"ribbon.customizeTab", "自定义此页…", "Customize tab…"},
    {"ribbon.search", "搜索命令", "Search commands"},
    {"ribbon.searchHint", "搜索命令…", "Search commands…"},
    {"ribbon.noMatch", "没有匹配的命令", "No matching commands"},
    {"ribbon.empty", "（先往命令注册表里加命令）", "(Register commands first)"},
    {"ribbon.unnamed", "（未命名命令）", "(Unnamed command)"},
    {"ribbon.clearQuick", "清空快速访问栏", "Clear Quick Access Toolbar"},
    {"ribbon.newGroup", "新组", "New group"},
    {"ribbon.newCommands", "新命令", "New commands"},
    {"ribbon.available", "可用命令", "Available commands"},
    {"ribbon.emptyLayout", "布局为空", "Empty layout"},
    {"ribbon.layout", "功能区布局", "Ribbon layout"},
    {"ribbon.addTab", "新建页", "Add tab"},
    {"ribbon.addGroup", "新建组", "Add group"},
    {"ribbon.up", "上移", "Move up"},
    {"ribbon.down", "下移", "Move down"},
    {"ribbon.remove", "移除", "Remove"},
    {"ribbon.restoreSelected", "恢复选中", "Reset selected"},
    {"ribbon.reset", "恢复全部默认", "Reset all"},
    {"ribbon.help", "左侧勾选命令，右侧可拖动页、组或项调整同级顺序。双击页或组可改名。", "Choose commands on the left. Drag to reorder or double-click to rename tabs and groups."},
    {"ribbon.label", "文字：{0}", "Label: {0}"},
    {"ribbon.spacer", "间隔 {0}", "Space {0}"},
    {"ribbon.index", "（第 {0} 项）", " (item {0})"},
    {"ribbon.small", "小", "Small"},
    {"ribbon.medium", "中", "Medium"},
    {"ribbon.large", "大", "Large"},
    {"ribbon.auto", "自动", "Auto"},
    {"ribbon.unregistered", "未登记的命令", "Unregistered commands"},
    {"ribbon.command", "命令 {0}", "Command {0}"},
    {"ribbon.hidden", "（隐藏）", "(Hidden)"},
    {"ribbon.newTab", "新页", "New tab"},
    {"ribbon.autoSize", "自动（空间够按大，不够退小）", "Auto (fit available space)"},
    {"ribbon.smallSize", "小（一行紧凑）", "Small (compact)"},
    {"ribbon.mediumSize", "中（图标左、字右）", "Medium (icon beside text)"},
    {"ribbon.largeSize", "大（图标上、字下）", "Large (icon above text)"},
    {"ribbon.customize", "自定义功能区", "Customize ribbon"},
    {"ribbon.instructions", "左侧勾选命令。右侧可拖动页、组或项调整同级顺序，双击页或组改名，点第二列改尺寸。点击「应用」后生效。", "Choose commands on the left. Drag to reorder. Double-click a tab or group to rename it. Use the second column to resize, then choose Apply."},
};

struct Dictionary {
    using Table = std::unordered_map<std::string, std::string>;
    std::unordered_map<std::string, Table> tables;
    std::string current = "zh_CN";
    Signal<> changed;
    Dictionary() {
        for (const auto& item : resources) {
            tables["zh_CN"].emplace(item.key, item.zh);
            tables["en_US"].emplace(item.key, item.en);
        }
    }
    const std::string* find(const std::string& locale, const std::string& key) const {
        const auto t = tables.find(locale);
        if (t == tables.end()) return nullptr;
        const auto value = t->second.find(key);
        return value == t->second.end() ? nullptr : &value->second;
    }
};

Dictionary& dictionary() {
    static Dictionary d;
    return d;
}
} // namespace

const std::string& language() { return dictionary().current; }
Signal<>& languageChanged() { return dictionary().changed; }

bool setLanguage(std::string locale) {
    auto& d = dictionary();
    if (!d.tables.count(locale)) return false;
    if (locale != d.current) {
        d.current = std::move(locale);
        d.changed.emit();
    }
    return true;
}

void addTranslation(std::string locale, std::string key, std::string value) {
    if (locale.empty() || key.empty()) return;
    auto& d = dictionary();
    const auto* old = d.find(locale, key);
    if (old && *old == value) return;
    const bool affected = locale == d.current || (locale == "zh_CN" && !d.find(d.current, key));
    d.tables[locale][std::move(key)] = std::move(value);
    if (affected) d.changed.emit();
}

std::string tr(std::string_view key, const std::vector<std::string>& args, std::string_view fallback) {
    const auto& d = dictionary();
    const std::string name(key);
    const auto* found = d.find(d.current, name);
    if (!found) found = d.find("zh_CN", name);
    const std::string_view pattern = found ? std::string_view(*found) : (fallback.empty() ? key : fallback);
    if (args.empty()) return std::string(pattern);
    std::string result;
    result.reserve(pattern.size());
    for (size_t i = 0; i < pattern.size();) {
        if (pattern[i] == '{') {
            const auto end = pattern.find('}', i + 1);
            if (end != std::string_view::npos) {
                size_t index = 0;
                const char* stop = pattern.data() + end;
                auto parsed = std::from_chars(pattern.data() + i + 1, stop, index);
                if (parsed.ec == std::errc{} && parsed.ptr == stop && index < args.size()) {
                    result += args[index];
                    i = end + 1;
                    continue;
                }
            }
        }
        result += pattern[i++];
    }
    return result;
}

void bindLanguage(Widget& owner, std::function<void()> refresh) {
    auto connection = std::make_shared<Connection>(languageChanged().scopedConnect(owner.guard(), refresh));
    owner.destroyed.connect([connection] { connection->disconnect(); });
    refresh();
}
} // namespace nui

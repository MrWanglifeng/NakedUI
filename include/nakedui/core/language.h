#pragma once
#include "nakedui/core/signal.h"
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace nui {
class Widget;

// 进程内 UI 线程调用。内置 zh_CN 和 en_US，可增加业务词条或其他语言。
const std::string& language();
bool setLanguage(std::string locale);
Signal<>& languageChanged();
void addTranslation(std::string locale, std::string key, std::string value);
// {0}、{1}... 只展开一次。回退顺序为当前语言、zh_CN、fallback、键名。
std::string tr(std::string_view key, const std::vector<std::string>& args = {}, std::string_view fallback = {});
// 先刷新一次，之后随语言更新。控件销毁时自动断开，不改变用户输入。
void bindLanguage(Widget& owner, std::function<void()> refresh);
} // namespace nui

// NakedUI - 字符串编码转换（对外统一 UTF-8）
#pragma once

#include <string>

namespace nui {

// UTF-8 -> 平台宽字符
std::wstring toWide(const std::string& utf8);
// 平台宽字符 -> UTF-8
std::string toUtf8(const std::wstring& wide);

} // namespace nui
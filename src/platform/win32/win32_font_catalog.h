// Windows 字体目录：族名 → 候选字体文件。
// 只读注册表的 Fonts 键，不扫目录（全量扫 500 多个字体要几百毫秒，UI 启动扛不住）。
// 这里输出的路径是 UTF-8，交给内核侧引擎去加载；中文文件名的路径不会在这里丢字。
#pragma once

#include <string>
#include <vector>

namespace nui {
namespace win32 {

std::vector<std::string> resolveFontFiles(const std::string& family);

} // namespace win32
} // namespace nui
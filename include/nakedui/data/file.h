// NakedUI - 文件与路径工具（内核层，只用标准库）
//
// 对齐 Qt 的 QFile / QDir / QStandardPaths 里最常用的那一小块：
// 读整个文件、原子写、目录列举、路径拼接、已知目录、修改时间。
//
// 为什么不叫 nui::fs：`namespace fs = std::filesystem;` 是宿主代码里最普通的写法，
// 本库再占一个 `fs`，只要同时 `using namespace nui;` 就会歧义（改名当天就撞了 dock_demo）。
// 这里用 nui::file::*，和 type_traits 那类"名词空间"一个口径。
//
// 边界说明：
//   - 路径一律 **UTF-8** 字符串（与全库字符串口径一致），内部转 std::filesystem::path；
//   - 不提供"打开句柄后边读边写"的流式接口：GUI 侧不需要，宿主真需要就自己上 <fstream>；
//   - 不做文件锁/共享模式控制（那是平台 API 的活，PDF 那类"独占探测"必须走平台层）。
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace nui::file {

// 整文件读。失败返回空串并把 ok 置 false（不抛异常）。
std::string readAll(const std::string& path, bool* ok = nullptr);

// 直接覆盖写（先截断）。父目录不存在时自动创建。
bool writeAll(const std::string& path, const void* data, std::size_t size);
bool writeAll(const std::string& path, const std::string& text);

// 原子写：先写 <path>.tmp，再替换目标。中途崩溃时目标要么是旧内容、要么是新内容。
// Windows 上"替换"不是真原子的（拿不到 rename 的原子语义），但已足以挡住"写一半断电"。
bool writeAllAtomic(const std::string& path, const void* data, std::size_t size);
bool writeAllAtomic(const std::string& path, const std::string& text);

bool exists(const std::string& path);
bool isFile(const std::string& path);
bool isDirectory(const std::string& path);
bool removeFile(const std::string& path);
bool makeDirs(const std::string& path);

// 修改时间（Unix 毫秒，UTC）。取不到返回 0。
std::uint64_t modifiedTimeMs(const std::string& path);
// 字节数。取不到返回 0。
std::uint64_t fileSize(const std::string& path);

// 列目录（不递归）。ext 为空表示不过滤；否则按后缀比较（".pdf" / "pdf" 都认，忽略大小写）。
std::vector<std::string> listDir(const std::string& path, const std::string& ext = {});

// 已知目录。id 取："LocalAppData" / "RoamingAppData" / "Documents" / "Desktop" /
// "Downloads" / "Pictures" / "Music" / "Videos" / "OneDrive" / "Temp" / "Home" / "Current"。取不到返回空串。
std::string knownFolder(const std::string& id);

// 路径拼装/拆解（'/' 与 '\\' 都认，输出分隔符按平台）
std::string join(const std::string& a, const std::string& b);
std::string parentDir(const std::string& path);
std::string fileName(const std::string& path);    // 含后缀
std::string fileTitle(const std::string& path);   // 不含后缀
std::string extension(const std::string& path);   // 含点，小写
std::string absolute(const std::string& path);

} // namespace nui::file

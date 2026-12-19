#include "nakedui/data/file.h"
#include "platform/file_dialog_platform.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace nui::file {

namespace {

std::filesystem::path toPath(const std::string& utf8) {
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

std::string fromPath(const std::filesystem::path& p) {
    const std::u8string u8 = p.u8string();
    return std::string(u8.begin(), u8.end());
}

// 环境变量（一律返回 UTF-8，与 file.h 的口径一致）
//
// Windows 上窄 getenv 返回的是当前 ANSI 代码页字节（简中 CP936），中文用户名
// （C:\Users\王利峰\...）会喂出非法 UTF-8，toPath 的 std::u8string 校验当场抛
// "Illegal byte sequence"。宽字符版本按 UTF-16 取，再交给 filesystem 转 UTF-8。
// 与 text/directory_font_catalog.cpp 的 envDir 同一套写法。
std::string env(const char* name) {
#if defined(_WIN32)
    const std::wstring wname(name, name + std::strlen(name)); // 变量名都是 ASCII
    const wchar_t* w = _wgetenv(wname.c_str());
    if (w == nullptr || *w == L'\0') return std::string();
    const std::u8string u8 = std::filesystem::path(std::wstring(w)).u8string();
    return std::string(u8.begin(), u8.end());
#else
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string();
#endif
}

std::string lower(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

// 分隔符只看编译目标，不需要任何平台头文件
constexpr char separator() {
#ifdef _WIN32
    return '\\';
#else
    return '/';
#endif
}

} // namespace

std::string readAll(const std::string& path, bool* ok) {
    if (ok) *ok = false;
    std::ifstream in(toPath(path), std::ios::binary);
    if (!in) return {};
    std::string out;
    in.seekg(0, std::ios::end);
    const std::streamoff size = in.tellg();
    if (size > 0) out.resize(static_cast<std::size_t>(size));
    in.seekg(0, std::ios::beg);
    if (!out.empty() && !in.read(out.data(), static_cast<std::streamsize>(out.size()))) return {};
    if (ok) *ok = true;
    return out;
}

bool writeAll(const std::string& path, const void* data, std::size_t size) {
    const std::filesystem::path p = toPath(path);
    std::error_code ec;
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    if (size > 0 && data) out.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
    out.flush();
    return static_cast<bool>(out);
}

bool writeAll(const std::string& path, const std::string& text) {
    return writeAll(path, text.data(), text.size());
}

bool writeAllAtomic(const std::string& path, const void* data, std::size_t size) {
    const std::string tmp = path + ".tmp";
    if (!writeAll(tmp, data, size)) return false;

    std::error_code ec;
    // std::filesystem::rename 在目标已存在时于 Windows 会失败：先摘旧的再改名。
    // 顺序上"先删后改"有一个极短窗口目标不存在，但内容完整，比写一半强。
    if (std::filesystem::exists(toPath(path), ec)) std::filesystem::remove(toPath(path), ec);
    std::filesystem::rename(toPath(tmp), toPath(path), ec);
    if (ec) {
        std::filesystem::remove(toPath(tmp), ec);
        return false;
    }
    return true;
}

bool writeAllAtomic(const std::string& path, const std::string& text) {
    return writeAllAtomic(path, text.data(), text.size());
}

bool exists(const std::string& path) {
    std::error_code ec;
    return std::filesystem::exists(toPath(path), ec);
}

bool isFile(const std::string& path) {
    std::error_code ec;
    return std::filesystem::is_regular_file(toPath(path), ec);
}

bool isDirectory(const std::string& path) {
    std::error_code ec;
    return std::filesystem::is_directory(toPath(path), ec);
}

bool removeFile(const std::string& path) {
    std::error_code ec;
    return std::filesystem::remove(toPath(path), ec);
}

bool makeDirs(const std::string& path) {
    std::error_code ec;
    std::filesystem::create_directories(toPath(path), ec);
    return !ec;
}

std::uint64_t modifiedTimeMs(const std::string& path) {
    std::error_code ec;
    const auto t = std::filesystem::last_write_time(toPath(path), ec);
    if (ec) return 0;

    // file_clock 的纪元是**实现自定义**的（MSVC 用 1601、libc++ 用 1970，单位也不一样），
    // 硬编码 11644473600 这个偏移只要换一个标准库就全错（实测同一份代码在两个 TU 里
    // 算出 13441696422 和 -4640441104）。这里改成运行时对一次：同一份 STL 里 file_clock::now()
    // 与 system_clock::now() 的差就是纪元偏移，之后所有时间戳都用它换算。
    static const long long epochOffsetSecs = [] {
        const auto fileNow = std::chrono::duration_cast<std::chrono::seconds>(
                                 std::filesystem::file_time_type::clock::now().time_since_epoch())
                                 .count();
        const auto sysNow =
            std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
                .count();
        return fileNow - sysNow;
    }();

    const auto secs =
        std::chrono::duration_cast<std::chrono::seconds>(t.time_since_epoch()).count() - epochOffsetSecs;
    if (secs <= 0) return 0;
    return static_cast<std::uint64_t>(secs) * 1000ull;
}

std::uint64_t fileSize(const std::string& path) {
    std::error_code ec;
    const auto n = std::filesystem::file_size(toPath(path), ec);
    return ec ? 0 : static_cast<std::uint64_t>(n);
}

std::vector<std::string> listDir(const std::string& path, const std::string& ext) {
    std::vector<std::string> out;
    std::error_code ec;
    const std::string want =
        ext.empty() ? std::string() : ("." + (ext.front() == '.' ? ext.substr(1) : ext));
    for (const auto& entry : std::filesystem::directory_iterator(toPath(path), ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec)) continue;
        const std::string name = fromPath(entry.path());
        if (!want.empty() && lower(extension(name)) != lower(want)) continue;
        out.push_back(name);
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::string knownFolder(const std::string& id) {
    if (id == "LocalAppData") return env("LOCALAPPDATA");
    if (id == "RoamingAppData") return env("APPDATA");
    if (id == "Temp") return env("TEMP");
    if (id == "Home") return env("USERPROFILE");
    if (auto path = detail::systemFolder(id); !path.empty()) return path;
    if (id == "Documents") {
        const std::string home = env("USERPROFILE");
        return home.empty() ? std::string() : join(home, "Documents");
    }
    if (id == "Desktop") {
        const std::string home = env("USERPROFILE");
        return home.empty() ? std::string() : join(home, "Desktop");
    }
    if (id == "Current") {
        std::error_code ec;
        const auto p = std::filesystem::current_path(ec);
        return ec ? std::string() : fromPath(p);
    }
    return {};
}

std::string join(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    const char sep = separator();
    const char last = a.back();
    if (last == '/' || last == '\\') return a + b;
    return a + sep + b;
}

std::string parentDir(const std::string& path) {
    return fromPath(toPath(path).parent_path());
}

std::string fileName(const std::string& path) {
    return fromPath(toPath(path).filename());
}

std::string fileTitle(const std::string& path) {
    return fromPath(toPath(path).stem());
}

std::string extension(const std::string& path) {
    return lower(fromPath(toPath(path).extension()));
}

std::string absolute(const std::string& path) {
    std::error_code ec;
    const auto p = std::filesystem::absolute(toPath(path), ec);
    return ec ? path : fromPath(p);
}

} // namespace nui::file

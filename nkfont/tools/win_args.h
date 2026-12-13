// Windows 控制台参数是 ANSI（GBK），中文/阿拉伯文直接当 UTF-8 解会乱码。
// 这里从宽字符命令行取回参数再转 UTF-8，供命令行工具共用。
#pragma once

#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace cli {

inline std::string toUtf8(const wchar_t* w) {
#ifdef _WIN32
    if (w == nullptr) return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 0) return std::string();
    std::string out(static_cast<std::size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out.data(), n, nullptr, nullptr);
    return out;
#else
    (void)w;
    return std::string();
#endif
}

// 把 argv 转成 UTF-8；失败时原样返回
inline std::vector<std::string> utf8Args(int& argc, char**& argv) {
    std::vector<std::string> out;
#ifdef _WIN32
    int wargc = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    if (wargv == nullptr) return out;
    for (int i = 0; i < wargc; ++i) out.push_back(toUtf8(wargv[i]));
    LocalFree(wargv);
#endif
    if (!out.empty()) return out;
    for (int i = 0; i < argc; ++i) out.push_back(argv[i] ? argv[i] : "");
    return out;
}

} // namespace cli

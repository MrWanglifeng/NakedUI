#include "nakedui/data/string.h"

#if defined(_WIN32)
#include <windows.h>
#endif

namespace nui {

#if defined(_WIN32)

std::wstring toWide(const std::string& utf8) {
    if (utf8.empty()) return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (n <= 0) return std::wstring();
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
    return out;
}

std::string toUtf8(const std::wstring& wide) {
    if (wide.empty()) return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr,
                                      nullptr);
    if (n <= 0) return std::string();
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), n, nullptr, nullptr);
    return out;
}

#else
// 非 Windows 平台的占位实现：按单字节处理，后续按平台补齐
std::wstring toWide(const std::string& utf8) { return std::wstring(utf8.begin(), utf8.end()); }
std::string toUtf8(const std::wstring& wide) { return std::string(wide.begin(), wide.end()); }
#endif

} // namespace nui
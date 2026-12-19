#include "win32_font_catalog.h"

#include "text/directory_font_catalog.h"

#include <windows.h>

#include <algorithm>
#include <cwctype>
#include <map>

namespace nui {
namespace win32 {

namespace {

std::wstring toWide(const std::string& s) {
    if (s.empty()) return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return std::wstring();
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), &w[0], n);
    return w;
}

std::string toUtf8(const std::wstring& s) {
    if (s.empty()) return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return std::string();
    std::string o(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), &o[0], n, nullptr, nullptr);
    return o;
}

std::wstring lower(std::wstring s) {
    for (wchar_t& c : s) c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

using FamilyNames = std::map<std::wstring, std::wstring>;

int CALLBACK collectFamily(const LOGFONTW* font, const TEXTMETRICW*, DWORD type, LPARAM user) {
    if ((type & TRUETYPE_FONTTYPE) != 0 && font->lfFaceName[0] != L'@') {
        auto& families = *reinterpret_cast<FamilyNames*>(user);
        families.try_emplace(lower(font->lfFaceName), font->lfFaceName);
    }
    return 1;
}

// 注册表里的名字形如：
//   "Microsoft YaHei & Microsoft YaHei UI (TrueType)"
//   "Arial Bold Italic (TrueType)"
//   "方正粗黑宋简体 (TrueType)"
// 去掉后缀，再按 " & " 拆成多个族名别名。
std::vector<std::wstring> displayNameAliases(const std::wstring& displayName) {
    std::wstring name = displayName;
    const wchar_t* suffixes[] = {L" (TrueType)", L" (OpenType)", L" (PostScript)", L" (All Res)"};
    for (const wchar_t* suf : suffixes) {
        const size_t len = wcslen(suf);
        if (name.size() >= len && lower(name.substr(name.size() - len)) == suf) {
            name.resize(name.size() - len);
            break;
        }
    }

    std::vector<std::wstring> out;
    size_t start = 0;
    for (;;) {
        const size_t pos = name.find(L" & ", start);
        std::wstring part = (pos == std::wstring::npos) ? name.substr(start) : name.substr(start, pos - start);
        while (!part.empty() && part.front() == L' ') part.erase(part.begin());
        while (!part.empty() && part.back() == L' ') part.pop_back();
        if (!part.empty()) out.push_back(part);
        if (pos == std::wstring::npos) break;
        start = pos + 3;
    }
    return out;
}

std::wstring fontsDir() {
    wchar_t winDir[MAX_PATH] = {0};
    const UINT n = GetWindowsDirectoryW(winDir, MAX_PATH);
    std::wstring dir = (n > 0) ? std::wstring(winDir, n) : std::wstring(L"C:\\Windows");
    return dir + L"\\Fonts\\";
}

std::wstring userFontsDir() {
    wchar_t buf[MAX_PATH] = {0};
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    if (n == 0) return std::wstring();
    return std::wstring(buf, n) + L"\\Microsoft\\Windows\\Fonts\\";
}

void collectFromKey(HKEY root, const wchar_t* subKey, const std::wstring& match, std::vector<std::wstring>& exact,
                    std::vector<std::wstring>& loose) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subKey, 0, KEY_READ, &key) != ERROR_SUCCESS) return;

    const std::wstring target = lower(match);
    const std::wstring prefix = target + L" ";

    for (DWORD i = 0;; ++i) {
        wchar_t valueName[512] = {0};
        DWORD nameLen = 512;
        BYTE data[1024] = {0};
        DWORD dataLen = sizeof(data);
        DWORD type = 0;
        const LONG r = RegEnumValueW(key, i, valueName, &nameLen, nullptr, &type, data, &dataLen);
        if (r == ERROR_NO_MORE_ITEMS) break;
        if (r != ERROR_SUCCESS) continue;
        if (type != REG_SZ && type != REG_EXPAND_SZ) continue;

        // 值 = 文件名（有时是相对 C:\Windows\Fonts 的文件名，有时是绝对路径）
        std::wstring file(reinterpret_cast<const wchar_t*>(data), dataLen / sizeof(wchar_t));
        while (!file.empty() && file.back() == L'\0') file.pop_back();
        if (file.empty()) continue;

        std::wstring full = file;
        const bool absolute = file.size() > 2 && file[1] == L':';
        if (!absolute) {
            const std::wstring fonts = fontsDir();
            if (!fonts.empty() && GetFileAttributesW((fonts + file).c_str()) != INVALID_FILE_ATTRIBUTES) {
                full = fonts + file;
            } else {
                const std::wstring userDir = userFontsDir();
                if (!userDir.empty() && GetFileAttributesW((userDir + file).c_str()) != INVALID_FILE_ATTRIBUTES) {
                    full = userDir + file;
                } else {
                    full = fonts + file;
                }
            }
        }

        for (const std::wstring& alias : displayNameAliases(valueName)) {
            const std::wstring a = lower(alias);
            if (a == target) {
                exact.push_back(full);  // 名字完全一致的排前面，优先只加载一个文件
                break;
            }
            // "Arial Bold" / "Arial Black" 这类同族不同字重：engine 会加载后按真实的 bold/italic 再挑
            if (a.size() > prefix.size() && a.compare(0, prefix.size(), prefix) == 0) {
                loose.push_back(full);
                break;
            }
        }
    }
    RegCloseKey(key);
}

} // namespace

std::vector<std::string> resolveFontFiles(const std::string& family) {
    std::vector<std::string> out;
    if (family.empty()) return out;

    const std::wstring fam = toWide(family);
    std::vector<std::wstring> exact;
    std::vector<std::wstring> loose;
    const wchar_t* kFontsKey = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Fonts";

    for (HKEY root : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER}) {
        collectFromKey(root, kFontsKey, fam, exact, loose);
    }

    std::vector<std::wstring> all;
    all.insert(all.end(), exact.begin(), exact.end());
    all.insert(all.end(), loose.begin(), loose.end());

    for (const std::wstring& p : all) {
        const std::string u = toUtf8(p);
        if (std::find(out.begin(), out.end(), u) == out.end()) out.push_back(u);
    }

    // 注册表只登记了英文名（"Microsoft YaHei & Microsoft YaHei UI"），
    // 用户拿中文族名（"微软雅黑"）来查就什么都查不到。这时走一次目录 + name 表索引：
    // 只在注册表完全没命中时发生，代价是一次性扫描，不会拖慢常见路径。
    if (out.empty()) out = directoryResolveFontFiles(family);
    return out;
}

} // namespace win32

std::vector<std::string> installedFontFamilies() {
    win32::FamilyNames families;
    const HDC dc = GetDC(nullptr);
    if (!dc) return {};
    LOGFONTW request{};
    request.lfCharSet = DEFAULT_CHARSET;
    EnumFontFamiliesExW(dc, &request, win32::collectFamily, reinterpret_cast<LPARAM>(&families), 0);
    ReleaseDC(nullptr, dc);
    std::vector<std::string> result;
    result.reserve(families.size());
    for (const auto& entry : families) result.push_back(win32::toUtf8(entry.second));
    return result;
}

} // namespace nui

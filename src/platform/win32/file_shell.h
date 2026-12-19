#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <memory>
#include <string>
#include <vector>

namespace nui::shell {

// CF_HDROP: caller owns the block until SetClipboardData succeeds.
HGLOBAL makeFileDrop(const std::vector<std::string>& paths);
std::vector<std::string> readFileDrop(HDROP drop);

inline std::wstring wide(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()), nullptr, 0);
    std::wstring out(n, L'\0');
    if (n) MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()), out.data(), n);
    return out;
}

inline std::string utf8(const std::wstring& s) {
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0, nullptr, nullptr);
    std::string out(n, '\0');
    if (n) WideCharToMultiByte(CP_UTF8, 0, s.data(), int(s.size()), out.data(), n, nullptr, nullptr);
    return out;
}

struct Apartment {
    HRESULT status = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    ~Apartment() {
        if (SUCCEEDED(status)) CoUninitialize();
    }
    Apartment() = default;
    Apartment(const Apartment&) = delete;
    Apartment& operator=(const Apartment&) = delete;
};

struct Release {
    void operator()(IUnknown* p) const { p->Release(); }
};
template <class T> using Com = std::unique_ptr<T, Release>;

inline std::string displayName(IShellItem* item, SIGDN form) {
    PWSTR name = nullptr;
    if (!item || FAILED(item->GetDisplayName(form, &name))) return {};
    auto result = utf8(name);
    CoTaskMemFree(name);
    return result;
}

inline Com<IShellItem> fromPath(const std::string& path) {
    auto text = wide(path);
    for (auto& c : text)
        if (c == L'/') c = L'\\';
    IShellItem* item = nullptr;
    SHCreateItemFromParsingName(text.c_str(), nullptr, IID_PPV_ARGS(&item));
    return Com<IShellItem>(item);
}

} // namespace nui::shell

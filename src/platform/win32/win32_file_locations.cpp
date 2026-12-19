#include "platform/file_dialog_platform.h"
#include "file_shell.h"

#include <algorithm>
#include <filesystem>
#include <winnetwk.h>

namespace nui::detail {
DriveSpace driveSpace(const std::string& root) {
    auto path = shell::wide(root);
    DWORD previous = 0;
    const BOOL changed = SetThreadErrorMode(SEM_FAILCRITICALERRORS, &previous);
    ULARGE_INTEGER available{}, total{};
    const BOOL ok = GetDiskFreeSpaceExW(path.c_str(), &available, &total, nullptr);
    if (changed) SetThreadErrorMode(previous, nullptr);
    if (!ok) return {};
    return {total.QuadPart, std::min(available.QuadPart, total.QuadPart)};
}

using namespace shell;

std::string systemFolder(const std::string& id) {
    static const struct {
        const char* name;
        const KNOWNFOLDERID* key;
    } folders[] = {{"Desktop", &FOLDERID_Desktop},     {"Documents", &FOLDERID_Documents},
                   {"Downloads", &FOLDERID_Downloads}, {"Pictures", &FOLDERID_Pictures},
                   {"Music", &FOLDERID_Music},         {"Videos", &FOLDERID_Videos},
                   {"OneDrive", &FOLDERID_OneDrive}};
    for (auto& folder : folders) {
        if (id != folder.name) continue;
        PWSTR path = nullptr;
        if (FAILED(SHGetKnownFolderPath(*folder.key, KF_FLAG_DONT_VERIFY, nullptr, &path))) return {};
        auto result = utf8(path);
        CoTaskMemFree(path);
        return result;
    }
    return {};
}

static void append(std::vector<FileLocation>& out, std::string label, const std::string& path) {
    if (path.empty() || label.empty()) return;
    for (const auto& entry : out)
        if (!_wcsicmp(wide(path).c_str(), wide(entry.path).c_str())) return;
    out.push_back({std::move(label), path});
}

// Ask the Shell for the canonical verb instead of depending on localized menu labels.
// Frequent folders also occur under Quick Access but have no unpin command.
static bool pinned(IShellItem* item) {
    IContextMenu* raw = nullptr;
    if (FAILED(item->BindToHandler(nullptr, BHID_SFUIObject, IID_PPV_ARGS(&raw)))) return false;
    Com<IContextMenu> menu(raw);
    HMENU popup = CreatePopupMenu();
    if (!popup) return false;
    HRESULT hr = menu->QueryContextMenu(popup, 0, 1, 0x7fff, CMF_NORMAL);
    bool found = false;
    for (UINT i = 0; SUCCEEDED(hr) && i < HRESULT_CODE(hr); ++i) {
        wchar_t verb[128]{};
        if (SUCCEEDED(menu->GetCommandString(i, GCS_VERBW, nullptr, reinterpret_cast<char*>(verb), 128)) &&
            !_wcsicmp(verb, L"unpinfromhome")) {
            found = true;
            break;
        }
    }
    DestroyMenu(popup);
    return found;
}

std::vector<FileLocation> fileLocations() {
    Apartment com;
    std::vector<FileLocation> result;
    for (auto [id, label] : {std::pair{"Desktop", "桌面"},
                             {"Downloads", "下载"},
                             {"Documents", "文档"},
                             {"Pictures", "图片"},
                             {"Music", "音乐"},
                             {"Videos", "视频"}})
        append(result, label, systemFolder(id));
    for (auto name : {L"OneDrive", L"OneDriveConsumer", L"OneDriveCommercial"}) {
        wchar_t folder[32768]{};
        DWORD n = GetEnvironmentVariableW(name, folder, 32768);
        if (n && n < 32768) append(result, utf8(std::filesystem::path(folder).filename().wstring()), utf8(folder));
    }
    auto cloud = systemFolder("OneDrive");
    if (!cloud.empty() && GetFileAttributesW(wide(cloud).c_str()) != INVALID_FILE_ATTRIBUTES)
        append(result, "OneDrive", cloud);
    if (FAILED(com.status)) return result;
    auto home = fromPath("::{679f85cb-0220-4080-b29b-5540cc05aab6}");
    IEnumShellItems* items = nullptr;
    if (!home || FAILED(home->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&items)))) return result;
    Com<IEnumShellItems> enumerator(items);
    IShellItem* raw = nullptr;
    while (enumerator->Next(1, &raw, nullptr) == S_OK) {
        Com<IShellItem> item(raw);
        SFGAOF flags{};
        if (item->GetAttributes(SFGAO_FOLDER | SFGAO_FILESYSTEM, &flags) != S_OK) continue;
        const auto path = displayName(raw, SIGDN_FILESYSPATH);
        if (std::ranges::any_of(result, [&](const auto& e) { return e.path == path; })) continue;
        if (pinned(raw)) append(result, displayName(raw, SIGDN_NORMALDISPLAY), path);
    }
    return result;
}

std::vector<FileLocation> networkLocations(const std::string& server) {
    std::vector<FileLocation> out;
    if (server.empty()) {
        Apartment com;
        if (FAILED(com.status)) return out;
        auto network = fromPath("::{F02C1A0D-BE21-4350-88B0-7367FC96EF3C}");
        IEnumShellItems* items = nullptr;
        if (!network || FAILED(network->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&items)))) return out;
        Com<IEnumShellItems> enumerator(items);
        IShellItem* raw = nullptr;
        while (enumerator->Next(1, &raw, nullptr) == S_OK) {
            Com<IShellItem> item(raw);
            auto path = displayName(raw, SIGDN_DESKTOPABSOLUTEPARSING);
            if (path.starts_with("\\\\")) append(out, displayName(raw, SIGDN_NORMALDISPLAY), path);
        }
        return out;
    }
    auto name = wide(server);
    NETRESOURCEW host{};
    host.dwType = RESOURCETYPE_DISK;
    host.dwDisplayType = RESOURCEDISPLAYTYPE_SERVER;
    host.dwUsage = RESOURCEUSAGE_CONTAINER;
    host.lpRemoteName = name.data();
    HANDLE handle = nullptr;
    if (WNetOpenEnumW(RESOURCE_GLOBALNET, RESOURCETYPE_DISK, 0, &host, &handle) != NO_ERROR) return out;
    std::vector<BYTE> storage(65536);
    for (;;) {
        DWORD count = DWORD(-1), bytes = DWORD(storage.size());
        DWORD error = WNetEnumResourceW(handle, &count, storage.data(), &bytes);
        if (error == ERROR_MORE_DATA && bytes > storage.size()) {
            storage.resize(bytes);
            continue;
        }
        if (error != NO_ERROR || !count) break;
        auto* entries = reinterpret_cast<NETRESOURCEW*>(storage.data());
        for (DWORD i = 0; i < count; ++i) {
            if (!entries[i].lpRemoteName) continue;
            auto path = utf8(entries[i].lpRemoteName);
            append(out, path.substr(path.find_last_of('\\') + 1), path);
        }
    }
    WNetCloseEnum(handle);
    return out;
}

} // namespace nui::detail

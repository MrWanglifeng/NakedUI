#include "platform/file_dialog_platform.h"
#include "file_shell.h"
#include <shellapi.h>

namespace nui::shell {
HGLOBAL makeFileDrop(const std::vector<std::string>& paths) {
    if (paths.empty()) return nullptr;
    std::wstring names;
    for (const auto& path : paths) {
        auto name = shell::wide(path);
        if (name.empty()) return nullptr;
        for (auto& c : name)
            if (c == L'/') c = L'\\';
        names += name;
        names += L'\0';
    }
    const auto bytes = (names.size() + 1) * sizeof(wchar_t);
    HGLOBAL block = GlobalAlloc(GHND, sizeof(DROPFILES) + bytes);
    auto* drop = static_cast<DROPFILES*>(GlobalLock(block));
    if (!drop) {
        if (block) GlobalFree(block);
        return nullptr;
    }
    drop->pFiles = sizeof(DROPFILES);
    drop->fWide = TRUE;
    memcpy(drop + 1, names.c_str(), bytes);
    GlobalUnlock(block);
    return block;
}

std::vector<std::string> readFileDrop(HDROP drop) {
    std::vector<std::string> paths;
    if (!drop) return paths;
    const UINT count = DragQueryFileW(drop, 0xffffffff, nullptr, 0);
    for (UINT i = 0; i < count; ++i) {
        const UINT len = DragQueryFileW(drop, i, nullptr, 0);
        std::wstring file(len + 1, 0);
        if (len && DragQueryFileW(drop, i, file.data(), len + 1)) {
            file.resize(len);
            paths.push_back(shell::utf8(file));
        }
    }
    return paths;
}
} // namespace nui::shell

namespace nui::detail {
namespace {
struct ClipboardLock {
    bool opened;
    explicit ClipboardLock(void* owner) : opened(OpenClipboard(static_cast<HWND>(owner)) != FALSE) {}
    ~ClipboardLock() {
        if (opened) CloseClipboard();
    }
};
UINT effectFormat() {
    return RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT);
}
} // namespace

bool putFileClipboard(void* handle, const FileClipboard& files, bool onlyIfEmpty) {
    if (!handle) return false;
    auto block = shell::makeFileDrop(files.paths);
    if (!block) return false;
    HGLOBAL action = GlobalAlloc(GHND, sizeof(DWORD));
    auto* effect = static_cast<DWORD*>(GlobalLock(action));
    if (effect) {
        *effect = files.cut ? DROPEFFECT_MOVE : DROPEFFECT_COPY;
        GlobalUnlock(action);
    }
    ClipboardLock clip(handle);
    if (clip.opened && effect &&
        (!onlyIfEmpty || (CountClipboardFormats() == 0 && GetClipboardOwner() == nullptr)) && EmptyClipboard() &&
        SetClipboardData(CF_HDROP, block)) {
        if (SetClipboardData(effectFormat(), action)) return true;
        EmptyClipboard();
    } else if (block)
        GlobalFree(block);
    if (action) GlobalFree(action);
    return false;
}

FileClipboard readFileClipboard(void* handle) {
    FileClipboard out;
    ClipboardLock clip(handle);
    if (!clip.opened) return out;
    auto drop = static_cast<HDROP>(GetClipboardData(CF_HDROP));
    out.paths = shell::readFileDrop(drop);
    if (out.paths.empty()) return out;
    auto data = GetClipboardData(effectFormat());
    if (data && GlobalSize(data) >= sizeof(DWORD)) {
        if (auto* effect = static_cast<DWORD*>(GlobalLock(data))) {
            out.cut = (*effect & DROPEFFECT_MOVE) && !(*effect & DROPEFFECT_COPY);
            GlobalUnlock(data);
        }
    }
    out.sequence = GetClipboardSequenceNumber();
    return out;
}

// Use the Shell for directory transfers, including moves across volumes. The
// caller handles conflicts. Never merge or replace a directory on a late collision.
bool transferFolder(const std::string& source, const std::string& directory, const std::string& name, bool move) {
    shell::Apartment apartment;
    if (FAILED(apartment.status)) return false;
    auto from = shell::fromPath(source), to = shell::fromPath(directory);
    if (!from || !to) return false;
    IFileOperation* raw = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&raw))))
        return false;
    shell::Com<IFileOperation> operation(raw);
    if (FAILED(operation->SetOperationFlags(FOF_SILENT | FOF_NOERRORUI | FOF_NOCONFIRMMKDIR |
                                            FOF_RENAMEONCOLLISION | FOFX_EARLYFAILURE)))
        return false;
    const auto leaf = shell::wide(name);
    HRESULT hr = move ? operation->MoveItem(from.get(), to.get(), leaf.c_str(), nullptr)
                      : operation->CopyItem(from.get(), to.get(), leaf.c_str(), nullptr);
    BOOL aborted = TRUE;
    return SUCCEEDED(hr) && SUCCEEDED(operation->PerformOperations()) &&
           SUCCEEDED(operation->GetAnyOperationsAborted(&aborted)) && !aborted;
}

void finishFileMove(void* handle, unsigned long sequence) {
    ClipboardLock clip(handle);
    if (clip.opened && sequence && sequence == GetClipboardSequenceNumber()) EmptyClipboard();
}

} // namespace nui::detail

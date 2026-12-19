#include "platform/file_dialog_platform.h"
#include "file_shell.h"

namespace nui::detail {

int fileDoubleClickIntervalMs() { return static_cast<int>(GetDoubleClickTime()); }

std::vector<std::string> systemFileDialog(void* owner, const FileDialogOptions& options) {
    using namespace shell;
    Apartment com;
    if (FAILED(com.status)) return {};
    const bool save = options.mode == FileDialogMode::SaveFile;
    const bool folders = options.mode == FileDialogMode::SelectDirectory;
    const bool multi = options.mode == FileDialogMode::OpenFiles;
    IFileDialog* raw = nullptr;
    if (FAILED(CoCreateInstance(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&raw))))
        return {};
    Com<IFileDialog> dlg(raw);
    FILEOPENDIALOGOPTIONS flags{};
    if (FAILED(dlg->GetOptions(&flags))) return {};
    flags |= FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | FOS_PATHMUSTEXIST;
    if (folders)
        flags |= FOS_PICKFOLDERS;
    else if (!save)
        flags |= FOS_FILEMUSTEXIST;
    if (multi) flags |= FOS_ALLOWMULTISELECT;
    if (save) flags |= FOS_OVERWRITEPROMPT;
    if (FAILED(dlg->SetOptions(flags))) return {};
    if (!options.title.empty()) dlg->SetTitle(wide(options.title).c_str());
    if (!options.directory.empty()) {
        if (auto dir = fromPath(options.directory)) dlg->SetFolder(dir.get());
    }
    if (!options.suggestedName.empty()) dlg->SetFileName(wide(options.suggestedName).c_str());

    // Windows holds pointers into both strings until SetFileTypes has copied the array.
    std::vector<std::pair<std::wstring, std::wstring>> labels;
    std::vector<COMDLG_FILTERSPEC> specs;
    if (!folders && !options.filters.empty()) {
        for (const auto& filter : options.filters) {
            std::wstring pattern;
            for (const auto& ext : filter.extensions) {
                if (!pattern.empty()) pattern += L';';
                if (ext == "*" || ext.empty())
                    pattern += L"*.*";
                else if (ext.starts_with("*"))
                    pattern += wide(ext);
                else
                    pattern += (ext.starts_with(".") ? L"*" : L"*.") + wide(ext);
            }
            labels.emplace_back(wide(filter.label), pattern.empty() ? L"*.*" : pattern);
        }
        for (const auto& [label, pattern] : labels) specs.push_back({label.c_str(), pattern.c_str()});
        if (FAILED(dlg->SetFileTypes(UINT(specs.size()), specs.data()))) return {};
        if (save) dlg->SetDefaultExtension(L"");
    }
    if (FAILED(dlg->Show(static_cast<HWND>(owner)))) return {};
    if (!multi) {
        IShellItem* picked = nullptr;
        if (FAILED(dlg->GetResult(&picked))) return {};
        auto path = displayName(Com<IShellItem>(picked).get(), SIGDN_FILESYSPATH);

        if (path.empty()) return {};
        return {path};
    }

    IFileOpenDialog* open = nullptr;
    if (FAILED(dlg->QueryInterface(IID_PPV_ARGS(&open)))) return {};
    Com<IFileOpenDialog> multiDlg(open);
    IShellItemArray* items = nullptr;
    if (FAILED(multiDlg->GetResults(&items))) return {};
    Com<IShellItemArray> array(items);
    DWORD count = 0;
    if (FAILED(array->GetCount(&count))) return {};
    std::vector<std::string> paths;
    for (DWORD i = 0; i < count; ++i) {
        IShellItem* picked = nullptr;
        if (FAILED(array->GetItemAt(i, &picked))) return {};
        auto path = displayName(Com<IShellItem>(picked).get(), SIGDN_FILESYSPATH);

        if (path.empty()) return {};
        paths.push_back(std::move(path));
    }
    return paths;
}

} // namespace nui::detail

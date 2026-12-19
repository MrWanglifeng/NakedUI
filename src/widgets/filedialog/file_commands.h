#pragma once
#include "nakedui/core/widget.h"
#include "platform/file_dialog_platform.h"
#include "nakedui/widgets/menu.h"

namespace nui::files {
enum Command {
    Open = 1,
    Rename,
    NewFolder,
    Refresh,
    Recycle,
    Cut,
    Copy,
    Paste,
    CopyPath,
    Properties,
    Details,
    Icons,
    SortName,
    SortModified,
    SortType,
    SortSize,
    Ascending,
    Descending
};
std::vector<MenuItem> fileMenu(bool selection, bool single, bool writable, bool icons, int sort, bool ascending);
void pasteFiles(Widget* browser, const std::string& directory, detail::FileClipboard files,
                std::function<void()> refresh);
void properties(Window* owner, const std::string& path);
} // namespace nui::files

#pragma once

#include "nakedui/widgets/filedialog.h"

namespace nui::detail {

int fileDoubleClickIntervalMs();

struct DriveSpace {
    uint64_t total = 0;
    uint64_t available = 0;
};
DriveSpace driveSpace(const std::string& root);

std::vector<std::string> systemFileDialog(void* owner, const FileDialogOptions& options);

// Keep the outer application's exit flag and code intact when a modal wait ends.
void runModalUntil(const std::function<bool()>& done);

struct FileLocation {
    std::string label;
    std::string path;
};

std::vector<FileLocation> fileLocations();
std::vector<FileLocation> networkLocations(const std::string& server);
std::string systemFolder(const std::string& id);

struct FileClipboard {
    std::vector<std::string> paths;
    bool cut = false;
    unsigned long sequence = 0;
};
bool putFileClipboard(void* handle, const FileClipboard& files, bool onlyIfEmpty = false);
bool transferFolder(const std::string& source, const std::string& directory, const std::string& name, bool move);
FileClipboard readFileClipboard(void* handle);
void finishFileMove(void* handle, unsigned long sequence);

} // namespace nui::detail

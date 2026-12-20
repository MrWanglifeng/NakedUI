#include "platform/file_dialog_platform.h"
#include "platform/platform.h"
#include "nakedui/platform/shell_icon.h"
#include <android/log.h>
#include <sys/statvfs.h>

namespace nui {
// 不合成桌面文件图标。上层可依据空图像使用控件自己的通用图标。
ImageRef shellIconForPath(std::string_view, ShellIconSize) { return {}; }
ImageRef shellIconForExtension(std::string_view, ShellIconSize) { return {}; }
ImageRef shellIconFolder(ShellIconSize) { return {}; }
ImageRef shellIconFile(ShellIconSize) { return {}; }
ImageRef shellIconDrive(ShellIconSize) { return {}; }
void clearShellIconCache() {}
namespace detail {
int fileDoubleClickIntervalMs() { return 300; }
DriveSpace driveSpace(const std::string& root) {
    struct statvfs info{};
    if (statvfs(root.c_str(), &info) != 0) return {};
    return {info.f_blocks * info.f_frsize, info.f_bavail * info.f_frsize};
}
std::vector<std::string> systemFileDialog(void*, const FileDialogOptions&) {
    __android_log_write(ANDROID_LOG_WARN, "NakedUI", "Use a host Activity document picker on Android");
    return {};
}
void runModalUntil(const std::function<bool()>&) {
    __android_log_write(ANDROID_LOG_ERROR, "NakedUI", "Blocking modal loops are not supported on Android");
}
std::vector<FileLocation> fileLocations() {
    std::vector<FileLocation> locations;
    for (const auto& path : platformDriveRoots()) locations.push_back({"应用文件", path});
    return locations;
}
std::vector<FileLocation> networkLocations(const std::string&) { return {}; }
std::string systemFolder(const std::string&) { return {}; }
bool putFileClipboard(void*, const FileClipboard&, bool) { return false; }
bool transferFolder(const std::string&, const std::string&, const std::string&, bool) { return false; }
FileClipboard readFileClipboard(void*) { return {}; }
void finishFileMove(void*, unsigned long) {}
}
}

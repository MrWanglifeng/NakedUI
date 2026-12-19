#pragma once

#include "nakedui/widgets/treeview.h"
#include "file_preview.h"
#include "platform/file_dialog_platform.h"
#include <filesystem>

namespace nui::files {
namespace fs = std::filesystem;

inline fs::path nativePath(const std::string& path) {
    return fs::path(std::u8string(path.begin(), path.end()));
}
inline std::string utf8Path(const fs::path& path) {
    const auto bytes = path.u8string();
    return {bytes.begin(), bytes.end()};
}
inline constexpr char computer[] = "nui:computer";
inline constexpr char network[] = "nui:network";

bool remote(const std::string& path);
bool virtualLocation(const std::string& path);
std::string parentLocation(const std::string& path);
std::vector<detail::FileLocation> childrenOf(const std::string& location);

class Navigation final : public TreeView {
public:
    explicit Navigation(Widget* parent);
    void highlight(const std::string& path);
    void reload();
    Signal<std::string> chosen;
    std::vector<detail::FileLocation> shortcuts;

private:
    void expandLocation(int id);
    int addLocation(int parent, const detail::FileLocation& location);
    std::string current_;
    Guard request_;
    FileImages icons_;
    std::set<int> pending_;
};
} // namespace nui::files

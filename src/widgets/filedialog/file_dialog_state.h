#pragma once
#include "file_navigation.h"
#include "nakedui/concurrency/task_queue.h"

namespace nui::files {
struct Entry {
    std::string path;
    std::string name;
    bool directory = false;
    std::string size;
    std::string modified;
};

std::string fold(std::string value);
std::string extensionToken(std::string value);
std::string resolvedPath(const std::string& directory, const std::string& text);
std::vector<std::string> parseNames(const std::string& text, bool multi);
std::string formatSize(const std::string& bytes);
std::string modifiedText(fs::file_time_type time);
TaskQueue& directoryQueue(bool network);
using Publish = std::function<void(const std::vector<Entry>&, size_t)>;
std::vector<Entry> enumerate(const std::string& path, const std::string& query,
                             const std::vector<std::string>& filters, bool foldersOnly, Guard active,
                             const Publish& publish, std::error_code& error);
} // namespace nui::files

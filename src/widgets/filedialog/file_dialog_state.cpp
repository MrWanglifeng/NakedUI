#include "file_dialog_state.h"
#include "nakedui/data/file.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <iomanip>
#include <sstream>

namespace nui::files {
std::string fold(std::string value) {
    for (char& ch : value) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return value;
}

std::string extensionToken(std::string value) {
    if (value == "*.*") return "*";
    if (value.starts_with("*.")) value.erase(0, 1);
    if (!value.empty() && value != "*" && value.front() != '.') value.insert(value.begin(), '.');
    return fold(std::move(value));
}

std::string resolvedPath(const std::string& directory, const std::string& text) {
    auto path = nativePath(text);
    if (path.is_absolute() || remote(text)) return utf8Path(path.lexically_normal());
    if (virtualLocation(directory)) return {};
    return utf8Path((nativePath(directory) / path).lexically_normal());
}

std::vector<std::string> parseNames(const std::string& text, bool multi) {
    if (text.empty()) return {};
    if (text.front() != '"') return {text};
    std::istringstream in(text);
    std::vector<std::string> names;
    while (in >> std::ws && !in.eof()) {
        if (in.peek() != '"' || (!multi && !names.empty())) return {};
        in.get();
        std::string name;
        if (!std::getline(in, name, '"') || in.eof() || name.empty()) return {};
        names.push_back(std::move(name));
    }
    return names;
}

std::string formatSize(const std::string& bytes) {
    if (bytes.empty()) return {};
    const auto n = std::strtoull(bytes.c_str(), nullptr, 10);
    return std::to_string(n / 1024 + (n % 1024 != 0)) + " KB";
}

std::string modifiedText(fs::file_time_type time) {
    using namespace std::chrono;
#ifdef _MSVC_STL_VERSION
    const auto stamp = system_clock::to_time_t(clock_cast<system_clock>(time));
#else
    const auto sysTime = fs::file_time_type::clock::to_sys(time);
    const auto stamp = system_clock::to_time_t(time_point_cast<system_clock::duration>(sysTime));
#endif
    std::tm local{};
#ifdef _WIN32
    if (localtime_s(&local, &stamp)) return {};
#else
    if (!localtime_r(&stamp, &local)) return {};
#endif
    char display[40]{};
    std::strftime(display, sizeof(display), "%Y-%m-%d %H:%M:%S", &local);
    return display;
}

TaskQueue& directoryQueue(bool networkPath) {
    static TaskQueue local("file-browser-local");
    static TaskQueue remoteQueue("file-browser-network");
    return networkPath ? remoteQueue : local;
}

template <typename Iterator>
void readEntries(Iterator it, std::error_code& error, const std::string& query,
                 const std::vector<std::string>& extensions, bool foldersOnly, const Guard& active,
                 std::vector<Entry>& result,
                 const std::function<void(const std::vector<Entry>&, size_t)>& publish) {
    size_t published = 0;
    for (const Iterator end; it != end && !error && active.alive(); it.increment(error)) {
        std::error_code status;
        const bool directory = it->is_directory(status);
        if (status || (foldersOnly && !directory)) continue;
        const std::string name = utf8Path(it->path().filename());
        if (!query.empty() && fold(name).find(query) == std::string::npos) continue;
        if (!directory && !extensions.empty() && std::ranges::find(extensions, "*") == extensions.end() &&
            std::ranges::find(extensions, fold(utf8Path(it->path().extension()))) == extensions.end())
            continue;
        Entry entry{utf8Path(it->path()), name, directory, {}, {}};
        if (!directory) {
            const auto bytes = it->file_size(status);
            if (!status) entry.size = std::to_string(bytes);
        }
        const auto modified = it->last_write_time(status);
        if (!status) entry.modified = modifiedText(modified);
        result.push_back(std::move(entry));
        if (!query.empty() && result.size() - published == 128) {
            publish(result, published);
            published = result.size();
        }
        if (!query.empty() && result.size() >= 3000) break;
    }
    if (!query.empty() && published != result.size()) publish(result, published);
}

std::vector<Entry> enumerate(const std::string& path, const std::string& query,
                             const std::vector<std::string>& filters, bool foldersOnly, Guard active,
                             const Publish& publish, std::error_code& error) {
    std::vector<Entry> entries;
    if (virtualLocation(path)) {
        for (const auto& row : childrenOf(path)) {
            if (query.empty() || fold(row.label).find(query) != std::string::npos)
                entries.push_back({row.path, row.label, true, {}, {}});
        }
    } else if (query.empty()) {
        fs::directory_iterator it(nativePath(path), error);
        readEntries(it, error, query, filters, foldersOnly, active, entries, publish);
        std::ranges::sort(entries, [](const Entry& a, const Entry& b) {
            return a.directory != b.directory ? a.directory : a.name < b.name;
        });
    } else {
        fs::recursive_directory_iterator it(nativePath(path), fs::directory_options::skip_permission_denied,
                                            error);
        readEntries(it, error, query, filters, foldersOnly, active, entries, publish);
    }
    return entries;
}
} // namespace nui::files

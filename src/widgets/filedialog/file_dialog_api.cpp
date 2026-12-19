#include "nakedui/widgets/filedialog.h"
#include "nakedui/core/dispatch.h"
#include "nakedui/core/window.h"
#include "nakedui/data/file.h"
#include "platform/file_dialog_platform.h"
#include "file_navigation.h"

#include <algorithm>
#include <sstream>

namespace nui {
namespace {

std::vector<FileDialogFilter> parseFilters(const std::string& text) {
    std::vector<FileDialogFilter> result;
    for (size_t pos = 0; pos < text.size();) {
        const size_t end = text.find(";;", pos);
        std::string label = text.substr(pos, end - pos);
        auto left = label.rfind('('), right = label.rfind(')');
        std::string patterns = left != std::string::npos && right != std::string::npos && right > left
                                   ? label.substr(left + 1, right - left - 1)
                                   : label;
        std::replace(patterns.begin(), patterns.end(), ';', ' ');
        std::istringstream stream(patterns);
        FileDialogFilter item{label, {}};
        for (std::string pattern; stream >> pattern;) item.extensions.push_back(pattern);
        if (!item.extensions.empty()) result.push_back(std::move(item));
        if (end == std::string::npos) break;
        pos = end + 2;
    }
    return result;
}

std::vector<std::string> choose(Widget* parent, FileDialogMode operation, FileDialog::Presentation mode,
                                const std::string& title, const std::string& initial, const std::string& filter) {
    if (!isUiThread()) return {};
    Window* owner = parent ? parent->window() : nullptr;
    FileDialogOptions options;
    options.mode = operation;
    options.title = title;
    options.filters = parseFilters(filter);
    options.directory = initial;
    // A disconnected share can take seconds to resolve. Let the browser's
    // network worker distinguish an initial UNC folder from a suggested file.
    const bool deferLookup = mode != FileDialog::SystemNative && files::remote(initial);
    if (!deferLookup && !initial.empty() && operation != FileDialogMode::SelectDirectory &&
        (operation == FileDialogMode::SaveFile || file::isFile(initial)) && !file::isDirectory(initial)) {
        options.directory = file::parentDir(initial);
        options.suggestedName = file::fileName(initial);
    }
    if (mode == FileDialog::SystemNative)
        return detail::systemFileDialog(owner ? owner->nativeHandle() : nullptr, options);
    if (!owner) return {};
    options.presentation =
        mode == FileDialog::Overlay ? DialogPresentation::Overlay : DialogPresentation::NativeWindow;

    struct Result {
        bool completed = false;
        std::vector<std::string> paths;
    };
    auto result = std::make_shared<Result>();
    const Guard ownerLife = owner->guard();
    auto* dialog = showFileDialog(owner, std::move(options), [result](auto paths) {
        result->paths = std::move(paths);
        result->completed = true;
    });
    if (!dialog) return {};
    const Guard life = dialog->guard();
    detail::runModalUntil([&] { return result->completed || !life.alive() || !ownerLife.alive(); });
    if (!result->completed && life.alive()) dialog->close();
    return std::move(result->paths);
}

std::string first(std::vector<std::string> result) {
    return result.empty() ? std::string{} : std::move(result.front());
}

} // namespace

std::string FileDialog::getOpenFileName(Widget* parent, const std::string& title, const std::string& initial,
                                        const std::string& filter, Presentation mode) {
    return first(choose(parent, FileDialogMode::OpenFile, mode, title, initial, filter));
}

std::vector<std::string> FileDialog::getOpenFileNames(Widget* parent, const std::string& title,
                                                      const std::string& initial, const std::string& filter,
                                                      Presentation mode) {
    return choose(parent, FileDialogMode::OpenFiles, mode, title, initial, filter);
}

std::string FileDialog::getSaveFileName(Widget* parent, const std::string& title, const std::string& initial,
                                        const std::string& filter, Presentation mode) {
    return first(choose(parent, FileDialogMode::SaveFile, mode, title, initial, filter));
}

std::string FileDialog::getExistingDirectory(Widget* parent, const std::string& title, const std::string& initial,
                                             Presentation mode) {
    return first(choose(parent, FileDialogMode::SelectDirectory, mode, title, initial, {}));
}

} // namespace nui

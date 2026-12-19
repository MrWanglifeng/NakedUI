#pragma once

#include "nakedui/widgets/dialog.h"

namespace nui {

enum class FileDialogMode { OpenFile, OpenFiles, SaveFile, SelectDirectory };

struct FileDialogFilter {
    std::string label;
    std::vector<std::string> extensions;
};

struct FileDialogOptions {
    FileDialogMode mode = FileDialogMode::OpenFile;
    std::string title;
    std::string directory;
    std::string suggestedName;
    std::vector<FileDialogFilter> filters;
    // 非空时用 Settings 记住位置和视图。跨进程持久化由宿主加载并同步 Settings。
    std::string rememberKey;
    DialogPresentation presentation = DialogPresentation::Overlay;
};

// 返回窗口持有的对话框。接受时回调收到 UTF-8 路径，取消时收到空列表。
Dialog* showFileDialog(Window* owner, FileDialogOptions options,
                       std::function<void(std::vector<std::string>)> onFinished);

// UI 线程上的同步入口。parent 可以是窗口或其子控件。路径用 UTF-8，取消返回空值。
// 过滤器示例："图片 (*.jpg *.png);;所有文件 (*.*)"。保存时 initial 可含建议文件名。
class FileDialog {
public:
    enum Presentation { CustomWindow, SystemNative, Overlay };

    static std::string getOpenFileName(Widget* parent, const std::string& title = {},
        const std::string& initial = {}, const std::string& filter = {}, Presentation mode = CustomWindow);
    static std::vector<std::string> getOpenFileNames(Widget* parent, const std::string& title = {},
        const std::string& initial = {}, const std::string& filter = {}, Presentation mode = CustomWindow);
    static std::string getSaveFileName(Widget* parent, const std::string& title = {},
        const std::string& initial = {}, const std::string& filter = {}, Presentation mode = CustomWindow);
    static std::string getExistingDirectory(Widget* parent, const std::string& title = {},
        const std::string& initial = {}, Presentation mode = CustomWindow);

    static std::string getOpenFileName(Widget* parent, Presentation mode) {
        return getOpenFileName(parent, {}, {}, {}, mode);
    }
    static std::vector<std::string> getOpenFileNames(Widget* parent, Presentation mode) {
        return getOpenFileNames(parent, {}, {}, {}, mode);
    }
    static std::string getSaveFileName(Widget* parent, Presentation mode) {
        return getSaveFileName(parent, {}, {}, {}, mode);
    }
    static std::string getExistingDirectory(Widget* parent, Presentation mode) {
        return getExistingDirectory(parent, {}, {}, mode);
    }
};

} // namespace nui

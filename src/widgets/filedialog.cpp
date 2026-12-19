#include "filedialog/file_browser.h"
#include "nakedui/core/window.h"

namespace nui {
namespace {
class BrowserDialog final : public Dialog {
public:
    using Dialog::Dialog;

protected:
    bool keyPressEvent(KeyEvent& event) override {
        // The dialog itself and the footer sit outside the browser's focus chain.
        auto* focus = window()->focusWidget();
        if (content() && (focus == this || (focus && focus->parent() == this && focus != content())) &&
            content()->sendEvent(event)) return true;
        return Dialog::keyPressEvent(event);
    }
};
} // namespace

Dialog* showFileDialog(Window* owner, FileDialogOptions options,
                       std::function<void(std::vector<std::string>)> onFinished) {
    if (!owner) return nullptr;
    const bool saving = options.mode == FileDialogMode::SaveFile;
    const bool directory = options.mode == FileDialogMode::SelectDirectory;
    const auto presentation = options.presentation;
    auto* dialog = new BrowserDialog(owner, options.title.empty() ?
        (saving ? "另存为" : directory ? "选择文件夹" : "打开文件") : options.title);
    dialog->setCardWidth(owner->dp(920));
    auto result = std::make_shared<std::vector<std::string>>();
    files::installBrowser(*dialog, std::move(options), [dialog, result](std::vector<std::string> paths) {
        *result = std::move(paths);
        dialog->close(1);
    });
    dialog->finished.connect([result, callback = std::move(onFinished)](int code) {
        if (callback) callback(code == 1 ? std::move(*result) : std::vector<std::string>{});
    });
    dialog->open(presentation);
    return dialog;
}

} // namespace nui

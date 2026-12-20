#include "nakedui/nakedui.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <thread>
#include <type_traits>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

using namespace nui;
namespace fs = std::filesystem;
using namespace std::chrono_literals;

int failures = 0;

void check(bool ok, const char* label) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", label);
    failures += !ok;
}

std::string utf8(const fs::path& path) {
    const auto bytes = path.u8string();
    return {bytes.begin(), bytes.end()};
}

template <typename T>
T* descendant(Widget* widget) {
    if (auto* found = dynamic_cast<T*>(widget)) {
        if constexpr (std::is_same_v<T, TreeView>) {
            if (found->accessibleName() == "文件列表") return found;
        } else return found;
    }
    for (Widget* child : widget->children()) {
        if (auto* found = descendant<T>(child)) return found;
    }
    return nullptr;
}

bool awaitRows(const TreeView& tree, int count) {
    const auto until = std::chrono::steady_clock::now() + 3s;
    do {
        processEvents();
        if (tree.visibleRowCount() == count) return true;
        std::this_thread::sleep_for(5ms);
    } while (std::chrono::steady_clock::now() < until);
    return false;
}

} // namespace

int main() {
    auto& app = Application::instance();
    if (!app.init()) return 2;
    app.setAnimationsEnabled(false);
    const auto timestamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto dir = fs::temp_directory_path() / ("nakedui-file-dialog-" + std::to_string(timestamp));
    std::error_code error;
    if (!fs::create_directory(dir, error)) return 2;
    const auto document = dir / u8"示例.txt";
    const auto ignored = dir / "ignored.bin";
    std::ofstream(document) << "sample";
    std::ofstream(ignored) << "sample";

    Window window("File dialog integration");
    window.resize(850, 680);
    // 本用例检查窗口浮层链里的字体下拉；默认顶层形态由 popup_window_test 覆盖。
    window.setPopupPanelMode(Window::PopupPanelMode::Overlay);
    auto* anchor = new Button("Open", &window);
    anchor->setFocus();
    FileDialogOptions options;
    options.directory = utf8(dir);
    options.filters = {{"Text", {"*.txt"}}};
    int finished = 0;
    std::vector<std::string> result;
    Dialog* file = showFileDialog(&window, options, [&](auto paths) {
        ++finished;
        result = std::move(paths);
    });
    TreeView* tree = descendant<TreeView>(file);
    check(tree && awaitRows(*tree, 1), "asynchronous directory load applies extension filter");
    window.frameResize(Size(760, 590));
    check(file->geometry() == window.rect(), "modal geometry follows the host resize");
    if (tree && tree->visibleRowCount() == 1) {
        const int id = tree->idAtRow(0);
        check(tree->text(id) == "示例.txt", "file name stays in UTF-8");
        tree->setCurrentId(id);
        tree->setFocus();
        auto* nested = showMessageDialog(&window, {"Confirmation", "Nested overlay", "OK"});
        nested->close();
        check(window.focusWidget() == tree, "closing nested dialog restores file view focus");
        file->buttonAt(1)->clicked.emit();
        check(finished == 1 && result == std::vector<std::string>{utf8(document)},
              "accept returns one absolute path and notifies once");
        check(window.focusWidget() == anchor, "closing file dialog restores caller focus");
    } else {
        file->close();
    }

    finished = 0;
    options.mode = FileDialogMode::SaveFile;
    options.suggestedName = "示例";
    file = showFileDialog(&window, options, [&](auto paths) {
        ++finished;
        result = std::move(paths);
    });
    file->buttonAt(1)->clicked.emit();
    auto* confirm = dynamic_cast<Dialog*>(window.topOverlay());
    check(confirm && confirm != file && finished == 0, "existing save target opens a confirmation");
    if (confirm && confirm != file) {
        confirm->buttonAt(1)->clicked.emit();
        processEvents();
        check(finished == 1 && result == std::vector<std::string>{utf8(document)},
              "overwrite confirmation returns the target without modifying it");
    }

    auto* fonts = new FontComboBox(&window);
    fonts->setGeometry(Rect(8, 8, 230, 32));
    std::string selectedFont;
    fonts->familyChanged.connect([&](const std::string& family) { selectedFont = family; });
    fonts->openPopup();
    auto* rows = window.topOverlay() ? descendant<VirtualList>(window.topOverlay()) : nullptr;
    check(rows && rows->itemCount() > 0, "font popup enumerates installed families");
    if (rows && rows->itemCount() > 0) {
        const auto first = rows->accessibleRowName(0);
        rows->itemActivated.emit(0);
        check(!first.empty() && selectedFont == first && fonts->currentFamily() == first && !fonts->isPopupOpen(),
              "font choice exposes and applies the same family");
    }

#ifdef _WIN32
    auto handle = static_cast<HWND>(window.nativeHandle());
    const auto alpha = [&window] {
        BYTE result = 0;
        HWND current = static_cast<HWND>(window.nativeHandle());
        if (!current || !GetLayeredWindowAttributes(current, nullptr, &result, nullptr)) return -1;
        return static_cast<int>(result);
    };
    window.setOpacity(0.8f);
    window.setAcrylicBackdrop(true, 0.75f);
    handle = static_cast<HWND>(window.nativeHandle());
    if (window.acrylicBackdropActive()) {
        // Win11 原生 Acrylic：非分层窗口 + DComp 透明合成，不再用整窗 alpha 盖文字。
        check((GetWindowLongPtrW(handle, GWL_EXSTYLE) & static_cast<LONG_PTR>(WS_EX_LAYERED)) == 0,
              "native acrylic window is not layered");
    } else {
        check(alpha() == 153, "fallback window opacity composes with acrylic opacity");
    }
    window.setAcrylicBackdrop(false);
    handle = static_cast<HWND>(window.nativeHandle());
    check(alpha() == 204, "disabling acrylic restores the requested window opacity");
    window.setOpacity(1.f);

    int nativeResult = -2;
    int nativeFinished = 0;
    auto* dialog = new Dialog(&window, "Independent modal");
    dialog->setMessage("This dialog has its own native window.");
    dialog->addButton("Accept", ButtonVariant::Primary);
    dialog->finished.connect([&](int value) {
        nativeResult = value;
        ++nativeFinished;
        check(!window.isBlockedByModalWindow(), "native owner is unblocked before completion");
    });
    dialog->open(DialogPresentation::NativeWindow);
    Window* host = dialog->nativeDialogWindow();
    HWND native = host ? static_cast<HWND>(host->nativeHandle()) : nullptr;
    check(native && native != handle && GetWindow(native, GW_OWNER) == handle &&
          (GetWindowLongPtrW(native, GWL_STYLE) & (WS_MINIMIZEBOX | WS_MAXIMIZEBOX)) == 0,
          "independent modal has an owned HWND");
    check(host && host->isShown() && window.isBlockedByModalWindow() && !IsWindowEnabled(handle),
          "shown native modal disables its owner");
    if (host) {
        const Guard parentLife = host->guard();
        MessageDialogOptions childOptions;
        childOptions.presentation = DialogPresentation::NativeWindow;
        auto* child = showMessageDialog(host, childOptions);
        Window* childHost = child->nativeDialogWindow();
        check(childHost && !IsWindowEnabled(native) && !IsWindowEnabled(handle),
              "nested native modal blocks both ancestor windows");
        if (childHost) {
            childHost->frameKeyPress(Key_Escape, 0);
            processEvents();
        }
        check(parentLife.alive() && IsWindowEnabled(native) && !IsWindowEnabled(handle),
              "closing nested modal restores only its immediate owner");
        window.frameKeyPress(Key_Return, 0);
        check(nativeFinished == 0, "blocked owner does not dispatch dialog commands");
        host->frameKeyPress(Key_Return, 0);
        processEvents();
        check(nativeFinished == 1 && nativeResult == 0 && IsWindowEnabled(handle) && !IsWindow(native),
              "native acceptance emits once and releases the HWND");
    }

    auto* closeBox = new Dialog(&window, "System close");
    closeBox->finished.connect([&](int value) { nativeResult = value; ++nativeFinished; });
    closeBox->open(DialogPresentation::NativeWindow);
    if (auto* closeHost = closeBox->nativeDialogWindow()) {
        SendMessageW(static_cast<HWND>(closeHost->nativeHandle()), WM_CLOSE, 0, 0);
        processEvents();
    }
    check(nativeFinished == 2 && nativeResult == -1 && IsWindowEnabled(handle),
          "native close button uses the cancellation result");

    options.mode = FileDialogMode::OpenFile;
    options.presentation = DialogPresentation::NativeWindow;
    result.clear();
    file = showFileDialog(&window, options, [&](auto paths) { result = std::move(paths); });
    tree = descendant<TreeView>(file);
    check(file->nativeDialogWindow() && tree && awaitRows(*tree, 1),
          "file browser can enumerate results in the independent native window");
    if (tree && tree->visibleRowCount() == 1) {
        tree->setCurrentId(tree->idAtRow(0));
        file->buttonAt(1)->clicked.emit();
        processEvents();
        check(result == std::vector<std::string>{utf8(document)} && IsWindowEnabled(handle),
              "accepting from native file browser returns the path and restores the owner");
    } else {
        file->close();
        processEvents();
    }

    auto owner = std::make_unique<Window>("Temporary owner");
    auto* ownedDialog = new Dialog(owner.get(), "Owned lifetime");
    ownedDialog->open(DialogPresentation::NativeWindow);
    const Guard dialogLife = ownedDialog->guard();
    HWND ownedHandle = ownedDialog->nativeDialogWindow()
        ? static_cast<HWND>(ownedDialog->nativeDialogWindow()->nativeHandle()) : nullptr;
    owner.reset();
    check(ownedHandle && !dialogLife.alive() && !IsWindow(ownedHandle),
          "destroying an owner releases its native modal window");
#endif
    fs::remove(document, error);
    fs::remove(ignored, error);
    fs::remove(dir, error);
    std::printf("fails=%d\n", failures);
    return failures ? 1 : 0;
}

// Integration test for the blocking file pickers. No user input or global keystrokes.
// --system also accepts and cancels the four Windows dialogs on this thread.
// --snapshots writes the test fixtures rendered by NakedUI into the current directory.
#include "nakedui/nakedui.h"
#include "../../examples/gallery/showcase.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/surface.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"
#include "widgets/filedialog/file_dialog_state.h"
#include "widgets/filedialog/file_views.h"
#include "widgets/filedialog/file_commands.h"

#include <chrono>
#include <cstdio>
#include <fstream>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#include "platform/win32/file_shell.h"
#endif

using namespace nui;
using namespace std::chrono_literals;
namespace fs = std::filesystem;
namespace {
int failed = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++failed;
    std::fflush(stdout);
}
template <class T> T* find(Widget* root, const std::string& label = {}) {
    if (!root) return nullptr;
    if (auto* value = dynamic_cast<T*>(root); value && (label.empty() || value->accessibleLabel() == label))
        return value;
    for (auto* child : root->children())
        if (auto* found = find<T>(child, label)) return found;
    return nullptr;
}
void pump(int ms) {
    auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    do {
        processEvents();
        std::this_thread::sleep_for(5ms);
    } while (std::chrono::steady_clock::now() < end);
}
bool render(Window& host, const std::string& name) {
    int w = host.width(), h = host.height();
    Bitmap pixels(w, h);
    auto surface = Surface::fromBuffer(pixels.mutablePixels(), w, h, w, PixelFormat::BGRA8);
    DisplayList list;
    DisplayListCanvas canvas(list, host.rect(), host.scaleFactor());
    host.framePaint(canvas, Size(w, h));
    Renderer renderer;
    renderer.render(surface, list);
    return pixels.savePng(name);
}

#ifdef _WIN32
bool sawSystemDialog = false, confirmNative = false;
int attempts = 0;
void CALLBACK driveSystem(HWND, UINT, UINT_PTR timer, DWORD) {
    EnumThreadWindows(
        GetCurrentThreadId(),
        [](HWND h, LPARAM id) -> BOOL {
            wchar_t title[100]{}, type[40]{};
            GetWindowTextW(h, title, 100);
            GetClassNameW(h, type, 40);
            if (wcscmp(type, L"#32770") || wcscmp(title, L"NakedUI picker test")) return TRUE;
            sawSystemDialog = true;
            if (confirmNative && ++attempts < 20) {
                if (attempts == 4) {
                    HWND ok = GetDlgItem(h, IDOK);

                    if (ok)
                        PostMessageW(ok, BM_CLICK, 0, 0);
                    else
                        PostMessageW(h, WM_COMMAND, IDOK, 0);
                }
                return FALSE;
            }
            KillTimer(nullptr, UINT_PTR(id));
            PostMessageW(h, WM_COMMAND, IDCANCEL, 0);
            return FALSE;
        },
        LPARAM(timer));
}
#endif
} // namespace

int main(int argc, char** argv) {
    auto& app = Application::instance();
    if (!app.init()) return 2;
    app.setAnimationsEnabled(false);
    app.setTheme(Theme::darkModern());
    bool screenshots = false, system = false;
    for (int i = 1; i < argc; ++i) {
        screenshots |= std::string(argv[i]) == "--snapshots";
        system |= std::string(argv[i]) == "--system";
    }
    // Use the same non-redirected location in the test and Windows Shell.
    auto dir = (system || screenshots ? fs::current_path() : fs::temp_directory_path()) /
               ("nui-picker-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!fs::create_directory(dir)) return 2;
    auto path = files::utf8Path(dir);
    auto a = dir / u8"01 项目说明.txt", b = dir / u8"02 接口记录.txt", c = dir / u8"03 更新日志.txt";
    std::ofstream(a) << "NakedUI 文件对话框\n\n支持单选、多选、另存为和选择文件夹。\n\n视图支持切换与预览。";
    std::ofstream(b) << "FileDialog::getOpenFileName";
    std::ofstream(c) << "notes";
    const auto picture = dir / u8"示例图.png";
    Bitmap image(240, 140);
    auto pixels = image.mutablePixels();
    for (int y = 0; y < 140; ++y)
        for (int x = 0; x < 240; ++x)
            pixels[y * 240 + x] = 0xff000000u | uint32_t(30 + x / 2) << 16 | uint32_t(92 + y) << 8 | 206u;
    image.savePng(files::utf8Path(picture));
    const auto folder = dir / u8"参考资料";
    fs::create_directory(folder);
    Window owner("Picker tests");
    owner.resize(1060, 734);
    auto* child = new Button("Parent", &owner);
    owner.show();
    child->setFocus();
    owner.framePointer(PointerAction::Press, Point(700, 500), MouseButton::Left, LeftButton, 0, 0);
    owner.framePointer(PointerAction::Release, Point(700, 500), MouseButton::Left, NoButton, 0, 0);
    check(owner.focusWidget() == nullptr, "main window blank press clears focus");
    check(files::virtualLocation("\\\\server") && !files::virtualLocation("\\\\server\\share"),
          "UNC virtual server and real share have different acceptance rules");
    check(files::parseNames("\"a b\" \"c d\"", true).size() == 2 && files::parseNames("\"broken", true).empty(),
          "quoted file names and malformed input");

    const std::string filter = "文本 (*.txt *.md);;所有文件 (*.*)";
    for (auto display : {FileDialog::CustomWindow, FileDialog::Overlay}) {
        auto dialog = [&]() -> Dialog* {
            auto* host = owner.modalChildWindow();
            return dynamic_cast<Dialog*>((host ? host : &owner)->topOverlay());
        };
        for (int mode = 0; mode < 4; ++mode) {
            const int watchdog = app.startTimer(6000, [&] {
                check(false, "modal wait timeout");
                if (auto* d = dialog())
                    d->close();
                else
                    app.quit();
            });
            auto run = [&] {
                auto* box = dialog();
                check(box && (box->nativeDialogWindow() != nullptr) == (display == FileDialog::CustomWindow),
                      "requested self-drawn presentation");
                if (!box) return;
                auto* tree = find<files::ViewHost>(box);
                auto* list = find<TreeView>(tree);
                auto* name = find<LineEdit>(box, mode == 3 ? "文件夹" : "文件名");
                check(list && name && list->visibleRowCount() == (mode == 3 ? 1 : 4),
                      "async load with mode/filter");
                if (!list || !name || !list->visibleRowCount()) {
                    box->close();
                    return;
                }
                if (mode == 0) {
                    list->setCurrentId(list->idAtRow(1));
                    name->setFocus();
                    name->selectAll();
                    box->window()->frameCharInput("02 接口记录.txt");
                    check(name->text()=="02 接口记录.txt","focused LineEdit accepts Chinese input");
                } else if (mode == 1) {
                    list->selectWithModifiers(list->idAtRow(1), 0);
                    auto* grid = find<files::FileGrid>(box);
                    find<Button>(box, "切换详细信息和图标视图")->clicked.emit();
                    grid->picked.emit(list->idAtRow(3), ShiftModifier);
                    check(list->selectedIds().size() == 3, "Shift anchor shared with grid");
                    grid->picked.emit(list->idAtRow(2), ControlModifier);
                    check(list->selectedIds().size() == 2 && name->text().find('"') != std::string::npos,
                          "Ctrl removes one item and name field shows quoted names");
                } else if (mode == 3) {
                    auto* crumb = find<BreadcrumbBar>(box);
                    crumb->pathActivated.emit("");
                    check(!box->buttonAt(1)->isEnabled(), "cannot accept virtual Computer node");
                    box->window()->frameKeyPress(Key_Left, AltModifier);
                    for (int i = 0; i < 120 && list->visibleRowCount() != 1; ++i) pump(10);
                    check(list->visibleRowCount() == 1 && box->buttonAt(1)->isEnabled(),
                          "back restores filesystem location");
                    list->setCurrentId(list->idAtRow(0));
                }
                box->buttonAt(1)->clicked.emit();
            };
            int tries = 0;
            std::function<void()> poll = [&] {
                auto* d = dialog();
                auto* list = find<TreeView>(find<files::ViewHost>(d));
                if ((!list || !list->visibleRowCount()) && ++tries < 200) {
                    app.startTimer(10, poll);
                    return;
                }
                run();
            };
            app.startTimer(10, poll);
            if (mode == 0) {
                auto r = FileDialog::getOpenFileName(child, "打开", path, filter, display);
                check(files::nativePath(r) == b, "typed path supersedes previous selection");
            } else if (mode == 1) {
                auto r = FileDialog::getOpenFileNames(child, "多选", path, filter, display);
                check(r.size() == 2 && files::nativePath(r[0]) == a && files::nativePath(r[1]) == c,
                      "two selected paths");
            } else if (mode == 2) {
                auto r = FileDialog::getSaveFileName(child, "保存", files::utf8Path(dir / "new"), filter, display);
                check(files::nativePath(r) == dir / "new.txt" && !fs::exists(dir / "new.txt"),
                      "save appends suffix without writing");
            } else {
                auto r = FileDialog::getExistingDirectory(child, "目录", path, display);
                check(files::nativePath(r) == folder, "selected directory returned");
            }
            app.stopTimer(watchdog);
            check(!owner.isBlockedByModalWindow() && !owner.hasModalOverlay(), "owner restored");
        }
        FileDialogOptions opt;
        opt.directory = path;
        opt.presentation =
            display == FileDialog::Overlay ? DialogPresentation::Overlay : DialogPresentation::NativeWindow;
        int callbacks = 0;
        auto* d = showFileDialog(&owner, opt, [&](auto files) {
            ++callbacks;
            check(files.empty(), "async cancellation has no paths");
        });
        auto* host = d->nativeDialogWindow() ? d->nativeDialogWindow() : &owner;
        // 本节通过宿主 framePointer 注入验证文件对话框内部菜单/下拉的焦点与关闭逻辑，
        // 需要窗口浮层链参与事件分发；默认顶层形态另行由 popup_window_test 覆盖。
        owner.setPopupPanelMode(Window::PopupPanelMode::Overlay);
        if (host) host->setPopupPanelMode(Window::PopupPanelMode::Overlay);
        if (host != &owner)
            check(host->isResizable() && host->isMaximizable(), "file dialog can resize and maximize");
        pump(180);
        auto* list = find<TreeView>(find<files::ViewHost>(d));
        auto* preview = find<Button>(d, "预览窗格 (Alt+P)");
        preview->clicked.emit();
        list->setCurrentId(list->idAtRow(1));
        auto* field=find<LineEdit>(d,"文件名");
        field->setFocus();
        pump(180);
        if (screenshots) {
            auto prefix = host == &owner ? "overlay" : "window";
            check(render(*host, std::string(prefix) + "-details.png"), "render text preview");
            list->setCurrentId(list->idAtRow(4));
            find<Button>(d, "切换详细信息和图标视图")->clicked.emit();
            app.setTheme(Theme::darkIndustrial());
            pump(260);
            check(render(*host, std::string(prefix) + "-icons.png"), "render thumbnail and image preview");
            app.setTheme(Theme::darkModern());
        }
        auto* view = find<Button>(d, "切换详细信息和图标视图");
        if (find<files::FileGrid>(d)->isVisible()) view->clicked.emit();
        auto press = [host](Point p, bool second = false, int mods = 0) {
            host->framePointer(second ? PointerAction::DoubleClick : PointerAction::Press, p,
                               MouseButton::Left, LeftButton, 0, mods);
            host->framePointer(PointerAction::Release, p, MouseButton::Left, NoButton, 0, mods);
        };
        auto labelPoint = [list](int row, int col = 0) {
            const Rect r = list->cellLabelRect(list->idAtRow(row), col).translated(list->childOffset());
            return Point(list->windowRect().x + r.x + 4, list->windowRect().y + r.y + r.h / 2);
        };
        auto back = [&] {
            find<Button>(d, "后退 (Alt+Left)")->clicked.emit();
            for (int i = 0; i < 160 && list->visibleRowCount()!=5; ++i) pump(10);
            check(list->visibleRowCount()==5, "back after double click");
        };
        auto inFolder = [&] {
            auto* address=find<LineEdit>(d,"地址");
            pump(65);
            check(address && files::nativePath(address->text())==folder &&
                  !dynamic_cast<LineEdit*>(host->focusWidget()), "double click enters folder without editing");
        };
        auto clickWidget = [&](Widget* w) {
            auto r = w->windowRect();
            press(Point(r.x + r.w/2, r.y + r.h/2));
        };
        auto* search = find<LineEdit>(d, "搜索");
        auto* address = find<LineEdit>(d, "地址");
        auto* crumb = find<BreadcrumbBar>(d);
        auto* history = find<Button>(d, "最近浏览");
        auto* forward = find<Button>(d, "前进 (Alt+Right)");
        auto* refresh = find<Button>(d, "刷新 (F5)");
        auto hover = [host](Widget* w) {
            const auto r = w->windowRect();
            host->framePointer(PointerAction::Move, Point(r.x + r.w/2, r.y + r.h/2),
                               MouseButton::Left, NoButton, 0, 0);
        };
        auto glow = [](Widget* w) {
            Widget::FocusGlowSpec spec;
            return w->focusGlow(spec) ? spec.strength : 0.f;
        };
        auto settle = [] { for (int i = 0; i < 5; ++i) anim::tickAll(80); };
        app.setAnimationsEnabled(true);
        hover(search);
        anim::tickAll(16);
        float entering = glow(search);
        settle();
        check(entering > 0 && entering < glow(search) && glow(search) < 1.f,
              "search hover animates to partial glow");
        clickWidget(search);
        hover(crumb);
        settle();
        check(glow(crumb) > 0 && glow(search) > .99f && glow(field) == 0,
              "breadcrumb hover and search focus have distinct glows");
        if (screenshots && host != &owner)
            check(render(*host, "window-search.png"), "render search focus");
        crumb->editRequested.emit();
        settle();
        check(glow(address) > .99f && glow(search) == 0, "address editor inherits focus animation");
        auto* types = find<ComboBox>(d, "文件类型");
        hover(types);
        settle();
        check(glow(types) > 0, "type field hover");
        clickWidget(types);
        settle();
        check(host->topOverlay() != d && glow(types) > .99f, "open file type picker retains glow");
        host->frameKeyPress(Key_Escape, 0);
        hover(field);
        clickWidget(field);
        anim::tickAll(16);
        check(glow(types) > 0 && glow(types) < 1, "combo fades after focus transfer");
        settle();
        check(glow(types) == 0 && glow(field) > .99f, "filename glow and popup cleanup");
        host->framePointerLeave();
        app.setAnimationsEnabled(false);
        DisplayList commands;
        DisplayListCanvas canvas(commands, forward->rect(), host->scaleFactor());
        forward->paint(canvas);
        check(!forward->isEnabled() && forward->variant() == ButtonVariant::Ghost &&
              commands.size() == 1 && commands.cmds.front().type == CmdType::FillPath,
              "disabled navigation paints only a ghost icon");
        check(refresh->text().empty() && search->leftInsetLogical() > 0,
              "icon-only refresh and inset search");
        clickWidget(field);
        clickWidget(search);
        check(search->hasFocus() && !field->hasFocus(), "pointer transfers text focus");
        auto area = d->content()->windowRect();
        press(Point(area.x + area.w/2, find<Button>(d, "新建文件夹 (Ctrl+Shift+N)")->windowRect().y + 4));
        check(!search->hasFocus() && !field->hasFocus(), "blank toolbar space clears editor focus");
        if (host == &owner) {
            clickWidget(search);
            press(Point(2, 2));
            check(!search->hasFocus() && host->topOverlay() == d, "modal backdrop blurs editor without dismissing dialog");
        }
        crumb->editRequested.emit();
        address->setText("uncommitted");
        clickWidget(field);
        check(!address->isVisible() && crumb->isVisible() && field->hasFocus() &&
              files::nativePath(address->text()) == dir, "blur restores breadcrumb and discards unsubmitted path");
        crumb->pathActivated.emit("");
        for (int i = 0; i < 160 && !list->visibleRowCount(); ++i) pump(10);
        pump(220);
        auto space = detail::driveSpace(files::utf8Path(dir.root_path()));
        check(space.total && space.available <= space.total && files::spaceSummary(space).find("可用") != std::string::npos &&
              list->visibleRowCount() && !list->isEditable(), "Computer lists drives with capacity");
        clickWidget(list);
        if (screenshots && host != &owner) {
            list->setCurrentId(list->idAtRow(0));
            pump(140);
            check(render(*host, "window-drives.png"), "render drive space");
            clickWidget(view);
            pump(160);
            check(render(*host, "window-drive-icons.png"), "render drive tiles");
            clickWidget(view);
        }
        clickWidget(history);
        auto* menu = dynamic_cast<Menu*>(host->topOverlay());
        check(menu && menu->items().size() == 2 && menu->items().front().checked &&
              files::nativePath(menu->items()[1].label) == dir, "history marks current location and shows previous path");
        if (screenshots && host != &owner)
            check(render(*host, "window-history.png"), "render history menu");
        clickWidget(search);
        check(host->topOverlay() == d && search->hasFocus(), "outside popup click dismisses menu and focuses search");
        clickWidget(history);
        clickWidget(history);
        check(host->topOverlay() == d, "second click on history anchor closes popup");
        clickWidget(history);
        host->frameKeyPress(Key_Escape, 0);
        check(host->topOverlay() == d && !callbacks, "Escape dismisses just the history popup");
        clickWidget(history);
        host->frameKeyPress(Key_Down, 0);
        host->frameKeyPress(Key_Return, 0);
        for (int i = 0; i < 160 && list->visibleRowCount() != 5; ++i) pump(10);
        check(files::nativePath(address->text()) == dir && list->visibleRowCount() == 5 && list->isEditable(),
              "history keyboard activation restores folder and details");
        if (files::nativePath(address->text()) != dir) back();
        const Point folderPoint=labelPoint(0);
        press(folderPoint);
        check(list->selectedIds().size()==1 && list->currentId()==list->idAtRow(0) && list->hasFocus(),
              "single click selects folder");
        host->frameKeyPress(Key_F2,0);
        auto* folderEditor=dynamic_cast<LineEdit*>(host->focusWidget());
        check(folderEditor && folderEditor->selectedText()=="参考资料" &&
              folderEditor->geometry().x>=list->cellLabelRect(list->idAtRow(0),0).x,
              "F2 edits only the folder name and leaves its icon visible");
        if (screenshots && host != &owner)
            check(render(*host, "folder-rename.png"),"render folder icon during rename");
        if (folderEditor) host->frameKeyPress(Key_Escape,0);
        press(folderPoint);
        press(folderPoint,true);
        inFolder();
        back();

        // The second, slower click can start rename only after the system double click interval.
        press(labelPoint(1));
        pump(detail::fileDoubleClickIntervalMs()+30);
        check(list->hasFocus(),"first click alone never starts rename");
        press(labelPoint(1));
        pump(detail::fileDoubleClickIntervalMs()+60);
        auto* inlineName=dynamic_cast<LineEdit*>(host->focusWidget());
        check(inlineName && inlineName->selectedText()=="01 项目说明" &&
              inlineName->text()=="01 项目说明.txt","slow name click selects file stem");
        if (inlineName) {
            DisplayList commands;
            DisplayListCanvas canvas(commands,list->rect(),list->scaleFactor());
            list->paintContent(canvas, list->rect());
            if (screenshots && host != &owner)
                check(render(*host, "window-rename.png"), "render inline rename with file icon");
            const Rect label=list->cellLabelRect(list->idAtRow(1),0);
            bool imageDrawn=false;
            for (const auto& cmd:commands.cmds) {
                if (cmd.type==CmdType::Image && cmd.image && cmd.rect.right()<=label.x &&
                    cmd.rect.y>=label.y && cmd.rect.y<label.bottom()) imageDrawn=true;
            }
            check(inlineName->geometry().x>=label.x && imageDrawn,"editing retains separate shell icon");
            clickWidget(search);
            check(search->hasFocus() && !inlineName->isVisible(), "switching controls finishes inline edit");
        }
        const Rect bounds=list->windowRect();
        press(Point(bounds.x+30,bounds.bottom()-list->dp(12)));
        check(list->selectedIds().empty(),"empty space clears selection");
        press(labelPoint(0,1));
        press(labelPoint(0,1),true);
        inFolder();
        back();
        view->clicked.emit();
        pump(50);
        auto* tile=find<files::FileTile>(d,"参考资料");
        check(tile && tile->isVisible(),"grid folder tile");
        if (tile) {
            const auto tr=tile->windowRect();
            const Point point(tr.x+tr.w/2,tr.y+tile->dp(22));
            press(point);
            check(list->isSelected(list->idAtRow(0)) && tile->hasFocus(),"grid click selects and focuses");
            host->frameKeyPress(Key_F2,0);
            auto* rename=dynamic_cast<LineEdit*>(host->focusWidget());
            check(rename && rename->parent()==tile && rename->text()=="参考资料","grid F2 edits in place");
            if (rename) {
                clickWidget(field);
                check(field->hasFocus() && !rename->isVisible(), "switching controls finishes tile edit");
                press(point);
            }
            const Point caption(tr.x+tr.w/2,tr.y+tile->dp(65));
            press(caption);
            pump(detail::fileDoubleClickIntervalMs()+50);
            auto* slow=dynamic_cast<LineEdit*>(host->focusWidget());
            check(slow && slow->parent()==tile,"grid slow click renames only the caption");
            if (slow) host->frameKeyPress(Key_Escape,0);
            press(point);
            press(point,true);
            inFolder();
            back();
        }
        view->clicked.emit();
        search->setText("更新日志");
        search->returnPressed.emit();
        for (int i = 0; i < 120 && list->visibleRowCount() != 1; ++i) pump(10);
        check(list->visibleRowCount() == 1 && list->text(list->idAtRow(0)).ends_with("03 更新日志.txt"),
              "search replaces previous results");
        list->setCurrentId(list->idAtRow(0));
        list->setFocus();
        host->frameKeyPress(0x74, 0);
        for (int i = 0; i < 160 && list->selectedIds().empty(); ++i) pump(10);
        check(list->selectedIds().size()==1 &&
              files::nativePath(find<LineEdit>(d,"文件名")->text())==c,
              "search refresh restores full selected path");
        host->frameKeyPress(Key_F2,0);
        auto* searchEditor=dynamic_cast<LineEdit*>(host->focusWidget());
        check(searchEditor && searchEditor->text()=="03 更新日志.txt","search rename edits only the file name");
        list->cancelEdit();
        find<Button>(d, "清除搜索")->clicked.emit();
        for (int i = 0; i < 120 && list->visibleRowCount() != 5; ++i) pump(10);
        list->setCurrentId(list->idAtRow(2));
        list->sortByColumn(3, false);
        view->clicked.emit();
        host->frameKeyPress(0x74, 0);
        for (int i = 0; i < 120 && list->visibleRowCount() != 5; ++i) pump(10);
        check(list->selectedIds().size() == 1 && find<LineEdit>(d, "文件名")->text() == "02 接口记录.txt",
              "selection survives sort, view switch and refresh");
        view->clicked.emit();
        list->setFocus();
        host->frameKeyPress('N', ControlModifier | ShiftModifier);
        for (int i = 0; i < 120 && list->visibleRowCount() != 6; ++i) pump(10);
        auto* editor = dynamic_cast<LineEdit*>(host->focusWidget());
        check(editor && fs::is_directory(dir / u8"新建文件夹"), "new folder starts inline rename");
        if (editor) {
            editor->setText("Renamed");
            list->commitEdit();
            pump(90);
            check(fs::is_directory(dir / "Renamed"), "inline rename updates disk");
            fs::remove(dir / "Renamed");
        }
        if (fs::exists(dir / u8"新建文件夹")) fs::remove(dir / u8"新建文件夹");
        for (float scale : {1.f, 1.25f, 1.5f, 2.f}) {
            host->frameDpiChanged(scale);
            host->frameResize(Size(int(540 * scale), int(380 * scale)));
            auto* name = find<LineEdit>(d, "文件名");
            auto* grid = find<files::FileGrid>(d);
            check(grid->rowHeightOf(0) >= grid->dp(80), "grid row reserves space for scaled text");
            auto* split = find<Splitter>(d);
            check(name->isVisible() && split->geometry().bottom() <= name->geometry().y &&
                      name->geometry().right() <= d->content()->width(),
                  "narrow DPI layout keeps input below views");
        }
        host->frameDpiChanged(1);
        host->frameResize(Size(1060, 734));
        d->close();
        pump(40);
        check(callbacks == 1, "cancellation invokes callback exactly once");

        // Use the real overlay input route for extended selection and acceptance.
        opt.mode = FileDialogMode::OpenFiles;
        std::vector<std::string> picked;
        int completions = 0;
        auto* multi = showFileDialog(&owner, opt, [&](auto paths) {
            picked = std::move(paths);
            ++completions;
        });
        auto* active = multi->nativeDialogWindow() ? multi->nativeDialogWindow() : &owner;
        auto* rows = find<TreeView>(find<files::ViewHost>(multi));
        for (int i = 0; i < 160 && rows->visibleRowCount() != 5; ++i) pump(10);
        auto clickRow = [&](int row, int modifiers, bool twice = false) {
            auto r = rows->cellLabelRect(rows->idAtRow(row),0).translated(rows->childOffset());
            Point pos(rows->windowRect().x+r.x+3, rows->windowRect().y+r.y+r.h/2);
            active->framePointer(twice ? PointerAction::DoubleClick : PointerAction::Press, pos,
                                 MouseButton::Left, LeftButton, 0, modifiers);
            active->framePointer(PointerAction::Release,pos,MouseButton::Left,NoButton,0,modifiers);
        };
        clickRow(1,0);
        clickRow(3,ShiftModifier);
        check(rows->selectedIds().size()==3,"Shift click extends selection");
        clickRow(2,ControlModifier);
        check(rows->selectedIds().size()==2,"Ctrl click toggles file");
        clickRow(1,0);
        clickRow(1,0,true);
        pump(90);
        check(completions==1 && picked.size()==1 && files::nativePath(picked.front())==a,
              "double click file returns the path once");
        if (!completions) { multi->close(); pump(40); }
    }
    // Exercise the real Gallery buttons from inside Window's input dispatch.
    app.setAnimationsEnabled(true);
    auto* showcase = gallery::makeDialogShowcase();
    showcase->setParent(&owner);
    showcase->setGeometry(owner.rect());
    auto* choice = find<ComboBox>(showcase, "文件浏览器窗口形式");
    for (int index = 0; index < 2; ++index) {
        choice->setCurrentIndex(index);
        int count = 0;
        for (auto* row : showcase->children())
            for (auto* item : row->children()) {
                auto* button = dynamic_cast<Button*>(item);
                if (!button || (button->text() != "打开" && button->text() != "多选" &&
                                button->text() != "另存为" && button->text() != "选择目录"))
                    continue;
                button->setFocus();
                bool opened = false;
                const bool pointer = button->text() == "打开";
                int paints = 0;
                struct BusyView final : Widget {
                    BusyView(Widget* parent, int& n) : Widget(parent), count(n) { setGeometry(Rect(1, 1, 8, 8)); }
                    int& count;
                    void paint(Canvas&) override {
                        // Keep WM_PAINT pending as a continuously updating view would.
                        if (++count < 100) update();
                    }
                };
                auto mouse = [](Widget* target, PointerAction action) {
                    const Rect r = target->windowRect();
                    Point pos(r.x + r.w/2, r.y + r.h/2);
#ifdef _WIN32
                    const auto msg = action == PointerAction::Move ? WM_MOUSEMOVE :
                        action == PointerAction::Press ? WM_LBUTTONDOWN : WM_LBUTTONUP;
                    SendMessageW(static_cast<HWND>(target->window()->nativeHandle()), msg,
                                 action == PointerAction::Press ? MK_LBUTTON : 0, MAKELPARAM(pos.x, pos.y));
#else
                    target->window()->framePointer(action, pos, MouseButton::Left,
                        action == PointerAction::Press ? LeftButton : NoButton, 0, 0);
#endif
                };
                auto click = [&](Widget* w) {
                    mouse(w, PointerAction::Move);
                    mouse(w, PointerAction::Press);
                    mouse(w, PointerAction::Release);
                };
                const int watchdog = app.startTimer(5000, [&] {
                    check(false, "animated cancellation timeout");
                    app.quit();
                });
                int timer = app.startTimer(pointer ? 225 : 45, [&] {
                    auto* host = owner.modalChildWindow();
                    auto* active = host ? host : &owner;
                    opened = (host != nullptr) == (index == 0) && find<files::ViewHost>(active->topOverlay());
                    if (auto* box = dynamic_cast<Dialog*>(active->topOverlay()); box && pointer) {
                        click(find<LineEdit>(box, "搜索"));
                        auto* cancel = box->buttonAt(0);
#ifdef _WIN32
                        const auto hwnd = static_cast<HWND>(active->nativeHandle());
                        const Rect r = cancel->windowRect();
                        const LPARAM point = MAKELPARAM(r.x+r.w/2, r.y+r.h/2);
                        PostMessageW(hwnd, WM_MOUSEMOVE, 0, point);
                        PostMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, point);
                        PostMessageW(hwnd, WM_LBUTTONUP, 0, point);
                        if (index == 0) (new BusyView(box, paints))->update();
#else
                        click(cancel);
#endif
                    } else active->frameKeyPress(Key_Escape, 0);
                });
                if (pointer) click(button);
                else owner.frameKeyPress(Key_Return, 0);
                app.stopTimer(timer);
                app.stopTimer(watchdog);
                if (pointer && index == 0) {
                    std::printf("Repaints pending cancellation: %d\n", paints);
                    check(paints < 100, "continuous painting cannot starve cancellation");
                }
                check(opened && owner.focusWidget() == button && !owner.hasModalOverlay() &&
                          !owner.modalChildWindow(),
                      "Gallery button restores focus after synchronous cancellation");
                ++count;
            }
        check(count == 4, "four Gallery file actions");
    }
    app.setAnimationsEnabled(false);
    showcase->setVisible(false);
    auto transfer = [&](fs::path source, fs::path destination, bool cut, int response = -1) {
        auto done = std::make_shared<bool>(false);
        files::pasteFiles(child, files::utf8Path(destination), {{files::utf8Path(source)}, cut},
                          [done] { *done = true; });
        for (int i = 0; i < 200 && !*done; ++i) {
            pump(10);
            if (auto* prompt = dynamic_cast<Dialog*>(owner.topOverlay())) {
                if (response < 0)
                    prompt->close();
                else
                    prompt->buttonAt(response)->clicked.emit();
            }
        }
        check(*done, "transfer completion");
    };
    auto target = dir / "target";
    fs::create_directory(target);
    auto copied = folder / a.filename();
    auto copy2 = folder / u8"01 项目说明 (2).txt";
    transfer(a, folder, false);
    check(fs::exists(a) && fs::file_size(copied) == fs::file_size(a), "copy into directory");
    std::ofstream(copied) << "old";
    transfer(a, folder, false, 0);
    check(fs::file_size(copied) == 3, "skip conflict");
    transfer(a, folder, false, 1);
    check(fs::exists(copy2) && fs::file_size(copied) == 3, "keep both names");
    transfer(a, folder, false, 2);
    check(fs::file_size(copied) == fs::file_size(a), "replace after confirmation");
    transfer(b, folder, true);
    check(!fs::exists(b) && fs::exists(folder / b.filename()), "move on paste");
    transfer(folder, target, false);
    auto duplicate = target / folder.filename();
    check(fs::exists(duplicate / a.filename()) && fs::exists(duplicate / b.filename()),
          "Shell copies folder contents");
    for (const auto& leaf : {a.filename(), b.filename(), copy2.filename()}) fs::remove(duplicate / leaf);
    fs::remove(duplicate);
    fs::remove(target);
    transfer(folder, folder, false);
    check(!fs::exists(folder / folder.filename()), "prevent recursive copy into source");
    for (const auto& entry : {copied, copy2, folder / b.filename()}) fs::remove(entry);
#ifdef _WIN32
    {
        const std::vector<std::string> names{files::utf8Path(a), files::utf8Path(c)};
        HGLOBAL data = shell::makeFileDrop(names);
        check(data && shell::readFileDrop(reinterpret_cast<HDROP>(data)) == names,
              "Windows CF_HDROP roundtrip with Unicode file names");
        if (data) GlobalFree(data);
    }
    if (system) {
        auto* handle = owner.nativeHandle();
        detail::FileClipboard input{{files::utf8Path(a), files::utf8Path(c)}, true};
        if (detail::putFileClipboard(handle, input, true)) {
            auto output = detail::readFileClipboard(handle);
            bool same = output.cut && output.paths == input.paths;
            check(same, "Windows CF_HDROP Unicode paths and preferred move effect");
            if (same) detail::finishFileMove(handle, output.sequence);
        } else
            std::puts("SKIP clipboard is in use");
    }
#endif
    for (auto display : {FileDialog::CustomWindow, FileDialog::Overlay}) {
        auto temp = std::make_unique<Window>("Disposable owner");
        temp->show();
        app.startTimer(35, [&] { temp.reset(); });
        check(FileDialog::getExistingDirectory(temp.get(), "Directory", path, display).empty() && !temp,
              "destroyed owner terminates modal wait");
    }
    for (int mode = 0; mode < 4; ++mode) {
        app.startTimer(30, [&] {
            auto* host = owner.modalChildWindow();
            check(host != nullptr, "omitted presentation opens custom window");
            if (host)
                host->frameKeyPress(Key_Escape, 0);
            else
                owner.frameKeyPress(Key_Escape, 0);
        });
        bool empty = false;
        if (mode == 0) empty = FileDialog::getOpenFileName(child).empty();
        if (mode == 1) empty = FileDialog::getOpenFileNames(child).empty();
        if (mode == 2) empty = FileDialog::getSaveFileName(child).empty();
        if (mode == 3) empty = FileDialog::getExistingDirectory(child).empty();
        check(empty, "cancel returns empty result");
    }
    app.setAnimationsEnabled(true);
    post([&] {
        app.startTimer(120, [&] { owner.frameKeyPress(Key_Escape, 0); });
        check(FileDialog::getOpenFileNames(child, FileDialog::Overlay).empty(),
              "nested modal pump runs exit animation");
    });
    processEvents();
    app.setAnimationsEnabled(false);
#ifdef _WIN32
    if (system) {
        confirmNative = true;
        const char* title = "NakedUI picker test";
        for (int i = 0; i < 4; ++i) {
            attempts = 0;
            UINT_PTR timer = SetTimer(nullptr, 0, 100, driveSystem);
            auto picked = files::utf8Path(a);
            if (i == 0)
                check(files::nativePath(FileDialog::getOpenFileName(child, title, picked, filter,
                                                                    FileDialog::SystemNative)) == a,
                      "system open file");
            if (i == 1) {
                auto many = FileDialog::getOpenFileNames(child, title, picked, filter, FileDialog::SystemNative);
                check(many.size() == 1 && files::nativePath(many[0]) == a, "system multiple selection result");
            }
            if (i == 2)
                check(files::nativePath(FileDialog::getSaveFileName(child, title, files::utf8Path(dir / "new"),
                                                                    filter, FileDialog::SystemNative)) ==
                              dir / "new.txt" &&
                          !fs::exists(dir / "new.txt"),
                      "system save suffix without writing");
            if (i == 3)
                check(files::nativePath(
                          FileDialog::getExistingDirectory(child, title, path, FileDialog::SystemNative)) == dir,
                      "system directory");
            KillTimer(nullptr, timer);
        }
        confirmNative = false;
        for (int i = 0; i < 4; ++i) {
            sawSystemDialog = false;
            UINT_PTR timer = SetTimer(nullptr, 0, 80, driveSystem);
            bool cancelled = false;

            if (i == 0)
                cancelled =
                    FileDialog::getOpenFileName(child, title, path, filter, FileDialog::SystemNative).empty();
            if (i == 1)
                cancelled =
                    FileDialog::getOpenFileNames(child, title, path, filter, FileDialog::SystemNative).empty();
            if (i == 2)
                cancelled =
                    FileDialog::getSaveFileName(child, title, path, filter, FileDialog::SystemNative).empty();
            if (i == 3)
                cancelled = FileDialog::getExistingDirectory(child, title, path, FileDialog::SystemNative).empty();
            KillTimer(nullptr, timer);
            check(sawSystemDialog && cancelled, "real system dialog opens and cancels");
        }
    }
    post([&] {
        app.startTimer(25, [] { PostQuitMessage(37); });
        FileDialog::getOpenFileName(child, FileDialog::Overlay);
    });
    check(app.exec() == 37, "nested dialog preserves application exit code");
#endif
    std::error_code ec;
    for (const auto& entry : {a, b, c, picture, folder, dir}) fs::remove(entry, ec);
    return failed ? 1 : 0;
}

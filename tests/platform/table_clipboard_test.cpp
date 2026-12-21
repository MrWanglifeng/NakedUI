// 只在私有窗口站操作剪贴板。建立隔离失败时退出，绝不读写交互桌面的剪贴板。
#include "nakedui/core/application.h"
#include "nakedui/core/window.h"
#include "nakedui/model/vector_table_model.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/tableview.h"
#include "platform/platform.h"

#include <cwchar>
#include <windows.h>
#include <cstdio>

namespace {
bool isolateClipboard() {
    // 按登录会话选择窗口站，仅在非交互且剪贴板为空的隔离环境执行。
    const auto previous = GetProcessWindowStation();
    HWINSTA station = CreateWindowStationW(nullptr, 0, WINSTA_ALL_ACCESS, nullptr);
    const auto fail = [](const char* step) {
        std::printf("isolation step %s, error=%lu\n", step, GetLastError());
        return false;
    };
    if (!station || station == previous) return fail("CreateWindowStation");
    wchar_t previousName[96]{}, stationName[96]{};
    if (!GetUserObjectInformationW(previous, UOI_NAME, previousName, sizeof(previousName), nullptr) ||
        !GetUserObjectInformationW(station, UOI_NAME, stationName, sizeof(stationName), nullptr) ||
        _wcsicmp(previousName, stationName) == 0 || _wcsicmp(L"WinSta0", stationName) == 0)
        return fail("interactive station");
    if (!SetProcessWindowStation(station)) return fail("SetProcessWindowStation");
    HDESK desktop = CreateDesktopW(L"TableTest", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desktop) return fail("CreateDesktop");
    if (!SetThreadDesktop(desktop)) return fail("SetThreadDesktop");
    wchar_t current[96]{};
    if (!GetUserObjectInformationW(GetProcessWindowStation(), UOI_NAME, current, sizeof(current), nullptr)) return false;
    // 进程退出时一并释放窗口站与桌面，无须切回交互桌面。
    return current[0] && _wcsicmp(L"WinSta0", current) != 0 && CountClipboardFormats() == 0;
}
}

int main() {
    using namespace nui;
    if (!isolateClipboard()) {
        std::printf("FAIL: could not isolate test clipboard, Win32=%lu\n", GetLastError());
        return 1;
    }
    if (!Application::instance().init()) return 2;
    VectorTableModel rows;
    rows.setHeaders({"规格", "备注"});
    rows.setRowCount(3);
    rows.setRow(0, {"DN50", "带\t引号\"和\n换行"});
    Window host("TSV");
    host.resize(500, 240);
    auto* table = new TableView(&host);
    table->setGeometry(host.rect());
    table->setModel(&rows);
    table->setSelectionMode(TableView::SelectionMode::Range);
    table->setEditable(true);
    table->setClipboardEnabled(true);
    host.show();
    if (!host.nativeHandle()) return 3;
    int failures = 0;
#define CHECK(expr) do { if (!(expr)) { ++failures; std::printf("FAIL %d: %s (Win32=%lu)\n", __LINE__, #expr, GetLastError()); } } while (0)
    host.setFocusWidget(table);
    table->selectRange({0, 0, 0, 1});
    host.frameKeyPress('C', ControlModifier);
    CHECK(detail::platformClipboardText() == "DN50\t\"带\t引号\"\"和\n换行\"");
    table->selectRange({1, 0, 1, 0});
    host.frameKeyPress('V', ControlModifier);
    CHECK(rows.cellText(1, 0) == rows.cellText(0, 0) && rows.cellText(1, 1) == rows.cellText(0, 1));
    const auto text = std::string("仅编辑框");
    CHECK(detail::platformClipboardSetText(text, host.nativeHandle()));
    CHECK(table->beginEdit(1, 0));
    auto* editor = dynamic_cast<LineEdit*>(host.focusWidget());
    CHECK(editor != nullptr);
    host.frameKeyPress('V', ControlModifier);
    CHECK(editor && editor->text() == text && rows.cellText(1, 0) == "DN50");
    if (editor) {
        editor->selectAll();
        CHECK(detail::platformClipboardSetText("clear", host.nativeHandle()));
        host.frameKeyPress('C', ControlModifier);
        CHECK(detail::platformClipboardText() == text);
    }
    host.frameKeyPress(Key_Escape, NoModifier);
    CHECK(!table->isEditing() && rows.cellText(1, 0) == "DN50");
    host.setFocusWidget(table);
    table->setClipboardEnabled(false);
    table->selectRange({2, 0, 2, 0});
    host.frameKeyPress('V', ControlModifier);
    CHECK(rows.cellText(2, 0).empty());
    table->setClipboardEnabled(true);
    rows.setCell(2, 0, "1.25");
    table->setColumnEditor(0, CellEditorFactory::doubleSpinBox(-10, 10));
    CHECK(table->beginEdit(2, 0));
    CHECK(detail::platformClipboardSetText("-2.675", host.nativeHandle()));
    host.frameKeyPress('A', ControlModifier);
    host.frameKeyPress('V', ControlModifier);
    host.frameKeyPress(Key_Return, NoModifier);
    CHECK(!table->isEditing() && rows.cellText(2, 0) == "-2.68");
    CHECK(table->beginEdit(2, 0));
    CHECK(detail::platformClipboardSetText("1..2", host.nativeHandle()));
    host.frameKeyPress('A', ControlModifier);
    host.frameKeyPress('V', ControlModifier);
    host.frameKeyPress(Key_Return, NoModifier);
    CHECK(table->isEditing() && rows.cellText(2, 0) == "-2.68");
    host.frameKeyPress(Key_Escape, NoModifier);
    CHECK(OpenClipboard(static_cast<HWND>(host.nativeHandle())));
    CHECK(EmptyClipboard());
    CHECK(CloseClipboard());
    table->selectRange({0, 0, 0, 0});
    CHECK(table->pasteFromClipboard().error == TableView::PasteError::ClipboardUnavailable);
    CHECK(rows.cellText(0, 0) == "DN50");
    host.close();
    std::printf("isolated Win32 CF_UNICODETEXT, Ctrl+C/V and editor focus: fails=%d\n", failures);
    return failures ? 1 : 0;
}

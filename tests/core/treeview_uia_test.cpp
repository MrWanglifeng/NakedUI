// Win32 UIA 客户端从独立 MTA 线程访问真实 HWND。末行 fails=0 表示通过。
#include "nakedui/core/application.h"
#include "nakedui/widgets/ribbon.h"
#include "nakedui/widgets/treeview.h"
#include "nakedui/core/window.h"

#include <windows.h>
#include <oleauto.h>
#include <uiautomation.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <thread>

using namespace nui;

namespace {

int failures = 0;

void check(bool ok, const char* name) {
    if (!ok) ++failures;
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
}

struct Release {
    void operator()(IUnknown* pointer) const { if (pointer) pointer->Release(); }
};

template<class Interface>
using Com = std::unique_ptr<Interface, Release>;

Com<IUIAutomationElement> findName(IUIAutomation& client, IUIAutomationElement& parent, const wchar_t* name) {
    VARIANT value;
    VariantInit(&value);
    value.vt = VT_BSTR;
    value.bstrVal = SysAllocString(name);
    IUIAutomationCondition* rawCondition = nullptr;
    const HRESULT hr = client.CreatePropertyCondition(UIA_NamePropertyId, value, &rawCondition);
    VariantClear(&value);
    Com<IUIAutomationCondition> condition(rawCondition);
    IUIAutomationElement* result = nullptr;
    if (SUCCEEDED(hr) && condition) parent.FindFirst(TreeScope_Descendants, condition.get(), &result);
    return Com<IUIAutomationElement>(result);
}

template<class Interface>
Com<Interface> pattern(IUIAutomationElement& element, PATTERNID id) {
    Interface* result = nullptr;
    element.GetCurrentPatternAs(id, __uuidof(Interface), reinterpret_cast<void**>(&result));
    return Com<Interface>(result);
}

void runClient(HWND hwnd, const std::atomic<int>& commandInvoked) {
    IUIAutomation* rawClient = nullptr;
    const HRESULT hr = CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&rawClient));
    Com<IUIAutomation> client(rawClient);
    check(SUCCEEDED(hr) && client, "UIA client COM");
    if (!client) return;

    IUIAutomationElement* rawRoot = nullptr;
    check(SUCCEEDED(client->ElementFromHandle(hwnd, &rawRoot)) && rawRoot, "WM_GETOBJECT returns HWND fragment");
    Com<IUIAutomationElement> root(rawRoot);
    if (!root) return;

    auto tree = findName(*client, *root, L"项目树");
    CONTROLTYPEID role = 0;
    check(tree && SUCCEEDED(tree->get_CurrentControlType(&role)) && role == UIA_TreeControlTypeId,
          "tree name and role");
    if (!tree) return;
    auto branch = findName(*client, *tree, L"目录");
    check(branch && SUCCEEDED(branch->get_CurrentControlType(&role)) && role == UIA_TreeItemControlTypeId,
          "tree item name, role and hierarchy");
    if (!branch) return;
    auto expand = pattern<IUIAutomationExpandCollapsePattern>(*branch, UIA_ExpandCollapsePatternId);
    ExpandCollapseState expansion = ExpandCollapseState_LeafNode;
    check(expand && SUCCEEDED(expand->get_CurrentExpandCollapseState(&expansion)) &&
          expansion == ExpandCollapseState_Collapsed, "expand/collapse reports collapsed state");
    check(!findName(*client, *branch, L"文档"), "collapsed descendants are absent");
    check(expand && SUCCEEDED(expand->Expand()), "UIA expands a branch");
    auto leaf = findName(*client, *branch, L"文档");
    check(static_cast<bool>(leaf), "expanded child is navigable");
    if (!leaf) return;
    auto toggle = pattern<IUIAutomationTogglePattern>(*leaf, UIA_TogglePatternId);
    ToggleState checked = ToggleState_Off;
    check(toggle && SUCCEEDED(toggle->Toggle()) && SUCCEEDED(toggle->get_CurrentToggleState(&checked)) &&
          checked == ToggleState_On, "UIA toggles tree model state");
    auto selectItem = pattern<IUIAutomationSelectionItemPattern>(*leaf, UIA_SelectionItemPatternId);
    auto selection = pattern<IUIAutomationSelectionPattern>(*tree, UIA_SelectionPatternId);
    BOOL selected = FALSE;
    BOOL multiple = FALSE;
    IUIAutomationElementArray* rawSelected = nullptr;
    check(selectItem && SUCCEEDED(selectItem->Select()) && SUCCEEDED(selectItem->get_CurrentIsSelected(&selected)) &&
          selected && selection && SUCCEEDED(selection->get_CurrentCanSelectMultiple(&multiple)) && multiple &&
          SUCCEEDED(selection->GetCurrentSelection(&rawSelected)), "UIA tree selection and extended selection capability");
    Com<IUIAutomationElementArray> items(rawSelected);
    int count = 0;
    check(items && SUCCEEDED(items->get_Length(&count)) && count == 1, "selection provider returns one selected element");

    RECT bounds{};
    check(SUCCEEDED(leaf->get_CurrentBoundingRectangle(&bounds)) && bounds.right > bounds.left && bounds.bottom > bounds.top,
          "tree item bounds in screen pixels");
    IUIAutomationElement* rawAt = nullptr;
    const POINT center{(bounds.left + bounds.right) / 2, (bounds.top + bounds.bottom) / 2};
    client->ElementFromPoint(center, &rawAt);
    Com<IUIAutomationElement> at(rawAt);
    BOOL same = FALSE;
    check(at && SUCCEEDED(client->CompareElements(at.get(), leaf.get(), &same)) && same,
          "point hit is the same tree item");
    BOOL focused = FALSE;
    check(SUCCEEDED(leaf->SetFocus()) && SUCCEEDED(leaf->get_CurrentHasKeyboardFocus(&focused)) && focused,
          "UIA focuses the visible tree item");
    check(expand && SUCCEEDED(expand->Collapse()) && !findName(*client, *branch, L"文档"),
          "UIA collapses the branch again");

    auto ribbon = findName(*client, *root, L"功能区");
    check(ribbon && SUCCEEDED(ribbon->get_CurrentControlType(&role)) && role == UIA_TabControlTypeId,
          "Ribbon tab container name and role");
    if (!ribbon) return;
    auto tab = findName(*client, *ribbon, L"开始");
    auto group = tab ? findName(*client, *tab, L"工具") : Com<IUIAutomationElement>{};
    auto command = group ? findName(*client, *group, L"执行查询") : Com<IUIAutomationElement>{};
    check(tab && group && command && SUCCEEDED(command->get_CurrentControlType(&role)) && role == UIA_ButtonControlTypeId,
          "Ribbon page, group and command hierarchy");
    if (!command) return;
    auto invoke = pattern<IUIAutomationInvokePattern>(*command, UIA_InvokePatternId);
    check(invoke && SUCCEEDED(invoke->Invoke()) && commandInvoked.load() == 6201, "UIA invokes actual Ribbon command");
    bounds = {};
    check(SUCCEEDED(command->get_CurrentBoundingRectangle(&bounds)) && bounds.right > bounds.left &&
          bounds.bottom > bounds.top, "Ribbon command has a screen bounding rectangle");
    focused = FALSE;
    check(SUCCEEDED(command->SetFocus()) && SUCCEEDED(command->get_CurrentHasKeyboardFocus(&focused)) && focused,
          "Ribbon keyboard cursor is the UIA focus");
    auto option = findName(*client, *group, L"选项");
    auto ribbonToggle = option ? pattern<IUIAutomationTogglePattern>(*option, UIA_TogglePatternId)
                               : Com<IUIAutomationTogglePattern>{};
    checked = ToggleState_Off;
    check(ribbonToggle && SUCCEEDED(ribbonToggle->get_CurrentToggleState(&checked)) &&
          checked == ToggleState_Indeterminate, "Ribbon tri-state command exposes partial state");
}

}   // namespace

int main() {
    auto& app = Application::instance();
    Window window("NakedUI UI Automation integration");
    window.setGeometry(Rect(80, 80, 820, 440));
    auto* ribbon = new RibbonBar(&window);
    ribbon->setGeometry(Rect(10, 6, 790, 142));
    RibbonPage* page = ribbon->addPage("开始");
    const int tools = page->addGroup("工具");
    page->addLargeButton(tools, 6201, "执行查询", IconId::Search);
    page->addSmallToggle(tools, 6202, "选项", IconId::Check);
    page->setItemCheckState(6202, RibbonPage::CheckState::Partially);
    std::atomic<int> invoked{0};
    page->clicked.connect([&](int id) { invoked.store(id); });

    auto* tree = new TreeView(&window);
    tree->setAccessibleName("项目树");
    tree->setGeometry(Rect(10, 165, 430, 245));
    tree->setHeaderVisible(true);
    tree->setColumnTitle(0, "名称");
    tree->setCheckMode(TreeView::CheckMode::Checkbox);
    tree->setSelectionMode(TreeView::SelectionMode::Extended);
    const int branch = tree->addNode(0, "目录");
    tree->addNode(branch, "文档");
    tree->setExpanded(branch, false);
    window.show();

    const HWND hwnd = static_cast<HWND>(window.nativeHandle());
    if (!hwnd || !IsWindow(hwnd)) {
        std::printf("FAIL no HWND\nfails=1\n");
        return 1;
    }
    std::thread client([&] {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (SUCCEEDED(hr)) {
            runClient(hwnd, invoked);
            CoUninitialize();
        } else {
            check(false, "initialize MTA");
        }
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
    });
    app.startTimer(20000, [] {
        std::printf("FAIL UIA client timed out\nfails=1\n");
        std::fflush(stdout);
        std::_Exit(2);
    });
    app.exec();
    client.join();
    std::printf("fails=%d\n", failures);
    return failures == 0 ? 0 : 1;
}

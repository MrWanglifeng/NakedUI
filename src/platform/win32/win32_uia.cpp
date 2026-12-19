// NakedUI - Win32 UI Automation 虚拟元素
#include "win32_uia.h"

#include "nakedui/widgets/button.h"
#include "nakedui/widgets/dialog.h"
#include "nakedui/widgets/combobox.h"
#include "nakedui/widgets/expander.h"
#include "nakedui/widgets/fontcombobox.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/virtuallist.h"
#include "nakedui/widgets/ribbon.h"
#include "nakedui/widgets/treeview.h"
#include "nakedui/core/window.h"

#include <oleauto.h>
#include <uiautomation.h>

#include <atomic>
#include <climits>
#include <cmath>
#include <functional>
#include <mutex>
#include <new>
#include <unordered_map>
#include <utility>

namespace nui::detail {

namespace {

enum class Role { Window, Tree, Row, Ribbon, Tab, Group, Command, Button, Dialog, Edit, Expander, Combo, FontCombo,
                  List, ListItem };

std::optional<Role> basicRole(const Widget& widget) {
    if (dynamic_cast<const FontComboBox*>(&widget)) return Role::FontCombo;
    if (dynamic_cast<const Button*>(&widget)) return Role::Button;
    if (dynamic_cast<const Dialog*>(&widget)) return Role::Dialog;
    if (dynamic_cast<const LineEdit*>(&widget)) return Role::Edit;
    if (dynamic_cast<const Expander*>(&widget)) return Role::Expander;
    if (dynamic_cast<const ComboBox*>(&widget)) return Role::Combo;
    return {};
}

bool isExpandRole(Role role) {
    return role == Role::Row || role == Role::Expander || role == Role::Combo || role == Role::FontCombo;
}

struct Key {
    Role role = Role::Window;
    int widget = 0;
    int node = 0;
    int revision = 0;
    std::string tab;
    std::string group;
    std::string command;
    bool operator==(const Key&) const = default;
};

Key controlKey(Role role, int widget) {
    Key key;
    key.role = role;
    key.widget = widget;
    return key;
}

Key rowKey(const Key& tree, const TreeView& view, int id) {
    Key key = controlKey(Role::Row, tree.widget);
    key.node = id;
    key.revision = view.modelRevision();
    return key;
}

struct Element {
    Widget* widget = nullptr;
    TreeView* tree = nullptr;
    RibbonBar* ribbon = nullptr;
    RibbonPage* page = nullptr;
    int tab = -1;
    int group = -1;
    int command = -1;
    VirtualList* list = nullptr;
};

Key listItemKey(const Key& list, const VirtualList& view, int row) {
    Key key = controlKey(Role::ListItem, list.widget);
    key.node = row;
    key.revision = view.accessibleRowsRevision();
    return key;
}

Rect screenRect(const Widget& widget, const Rect& local) {
    if (local.isEmpty()) return {};
    Rect bounds = local.translated(widget.mapToGlobal(Point()));
    for (const Widget* parent = &widget; parent && !bounds.isEmpty(); parent = parent->parent()) {
        const auto* scroll = dynamic_cast<const ScrollView*>(parent);
        const Rect clip = parent != &widget && scroll ? scroll->viewport() : parent->rect();
        bounds = bounds.intersected(clip.translated(parent->mapToGlobal(Point())));
    }
    return bounds;
}

bool under(const Widget* widget, const Widget* ancestor) {
    for (; widget; widget = widget->parent()) {
        if (widget == ancestor) return true;
    }
    return false;
}

HRESULT guarded(const std::function<HRESULT()>& action) {
    try {
        return action();
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    } catch (...) {
        return E_FAIL;
    }
}

HRESULT stringProperty(VARIANT& out, const std::string& text) {
    const auto length = static_cast<int>(text.size());
    const int count = MultiByteToWideChar(CP_UTF8, 0, text.data(), length, nullptr, 0);
    BSTR value = SysAllocStringLen(nullptr, static_cast<UINT>(count));
    if (!value) return E_OUTOFMEMORY;
    if (count > 0) MultiByteToWideChar(CP_UTF8, 0, text.data(), length, value, count);
    out.vt = VT_BSTR;
    out.bstrVal = value;
    return S_OK;
}

void booleanProperty(VARIANT& out, bool value) {
    out.vt = VT_BOOL;
    out.boolVal = value ? VARIANT_TRUE : VARIANT_FALSE;
}

void integerProperty(VARIANT& out, LONG value) {
    out.vt = VT_I4;
    out.lVal = value;
}

}   // namespace

// 控件访问只在 HWND 的线程执行。客户端持有的 COM 对象可以晚于窗口释放。
class AutomationState : public std::enable_shared_from_this<AutomationState> {
public:
    AutomationState(HWND hwnd, Window& owner) : hwnd_(hwnd), thread_(GetCurrentThreadId()), owner_(&owner) {}
    HWND hwnd() const { return hwnd_; }

    void shutdown() {
        {
            std::lock_guard lock(requestMutex_);
            owner_ = nullptr;
            requests_.clear();
        }
        UiaReturnRawElementProvider(hwnd_, 0, 0, nullptr);
    }

    HRESULT onUi(std::function<HRESULT()> action) {
        if (GetCurrentThreadId() == thread_) return owner_ ? guarded(action) : UIA_E_ELEMENTNOTAVAILABLE;
        auto request = std::make_shared<Request>(std::move(action));
        WPARAM token = 0;
        {
            std::lock_guard lock(requestMutex_);
            if (!owner_) return UIA_E_ELEMENTNOTAVAILABLE;
            token = ++requestSerial_;
            requests_.emplace(token, request);
        }
        SendMessageW(hwnd_, kAutomationDispatch, token, 0);
        {
            std::lock_guard lock(requestMutex_);
            requests_.erase(token);
        }
        return request->result.load();
    }

    void dispatch(WPARAM token) {
        std::shared_ptr<Request> request;
        {
            std::lock_guard lock(requestMutex_);
            if (auto entry = requests_.extract(token)) request = std::move(entry.mapped());
        }
        if (request && owner_) request->result.store(guarded(request->action));
    }

    std::optional<Element> resolve(const Key& key) const {
        if (!owner_) return {};
        if (key.role == Role::Window) return Element{owner_};
        if (owner_->isBlockedByModalWindow()) return {};
        const auto found = widgets_.find(key.widget);
        if (found == widgets_.end()) return {};
        Widget* widget = found->second;
        if (widget->window() != owner_) return {};
        for (const Widget* p = widget; p && p != owner_; p = p->parent()) {
            if (!p->isVisible()) return {};
        }
        if (const Widget* floor = modal(); floor && !under(widget, floor) && !overlayAbove(widget, floor)) return {};

        Element element{widget};
        if (auto* list = dynamic_cast<VirtualList*>(widget); list && list->hasAccessibleRows()) {
            element.list = list;
            if (key.role == Role::List || (key.role == Role::ListItem && key.node >= 0 &&
                key.node < list->itemCount() && key.revision == list->accessibleRowsRevision())) return element;
            return {};
        }
        if (const auto role = basicRole(*widget)) return *role == key.role ? std::optional(element) : std::nullopt;
        if (auto* tree = dynamic_cast<TreeView*>(widget)) {
            element.tree = tree;
            if (key.role == Role::Tree ||
                (key.role == Role::Row && key.revision == tree->modelRevision() && tree->rowOfId(key.node) >= 0)) {
                return element;
            }
            return {};
        }

        element.ribbon = dynamic_cast<RibbonBar*>(widget);
        if (!element.ribbon) return {};
        if (key.role == Role::Ribbon) return element;
        element.tab = element.ribbon->pageIndexById(key.tab);
        if (element.tab < 0) return {};
        element.page = element.ribbon->page(element.tab);
        if (key.role == Role::Tab) return element;
        if (!element.page || !element.page->isVisible() || element.tab != element.ribbon->currentIndex()) return {};
        element.group = element.page->groupIndexById(key.group);
        if (element.group < 0 || !element.page->groupVisible(element.group)) return {};
        if (key.role == Role::Group) return element;
        if (element.page->isGroupCollapsed(element.group)) return {};
        for (int i = 0; i < element.page->itemCount(); ++i) {
            if (element.page->itemGroupOf(i) == element.group && element.page->itemAccessible(i) &&
                element.page->itemKey(i) == key.command) {
                element.command = i;
                return element;
            }
        }
        return {};
    }

    Rect bounds(const Key& key, const Element& element) const {
        switch (key.role) {
        case Role::Window:
        case Role::Tree:
        case Role::Ribbon:
        case Role::Button:
        case Role::Dialog:
        case Role::Edit:
        case Role::Expander:
        case Role::Combo:
        case Role::FontCombo:
        case Role::List:
            return screenRect(*element.widget, element.widget->rect());
        case Role::ListItem:
            return screenRect(*element.list, element.list->rowRectOf(key.node)
                .translated(element.list->childOffset()).intersected(element.list->viewport()));
        case Role::Row: {
            const auto& tree = *element.tree;
            return screenRect(tree, tree.rowRect(key.node).translated(tree.childOffset()).intersected(tree.viewport()));
        }
        case Role::Tab: return screenRect(*element.ribbon, element.ribbon->tabRect(element.tab));
        case Role::Group: return screenRect(*element.page, element.page->groupRect(element.group));
        case Role::Command: return screenRect(*element.page, element.page->itemRect(element.command));
        }
        return {};
    }

    std::string name(const Key& key, const Element& element) const {
        if (key.role != Role::Row && key.role != Role::Tab && key.role != Role::Group &&
            key.role != Role::Command && key.role != Role::ListItem && !element.widget->accessibleLabel().empty()) {
            return element.widget->accessibleLabel();
        }
        switch (key.role) {
        case Role::Window: return owner_->title();
        case Role::Tree: return element.tree->accessibleName();
        case Role::Row: return element.tree->text(key.node);
        case Role::Ribbon: return "功能区";
        case Role::Tab: return element.ribbon->pageTitle(element.tab);
        case Role::Group: return element.page->groupTitle(element.group);
        case Role::Command: return element.page->itemTextByIndex(element.command);
        case Role::Button: return static_cast<Button*>(element.widget)->text();
        case Role::Dialog: return static_cast<Dialog*>(element.widget)->title();
        case Role::Edit: return static_cast<LineEdit*>(element.widget)->placeholder();
        case Role::Expander: return static_cast<Expander*>(element.widget)->title();
        case Role::Combo: return static_cast<ComboBox*>(element.widget)->currentText();
        case Role::FontCombo: {
            const auto* combo = static_cast<FontComboBox*>(element.widget);
            return combo->currentFamily().empty() ? "选择字体" : combo->currentFamily();
        }
        case Role::List: return "列表";
        case Role::ListItem: return element.list->accessibleRowName(key.node);
        }
        return {};
    }

    bool enabled(const Key& key, const Element& element) const {
        if (owner_->isBlockedByModalWindow()) return false;
        return key.role == Role::Command ? element.page->itemAccessibleEnabled(element.command)
                                         : element.widget->isEnabled();
    }

    bool focusable(const Key& key, const Element& element) const {
        return enabled(key, element) && (key.role != Role::Group || element.page->isGroupCollapsed(element.group));
    }

    std::optional<Key> navigate(const Key& key, const Element& element, NavigateDirection direction) {
        if (direction == NavigateDirection_Parent) return parent(key, element);
        if (direction == NavigateDirection_FirstChild || direction == NavigateDirection_LastChild) {
            const bool last = direction == NavigateDirection_LastChild;
            if (element.tree) {
                if (key.node != 0 && !element.tree->isExpanded(key.node)) return {};
                const int count = element.tree->childCount(key.node);
                if (count == 0) return {};
                return rowKey(key, *element.tree, element.tree->childIdAt(key.node, last ? count - 1 : 0));
            }
            if (element.list) {
                if (key.role != Role::List || element.list->itemCount() == 0) return {};
                return listItemKey(key, *element.list, last ? element.list->itemCount() - 1 : 0);
            }
            auto entries = children(key, element);
            if (entries.empty()) return {};
            return last ? std::move(entries.back()) : std::move(entries.front());
        }
        const int offset = direction == NavigateDirection_NextSibling ? 1 : -1;
        if (key.role == Role::ListItem) {
            const int next = key.node + offset;
            if (next < 0 || next >= element.list->itemCount()) return {};
            return listItemKey(key, *element.list, next);
        }
        if (key.role == Role::Row) {
            const auto& model = element.tree->viewModel();
            const int id = model.childAt(model.parentOf(key.node), model.indexOf(key.node) + offset);
            return id == 0 ? std::nullopt : std::optional<Key>(rowKey(key, *element.tree, id));
        }
        const auto up = parent(key, element);
        if (!up) return {};
        const auto upper = resolve(*up);
        if (!upper) return {};
        const auto siblings = children(*up, *upper);
        for (int i = 0; i < static_cast<int>(siblings.size()); ++i) {
            if (siblings[static_cast<size_t>(i)] != key) continue;
            const int next = i + offset;
            if (next >= 0 && next < static_cast<int>(siblings.size())) return siblings[static_cast<size_t>(next)];
            break;
        }
        return {};
    }

    Key fromPoint(Point screen) {
        const auto controls = roots();
        for (auto it = controls.rbegin(); it != controls.rend(); ++it) {
            const auto element = resolve(*it);
            if (!element || !bounds(*it, *element).contains(screen)) continue;
            if (element->tree) {
                const int id = element->tree->idAt(screen - element->tree->mapToGlobal(Point()));
                return id != 0 ? rowKey(*it, *element->tree, id) : *it;
            }
            return deepestRibbonAt(*it, *element, screen);
        }
        return {};
    }

    Key focus() {
        if (!owner_ || ::GetFocus() != hwnd_) return {};
        for (Widget* widget = owner_->focusWidget(); widget; widget = widget->parent()) {
            if (auto* list = dynamic_cast<VirtualList*>(widget); list && list->hasAccessibleRows()) {
                const auto key = controlKey(Role::List, registerWidget(*widget));
                return list->currentIndex() < 0 ? key : listItemKey(key, *list, list->currentIndex());
            }
            if (const auto role = basicRole(*widget)) return controlKey(*role, registerWidget(*widget));
            if (auto* tree = dynamic_cast<TreeView*>(widget)) {
                const auto key = controlKey(Role::Tree, registerWidget(*tree));
                if (!resolve(key)) return {};
                const int id = tree->currentId();
                return tree->rowOfId(id) >= 0 ? rowKey(key, *tree, id) : key;
            }
            if (auto* ribbon = dynamic_cast<RibbonBar*>(widget)) {
                auto key = controlKey(Role::Ribbon, registerWidget(*ribbon));
                if (!resolve(key)) return {};
                const int tab = ribbon->currentIndex();
                if (tab < 0 || tab >= ribbon->pageCount()) return key;
                key.role = Role::Tab;
                key.tab = ribbon->pageId(tab);
                auto target = key;
                if (RibbonPage* page = ribbon->page(tab)) {
                    const auto cursor = ribbon->keyboardCursor();
                    if (cursor.item >= 0 && page->itemAccessible(cursor.item)) {
                        target.role = Role::Command;
                        target.group = page->groupId(page->itemGroupOf(cursor.item));
                        target.command = page->itemKey(cursor.item);
                    } else if (cursor.foldedGroup >= 0) {
                        target.role = Role::Group;
                        target.group = page->groupId(cursor.foldedGroup);
                    }
                }
                return resolve(target) ? target : key;
            }
        }
        return {};
    }

    void post(bool structure = false) {
        structureDirty_ = structureDirty_ || structure;
        if (!notificationPending_ && UiaClientsAreListening()) {
            notificationPending_ = PostMessageW(hwnd_, kAutomationNotify, 0, 0) != FALSE;
        }
    }

    void notify();

private:
    struct Request {
        explicit Request(std::function<HRESULT()> fn) : action(std::move(fn)) {}
        std::function<HRESULT()> action;
        std::atomic<HRESULT> result{static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE)};
    };

    const Widget* modal() const {
        const auto& overlays = owner_->overlays();
        for (auto it = overlays.rbegin(); it != overlays.rend(); ++it) {
            if ((*it)->isVisible() && owner_->overlayPolicy(*it) == Window::OverlayPolicy::Modal) return *it;
        }
        return nullptr;
    }

    bool overlayAbove(const Widget* widget, const Widget* floor) const {
        bool above = false;
        for (const Widget* overlay : owner_->overlays()) {
            if (above && under(widget, overlay)) return true;
            above = above || overlay == floor;
        }
        return false;
    }

    int registerWidget(Widget& widget) {
        if (const auto it = widgetIds_.find(&widget); it != widgetIds_.end()) return it->second;
        const int serial = ++widgetSerial_;
        widgetIds_[&widget] = serial;
        widgets_[serial] = &widget;
        const auto weak = weak_from_this();
        widget.destroyed.connect([weak, serial, pointer = &widget] {
            if (const auto self = weak.lock()) {
                self->widgets_.erase(serial);
                self->widgetIds_.erase(pointer);
                if (self->owner_) self->post(true);
            }
        });
        if (auto* tree = dynamic_cast<TreeView*>(&widget)) {
            tree->structureChanged.connect([weak] { if (const auto self = weak.lock()) self->post(true); });
            tree->currentChanged.connect([weak](int) { if (const auto self = weak.lock()) self->post(); });
        }
        if (auto* ribbon = dynamic_cast<RibbonBar*>(&widget)) {
            ribbon->currentChanged.connect([weak](int) { if (const auto self = weak.lock()) self->post(true); });
            ribbon->layoutOverrideChanged.connect([weak](bool) { if (const auto self = weak.lock()) self->post(true); });
        }
        if (auto* list = dynamic_cast<VirtualList*>(&widget)) {
            list->accessibleRowsChanged.connect([weak] { if (const auto self = weak.lock()) self->post(true); });
            list->currentChanged.connect([weak](int) { if (const auto self = weak.lock()) self->post(); });
        }
        return serial;
    }

    void collect(Widget* widget, std::vector<Key>& keys) {
        if (!widget || !widget->isVisible()) return;
        if (dynamic_cast<TreeView*>(widget)) keys.push_back(controlKey(Role::Tree, registerWidget(*widget)));
        else if (dynamic_cast<RibbonBar*>(widget)) keys.push_back(controlKey(Role::Ribbon, registerWidget(*widget)));
        else if (const auto* list = dynamic_cast<VirtualList*>(widget); list && list->hasAccessibleRows())
            keys.push_back(controlKey(Role::List, registerWidget(*widget)));
        else if (const auto role = basicRole(*widget)) keys.push_back(controlKey(*role, registerWidget(*widget)));
        else for (Widget* child : widget->children()) collect(child, keys);
    }

    std::vector<Key> roots() {
        std::vector<Key> keys;
        if (owner_->isBlockedByModalWindow()) return keys;
        const Widget* floor = modal();
        bool above = !floor;
        if (above) for (Widget* child : owner_->children()) collect(child, keys);
        for (Widget* overlay : owner_->overlays()) {
            above = above || overlay == floor;
            if (above && owner_->overlayPolicy(overlay) != Window::OverlayPolicy::InputTransparent) collect(overlay, keys);
        }
        return keys;
    }

    std::optional<Key> parent(const Key& key, const Element& element) {
        switch (key.role) {
        case Role::Window: return {};
        case Role::Tree:
        case Role::Ribbon:
        case Role::Button:
        case Role::Dialog:
        case Role::Edit:
        case Role::Combo:
        case Role::FontCombo:
        case Role::Expander:
        case Role::List:
            for (Widget* widget = element.widget->parent(); widget; widget = widget->parent()) {
                if (const auto role = basicRole(*widget); role == Role::Dialog || role == Role::Expander)
                    return controlKey(*role, registerWidget(*widget));
            }
            return Key{};
        case Role::ListItem: return controlKey(Role::List, key.widget);
        case Role::Row: {
            const int id = element.tree->parentOf(key.node);
            return id == 0 ? controlKey(Role::Tree, key.widget) : rowKey(key, *element.tree, id);
        }
        case Role::Tab: return controlKey(Role::Ribbon, key.widget);
        case Role::Group:
        case Role::Command: {
            Key up = key;
            if (key.role == Role::Group) {
                up.role = Role::Tab;
                up.group.clear();
            } else {
                up.role = Role::Group;
                up.command.clear();
            }
            return up;
        }
        }
        return {};
    }

    std::vector<Key> children(const Key& key, const Element& element) {
        if (key.role == Role::Window) return roots();
        std::vector<Key> keys;
        if (key.role == Role::Dialog || key.role == Role::Expander) {
            for (Widget* child : element.widget->children()) collect(child, keys);
        } else if (key.role == Role::Ribbon) {
            for (int i = 0; i < element.ribbon->pageCount(); ++i) {
                auto child = controlKey(Role::Tab, key.widget);
                child.tab = element.ribbon->pageId(i);
                keys.push_back(std::move(child));
            }
        } else if (key.role == Role::Tab && element.page && element.page->isVisible() &&
                   element.tab == element.ribbon->currentIndex()) {
            for (int i = 0; i < element.page->groupCount(); ++i) {
                if (!element.page->groupVisible(i)) continue;
                auto child = key;
                child.role = Role::Group;
                child.group = element.page->groupId(i);
                keys.push_back(std::move(child));
            }
        } else if (key.role == Role::Group && !element.page->isGroupCollapsed(element.group)) {
            for (int i = 0; i < element.page->itemCount(); ++i) {
                if (element.page->itemGroupOf(i) != element.group || !element.page->itemAccessible(i)) continue;
                auto child = key;
                child.role = Role::Command;
                child.command = element.page->itemKey(i);
                keys.push_back(std::move(child));
            }
        }
        return keys;
    }

    Key deepestRibbonAt(const Key& key, const Element& element, Point screen) {
        if (element.tree) {
            const int id = element.tree->idAt(screen - element.tree->mapToGlobal(Point()));
            return id ? rowKey(key, *element.tree, id) : key;
        }
        if (element.list) {
            const auto local = screen - element.list->mapToGlobal(Point());
            if (element.list->viewport().contains(local)) {
                const int row = element.list->rowIndexAt(local.y - element.list->childOffset().y);
                if (row >= 0) return listItemKey(key, *element.list, row);
            }
            return key;
        }
        for (const auto& child : children(key, element)) {
            const auto found = resolve(child);
            if (!found) continue;
            // 页签矩形只覆盖标题，正文需要按组和命令的矩形命中。
            if (child.role == Role::Tab && found->page && found->page->isVisible()) {
                if (auto hit = deepestRibbonAt(child, *found, screen); hit != child) return hit;
            }
            if (bounds(child, *found).contains(screen)) return deepestRibbonAt(child, *found, screen);
        }
        return key;
    }

    HWND hwnd_;
    DWORD thread_;
    Window* owner_;  // UI 线程改；跨线程检查时持 requestMutex_
    std::mutex requestMutex_;
    std::unordered_map<WPARAM, std::shared_ptr<Request>> requests_;
    WPARAM requestSerial_ = 0;
    std::unordered_map<int, Widget*> widgets_;
    std::unordered_map<Widget*, int> widgetIds_;
    int widgetSerial_ = 0;
    bool structureDirty_ = false;
    bool notificationPending_ = false;
    Key lastFocus_;
};

namespace {

class Provider final : public IRawElementProviderSimple,
                       public IRawElementProviderFragment,
                       public IRawElementProviderFragmentRoot,
                       public ISelectionProvider,
                       public ISelectionItemProvider,
                       public IExpandCollapseProvider,
                       public IToggleProvider,
                       public IScrollItemProvider,
                       public IInvokeProvider,
                       public IValueProvider {
public:
    Provider(std::shared_ptr<AutomationState> state, Key key) : state_(std::move(state)), key_(std::move(key)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid == IID_IUnknown || iid == __uuidof(IRawElementProviderSimple)) *out = simple();
        else if (iid == __uuidof(IRawElementProviderFragment)) *out = static_cast<IRawElementProviderFragment*>(this);
        else if (iid == __uuidof(IRawElementProviderFragmentRoot) && key_.role == Role::Window) {
            *out = static_cast<IRawElementProviderFragmentRoot*>(this);
        } else if (iid == __uuidof(ISelectionProvider) && selectionContainer()) {
            *out = static_cast<ISelectionProvider*>(this);
        } else if (iid == __uuidof(ISelectionItemProvider) && selectionItem()) {
            *out = static_cast<ISelectionItemProvider*>(this);
        } else if (iid == __uuidof(IExpandCollapseProvider) && isExpandRole(key_.role)) {
            *out = static_cast<IExpandCollapseProvider*>(this);
        } else if (iid == __uuidof(IToggleProvider) && (key_.role == Role::Row || key_.role == Role::Command)) {
            *out = static_cast<IToggleProvider*>(this);
        } else if (iid == __uuidof(IScrollItemProvider) && (key_.role == Role::Row || key_.role == Role::ListItem)) {
            *out = static_cast<IScrollItemProvider*>(this);
        } else if (iid == __uuidof(IInvokeProvider) &&
                   (key_.role == Role::Group || key_.role == Role::Command || key_.role == Role::Button ||
                    key_.role == Role::ListItem)) {
            *out = static_cast<IInvokeProvider*>(this);
        } else if (iid == __uuidof(IValueProvider) && key_.role == Role::Edit) {
            *out = static_cast<IValueProvider*>(this);
        }
        if (!*out) return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG count = --references_;
        if (count == 0) delete this;
        return count;
    }

    HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions* options) override {
        if (!options) return E_POINTER;
        *options = ProviderOptions_ServerSideProvider;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID id, IUnknown** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        return with([&](const Element& element) -> HRESULT {
            if (id == UIA_SelectionPatternId && selectionContainer()) *out = static_cast<ISelectionProvider*>(this);
            else if (id == UIA_SelectionItemPatternId && selectionItem()) *out = static_cast<ISelectionItemProvider*>(this);
            else if (id == UIA_ExpandCollapsePatternId && isExpandRole(key_.role)) {
                *out = static_cast<IExpandCollapseProvider*>(this);
            } else if (id == UIA_TogglePatternId && canToggle(element)) {
                *out = static_cast<IToggleProvider*>(this);
            } else if (id == UIA_ScrollItemPatternId && (key_.role == Role::Row || key_.role == Role::ListItem)) {
                *out = static_cast<IScrollItemProvider*>(this);
            } else if (id == UIA_InvokePatternId && canInvoke(element)) {
                *out = static_cast<IInvokeProvider*>(this);
            } else if (id == UIA_ValuePatternId && key_.role == Role::Edit &&
                       static_cast<LineEdit*>(element.widget)->echoMode() == LineEdit::EchoMode::Normal) {
                *out = static_cast<IValueProvider*>(this);
            }
            if (*out) AddRef();
            return S_OK;
        });
    }

    HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID id, VARIANT* out) override {
        if (!out) return E_POINTER;
        VariantInit(out);
        return with([&](const Element& element) -> HRESULT {
            switch (id) {
            case UIA_ControlTypePropertyId: integerProperty(*out, controlType(element)); break;
            case UIA_NamePropertyId: return stringProperty(*out, state_->name(key_, element));
            case UIA_AutomationIdPropertyId: return stringProperty(*out, automationId());
            case UIA_IsControlElementPropertyId:
            case UIA_IsContentElementPropertyId: booleanProperty(*out, true); break;
            case UIA_IsEnabledPropertyId: booleanProperty(*out, state_->enabled(key_, element)); break;
            case UIA_IsPasswordPropertyId:
                booleanProperty(*out, key_.role == Role::Edit &&
                    static_cast<LineEdit*>(element.widget)->echoMode() != LineEdit::EchoMode::Normal);
                break;
            case UIA_IsKeyboardFocusablePropertyId: booleanProperty(*out, state_->focusable(key_, element)); break;
            case UIA_IsOffscreenPropertyId: booleanProperty(*out, state_->bounds(key_, element).isEmpty()); break;
            case UIA_HasKeyboardFocusPropertyId:
                booleanProperty(*out, ::GetFocus() == state_->hwnd() && state_->focus() == key_);
                break;
            default: break;
            }
            return S_OK;
        });
    }

    HRESULT STDMETHODCALLTYPE get_HostRawElementProvider(IRawElementProviderSimple** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (key_.role != Role::Window) return S_OK;
        return with([&](const Element&) { return UiaHostProviderFromHwnd(state_->hwnd(), out); });
    }

    HRESULT STDMETHODCALLTYPE Navigate(NavigateDirection direction, IRawElementProviderFragment** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (direction < NavigateDirection_Parent || direction > NavigateDirection_LastChild) return E_INVALIDARG;
        return with([&](const Element& element) -> HRESULT {
            const auto target = state_->navigate(key_, element, direction);
            return target ? fragment(*target, out) : S_OK;
        });
    }

    HRESULT STDMETHODCALLTYPE GetRuntimeId(SAFEARRAY** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (key_.role == Role::Window) return S_OK;
        return with([&](const Element&) -> HRESULT {
            std::vector<int> values{UiaAppendRuntimeId, static_cast<int>(key_.role), key_.widget, key_.node, key_.revision};
            for (const auto* component : {&key_.tab, &key_.group, &key_.command}) {
                values.push_back(static_cast<int>(component->size()));
                for (unsigned char ch : *component) values.push_back(ch);
            }
            auto* array = SafeArrayCreateVector(VT_I4, 0, static_cast<ULONG>(values.size()));
            if (!array) return E_OUTOFMEMORY;
            for (LONG i = 0; i < static_cast<LONG>(values.size()); ++i) {
                const HRESULT hr = SafeArrayPutElement(array, &i, &values[static_cast<size_t>(i)]);
                if (FAILED(hr)) {
                    SafeArrayDestroy(array);
                    return hr;
                }
            }
            *out = array;
            return S_OK;
        });
    }

    HRESULT STDMETHODCALLTYPE get_BoundingRectangle(UiaRect* out) override {
        if (!out) return E_POINTER;
        *out = {};
        return with([&](const Element& element) -> HRESULT {
            const Rect rect = state_->bounds(key_, element);
            *out = {static_cast<double>(rect.x), static_cast<double>(rect.y),
                    static_cast<double>(rect.w), static_cast<double>(rect.h)};
            return S_OK;
        });
    }

    HRESULT STDMETHODCALLTYPE GetEmbeddedFragmentRoots(SAFEARRAY** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE SetFocus() override {
        return with([&](const Element& element) -> HRESULT {
            if (!state_->focusable(key_, element)) return UIA_E_ELEMENTNOTENABLED;
            ::SetFocus(state_->hwnd());
            if (element.tree) {
                element.tree->setFocus();
                if (key_.role == Role::Row) {
                    element.tree->setCurrentId(key_.node);
                    element.tree->scrollToId(key_.node);
                }
            } else if (element.ribbon) {
                if (element.tab >= 0) element.ribbon->setCurrentIndex(element.tab);
                element.ribbon->setFocus();
                if (key_.role == Role::Group || key_.role == Role::Command) {
                    element.ribbon->startKeyboardNavigation();
                    element.page->setKeyboardCursor({element.command, key_.role == Role::Group ? element.group : -1});
                }
            } else if (element.list) {
                element.list->setFocus();
                if (key_.role == Role::ListItem) element.list->setCurrentIndex(key_.node);
            } else if (element.widget->acceptsFocus()) {
                element.widget->setFocus();
            }
            state_->post();
            return S_OK;
        });
    }

    HRESULT STDMETHODCALLTYPE get_FragmentRoot(IRawElementProviderFragmentRoot** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        return with([&](const Element&) -> HRESULT {
            *out = new (std::nothrow) Provider(state_, {});
            return *out ? S_OK : E_OUTOFMEMORY;
        });
    }

    HRESULT STDMETHODCALLTYPE ElementProviderFromPoint(double x, double y, IRawElementProviderFragment** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (!std::isfinite(x) || !std::isfinite(y) || x < INT_MIN || x > INT_MAX || y < INT_MIN || y > INT_MAX) {
            return E_INVALIDARG;
        }
        return with([&](const Element& element) -> HRESULT {
            const Point screen(static_cast<int>(x), static_cast<int>(y));
            if (!state_->bounds(key_, element).contains(screen)) return S_OK;
            return fragment(state_->fromPoint(screen), out);
        });
    }

    HRESULT STDMETHODCALLTYPE GetFocus(IRawElementProviderFragment** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        return with([&](const Element&) -> HRESULT {
            const auto target = state_->focus();
            return target.role == Role::Window ? S_OK : fragment(target, out);
        });
    }

    HRESULT STDMETHODCALLTYPE GetSelection(SAFEARRAY** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        return with([&](const Element& element) -> HRESULT {
            std::vector<Key> selected;
            if (element.tree) {
                for (int id : element.tree->selectedIds()) {
                    if (element.tree->rowOfId(id) >= 0) selected.push_back(rowKey(key_, *element.tree, id));
                }
            } else if (element.list && element.list->currentIndex() >= 0) {
                selected.push_back(listItemKey(key_, *element.list, element.list->currentIndex()));
            } else if (element.ribbon && element.ribbon->currentIndex() >= 0 && element.ribbon->pageCount() > 0) {
                auto tab = controlKey(Role::Tab, key_.widget);
                tab.tab = element.ribbon->pageId(element.ribbon->currentIndex());
                selected.push_back(std::move(tab));
            }
            auto* array = SafeArrayCreateVector(VT_UNKNOWN, 0, static_cast<ULONG>(selected.size()));
            if (!array) return E_OUTOFMEMORY;
            for (LONG i = 0; i < static_cast<LONG>(selected.size()); ++i) {
                auto* provider = new (std::nothrow) Provider(state_, selected[static_cast<size_t>(i)]);
                if (!provider) {
                    SafeArrayDestroy(array);
                    return E_OUTOFMEMORY;
                }
                const HRESULT hr = SafeArrayPutElement(array, &i, provider->simple());
                provider->Release();
                if (FAILED(hr)) {
                    SafeArrayDestroy(array);
                    return hr;
                }
            }
            *out = array;
            return S_OK;
        });
    }

    HRESULT STDMETHODCALLTYPE get_CanSelectMultiple(BOOL* out) override {
        if (!out) return E_POINTER;
        *out = FALSE;
        return with([&](const Element& element) -> HRESULT {
            *out = element.tree && element.tree->selectionMode() != TreeView::SelectionMode::Single;
            return S_OK;
        });
    }

    HRESULT STDMETHODCALLTYPE get_IsSelectionRequired(BOOL* out) override {
        if (!out) return E_POINTER;
        *out = key_.role == Role::Ribbon;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Select() override { return changeSelection(false, false); }
    HRESULT STDMETHODCALLTYPE AddToSelection() override { return changeSelection(true, false); }
    HRESULT STDMETHODCALLTYPE RemoveFromSelection() override { return changeSelection(false, true); }

    HRESULT STDMETHODCALLTYPE get_IsSelected(BOOL* out) override {
        if (!out) return E_POINTER;
        *out = FALSE;
        return with([&](const Element& element) -> HRESULT {
            if (element.tree) *out = element.tree->isSelected(key_.node);
            else if (element.list) *out = element.list->currentIndex() == key_.node;
            else if (element.ribbon) *out = element.ribbon->currentIndex() == element.tab;
            return S_OK;
        });
    }

    HRESULT STDMETHODCALLTYPE get_SelectionContainer(IRawElementProviderSimple** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        return with([&](const Element& element) -> HRESULT {
            const Role role = element.tree ? Role::Tree : element.list ? Role::List : Role::Ribbon;
            auto* provider = new (std::nothrow) Provider(state_, controlKey(role, key_.widget));
            if (!provider) return E_OUTOFMEMORY;
            *out = provider->simple();
            return S_OK;
        });
    }

    HRESULT STDMETHODCALLTYPE Expand() override { return setExpanded(true); }
    HRESULT STDMETHODCALLTYPE Collapse() override { return setExpanded(false); }

    HRESULT STDMETHODCALLTYPE get_ExpandCollapseState(ExpandCollapseState* out) override {
        if (!out) return E_POINTER;
        *out = ExpandCollapseState_LeafNode;
        return with([&](const Element& element) -> HRESULT {
            if (key_.role == Role::Expander) {
                *out = static_cast<Expander*>(element.widget)->isExpanded()
                    ? ExpandCollapseState_Expanded : ExpandCollapseState_Collapsed;
            } else if (key_.role == Role::Combo) {
                *out = static_cast<ComboBox*>(element.widget)->isPopupOpen()
                    ? ExpandCollapseState_Expanded : ExpandCollapseState_Collapsed;
            } else if (key_.role == Role::FontCombo) {
                *out = static_cast<FontComboBox*>(element.widget)->isPopupOpen()
                    ? ExpandCollapseState_Expanded : ExpandCollapseState_Collapsed;
            } else if (element.tree && element.tree->viewModel().hasChildren(key_.node)) {
                *out = element.tree->isExpanded(key_.node) ? ExpandCollapseState_Expanded : ExpandCollapseState_Collapsed;
            }
            return S_OK;
        });
    }

    HRESULT STDMETHODCALLTYPE Toggle() override {
        return with([&](const Element& element) -> HRESULT {
            if (!canToggle(element)) return UIA_E_NOTSUPPORTED;
            if (!state_->enabled(key_, element)) return UIA_E_ELEMENTNOTENABLED;
            if (element.tree) {
                using State = TreeView::CheckState;
                element.tree->setCheckState(key_.node, element.tree->isChecked(key_.node) ? State::Unchecked : State::Checked);
            } else {
                element.page->activateIndex(element.command);
            }
            return S_OK;
        });
    }

    HRESULT STDMETHODCALLTYPE get_ToggleState(ToggleState* out) override {
        if (!out) return E_POINTER;
        *out = ToggleState_Off;
        return with([&](const Element& element) -> HRESULT {
            if (!canToggle(element)) return UIA_E_NOTSUPPORTED;
            if (element.tree) {
                const auto checked = element.tree->checkState(key_.node);
                *out = checked == TreeView::CheckState::Partial ? ToggleState_Indeterminate :
                       checked == TreeView::CheckState::Checked ? ToggleState_On : ToggleState_Off;
            } else {
                const auto checked = element.page->itemCheckStateByIndex(element.command);
                *out = checked == RibbonPage::CheckState::Partially ? ToggleState_Indeterminate :
                       checked == RibbonPage::CheckState::Checked ? ToggleState_On : ToggleState_Off;
            }
            return S_OK;
        });
    }

    HRESULT STDMETHODCALLTYPE ScrollIntoView() override {
        return with([&](const Element& element) -> HRESULT {
            if (element.tree) element.tree->scrollToId(key_.node);
            else if (element.list) element.list->ensureVisible(key_.node);
            else return UIA_E_NOTSUPPORTED;
            return S_OK;
        });
    }

    HRESULT STDMETHODCALLTYPE Invoke() override {
        return with([&](const Element& element) -> HRESULT {
            if (!canInvoke(element)) return UIA_E_NOTSUPPORTED;
            if (!state_->enabled(key_, element)) return UIA_E_ELEMENTNOTENABLED;
            if (key_.role == Role::Command) {
                element.page->activateIndex(element.command);
            } else if (key_.role == Role::Button) {
                static_cast<Button*>(element.widget)->clicked.emit();
            } else if (key_.role == Role::ListItem) {
                const Guard life = element.list->guard();
                element.list->setCurrentIndex(key_.node);
                if (life.alive()) element.list->itemActivated.emit(key_.node);
            } else {
                element.ribbon->startKeyboardNavigation();
                element.page->setKeyboardCursor({-1, element.group});
                if (!element.page->activateKeyboardCursor()) return UIA_E_INVALIDOPERATION;
            }
            state_->post();
            return S_OK;
        });
    }

    HRESULT STDMETHODCALLTYPE get_Value(BSTR* out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        return with([&](const Element& element) -> HRESULT {
            auto* edit = dynamic_cast<LineEdit*>(element.widget);
            if (!edit || edit->echoMode() != LineEdit::EchoMode::Normal) return UIA_E_NOTSUPPORTED;
            VARIANT value;
            const HRESULT result = stringProperty(value, edit->text());
            if (SUCCEEDED(result)) *out = value.bstrVal;
            return result;
        });
    }

    HRESULT STDMETHODCALLTYPE get_IsReadOnly(BOOL* out) override {
        if (!out) return E_POINTER;
        *out = TRUE;
        return with([&](const Element& element) -> HRESULT {
            auto* edit = dynamic_cast<LineEdit*>(element.widget);
            if (!edit) return UIA_E_NOTSUPPORTED;
            *out = edit->isReadOnly() || edit->readOnlySuffix() != 0 ||
                edit->echoMode() != LineEdit::EchoMode::Normal;
            return S_OK;
        });
    }

    HRESULT STDMETHODCALLTYPE SetValue(LPCWSTR value) override {
        if (!value) return E_INVALIDARG;
        return with([&](const Element& element) -> HRESULT {
            auto* edit = dynamic_cast<LineEdit*>(element.widget);
            if (!edit || edit->echoMode() != LineEdit::EchoMode::Normal) return UIA_E_NOTSUPPORTED;
            if (!edit->isEnabled()) return UIA_E_ELEMENTNOTENABLED;
            if (edit->isReadOnly() || edit->readOnlySuffix() != 0) return UIA_E_INVALIDOPERATION;
            const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, -1, nullptr, 0, nullptr, nullptr);
            if (bytes <= 0) return E_INVALIDARG;
            std::string text(static_cast<size_t>(bytes), '\0');
            if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, -1, text.data(), bytes, nullptr, nullptr))
                return E_INVALIDARG;
            text.pop_back();
            edit->setText(text);
            return S_OK;
        });
    }

    IRawElementProviderSimple* simple() { return static_cast<IRawElementProviderSimple*>(this); }

private:
    HRESULT with(const std::function<HRESULT(const Element&)>& action) {
        return guarded([&]() -> HRESULT {
            return state_->onUi([&]() -> HRESULT {
                const auto element = state_->resolve(key_);
                return element ? action(*element) : UIA_E_ELEMENTNOTAVAILABLE;
            });
        });
    }

    HRESULT fragment(const Key& target, IRawElementProviderFragment** out) const {
        *out = new (std::nothrow) Provider(state_, target);
        return *out ? S_OK : E_OUTOFMEMORY;
    }

    bool selectionContainer() const {
        return key_.role == Role::Tree || key_.role == Role::Ribbon || key_.role == Role::List;
    }
    bool selectionItem() const {
        return key_.role == Role::Row || key_.role == Role::Tab || key_.role == Role::ListItem;
    }

    bool canInvoke(const Element& element) const {
        return key_.role == Role::Command || key_.role == Role::Button || key_.role == Role::ListItem ||
               (key_.role == Role::Group && element.page->isGroupCollapsed(element.group));
    }

    bool canToggle(const Element& element) const {
        return (key_.role == Role::Row && element.tree->viewModel().checkable(key_.node)) ||
               (key_.role == Role::Command && element.page->itemAccessibleToggle(element.command));
    }

    HRESULT changeSelection(bool add, bool remove) {
        return with([&](const Element& element) -> HRESULT {
            if (!state_->enabled(key_, element)) return UIA_E_ELEMENTNOTENABLED;
            if (element.list) {
                const int current = element.list->currentIndex();
                if (add && current >= 0 && current != key_.node) return UIA_E_INVALIDOPERATION;
                if (!remove || current == key_.node) element.list->setCurrentIndex(remove ? -1 : key_.node);
                return S_OK;
            }
            if (!element.tree) {
                if (remove) return UIA_E_INVALIDOPERATION;
                element.ribbon->setCurrentIndex(element.tab);
                return S_OK;
            }
            TreeView& tree = *element.tree;
            if (add && tree.selectionMode() == TreeView::SelectionMode::Single &&
                !tree.isSelected(key_.node) && !tree.selectedIds().empty()) return UIA_E_INVALIDOPERATION;
            if (add || remove) tree.setIdSelected(key_.node, add);
            else tree.setSelectedIds({key_.node});
            return S_OK;
        });
    }

    HRESULT setExpanded(bool on) {
        return with([&](const Element& element) -> HRESULT {
            if (!state_->enabled(key_, element)) return UIA_E_ELEMENTNOTENABLED;
            if (key_.role == Role::Expander) {
                static_cast<Expander*>(element.widget)->setExpanded(on);
                state_->post(true);
                return S_OK;
            }
            if (key_.role == Role::Combo) {
                auto* combo = static_cast<ComboBox*>(element.widget);
                if (on) combo->openPopup(); else combo->closePopup();
                state_->post(true);
                return S_OK;
            }
            if (key_.role == Role::FontCombo) {
                auto* combo = static_cast<FontComboBox*>(element.widget);
                if (on) combo->openPopup(); else combo->closePopup();
                state_->post(true);
                return S_OK;
            }
            if (key_.role != Role::Row || !element.tree->viewModel().hasChildren(key_.node))
                return UIA_E_INVALIDOPERATION;
            element.tree->setExpanded(key_.node, on);
            return element.tree->contains(key_.node) && element.tree->isExpanded(key_.node) == on
                       ? S_OK : UIA_E_INVALIDOPERATION;
        });
    }

    LONG controlType(const Element& element) const {
        switch (key_.role) {
        case Role::Window: return UIA_WindowControlTypeId;
        case Role::Tree: return UIA_TreeControlTypeId;
        case Role::Row: return UIA_TreeItemControlTypeId;
        case Role::Ribbon: return UIA_TabControlTypeId;
        case Role::Tab: return UIA_TabItemControlTypeId;
        case Role::Group: return UIA_GroupControlTypeId;
        case Role::Command: return element.page->itemAccessibleToggle(element.command)
                                       ? UIA_CheckBoxControlTypeId : UIA_ButtonControlTypeId;
        case Role::Button: return UIA_ButtonControlTypeId;
        case Role::Dialog: return UIA_WindowControlTypeId;
        case Role::Edit: return UIA_EditControlTypeId;
        case Role::Expander: return UIA_GroupControlTypeId;
        case Role::Combo: return UIA_ComboBoxControlTypeId;
        case Role::FontCombo: return UIA_ComboBoxControlTypeId;
        case Role::List: return UIA_ListControlTypeId;
        case Role::ListItem: return UIA_ListItemControlTypeId;
        }
        return UIA_CustomControlTypeId;
    }

    std::string automationId() const {
        switch (key_.role) {
        case Role::Window: return {};
        case Role::Tree: return "tree-" + std::to_string(key_.widget);
        case Role::Row: return std::to_string(key_.node);
        case Role::Ribbon: return "ribbon-" + std::to_string(key_.widget);
        case Role::Tab: return key_.tab;
        case Role::Group: return key_.group;
        case Role::Command: return key_.command;
        case Role::Button:
        case Role::Dialog:
        case Role::Edit:
        case Role::Combo:
        case Role::FontCombo:
        case Role::Expander: return "widget-" + std::to_string(key_.widget);
        case Role::List: return "list-" + std::to_string(key_.widget);
        case Role::ListItem: return std::to_string(key_.node);
        }
        return {};
    }

    std::atomic<ULONG> references_{1};
    std::shared_ptr<AutomationState> state_;
    Key key_;
};

}   // namespace

void AutomationState::notify() {
    notificationPending_ = false;
    if (!owner_) return;
    if (std::exchange(structureDirty_, false)) {
        auto* root = new Provider(shared_from_this(), {});
        UiaRaiseStructureChangedEvent(root->simple(), StructureChangeType_ChildrenInvalidated, nullptr, 0);
        root->Release();
    }
    if (!owner_) return;
    const auto target = focus();
    if (lastFocus_ == target) return;
    lastFocus_ = target;
    if (::GetFocus() == hwnd_) {
        auto* provider = new Provider(shared_from_this(), target);
        UiaRaiseAutomationEvent(provider->simple(), UIA_AutomationFocusChangedEventId);
        provider->Release();
    }
}

Win32Automation::Win32Automation(HWND hwnd, Window& owner)
    : state_(std::make_shared<AutomationState>(hwnd, owner)) {
    owner.overlaysChanged.connect([weak = std::weak_ptr(state_)] {
        if (const auto state = weak.lock()) state->post(true);
    });
}

Win32Automation::~Win32Automation() { state_->shutdown(); }

bool Win32Automation::handlesObject(LPARAM lParam) {
    return static_cast<LONG>(lParam) == UiaRootObjectId;
}

LRESULT Win32Automation::provider(WPARAM wParam, LPARAM lParam) {
    auto* root = new (std::nothrow) Provider(state_, {});
    if (!root) return 0;
    const LRESULT result = UiaReturnRawElementProvider(state_->hwnd(), wParam, lParam, root->simple());
    root->Release();
    return result;
}

void Win32Automation::dispatch(WPARAM request) {
    const auto state = state_;    // 请求可关闭窗口，等待回调结束再释放状态
    state->dispatch(request);
}

void Win32Automation::focusChanged() { state_->post(); }
void Win32Automation::notify() {
    const auto state = state_;
    state->notify();
}

}   // namespace nui::detail

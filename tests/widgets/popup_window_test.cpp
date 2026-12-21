// NakedUI - 独立顶层弹出窗口 / 顶层菜单试点测试
// 期望输出末行 fails=0。
#include "nakedui/core/dispatch.h"
#include "nakedui/core/placement.h"
#include "nakedui/model/filter_table_model.h"
#include "nakedui/model/vector_table_model.h"
#include "nakedui/widgets/filterpanel.h"
#include "nakedui/widgets/tableview.h"
#include <memory>
#include "nakedui/core/window.h"
#include "nakedui/graphics/font.h"
#include "nakedui/widgets/combobox.h"
#include "nakedui/widgets/menu.h"
#include "nakedui/widgets/popover.h"
#include "nakedui/widgets/popup_window.h"
#include "nakedui/widgets/scrollarea.h"
#include "platform/platform.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

class StubFontEngine : public FontEngine {
public:
    FontId createFont(const FontSpec&, float) override { return 1; }
    int lineHeight(FontId) override { return 16; }
    int ascent(FontId) override { return 12; }
    GlyphId glyph(FontId, uint32_t codepoint) override { return codepoint ? codepoint : 1; }
    int advance(FontId, GlyphId) override { return 10; }
    bool outline(FontId, GlyphId, GlyphOutline&) override { return false; }
};

StubFontEngine g_stubFont;

void check(bool ok, const char* tag, const std::string& detail = {}) {
    if (!ok) ++g_fails;
    std::printf("%s %-52s %s\n", ok ? "PASS" : "FAIL", tag, detail.c_str());
}

std::string rectStr(const Rect& r) {
    char buf[96];
    std::snprintf(buf, sizeof buf, "(%d,%d,%d,%d)", r.x, r.y, r.w, r.h);
    return buf;
}

class Box : public Widget {
public:
    explicit Box(Size s) : size_(s) {}
    Size sizeHint() const override { return size_; }

private:
    Size size_;
};

class PressProbe : public Widget {
public:
    explicit PressProbe(Widget* parent) : Widget(parent) {}
    int presses = 0;

protected:
    bool mousePressEvent(MouseEvent&) override {
        ++presses;
        return true;
    }
};

struct CountingFilter : FilterTableModel {
    explicit CountingFilter(TableModel* model, int& counter) : writes(counter) { setSource(model); }
    void applyColumnFilter(int col, std::vector<std::string> values) override {
        ++writes;
        FilterTableModel::applyColumnFilter(col, std::move(values));
    }
    void applyColumnNone(int col) override {
        ++writes;
        FilterTableModel::applyColumnNone(col);
    }
    int& writes;
};

FilterPanel* currentFilter(Window& owner) {
    if (owner.usesTopLevelPopups()) {
        if (owner.popupWindows().empty()) return nullptr;
        auto* host = dynamic_cast<PopupWindow*>(owner.popupWindows().back());
        return host ? dynamic_cast<FilterPanel*>(host->content()) : nullptr;
    }
    return owner.overlays().empty() ? nullptr : dynamic_cast<FilterPanel*>(owner.overlays().back());
}

void testFilterLifetime(Window::PopupPanelMode mode) {
    Window owner;
    owner.setPopupPanelMode(mode);
    owner.setGeometry(Rect(100, 100, 500, 360));
    VectorTableModel source;
    source.setHeaders({"状态"});
    source.setRowCount(2);
    source.setCell(0, 0, "A");
    source.setCell(1, 0, "B");
    int oldWrites = 0, newWrites = 0, completed = 0;
    CountingFilter next(&source, newWrites);
    auto view = std::make_unique<TableView>(&owner);
    view->setGeometry(owner.rect());
    view->setFilterEnabled(true);
    for (int i = 0; i < 100; ++i) {
        auto old = std::make_unique<CountingFilter>(&source, oldWrites);
        view->setModel(old.get());
        view->setColumnFiltered(0, true);
        view->openFilterPanel(0);
        auto* panel = currentFilter(owner);
        if (!panel) break;
        // 模拟消息队列已复制的回调。面板和模型都可能在送达前消失。
        auto apply = panel->onApply;
        auto none = panel->onApplyNone;
        auto only = panel->onOnlyThis;
        auto dismiss = panel->onDismiss;
        auto closed = panel->onClosed;
        view->setModel(i % 2 ? &next : nullptr);
        if (view->filterPanelOpen() || view->columnFiltered(0)) {
            view->closeFilterPanel();
            break;
        }
        old.reset();
        post([=] {
            apply(0, {"A"});
            none(0);
            only(0, "B");
            dismiss();
            closed();
        });
        view->setModel(&next);
        view->openFilterPanel(0);
        detail::dispatchDrain();
        auto* fresh = currentFilter(owner);
        if (!fresh || !view->filterPanelOpen() || oldWrites || newWrites != i) break;
        fresh->onApply(0, {i % 2 ? "A" : "B"});
        if (next.rowCount() != 1 || next.cellText(0, 0) != (i % 2 ? "A" : "B")) break;
        if (i == 99) {
            post([apply = fresh->onApplyNone, close = fresh->onClosed] { apply(0); close(); });
            view.reset();
        } else {
            view->closeFilterPanel();
        }
        detail::dispatchDrain();
        ++completed;
    }
    check(completed == 100 && !oldWrites && newWrites == 100,
          owner.usesTopLevelPopups() ? "原生筛选面板换源并释放 100 次" : "浮层筛选面板换源并释放 100 次",
          "completed=" + std::to_string(completed) + " old=" + std::to_string(oldWrites) +
          " new=" + std::to_string(newWrites));
}

} // namespace

int main() {
    setFontEngine(&g_stubFont);
    std::printf("NakedUI PopupWindow test\n");

    Window win;
    win.setGeometry(Rect(120, 120, 420, 300));
    const Point ownerOrigin = win.screenOrigin();

    // ---- 1. 独立顶层弹窗：越过 owner 右边界、有自己的 HWND、默认关闭阴影/毛玻璃 ----
    std::printf("\n[1] PopupWindow 越过 owner 边界\n");
    auto* box = new Box(Size(260, 170));
    auto* popup = new PopupWindow(&win, box, true, true, true);
    check(popup->isPopup(), "弹窗处于独立窗口模式", "");
    check(popup->ownerWindow() == &win, "owner 主窗口绑定正确", "");
    check(win.popupWindows().size() == 1 && win.popupWindows().back() == popup,
          "已登记到 owner 弹窗栈", std::to_string(win.popupWindows().size()));

    const Rect anchor(ownerOrigin.x + 360, ownerOrigin.y + 40, 120, 28);
    popup->placeAnchored(anchor, Size(260, 170), Placement::Below, 4, 8);
    const Point popupOrigin = popup->screenOrigin();
    const Rect card = popup->cardRect();
    const Rect cardGlobal(popupOrigin.x + card.x, popupOrigin.y + card.y, card.w, card.h);
    check(card.w == 260 && card.h == 170, "卡片尺寸与内容一致", rectStr(cardGlobal));
    check(cardGlobal.x >= anchor.x, "锚点下方优先左对齐", rectStr(cardGlobal));
    check(cardGlobal.x + cardGlobal.w > ownerOrigin.x + win.width(),
          "允许溢出 owner 主窗右边界", "ownerRight=" + std::to_string(ownerOrigin.x + win.width()) + " " +
                                           rectStr(cardGlobal));
    check(popup->frameGeometry().w == card.w && popup->frameGeometry().h == card.h,
          "弹窗窗口尺寸 = 卡片/内容尺寸（无透明留白）",
          std::to_string(popup->frameGeometry().w) + "x" + std::to_string(popup->frameGeometry().h) + " vs " +
              std::to_string(card.w) + "x" + std::to_string(card.h));
    check(box->x() == 0 && box->y() == 0 && box->width() == card.w && box->height() == card.h,
          "内容几何铺满弹窗且原点对齐", rectStr(box->geometry()));
    check(popup->popupShadowPadding() > 0, "外投影由伴生阴影层按留白扩展",
          std::to_string(popup->popupShadowPadding()));

    // 弹窗窗口本身不再带透明可点击外圈：点 owner（弹窗外）应关闭并吞掉首击。
    win.framePointer(PointerAction::Press, Point(10, 10), MouseButton::Left, LeftButton, 0, 0);
    check(win.popupWindows().empty(), "点击外圈关闭并摘除弹窗", std::to_string(win.popupWindows().size()));
    check(popup->isDismissing(), "弹窗进入 dismissing 状态", "");

    // ---- 2. Menu::popupTopLevel 试点 ----
    std::printf("\n[2] Menu 独立顶层菜单\n");
    std::vector<MenuItem> items = {
        MenuItem{"新建图签", 1},
        MenuItem{"打开…", 2},
        MenuItem{"显示网格", 5, true, false, true},
        MenuItem{"导出", 3, true, false, false, {{"PNG", 31}, {"PDF", 32}}},
    };
    Menu* menu = Menu::popupTopLevelAt(&win, Rect(380, 60, 100, 26), items, Placement::Below);
    check(menu != nullptr, "popupTopLevelAt 返回菜单", "");
    check(menu && menu->isTopLevel(), "菜单标记为顶层模式", "");
    check(menu && menu->popupHost() != nullptr, "菜单持有 PopupWindow", "");
    check(win.popupWindows().size() == 1, "顶层菜单注册到 owner 弹窗栈", std::to_string(win.popupWindows().size()));
    if (menu && menu->popupHost()) {
        PopupWindow* host = menu->popupHost();
        const Point po = host->screenOrigin();
        const Rect pc = host->cardRect();
        const Rect cg(po.x + pc.x, po.y + pc.y, pc.w, pc.h);
        check(cg.x + cg.w > ownerOrigin.x + win.width(), "顶层菜单可显示到 owner 窗口之外", rectStr(cg));
        check(cg.y >= ownerOrigin.y + 60 + 26, "Below 放置时位于锚点下方", rectStr(cg));
        // 原有窗口内浮层路径不应再被占用。
        check(win.overlays().empty(), "不再使用窗口内浮层链", std::to_string(win.overlays().size()));
        // 键盘 Esc 走 dismissChain 的顶层分支。
        KeyEvent esc(Key_Escape, NoModifier, std::string());
        menu->keyPressEvent(esc);
        check(win.popupWindows().empty(), "Esc 关闭顶层菜单", std::to_string(win.popupWindows().size()));
    }

    // ---- 2.4 Window 弹层形态切换 API：Overlay ↔ TopLevel ----
    std::printf("\n[2.4] Window 弹层形态统一开关\n");
    auto* modeAnchor = new Widget(&win);
    modeAnchor->setGeometry(Rect(20, 40, 140, 32));
    check(win.popupPanelMode() == Window::PopupPanelMode::TopLevel && win.usesTopLevelPopups(),
          "默认使用独立顶层弹出窗口", "");

    // Overlay 分支仍然保留，切过去后普通 Menu::popup 应回到窗口内浮层链。
    win.setPopupPanelMode(Window::PopupPanelMode::Overlay);
    check(!win.usesTopLevelPopups(), "可切换到窗口内浮层", "");
    std::vector<MenuItem> overlayItems = {MenuItem{"浮层项 1", 21}, MenuItem{"浮层项 2", 22}};
    Menu* overlayMenu = Menu::popup(modeAnchor, overlayItems, Placement::Below);
    check(overlayMenu && !overlayMenu->isTopLevel() && win.overlays().size() == 1,
          "Overlay 模式下 Menu::popup 回到窗口浮层链", std::to_string(win.overlays().size()));
    if (overlayMenu) {
        KeyEvent esc(Key_Escape, NoModifier, std::string());
        overlayMenu->keyPressEvent(esc);
    }
    check(win.overlays().empty(), "窗口浮层 Menu 可正常关闭", std::to_string(win.overlays().size()));

    win.setPopupPanelMode(Window::PopupPanelMode::TopLevel);
    check(win.usesTopLevelPopups(), "可切回独立顶层弹出窗口", "");

    std::vector<MenuItem> modeItems = {MenuItem{"模式项 1", 11}, MenuItem{"模式项 2", 12}};
    Menu* modeMenu = Menu::popup(modeAnchor, modeItems, Placement::Below);
    check(modeMenu && modeMenu->isTopLevel() && modeMenu->popupHost() != nullptr,
          "TopLevel 模式下普通 Menu::popup 自动走顶层窗口", "");
    check(win.overlays().empty() && win.popupWindows().size() == 1,
          "Menu 不再占用窗口浮层链", std::to_string(win.overlays().size()));
    if (modeMenu) {
        KeyEvent esc(Key_Escape, NoModifier, std::string());
        modeMenu->keyPressEvent(esc);
    }
    check(win.popupWindows().empty(), "顶层 Menu 可正常关闭", std::to_string(win.popupWindows().size()));

    Popover* modePop = Popover::popup(modeAnchor, new Box(Size(130, 70)), Placement::Below);
    check(modePop && !win.popupWindows().empty() && win.overlays().empty(),
          "TopLevel 模式下 Popover 自动走顶层窗口", "");
    if (modePop) modePop->dismiss();
    check(win.popupWindows().empty(), "顶层 Popover 可正常关闭", std::to_string(win.popupWindows().size()));

    auto* combo = new ComboBox(&win);
    combo->setGeometry(Rect(20, 90, 170, 30));
    combo->addItem("甲");
    combo->addItem("乙");
    combo->openPopup();
    check(combo->isPopupOpen() && !win.popupWindows().empty() && win.overlays().empty(),
          "TopLevel 模式下 ComboBox 下拉自动走顶层窗口", "");
    if (!win.popupWindows().empty()) {
        auto* host = dynamic_cast<PopupWindow*>(win.popupWindows().back());
        check(host && dynamic_cast<ComboBox*>(combo) && host->content() != nullptr,
              "ComboBox 下拉内容挂到顶层宿主", "");
    }
    combo->closePopup();
    check(win.popupWindows().empty(), "顶层 ComboBox 下拉可关闭", std::to_string(win.popupWindows().size()));

    win.setPopupPanelMode(Window::PopupPanelMode::Overlay);
    check(!win.usesTopLevelPopups(), "可切回窗口内浮层", "");

    // ---- 2.45 顶层弹窗跟随滚动区域 ----
    std::printf("\n[2.45] 顶层弹窗跟随滚动区域滚动\n");
    Window followWin;
    followWin.setGeometry(Rect(80, 80, 480, 320));
    auto* scroll = new ScrollArea(&followWin);
    scroll->setGeometry(Rect(0, 0, 420, 260));
    auto* content = new Box(Size(400, 900));
    auto* follower = new Widget(content);
    follower->setGeometry(Rect(40, 150, 150, 32));
    auto* comboInScroll = new ComboBox(content);
    comboInScroll->setGeometry(Rect(40, 60, 160, 30));
    comboInScroll->addItem("甲");
    comboInScroll->addItem("乙");
    scroll->setContent(content);

    std::vector<MenuItem> followItems;
    MenuItem fm;
    fm.label = "跟随项";
    fm.id = 1;
    followItems.push_back(fm);
    Menu* followMenu = Menu::popup(follower, followItems, Placement::Below);
    PopupWindow* followHost = followMenu ? followMenu->popupHost() : nullptr;
    check(followHost != nullptr, "滚动区域内的顶层菜单已创建", "");
    if (followHost) {
        const Rect before = followHost->frameGeometry();
        scroll->setScrollOffset(0, 70);
        const Rect after = followHost->frameGeometry();
        check(after.x == before.x && after.y == before.y - 70, "菜单随滚动区域同步上移",
              rectStr(before) + " -> " + rectStr(after));
        if (followMenu) {
            KeyEvent esc(Key_Escape, NoModifier, std::string());
            followMenu->keyPressEvent(esc);
        }
    }

    scroll->setScrollOffset(0, 0);
    Popover* followPop = Popover::popup(follower, new Box(Size(130, 70)), Placement::Below);
    PopupWindow* popHost = nullptr;
    for (Window* p : followWin.popupWindows()) {
        if (auto* pw = dynamic_cast<PopupWindow*>(p); pw && pw->content() == followPop) {
            popHost = pw;
            break;
        }
    }
    check(followPop != nullptr && popHost != nullptr, "滚动区域内的顶层 Popover 已创建", "");
    if (followPop && popHost) {
        const Rect before = popHost->frameGeometry();
        scroll->setScrollOffset(0, 80);
        const Rect after = popHost->frameGeometry();
        check(after.x == before.x && after.y == before.y - 80, "Popover 随滚动区域同步上移",
              rectStr(before) + " -> " + rectStr(after));
        followPop->dismiss();
    }

    scroll->setScrollOffset(0, 0);
    comboInScroll->openPopup();
    PopupWindow* comboHost = nullptr;
    for (Window* p : followWin.popupWindows()) {
        if (auto* pw = dynamic_cast<PopupWindow*>(p); pw && pw->content()) {
            comboHost = pw;
            break;
        }
    }
    check(comboInScroll->isPopupOpen() && comboHost != nullptr, "滚动区域内的顶层 ComboBox 已展开", "");
    if (comboHost) {
        const Rect before = comboHost->frameGeometry();
        scroll->setScrollOffset(0, 60);
        const Rect after = comboHost->frameGeometry();
        check(after.x == before.x && after.y == before.y - 60, "ComboBox 下拉随滚动区域同步上移",
              rectStr(before) + " -> " + rectStr(after));
    }
    comboInScroll->closePopup();
    {
        // 外部关闭浮层后，那一下点击可能只剩 release 落到 ComboBox 上：不能误重开；
        // 紧接着真正按下+抬起的新点击则必须立刻生效，不能再有冷却等待。
        MouseEvent strayUp(MouseRelease, Point(20, 15), Point(20, 15), MouseButton::Left, NoButton, 0, NoModifier);
        comboInScroll->mouseReleaseEvent(strayUp);
        check(!comboInScroll->isPopupOpen(), "孤立 release 不会误重开 ComboBox", "");
        MouseEvent down(MousePress, Point(20, 15), Point(20, 15), MouseButton::Left, LeftButton, 0, NoModifier);
        MouseEvent up(MouseRelease, Point(20, 15), Point(20, 15), MouseButton::Left, NoButton, 0, NoModifier);
        comboInScroll->mousePressEvent(down);
        comboInScroll->mouseReleaseEvent(up);
        check(comboInScroll->isPopupOpen(), "ComboBox 关闭后可立即再次点击打开", "");
        comboInScroll->closePopup();
    }

    // ---- 2.46 窗口内浮层同样跟随滚动区域 ----
    std::printf("\n[2.46] 窗口内浮层跟随滚动区域滚动\n");
    followWin.setPopupPanelMode(Window::PopupPanelMode::Overlay);
    scroll->setScrollOffset(0, 0);
    Menu* ovMenu = Menu::popup(follower, followItems, Placement::Below);
    check(ovMenu && !ovMenu->isTopLevel() && followWin.overlays().size() == 1,
          "Overlay 模式下滚动区菜单进入窗口浮层链", std::to_string(followWin.overlays().size()));
    if (ovMenu) {
        const Rect before = ovMenu->geometry();
        scroll->setScrollOffset(0, 70);
        const Rect after = ovMenu->geometry();
        check(after.x == before.x && after.y == before.y - 70, "窗口内菜单浮层随滚动同步上移",
              rectStr(before) + " -> " + rectStr(after));
        KeyEvent esc2(Key_Escape, NoModifier, std::string());
        ovMenu->keyPressEvent(esc2);
    }
    check(followWin.overlays().empty(), "窗口内菜单浮层关闭后清空", std::to_string(followWin.overlays().size()));

    scroll->setScrollOffset(0, 0);
    comboInScroll->openPopup();
    check(comboInScroll->isPopupOpen() && followWin.overlays().size() == 1,
          "Overlay 模式下滚动区 ComboBox 下拉进入窗口浮层链", std::to_string(followWin.overlays().size()));
    if (followWin.overlays().size() == 1) {
        const Rect before = followWin.overlays().back()->geometry();
        scroll->setScrollOffset(0, 60);
        const Rect after = followWin.overlays().back()->geometry();
        check(after.x == before.x && after.y == before.y - 60, "窗口内 ComboBox 下拉随滚动同步上移",
              rectStr(before) + " -> " + rectStr(after));
    }
    comboInScroll->closePopup();
    check(followWin.overlays().empty(), "窗口内 ComboBox 浮层关闭后清空", std::to_string(followWin.overlays().size()));

    // ---- 2.5 可选真机上屏冒烟：NAKEDUI_POPUP_LIVE=1 时才显示窗口 ----
    if (std::getenv("NAKEDUI_POPUP_LIVE")) {
        std::printf("\n[3] 真机上屏冒烟\n");
        win.show();
        PressProbe probe(&win);
        probe.setGeometry(Rect(10, 10, 160, 40));
        auto* live = new PopupWindow(&win, new Box(Size(220, 130)), true, true, true);
        live->placeAnchored(Rect(ownerOrigin.x + 320, ownerOrigin.y + 40, 100, 26), Size(220, 130),
                            Placement::Below, 4, 8);
        live->show();
        for (int i = 0; i < 12; ++i) {
            detail::platformProcessEvents();
        }
        check(live->isShown(), "分层弹窗已显示且消息泵存活", "");
        const bool stillRegistered = !win.popupWindows().empty();
        check(stillRegistered, "显示后仍登记在 owner 弹窗栈", "");
        check(live->popupBlocksOwnerInput(), "弹窗显示期间拦截 owner 首击（点外关闭语义）", "");
        live->dismiss();
        check(live->isDismissing() && !live->popupBlocksOwnerInput(), "关闭动画开始即放行 owner 点击", "");
        win.framePointer(PointerAction::Press, Point(20, 20), MouseButton::Left, LeftButton, 0, 0);
        win.framePointer(PointerAction::Release, Point(20, 20), MouseButton::Left, NoButton, 0, 0);
        check(probe.presses == 1, "关闭动画期间 owner 按钮立即可点", std::to_string(probe.presses));
        for (int i = 0; i < 8; ++i) detail::platformProcessEvents();
        check(win.popupWindows().empty(), "关闭后弹窗栈清空", "");
        win.hide();
    }

    testFilterLifetime(Window::PopupPanelMode::Overlay);
    testFilterLifetime(Window::PopupPanelMode::TopLevel);
    std::printf("\nfails=%d\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}
